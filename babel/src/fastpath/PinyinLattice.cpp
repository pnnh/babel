#include "babel/src/fastpath/PinyinLattice.h"

#include <QStringList>
#include <string>
#include <unordered_set>

namespace babel::fastpath {

namespace {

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

bool isChineseExactOrDpSource(CandidateEntry::Source src) {
  using S = CandidateEntry::Source;
  return src == S::ExactGwoyeuChar || src == S::ExactGwoyeuWord || src == S::ExactPinyinChar ||
         src == S::ExactPinyinWord || src == S::ExactXiaoheChar || src == S::ExactXiaoheWord ||
         src == S::DpGwoyeuSegment || src == S::DpPinyinSegment;
}

bool isMultiCharOrAuxiliarySource(CandidateEntry::Source src) {
  using S = CandidateEntry::Source;
  return src == S::ExactPinyinWord || src == S::ExactGwoyeuWord || src == S::ExactXiaoheWord ||
         src == S::ExactXiaoheChar;
}

bool isSingleCharExactSource(CandidateEntry::Source src) {
  using S = CandidateEntry::Source;
  return src == S::ExactPinyinChar || src == S::ExactGwoyeuChar;
}

}  // namespace

QString SlowPathPromptInput::formatForSlowPath() const {
  if (glosses.empty()) {
    return draftText;
  }
  QString out = draftText;
  out += QStringLiteral("\n歧义词参考：");
  for (const auto &gloss : glosses) {
    QStringList parts;
    if (gloss.hasEnglishExact) {
      parts << QStringLiteral("%1(en)").arg(gloss.originalToken);
    }
    for (const auto &cand : gloss.chineseCandidates) {
      parts << cand;
    }
    if (!parts.isEmpty()) {
      out += QStringLiteral("\n%1=%2").arg(gloss.originalToken, parts.join(QLatin1Char('/')));
    }
  }
  return out;
}

QString PinyinLattice::toDisplayText() const {
  QString result;
  bool prevOutputWasLatin = false;
  bool firstCell = true;
  for (const auto &cell : cells) {
    const QString &surface = cell.effectiveSurface();
    if (surface.isEmpty()) {
      continue;
    }
    const bool isLatin = looksLikeLatin(surface);
    // 相邻两个输出词元均为 ASCII 英文时保留单个分隔空格，贴合中英混排书写习惯。
    if (!firstCell && prevOutputWasLatin && isLatin) {
      result += QLatin1Char(' ');
    }
    result += surface;
    prevOutputWasLatin = isLatin;
    firstCell = false;
  }
  return result;
}

QString PinyinLattice::toAnnotatedPromptText() const {
  return toDisplayText();
}

SlowPathPromptInput PinyinLattice::toSlowPathPromptInput() const {
  SlowPathPromptInput input;
  input.draftText = toDisplayText();

  std::unordered_set<std::string> seenLowerTokens;
  for (const auto &cell : cells) {
    if (!cell.manualOverride.isEmpty() || cell.isZeroHitAlphabetic || !looksLikeLatin(cell.originalToken)) {
      continue;
    }

    bool hasEnglishExact = false;
    bool hasChineseExactOrDp = false;
    bool hasMultiOrAux = false;
    bool hasSingleCharExact = false;
    for (const auto &cand : cell.candidates) {
      if (cand.source == CandidateEntry::Source::ExactEnglish) {
        hasEnglishExact = true;
      } else if (isChineseExactOrDpSource(cand.source)) {
        hasChineseExactOrDp = true;
        if (isMultiCharOrAuxiliarySource(cand.source)) {
          hasMultiOrAux = true;
        } else if (isSingleCharExactSource(cand.source)) {
          hasSingleCharExact = true;
        }
      }
    }

    // 纯英文无重码词或仅有前缀预测无精确/DP命中的词元跳过参考表，防止噪声干扰
    if (!hasChineseExactOrDp) {
      continue;
    }

    const std::string lowerTok = cell.originalToken.toLower().toStdString();
    if (!seenLowerTokens.insert(lowerTok).second) {
      continue;
    }

    // 自适应配额：多字词/国罗词组/小鹤 -> 5；单音节全拼或纯国罗单字 -> 12；仅 DP 切分 -> 3
    std::size_t maxChineseQuota = 3;
    if (hasMultiOrAux) {
      maxChineseQuota = 5;
    } else if (hasSingleCharExact) {
      maxChineseQuota = 12;
    }

    AmbiguousTokenGloss gloss;
    gloss.originalToken = cell.originalToken;
    gloss.hasEnglishExact = hasEnglishExact;

    std::unordered_set<std::string> seenSurfaces;
    for (const auto &cand : cell.candidates) {
      if (!isChineseExactOrDpSource(cand.source) || cand.surfaceForm.isEmpty()) {
        continue;
      }
      const std::string utf8 = cand.surfaceForm.toUtf8().toStdString();
      if (!seenSurfaces.insert(utf8).second) {
        continue;
      }
      gloss.chineseCandidates.push_back(cand.surfaceForm);
      if (gloss.chineseCandidates.size() >= maxChineseQuota) {
        break;
      }
    }

    if (!gloss.chineseCandidates.empty()) {
      input.glosses.push_back(std::move(gloss));
    }
  }

  return input;
}

}  // namespace babel::fastpath
