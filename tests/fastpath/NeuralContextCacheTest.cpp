#include <gtest/gtest.h>

#include <QCoreApplication>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "babel/src/fastpath/NeuralContextCache.h"
#include "babel/src/fastpath/NeuralContextPredictor.h"
#include "babel/src/slowpath/ModelPaths.h"

namespace {

using babel::fastpath::ContextWindow;
using babel::fastpath::INeuralContextPredictor;
using babel::fastpath::LlamaNeuralContextPredictor;
using babel::fastpath::NeuralContextCache;
using babel::fastpath::NeuralPredictionSnapshot;

class RecordingPredictor final : public INeuralContextPredictor {
 public:
  bool isAvailable() const noexcept override { return true; }
  std::string modelName() const override { return "recording.gguf"; }

  std::optional<NeuralPredictionSnapshot> predictNextTokenProbs(const std::string &promptText) override {
    {
      std::lock_guard<std::mutex> lock(m_mu);
      m_calls.push_back(promptText);
    }
    NeuralPredictionSnapshot snap;
    snap.pieceProbs[promptText] = 0.25;
    return snap;
  }

  std::vector<std::string> calls() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_calls;
  }

 private:
  mutable std::mutex m_mu;
  std::vector<std::string> m_calls;
};

class LatchPredictor final : public INeuralContextPredictor {
 public:
  bool isAvailable() const noexcept override { return true; }
  std::string modelName() const override { return "slow-latch.gguf"; }

  std::optional<NeuralPredictionSnapshot> predictNextTokenProbs(const std::string &promptText) override {
    {
      std::lock_guard<std::mutex> lock(m_mu);
      m_startedPrompts.push_back(promptText);
      m_cv.notify_all();
    }
    if (promptText == m_blockedPrompt) {
      std::unique_lock<std::mutex> lock(m_mu);
      m_cv.wait(lock, [this]() { return m_releaseBlocked; });
    }
    NeuralPredictionSnapshot snap;
    snap.pieceProbs["target"] = 0.5;
    return snap;
  }

  void setBlockedPrompt(const std::string &prompt) {
    std::lock_guard<std::mutex> lock(m_mu);
    m_blockedPrompt = prompt;
    m_releaseBlocked = false;
  }

  void waitForStarted(const std::string &prompt) {
    std::unique_lock<std::mutex> lock(m_mu);
    ASSERT_TRUE(m_cv.wait_for(lock, std::chrono::seconds(2), [&]() {
      return std::find(m_startedPrompts.begin(), m_startedPrompts.end(), prompt) != m_startedPrompts.end();
    }));
  }

  void releaseBlocked() {
    std::lock_guard<std::mutex> lock(m_mu);
    m_releaseBlocked = true;
    m_cv.notify_all();
  }

  std::vector<std::string> startedPrompts() const {
    std::lock_guard<std::mutex> lock(m_mu);
    return m_startedPrompts;
  }

 private:
  mutable std::mutex m_mu;
  std::condition_variable m_cv;
  std::string m_blockedPrompt;
  bool m_releaseBlocked = true;
  std::vector<std::string> m_startedPrompts;
};

bool waitForCacheKey(const NeuralContextCache &cache, const std::string &key) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (std::chrono::steady_clock::now() < deadline) {
    if (cache.lookup(key) != nullptr) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}

TEST(NeuralContextCacheTest, FormatsMixedPromptsAndTruncatesToSixteenTokens) {
  ContextWindow mixed{{"我", "想", "buy", "some", "茶"}};
  const auto [mixedKey, mixedPrompt] = NeuralContextCache::formatPromptAndKey(mixed);
  EXPECT_EQ(mixedKey, "我\x1F想\x1F" "buy\x1Fsome\x1F茶");
  EXPECT_EQ(mixedPrompt, "我想buy some茶");

  ContextWindow enTail{{"please", "open", "the"}};
  const auto [enKey, enPrompt] = NeuralContextCache::formatPromptAndKey(enTail);
  EXPECT_EQ(enKey, "please\x1Fopen\x1Fthe");
  EXPECT_EQ(enPrompt, "please open the ");

  ContextWindow longCtx;
  for (int i = 0; i < 20; ++i) {
    longCtx.precedingTokens.push_back("w" + std::to_string(i));
  }
  const auto [longKey, longPrompt] = NeuralContextCache::formatPromptAndKey(longCtx);
  EXPECT_EQ(longKey.find("w3\x1F"), std::string::npos);
  EXPECT_EQ(longKey.substr(0, 3), "w4\x1F");
  EXPECT_NE(longPrompt.find("w19 "), std::string::npos);
}

TEST(NeuralContextCacheTest, EvictsLeastRecentlyUsedEntriesAtCapacity) {
  auto predictor = std::make_shared<RecordingPredictor>();
  NeuralContextCache cache(predictor, /*capacity=*/2, /*initialEnabled=*/true);

  cache.prefetchAsync("k1", "p1");
  ASSERT_TRUE(waitForCacheKey(cache, "k1"));
  cache.prefetchAsync("k2", "p2");
  ASSERT_TRUE(waitForCacheKey(cache, "k2"));

  // 访问 k1 使其成为最近使用，随后写入 k3 应淘汰最久未用的 k2
  ASSERT_NE(cache.lookup("k1"), nullptr);
  cache.prefetchAsync("k3", "p3");
  ASSERT_TRUE(waitForCacheKey(cache, "k3"));

  EXPECT_EQ(cache.cacheSize(), 2u);
  EXPECT_NE(cache.lookup("k1"), nullptr);
  EXPECT_EQ(cache.lookup("k2"), nullptr);
  EXPECT_NE(cache.lookup("k3"), nullptr);
}

TEST(NeuralContextCacheTest, CoalescesPendingJobsAndDiscardsStaleGenerations) {
  auto predictor = std::make_shared<LatchPredictor>();
  predictor->setBlockedPrompt("p1");
  NeuralContextCache cache(predictor);

  // 1) 启动 p1 并等待工作线程进入阻塞状态
  cache.prefetchAsync("k1", "p1");
  predictor->waitForStarted("p1");

  // 2) 在 p1 执行期间快速触发 k2 与 k3，k3 应覆盖待办槽位 k2 并推进 generation
  cache.prefetchAsync("k2", "p2");
  cache.prefetchAsync("k3", "p3");

  // 3) 放行 k1：过期 generation 的 k1 不得污染缓存；跳过 k2；仅 k3 完成入库
  predictor->releaseBlocked();
  ASSERT_TRUE(waitForCacheKey(cache, "k3"));
  EXPECT_EQ(cache.lookup("k1"), nullptr);
  EXPECT_EQ(cache.lookup("k2"), nullptr);

  const auto calls = predictor->startedPrompts();
  EXPECT_EQ(calls.size(), 2u);
  EXPECT_EQ(calls[0], "p1");
  EXPECT_EQ(calls[1], "p3");
}

TEST(NeuralContextCacheTest, DestructorJoinsSafelyWhileWorkerIsActive) {
  auto predictor = std::make_shared<LatchPredictor>();
  predictor->setBlockedPrompt("hang");
  auto cache = std::make_unique<NeuralContextCache>(predictor);

  cache->prefetchAsync("hang_key", "hang");
  predictor->waitForStarted("hang");

  std::thread unblocker([predictor]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    predictor->releaseBlocked();
  });
  cache.reset();
  unblocker.join();
  SUCCEED();
}

TEST(NeuralContextCacheTest, LlamaPredictorDegradesSilentlyOnMissingOrCorruptFile) {
  const auto tempDir = std::filesystem::temp_directory_path() / "babel_llama_reranker_missing_test";
  std::error_code ec;
  std::filesystem::remove_all(tempDir, ec);
  std::filesystem::create_directories(tempDir, ec);

  {
    LlamaNeuralContextPredictor missing(tempDir / "nonexistent.gguf");
    EXPECT_FALSE(missing.isAvailable());
    EXPECT_TRUE(missing.modelName().empty());
    EXPECT_FALSE(missing.predictNextTokenProbs("我想").has_value());
  }

  const auto corruptPath = tempDir / "corrupt.gguf";
  {
    std::ofstream ofs(corruptPath, std::ios::binary);
    ofs << "NOT_GGUF_DATA";
  }
  {
    LlamaNeuralContextPredictor corrupt(corruptPath);
    EXPECT_FALSE(corrupt.isAvailable());
    EXPECT_FALSE(corrupt.predictNextTokenProbs("我想").has_value());
  }

  std::filesystem::remove_all(tempDir, ec);
}

TEST(NeuralContextCacheTest, LlamaPredictorRunsSinglePassPrefillOnRealQwen05BModel) {
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));
  const auto modelPath = babel::slowpath::ModelPaths::conventionalRerankerModelFilePath();
  LlamaNeuralContextPredictor predictor(modelPath);
  if (!predictor.isAvailable()) {
    GTEST_SKIP() << "本地未放置真实轻量重排模型（" << modelPath.string() << "），跳过真实 0.5B prefill 验证。";
  }

  EXPECT_EQ(predictor.modelName(), babel::slowpath::ModelPaths::kRerankerModelFileName);

  const auto cnSnap = predictor.predictNextTokenProbs("我想喝");
  ASSERT_TRUE(cnSnap.has_value());
  EXPECT_FALSE(cnSnap->pieceProbs.empty());
  double maxCnProb = 0.0;
  for (const auto &[piece, prob] : cnSnap->pieceProbs) {
    maxCnProb = std::max(maxCnProb, prob);
  }
  EXPECT_GT(maxCnProb, 0.01);

  const auto enSnap = predictor.predictNextTokenProbs("please send me ");
  ASSERT_TRUE(enSnap.has_value());
  EXPECT_FALSE(enSnap->pieceProbs.empty());
  double maxEnProb = 0.0;
  for (const auto &[piece, prob] : enSnap->pieceProbs) {
    maxEnProb = std::max(maxEnProb, prob);
  }
  EXPECT_GT(maxEnProb, 0.01);
}

}  // namespace
