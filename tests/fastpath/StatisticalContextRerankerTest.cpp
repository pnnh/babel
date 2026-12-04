#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/fastpath/StatisticalContextReranker.h"
#include "babel/src/fastpath/UserLexiconStore.h"

namespace {

using babel::fastpath::CandidateEntry;
using babel::fastpath::ContextWindow;
using babel::fastpath::DictionaryEntry;
using babel::fastpath::EnglishWordList;
using babel::fastpath::FastCorrector;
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

TEST(StatisticalContextRerankerTest, ColdStartPreservesSchemeBAndNormalizedWeightsExactly) {
  auto store = std::make_shared<UserLexiconStore>();
  StatisticalContextReranker reranker(store);

  const std::vector<DictionaryEntry> dict = {
      {0, "和", "he", "h", 120.0},   {0, "河", "he", "h", 100.0},
      {0, "和气", "heqi", "hq", 90.0}, {0, "和谐", "hexie", "hx", 80.0},
  };
  FastCorrector fc(dict, EnglishWordList::fromWords({"he", "hello", "help", "hero"}));
  const auto baselineLattice = fc.buildLattice(QStringLiteral("he"), 2);
  ASSERT_EQ(baselineLattice.currentTokenIndex, 0);

  auto actual = baselineLattice.cells[0].candidates;
  ASSERT_GT(actual.size(), 3u);
  EXPECT_EQ(actual[0].source, CandidateEntry::Source::ExactEnglish);

  ContextWindow ctx;
  ctx.precedingTokens = {"我"};
  reranker.rerank(ctx, actual);

  ASSERT_EQ(actual.size(), baselineLattice.cells[0].candidates.size());
  for (std::size_t i = 0; i < actual.size(); ++i) {
    EXPECT_EQ(actual[i].surfaceForm, baselineLattice.cells[0].candidates[i].surfaceForm);
    EXPECT_EQ(actual[i].displayText, baselineLattice.cells[0].candidates[i].displayText);
    EXPECT_DOUBLE_EQ(actual[i].rawWeight, baselineLattice.cells[0].candidates[i].rawWeight);
    EXPECT_DOUBLE_EQ(actual[i].normalizedWeight, baselineLattice.cells[0].candidates[i].normalizedWeight);
    EXPECT_EQ(actual[i].source, baselineLattice.cells[0].candidates[i].source);
  }
}

TEST(StatisticalContextRerankerTest, OptionBPromotesBigramAboveExactEnglishWithMatchingContextOnly) {
  std::int64_t now = 1'700'000'000;
  auto store = std::make_shared<UserLexiconStore>(std::filesystem::path{}, std::filesystem::path{},
                                                  [&now]() { return now; });
  StatisticalContextReranker reranker(store);

  // 仅选过 1 次 ("我", "和") -> b = 1.0 >= 0.8（触发二元跨类浮升）, u = 1.0 < 1.8（单独一元不足以跨类）
  store->recordSelection("我", "和");

  const std::vector<CandidateEntry> baseCandidates = {
      makeCand("he", "he", 1000.0, CandidateEntry::Source::ExactEnglish, 0.7),
      makeCand("河", "he 河", 150.0, CandidateEntry::Source::ExactPinyinChar, 0.2),
      makeCand("和", "he 和", 120.0, CandidateEntry::Source::ExactPinyinChar, 0.1),
  };

  // 1) 前驱为 "我" 时："和" 应突破 ExactEnglish 浮升至首位
  {
    auto cands = baseCandidates;
    ContextWindow ctx{{"我"}};
    reranker.rerank(ctx, cands);
    ASSERT_EQ(cands.size(), 3u);
    EXPECT_EQ(cands[0].surfaceForm, QStringLiteral("和"));
    EXPECT_EQ(cands[1].surfaceForm, QStringLiteral("he"));
    EXPECT_EQ(cands[2].surfaceForm, QStringLiteral("河"));
    double weightSum = 0.0;
    for (const auto &c : cands) {
      weightSum += c.normalizedWeight;
    }
    EXPECT_NEAR(weightSum, 1.0, 1e-9);
  }

  // 2) 空上下文或无关前驱 "today"：仅 "和" 有 u = 1.0 (< 1.8)，只允许在 ExactPinyinChar 内部冒泡到 "河" 前，
  //    但不得反超第 1 层的 ExactEnglish "he"
  {
    auto cands = baseCandidates;
    ContextWindow ctx{{"today"}};
    reranker.rerank(ctx, cands);
    ASSERT_EQ(cands.size(), 3u);
    EXPECT_EQ(cands[0].surfaceForm, QStringLiteral("he"));
    EXPECT_EQ(cands[1].surfaceForm, QStringLiteral("和"));
    EXPECT_EQ(cands[2].surfaceForm, QStringLiteral("河"));
  }
}

TEST(StatisticalContextRerankerTest, StrongUnigramReachesThresholdOnSecondSelection) {
  std::int64_t now = 1'700'000'000;
  auto store = std::make_shared<UserLexiconStore>(std::filesystem::path{}, std::filesystem::path{},
                                                  [&now]() { return now; });
  StatisticalContextReranker reranker(store);

  store->recordSelection("", "合适");
  store->recordSelection("", "合适");  // u = 2.0 >= 1.8

  std::vector<CandidateEntry> cands = {
      makeCand("he", "he", 1000.0, CandidateEntry::Source::ExactEnglish, 0.6),
      makeCand("和", "he 和", 120.0, CandidateEntry::Source::ExactPinyinChar, 0.2),
      makeCand("合适", "heshi 合适", 80.0, CandidateEntry::Source::PrefixPinyinWord, 0.2),
  };

  ContextWindow emptyCtx;
  reranker.rerank(emptyCtx, cands);
  ASSERT_EQ(cands.size(), 3u);
  EXPECT_EQ(cands[0].surfaceForm, QStringLiteral("合适"));
  EXPECT_EQ(cands[1].surfaceForm, QStringLiteral("he"));
}

TEST(StatisticalContextRerankerTest, CapsPromotedCandidatesAtThreeAndPrioritizesBigram) {
  std::int64_t now = 1'700'000'000;
  auto store = std::make_shared<UserLexiconStore>(std::filesystem::path{}, std::filesystem::path{},
                                                  [&now]() { return now; });
  StatisticalContextReranker reranker(store);

  // 制造 4 个跨类浮升候选：2 个高频纯一元 + 2 个二元（即使一元频次更高，二元也应优先占前位，且总量最多 3 项）
  for (int i = 0; i < 6; ++i) {
    store->recordSelection("", "高");
    store->recordSelection("", "歌");
  }
  store->recordSelection("我", "和");
  store->recordSelection("我", "喝");

  std::vector<CandidateEntry> cands = {
      makeCand("he", "he", 1000.0, CandidateEntry::Source::ExactEnglish),
      makeCand("hello", "hello", 900.0, CandidateEntry::Source::PrefixEnglish),
      makeCand("高", "gao 高", 50.0, CandidateEntry::Source::PrefixPinyinChar),
      makeCand("歌", "ge 歌", 40.0, CandidateEntry::Source::PrefixPinyinChar),
      makeCand("喝", "he 喝", 30.0, CandidateEntry::Source::ExactPinyinChar),
      makeCand("和", "he 和", 20.0, CandidateEntry::Source::ExactPinyinChar),
  };

  ContextWindow ctx{{"我"}};
  reranker.rerank(ctx, cands);
  ASSERT_EQ(cands.size(), 6u);

  // 前 2 个应为二元命中 "喝"/"和"（二者 score 相同，保持原下标顺序：喝 在 和 前），第 3 个为强一元 "高"；
  // 第 4 个强一元 "歌" 受限于上限 3 不得越过 ExactEnglish "he"
  EXPECT_EQ(cands[0].surfaceForm, QStringLiteral("喝"));
  EXPECT_EQ(cands[1].surfaceForm, QStringLiteral("和"));
  EXPECT_EQ(cands[2].surfaceForm, QStringLiteral("高"));
  EXPECT_EQ(cands[3].surfaceForm, QStringLiteral("he"));
  EXPECT_EQ(cands[4].surfaceForm, QStringLiteral("hello"));
  EXPECT_EQ(cands[5].surfaceForm, QStringLiteral("歌"));
}

TEST(StatisticalContextRerankerTest, NinetyCandidateRerankUnderOneMillisecond) {
  std::int64_t now = 1'700'000'000;
  auto store = std::make_shared<UserLexiconStore>(std::filesystem::path{}, std::filesystem::path{},
                                                  [&now]() { return now; });
  StatisticalContextReranker reranker(store);

  store->recordSelection("我", "cand_45");
  store->recordSelection("我", "cand_88");
  store->recordSelection("", "cand_12");
  store->recordSelection("", "cand_12");

  std::vector<CandidateEntry> templateCands;
  templateCands.reserve(90);
  for (int i = 0; i < 90; ++i) {
    const std::string name = "cand_" + std::to_string(i);
    templateCands.push_back(makeCand(name.c_str(), name.c_str(), 100.0 - i,
                                     i < 5 ? CandidateEntry::Source::ExactEnglish
                                           : CandidateEntry::Source::PrefixPinyinWord));
  }

  ContextWindow ctx{{"我"}};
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
