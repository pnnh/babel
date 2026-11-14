#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace babel::fastpath {

/// 高频英文常用词表及词频序前缀 Trie（specs/007 & specs/010）。
///
/// 背景：`FastCorrector::looksLikeLatin()` 判定为真的 token 若命中英文常用词，
/// 在 specs/007 / 010 混合输入架构下需保留英文候选并置顶（rank 0），同时保留拼音
/// 同串候选供数字键纠偏；此外，当用户输入英文前缀（长度 >= 2）时，可通过
/// `queryByPrefix()` 返回按词频降序排列的英文补全候选。
///
/// 数据来源：随包分发的 `babel/content/dictionaries/common-english-words.txt`
/// （按词频从高到低排列，保留首次出现顺序映射为降序权重）。
class EnglishWordList {
 public:
  struct PrefixMatch {
    std::string word;
    double weight = 0.0;
  };

  EnglishWordList() = default;

  /// 从纯文本文件加载词表（每行一个英文单词，忽略空行，大小写不敏感）。
  /// 文件不存在/无法打开时返回空词表。
  static EnglishWordList loadFromFile(const std::filesystem::path &path);

  /// 从内存中的词条列表构建（按列表出现顺序映射为递减词频权重，大小写不敏感）。
  static EnglishWordList fromWords(const std::vector<std::string> &words);

  /// 大小写不敏感精确查询：`token` 是否命中词表。
  bool contains(const std::string &token) const;

  /// 查询词条的词频权重；未命中返回 0.0。
  double wordWeight(const std::string &token) const;

  /// 按前缀（大小写不敏感）返回最多 `maxResults` 个高频英文补全词条，按权重降序排列。
  /// 前缀为空或未命中任何词条时返回空列表。
  std::vector<PrefixMatch> queryByPrefix(const std::string &prefix,
                                         std::size_t maxResults = 9) const;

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

  static constexpr std::size_t kCachedTopLimit = 16;

  void buildIndexFromUniqueWords(const std::vector<std::string> &uniqueWords);
  int findChild(int nodeIdx, char ch) const;
  int getOrCreateChild(int nodeIdx, char ch);
  void collectSubtreeWords(int nodeIdx, std::vector<std::size_t> &outIndices) const;

  std::unordered_map<std::string, double> m_weights;
  std::vector<PrefixMatch> m_orderedWords;
  std::vector<TrieNode> m_nodes;
};

}  // namespace babel::fastpath
