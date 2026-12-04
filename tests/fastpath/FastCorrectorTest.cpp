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

  // 2) 多音节未收录连打 "wojintian" 不再自动切分合成为 "我今天"，视作整词零命中
  const auto joinedLattice = corrector.buildLattice(QStringLiteral("wojintian"), 9);
  ASSERT_EQ(joinedLattice.cells.size(), 1u);
  EXPECT_TRUE(joinedLattice.cells[0].candidates.empty());
  EXPECT_TRUE(joinedLattice.cells[0].isZeroHitAlphabetic);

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
