#include "babel/src/fastpath/HybridContextReranker.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace babel::fastpath {

HybridContextReranker::HybridContextReranker(std::shared_ptr<const UserLexiconStore> store,
                                             std::shared_ptr<const NeuralContextCache> cache)
    : m_store(std::move(store)), m_cache(std::move(cache)) {}

void HybridContextReranker::rerank(const ContextWindow &context,
                                   std::vector<CandidateEntry> &candidates) const {
  if (candidates.size() <= 1) {
    return;
  }

  std::shared_ptr<const NeuralPredictionSnapshot> snapshot;
  if (m_cache && m_cache->isEnabled() && m_cache->isAvailable() && !context.precedingTokens.empty()) {
    const auto [ctxKey, prompt] = NeuralContextCache::formatPromptAndKey(context);
    (void)prompt;
    snapshot = m_cache->lookup(ctxKey);
  }

  if (!m_store && !snapshot) {
    return;
  }

  struct CandidateMetrics {
    double score = 0.0;
    int priorityTier = 0;  // 2=用户二元习惯, 1=静态二元/强神经语义, 0=强一元个人偏好
    bool canPromote = false;
  };

  const std::string prevToken = context.immediatePrevToken();
  const std::size_t n = candidates.size();
  std::vector<CandidateMetrics> metrics(n);
  bool anySignal = false;

  for (std::size_t i = 0; i < n; ++i) {
    const std::string target = candidates[i].surfaceForm.toUtf8().toStdString();
    const double u = m_store ? m_store->queryUnigram(target) : 0.0;
    const double b = (m_store && !prevToken.empty()) ? m_store->queryBigram(prevToken, target) : 0.0;
    const double s =
        (m_store && !prevToken.empty()) ? m_store->queryStaticBigram(prevToken, target) : 0.0;

    const double p = snapshot ? snapshot->scoreForSurface(target) : 0.0;
    const double statScore = 10.0 * std::log1p(b) + 4.0 * std::log1p(s) + 3.0 * std::log1p(u);
    const double neuralScore =
        (p >= kNeuralMinSignalProb) ? std::min(kMaxNeuralScore, 6.0 * std::log1p(p / 0.02)) : 0.0;

    if (u > 0.0 || b > 0.0 || s > 0.0 || neuralScore > 0.0) {
      anySignal = true;
    }

    metrics[i].score = statScore + neuralScore;
    metrics[i].canPromote = (b >= kBigramPromoteThreshold || s >= kStaticPromoteThreshold ||
                             u >= kUnigramPromoteThreshold || p >= kNeuralPromoteProbThreshold);
    if (b >= kBigramPromoteThreshold) {
      metrics[i].priorityTier = 2;
    } else if (s >= kStaticPromoteThreshold || p >= kNeuralPromoteProbThreshold) {
      metrics[i].priorityTier = 1;
    } else {
      metrics[i].priorityTier = 0;
    }
  }

  // 冷启动零扰动早退：全 0 信号（或缓存未命中/开关关闭且无个人历史）逐元素维持原 013 基线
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
    if (metrics[a].priorityTier != metrics[b].priorityTier) {
      return metrics[a].priorityTier > metrics[b].priorityTier;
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

  // 非浮升项保留连续同源区段结构（兼顾首页 3:3:3 配额与第 2 页+ 连续性），仅在段内微调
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
