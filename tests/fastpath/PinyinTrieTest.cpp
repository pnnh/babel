#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>

#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/PinyinTrie.h"

using babel::fastpath::DictionaryEntry;
using babel::fastpath::PinyinTrie;

namespace {
std::vector<DictionaryEntry> sampleEntries() {
  return {
      {1, "你好", "nihao", "nh", 50.0},
      {2, "你", "ni", "n", 100.0},
      {3, "好", "hao", "h", 100.0},
      {4, "好的", "haode", "hd", 80.0},
  };
}

/// 查找候选词形在结果中对应的权重，便于按词形断言权重值而不依赖候选顺序。
double weightOf(const std::vector<PinyinTrie::TrieMatch> &results, const std::string &surface) {
  for (const auto &match : results) {
    if (match.surfaceForm == surface) return match.weight;
  }
  return -1.0;
}

/// 查找候选词形在结果中对应的 `exactLengthMatch` 标记，未命中时返回
/// std::nullopt（调用方据此区分"未命中"与"命中但为溢出匹配"）。
std::optional<bool> exactLengthMatchOf(const std::vector<PinyinTrie::TrieMatch> &results, const std::string &surface) {
  for (const auto &match : results) {
    if (match.surfaceForm == surface) return match.exactLengthMatch;
  }
  return std::nullopt;
}
}  // namespace

// T016 [US1]：全拼/简拼匹配命中率。

TEST(PinyinTrieTest, QueryByFullPinyinExactMatch) {
  PinyinTrie trie;
  trie.build(sampleEntries());
  const auto results = trie.queryByFullPinyin("nihao");
  ASSERT_FALSE(results.empty());
  EXPECT_EQ(results.front().surfaceForm, "你好");
  EXPECT_TRUE(results.front().exactLengthMatch);
}

TEST(PinyinTrieTest, QueryByFullPinyinPrefixReturnsAllMatches) {
  PinyinTrie trie;
  trie.build(sampleEntries());
  const auto results = trie.queryByFullPinyin("hao");
  // "hao" 是 "好"(haode 前缀匹配不成立，haode 全拼是 "haode" 非 "hao") 的精确全拼，
  // 应至少命中 "好"。
  ASSERT_FALSE(results.empty());
  EXPECT_NE(weightOf(results, "好"), -1.0);
}

TEST(PinyinTrieTest, QueryByAbbrevMatchesInitialLetters) {
  PinyinTrie trie;
  trie.build(sampleEntries());
  const auto results = trie.queryByAbbrev("nh");
  ASSERT_FALSE(results.empty());
  EXPECT_EQ(results.front().surfaceForm, "你好");
}

TEST(PinyinTrieTest, QueryRanksByFrequencyWeightDescending) {
  PinyinTrie trie;
  trie.build({
      {1, "低频候选", "ni", "n", 1.0},
      {2, "你", "ni", "n", 100.0},
  });
  const auto results = trie.queryByFullPinyin("ni", 2);
  ASSERT_EQ(results.size(), 2u);
  EXPECT_EQ(results.front().surfaceForm, "你");  // 词频更高者排在前面
}

// T014 [US2]：queryByFullPinyin()/queryByAbbrev() 新返回类型携带 frequencyWeight
// （而非丢弃权重的 std::vector<std::string>），供 FastCorrector::buildLattice()
// 构建多候选格位时参与排序/归一化（research.md §5.1/data-model.md §1）。
TEST(PinyinTrieTest, QueryByFullPinyinReturnsWeightAlongsideSurfaceForm) {
  PinyinTrie trie;
  trie.build(sampleEntries());
  const auto results = trie.queryByFullPinyin("nihao", 5);
  ASSERT_FALSE(results.empty());
  EXPECT_DOUBLE_EQ(weightOf(results, "你好"), 50.0);
}

TEST(PinyinTrieTest, QueryByAbbrevReturnsWeightAlongsideSurfaceForm) {
  PinyinTrie trie;
  trie.build(sampleEntries());
  const auto results = trie.queryByAbbrev("nh", 5);
  ASSERT_FALSE(results.empty());
  EXPECT_DOUBLE_EQ(weightOf(results, "你好"), 50.0);
}

TEST(PinyinTrieTest, UnknownPrefixReturnsEmpty) {
  PinyinTrie trie;
  trie.build(sampleEntries());
  EXPECT_TRUE(trie.queryByFullPinyin("zzzzz").empty());
  EXPECT_TRUE(trie.queryByAbbrev("zzzzz").empty());
}

// bugfix: english-word-pinyin-misdetection 候选方向 2 —— queryByFullPinyin() 需
// 对"查询串恰为某个更长词条全拼前缀"的溢出匹配做上限约束，避免合法英文单词
// （如 "want"）被前缀命中为远长于自身的无关词条（如全拼 "wantai" 的"万台"）。

TEST(PinyinTrieTest, QueryByFullPinyinRejectsExcessivePrefixOverreach) {
  PinyinTrie trie;
  trie.build({
      {1, "万台", "wantai", "wt", 100.0},
  });
  // "want" 是 "wantai" 的前缀，但溢出量（6-4=2）超过允许上限，不应被命中
  // （assessment.md 确认的 want→万台 根因场景）。
  const auto results = trie.queryByFullPinyin("want");
  EXPECT_TRUE(results.empty());
}

TEST(PinyinTrieTest, QueryByFullPinyinExactMatchReportsExactLengthMatchTrue) {
  PinyinTrie trie;
  trie.build(sampleEntries());
  const auto exact = exactLengthMatchOf(trie.queryByFullPinyin("hao"), "好");
  ASSERT_TRUE(exact.has_value());
  EXPECT_TRUE(*exact);
}

TEST(PinyinTrieTest, QueryByFullPinyinRespectsCustomMaxOverreachForPrefixPrediction) {
  PinyinTrie trie;
  trie.build({
      {1, "万台", "wantai", "wt", 100.0},
  });
  // 默认溢出上限(1)拒绝溢出量 2 的匹配
  EXPECT_TRUE(trie.queryByFullPinyin("want", 5).empty());
  // 前缀联想上限(3)允许命中溢出量 <= 3 的词条
  const auto predicted = trie.queryByFullPinyin("want", 5, PinyinTrie::kMaxPrefixPredictionOverreach);
  ASSERT_EQ(predicted.size(), 1u);
  EXPECT_EQ(predicted.front().surfaceForm, "万台");
  EXPECT_FALSE(predicted.front().exactLengthMatch);
}
