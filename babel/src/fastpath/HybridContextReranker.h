#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "babel/src/fastpath/ContextReranker.h"
#include "babel/src/fastpath/NeuralContextCache.h"
#include "babel/src/fastpath/StatisticalContextReranker.h"
#include "babel/src/fastpath/UserLexiconStore.h"

namespace babel::fastpath {

/// 路线 1 统计记忆 + 路线 2 轻量神经语义融合上下文重排器（016-neural-context-reranker）：
/// - 击键刷新候选时仅做 O(1) 同步缓存查询，绝不阻塞等待推理；
/// - 个人明确二元习惯（单次点击 `statScore ≈ 9.01 > kMaxNeuralScore = 7.5`，且 `tier = 2`）
///   恒优先于通用神经语义先验；
/// - 开关关闭、模型不可用或缓存未命中时完全退化等价于 `StatisticalContextReranker`。
class HybridContextReranker final : public IContextReranker {
 public:
  static constexpr double kBigramPromoteThreshold = StatisticalContextReranker::kBigramPromoteThreshold;
  static constexpr double kStaticPromoteThreshold = StatisticalContextReranker::kStaticPromoteThreshold;
  static constexpr double kUnigramPromoteThreshold = StatisticalContextReranker::kUnigramPromoteThreshold;
  static constexpr double kNeuralMinSignalProb = 0.005;
  static constexpr double kNeuralPromoteProbThreshold = 0.03;
  static constexpr double kMaxNeuralScore = 7.5;
  static constexpr std::size_t kMaxPromotedCandidates = 3;

  HybridContextReranker(std::shared_ptr<const UserLexiconStore> store,
                        std::shared_ptr<const NeuralContextCache> cache);

  void rerank(const ContextWindow &context, std::vector<CandidateEntry> &candidates) const override;

 private:
  std::shared_ptr<const UserLexiconStore> m_store;
  std::shared_ptr<const NeuralContextCache> m_cache;
};

}  // namespace babel::fastpath
