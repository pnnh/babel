#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "babel/src/fastpath/HybridContextReranker.h"
#include "babel/src/fastpath/NeuralContextCache.h"
#include "babel/src/fastpath/StatisticalContextReranker.h"
#include "babel/src/fastpath/UserLexiconStore.h"

namespace {

using babel::fastpath::CandidateEntry;
using babel::fastpath::ContextWindow;
using babel::fastpath::HybridContextReranker;
using babel::fastpath::INeuralContextPredictor;
using babel::fastpath::NeuralContextCache;
using babel::fastpath::NeuralPredictionSnapshot;
using babel::fastpath::StatisticalContextReranker;
using babel::fastpath::UserLexiconStore;

CandidateEntry makeCand(const char *surface, const char *display, double rawWeight,
                        CandidateEntry::Source source, double normWeight = 0.1) {
  CandidateEntry c;
  c.surfaceForm = QString::fromUtf8(surface);
  c.displayText = QString::fromUtf8(display);
  c.rawWeight = rawWeight;
  c.normalizedWeight = normWeight;
  c.source = source;
  return c;
}

class MockPredictor final : public INeuralContextPredictor {
 public:
  explicit MockPredictor(std::unordered_map<std::string, std::unordered_map<std::string, double>> table)
      : m_table(std::move(table)) {}

  bool isAvailable() const noexcept override { return true; }
  std::string modelName() const override { return "mock-0.5b.gguf"; }

  std::optional<NeuralPredictionSnapshot> predictNextTokenProbs(const std::string &promptText) override {
    NeuralPredictionSnapshot snap;
    const auto it = m_table.find(promptText);
    if (it != m_table.end()) {
      snap.pieceProbs = it->second;
    }
    return snap;
  }

 private:
  std::unordered_map<std::string, std::unordered_map<std::string, double>> m_table;
};

void prefetchAndWait(NeuralContextCache &cache, const ContextWindow &ctx) {
  const auto [key, prompt] = NeuralContextCache::formatPromptAndKey(ctx);
  cache.prefetchAsync(key, prompt);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (std::chrono::steady_clock::now() < deadline) {
    if (cache.lookup(key) != nullptr) {
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  FAIL() << "Timed out waiting for NeuralContextCache prefetch for key: " << key;
}

TEST(HybridContextRerankerTest, ColdStartSemanticPromotesAcrossExactEnglishAndSupportsCjkFallback) {
  auto store = std::make_shared<UserLexiconStore>();
  auto predictor = std::make_shared<MockPredictor>(
      std::unordered_map<std::string, std::unordered_map<std::string, double>>{
          {"我想喝", {{"茶", 0.15}, {"卡", 0.08}, {"微", 0.01}}},
      });
  auto cache = std::make_shared<NeuralContextCache>(predictor);
  HybridContextReranker reranker(store, cache);

  ContextWindow ctx{{"我", "想", "喝"}};
  prefetchAndWait(*cache, ctx);

  // "卡" 0.08 >= 0.03 触发跨类；"卡布奇诺" 首字 "卡" -> 0.08 * 0.5 = 0.04 >= 0.03 也触发跨类但低于 "茶"(0.15)；
  // "微风" 首字 "微" -> 0.01 * 0.5 = 0.005 仅在 PrefixPinyinWord 同层内部微调
  std::vector<CandidateEntry> cands = {
      makeCand("cafe", "cafe", 1000.0, CandidateEntry::Source::ExactEnglish),
      makeCand("察", "cha 察", 120.0, CandidateEntry::Source::ExactPinyinChar),
      makeCand("茶", "cha 茶", 90.0, CandidateEntry::Source::ExactPinyinChar),
      makeCand("开", "kai 开", 70.0, CandidateEntry::Source::PrefixPinyinWord),
      makeCand("卡布奇诺", "kabuqinuo 卡布奇诺", 50.0, CandidateEntry::Source::PrefixPinyinWord),
      makeCand("微风", "weifeng 微风", 40.0, CandidateEntry::Source::PrefixPinyinWord),
  };

  reranker.rerank(ctx, cands);
  ASSERT_EQ(cands.size(), 6u);
  EXPECT_EQ(cands[0].surfaceForm, QStringLiteral("茶"));
  EXPECT_EQ(cands[1].surfaceForm, QStringLiteral("卡布奇诺"));
  EXPECT_EQ(cands[2].surfaceForm, QStringLiteral("cafe"));
  EXPECT_EQ(cands[3].surfaceForm, QStringLiteral("察"));
  EXPECT_EQ(cands[4].surfaceForm, QStringLiteral("微风"));
  EXPECT_EQ(cands[5].surfaceForm, QStringLiteral("开"));
}

TEST(HybridContextRerankerTest, PersonalBigramHabitStrictlyBeatsConflictingHighProbNeuralPrior) {
  std::int64_t now = 1'700'000'000;
  auto store = std::make_shared<UserLexiconStore>(std::filesystem::path{}, std::filesystem::path{},
                                                  [&now]() { return now; });
  // 个人明确选择过 1 次 ("我", "和") -> statScore ~9.01, priorityTier = 2
  store->recordSelection("我", "和");

  // 即使神经模型给同音字 "喝" 极高先验概率 0.99（neuralScore 封顶 7.5, priorityTier = 1）
  auto predictor = std::make_shared<MockPredictor>(
      std::unordered_map<std::string, std::unordered_map<std::string, double>>{
          {"我", {{"喝", 0.99}}},
      });
  auto cache = std::make_shared<NeuralContextCache>(predictor);
  HybridContextReranker reranker(store, cache);

  ContextWindow ctx{{"我"}};
  prefetchAndWait(*cache, ctx);

  std::vector<CandidateEntry> cands = {
      makeCand("he", "he", 1000.0, CandidateEntry::Source::ExactEnglish),
      makeCand("喝", "he 喝", 200.0, CandidateEntry::Source::ExactPinyinChar),
      makeCand("和", "he 和", 120.0, CandidateEntry::Source::ExactPinyinChar),
  };

  reranker.rerank(ctx, cands);
  ASSERT_EQ(cands.size(), 3u);
  EXPECT_EQ(cands[0].surfaceForm, QStringLiteral("和"));
  EXPECT_EQ(cands[1].surfaceForm, QStringLiteral("喝"));
  EXPECT_EQ(cands[2].surfaceForm, QStringLiteral("he"));
}

TEST(HybridContextRerankerTest, CapsCombinedPromotionsAtThreeInPriorityTierOrder) {
  std::int64_t now = 1'700'000'000;
  auto store = std::make_shared<UserLexiconStore>(std::filesystem::path{}, std::filesystem::path{},
                                                  [&now]() { return now; });
  store->recordSelection("我", "u_bi");       // tier 2
  store->recordSelection("", "u_uni");
  store->recordSelection("", "u_uni");        // u = 2.0 >= 1.8 -> tier 0

  auto predictor = std::make_shared<MockPredictor>(
      std::unordered_map<std::string, std::unordered_map<std::string, double>>{
          {"我", {{"n_hi", 0.50}, {"n_mid", 0.04}, {"n_low", 0.031}}},  // 均 tier 1 且分数严格递减
      });
  auto cache = std::make_shared<NeuralContextCache>(predictor);
  HybridContextReranker reranker(store, cache);

  ContextWindow ctx{{"我"}};
  prefetchAndWait(*cache, ctx);

  std::vector<CandidateEntry> cands = {
      makeCand("en", "en", 1000.0, CandidateEntry::Source::ExactEnglish),
      makeCand("u_uni", "u_uni", 90.0, CandidateEntry::Source::PrefixPinyinChar),
      makeCand("n_low", "n_low", 80.0, CandidateEntry::Source::PrefixPinyinChar),
      makeCand("n_mid", "n_mid", 70.0, CandidateEntry::Source::PrefixPinyinChar),
      makeCand("n_hi", "n_hi", 60.0, CandidateEntry::Source::PrefixPinyinChar),
      makeCand("u_bi", "u_bi", 50.0, CandidateEntry::Source::ExactPinyinChar),
  };

  reranker.rerank(ctx, cands);
  ASSERT_EQ(cands.size(), 6u);
  // 浮升上限 3 项：u_bi (tier 2), n_hi (tier 1), n_mid (tier 1);
  // 随后 ExactEnglish "en" 保底，n_low 与 u_uni 受上限约束留在本层
  EXPECT_EQ(cands[0].surfaceForm, QStringLiteral("u_bi"));
  EXPECT_EQ(cands[1].surfaceForm, QStringLiteral("n_hi"));
  EXPECT_EQ(cands[2].surfaceForm, QStringLiteral("n_mid"));
  EXPECT_EQ(cands[3].surfaceForm, QStringLiteral("en"));
}

TEST(HybridContextRerankerTest, FallbackWhenMissOrDisabledMatchesStatisticalRerankerExactly) {
  std::int64_t now = 1'700'000'000;
  auto store = std::make_shared<UserLexiconStore>(std::filesystem::path{}, std::filesystem::path{},
                                                  [&now]() { return now; });
  store->recordSelection("", "河");

  auto predictor = std::make_shared<MockPredictor>(
      std::unordered_map<std::string, std::unordered_map<std::string, double>>{
          {"我", {{"和", 0.40}}},
      });
  auto cache = std::make_shared<NeuralContextCache>(predictor);
  HybridContextReranker hybrid(store, cache);
  StatisticalContextReranker statOnly(store);

  const std::vector<CandidateEntry> baseCands = {
      makeCand("he", "he", 1000.0, CandidateEntry::Source::ExactEnglish, 0.7),
      makeCand("和", "he 和", 120.0, CandidateEntry::Source::ExactPinyinChar, 0.2),
      makeCand("河", "he 河", 100.0, CandidateEntry::Source::ExactPinyinChar, 0.1),
  };

  // 1) 未预热缓存未命中 -> 等价于 015
  {
    auto h = baseCands;
    auto s = baseCands;
    ContextWindow ctx{{"我"}};
    hybrid.rerank(ctx, h);
    statOnly.rerank(ctx, s);
    ASSERT_EQ(h.size(), s.size());
    for (std::size_t i = 0; i < h.size(); ++i) {
      EXPECT_EQ(h[i].surfaceForm, s[i].surfaceForm);
      EXPECT_DOUBLE_EQ(h[i].normalizedWeight, s[i].normalizedWeight);
    }
  }

  // 2) 预热命中后关闭开关 -> 立即等价于 015
  ContextWindow ctx{{"我"}};
  prefetchAndWait(*cache, ctx);
  cache->setEnabled(false);
  {
    auto h = baseCands;
    auto s = baseCands;
    hybrid.rerank(ctx, h);
    statOnly.rerank(ctx, s);
    ASSERT_EQ(h.size(), s.size());
    for (std::size_t i = 0; i < h.size(); ++i) {
      EXPECT_EQ(h[i].surfaceForm, s[i].surfaceForm);
      EXPECT_DOUBLE_EQ(h[i].normalizedWeight, s[i].normalizedWeight);
    }
  }
}

TEST(HybridContextRerankerTest, NinetyCandidateRerankUnderOneMillisecond) {
  auto store = std::make_shared<UserLexiconStore>();
  auto predictor = std::make_shared<MockPredictor>(
      std::unordered_map<std::string, std::unordered_map<std::string, double>>{
          {"我", {{"cand_42", 0.3}, {"cand_80", 0.12}}},
      });
  auto cache = std::make_shared<NeuralContextCache>(predictor);
  HybridContextReranker reranker(store, cache);

  ContextWindow ctx{{"我"}};
  prefetchAndWait(*cache, ctx);

  std::vector<CandidateEntry> templateCands;
  templateCands.reserve(90);
  for (int i = 0; i < 90; ++i) {
    const std::string name = "cand_" + std::to_string(i);
    templateCands.push_back(makeCand(name.c_str(), name.c_str(), 100.0 - i,
                                     i < 5 ? CandidateEntry::Source::ExactEnglish
                                           : CandidateEntry::Source::PrefixPinyinWord));
  }

  constexpr int kIterations = 200;
  const auto start = std::chrono::steady_clock::now();
  for (int iter = 0; iter < kIterations; ++iter) {
    auto copy = templateCands;
    reranker.rerank(ctx, copy);
  }
  const auto elapsedNs =
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start)
          .count();
  const double avgMs = static_cast<double>(elapsedNs) / (kIterations * 1'000'000.0);
  EXPECT_LT(avgMs, 1.0) << "avgMs=" << avgMs;
}

}  // namespace
