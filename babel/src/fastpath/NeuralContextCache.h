#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>

#include "babel/src/fastpath/ContextReranker.h"
#include "babel/src/fastpath/NeuralContextPredictor.h"

namespace babel::fastpath {

/// 词边界后台异步预计算 + 严格零跳变 LRU 语境概率缓存（016-neural-context-reranker）：
/// - 单工作线程安全生命周期（析构时唤醒并 `join()`）；
/// - 最新待办槽位覆盖（coalescing）与单调 `generation` 丢弃过期预测结果；
/// - UI 主线程击键仅通过 `lookup()` 做 O(1) 非阻塞内存查表，后台完成绝不触发界面刷新跳变。
class NeuralContextCache {
 public:
  static constexpr std::size_t kDefaultCacheCapacity = 32;
  static constexpr std::size_t kMaxContextTokens = 16;

  explicit NeuralContextCache(std::shared_ptr<INeuralContextPredictor> predictor,
                              std::size_t capacity = kDefaultCacheCapacity,
                              bool initialEnabled = true);
  ~NeuralContextCache();

  NeuralContextCache(const NeuralContextCache &) = delete;
  NeuralContextCache &operator=(const NeuralContextCache &) = delete;

  bool isAvailable() const noexcept;
  std::string modelName() const;
  bool isEnabled() const noexcept { return m_enabled.load(); }
  void setEnabled(bool enabled);

  /// 纯内存 O(1) 只读查找；关闭/不可用/空键/未命中时立即返回 `nullptr`。
  std::shared_ptr<const NeuralPredictionSnapshot> lookup(const std::string &contextKey) const;

  /// 请求后台异步预热给定 `(contextKey, promptText)`。若已命中、不可用或开关关闭则为空操作；
  /// 快速连打时覆盖待办槽位并递增 generation，避免队列堆积与过期污染。
  void prefetchAsync(const std::string &contextKey, const std::string &promptText);

  void clear();
  std::size_t cacheSize() const;

  /// 从 `ContextWindow` 提取最近至多 16 个有效前驱词元，构造 `(contextKey, promptText)`。
  static std::pair<std::string, std::string> formatPromptAndKey(const ContextWindow &context);

 private:
  struct PendingJob {
    std::string contextKey;
    std::string promptText;
    std::uint64_t generation = 0;
  };

  using LruEntry = std::pair<std::string, std::shared_ptr<const NeuralPredictionSnapshot>>;
  using LruList = std::list<LruEntry>;

  void workerLoop();

  std::shared_ptr<INeuralContextPredictor> m_predictor;
  std::size_t m_capacity;
  std::atomic<bool> m_enabled{true};

  mutable std::mutex m_mutex;
  std::condition_variable m_cv;
  bool m_stopping = false;
  std::uint64_t m_latestGeneration = 0;
  std::optional<PendingJob> m_pendingJob;
  std::string m_inFlightKey;

  mutable LruList m_lruList;
  std::unordered_map<std::string, LruList::iterator> m_cacheMap;
  std::thread m_workerThread;
};

}  // namespace babel::fastpath
