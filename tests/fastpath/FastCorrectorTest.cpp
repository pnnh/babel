#include <gtest/gtest.h>

#include <chrono>
#include <vector>

#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/FastCorrector.h"

using babel::fastpath::EnglishWordList;
using babel::fastpath::FastCorrector;
using babel::fastpath::FastCorrectorOptions;

// T015 [US1]：中英混排（`` ` `` 引导拼音 + 英文透传/补全）正确性与延迟基准

TEST(FastCorrectorTest, CorrectsMixedPinyinDraftToChinese) {
  FastCorrector corrector;
  const QString result = corrector.correct(QStringLiteral("`wo `xiang `shuo `zhege idea `hen `hao"));
  EXPECT_EQ(result.toStdString(), std::string("我想说这个idea很好"));
}

TEST(FastCorrectorTest, KeepsUnrecognizedTokenUnchanged) {
  FastCorrector corrector;
  const QString result = corrector.correct(QStringLiteral("qzxxxxxxxxxxx"));
  EXPECT_EQ(result.toStdString(), std::string("qzxxxxxxxxxxx"));
}

TEST(FastCorrectorTest, ProximityFallbackDisabledByDefaultAndWorksWhenEnabled) {
  // 011：邻近键位编辑距离纠偏默认关闭，"hqo" 不再被猜测为汉字；显式开启时仍保留回退能力
  FastCorrector defaultCorrector;
  EXPECT_EQ(defaultCorrector.correct(QStringLiteral("`hqo")).toStdString(), std::string("hqo"));

  FastCorrectorOptions enabledOpts;
  enabledOpts.enableProximityFallback = true;
  FastCorrector enabledCorrector(babel::fastpath::builtinSeedDictionary(), EnglishWordList(), enabledOpts);
  EXPECT_EQ(enabledCorrector.correct(QStringLiteral("`hqo")).toStdString(), std::string("好"));
}

TEST(FastCorrectorTest, EndToEndLatencyIsReasonablyFast) {
  FastCorrector corrector;
  const auto start = std::chrono::steady_clock::now();
  corrector.correct(QStringLiteral("`wo `xiang `shuo `zhege idea `hen `hao"));
  const auto elapsed = std::chrono::steady_clock::now() - start;
  EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 50);
}

TEST(FastCorrectorTest, BuildLatticeProducesMultipleCandidatesForAmbiguousSyllable) {
  using babel::fastpath::DictionaryEntry;
  std::vector<DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  entries.push_back({0, "号", "hao", "h", 60.0});
  entries.push_back({0, "豪", "hao", "h", 40.0});
  FastCorrector corrector(entries);

  const auto lattice = corrector.buildLattice(QStringLiteral("`hao"));
  ASSERT_EQ(lattice.cells.size(), 1u);
  const auto &cell = lattice.cells.front();
  EXPECT_TRUE(cell.isPinyinGuided);
  EXPECT_TRUE(cell.isAmbiguous());
  EXPECT_GE(cell.candidates.size(), 3u);
  EXPECT_EQ(cell.candidates.front().surfaceForm.toStdString(), std::string("好"));
}

TEST(FastCorrectorTest, BuildLatticeCandidatesUseEditDistanceFallbackOnlyWhenEnabled) {
  using babel::fastpath::CandidateEntry;
  FastCorrectorOptions opts;
  opts.enableProximityFallback = true;
  FastCorrector corrector(babel::fastpath::builtinSeedDictionary(), EnglishWordList(), opts);
  const auto lattice = corrector.buildLattice(QStringLiteral("`hqo"));
  ASSERT_EQ(lattice.cells.size(), 1u);
  ASSERT_FALSE(lattice.cells.front().candidates.empty());
  EXPECT_EQ(lattice.cells.front().candidates.front().source, CandidateEntry::Source::EditDistanceFallback);
}

TEST(FastCorrectorTest, BuildLatticePassthroughForNonPinyinToken) {
  FastCorrector corrector;
  const auto lattice = corrector.buildLattice(QStringLiteral("已经是中文"));
  ASSERT_EQ(lattice.cells.size(), 1u);
  const auto &cell = lattice.cells.front();
  ASSERT_EQ(cell.candidates.size(), 1u);
  EXPECT_EQ(cell.candidates.front().source, babel::fastpath::CandidateEntry::Source::Passthrough);
  EXPECT_DOUBLE_EQ(cell.candidates.front().normalizedWeight, 1.0);
}

TEST(FastCorrectorTest, CorrectRemainsBackwardCompatibleViaToDisplayText) {
  FastCorrector corrector;
  const QString viaCorrect = corrector.correct(QStringLiteral("`wo `xiang `shuo `zhege idea `hen `hao"));
  const QString viaLattice =
      corrector.buildLattice(QStringLiteral("`wo `xiang `shuo `zhege idea `hen `hao")).toDisplayText();
  EXPECT_EQ(viaCorrect, viaLattice);
}

// 011：不加反引号 ` 的英文单词绝对不触发拼音检索；英文补全默认开启

TEST(FastCorrectorTest, EnglishWordWithoutBacktickNeverProducesChineseCandidates) {
  using babel::fastpath::CandidateEntry;
  using babel::fastpath::DictionaryEntry;
  std::vector<DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  entries.push_back({0, "万台", "wantai", "wt", 100.0});
  entries.push_back({0, "万", "want", "w", 100.0});
  FastCorrector corrector(entries, EnglishWordList::fromWords({"want", "wanted"}));

  const auto lattice = corrector.buildLattice(QStringLiteral("want"), 4);
  ASSERT_EQ(lattice.cells.size(), 1u);
  const auto &cell = lattice.cells.front();
  EXPECT_FALSE(cell.isPinyinGuided);
  ASSERT_EQ(cell.candidates.size(), 2u);
  EXPECT_EQ(cell.candidates[0].surfaceForm.toStdString(), std::string("want"));
  EXPECT_EQ(cell.candidates[0].source, CandidateEntry::Source::EnglishWordListPassthrough);
  EXPECT_EQ(cell.candidates[1].surfaceForm.toStdString(), std::string("wanted"));
  EXPECT_EQ(cell.candidates[1].source, CandidateEntry::Source::EnglishPrefixTrie);
  EXPECT_EQ(corrector.correct(QStringLiteral("want")).toStdString(), std::string("want"));
}

TEST(FastCorrectorTest, EnglishWordListLookupIsCaseInsensitive) {
  FastCorrector corrector(babel::fastpath::builtinSeedDictionary(), EnglishWordList::fromWords({"meeting"}));
  const auto lattice = corrector.buildLattice(QStringLiteral("Meeting"));
  ASSERT_EQ(lattice.cells.size(), 1u);
  EXPECT_EQ(lattice.cells.front().candidates.front().surfaceForm.toStdString(), std::string("Meeting"));
}

TEST(FastCorrectorTest, EmptyEnglishWordListDoesNotConvertUnbacktickedTokensToChinese) {
  FastCorrector corrector;
  const QString result = corrector.correct(QStringLiteral("`wo `xiang `shuo `zhege idea `hen `hao"));
  EXPECT_EQ(result.toStdString(), std::string("我想说这个idea很好"));
  // 未加反引号的 "hen" 保持英文原样
  EXPECT_EQ(corrector.correct(QStringLiteral("hen")).toStdString(), std::string("hen"));
}

TEST(FastCorrectorTest, SingleLetterEnglishTokenIsPreservedUnchanged) {
  using babel::fastpath::DictionaryEntry;
  std::vector<DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  entries.push_back({0, "级", "ji", "j", 100.0});
  entries.push_back({0, "哦", "e", "e", 100.0});
  FastCorrector corrector(entries);

  const auto lattice = corrector.buildLattice(QStringLiteral("I"));
  ASSERT_EQ(lattice.cells.size(), 1u);
  const auto &cell = lattice.cells.front();
  ASSERT_EQ(cell.candidates.size(), 1u);
  EXPECT_EQ(cell.candidates.front().surfaceForm.toStdString(), std::string("I"));
}

TEST(FastCorrectorTest, BacktickGuidedPinyinPrioritizesExactMatchOverPrefixNoiseAndAllowsMultiPage) {
  using babel::fastpath::DictionaryEntry;
  std::vector<DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  // 构造高频前缀溢出词 zai/zao 及简拼双字词 "障碍"(za)、"今天"(jt)，验证一律禁止简拼与前缀溢出污染
  entries.push_back({0, "在", "zai", "z", 5000.0});
  entries.push_back({0, "早", "zao", "z", 4000.0});
  entries.push_back({0, "障碍", "zhangai", "za", 6000.0});
  entries.push_back({0, "阻碍", "zuai", "za", 5500.0});
  entries.push_back({0, "今天", "jintian", "jt", 3000.0});
  entries.push_back({0, "咋", "za", "z", 300.0});
  const std::vector<std::string> zaChars = {
      "杂", "砸", "扎", "咱", "匝", "咂", "拶", "臜", "桚", "鉔", "偺",
  };
  double w = 250.0;
  for (const auto &ch : zaChars) {
    entries.push_back({0, ch, "za", "z", w});
    w -= 10.0;
  }
  FastCorrector corrector(entries, EnglishWordList::fromWords({"zap"}));

  const auto lattice = corrector.buildLattice(QStringLiteral("`za"), 3);
  ASSERT_EQ(lattice.cells.size(), 1u);
  const auto &cell = lattice.cells.front();
  EXPECT_TRUE(cell.isPinyinGuided);
  ASSERT_GE(cell.candidates.size(), 12u);
  EXPECT_EQ(cell.candidates.front().surfaceForm.toStdString(), std::string("咋"));
  for (const auto &cand : cell.candidates) {
    EXPECT_NE(cand.surfaceForm.toStdString(), std::string("在"));
    EXPECT_NE(cand.surfaceForm.toStdString(), std::string("早"));
    EXPECT_NE(cand.surfaceForm.toStdString(), std::string("障碍"));
    EXPECT_NE(cand.surfaceForm.toStdString(), std::string("阻碍"));
    EXPECT_NE(cand.surfaceForm.toStdString(), std::string("zap"));
  }

  // 简拼 "`jt" 已禁止，仅精确全拼 "`jintian" 可命中 "今天"
  EXPECT_EQ(corrector.correct(QStringLiteral("`jt")).toStdString(), std::string("jt"));
  EXPECT_EQ(corrector.correct(QStringLiteral("`jintian")).toStdString(), std::string("今天"));
}

TEST(FastCorrectorTest, IsWordBoundaryDelimiterRecognizesPunctuationExceptHyphenAndUnderscore) {
  EXPECT_TRUE(FastCorrector::isWordBoundaryDelimiter(QChar(' ')));
  EXPECT_TRUE(FastCorrector::isWordBoundaryDelimiter(QChar(',')));
  EXPECT_TRUE(FastCorrector::isWordBoundaryDelimiter(QChar(0xFF0C)));  // ，
  EXPECT_TRUE(FastCorrector::isWordBoundaryDelimiter(QChar(0x3002)));  // 。
  EXPECT_FALSE(FastCorrector::isWordBoundaryDelimiter(QChar('-')));
  EXPECT_FALSE(FastCorrector::isWordBoundaryDelimiter(QChar('_')));
  EXPECT_FALSE(FastCorrector::isWordBoundaryDelimiter(QChar(0xFF3F)));  // ＿
  EXPECT_FALSE(FastCorrector::isWordBoundaryDelimiter(QChar('a')));
}

TEST(FastCorrectorTest, BuildLatticeThreeStateTokenizerSplitsOnBacktickAndIsolatedBacktickPassthrough) {
  FastCorrector corrector(babel::fastpath::builtinSeedDictionary(), EnglishWordList::fromWords({"hen", "hence"}));
  const QString input = QStringLiteral("hen, `wo");
  const auto lattice = corrector.buildLattice(input, 3);  // 光标紧贴 ',' 左侧，锚定 "hen"

  ASSERT_EQ(lattice.cells.size(), 3u);
  EXPECT_EQ(lattice.cells[0].originalToken.toStdString(), "hen");
  EXPECT_FALSE(lattice.cells[0].isPinyinGuided);
  EXPECT_EQ(lattice.cells[0].tokenStart, 0);
  EXPECT_EQ(lattice.cells[0].tokenEnd, 3);
  EXPECT_EQ(lattice.cells[1].originalToken.toStdString(), ",");
  EXPECT_EQ(lattice.cells[2].originalToken.toStdString(), "`wo");
  EXPECT_TRUE(lattice.cells[2].isPinyinGuided);
  EXPECT_EQ(lattice.currentTokenIndex, 0);

  // 未引导英文词只保留英文及英文补全，不出现汉字 "很"
  ASSERT_GE(lattice.cells[0].candidates.size(), 2u);
  EXPECT_EQ(lattice.cells[0].candidates[0].surfaceForm.toStdString(), "hen");
  EXPECT_EQ(lattice.cells[0].candidates[1].surfaceForm.toStdString(), "hence");
  for (const auto &c : lattice.cells[0].candidates) {
    EXPECT_NE(c.surfaceForm.toStdString(), "很");
  }

  // 紧邻反引号切分与孤立反引号边界
  const auto splitLattice = corrector.buildLattice(QStringLiteral("today`bu `"), 8);
  ASSERT_EQ(splitLattice.cells.size(), 3u);
  EXPECT_EQ(splitLattice.cells[0].originalToken.toStdString(), "today");
  EXPECT_FALSE(splitLattice.cells[0].isPinyinGuided);
  EXPECT_EQ(splitLattice.cells[1].originalToken.toStdString(), "`bu");
  EXPECT_TRUE(splitLattice.cells[1].isPinyinGuided);
  EXPECT_EQ(splitLattice.cells[2].originalToken.toStdString(), "`");
  EXPECT_FALSE(splitLattice.cells[2].isPinyinGuided);
}

TEST(FastCorrectorTest, PrefixCompletionAndMultiSyllableSynthesisWork) {
  using babel::fastpath::DictionaryEntry;
  std::vector<DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  entries.push_back({0, "我", "wo", "w", 200.0});
  entries.push_back({0, "今天", "jintian", "jt", 180.0});
  FastCorrector corrector(entries, EnglishWordList::fromWords({"the", "that", "this"}));

  // 光标位于末尾 2 字母 "th"：保留原串 "th" 为首位，同时提供英文补全候选 "the"
  const auto prefixLattice = corrector.buildLattice(QStringLiteral("wo th"), 5);
  ASSERT_EQ(prefixLattice.cells.size(), 2u);
  EXPECT_EQ(prefixLattice.currentTokenIndex, 1);
  EXPECT_EQ(prefixLattice.cells[1].candidates[0].surfaceForm.toStdString(), "th");
  ASSERT_GE(prefixLattice.cells[1].candidates.size(), 2u);
  EXPECT_EQ(prefixLattice.cells[1].candidates[1].surfaceForm.toStdString(), "the");

  // 带 ` 的长连打拼音 "`wojintian" 自动合成多音节词组 "我今天"
  const auto joinedLattice = corrector.buildLattice(QStringLiteral("`wojintian"), 10);
  ASSERT_EQ(joinedLattice.cells.size(), 1u);
  EXPECT_TRUE(joinedLattice.cells[0].isPinyinGuided);
  EXPECT_EQ(joinedLattice.cells[0].candidates.front().surfaceForm.toStdString(), "我今天");
}

