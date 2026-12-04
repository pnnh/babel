#include "babel/src/fastpath/StatisticalContextReranker.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace babel::fastpath {

StatisticalContextReranker::StatisticalContextReranker(std::shared_ptr<const UserLexiconStore> store)
    : m_store(std::move(store)) {}

void StatisticalContextReranker::rerank(const ContextWindow &context,
                                        std::vector<CandidateEntry> &candidates) const {
  if (!m_store || candidates.size() <= 1) {
    return;
  }

  struct CandidateMetrics {
    double score = 0.0;
    bool hasBigram = false;
    bool canPromote = false;
  };

  const std::string prevToken = context.immediatePrevToken();
  const std::size_t n = candidates.size();
  std::vector<CandidateMetrics> metrics(n);
  bool anySignal = false;

  for (std::size_t i = 0; i < n; ++i) {
    const std::string target = candidates[i].surfaceForm.toUtf8().toStdString();
    const double u = m_store->queryUnigram(target);
    const double b = prevToken.empty() ? 0.0 : m_store->queryBigram(prevToken, target);
    const double s = prevToken.empty() ? 0.0 : m_store->queryStaticBigram(prevToken, target);

    if (u > 0.0 || b > 0.0 || s > 0.0) {
      anySignal = true;
    }

    metrics[i].score = 10.0 * std::log1p(b) + 4.0 * std::log1p(s) + 3.0 * std::log1p(u);
    metrics[i].hasBigram = (b > 0.0 || s > 0.0);
    metrics[i].canPromote =
        (b >= kBigramPromoteThreshold || s >= kStaticPromoteThreshold || u >= kUnigramPromoteThreshold);
  }

  // 冷启动零扰动早退：无任何个人记忆或静态搭配命中时，逐元素保持 013 方案 B 结果与权重不变
  if (!anySignal) {
    return;
  }

  std::vector<std::size_t> promotedIndices;
  promotedIndices.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    if (metrics[i].canPromote) {
      promotedIndices.push_back(i);
    }
  }

  std::sort(promotedIndices.begin(), promotedIndices.end(), [&](std::size_t a, std::size_t b) {
    if (metrics[a].hasBigram != metrics[b].hasBigram) {
      return metrics[a].hasBigram > metrics[b].hasBigram;
    }
    if (metrics[a].score != metrics[b].score) {
      return metrics[a].score > metrics[b].score;
    }
    return a < b;
  });

  if (promotedIndices.size() > kMaxPromotedCandidates) {
    promotedIndices.resize(kMaxPromotedCandidates);
  }

  std::vector<bool> isPromoted(n, false);
  for (const std::size_t idx : promotedIndices) {
    isPromoted[idx] = true;
  }

  std::vector<std::size_t> remainingIndices;
  remainingIndices.reserve(n - promotedIndices.size());
  for (std::size_t i = 0; i < n; ++i) {
    if (!isPromoted[i]) {
      remainingIndices.push_back(i);
    }
  }

  // 未达跨类门槛的候选保持原方案 B 连续同源区段（兼顾首页 3:3:3 配额与第 2 页+ 连续性），
  // 仅在每个连续同源区段内部按 contextScore 降序做稳定微调。
  std::size_t runBegin = 0;
  while (runBegin < remainingIndices.size()) {
    const auto runSource = candidates[remainingIndices[runBegin]].source;
    std::size_t runEnd = runBegin + 1;
    while (runEnd < remainingIndices.size() && candidates[remainingIndices[runEnd]].source == runSource) {
      ++runEnd;
    }
    if (runEnd - runBegin > 1) {
      std::stable_sort(remainingIndices.begin() + static_cast<std::ptrdiff_t>(runBegin),
                       remainingIndices.begin() + static_cast<std::ptrdiff_t>(runEnd),
                       [&](std::size_t a, std::size_t b) { return metrics[a].score > metrics[b].score; });
    }
    runBegin = runEnd;
  }

  std::vector<CandidateEntry> reordered;
  reordered.reserve(n);
  std::vector<double> effWeights;
  effWeights.reserve(n);
  double totalEffWeight = 0.0;

  const auto appendIdx = [&](std::size_t idx) {
    CandidateEntry entry = candidates[idx];
    const double eff = std::max(1e-6, entry.rawWeight) * (1.0 + metrics[idx].score);
    totalEffWeight += eff;
    effWeights.push_back(eff);
    reordered.push_back(std::move(entry));
  };

  for (const std::size_t idx : promotedIndices) {
    appendIdx(idx);
  }
  for (const std::size_t idx : remainingIndices) {
    appendIdx(idx);
  }

  if (totalEffWeight <= 0.0) {
    totalEffWeight = 1.0;
  }
  for (std::size_t i = 0; i < n; ++i) {
    reordered[i].normalizedWeight = effWeights[i] / totalEffWeight;
  }

  candidates = std::move(reordered);
}

}  // namespace babel::fastpath
