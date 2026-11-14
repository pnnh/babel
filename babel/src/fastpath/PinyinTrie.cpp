#include "babel/src/fastpath/PinyinTrie.h"

#include <algorithm>
#include <limits>

namespace babel::fastpath {

namespace {
/// bugfix: english-word-pinyin-misdetection 候选方向 2 —— 全拼前缀查询允许的最大
/// "溢出深度"（命中词条全拼长度 - 查询串长度）。assessment.md 确认 `want`
/// （4 字母）前缀命中 "万台"（全拼 "wantai"，6 字母，溢出 2）是报告现象的实际成
/// 因；设为 1 可过滤掉该类"查询串恰为更长词条前缀"的碰撞，同时仍保留"查询串
/// 与词条全拼仅差 1 个尾随字符"这一相对宽松场景的完成式建议（如用户习惯性少打
/// 最后一个音节字母的场景），具体数值已用 `FastCorrectorTest.cpp`/
/// `FastCorrectorRealDictionaryPerformanceTest.cpp` 正例回归验证不影响既有召回。
/// 全拼前缀查询允许的最大溢出深度
constexpr std::size_t kMaxFullPinyinPrefixOverreach = 1;
/// 简拼前缀查询允许的最大溢出深度：设为 1 可避免单字母查询（如 'n'/'w'）遍历数十万节点的整棵多字词子树
constexpr std::size_t kMaxAbbrevPrefixOverreach = 1;
}  // namespace

PinyinTrie::PinyinTrie() : m_fullRoot(std::make_unique<TrieNode>()), m_abbrevRoot(std::make_unique<TrieNode>()) {}

PinyinTrie::~PinyinTrie() = default;

void PinyinTrie::insert(TrieNode *root, const std::string &key, const std::string &surfaceForm, double weight) {
  if (key.empty()) {
    return;
  }
  TrieNode *node = root;
  for (const char ch : key) {
    auto &child = node->children[ch];
    if (!child) {
      child = std::make_unique<TrieNode>();
    }
    node = child.get();
  }
  node->candidates.emplace_back(surfaceForm, weight);
}

void PinyinTrie::sortNodeCandidates(TrieNode *node) {
  if (!node) {
    return;
  }
  if (node->candidates.size() > 1) {
    std::sort(node->candidates.begin(), node->candidates.end(),
              [](const auto &a, const auto &b) { return a.second > b.second; });
  }
  for (auto &[ch, child] : node->children) {
    sortNodeCandidates(child.get());
  }
}

void PinyinTrie::build(const std::vector<DictionaryEntry> &entries) {
  m_fullRoot = std::make_unique<TrieNode>();
  m_abbrevRoot = std::make_unique<TrieNode>();
  for (const auto &entry : entries) {
    if (!entry.pinyinFull.empty()) {
      insert(m_fullRoot.get(), entry.pinyinFull, entry.surfaceForm, entry.frequencyWeight);
    }
    if (!entry.pinyinAbbrev.empty()) {
      insert(m_abbrevRoot.get(), entry.pinyinAbbrev, entry.surfaceForm, entry.frequencyWeight);
    }
  }
  // 预排序每个节点候选，使精确查询达到 O(maxResults) 零全量排序开销
  sortNodeCandidates(m_fullRoot.get());
  sortNodeCandidates(m_abbrevRoot.get());
}

/// 深度优先收集某子树下的候选词，`depthBelowPrefix` 为当前节点相对"查询串匹配
/// 完成时所在节点"的下探深度（0 表示恰好在该节点上精确命中，即
/// `exactLengthMatch=true`）。`maxOverreach` 为允许的最大下探深度；由于各节点已预先
/// 按词频降序排列，单节点最多采集前 `maxResultsPerNode` 条即可保证全局 Top-K 无损。
void PinyinTrie::collectCandidates(const TrieNode *node, std::size_t depthBelowPrefix, std::size_t maxOverreach,
                                   std::size_t maxResultsPerNode, std::vector<TrieMatch> *out) {
  if (depthBelowPrefix <= maxOverreach) {
    const std::size_t limit = std::min(maxResultsPerNode, node->candidates.size());
    for (std::size_t i = 0; i < limit; ++i) {
      const auto &[surfaceForm, weight] = node->candidates[i];
      out->push_back(TrieMatch{surfaceForm, weight, depthBelowPrefix == 0});
    }
  }
  if (depthBelowPrefix >= maxOverreach) {
    return;
  }
  for (const auto &[ch, child] : node->children) {
    collectCandidates(child.get(), depthBelowPrefix + 1, maxOverreach, maxResultsPerNode, out);
  }
}

std::vector<PinyinTrie::TrieMatch> PinyinTrie::queryPrefix(const TrieNode *root, const std::string &prefix,
                                                             std::size_t maxResults, std::size_t maxOverreach) {
  if (maxResults == 0) {
    return {};
  }
  const TrieNode *node = root;
  for (const char ch : prefix) {
    const auto it = node->children.find(ch);
    if (it == node->children.end()) {
      return {};
    }
    node = it->second.get();
  }

  // maxOverreach == 0 且节点已预排序：直接切片返回，无需子树遍历或重排序
  if (maxOverreach == 0) {
    const std::size_t limit = std::min(maxResults, node->candidates.size());
    std::vector<TrieMatch> direct;
    direct.reserve(limit);
    for (std::size_t i = 0; i < limit; ++i) {
      const auto &[surfaceForm, weight] = node->candidates[i];
      direct.push_back(TrieMatch{surfaceForm, weight, true});
    }
    return direct;
  }

  std::vector<TrieMatch> gathered;
  collectCandidates(node, 0, maxOverreach, maxResults, &gathered);
  std::sort(gathered.begin(), gathered.end(),
            [](const TrieMatch &a, const TrieMatch &b) { return a.weight > b.weight; });
  if (gathered.size() > maxResults) {
    gathered.resize(maxResults);
  }
  return gathered;
}

std::vector<PinyinTrie::TrieMatch> PinyinTrie::queryByFullPinyin(const std::string &pinyin,
                                                                  std::size_t maxResults) const {
  return queryPrefix(m_fullRoot.get(), pinyin, maxResults, kMaxFullPinyinPrefixOverreach);
}

std::vector<PinyinTrie::TrieMatch> PinyinTrie::queryByAbbrev(const std::string &abbrev,
                                                              std::size_t maxResults) const {
  return queryPrefix(m_abbrevRoot.get(), abbrev, maxResults, kMaxAbbrevPrefixOverreach);
}

std::vector<PinyinTrie::TrieMatch> PinyinTrie::queryExactFullPinyin(const std::string &pinyin,
                                                                    std::size_t maxResults) const {
  return queryPrefix(m_fullRoot.get(), pinyin, maxResults, 0);
}

std::vector<PinyinTrie::TrieMatch> PinyinTrie::queryExactAbbrev(const std::string &abbrev,
                                                                std::size_t maxResults) const {
  return queryPrefix(m_abbrevRoot.get(), abbrev, maxResults, 0);
}

}  // namespace babel::fastpath
