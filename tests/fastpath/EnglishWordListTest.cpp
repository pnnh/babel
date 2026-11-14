#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "babel/src/fastpath/EnglishWordList.h"

using babel::fastpath::EnglishWordList;

TEST(EnglishWordListTest, FromWordsSupportsCaseInsensitiveLookupAndDescendingWeights) {
  const auto list = EnglishWordList::fromWords({"The", "they", "the", "", "  Today  ", "this"});
  EXPECT_EQ(list.size(), 4u);
  EXPECT_TRUE(list.contains("the"));
  EXPECT_TRUE(list.contains("TODAY"));
  EXPECT_FALSE(list.contains("unknown"));

  // 首次出现顺序决定权重严格递减："the" > "they" > "today" > "this"
  EXPECT_GT(list.wordWeight("the"), list.wordWeight("they"));
  EXPECT_GT(list.wordWeight("they"), list.wordWeight("today"));
  EXPECT_GT(list.wordWeight("today"), list.wordWeight("this"));
  EXPECT_DOUBLE_EQ(list.wordWeight("missing"), 0.0);

  const auto matches = list.queryByPrefix("TH", 9);
  ASSERT_EQ(matches.size(), 3u);
  EXPECT_EQ(matches[0].word, "the");
  EXPECT_EQ(matches[1].word, "they");
  EXPECT_EQ(matches[2].word, "this");
}

TEST(EnglishWordListTest, QueryByPrefixSupportsSmallAndLargeResultLimits) {
  std::vector<std::string> words;
  words.reserve(24);
  for (int i = 0; i < 24; ++i) {
    words.push_back(std::string("alpha") + static_cast<char>('a' + i));
  }
  const auto list = EnglishWordList::fromWords(words);
  EXPECT_EQ(list.size(), 24u);

  const auto cachedTop = list.queryByPrefix("alp", 5);
  ASSERT_EQ(cachedTop.size(), 5u);
  EXPECT_EQ(cachedTop.front().word, "alphaa");
  EXPECT_EQ(cachedTop.back().word, "alphae");

  // 超过缓存上限 kCachedTopLimit(16) 时走子树 DFS 全量排序回退分支
  const auto dfsTop = list.queryByPrefix("alp", 20);
  ASSERT_EQ(dfsTop.size(), 20u);
  EXPECT_EQ(dfsTop.front().word, "alphaa");
  EXPECT_EQ(dfsTop.back().word, "alphat");
  for (std::size_t i = 1; i < dfsTop.size(); ++i) {
    EXPECT_GT(dfsTop[i - 1].weight, dfsTop[i].weight);
  }
}

TEST(EnglishWordListTest, LoadFromMissingFileAndEmptyPrefixReturnEmptySafely) {
  const auto missing = EnglishWordList::loadFromFile(std::filesystem::path("/nonexistent/babel_words.txt"));
  EXPECT_EQ(missing.size(), 0u);
  EXPECT_FALSE(missing.contains("hello"));
  EXPECT_TRUE(missing.queryByPrefix("he").empty());

  const auto nonEmpty = EnglishWordList::fromWords({"hello"});
  EXPECT_TRUE(nonEmpty.queryByPrefix("").empty());
  EXPECT_TRUE(nonEmpty.queryByPrefix("he", 0).empty());
}

