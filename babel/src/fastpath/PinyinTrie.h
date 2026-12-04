#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "babel/src/fastpath/DictionarySchema.h"

namespace babel::fastpath {

/// 全拼前缀 Trie（支持精确查询与限深渐进前缀查询，按词频权重降序返回）。
class PinyinTrie {
 public:
  /// 单条拼音命中结果（携带完整匹配拼音键及单字/词组标记）。
  struct TrieMatch {
    std::string surfaceForm;
    std::string matchedPinyin;
    double weight = 0.0;
    bool exactLengthMatch = true;
    bool isSingleChar = false;
  };

  /// 分离的单字/词组渐进前缀查询结果（013 方案 B 分类排序使用）。
  struct PrefixSplitResult {
    std::vector<TrieMatch> singleChars;
    std::vector<TrieMatch> multiWords;
  };

  /// 全拼渐进前缀默认最大溢出深度（候选全拼长度 <= 输入长度 + 6）。
  static constexpr std::size_t kDefaultPrefixOverreach = 6;

  PinyinTrie();
  ~PinyinTrie();

  /// 由词典条目构建索引（覆盖式重建）。
  void build(const std::vector<DictionaryEntry> &entries);

  /// 全拼精确/前缀匹配，按权重降序返回。
  std::vector<TrieMatch> queryByFullPinyin(const std::string &pinyin, std::size_t maxResults = 90,
                                           std::size_t maxOverreach = kDefaultPrefixOverreach) const;

  /// 仅检索真前缀（depthBelowPrefix >= 1 且 <= maxOverreach），分别返回单字 Top-K 与词组 Top-K。
  PrefixSplitResult queryPrefixSplit(const std::string &pinyin, std::size_t maxChars, std::size_t maxWords,
                                     std::size_t maxOverreach = kDefaultPrefixOverreach) const;

  /// 精确全拼匹配（maxOverreach = 0，仅返回全拼长度与查询串完全一致的词条，按词频权重降序排列）。
  std::vector<TrieMatch> queryExactFullPinyin(const std::string &pinyin, std::size_t maxResults = 90) const;

 private:
  struct TrieNode {
    std::unordered_map<char, std::unique_ptr<TrieNode>> children;
    std::vector<std::pair<std::string, double>> charCandidates;  ///< 单字 (surfaceForm, frequencyWeight)
    std::vector<std::pair<std::string, double>> wordCandidates;  ///< 词组 (surfaceForm, frequencyWeight)
    double maxCharSubtreeWeight = -1.0;
    double maxWordSubtreeWeight = -1.0;
    double maxTotalSubtreeWeight = -1.0;
  };

  static void insert(TrieNode *root, const std::string &key, const std::string &surfaceForm, double weight);
  static void finalizeNode(TrieNode *node);
  const TrieNode *findNode(const std::string &prefix) const;

  std::unique_ptr<TrieNode> m_fullRoot;
};

}  // namespace babel::fastpath
