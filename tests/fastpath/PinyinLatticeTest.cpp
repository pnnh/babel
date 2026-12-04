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
