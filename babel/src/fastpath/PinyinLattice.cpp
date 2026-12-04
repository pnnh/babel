#include "babel/src/fastpath/PinyinLattice.h"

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

}  // namespace

QString PinyinLattice::toDisplayText() const {
  QString result;
  bool prevOutputWasLatin = false;
  bool firstCell = true;
  for (const auto &cell : cells) {
    const QString &surface = cell.manualOverride.isEmpty() ? cell.originalToken : cell.manualOverride;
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

}  // namespace babel::fastpath
