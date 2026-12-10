#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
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

TEST(EnglishWordListTest, QueryByPrefixEnforcesMaxOverreachWithoutDroppingHighFrequencyValidWords) {
  // 构造超高频超长词在词表最前面，验证不会挤占 topIndices 导致合规词被漏掉
  std::vector<std::string> words = {
      "multimillionaire",
      "multidimensional",
      "multiculturalism",
      "music",   // 5 字母，输入 "mu" 时 overreach = 3 <= 6，必须命中
      "mutual",  // 6 字母，输入 "mu" 时 overreach = 4 <= 6，必须命中
      "museum",  // 6 字母，输入 "mu" 时 overreach = 4 <= 6，必须命中
      "mubiaoaa",  // 8 字母，恰好 boundary 2 + 6 = 8，必须命中
      "mubiaoaaa", // 9 字母，overreach = 7 > 6，必须排除
  };
  const auto list = EnglishWordList::fromWords(words);
  const auto hits = list.queryByPrefix("mu", 9, EnglishWordList::kDefaultMaxPrefixOverreach);
  ASSERT_EQ(hits.size(), 4u);
  EXPECT_EQ(hits[0].word, "music");
  EXPECT_EQ(hits[1].word, "mutual");
  EXPECT_EQ(hits[2].word, "museum");
  EXPECT_EQ(hits[3].word, "mubiaoaa");
  for (const auto &m : hits) {
    EXPECT_LE(m.word.size(), 2u + 6u);
  }
}

TEST(EnglishWordListTest, LoadFromFileParsesTwoColumnWeightsCommentsAndInvalidRowsSafely) {
  const auto tmpDir = std::filesystem::temp_directory_path() / "babel_english_wordlist_test";
  std::filesystem::create_directories(tmpDir);
  const auto weightedPath = tmpDir / "weighted_words.txt";
  {
    std::ofstream out(weightedPath);
    out << "# 注释行必须忽略\n";
    out << "\n";
    out << "develop\t1200\n";
    out << "developing\t3500.5\n";
    out << "Developer\t2400\n";
    out << "developer\t900\n";      // 同名取较高权重 2400
    out << "brokenZero\t0\n";       // 非正权重降级兜底 1.0
    out << "brokenNeg\t-15\n";      // 负权重降级兜底 1.0
    out << "brokenText\tabc\n";     // 非法数字降级兜底 1.0
    out << "brokenNan\tnan\n";      // NaN 降级兜底 1.0
    out << "bareword\n";            // 混合单列词按 1.0 兜底
  }

  const auto weighted = EnglishWordList::loadFromFile(weightedPath);
  EXPECT_EQ(weighted.size(), 8u);
  EXPECT_DOUBLE_EQ(weighted.wordWeight("developing"), 3500.5);
  EXPECT_DOUBLE_EQ(weighted.wordWeight("developer"), 2400.0);
  EXPECT_DOUBLE_EQ(weighted.wordWeight("develop"), 1200.0);
  EXPECT_DOUBLE_EQ(weighted.wordWeight("brokenzero"), 1.0);
  EXPECT_DOUBLE_EQ(weighted.wordWeight("bareword"), 1.0);

  const auto prefixHits = weighted.queryByPrefix("deve", 9);
  ASSERT_EQ(prefixHits.size(), 3u);
  EXPECT_EQ(prefixHits[0].word, "developing");
  EXPECT_EQ(prefixHits[1].word, "developer");
  EXPECT_EQ(prefixHits[2].word, "develop");

  // 向后兼容：纯单列旧格式（含 # 注释与空行）仍按出现顺序降序赋权
  const auto singleColPath = tmpDir / "legacy_single_col.txt";
  {
    std::ofstream out(singleColPath);
    out << "# legacy header\nalpha\nBeta\nALPHA\ngamma\n";
  }
  const auto legacy = EnglishWordList::loadFromFile(singleColPath);
  ASSERT_EQ(legacy.size(), 3u);
  EXPECT_GT(legacy.wordWeight("alpha"), legacy.wordWeight("beta"));
  EXPECT_GT(legacy.wordWeight("beta"), legacy.wordWeight("gamma"));

  std::error_code ec;
  std::filesystem::remove_all(tmpDir, ec);
}

TEST(EnglishWordListTest, BundledWordformDictionaryCoversInflectionsAndTechTermsAtScale) {
  const auto dictPath =
      std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
      "babel" / "content" / "dictionaries" / "common-english-words.txt";
  ASSERT_TRUE(std::filesystem::exists(dictPath)) << dictPath.string();

  const auto start = std::chrono::steady_clock::now();
  const auto list = EnglishWordList::loadFromFile(dictPath);
  const auto elapsedMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

  EXPECT_GE(list.size(), 100000u);
  EXPECT_LE(list.size(), 120000u);
  EXPECT_LT(elapsedMs, 1500) << "loadFromFile took " << elapsedMs << "ms";

  const std::vector<std::string> criticalInflectionsAndTech = {
      "is",       "are",         "was",       "were",        "been",      "goes",     "went",
      "gone",     "writes",      "wrote",     "written",     "writing",   "buys",     "bought",
      "teaches",  "taught",      "builds",    "built",       "develops",  "developed","developing",
      "developer","developers",  "studies",   "systems",     "children",  "mice",     "happier",
      "happiest", "analyzes",    "analyzing", "implements",  "implementing",
      "api",      "sdk",         "cli",       "ui",          "ux",        "ip",       "ai",
      "llm",      "docker",      "github",    "async",       "config",    "refactor", "frontend",
      "backend",  "webhook",
  };
  for (const auto &word : criticalInflectionsAndTech) {
    EXPECT_TRUE(list.contains(word)) << "Missing wordform: " << word;
    EXPECT_GT(list.wordWeight(word), 0.0) << "Zero weight for: " << word;
  }

  // 真实词频验证："is" 权重显著大于 "developing"，且前缀补全能搜出关键变形
  EXPECT_GT(list.wordWeight("is"), list.wordWeight("developing"));

  const auto boughHits = list.queryByPrefix("bough", 9);
  EXPECT_TRUE(std::any_of(boughHits.begin(), boughHits.end(),
                          [](const auto &m) { return m.word == "bought"; }));
  const auto implHits = list.queryByPrefix("implementi", 9);
  EXPECT_TRUE(std::any_of(implHits.begin(), implHits.end(),
                          [](const auto &m) { return m.word == "implementing"; }));

  // 非英语噪声、专名音译与非英文拼音短串严禁污染英文词表
  for (const char *noise : {"xian", "xiang", "yas", "fei", "chang", "zzzz",
                            "aik",  "ni",    "wo",  "de",  "ma",    "hong", "kong", "hao"}) {
    EXPECT_FALSE(list.contains(noise)) << "Unexpected non-English token leaked: " << noise;
  }
}

TEST(EnglishWordListTest, BranchBoundPrefixQueryHandlesInterleavedWeightsAndOverreachPruning) {
  // 构造跨分支交错权重 + 超深高频长词 + 不足 maxResults 场景：
  // 高频深层词 "woxxxxxxxxxxxx"（超长 14，超出 wo + overreach=6）必须被严格截断，
  // 且权重交错的浅层合规词应按权重降序精确命中，不被剪枝漏掉
  const std::vector<std::string> words = {
      "woxxxxxxxxxxxx",  // 权重最高，但 depth=12 > maxOverreach(6)
      "work",            // depth=2
      "wozzzz",          // depth=4
      "world",           // depth=3
      "wo",              // depth=0（本身）
      "woaaaaaaa",       // depth=7 > maxOverreach(6)
      "woman",           // depth=3
      "would",           // depth=3
  };
  const auto list = EnglishWordList::fromWords(words);

  const auto top3 = list.queryByPrefix("wo", 3, 6);
  ASSERT_EQ(top3.size(), 3u);
  EXPECT_EQ(top3[0].word, "work");
  EXPECT_EQ(top3[1].word, "wozzzz");
  EXPECT_EQ(top3[2].word, "world");

  // 结果少于 maxResults 时，应返回全部 6 个深度合规词，严禁误纳入超长词
  const auto allValid = list.queryByPrefix("wo", 20, 6);
  ASSERT_EQ(allValid.size(), 6u);
  EXPECT_EQ(allValid[0].word, "work");
  EXPECT_EQ(allValid[1].word, "wozzzz");
  EXPECT_EQ(allValid[2].word, "world");
  EXPECT_EQ(allValid[3].word, "wo");
  EXPECT_EQ(allValid[4].word, "woman");
  EXPECT_EQ(allValid[5].word, "would");
}

