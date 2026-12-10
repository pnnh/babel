#include "babel/src/fastpath/EnglishWordList.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <queue>
#include <unordered_set>

namespace babel::fastpath {

namespace {

std::string toLowerAscii(const std::string &input) {
  std::string result(input.size(), '\0');
  std::transform(input.begin(), input.end(), result.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return result;
}

/// 去除行尾 \r（兼容 CRLF 来源文件）与首尾空白；空行返回空字符串。
std::string trim(const std::string &line) {
  std::size_t begin = 0;
  std::size_t end = line.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(line[begin]))) {
    ++begin;
  }
  while (end > begin && std::isspace(static_cast<unsigned char>(line[end - 1]))) {
    --end;
  }
  return line.substr(begin, end - begin);
}

}  // namespace

void EnglishWordList::buildIndexFromEntries(std::vector<WordEntry> entries) {
  m_weights.clear();
  m_orderedWords.clear();
  m_nodes.clear();

  if (entries.empty()) {
    return;
  }

  std::sort(entries.begin(), entries.end(), [](const WordEntry &a, const WordEntry &b) {
    if (a.weight != b.weight) {
      return a.weight > b.weight;
    }
    return a.order < b.order;
  });

  m_nodes.emplace_back();  // root index 0
  m_weights.reserve(entries.size());
  m_orderedWords.reserve(entries.size());

  const std::size_t totalCount = entries.size();
  for (std::size_t idx = 0; idx < totalCount; ++idx) {
    const std::string &word = entries[idx].word;
    const double weight = entries[idx].weight;
    m_weights.emplace(word, weight);
    m_orderedWords.push_back(PrefixMatch{word, weight});

    int nodeIdx = 0;
    m_nodes[nodeIdx].minSubtreeWordIndex = std::min(m_nodes[nodeIdx].minSubtreeWordIndex, idx);
    for (char ch : word) {
      nodeIdx = getOrCreateChild(nodeIdx, ch);
      m_nodes[nodeIdx].minSubtreeWordIndex = std::min(m_nodes[nodeIdx].minSubtreeWordIndex, idx);
      if (m_nodes[nodeIdx].topIndices.size() < kCachedTopLimit) {
        m_nodes[nodeIdx].topIndices.push_back(idx);
      }
    }
    m_nodes[nodeIdx].isTerminal = true;
    m_nodes[nodeIdx].wordIndex = idx;
  }
}

void EnglishWordList::buildIndexFromUniqueWords(const std::vector<std::string> &uniqueWords) {
  std::vector<WordEntry> entries;
  entries.reserve(uniqueWords.size());
  const std::size_t totalCount = uniqueWords.size();
  for (std::size_t idx = 0; idx < totalCount; ++idx) {
    entries.push_back(WordEntry{uniqueWords[idx], static_cast<double>(totalCount - idx), idx});
  }
  buildIndexFromEntries(std::move(entries));
}

int EnglishWordList::findChild(int nodeIdx, char ch) const {
  if (nodeIdx < 0 || static_cast<std::size_t>(nodeIdx) >= m_nodes.size()) {
    return -1;
  }
  const auto &node = m_nodes[nodeIdx];
  if (ch >= 'a' && ch <= 'z') {
    return node.asciiChildren[static_cast<std::size_t>(ch - 'a')];
  }
  for (const auto &entry : node.extraChildren) {
    if (entry.first == ch) {
      return entry.second;
    }
  }
  return -1;
}

int EnglishWordList::getOrCreateChild(int nodeIdx, char ch) {
  const int existing = findChild(nodeIdx, ch);
  if (existing >= 0) {
    return existing;
  }
  const int newIdx = static_cast<int>(m_nodes.size());
  m_nodes.emplace_back();
  auto &parent = m_nodes[nodeIdx];
  if (ch >= 'a' && ch <= 'z') {
    parent.asciiChildren[static_cast<std::size_t>(ch - 'a')] = newIdx;
  } else {
    parent.extraChildren.emplace_back(ch, newIdx);
  }
  return newIdx;
}

// 已废弃全子树 DFS，由 queryByPrefix 内的分支定界 Top-K 堆遍历替代

EnglishWordList EnglishWordList::loadFromFile(const std::filesystem::path &path) {
  EnglishWordList result;
  std::ifstream in(path);
  if (!in.is_open()) {
    return result;
  }

  struct RawParsedRow {
    std::string word;
    bool hasExplicitWeight = false;
    double weight = 0.0;
    std::size_t order = 0;
  };

  std::vector<RawParsedRow> rawRows;
  bool anyExplicitWeight = false;
  std::size_t lineOrder = 0;
  std::string line;
  while (std::getline(in, line)) {
    const std::string trimmed = trim(line);
    if (trimmed.empty() || trimmed.front() == '#') {
      continue;
    }

    std::size_t splitPos = 0;
    while (splitPos < trimmed.size() && !std::isspace(static_cast<unsigned char>(trimmed[splitPos]))) {
      ++splitPos;
    }
    std::string word = toLowerAscii(trimmed.substr(0, splitPos));
    if (word.empty()) {
      continue;
    }

    bool hasWeight = false;
    double parsedWeight = 0.0;
    if (splitPos < trimmed.size()) {
      const std::string weightToken = trim(trimmed.substr(splitPos));
      if (!weightToken.empty()) {
        char *endPtr = nullptr;
        const double candidate = std::strtod(weightToken.c_str(), &endPtr);
        if (endPtr != weightToken.c_str() && *endPtr == '\0' && std::isfinite(candidate) && candidate > 0.0) {
          hasWeight = true;
          parsedWeight = candidate;
          anyExplicitWeight = true;
        }
      }
    }

    rawRows.push_back(RawParsedRow{std::move(word), hasWeight, parsedWeight, lineOrder++});
  }

  if (!anyExplicitWeight) {
    std::vector<std::string> uniqueWords;
    uniqueWords.reserve(rawRows.size());
    std::unordered_set<std::string> seen;
    for (auto &row : rawRows) {
      if (seen.insert(row.word).second) {
        uniqueWords.push_back(std::move(row.word));
      }
    }
    result.buildIndexFromUniqueWords(uniqueWords);
    return result;
  }

  std::unordered_map<std::string, WordEntry> deduped;
  deduped.reserve(rawRows.size());
  for (const auto &row : rawRows) {
    const double effWeight = row.hasExplicitWeight ? row.weight : 1.0;
    auto it = deduped.find(row.word);
    if (it == deduped.end()) {
      deduped.emplace(row.word, WordEntry{row.word, effWeight, row.order});
    } else if (effWeight > it->second.weight) {
      it->second.weight = effWeight;
      it->second.order = row.order;
    }
  }

  std::vector<WordEntry> entries;
  entries.reserve(deduped.size());
  for (auto &kv : deduped) {
    entries.push_back(std::move(kv.second));
  }
  result.buildIndexFromEntries(std::move(entries));
  return result;
}

bool EnglishWordList::contains(const std::string &token) const {
  if (token.empty()) {
    return false;
  }
  return m_weights.find(toLowerAscii(token)) != m_weights.end();
}

double EnglishWordList::wordWeight(const std::string &token) const {
  if (token.empty()) {
    return 0.0;
  }
  const auto it = m_weights.find(toLowerAscii(token));
  return it != m_weights.end() ? it->second : 0.0;
}

std::vector<EnglishWordList::PrefixMatch> EnglishWordList::queryByPrefix(const std::string &prefix,
                                                                         std::size_t maxResults,
                                                                         std::size_t maxOverreach) const {
  if (prefix.empty() || maxResults == 0 || m_nodes.empty()) {
    return {};
  }
  const std::string lowerPrefix = toLowerAscii(prefix);
  int nodeIdx = 0;
  for (char ch : lowerPrefix) {
    nodeIdx = findChild(nodeIdx, ch);
    if (nodeIdx < 0) {
      return {};
    }
  }

  // 下标升序等价于词频权重降序；使用容量上限为 maxResults 的最大堆执行分支定界剪枝
  std::priority_queue<std::size_t> worstBestHeap;
  const auto pushCandidate = [&](std::size_t wordIdx) {
    if (worstBestHeap.size() < maxResults) {
      worstBestHeap.push(wordIdx);
    } else if (wordIdx < worstBestHeap.top()) {
      worstBestHeap.pop();
      worstBestHeap.push(wordIdx);
    }
  };

  auto dfs = [&](auto &self, int curIdx, std::size_t depthBelowPrefix) -> void {
    if (curIdx < 0 || static_cast<std::size_t>(curIdx) >= m_nodes.size() || depthBelowPrefix > maxOverreach) {
      return;
    }
    const auto &node = m_nodes[curIdx];
    if (worstBestHeap.size() >= maxResults && node.minSubtreeWordIndex >= worstBestHeap.top()) {
      return;
    }
    if (node.isTerminal) {
      pushCandidate(node.wordIndex);
    }
    if (depthBelowPrefix >= maxOverreach) {
      return;
    }

    std::vector<std::pair<std::size_t, int>> orderedChildren;
    orderedChildren.reserve(26 + node.extraChildren.size());
    for (int childIdx : node.asciiChildren) {
      if (childIdx >= 0) {
        orderedChildren.emplace_back(m_nodes[childIdx].minSubtreeWordIndex, childIdx);
      }
    }
    for (const auto &entry : node.extraChildren) {
      if (entry.second >= 0) {
        orderedChildren.emplace_back(m_nodes[entry.second].minSubtreeWordIndex, entry.second);
      }
    }
    std::sort(orderedChildren.begin(), orderedChildren.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });

    for (const auto &[childMinIdx, childIdx] : orderedChildren) {
      if (worstBestHeap.size() >= maxResults && childMinIdx >= worstBestHeap.top()) {
        break;
      }
      self(self, childIdx, depthBelowPrefix + 1);
    }
  };

  dfs(dfs, nodeIdx, 0);

  std::vector<std::size_t> topIndices;
  topIndices.reserve(worstBestHeap.size());
  while (!worstBestHeap.empty()) {
    topIndices.push_back(worstBestHeap.top());
    worstBestHeap.pop();
  }
  std::sort(topIndices.begin(), topIndices.end());

  std::vector<PrefixMatch> results;
  results.reserve(topIndices.size());
  for (std::size_t idx : topIndices) {
    results.push_back(m_orderedWords[idx]);
  }
  return results;
}

EnglishWordList EnglishWordList::fromWords(const std::vector<std::string> &words) {
  EnglishWordList result;
  std::vector<std::string> uniqueWords;
  uniqueWords.reserve(words.size());
  std::unordered_set<std::string> seen;
  for (const auto &word : words) {
    const std::string trimmed = trim(word);
    if (trimmed.empty()) {
      continue;
    }
    std::string lower = toLowerAscii(trimmed);
    if (seen.insert(lower).second) {
      uniqueWords.push_back(std::move(lower));
    }
  }
  result.buildIndexFromUniqueWords(uniqueWords);
  return result;
}

}  // namespace babel::fastpath
