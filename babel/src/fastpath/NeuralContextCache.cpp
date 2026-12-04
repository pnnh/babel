#include "babel/src/fastpath/NeuralContextCache.h"

#include <algorithm>
#include <cctype>

namespace babel::fastpath {

namespace {

bool isAsciiAlphaNum(char ch) {
  const unsigned char uch = static_cast<unsigned char>(ch);
  return uch < 0x80 && std::isalnum(uch) != 0;
}

}  // namespace

NeuralContextCache::NeuralContextCache(std::shared_ptr<INeuralContextPredictor> predictor,
                                       std::size_t capacity, bool initialEnabled)
    : m_predictor(std::move(predictor)),
      m_capacity(std::max<std::size_t>(1, capacity)),
      m_enabled(initialEnabled) {
  if (m_predictor && m_predictor->isAvailable()) {
    m_workerThread = std::thread(&NeuralContextCache::workerLoop, this);
  }
}

NeuralContextCache::~NeuralContextCache() {
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stopping = true;
    ++m_latestGeneration;
    m_pendingJob.reset();
  }
  m_cv.notify_all();
  if (m_workerThread.joinable()) {
    m_workerThread.join();
  }
}

bool NeuralContextCache::isAvailable() const noexcept {
  return m_predictor && m_predictor->isAvailable();
}

std::string NeuralContextCache::modelName() const {
  return m_predictor ? m_predictor->modelName() : std::string{};
}

void NeuralContextCache::setEnabled(bool enabled) {
  const bool prev = m_enabled.exchange(enabled);
  if (prev != enabled && !enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_latestGeneration;
    m_pendingJob.reset();
  }
}

std::shared_ptr<const NeuralPredictionSnapshot> NeuralContextCache::lookup(
    const std::string &contextKey) const {
  if (!m_enabled.load() || !isAvailable() || contextKey.empty()) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(m_mutex);
  const auto it = m_cacheMap.find(contextKey);
  if (it == m_cacheMap.end()) {
    return nullptr;
  }
  // 命中时前移至 LRU 头部（仅在常量引用下修改 mutable 链表顺序，不破坏线程安全）
  m_lruList.splice(m_lruList.begin(), m_lruList, it->second);
  return it->second->second;
}

void NeuralContextCache::prefetchAsync(const std::string &contextKey, const std::string &promptText) {
  if (!m_enabled.load() || !isAvailable() || contextKey.empty() || promptText.empty()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_stopping) {
      return;
    }
    if (m_cacheMap.find(contextKey) != m_cacheMap.end()) {
      return;
    }
    if (m_pendingJob.has_value() && m_pendingJob->contextKey == contextKey) {
      return;
    }
    if (!m_pendingJob.has_value() && m_inFlightKey == contextKey) {
      return;
    }
    ++m_latestGeneration;
    m_pendingJob = PendingJob{contextKey, promptText, m_latestGeneration};
  }
  m_cv.notify_one();
}

void NeuralContextCache::clear() {
  std::lock_guard<std::mutex> lock(m_mutex);
  ++m_latestGeneration;
  m_pendingJob.reset();
  m_lruList.clear();
  m_cacheMap.clear();
}

std::size_t NeuralContextCache::cacheSize() const {
  std::lock_guard<std::mutex> lock(m_mutex);
  return m_cacheMap.size();
}

std::pair<std::string, std::string> NeuralContextCache::formatPromptAndKey(const ContextWindow &context) {
  const auto &tokens = context.precedingTokens;
  if (tokens.empty()) {
    return {{}, {}};
  }

  const std::size_t count = tokens.size();
  const std::size_t startIdx = (count > kMaxContextTokens) ? (count - kMaxContextTokens) : 0;

  std::string key;
  std::string prompt;
  for (std::size_t i = startIdx; i < count; ++i) {
    const std::string &tok = tokens[i];
    if (tok.empty()) {
      continue;
    }
    if (!key.empty()) {
      key.push_back('\x1F');
    }
    key += tok;

    if (!prompt.empty() && isAsciiAlphaNum(prompt.back()) && isAsciiAlphaNum(tok.front())) {
      prompt.push_back(' ');
    }
    prompt += tok;
  }

  if (!prompt.empty() && isAsciiAlphaNum(prompt.back())) {
    prompt.push_back(' ');
  }
  return {std::move(key), std::move(prompt)};
}

void NeuralContextCache::workerLoop() {
  while (true) {
    PendingJob job;
    {
      std::unique_lock<std::mutex> lock(m_mutex);
      m_cv.wait(lock, [this]() { return m_stopping || m_pendingJob.has_value(); });
      if (m_stopping) {
        return;
      }
      job = std::move(*m_pendingJob);
      m_pendingJob.reset();
      m_inFlightKey = job.contextKey;
    }

    std::optional<NeuralPredictionSnapshot> predicted;
    try {
      predicted = m_predictor->predictNextTokenProbs(job.promptText);
    } catch (...) {
      predicted.reset();
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_inFlightKey.clear();
    if (m_stopping || !m_enabled.load() || !predicted.has_value() || job.generation != m_latestGeneration) {
      continue;
    }

    predicted->contextKey = job.contextKey;
    auto sharedSnap = std::make_shared<const NeuralPredictionSnapshot>(std::move(*predicted));

    const auto existingIt = m_cacheMap.find(job.contextKey);
    if (existingIt != m_cacheMap.end()) {
      existingIt->second->second = std::move(sharedSnap);
      m_lruList.splice(m_lruList.begin(), m_lruList, existingIt->second);
      continue;
    }

    m_lruList.emplace_front(job.contextKey, std::move(sharedSnap));
    m_cacheMap.emplace(job.contextKey, m_lruList.begin());
    while (m_lruList.size() > m_capacity) {
      const auto &oldest = m_lruList.back();
      m_cacheMap.erase(oldest.first);
      m_lruList.pop_back();
    }
  }
}

}  // namespace babel::fastpath
