#pragma once

#include <string>
#include <vector>

#include "babel/src/fastpath/PinyinLattice.h"

namespace babel::fastpath {

/// 上下文窗口：保存活跃词元左侧按出现顺序排列的有效非标点/非数字词元（UTF-8）。
/// 中文取已选或原词文本，英文保留文本；由 015 统计重排与后续 016 神经重排共用。
struct ContextWindow {
  std::vector<std::string> precedingTokens;

  /// 返回紧邻前驱词元（`precedingTokens` 末元素），空上下文时返回空字符串。
  std::string immediatePrevToken() const {
    return precedingTokens.empty() ? std::string{} : precedingTokens.back();
  }
};

/// 统一上下文候选重排抽象接口（015 路线 1 与后续 016 路线 2 共享）。
class IContextReranker {
 public:
  virtual ~IContextReranker() = default;

  /// 根据 `context` 对当前锚定词元的 `candidates` 原地重排并更新 `normalizedWeight`。
  /// 实现者严禁修改 `surfaceForm`、`displayText`、`rawWeight` 或 `source`。
  virtual void rerank(const ContextWindow &context,
                      std::vector<CandidateEntry> &candidates) const = 0;
};

}  // namespace babel::fastpath
