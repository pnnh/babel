#include "babel/src/fastpath/EnglishWordList.h"

#include <algorithm>
#include <cctype>
#include <fstream>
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

void EnglishWordList::buildIndexFromUniqueWords(const std::vector<std::string> &uniqueWords) {
  m_weights.clear();
  m_orderedWords.clear();
  m_nodes.clear();

  if (uniqueWords.empty()) {
    return;
  }

  m_nodes.emplace_back();  // root index 0
  m_weights.reserve(uniqueWords.size());
  m_orderedWords.reserve(uniqueWords.size());

  const std::size_t totalCount = uniqueWords.size();
  for (std::size_t idx = 0; idx < totalCount; ++idx) {
    const std::string &word = uniqueWords[idx];
    const double weight = static_cast<double>(totalCount - idx);
    m_weights.emplace(word, weight);
    m_orderedWords.push_back(PrefixMatch{word, weight});

    int nodeIdx = 0;
    for (char ch : word) {
      nodeIdx = getOrCreateChild(nodeIdx, ch);
      if (m_nodes[nodeIdx].topIndices.size() < kCachedTopLimit) {
        m_nodes[nodeIdx].topIndices.push_back(idx);
      }
    }
    m_nodes[nodeIdx].isTerminal = true;
    m_nodes[nodeIdx].wordIndex = idx;
  }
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

void EnglishWordList::collectSubtreeWords(int nodeIdx, std::size_t depthBelowPrefix, std::size_t maxOverreach,
                                          std::vector<std::size_t> &outIndices) const {
  if (nodeIdx < 0 || static_cast<std::size_t>(nodeIdx) >= m_nodes.size() || depthBelowPrefix > maxOverreach) {
    return;
  }
  const auto &node = m_nodes[nodeIdx];
  if (node.isTerminal) {
    outIndices.push_back(node.wordIndex);
  }
  if (depthBelowPrefix >= maxOverreach) {
    return;
  }
  for (int childIdx : node.asciiChildren) {
    if (childIdx >= 0) {
      collectSubtreeWords(childIdx, depthBelowPrefix + 1, maxOverreach, outIndices);
    }
  }
  for (const auto &entry : node.extraChildren) {
    collectSubtreeWords(entry.second, depthBelowPrefix + 1, maxOverreach, outIndices);
  }
}

EnglishWordList EnglishWordList::loadFromFile(const std::filesystem::path &path) {
  EnglishWordList result;
  std::ifstream in(path);
  if (!in.is_open()) {
    return result;
  }
  std::vector<std::string> uniqueWords;
  std::unordered_set<std::string> seen;
  std::string line;
  while (std::getline(in, line)) {
    const std::string trimmed = trim(line);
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

  std::vector<std::size_t> allIndices;
  collectSubtreeWords(nodeIdx, 0, maxOverreach, allIndices);
  // 下标升序等价于词频权重降序
  std::sort(allIndices.begin(), allIndices.end());
  const std::size_t count = std::min(maxResults, allIndices.size());
  std::vector<PrefixMatch> results;
  results.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    results.push_back(m_orderedWords[allIndices[i]]);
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
