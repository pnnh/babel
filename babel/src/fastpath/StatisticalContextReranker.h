#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "babel/src/fastpath/ContextReranker.h"
#include "babel/src/fastpath/UserLexiconStore.h"

namespace babel::fastpath {

/// 基于统计搭配（个人二元/一元 + 可选静态二元先验）与 30 天时间衰减的上下文同步重排器（015 路线 1）。
/// - 冷启动（当前候选全 0 统计信号）直接早退，100% 保持 013 方案 B 静态排序与首页跨类配额；
/// - 达到门槛时执行“选项 B”有门槛跨类浮升（二元优先，最多浮升 3 项至列表前列）；
/// - 未浮升候选严格维持原方案 B 同源区段及首页配额结构，同段内按上下文得分稳定微调。
class StatisticalContextReranker final : public IContextReranker {
 public:
  static constexpr double kBigramPromoteThreshold = 0.8;
  static constexpr double kStaticPromoteThreshold = 1.0;
  static constexpr double kUnigramPromoteThreshold = 1.8;
  static constexpr std::size_t kMaxPromotedCandidates = 3;

  explicit StatisticalContextReranker(std::shared_ptr<const UserLexiconStore> store);

  void rerank(const ContextWindow &context, std::vector<CandidateEntry> &candidates) const override;

 private:
  std::shared_ptr<const UserLexiconStore> m_store;
};

}  // namespace babel::fastpath
