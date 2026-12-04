#include <gtest/gtest.h>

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

double weightOf(const std::vector<PinyinTrie::TrieMatch> &results, const std::string &surface) {
  for (const auto &match : results) {
    if (match.surfaceForm == surface) {
      return match.weight;
    }
  }
  return -1.0;
}

std::optional<bool> exactLengthMatchOf(const std::vector<PinyinTrie::TrieMatch> &results, const std::string &surface) {
  for (const auto &match : results) {
    if (match.surfaceForm == surface) {
      return match.exactLengthMatch;
    }
  }
  return std::nullopt;
}
}  // namespace

TEST(PinyinTrieTest, QueryExactFullPinyinReturnsMatchedKeyAndSingleCharFlag) {
  PinyinTrie trie;
  trie.build(sampleEntries());

  const auto exactWord = trie.queryExactFullPinyin("nihao");
  ASSERT_EQ(exactWord.size(), 1u);
  EXPECT_EQ(exactWord.front().surfaceForm, "你好");
  EXPECT_EQ(exactWord.front().matchedPinyin, "nihao");
  EXPECT_TRUE(exactWord.front().exactLengthMatch);
  EXPECT_FALSE(exactWord.front().isSingleChar);

  const auto exactChar = trie.queryExactFullPinyin("ni");
  ASSERT_EQ(exactChar.size(), 1u);
  EXPECT_EQ(exactChar.front().surfaceForm, "你");
  EXPECT_EQ(exactChar.front().matchedPinyin, "ni");
  EXPECT_TRUE(exactChar.front().exactLengthMatch);
  EXPECT_TRUE(exactChar.front().isSingleChar);
}

TEST(PinyinTrieTest, QueryByFullPinyinRanksByFrequencyWeightDescending) {
  PinyinTrie trie;
  trie.build({
      {1, "低频候选", "ni", "n", 1.0},
      {2, "你", "ni", "n", 100.0},
  });
  const auto results = trie.queryByFullPinyin("ni", 2, 0);
  ASSERT_EQ(results.size(), 2u);
  EXPECT_EQ(results.front().surfaceForm, "你");
  EXPECT_DOUBLE_EQ(weightOf(results, "低频候选"), 1.0);
}

TEST(PinyinTrieTest, QueryPrefixSplitSeparatesCharsAndWordsAndRespectsOverreachSix) {
  PinyinTrie trie;
  trie.build({
      {1, "和", "he", "h", 300.0},            // exact char（不应出现在真前缀 split 结果）
      {2, "黑", "hei", "h", 250.0},           // overreach = 1（singleChar）
      {3, "横", "heng", "h", 220.0},          // overreach = 2（singleChar）
      {4, "和气", "heqi", "hq", 200.0},       // overreach = 2（multiWord）
      {5, "合作社", "hezuoshe", "hzs", 190.0},  // overreach = 6（恰好边界 <= 2+6）
      {6, "不可及词", "heabcdefg", "h", 999.0},  // overreach = 7（超过 maxOverreach=6，必须排除）
  });

  const auto split = trie.queryPrefixSplit("he", 10, 10, PinyinTrie::kDefaultPrefixOverreach);
  ASSERT_EQ(split.singleChars.size(), 2u);
  EXPECT_EQ(split.singleChars[0].surfaceForm, "黑");
  EXPECT_EQ(split.singleChars[0].matchedPinyin, "hei");
  EXPECT_FALSE(split.singleChars[0].exactLengthMatch);
  EXPECT_TRUE(split.singleChars[0].isSingleChar);
  EXPECT_EQ(split.singleChars[1].surfaceForm, "横");
  EXPECT_EQ(split.singleChars[1].matchedPinyin, "heng");

  ASSERT_EQ(split.multiWords.size(), 2u);
  EXPECT_EQ(split.multiWords[0].surfaceForm, "和气");
  EXPECT_EQ(split.multiWords[0].matchedPinyin, "heqi");
  EXPECT_FALSE(split.multiWords[0].isSingleChar);
  EXPECT_EQ(split.multiWords[1].surfaceForm, "合作社");
  EXPECT_EQ(split.multiWords[1].matchedPinyin, "hezuoshe");

  EXPECT_EQ(weightOf(split.multiWords, "不可及词"), -1.0);
}

TEST(PinyinTrieTest, UnknownPrefixReturnsEmptyAndOverreachZeroOnlyReturnsExact) {
  PinyinTrie trie;
  trie.build(sampleEntries());
  EXPECT_TRUE(trie.queryByFullPinyin("zzzzz").empty());
  EXPECT_TRUE(trie.queryExactFullPinyin("nh").empty());  // 已移除简拼匹配

  const auto exact = exactLengthMatchOf(trie.queryByFullPinyin("hao", 5, 0), "好");
  ASSERT_TRUE(exact.has_value());
  EXPECT_TRUE(*exact);
  EXPECT_EQ(weightOf(trie.queryByFullPinyin("hao", 5, 0), "好的"), -1.0);
}

TEST(PinyinTrieTest, FindPrefixEdgesEnumeratesSortedBoundedEdgesWithoutCopy) {
  PinyinTrie trie;
  EXPECT_TRUE(trie.findPrefixEdges("nihao", 0).empty());

  trie.build({
      {1, "你", "ni", "n", 100.0},
      {2, "拟", "ni", "n", 200.0},
      {3, "泥", "ni", "n", 150.0},
      {4, "尼", "ni", "n", 50.0},
      {5, "你好", "nihao", "nh", 300.0},
      {6, "拟好", "nihao", "nh", 250.0},
      {7, "你号", "nihao", "nh", 120.0},
      {8, "逆号", "nihao", "nh", 10.0},
      {9, "好", "hao", "h", 180.0},
  });

  EXPECT_TRUE(trie.findPrefixEdges("nihao", 5).empty());
  EXPECT_TRUE(trie.findPrefixEdges("", 0).empty());

  const auto edges = trie.findPrefixEdges("nihaoya", 0, 2, 2);
  ASSERT_EQ(edges.size(), 2u);

  EXPECT_EQ(edges[0].endPos, 2u);  // "ni"
  ASSERT_EQ(edges[0].chars.size(), 2u);
  EXPECT_EQ(edges[0].chars[0].first, "拟");
  EXPECT_EQ(edges[0].chars[1].first, "泥");
  EXPECT_TRUE(edges[0].words.empty());

  EXPECT_EQ(edges[1].endPos, 5u);  // "nihao"
  EXPECT_TRUE(edges[1].chars.empty());
  ASSERT_EQ(edges[1].words.size(), 2u);
  EXPECT_EQ(edges[1].words[0].first, "你好");
  EXPECT_EQ(edges[1].words[1].first, "拟好");

  // 验证原精确与前缀查询行为不受任何影响
  ASSERT_EQ(trie.queryExactFullPinyin("ni", 4).size(), 4u);
  EXPECT_EQ(trie.queryExactFullPinyin("ni", 4).front().surfaceForm, "拟");
}
