#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "babel/src/fastpath/PinyinLattice.h"

using babel::fastpath::CandidateEntry;
using babel::fastpath::PinyinLattice;
using babel::fastpath::PinyinLatticeCell;

// T013 [US2]：PinyinLattice 单元测试（data-model.md §1，research.md §5.2/§5.3/§5.4，
// contracts/llm-prompt-annotation-contract.md）。先写测试，确认其在
// toDisplayText()/toAnnotatedPromptText() 实现完成前处于 FAIL 状态。

namespace {

CandidateEntry makeCandidate(const QString &surface, double rawWeight,
                              CandidateEntry::Source source = CandidateEntry::Source::FullPinyinTrie) {
  CandidateEntry c;
  c.surfaceForm = surface;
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

TEST(PinyinLatticeTest, PassthroughCellIsAlwaysSingleCandidateWeightOne) {
  PinyinLatticeCell cell;
  cell.tokenIndex = 0;
  cell.originalToken = QStringLiteral("，");
  CandidateEntry c;
  c.surfaceForm = QStringLiteral("，");
  c.rawWeight = 1.0;
  c.normalizedWeight = 1.0;
  c.source = CandidateEntry::Source::Passthrough;
  cell.candidates = {c};

  ASSERT_EQ(cell.candidates.size(), 1u);
  EXPECT_EQ(cell.candidates.front().source, CandidateEntry::Source::Passthrough);
  EXPECT_DOUBLE_EQ(cell.candidates.front().normalizedWeight, 1.0);
  EXPECT_FALSE(cell.isAmbiguous());
}

TEST(PinyinLatticeTest, ToDisplayTextTakesHighestWeightCandidatePerCell) {
  PinyinLattice lattice;

  PinyinLatticeCell cell0;
  cell0.tokenIndex = 0;
  cell0.originalToken = QStringLiteral("wo");
  cell0.candidates = {makeCandidate(QStringLiteral("我"), 100.0)};

  PinyinLatticeCell cell1;
  cell1.tokenIndex = 1;
  cell1.originalToken = QStringLiteral("chi");
  cell1.candidates = {makeCandidate(QStringLiteral("吃"), 0.42 * 100), makeCandidate(QStringLiteral("持"), 0.35 * 100),
                       makeCandidate(QStringLiteral("迟"), 0.15 * 100)};

  PinyinLatticeCell cell2;
  cell2.tokenIndex = 2;
  cell2.originalToken = QStringLiteral("idea");
  cell2.candidates = {makeCandidate(QStringLiteral("idea"), 80.0, CandidateEntry::Source::Passthrough)};

  lattice.cells = {cell0, cell1, cell2};

  // 相邻英文 token 间保留空格（沿用 001 FastCorrector::correct() 既有拼接规则）；
  // 规则仅在"上一个输出 token"与"当前输出 token"均为英文时才插入空格——"吃"
  // （中文）后紧跟 "idea"（英文）不满足该条件，故无空格："我吃idea"。
  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("我吃idea"));
}

TEST(PinyinLatticeTest, ToAnnotatedPromptTextOnlyAnnotatesAmbiguousCells) {
  PinyinLattice lattice;

  PinyinLatticeCell cell0;
  cell0.originalToken = QStringLiteral("wo");
  cell0.candidates = {makeCandidate(QStringLiteral("我"), 100.0)};

  PinyinLatticeCell cell1;
  cell1.originalToken = QStringLiteral("chi");
  CandidateEntry chi1 = makeCandidate(QStringLiteral("吃"), 42.0);
  chi1.normalizedWeight = 0.42;
  CandidateEntry chi2 = makeCandidate(QStringLiteral("持"), 35.0);
  chi2.normalizedWeight = 0.35;
  CandidateEntry chi3 = makeCandidate(QStringLiteral("迟"), 20.0);
  chi3.normalizedWeight = 0.20;
  cell1.candidates = {chi1, chi2, chi3};

  PinyinLatticeCell cell2;
  cell2.originalToken = QStringLiteral("le");
  cell2.candidates = {makeCandidate(QStringLiteral("了"), 100.0)};

  lattice.cells = {cell0, cell1, cell2};

  const QString annotated = lattice.toAnnotatedPromptText();
  EXPECT_EQ(annotated.toStdString(), std::string("我⟦chi:吃 0.42|持 0.35|迟 0.20⟧了"));
}

TEST(PinyinLatticeTest, CandidatesTruncatedToTopKEightByRawWeightDescending) {
  // research.md §5.4：每格位最多保留按 rawWeight 降序排列的前 K=8 个候选，
  // normalizedWeight 基于截断后子集重新计算（近似和为 1.00）。
  PinyinLatticeCell cell;
  cell.originalToken = QStringLiteral("yi");
  std::vector<CandidateEntry> raw;
  for (int i = 0; i < 12; ++i) {
    raw.push_back(makeCandidate(QStringLiteral("候选%1").arg(i), 12.0 - i));
  }
  // 模拟 FastCorrector::buildLattice() 的截断+归一化逻辑（此处直接构造截断后状态，
  // 因为 PinyinLattice 本身只是数据结构，截断发生在 FastCorrector 侧，T019）。
  std::sort(raw.begin(), raw.end(), [](const auto &a, const auto &b) { return a.rawWeight > b.rawWeight; });
  raw.resize(8);
  double sum = 0.0;
  for (const auto &c : raw) sum += c.rawWeight;
  for (auto &c : raw) c.normalizedWeight = c.rawWeight / sum;
  cell.candidates = raw;

  EXPECT_EQ(cell.candidates.size(), 8u);
  double normalizedSum = 0.0;
  for (const auto &c : cell.candidates) normalizedSum += c.normalizedWeight;
  EXPECT_NEAR(normalizedSum, 1.00, 0.01);
  // 候选0权重最高（12.0），应排在首位。
  EXPECT_EQ(cell.candidates.front().surfaceForm.toStdString(), std::string("候选0"));
}

// bugfix: english-word-pinyin-misdetection 候选方向 4（纵深防御）——"无歧义但
// 高风险坍缩"（候选数=1 且 `latinOriginLengthMismatch==true`）的格位不应被
// `toAnnotatedPromptText()`/`toDisplayText()` 完全静默抹除原始 token
// （assessment.md 发现的 meeting→客厅 坍缩问题）。

TEST(PinyinLatticeTest, ToAnnotatedPromptTextAnnotatesRiskySingleCandidateCollapse) {
  PinyinLattice lattice;

  PinyinLatticeCell safe;
  safe.originalToken = QStringLiteral("wo");
  safe.candidates = {makeCandidate(QStringLiteral("我"), 100.0)};  // 精确匹配，无风险标记

  PinyinLatticeCell risky;
  risky.originalToken = QStringLiteral("meeting");
  CandidateEntry collapsed = makeCandidate(QStringLiteral("客厅"), 100.0, CandidateEntry::Source::EditDistanceFallback);
  collapsed.normalizedWeight = 1.0;
  collapsed.latinOriginLengthMismatch = true;
  risky.candidates = {collapsed};

  lattice.cells = {safe, risky};

  const QString annotated = lattice.toAnnotatedPromptText();
  // "wo"->"我" 无风险标记，保持既有"无歧义格位不标注"行为；"meeting"->"客厅"
  // 即便候选数为 1（技术上无歧义），仍需按标注格式输出，确保慢流 LLM 能看到
  // 原始击键内容 "meeting"。
  EXPECT_EQ(annotated.toStdString(), std::string("我⟦meeting:客厅 1.00⟧"));
}

TEST(PinyinLatticeTest, ToDisplayTextAppendsOriginalTokenForRiskySingleCandidateCollapse) {
  PinyinLattice lattice;

  PinyinLatticeCell safe;
  safe.originalToken = QStringLiteral("wo");
  safe.candidates = {makeCandidate(QStringLiteral("我"), 100.0)};

  PinyinLatticeCell risky;
  risky.originalToken = QStringLiteral("meeting");
  CandidateEntry collapsed = makeCandidate(QStringLiteral("客厅"), 100.0, CandidateEntry::Source::EditDistanceFallback);
  collapsed.latinOriginLengthMismatch = true;
  risky.candidates = {collapsed};

  lattice.cells = {safe, risky};

  // FR-008 仍要求"MUST NOT 向用户呈现候选集合及其权重"：此处仅追加原始 token
  // 本身（不含权重/候选集合），用户可见的输入预览不会完全丢失 "meeting" 的痕迹。
  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("我客厅(meeting)"));
}

TEST(PinyinLatticeTest, ToDisplayTextDoesNotAppendTraceWhenNoActualSubstitutionHappened) {
  // "无命中原样保留"场景（surfaceForm == originalToken）即便标记了
  // latinOriginLengthMismatch（理论上不会发生，但此测试确保即使发生也不会产生
  // 冗余的 "token(token)" 输出），不应追加痕迹后缀。
  PinyinLatticeCell cell;
  cell.originalToken = QStringLiteral("xyz");
  CandidateEntry noHit = makeCandidate(QStringLiteral("xyz"), 1.0, CandidateEntry::Source::EditDistanceFallback);
  noHit.latinOriginLengthMismatch = true;
  cell.candidates = {noHit};

  PinyinLattice lattice;
  lattice.cells = {cell};

  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("xyz"));
}

TEST(PinyinLatticeTest, TracksTokenOffsetsCursorAnchorAndEnglishPrefixTrieSource) {
  PinyinLattice lattice;
  PinyinLatticeCell cell;
  cell.tokenIndex = 0;
  cell.tokenStart = 3;
  cell.tokenEnd = 5;
  cell.originalToken = QStringLiteral("th");
  cell.candidates = {
      makeCandidate(QStringLiteral("the"), 100.0, CandidateEntry::Source::EnglishPrefixTrie),
      makeCandidate(QStringLiteral("他"), 50.0, CandidateEntry::Source::AbbrevTrie),
  };
  lattice.cells = {cell};
  lattice.currentTokenIndex = 0;

  EXPECT_EQ(lattice.currentTokenIndex, 0);
  EXPECT_EQ(lattice.cells[0].tokenStart, 3);
  EXPECT_EQ(lattice.cells[0].tokenEnd, 5);
  EXPECT_EQ(lattice.cells[0].candidates[0].source, CandidateEntry::Source::EnglishPrefixTrie);
  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("the"));
}

TEST(PinyinLatticeTest, ToAnnotatedPromptTextPrunesLowWeightNoiseAndCollapsesDominantCell) {
  PinyinLattice lattice;

  // 1) 主导格位 "wo"：次选 0.01 远低于阈值，裁剪后仅剩 1 项 "我"，退化为纯文本不再加 ⟦⟧
  PinyinLatticeCell wo;
  wo.originalToken = QStringLiteral("wo");
  CandidateEntry wo0 = makeCandidate(QStringLiteral("我"), 98.0);
  wo0.normalizedWeight = 0.98;
  CandidateEntry wo1 = makeCandidate(QStringLiteral("握"), 1.0);
  wo1.normalizedWeight = 0.01;
  CandidateEntry wo2 = makeCandidate(QStringLiteral("窝"), 0.0);
  wo2.normalizedWeight = 0.00;
  wo.candidates = {wo0, wo1, wo2};

  // 2) 精确英文无歧义透传 "today"
  PinyinLatticeCell today;
  today.originalToken = QStringLiteral("today");
  CandidateEntry today0 = makeCandidate(QStringLiteral("today"), 1.0, CandidateEntry::Source::EnglishWordListPassthrough);
  today0.normalizedWeight = 1.0;
  today.candidates = {today0};

  // 3) 主导优势中文格位 "bushi"：次选 0.19 < 0.53 * 0.40 (0.212)，裁剪后坍缩为纯文本 "不是"
  PinyinLatticeCell bushi;
  bushi.originalToken = QStringLiteral("bushi");
  CandidateEntry b0 = makeCandidate(QStringLiteral("不是"), 53.0);
  b0.normalizedWeight = 0.53;
  CandidateEntry b1 = makeCandidate(QStringLiteral("不适"), 19.0);
  b1.normalizedWeight = 0.19;
  CandidateEntry b2 = makeCandidate(QStringLiteral("不时"), 14.0);
  b2.normalizedWeight = 0.14;
  CandidateEntry b3 = makeCandidate(QStringLiteral("不实"), 5.0);
  b3.normalizedWeight = 0.05;
  CandidateEntry b4 = makeCandidate(QStringLiteral("捕食"), 4.0);
  b4.normalizedWeight = 0.04;
  bushi.candidates = {b0, b1, b2, b3, b4};

  // 4) 反引号引导多候选拼音格位 "`za"：保留权重达标项（0.55 与 0.35 >= 0.55*0.40），淘汰尾部低权重同音噪声
  PinyinLatticeCell za;
  za.originalToken = QStringLiteral("`za");
  za.isPinyinGuided = true;
  CandidateEntry z0 = makeCandidate(QStringLiteral("杂"), 55.0);
  z0.normalizedWeight = 0.55;
  CandidateEntry z1 = makeCandidate(QStringLiteral("咋"), 35.0);
  z1.normalizedWeight = 0.35;
  CandidateEntry z2 = makeCandidate(QStringLiteral("砸"), 4.0);
  z2.normalizedWeight = 0.04;
  CandidateEntry z3 = makeCandidate(QStringLiteral("扎"), 3.0);
  z3.normalizedWeight = 0.03;
  CandidateEntry z4 = makeCandidate(QStringLiteral("咱"), 3.0);
  z4.normalizedWeight = 0.03;
  za.candidates = {z0, z1, z2, z3, z4};

  // 5) 精确中文 + 词尾前缀联想不等长候选 "gaoxing"：过滤 latinOriginLengthMismatch 派生词（如高权重 "高兴的"），退化输出 "高兴"
  PinyinLatticeCell gaoxing;
  gaoxing.originalToken = QStringLiteral("gaoxing");
  CandidateEntry g0 = makeCandidate(QStringLiteral("高兴"), 59.0);
  g0.normalizedWeight = 0.59;
  CandidateEntry g1 = makeCandidate(QStringLiteral("高兴的"), 30.0);
  g1.normalizedWeight = 0.30;
  g1.latinOriginLengthMismatch = true;
  CandidateEntry g2 = makeCandidate(QStringLiteral("高新"), 5.0);
  g2.normalizedWeight = 0.05;
  gaoxing.candidates = {g0, g1, g2};

  lattice.cells = {wo, today, bushi, za, gaoxing};

  const QString annotated = lattice.toAnnotatedPromptText();
  EXPECT_EQ(annotated.toStdString(),
            std::string("我today不是⟦za:杂 0.55|咋 0.35⟧高兴"));
  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("我today不是杂高兴"));
  // UI 候选栏依赖的完整 cell.candidates 列表未受裁剪影响
  EXPECT_EQ(lattice.cells[3].candidates.size(), 5u);
}

TEST(PinyinLatticeTest, ManualOverrideAndBacktickStrippingWorkInDisplayAndPromptText) {
  PinyinLattice lattice;

  // 1) 相邻英文单词 I + today + 英文前缀 tod：toAnnotatedPromptText 保留英文间空格且只传原词
  PinyinLatticeCell cellI;
  cellI.originalToken = QStringLiteral("I");
  cellI.isPinyinGuided = false;
  CandidateEntry i0 = makeCandidate(QStringLiteral("I"), 1.0, CandidateEntry::Source::Passthrough);
  i0.normalizedWeight = 1.0;
  cellI.candidates = {i0};

  PinyinLatticeCell tod;
  tod.originalToken = QStringLiteral("tod");
  tod.isPinyinGuided = false;
  CandidateEntry t0 = makeCandidate(QStringLiteral("tod"), 1.0, CandidateEntry::Source::Passthrough);
  t0.normalizedWeight = 0.2;
  CandidateEntry t1 = makeCandidate(QStringLiteral("today"), 4.0, CandidateEntry::Source::EnglishPrefixTrie);
  t1.normalizedWeight = 0.8;
  tod.candidates = {t0, t1};

  // 2) 反引号引导多候选词位 + 手动纠偏锁定（isPinyinGuided = true, manualOverride = "咋"）
  PinyinLatticeCell za;
  za.originalToken = QStringLiteral("`za");
  za.isPinyinGuided = true;
  za.manualOverride = QStringLiteral("咋");
  CandidateEntry z0 = makeCandidate(QStringLiteral("杂"), 60.0);
  z0.normalizedWeight = 0.60;
  CandidateEntry z1 = makeCandidate(QStringLiteral("咋"), 40.0);
  z1.normalizedWeight = 0.40;
  za.candidates = {z0, z1};

  // 3) 反引号引导多候选但未手动纠偏词位：传给慢流时自动剥离前导 `
  PinyinLatticeCell bu;
  bu.originalToken = QStringLiteral("`bu");
  bu.isPinyinGuided = true;
  CandidateEntry b0 = makeCandidate(QStringLiteral("不"), 55.0);
  b0.normalizedWeight = 0.55;
  CandidateEntry b1 = makeCandidate(QStringLiteral("补"), 45.0);
  b1.normalizedWeight = 0.45;
  bu.candidates = {b0, b1};

  lattice.cells = {cellI, tod, bu, za};

  EXPECT_EQ(lattice.toDisplayText().toStdString(), std::string("I tod不咋"));
  EXPECT_EQ(lattice.toAnnotatedPromptText().toStdString(),
            std::string("I tod⟦bu:不 0.55|补 0.45⟧咋"));
}

