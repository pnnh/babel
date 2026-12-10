#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace babel::fastpath {

/// 高频英文常用词表及限深词频前缀 Trie。
///
/// 数据来源：随包分发的 `babel/content/dictionaries/common-english-words.txt`
/// （支持两列 `word<TAB>weight` 真实词频权重与 `#` 注释行，同时 100% 向后兼容纯单列 `word` 格式）。
class EnglishWordList {
 public:
  struct PrefixMatch {
    std::string word;
    double weight = 0.0;
  };

  /// 英文渐进前缀默认最大溢出深度（候选单词长度 <= 前缀长度 + 6）。
  static constexpr std::size_t kDefaultMaxPrefixOverreach = 6;

  EnglishWordList() = default;

  /// 从纯文本文件加载词表（支持 `word<TAB>weight` 两列真实词频与 `#` 注释行，兼容纯单列 `word`，大小写不敏感）。
  /// 文件不存在/无法打开时返回空词表。
  static EnglishWordList loadFromFile(const std::filesystem::path &path);

  /// 从内存中的词条列表构建（按列表出现顺序映射为递减词频权重，大小写不敏感）。
  static EnglishWordList fromWords(const std::vector<std::string> &words);

  /// 大小写不敏感精确查询：`token` 是否命中词表。
  bool contains(const std::string &token) const;

  /// 查询词条的词频权重；未命中返回 0.0。
  double wordWeight(const std::string &token) const;

  /// 按前缀（大小写不敏感）返回最多 `maxResults` 个高频英文补全词条，
  /// 仅收集长度 <= `prefix.size() + maxOverreach` 的合规候选，按权重降序排列。
  /// 前缀为空或未命中任何词条时返回空列表。
  std::vector<PrefixMatch> queryByPrefix(const std::string &prefix, std::size_t maxResults = 9,
                                         std::size_t maxOverreach = kDefaultMaxPrefixOverreach) const;

  /// 已加载的去重词条数量，供诊断日志与测试使用。
  std::size_t size() const { return m_weights.size(); }

 private:
  struct TrieNode {
    std::array<int, 26> asciiChildren{};
    std::vector<std::pair<char, int>> extraChildren;
    std::vector<std::size_t> topIndices;
    bool isTerminal = false;
    std::size_t wordIndex = 0;

    TrieNode() { asciiChildren.fill(-1); }
  };

  struct WordEntry {
    std::string word;
    double weight = 0.0;
    std::size_t order = 0;
  };

  static constexpr std::size_t kCachedTopLimit = 16;

  void buildIndexFromUniqueWords(const std::vector<std::string> &uniqueWords);
  void buildIndexFromEntries(std::vector<WordEntry> entries);
  int findChild(int nodeIdx, char ch) const;
  int getOrCreateChild(int nodeIdx, char ch);
  void collectSubtreeWords(int nodeIdx, std::size_t depthBelowPrefix, std::size_t maxOverreach,
                           std::vector<std::size_t> &outIndices) const;

  std::unordered_map<std::string, double> m_weights;
  std::vector<PrefixMatch> m_orderedWords;
  std::vector<TrieNode> m_nodes;
};

}  // namespace babel::fastpath
