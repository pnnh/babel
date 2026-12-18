#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "babel/src/fastpath/PinyinLattice.h"

using babel::fastpath::CandidateEntry;
using babel::fastpath::PinyinLattice;
using babel::fastpath::PinyinLatticeCell;

namespace {

CandidateEntry makeCandidate(const QString &surface, double rawWeight,
                             CandidateEntry::Source source = CandidateEntry::Source::ExactPinyinChar,
                             const QString &display = QString()) {
  CandidateEntry c;
  c.surfaceForm = surface;
  c.displayText = display.isEmpty() ? surface : display;
  c.rawWeight = rawWeight;
  c.source = source;
  return c;
}

}  // namespace

TEST(PinyinLatticeTest, IsAmbiguousReflectsCandidateCount) {
  PinyinLatticeCell single;
  single.candidates = {makeCandidate(QStringLiteral("吃"), 100.0)};
  EXPECT_FALSE(single.isAmbiguous());

  PinyinLatticeCell multi;
  multi.candidates = {makeCandidate(QStringLiteral("吃"), 100.0), makeCandidate(QStringLiteral("持"), 50.0)};
  EXPECT_TRUE(multi.isAmbiguous());
}

TEST(PinyinLatticeTest, PassthroughCellIsSingleCandidateAndZeroHitDefaultsFalse) {
  PinyinLatticeCell cell;
  cell.tokenIndex = 0;
  cell.originalToken = QStringLiteral("，");
  CandidateEntry c = makeCandidate(QStringLiteral("，"), 1.0, CandidateEntry::Source::Passthrough);
  c.normalizedWeight = 1.0;
  cell.candidates = {c};

  ASSERT_EQ(cell.candidates.size(), 1u);
  EXPECT_EQ(cell.candidates.front().source, CandidateEntry::Source::Passthrough);
  EXPECT_DOUBLE_EQ(cell.candidates.front().normalizedWeight, 1.0);
  EXPECT_FALSE(cell.isZeroHitAlphabetic);
  EXPECT_FALSE(cell.isAmbiguous());
}

TEST(PinyinLatticeTest, StrategyAPreservesOriginalTokenUnlessManualOverrideIsSet) {
  PinyinLattice lattice;

  // cell0：命中高权拼音候选，但用户未按数字键选择 -> 必须保留原文 "wo"
  PinyinLatticeCell cell0;
  cell0.tokenIndex = 0;
  cell0.originalToken = QStringLiteral("wo");
  cell0.candidates = {makeCandidate(QStringLiteral("我"), 100.0, CandidateEntry::Source::ExactPinyinChar,
                                    QStringLiteral("wo 我"))};

  // cell1：用户手动选中 "咋" -> manualOverride 生效，替换该格位输出
  PinyinLatticeCell cell1;
  cell1.tokenIndex = 1;
  cell1.originalToken = QStringLiteral("za");
  cell1.manualOverride = QStringLiteral("咋");
  cell1.candidates = {
      makeCandidate(QStringLiteral("杂"), 60.0, CandidateEntry::Source::ExactPinyinChar, QStringLiteral("za 杂")),
      makeCandidate(QStringLiteral("咋"), 40.0, CandidateEntry::Source::ExactPinyinChar, QStringLiteral("za 咋")),
  };

  // cell2：保留大小写的英文输入，未手动选择 -> 保持原文 "Idea" 与前面中文无多余空格，与后继英文留空格
  PinyinLatticeCell cell2;
  cell2.tokenIndex = 2;
  cell2.originalToken = QStringLiteral("Idea");
  cell2.candidates = {makeCandidate(QStringLiteral("idea"), 80.0, CandidateEntry::Source::ExactEnglish)};

  PinyinLatticeCell cell3;
  cell3.tokenIndex = 3;
  cell3.originalToken = QStringLiteral("Today");
  cell3.candidates = {makeCandidate(QStringLiteral("today"), 90.0, CandidateEntry::Source::ExactEnglish)};

  lattice.cells = {cell0, cell1, cell2, cell3};

  // cell0("wo") 未替换；cell1("咋") 为中文与前英文 "wo" 相邻不插空格；cell2("Idea") 与 cell3("Today") 同为英文插单空格
  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("wo咋Idea Today"));
  // 策略 A 下传给慢流的内容与展示纯文本一致，绝不包含 ⟦...⟧ 噪声标注
  EXPECT_EQ(lattice.toAnnotatedPromptText(), lattice.toDisplayText());
}

TEST(PinyinLatticeTest, ZeroHitAlphabeticCellKeepsOriginalTokenInStrategyARendering) {
  PinyinLatticeCell cell;
  cell.originalToken = QStringLiteral("wojintian");
  cell.isZeroHitAlphabetic = true;

  PinyinLattice lattice;
  lattice.cells = {cell};

  EXPECT_TRUE(lattice.cells[0].candidates.empty());
  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("wojintian"));
  EXPECT_EQ(lattice.toAnnotatedPromptText().toStdString(), std::string("wojintian"));
}

TEST(PinyinLatticeTest, TracksTokenOffsetsCursorAnchorAndSchemeBSources) {
  PinyinLattice lattice;
  PinyinLatticeCell cell;
  cell.tokenIndex = 0;
  cell.tokenStart = 3;
  cell.tokenEnd = 5;
  cell.originalToken = QStringLiteral("he");
  cell.candidates = {
      makeCandidate(QStringLiteral("he"), 1000.0, CandidateEntry::Source::ExactEnglish),
      makeCandidate(QStringLiteral("和"), 300.0, CandidateEntry::Source::ExactPinyinChar, QStringLiteral("he 和")),
      makeCandidate(QStringLiteral("hello"), 500.0, CandidateEntry::Source::PrefixEnglish),
      makeCandidate(QStringLiteral("黑"), 200.0, CandidateEntry::Source::PrefixPinyinChar, QStringLiteral("hei 黑")),
      makeCandidate(QStringLiteral("和气"), 150.0, CandidateEntry::Source::PrefixPinyinWord, QStringLiteral("heqi 和气")),
  };
  lattice.cells = {cell};
  lattice.currentTokenIndex = 0;

  EXPECT_EQ(lattice.currentTokenIndex, 0);
  EXPECT_EQ(lattice.cells[0].tokenStart, 3);
  EXPECT_EQ(lattice.cells[0].tokenEnd, 5);
  EXPECT_EQ(lattice.cells[0].candidates[0].source, CandidateEntry::Source::ExactEnglish);
  EXPECT_EQ(lattice.cells[0].candidates[3].displayText.toStdString(), std::string("hei 黑"));
  // 未选词时保持原文 "he"
  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("he"));
}

TEST(PinyinLatticeTest, SlowPathPromptInputBuildsCompactGlossWithAdaptiveQuotasAndExclusions) {
  PinyinLattice lattice;

  // 0) 纯英文无重码词 "computer" -> 不入表
  PinyinLatticeCell enCell;
  enCell.tokenIndex = 0;
  enCell.originalToken = QStringLiteral("computer");
  enCell.candidates = {
      makeCandidate(QStringLiteral("computer"), 1000.0, CandidateEntry::Source::ExactEnglish),
      makeCandidate(QStringLiteral("computers"), 500.0, CandidateEntry::Source::PrefixEnglish),
  };

  // 1) 已手动锁定 "wo" -> "我" -> 不入表且草稿替换
  PinyinLatticeCell lockedCell;
  lockedCell.tokenIndex = 1;
  lockedCell.originalToken = QStringLiteral("wo");
  lockedCell.manualOverride = QStringLiteral("我");
  lockedCell.candidates = {makeCandidate(QStringLiteral("我"), 200.0, CandidateEntry::Source::ExactPinyinChar)};

  // 2) 高频英文功能词撞码 "he" -> 首项标注 he(en)，后接最多 12 个单字且跨方案同词面去重
  PinyinLatticeCell funcCell;
  funcCell.tokenIndex = 2;
  funcCell.originalToken = QStringLiteral("he");
  funcCell.candidates = {makeCandidate(QStringLiteral("he"), 1000.0, CandidateEntry::Source::ExactEnglish)};
  for (int i = 0; i < 14; ++i) {
    funcCell.candidates.push_back(
        makeCandidate(QStringLiteral("和%1").arg(i), 500.0 - i, CandidateEntry::Source::ExactPinyinChar));
  }
  // 跨方案同词面 "和0" 应自动去重，不占额外槽位
  funcCell.candidates.push_back(makeCandidate(QStringLiteral("和0"), 300.0, CandidateEntry::Source::ExactGwoyeuChar));

  // 3) 多字词 "jintian" -> 截断至最多 5 个
  PinyinLatticeCell wordCell;
  wordCell.tokenIndex = 3;
  wordCell.originalToken = QStringLiteral("jintian");
  for (int i = 0; i < 7; ++i) {
    wordCell.candidates.push_back(
        makeCandidate(QStringLiteral("今天%1").arg(i), 400.0 - i, CandidateEntry::Source::ExactPinyinWord));
  }

  // 4) DP 动态切分 "womende" -> 截断至最多 3 个
  PinyinLatticeCell dpCell;
  dpCell.tokenIndex = 4;
  dpCell.originalToken = QStringLiteral("womende");
  for (int i = 0; i < 5; ++i) {
    dpCell.candidates.push_back(
        makeCandidate(QStringLiteral("我们的%1").arg(i), 300.0 - i, CandidateEntry::Source::DpPinyinSegment));
  }

  // 5) OOV 专名 "dgx" -> 不入表
  PinyinLatticeCell oovCell;
  oovCell.tokenIndex = 5;
  oovCell.originalToken = QStringLiteral("dgx");
  oovCell.isZeroHitAlphabetic = true;

  lattice.cells = {enCell, lockedCell, funcCell, wordCell, dpCell, oovCell};
  const auto promptInput = lattice.toSlowPathPromptInput();

  ASSERT_EQ(promptInput.glosses.size(), 3u);
  EXPECT_EQ(promptInput.glosses[0].originalToken, QStringLiteral("he"));
  EXPECT_TRUE(promptInput.glosses[0].hasEnglishExact);
  EXPECT_EQ(promptInput.glosses[0].chineseCandidates.size(), 12u);

  EXPECT_EQ(promptInput.glosses[1].originalToken, QStringLiteral("jintian"));
  EXPECT_FALSE(promptInput.glosses[1].hasEnglishExact);
  EXPECT_EQ(promptInput.glosses[1].chineseCandidates.size(), 5u);

  EXPECT_EQ(promptInput.glosses[2].originalToken, QStringLiteral("womende"));
  EXPECT_EQ(promptInput.glosses[2].chineseCandidates.size(), 3u);

  const QString formatted = promptInput.formatForSlowPath();
  EXPECT_TRUE(formatted.contains(QStringLiteral("\n歧义词参考：\n")));
  EXPECT_TRUE(formatted.contains(QStringLiteral("he=he(en)/和0/")));
  EXPECT_FALSE(formatted.contains(QStringLiteral("computer=")));
  EXPECT_FALSE(formatted.contains(QStringLiteral("wo=")));
  EXPECT_FALSE(formatted.contains(QStringLiteral("dgx=")));

  // 紧凑度校验：比等价 JSON 序列化至少减少 40% 结构字符开销
  const QString compactGlossPart = formatted.mid(formatted.indexOf(QStringLiteral("\n歧义词参考：")));
  const QString jsonMock =
      QStringLiteral("{\"he\":[\"he(en)\",\"和0\",\"和1\",\"和2\",\"和3\",\"和4\",\"和5\",\"和6\",\"和7\",\"和8\",\"和9\",\"和10\",\"和11\"],"
                     "\"jintian\":[\"今天0\",\"今天1\",\"今天2\",\"今天3\",\"今天4\"],"
                     "\"womende\":[\"我们的0\",\"我们的1\",\"我们的2\"]}");
  EXPECT_LT(compactGlossPart.size(), static_cast<qsizetype>(jsonMock.size() * 0.85));
}

TEST(PinyinLatticeTest, SlowPathPromptInputOmitsGlossBlockWhenNoAmbiguousChineseTokens) {
  PinyinLattice lattice;
  PinyinLatticeCell enCell;
  enCell.originalToken = QStringLiteral("hello");
  enCell.candidates = {makeCandidate(QStringLiteral("hello"), 1000.0, CandidateEntry::Source::ExactEnglish)};

  PinyinLatticeCell oovCell;
  oovCell.originalToken = QStringLiteral("dgx");
  oovCell.isZeroHitAlphabetic = true;

  lattice.cells = {enCell, oovCell};
  const auto promptInput = lattice.toSlowPathPromptInput();
  EXPECT_TRUE(promptInput.glosses.empty());
  EXPECT_EQ(promptInput.formatForSlowPath(), lattice.toDisplayText());
}
