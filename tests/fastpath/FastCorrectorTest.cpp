#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <vector>

#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/FastCorrector.h"

using babel::fastpath::CandidateEntry;
using babel::fastpath::DictionaryEntry;
using babel::fastpath::EnglishWordList;
using babel::fastpath::FastCorrector;

TEST(FastCorrectorTest, StrategyAPreservesRawInputAcrossMixedEnglishAndPinyin) {
  FastCorrector corrector(babel::fastpath::builtinSeedDictionary(),
                          EnglishWordList::fromWords({"hello", "idea", "he"}));

  // 未选词时，不论英文还是拼音、无论是否命中，均原样保留用户输入（SC-001）
  EXPECT_EQ(corrector.correct(QStringLiteral("he")), QStringLiteral("he"));
  EXPECT_EQ(corrector.correct(QStringLiteral("wo xiang shuo zhege idea hen hao")),
            QStringLiteral("wo xiang shuo zhege idea hen hao"));
  EXPECT_EQ(corrector.correct(QStringLiteral("HeLLo")), QStringLiteral("HeLLo"));
}

TEST(FastCorrectorTest, RemovesBacktickGuidedSyntaxMultiSyllableSplitAbbrevAndProximityFallback) {
  std::vector<DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  entries.push_back({0, "我", "wo", "w", 300.0});
  entries.push_back({0, "今天", "jintian", "jt", 250.0});
  entries.push_back({0, "好", "hao", "h", 200.0});
  FastCorrector corrector(entries, EnglishWordList::fromWords({"want", "wanted"}));

  // 1) 反引号 ` 退化为普通标点分隔符，不进入专门拼音引导
  const auto backtickLattice = corrector.buildLattice(QStringLiteral("today`wo"), 8);
  ASSERT_EQ(backtickLattice.cells.size(), 3u);
  EXPECT_EQ(backtickLattice.cells[0].originalToken.toStdString(), "today");
  EXPECT_EQ(backtickLattice.cells[1].originalToken.toStdString(), "`");
  EXPECT_EQ(backtickLattice.cells[1].candidates.front().source, CandidateEntry::Source::Passthrough);
  EXPECT_EQ(backtickLattice.cells[2].originalToken.toStdString(), "wo");

  // 2) 019 恢复全拼未登录多音节连打 DP 切分："wojintian" 合成 DpPinyinSegment "wo jintian 我今天"
  const auto joinedLattice = corrector.buildLattice(QStringLiteral("wojintian"), 9);
  ASSERT_EQ(joinedLattice.cells.size(), 1u);
  ASSERT_FALSE(joinedLattice.cells[0].candidates.empty());
  EXPECT_FALSE(joinedLattice.cells[0].isZeroHitAlphabetic);
  EXPECT_EQ(joinedLattice.cells[0].candidates.front().source, CandidateEntry::Source::DpPinyinSegment);
  EXPECT_EQ(joinedLattice.cells[0].candidates.front().surfaceForm.toStdString(), "我今天");
  EXPECT_EQ(joinedLattice.cells[0].candidates.front().displayText.toStdString(), "wo jintian 我今天");
  EXPECT_EQ(joinedLattice.toDisplayText().toStdString(), "wojintian");

  // 手动按空格拆分为 "wo jintian" 后，末尾词元 "jintian" 命中精确词组 "今天"
  const auto spacedLattice = corrector.buildLattice(QStringLiteral("wo jintian"), 10);
  ASSERT_EQ(spacedLattice.cells.size(), 2u);
  EXPECT_EQ(spacedLattice.cells[0].candidates.front().surfaceForm.toStdString(), "我");
  ASSERT_FALSE(spacedLattice.cells[1].candidates.empty());
  EXPECT_EQ(spacedLattice.cells[1].candidates.front().surfaceForm.toStdString(), "今天");
  EXPECT_EQ(spacedLattice.cells[1].candidates.front().displayText.toStdString(), "jintian 今天");

  // 3) 简拼 "jt" 与拼写误触 "hqo" 彻底禁止（无容错回退，零命中）
  const auto abbrevLattice = corrector.buildLattice(QStringLiteral("jt"), 2);
  EXPECT_TRUE(abbrevLattice.cells[0].candidates.empty());
  EXPECT_TRUE(abbrevLattice.cells[0].isZeroHitAlphabetic);

  const auto typoLattice = corrector.buildLattice(QStringLiteral("hqo"), 3);
  EXPECT_TRUE(typoLattice.cells[0].candidates.empty());
  EXPECT_TRUE(typoLattice.cells[0].isZeroHitAlphabetic);
}

TEST(FastCorrectorTest, SingleCharacterInputOnlyRunsExactMatchWithoutPrefixes) {
  std::vector<DictionaryEntry> entries = {
      {1, "啊", "a", "a", 200.0},
      {2, "爱", "ai", "a", 300.0},
      {3, "安全", "anquan", "aq", 250.0},
  };
  FastCorrector corrector(entries, EnglishWordList::fromWords({"a", "an", "apple"}));

  const auto lattice = corrector.buildLattice(QStringLiteral("a"), 1);
  ASSERT_EQ(lattice.cells.size(), 1u);
  const auto &cands = lattice.cells[0].candidates;
  ASSERT_EQ(cands.size(), 2u);
  EXPECT_EQ(cands[0].source, CandidateEntry::Source::ExactEnglish);
  EXPECT_EQ(cands[0].displayText.toStdString(), "a");
  EXPECT_EQ(cands[1].source, CandidateEntry::Source::ExactPinyinChar);
  EXPECT_EQ(cands[1].displayText.toStdString(), "a 啊");
}

TEST(FastCorrectorTest, ProgressivePrefixEnforcesMaxOverreachSixAndDisplaysFullPinyinPlusHanzi) {
  std::vector<DictionaryEntry> entries = {
      {1, "木", "mu", "m", 200.0},
      {2, "目标", "mubiao", "mb", 250.0},      // 6 字母，overreach = 4 <= 6
      {3, "木牛流马", "muniuliuma", "mnlm", 999.0},  // 10 字母，overreach = 8 > 6，不得出现
  };
  FastCorrector corrector(entries, EnglishWordList::fromWords({"multimillionaire", "music", "mutual", "mu"}));

  const auto lattice = corrector.buildLattice(QStringLiteral("mu"), 2);
  ASSERT_EQ(lattice.cells.size(), 1u);
  const auto &cands = lattice.cells[0].candidates;

  bool hasMusic = false;
  bool hasMubiao = false;
  for (const auto &c : cands) {
    EXPECT_NE(c.surfaceForm.toStdString(), "multimillionaire");
    EXPECT_NE(c.surfaceForm.toStdString(), "木牛流马");
    if (c.surfaceForm.toStdString() == "music") {
      hasMusic = true;
    }
    if (c.surfaceForm.toStdString() == "目标") {
      hasMubiao = true;
      EXPECT_EQ(c.displayText.toStdString(), "mubiao 目标");
      EXPECT_EQ(c.source, CandidateEntry::Source::PrefixPinyinWord);
    }
  }
  EXPECT_TRUE(hasMusic);
  EXPECT_TRUE(hasMubiao);
}

TEST(FastCorrectorTest, SchemeBSixTierOrderingAndFirstPageCategoryQuotasWork) {
  // 输入 "he"：构造精确英文、精确单字、精确词组 + 三类前缀各 5 条（共 18 条，测试 6 层顺与首页配额）
  std::vector<DictionaryEntry> entries = {
      {1, "和", "he", "h", 500.0},
      {2, "合和", "he", "hh", 100.0},  // 假定同拼写词组精确匹配
      {3, "黑", "hei", "h", 400.0},
      {4, "横", "heng", "h", 350.0},
      {5, "很", "hen", "h", 320.0},
      {6, "恨", "hen", "h", 200.0},
      {7, "和气", "heqi", "hq", 300.0},
      {8, "合作", "hezuo", "hz", 290.0},
      {9, "合适", "heshi", "hs", 280.0},
      {10, "和平", "heping", "hp", 270.0},
  };
  const EnglishWordList enList = EnglishWordList::fromWords(
      {"he", "hello", "help", "here", "heavy", "heart"});  // Exact 1 ("he") + Prefix 5
  FastCorrector corrector(entries, enList);

  const auto lattice = corrector.buildLattice(QStringLiteral("he"), 2);
  ASSERT_EQ(lattice.cells.size(), 1u);
  const auto &cands = lattice.cells[0].candidates;
  ASSERT_GE(cands.size(), 9u);

  // 第 1 页（前 9 项）：前 3 项为精确层（精确英文 -> 精确单字 -> 精确词组）
  EXPECT_EQ(cands[0].source, CandidateEntry::Source::ExactEnglish);
  EXPECT_EQ(cands[0].surfaceForm.toStdString(), "he");
  EXPECT_EQ(cands[1].source, CandidateEntry::Source::ExactPinyinChar);
  EXPECT_EQ(cands[1].displayText.toStdString(), "he 和");
  EXPECT_EQ(cands[2].source, CandidateEntry::Source::ExactPinyinWord);
  EXPECT_EQ(cands[2].displayText.toStdString(), "he 合和");

  // 剩余 6 个首页槽位在三类前缀之间分配配额（各最多 3 -> 按当前顺序英文 3、单字 3 即可填满，或验证跨类可见；
  // 为确保 3 类都能在首页测试配额让渡，再测无精确词组、只有精确英文 1 条时：余 8 槽应分别出 3 英文 + 3 单字 + 2 词组）
  std::vector<DictionaryEntry> entries2 = {
      {1, "黑", "hei", "h", 400.0},     {2, "横", "heng", "h", 350.0},   {3, "很", "hen", "h", 320.0},
      {4, "恨", "hen", "h", 200.0},     {5, "和气", "heqi", "hq", 300.0}, {6, "合作", "hezuo", "hz", 290.0},
      {7, "合适", "heshi", "hs", 280.0}, {8, "和平", "heping", "hp", 270.0},
  };
  FastCorrector corrector2(entries2, enList);
  const auto lattice2 = corrector2.buildLattice(QStringLiteral("he"), 2);
  const auto &p1 = lattice2.cells[0].candidates;
  ASSERT_GE(p1.size(), 9u);

  // 槽位 0: ExactEnglish; 槽位 1-3: PrefixEnglish (3); 槽位 4-6: PrefixPinyinChar (3); 槽位 7-8: PrefixPinyinWord (2)
  EXPECT_EQ(p1[0].source, CandidateEntry::Source::ExactEnglish);
  EXPECT_EQ(p1[1].source, CandidateEntry::Source::PrefixEnglish);
  EXPECT_EQ(p1[2].source, CandidateEntry::Source::PrefixEnglish);
  EXPECT_EQ(p1[3].source, CandidateEntry::Source::PrefixEnglish);
  EXPECT_EQ(p1[4].source, CandidateEntry::Source::PrefixPinyinChar);
  EXPECT_EQ(p1[5].source, CandidateEntry::Source::PrefixPinyinChar);
  EXPECT_EQ(p1[6].source, CandidateEntry::Source::PrefixPinyinChar);
  EXPECT_EQ(p1[7].source, CandidateEntry::Source::PrefixPinyinWord);
  EXPECT_EQ(p1[8].source, CandidateEntry::Source::PrefixPinyinWord);

  // 第 2 页起按剩余 PrefixEnglish -> PrefixPinyinChar -> PrefixPinyinWord 展开
  EXPECT_EQ(p1[9].source, CandidateEntry::Source::PrefixEnglish);
}

TEST(FastCorrectorTest, NonAlphabeticAndDelimiterRulesHold) {
  FastCorrector corrector;
  const auto zh = corrector.buildLattice(QStringLiteral("已经是中文"));
  ASSERT_EQ(zh.cells.size(), 1u);
  EXPECT_EQ(zh.cells[0].candidates.front().source, CandidateEntry::Source::Passthrough);
  EXPECT_FALSE(zh.cells[0].isZeroHitAlphabetic);

  const auto num = corrector.buildLattice(QStringLiteral("12345"));
  ASSERT_EQ(num.cells.size(), 1u);
  EXPECT_EQ(num.cells[0].candidates.front().source, CandidateEntry::Source::Passthrough);
  EXPECT_FALSE(num.cells[0].isZeroHitAlphabetic);

  EXPECT_TRUE(FastCorrector::isWordBoundaryDelimiter(QChar(' ')));
  EXPECT_TRUE(FastCorrector::isWordBoundaryDelimiter(QChar('`')));
  EXPECT_TRUE(FastCorrector::isWordBoundaryDelimiter(QChar(',')));
  EXPECT_FALSE(FastCorrector::isWordBoundaryDelimiter(QChar('-')));
  EXPECT_FALSE(FastCorrector::isWordBoundaryDelimiter(QChar('_')));
  EXPECT_FALSE(FastCorrector::isWordBoundaryDelimiter(QChar(0xFF3F)));
}

TEST(FastCorrectorTest, MultiSchemePriorityAndSameSurfaceDeduplication) {
  using babel::fastpath::CandidateEntry;
  using babel::fastpath::DictionaryEntry;
  using babel::fastpath::EnglishWordList;
  using babel::fastpath::FastCorrector;
  using babel::fastpath::FastCorrectorOptions;
  using babel::fastpath::XiaoheEncoder;

  const std::vector<DictionaryEntry> pinyinEntries = {
      {1, "找", "zhao", "z", 5000.0, "zhao"},
      {2, "我", "wo", "w", 6000.0, "wo"},
      {3, "藏獒", "zangao", "za", 400.0, "zang ao"},  // 仅用于小鹤派生 -> zhao
      {4, "错的", "cuode", "cd", 800.0, "cuo de"},   // 仅用于小鹤派生 -> code
      {5, "同字", "tongzi", "tz", 200.0, "tong zi"},
      {6, "同字", "jey", "j", 100.0, "jey"},  // 刻意与国罗撞同表面词形验证去重
  };
  const auto enList = EnglishWordList::fromWords({"code", "for"});
  const auto xiaoheShapes = XiaoheEncoder::parseShapesContent("中\tll\n");
  const std::vector<DictionaryEntry> gwoyeuEntries = {
      {1, "同字", "jey", "j", 50.0, ""},
      {2, "佛", "for", "f", 50.0, ""},
      {3, "这", "jeyu", "j", 900.0, ""},
  };

  // 1) 默认仅开全拼时：小鹤/国罗均不命中
  FastCorrector defaultCorrector(pinyinEntries, enList, FastCorrectorOptions{}, xiaoheShapes, gwoyeuEntries);
  const auto defaultJeyu = defaultCorrector.buildLattice(QStringLiteral("jeyu"));
  ASSERT_EQ(defaultJeyu.cells.size(), 1u);
  EXPECT_TRUE(defaultJeyu.cells[0].isZeroHitAlphabetic);

  // 2) 全开时检验固定精确优先级：精确英文 > 精确国罗+部首 > 精确全拼 > 精确小鹤
  FastCorrectorOptions allOn;
  allOn.enablePinyin = true;
  allOn.enableXiaohe = true;
  allOn.enableGwoyeuRadicals = true;
  defaultCorrector.updateOptions(allOn);

  // 2a) code：ExactEnglish 优先于 ExactXiaoheWord("错的")
  const auto latCode = defaultCorrector.buildLattice(QStringLiteral("code"));
  ASSERT_GE(latCode.cells[0].candidates.size(), 2u);
  EXPECT_EQ(latCode.cells[0].candidates[0].source, CandidateEntry::Source::ExactEnglish);
  EXPECT_EQ(latCode.cells[0].candidates[0].surfaceForm.toStdString(), "code");
  EXPECT_EQ(latCode.cells[0].candidates[1].source, CandidateEntry::Source::ExactXiaoheWord);
  EXPECT_EQ(latCode.cells[0].candidates[1].surfaceForm.toStdString(), "错的");

  // 2b) for：ExactEnglish 优先于 ExactGwoyeuChar("佛")
  const auto latFor = defaultCorrector.buildLattice(QStringLiteral("for"));
  ASSERT_GE(latFor.cells[0].candidates.size(), 2u);
  EXPECT_EQ(latFor.cells[0].candidates[0].source, CandidateEntry::Source::ExactEnglish);
  EXPECT_EQ(latFor.cells[0].candidates[1].source, CandidateEntry::Source::ExactGwoyeuChar);
  EXPECT_EQ(latFor.cells[0].candidates[1].surfaceForm.toStdString(), "佛");

  // 2c) zhao：ExactPinyinChar("找") 固定优先于 ExactXiaoheWord("藏獒")
  const auto latZhao = defaultCorrector.buildLattice(QStringLiteral("zhao"));
  ASSERT_GE(latZhao.cells[0].candidates.size(), 2u);
  EXPECT_EQ(latZhao.cells[0].candidates[0].source, CandidateEntry::Source::ExactPinyinChar);
  EXPECT_EQ(latZhao.cells[0].candidates[0].surfaceForm.toStdString(), "找");
  EXPECT_EQ(latZhao.cells[0].candidates[1].source, CandidateEntry::Source::ExactXiaoheWord);
  EXPECT_EQ(latZhao.cells[0].candidates[1].surfaceForm.toStdString(), "藏獒");

  // 2d) 同表面词形 "同字" 在 jey 下仅保留高优先级的 ExactGwoyeu，不重复展示
  const auto latDedup = defaultCorrector.buildLattice(QStringLiteral("jey"));
  int sameSurfaceCount = 0;
  for (const auto &c : latDedup.cells[0].candidates) {
    if (c.surfaceForm.toStdString() == "同字") {
      ++sameSurfaceCount;
    }
  }
  EXPECT_EQ(sameSurfaceCount, 1);
  EXPECT_EQ(latDedup.cells[0].candidates[0].source, CandidateEntry::Source::ExactGwoyeuWord);
}

TEST(FastCorrectorTest, DelimiterNeverAutoResolvesAcrossAllSchemes) {
  using babel::fastpath::DictionaryEntry;
  using babel::fastpath::EnglishWordList;
  using babel::fastpath::FastCorrector;
  using babel::fastpath::FastCorrectorOptions;
  using babel::fastpath::XiaoheEncoder;

  const std::vector<DictionaryEntry> pinyinEntries = {
      {1, "中", "zhong", "z", 5000.0, "zhong"},
      {2, "我", "wo", "w", 6000.0, "wo"},
      {3, "找", "zhao", "z", 4000.0, "zhao"},
      {4, "藏獒", "zangao", "za", 400.0, "zang ao"},
      {5, "错的", "cuode", "cd", 800.0, "cuo de"},
  };
  const auto enList = EnglishWordList::fromWords({"code", "for"});
  const auto xiaoheShapes = XiaoheEncoder::parseShapesContent("中\tll\n");
  const std::vector<DictionaryEntry> gwoyeuEntries = {
      {1, "这", "jey", "j", 900.0, ""},
      {2, "佛", "for", "f", 500.0, ""},
  };

  FastCorrectorOptions opts;
  opts.enablePinyin = true;
  opts.enableXiaohe = true;
  opts.enableGwoyeuRadicals = true;
  FastCorrector corrector(pinyinEntries, enList, opts, xiaoheShapes, gwoyeuEntries);

  // 1) 编辑中保持原字母
  const auto editing = corrector.buildLattice(QStringLiteral("jey"), 3);
  ASSERT_EQ(editing.cells.size(), 1u);
  EXPECT_EQ(editing.toDisplayText().toStdString(), "jey");

  // 2) 敲下空格结束词元后：仅分词，绝不自动直出，第 1 候选仍为 "这" 供 Tab/1 选词
  const auto closed = corrector.buildLattice(QStringLiteral("jey "), 4);
  ASSERT_EQ(closed.cells.size(), 1u);
  ASSERT_FALSE(closed.cells[0].candidates.empty());
  EXPECT_EQ(closed.cells[0].candidates[0].surfaceForm.toStdString(), "这");
  EXPECT_EQ(closed.toDisplayText().toStdString(), "jey");

  // 3) 多辅助词串联 + 标点结束分隔符：全部保留原始字母与标点
  EXPECT_EQ(corrector.correct(QStringLiteral("jey,vsll ")).toStdString(), "jey,vsll");

  // 4) 命中高频英文词表的 code / for：同样保留原文
  EXPECT_EQ(corrector.correct(QStringLiteral("code ")).toStdString(), "code");
  EXPECT_EQ(corrector.correct(QStringLiteral("for ")).toStdString(), "for");

  // 5) 跨方案异字冲突 (zhao) 与纯全拼单选 (wo)：保留原文
  EXPECT_EQ(corrector.correct(QStringLiteral("zhao ")).toStdString(), "zhao");
  EXPECT_EQ(corrector.correct(QStringLiteral("wo ")).toStdString(), "wo");
}

TEST(FastCorrectorTest, DpSegmentationOrderingDeduplicationAndXiaoheExclusion) {
  using babel::fastpath::DictionaryEntry;
  using babel::fastpath::EnglishWordList;
  using babel::fastpath::FastCorrector;
  using babel::fastpath::FastCorrectorOptions;
  using babel::fastpath::XiaoheEncoder;

  const std::vector<DictionaryEntry> pinyinEntries = {
      {1, "我", "wo", "w", 6000.0, "wo"},
      {2, "今天", "jintian", "jt", 4000.0, "jin tian"},
      {3, "中", "zhong", "z", 5000.0, "zhong"},
      {4, "吧", "ba", "b", 100.0, "ba"},
      {5, "那", "na", "n", 100.0, "na"},
      {6, "错的", "cuode", "cd", 800.0, "cuo de"},
      {7, "你号", "nihao", "nh", 300.0, "ni hao"},
  };
  const std::vector<DictionaryEntry> gwoyeuEntries = {
      {1, "这", "jey", "j", 900.0, ""},
      {2, "权", "chyan", "c", 800.0, ""},
      {3, "我今天", "wojintian", "w", 700.0, ""},
      {4, "测试", "nihao", "n", 500.0, ""},
  };
  const auto enList = EnglishWordList::fromWords({"nihao", "banana", "code"});
  const auto xiaoheShapes = XiaoheEncoder::parseShapesContent("中\tll\n");

  FastCorrectorOptions opts;
  opts.enableEnglishCandidates = true;
  opts.enablePinyin = true;
  opts.enableXiaohe = true;
  opts.enableGwoyeuRadicals = true;
  FastCorrector corrector(pinyinEntries, enList, opts, xiaoheShapes, gwoyeuEntries);

  // 1) "wojintian" 同时命中精确国罗("我今天")与全拼 DP("我今天")：ExactGwoyeu 优先且全局去重不重复产出
  const auto latWojintian = corrector.buildLattice(QStringLiteral("wojintian"), 9);
  ASSERT_EQ(latWojintian.cells.size(), 1u);
  ASSERT_FALSE(latWojintian.cells[0].candidates.empty());
  EXPECT_EQ(latWojintian.cells[0].candidates[0].source, CandidateEntry::Source::ExactGwoyeuWord);
  EXPECT_EQ(latWojintian.cells[0].candidates[0].surfaceForm.toStdString(), "我今天");
  int sameCount = 0;
  for (const auto &c : latWojintian.cells[0].candidates) {
    if (c.surfaceForm.toStdString() == "我今天") {
      ++sameCount;
    }
  }
  EXPECT_EQ(sameCount, 1);

  // 2) "jeychyan" 命中国罗 DP("jey chyan 这权")，且小鹤开启时对 "vsllvsll" 绝不执行免空格 DP
  const auto latJeychyan = corrector.buildLattice(QStringLiteral("jeychyan"), 8);
  ASSERT_EQ(latJeychyan.cells.size(), 1u);
  ASSERT_FALSE(latJeychyan.cells[0].candidates.empty());
  EXPECT_EQ(latJeychyan.cells[0].candidates[0].source, CandidateEntry::Source::DpGwoyeuSegment);
  EXPECT_EQ(latJeychyan.cells[0].candidates[0].displayText.toStdString(), "jey chyan 这权");

  const auto latXiaoheLong = corrector.buildLattice(QStringLiteral("vsllvsll"), 8);
  ASSERT_EQ(latXiaoheLong.cells.size(), 1u);
  EXPECT_TRUE(latXiaoheLong.cells[0].candidates.empty());
  EXPECT_TRUE(latXiaoheLong.cells[0].isZeroHitAlphabetic);

  // 3) 关闭全拼与国罗后，两者的 DP 切分均彻底失效（零泄漏）
  opts.enablePinyin = false;
  opts.enableGwoyeuRadicals = false;
  corrector.updateOptions(opts);
  EXPECT_TRUE(corrector.buildLattice(QStringLiteral("jeychyan"), 8).cells[0].isZeroHitAlphabetic);
}

TEST(FastCorrectorTest, DpSegmentationProtectsEnglishAndAutoResolvesOnlyUniqueGwoyeuWithBackspaceRevert) {
  using babel::fastpath::DictionaryEntry;
  using babel::fastpath::EnglishWordList;
  using babel::fastpath::FastCorrector;
  using babel::fastpath::FastCorrectorOptions;

  const std::vector<DictionaryEntry> pinyinEntries = {
      {1, "巴", "ba", "b", 300.0, "ba"},
      {2, "那", "na", "n", 300.0, "na"},
      {3, "我", "wo", "w", 6000.0, "wo"},
      {4, "今天", "jintian", "jt", 4000.0, "jin tian"},
      {5, "西", "xi", "x", 500.0, "xi"},
      {6, "安", "an", "a", 500.0, "an"},
      {7, "同", "tong", "t", 500.0, "tong"},
  };
  const std::vector<DictionaryEntry> gwoyeuEntries = {
      {1, "这", "jey", "j", 900.0, ""},
      {2, "权", "chyan", "c", 800.0, ""},
      {3, "西", "xi", "x", 500.0, ""},
      {4, "安", "an", "a", 500.0, ""},
      {5, "先", "xian", "x", 900.0, ""},
      {6, "同", "tong", "t", 600.0, ""},
  };
  const auto enList = EnglishWordList::fromWords({"banana"});

  FastCorrectorOptions opts;
  opts.enableEnglishCandidates = true;
  opts.enablePinyin = false;
  opts.enableGwoyeuRadicals = true;
  FastCorrector corrector(pinyinEntries, enList, opts, {}, gwoyeuEntries);

  // 1) 020 FR-005：纯国罗未登录多字 DP 切分仅输出 DpGwoyeuSegment 手动候选，绝不自动直出
  const auto dpLat = corrector.buildLattice(QStringLiteral("jeychyan "), 9);
  ASSERT_EQ(dpLat.cells.size(), 1u);
  ASSERT_FALSE(dpLat.cells[0].candidates.empty());
  EXPECT_EQ(dpLat.cells[0].candidates[0].source, CandidateEntry::Source::DpGwoyeuSegment);
  EXPECT_EQ(dpLat.cells[0].candidates[0].surfaceForm.toStdString(), "这权");
  EXPECT_EQ(dpLat.toDisplayText().toStdString(), "jeychyan");

  // 2) 国罗 DP 多路径歧义 ("xiantong ") 同样保留原文
  EXPECT_EQ(corrector.correct(QStringLiteral("xiantong ")).toStdString(), "xiantong");

  // 3) 残缺尾片 ("jeychy") 0 概率输出 DP 截断错字
  const auto partial = corrector.buildLattice(QStringLiteral("jeychy"), 6);
  for (const auto &c : partial.cells[0].candidates) {
    EXPECT_NE(c.source, CandidateEntry::Source::DpGwoyeuSegment);
  }

  // 4) 开启全拼下高频英文 ("banana") 保护与全拼 DP ("wojintian ") 保留原文
  opts.enablePinyin = true;
  corrector.updateOptions(opts);
  const auto bananaLat = corrector.buildLattice(QStringLiteral("banana "), 7);
  ASSERT_EQ(bananaLat.cells.size(), 1u);
  EXPECT_EQ(bananaLat.cells[0].candidates[0].source, CandidateEntry::Source::ExactEnglish);
  EXPECT_EQ(bananaLat.toDisplayText().toStdString(), "banana");

  EXPECT_EQ(corrector.correct(QStringLiteral("wojintian ")).toStdString(), "wojintian");
}

TEST(FastCorrectorTest, GwoyeuAuxiliaryRadicalFilteringAndCrossSchemeConservativeGuards) {
  using babel::fastpath::DictionaryEntry;
  using babel::fastpath::EnglishWordList;
  using babel::fastpath::FastCorrector;
  using babel::fastpath::FastCorrectorOptions;
  using babel::fastpath::GwoyeuRadicalTable;

  const std::vector<DictionaryEntry> pinyinEntries = {
      {1, "今天", "jintian", "jt", 4000.0, "jin tian"},
      {2, "金田", "jintian", "jt", 2000.0, "jin tian"},
      {3, "哎", "ai", "a", 500.0, "ai"},
      {4, "唉", "ai", "a", 400.0, "ai"},
  };
  const std::vector<DictionaryEntry> gwoyeuEntries = {
      {1, "覅", "fiaw", "f", 100.0, ""},
      {2, "哎", "ai", "a", 9070.0, ""},
      {3, "唉", "ai", "a", 7469.0, ""},
      {4, "哀", "ai", "a", 943.0, ""},
      {5, "艾", "ay", "a", 1025.0, ""},
      {6, "爱", "ay", "a", 27194.0, ""},
      {7, "佛", "for", "f", 500.0, ""},
      {8, "今天", "jintian", "j", 9000.0, ""},
      {9, "因为", "inwey", "i", 8000.0, ""},
      {10, "重音甲", "chongin", "c", 700.0, ""},
      {11, "重音乙", "chongin", "c", 500.0, ""},
      {12, "子", "tzyy", "t", 500.0, ""},
      {13, "的", "de", "d", 500.0, ""},
  };
  const GwoyeuRadicalTable radicals = GwoyeuRadicalTable::parseContent(
      "覅\t*\tv\n"
      "哎\tai\tk\n"
      "唉\tai\tkf\n"
      "哀\tai\tkz\n"
      "艾\tay\tc\n"
      "爱\tay\tclt\n"
      "佛\tfor\tp\n"
      "天\t*\td\n"
      "甲\t*\tfld\n"
      "乙\t*\tbk\n"
      "音\t*\tsn\n");
  const auto enList = EnglishWordList::fromWords({"for", "code"});

  FastCorrectorOptions opts;
  opts.enableEnglishCandidates = true;
  opts.enablePinyin = false;
  opts.enableGwoyeuRadicals = true;
  FastCorrector corrector(pinyinEntries, enList, opts, {}, gwoyeuEntries, radicals);

  // 1) 原生唯一单字 ("fiaw ") 与纯国罗词组 ("inwey " / "jintian ")：空格后保留原字母，首候选准确就位供 Tab/1 选择
  const auto fiawLat = corrector.buildLattice(QStringLiteral("fiaw "), 5);
  ASSERT_EQ(fiawLat.cells[0].candidates.size(), 1u);
  EXPECT_EQ(fiawLat.cells[0].candidates[0].surfaceForm.toStdString(), "覅");
  EXPECT_EQ(fiawLat.toDisplayText().toStdString(), "fiaw");

  const auto inweyLat = corrector.buildLattice(QStringLiteral("inwey "), 6);
  ASSERT_EQ(inweyLat.cells[0].candidates.size(), 1u);
  EXPECT_EQ(inweyLat.cells[0].candidates[0].surfaceForm.toStdString(), "因为");
  EXPECT_EQ(inweyLat.toDisplayText().toStdString(), "inwey");

  const auto jintianLat = corrector.buildLattice(QStringLiteral("jintian "), 8);
  ASSERT_EQ(jintianLat.cells[0].candidates.size(), 1u);
  EXPECT_EQ(jintianLat.cells[0].candidates[0].surfaceForm.toStdString(), "今天");
  EXPECT_EQ(jintianLat.toDisplayText().toStdString(), "jintian");

  // 2) 重码单字纯音码展示带全后缀提示（按权重排序：哎 9070 -> 唉 7469 -> 哀 943），敲空格保留原文
  const auto aiLat = corrector.buildLattice(QStringLiteral("ai "), 3);
  ASSERT_EQ(aiLat.cells[0].candidates.size(), 3u);
  EXPECT_EQ(aiLat.cells[0].candidates[0].displayText.toStdString(), "aik 哎");
  EXPECT_EQ(aiLat.cells[0].candidates[1].displayText.toStdString(), "aikf 唉");
  EXPECT_EQ(aiLat.cells[0].candidates[2].displayText.toStdString(), "aikz 哀");
  EXPECT_EQ(aiLat.toDisplayText().toStdString(), "ai");

  // 3) 短全后缀精确过滤 (aik -> 哎, ayc -> 艾) 与前缀早停过滤 (aycl -> 爱) 及长精确过滤 (aikf -> 唉)
  const auto expectFirstCandidate = [&](const QString &input, const std::string &expectedSurface,
                                        const std::string &expectedRaw) {
    const auto lat = corrector.buildLattice(input, input.size());
    ASSERT_FALSE(lat.cells.empty());
    ASSERT_FALSE(lat.cells[0].candidates.empty()) << input.toStdString();
    EXPECT_EQ(lat.cells[0].candidates[0].surfaceForm.toStdString(), expectedSurface) << input.toStdString();
    EXPECT_EQ(lat.toDisplayText().toStdString(), expectedRaw) << input.toStdString();
  };
  expectFirstCandidate(QStringLiteral("aik "), "哎", "aik");
  expectFirstCandidate(QStringLiteral("aikf "), "唉", "aikf");
  expectFirstCandidate(QStringLiteral("ayc "), "艾", "ayc");
  expectFirstCandidate(QStringLiteral("aycl "), "爱", "aycl");
  EXPECT_EQ(corrector.buildLattice(QStringLiteral("aycl"), 4).toDisplayText().toStdString(), "aycl");

  // 4) 重码词组末尾按需补末字形码消歧唯一收窄至第 1 候选；词中插码拒绝（"chongsnin" 不命中静态词）
  const auto chongAmbigLat = corrector.buildLattice(QStringLiteral("chongin "), 8);
  ASSERT_EQ(chongAmbigLat.cells[0].candidates.size(), 2u);
  EXPECT_EQ(chongAmbigLat.toDisplayText().toStdString(), "chongin");
  expectFirstCandidate(QStringLiteral("chonginf "), "重音甲", "chonginf");
  expectFirstCandidate(QStringLiteral("chonginb "), "重音乙", "chonginb");
  const auto midInsert = corrector.buildLattice(QStringLiteral("chongsnin"), 9);
  for (const auto &c : midInsert.cells[0].candidates) {
    EXPECT_NE(c.surfaceForm.toStdString(), "重音甲");
    EXPECT_NE(c.surfaceForm.toStdString(), "重音乙");
  }

  // 5) 英文优先保护 ("for ") 与双开全拼下优先级（英文 > 国罗 > 全拼）且一律不自动直出
  expectFirstCandidate(QStringLiteral("for "), "for", "for");
  opts.enablePinyin = true;
  corrector.updateOptions(opts);
  EXPECT_EQ(corrector.correct(QStringLiteral("jintian ")).toStdString(), "jintian");
  expectFirstCandidate(QStringLiteral("inwey "), "因为", "inwey");
  expectFirstCandidate(QStringLiteral("aik "), "哎", "aik");
}
