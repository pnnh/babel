#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "babel/src/fastpath/PinyinTrie.h"

namespace babel::fastpath {

/// 纯 C++ 免空格多字 Unigram 动态规划切分器（019-unspaced-dp-segmentation）。
class UnspacedDpSegmenter {
 public:
  /// 单条动态切分合成候选。
  struct SegmentCandidate {
    std::string surfaceForm;
    std::string spacedMatchedCode;
    double score = 0.0;
    double minPieceWeight = 0.0;
    double effectiveWeight = 1.0;
    std::size_t segmentCount = 0;
  };

  /// 动态切分输出集合与唯一性判定。
  struct SegmentResult {
    std::vector<SegmentCandidate> candidates;
    bool hasMultipleDistinctSurfaces = false;
  };

  /// 单片固定对数惩罚项（8105 最大单字权重约 1.54e7，ln(w+1) < 16.6，两字和 < 33.2；取 36.0 确保任意词块恒优于拆散两单字）。
  static constexpr double kSegmentPenalty = 36.0;
  static constexpr std::size_t kBeamWidth = 4;
  static constexpr std::size_t kDefaultMaxResults = 3;
  static constexpr std::size_t kMaxPinyinInputLength = 96;
  static constexpr std::size_t kMaxGwoyeuInputLength = 160;

  /// 基于前缀边执行 100% 首尾完整覆盖切分，仅返回 `segmentCount >= 2` 且按 `surfaceForm` 去重后的 Top-K 路径。
  static SegmentResult segment(const PinyinTrie &trie, std::string_view lowerToken,
                               std::size_t maxInputLength,
                               std::size_t maxResults = kDefaultMaxResults);
};

}  // namespace babel::fastpath
