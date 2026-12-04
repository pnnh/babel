#include "babel/src/fastpath/UnspacedDpSegmenter.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace babel::fastpath {

namespace {

struct DpState {
  std::string surfaceForm;
  std::string spacedMatchedCode;
  double score = 0.0;
  double minPieceWeight = std::numeric_limits<double>::max();
  std::size_t segmentCount = 0;
};

bool compareStatesDesc(const DpState &a, const DpState &b) {
  if (a.score != b.score) {
    return a.score > b.score;
  }
  if (a.segmentCount != b.segmentCount) {
    return a.segmentCount < b.segmentCount;
  }
  if (a.minPieceWeight != b.minPieceWeight) {
    return a.minPieceWeight > b.minPieceWeight;
  }
  return a.surfaceForm < b.surfaceForm;
}

/// 按综合得分降序排列，并对相同 `surfaceForm` 去重保留最优路径（若限制 > 0 则截断至上限）。
std::vector<DpState> deduplicateAndPrune(std::vector<DpState> states, std::size_t limit) {
  std::sort(states.begin(), states.end(), compareStatesDesc);
  std::vector<DpState> out;
  out.reserve(limit > 0 ? std::min(limit, states.size()) : states.size());
  std::unordered_set<std::string> seenSurfaces;
  for (auto &state : states) {
    if (!seenSurfaces.insert(state.surfaceForm).second) {
      continue;
    }
    out.push_back(std::move(state));
    if (limit > 0 && out.size() >= limit) {
      break;
    }
  }
  return out;
}

}  // namespace

UnspacedDpSegmenter::SegmentResult UnspacedDpSegmenter::segment(const PinyinTrie &trie,
                                                                std::string_view lowerToken,
                                                                std::size_t maxInputLength,
                                                                std::size_t maxResults) {
  SegmentResult result;
  const std::size_t n = lowerToken.size();
  if (n < 2 || n > maxInputLength || maxResults == 0) {
    return result;
  }

  std::vector<std::vector<DpState>> dp(n + 1);
  dp[0].push_back(DpState{});

  for (std::size_t pos = 0; pos < n; ++pos) {
    if (pos > 0 && !dp[pos].empty()) {
      dp[pos] = deduplicateAndPrune(std::move(dp[pos]), kBeamWidth);
    }
    if (dp[pos].empty()) {
      continue;
    }

    const auto edges = trie.findPrefixEdges(lowerToken, pos, 3, 3);
    for (const auto &edge : edges) {
      // 跳过跨越整串 [0, n) 的单块边，避免与精确层条目重复且确保 segmentCount >= 2。
      if (pos == 0 && edge.endPos == n) {
        continue;
      }

      const std::string pieceCode(lowerToken.substr(pos, edge.endPos - pos));
      const auto expandPieces = [&](const std::vector<std::pair<std::string, double>> &pieces) {
        for (const auto &[pieceSurface, rawWeight] : pieces) {
          const double clampedWeight = std::max(0.0, rawWeight);
          const double pieceScore = std::log(clampedWeight + 1.0) - kSegmentPenalty;
          for (const auto &prev : dp[pos]) {
            DpState next;
            next.surfaceForm = prev.surfaceForm + pieceSurface;
            next.spacedMatchedCode =
                prev.spacedMatchedCode.empty() ? pieceCode : (prev.spacedMatchedCode + " " + pieceCode);
            next.score = prev.score + pieceScore;
            next.minPieceWeight = std::min(prev.minPieceWeight, clampedWeight);
            next.segmentCount = prev.segmentCount + 1;
            dp[edge.endPos].push_back(std::move(next));
          }
        }
      };

      expandPieces(edge.words);
      expandPieces(edge.chars);
    }
  }

  if (dp[n].empty()) {
    return result;
  }

  std::vector<DpState> multiSegmentStates;
  multiSegmentStates.reserve(dp[n].size());
  for (auto &state : dp[n]) {
    if (state.segmentCount >= 2) {
      multiSegmentStates.push_back(std::move(state));
    }
  }
  if (multiSegmentStates.empty()) {
    return result;
  }

  std::vector<DpState> deduped = deduplicateAndPrune(std::move(multiSegmentStates), 0);
  if (deduped.empty()) {
    return result;
  }

  // 在按 maxResults 截断之前判定是否存在多条互异汉字表面。
  result.hasMultipleDistinctSurfaces = (deduped.size() >= 2u);
  if (deduped.size() > maxResults) {
    deduped.resize(maxResults);
  }

  const double bestScore = deduped.front().score;
  result.candidates.reserve(deduped.size());
  for (auto &state : deduped) {
    SegmentCandidate cand;
    cand.surfaceForm = std::move(state.surfaceForm);
    cand.spacedMatchedCode = std::move(state.spacedMatchedCode);
    cand.score = state.score;
    cand.minPieceWeight = (state.minPieceWeight == std::numeric_limits<double>::max()) ? 0.0 : state.minPieceWeight;
    cand.effectiveWeight = std::max(0.01, 100.0 * std::exp(std::max(-20.0, cand.score - bestScore)));
    cand.segmentCount = state.segmentCount;
    result.candidates.push_back(std::move(cand));
  }
  return result;
}

}  // namespace babel::fastpath
