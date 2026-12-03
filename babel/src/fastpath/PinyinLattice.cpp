#include "babel/src/fastpath/PinyinLattice.h"

#include <algorithm>
#include <cstddef>

namespace babel::fastpath {

namespace {

constexpr std::size_t kMaxAnnotatedCandidates = 3;
constexpr double kMinAnnotatedCandidateWeight = 0.05;
constexpr double kMinRelativeWeightRatio = 0.40;

bool isPinyinCandidateSource(CandidateEntry::Source source) {
  return source == CandidateEntry::Source::FullPinyinTrie || source == CandidateEntry::Source::AbbrevTrie ||
         source == CandidateEntry::Source::EditDistanceFallback;
}

/// 慢流提示词候选筛选：仅用于 `toAnnotatedPromptText()` 降噪，不改动 `cell.candidates`。
/// 若当前格位已存在精确长度匹配的拼音候选，则跳过词尾前缀联想产生的不等长派生候选；
/// 保留置顶精确英文词条及权重达标的高置信候选（最多 3 项），避免尾部低权重同音字
/// 及多余后缀候选诱导小参数模型产生理解偏差或幻觉。
std::vector<const CandidateEntry *> selectAnnotatedCandidates(const PinyinLatticeCell &cell) {
  std::vector<const CandidateEntry *> selected;
  if (cell.candidates.empty()) {
    return selected;
  }
  bool hasExactPinyinMatch = false;
  for (const auto &c : cell.candidates) {
    if (!c.latinOriginLengthMismatch && isPinyinCandidateSource(c.source)) {
      hasExactPinyinMatch = true;
      break;
    }
  }

  double maxWeight = 0.0;
  for (const auto &c : cell.candidates) {
    if (hasExactPinyinMatch && c.latinOriginLengthMismatch) {
      continue;
    }
    if (c.normalizedWeight > maxWeight) {
      maxWeight = c.normalizedWeight;
    }
  }
  const double minEffectiveWeight =
      (maxWeight > 0.0) ? std::max(kMinAnnotatedCandidateWeight, maxWeight * kMinRelativeWeightRatio) : 0.0;

  for (std::size_t i = 0; i < cell.candidates.size() && selected.size() < kMaxAnnotatedCandidates; ++i) {
    const auto &c = cell.candidates[i];
    if (hasExactPinyinMatch && c.latinOriginLengthMismatch) {
      continue;
    }
    const bool isPinnedExactEnglish =
        (i == 0 && (c.source == CandidateEntry::Source::EnglishWordListPassthrough ||
                    c.source == CandidateEntry::Source::Passthrough));
    const bool passesWeight = (maxWeight <= 0.0) || (c.normalizedWeight >= minEffectiveWeight);
    if (isPinnedExactEnglish || passesWeight) {
      selected.push_back(&c);
    }
  }
  if (selected.empty()) {
    selected.push_back(&cell.candidates.front());
  }
  return selected;
}

bool looksLikeLatin(const QString &token) {
  if (token.isEmpty()) {
    return false;
  }
  for (const QChar &ch : token) {
    if (!ch.isLetter() || ch.unicode() > 127) {
      return false;
    }
  }
  return true;
}

/// bugfix: english-word-pinyin-misdetection 候选方向 4（纵深防御）：判断某格位
/// 是否属于"无歧义但高风险"的坍缩场景——候选数恰为 1，且该唯一候选标记了
/// `latinOriginLengthMismatch`（即来自拼音匹配管线对全字母 token 的非精确长度
/// 匹配，典型如 `want`→万台、`meeting`→客厅）。此类格位即便技术上"无歧义"，
/// 也不应完全丢失原始 token 的痕迹（assessment.md 风险条目）。
bool isRiskyLatinCollapse(const PinyinLatticeCell &cell) {
  return !cell.isAmbiguous() && cell.candidates.front().latinOriginLengthMismatch;
}

}  // namespace

QString PinyinLattice::toDisplayText() const {
  QString result;
  bool prevOutputWasLatin = false;
  bool firstCell = true;
  for (const auto &cell : cells) {
    if (cell.candidates.empty() && cell.manualOverride.isEmpty()) {
      continue;
    }
    const bool hasManualOverride = !cell.manualOverride.isEmpty();
    const QString &surface = hasManualOverride ? cell.manualOverride : cell.candidates.front().surfaceForm;
    const bool isLatin = looksLikeLatin(surface);
    // 沿用 001 FastCorrector::correct() 既有拼接规则：仅当相邻两个输出 token 均为
    // 英文时才保留一个分隔空格，贴合中英混排书写习惯。
    if (!firstCell && prevOutputWasLatin && isLatin) {
      result += QLatin1Char(' ');
    }
    result += surface;
    if (!hasManualOverride && isRiskyLatinCollapse(cell) && cell.originalToken != surface) {
      // 仅追加原始 token 本身（不含候选集合/权重），不违反 FR-008
      result += QLatin1Char('(');
      result += cell.originalToken;
      result += QLatin1Char(')');
    }
    prevOutputWasLatin = isLatin;
    firstCell = false;
  }
  return result;
}

QString PinyinLattice::toAnnotatedPromptText() const {
  QString result;
  bool prevOutputWasLatin = false;
  bool firstCell = true;
  const auto appendPlainSurface = [&](const QString &surface) {
    const bool isLatin = looksLikeLatin(surface);
    if (!firstCell && prevOutputWasLatin && isLatin) {
      result += QLatin1Char(' ');
    }
    result += surface;
    prevOutputWasLatin = isLatin;
    firstCell = false;
  };

  for (const auto &cell : cells) {
    if (!cell.manualOverride.isEmpty()) {
      appendPlainSurface(cell.manualOverride);
      continue;
    }
    if (cell.candidates.empty()) {
      continue;
    }
    const auto topSource = cell.candidates.front().source;
    // 未以反引号引导的英文单词（或普通透传格位）：只向慢流传递原英文纯文本，不展开补全候选列表。
    if (topSource == CandidateEntry::Source::EnglishWordListPassthrough ||
        topSource == CandidateEntry::Source::EnglishPrefixTrie ||
        (!cell.isPinyinGuided && topSource == CandidateEntry::Source::Passthrough)) {
      appendPlainSurface(cell.candidates.front().surfaceForm);
      continue;
    }
    const auto selected = selectAnnotatedCandidates(cell);
    if (selected.size() <= 1 && !isRiskyLatinCollapse(cell)) {
      appendPlainSurface(selected.front()->surfaceForm);
      continue;
    }
    // contracts/llm-prompt-annotation-contract.md：
    // ⟦原始token:候选1 权重1|候选2 权重2|...|候选N 权重N⟧（剥离前导反引号 `）。
    const QString promptToken =
        (cell.isPinyinGuided && cell.originalToken.startsWith(QLatin1Char('`')))
            ? cell.originalToken.mid(1)
            : cell.originalToken;
    result += QChar(0x27E6);  // ⟦
    result += promptToken;
    result += QLatin1Char(':');
    for (std::size_t i = 0; i < selected.size(); ++i) {
      if (i > 0) {
        result += QLatin1Char('|');
      }
      const auto *candidate = selected[i];
      result += candidate->surfaceForm;
      result += QLatin1Char(' ');
      result += QString::asprintf("%.2f", candidate->normalizedWeight);
    }
    result += QChar(0x27E7);  // ⟧
    prevOutputWasLatin = false;
    firstCell = false;
  }
  return result;
}

}  // namespace babel::fastpath
