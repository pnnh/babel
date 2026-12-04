#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/PinyinTrie.h"
#include "babel/src/fastpath/UnspacedDpSegmenter.h"

using babel::fastpath::DictionaryEntry;
using babel::fastpath::PinyinTrie;
using babel::fastpath::UnspacedDpSegmenter;

TEST(UnspacedDpSegmenterTest, SegmentsMixedCharsAndWordsAndExcludesSingleSpanExactMatch) {
  PinyinTrie trie;
  trie.build({
      {1, "我", "wo", "w", 5000.0},
      {2, "今天", "jintian", "jt", 3000.0},
      {3, "进", "jin", "j", 2000.0},
      {4, "天", "tian", "t", 2000.0},
      {5, "沃金天整词", "wojintian", "wjt", 99999.0},
  });

  const auto res =
      UnspacedDpSegmenter::segment(trie, "wojintian", UnspacedDpSegmenter::kMaxPinyinInputLength, 3);
  ASSERT_FALSE(res.candidates.empty());
  // 大词块 "我 + 今天"（2 段）恒优于 "我 + 进 + 天"（3 段），且跳过单段 [0, 9)
  EXPECT_EQ(res.candidates[0].surfaceForm, "我今天");
  EXPECT_EQ(res.candidates[0].spacedMatchedCode, "wo jintian");
  EXPECT_EQ(res.candidates[0].segmentCount, 2u);
  EXPECT_TRUE(res.hasMultipleDistinctSurfaces);
  for (const auto &cand : res.candidates) {
    EXPECT_GE(cand.segmentCount, 2u);
    EXPECT_NE(cand.surfaceForm, "沃金天整词");
  }
}

TEST(UnspacedDpSegmenterTest, MultiCharWordStrictlyBeatsTwoHighWeightSingleChars) {
  PinyinTrie trie;
  trie.build({
      {1, "的", "de", "d", 15000000.0},
      {2, "了", "le", "l", 15000000.0},
      {3, "低频词", "dele", "dl", 169.0},
      {4, "啊", "a", "a", 100.0},
  });

  const auto res =
      UnspacedDpSegmenter::segment(trie, "adele", UnspacedDpSegmenter::kMaxPinyinInputLength, 3);
  ASSERT_FALSE(res.candidates.empty());
  EXPECT_EQ(res.candidates[0].surfaceForm, "啊低频词");
  EXPECT_EQ(res.candidates[0].spacedMatchedCode, "a dele");
  EXPECT_EQ(res.candidates[0].segmentCount, 2u);
}

TEST(UnspacedDpSegmenterTest, DeduplicatesSameSurfaceAcrossDifferentSplitsAndTracksDistinctSurfaces) {
  PinyinTrie trie;
  trie.build({
      {1, "西", "xi", "x", 400.0},
      {2, "安", "an", "a", 500.0},
      {3, "先", "xian", "x", 900.0},
      {4, "先a", "xiana", "xa", 10.0},
      {5, "同", "tong", "t", 600.0},
      {6, "一同", "yitong", "yt", 800.0},
      {7, "一", "yi", "y", 700.0},
      {8, "一", "yitong", "yt", 10.0},  // 不存在此真实写法，仅测同汉字表面归并
  });

  // 同汉字不同切法归并（"y" 前缀断 -> 用有效双路径测试同汉字归并）
  PinyinTrie sameSurfaceTrie;
  sameSurfaceTrie.build({
      {1, "甲", "ab", "a", 800.0},
      {2, "乙", "cd", "c", 800.0},
      {3, "甲", "abc", "a", 500.0},
      {4, "乙", "d", "d", 500.0},
  });
  const auto uniqueRes =
      UnspacedDpSegmenter::segment(sameSurfaceTrie, "abcd", UnspacedDpSegmenter::kMaxGwoyeuInputLength, 3);
  ASSERT_EQ(uniqueRes.candidates.size(), 1u);
  EXPECT_EQ(uniqueRes.candidates[0].surfaceForm, "甲乙");
  EXPECT_FALSE(uniqueRes.hasMultipleDistinctSurfaces);

  // "xian" + "tong" 可分别切为 "xi an tong"(西安同) / "xian tong"(先同) -> 异字多路径
  const auto ambigRes =
      UnspacedDpSegmenter::segment(trie, "xiantong", UnspacedDpSegmenter::kMaxPinyinInputLength, 3);
  ASSERT_GE(ambigRes.candidates.size(), 2u);
  EXPECT_TRUE(ambigRes.hasMultipleDistinctSurfaces);
  EXPECT_EQ(ambigRes.candidates[0].surfaceForm, "先同");
  EXPECT_EQ(ambigRes.candidates[1].surfaceForm, "西安同");
}

TEST(UnspacedDpSegmenterTest, RejectsIncompleteTrailingFragmentTooShortAndOverlengthInputs) {
  PinyinTrie trie;
  trie.build({
      {1, "这", "jey", "j", 900.0},
      {2, "版", "baansl", "b", 800.0},
      {3, "a", "a", "a", 10.0},
  });

  // 末尾残缺 "jeybaan"（差 "sl"）：必须 0 概率返回半截结果
  EXPECT_TRUE(UnspacedDpSegmenter::segment(trie, "jeybaan", UnspacedDpSegmenter::kMaxGwoyeuInputLength, 3)
                  .candidates.empty());
  // 长度 < 2
  EXPECT_TRUE(UnspacedDpSegmenter::segment(trie, "a", UnspacedDpSegmenter::kMaxPinyinInputLength, 3)
                  .candidates.empty());
  // 超过长度上限直接返回空
  const std::string oversized(UnspacedDpSegmenter::kMaxPinyinInputLength + 1, 'a');
  EXPECT_TRUE(UnspacedDpSegmenter::segment(trie, oversized, UnspacedDpSegmenter::kMaxPinyinInputLength, 3)
                  .candidates.empty());
}
