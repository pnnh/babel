#include "babel/src/fastpath/FastCorrector.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <unordered_set>
#include <vector>

namespace babel::fastpath {

namespace {

bool looksLikeLatin(const std::string &token) {
  return !token.empty() &&
         std::all_of(token.begin(), token.end(), [](unsigned char ch) { return std::isalpha(ch) != 0; });
}

std::string toLowerAscii(const std::string &input) {
  std::string out(input.size(), '\0');
  std::transform(input.begin(), input.end(), out.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return out;
}

/// Top-K 候选规模上限（10 页 * 每页 9 项 = 90 条）。
constexpr std::size_t kTopKCandidates = 90;
/// 候选单页槽位数（1–9）。
constexpr std::size_t kCandidatePageSize = 9;
/// 首页（第 1 页）每类前缀的基础可见配额上限。
constexpr std::size_t kFirstPagePrefixCategoryQuota = 3;

}  // namespace

FastCorrector::FastCorrector(std::vector<DictionaryEntry> entries, EnglishWordList commonEnglishWords,
                             FastCorrectorOptions options)
    : m_entries(std::move(entries)),
      m_commonEnglishWords(std::move(commonEnglishWords)),
      m_options(options) {
  m_trie.build(m_entries);
}

bool FastCorrector::isWordBoundaryDelimiter(QChar ch) {
  if (ch.isSpace()) {
    return true;
  }
  // 连字符 `-`、下划线 `_` 与全角下划线 `＿` 不视为词边界（保留英文复合词或标识符完整）
  if (ch == QLatin1Char('-') || ch == QLatin1Char('_') || ch == QChar(0xFF3F)) {
    return false;
  }
  // 013：反引号 ` 统一作为普通标点边界切分，不再作为拼音引导前缀
  static const QString kPunctuation = QStringLiteral(",.!?;:()[]{}\"'`/\\，。！？；：、（）【】《》“”‘’");
  return kPunctuation.contains(ch);
}

PinyinLatticeCell FastCorrector::buildLatticeCell(int tokenIndex, const std::string &token,
                                                   bool enablePrefixPrediction) const {
  PinyinLatticeCell cell;
  cell.tokenIndex = tokenIndex;
  cell.originalToken = QString::fromStdString(token);

  // 1) 非纯 ASCII 字母词元（数字、标点含反引号、已有中文等）：原样透传，恒为单候选
  if (!looksLikeLatin(token)) {
    CandidateEntry passthrough;
    passthrough.surfaceForm = cell.originalToken;
    passthrough.displayText = cell.originalToken;
    passthrough.rawWeight = 1.0;
    passthrough.normalizedWeight = 1.0;
    passthrough.source = CandidateEntry::Source::Passthrough;
    cell.candidates = {std::move(passthrough)};
    cell.isZeroHitAlphabetic = false;
    return cell;
  }

  // 2) 纯 ASCII 字母词元：统一检索精确英文、精确拼音单字/词组，
  //    当光标锚定且长度 >= 2 时按 maxPrefixOverreach (默认 6) 检索渐进前缀。
  const std::string lowerToken = toLowerAscii(token);

  std::vector<CandidateEntry> exactEntries;
  std::array<std::vector<CandidateEntry>, 3> prefixBuckets;  // [0]=PrefixEnglish, [1]=PrefixPinyinChar, [2]=PrefixPinyinWord
  std::unordered_set<std::string> seenKeys;

  const auto tryBuildAndTrack = [&](const std::string &surface, const std::string &display, double rawWeight,
                                    CandidateEntry::Source source, std::vector<CandidateEntry> *targetVec) {
    if (surface.empty() || !seenKeys.insert(display).second) {
      return;
    }
    CandidateEntry entry;
    entry.surfaceForm = QString::fromStdString(surface);
    entry.displayText = QString::fromStdString(display);
    entry.rawWeight = rawWeight;
    entry.source = source;
    targetVec->push_back(std::move(entry));
  };

  // 第 1 层：精确英文
  if (m_options.enableEnglishCandidates && m_commonEnglishWords.contains(lowerToken)) {
    const double w = std::max(1000.0, m_commonEnglishWords.wordWeight(lowerToken));
    tryBuildAndTrack(lowerToken, lowerToken, w, CandidateEntry::Source::ExactEnglish, &exactEntries);
  }

  // 第 2–3 层：精确拼音单字 + 精确拼音词组
  const auto exactPinyinHits = m_trie.queryExactFullPinyin(lowerToken, kTopKCandidates);
  std::vector<CandidateEntry> exactChars;
  std::vector<CandidateEntry> exactWords;
  for (const auto &match : exactPinyinHits) {
    const std::string display = match.matchedPinyin + " " + match.surfaceForm;
    if (match.isSingleChar) {
      tryBuildAndTrack(match.surfaceForm, display, match.weight, CandidateEntry::Source::ExactPinyinChar, &exactChars);
    } else {
      tryBuildAndTrack(match.surfaceForm, display, match.weight, CandidateEntry::Source::ExactPinyinWord, &exactWords);
    }
  }
  for (auto &c : exactChars) {
    exactEntries.push_back(std::move(c));
  }
  for (auto &c : exactWords) {
    exactEntries.push_back(std::move(c));
  }

  // 第 4–6 层：渐进前缀匹配（仅长度 >= 2 触发，最大溢出 maxPrefixOverreach = 6）
  if (enablePrefixPrediction && lowerToken.size() >= 2 && m_options.maxPrefixOverreach > 0) {
    // 第 4 层：英文前缀（排除精确词本身）
    if (m_options.enableEnglishCandidates) {
      const auto enPrefixHits =
          m_commonEnglishWords.queryByPrefix(lowerToken, kTopKCandidates, m_options.maxPrefixOverreach);
      for (const auto &match : enPrefixHits) {
        if (match.word == lowerToken) {
          continue;
        }
        tryBuildAndTrack(match.word, match.word, std::max(1.0, match.weight),
                         CandidateEntry::Source::PrefixEnglish, &prefixBuckets[0]);
      }
    }

    // 第 5–6 层：拼音单字前缀 + 拼音词组前缀
    const auto pyPrefixHits = m_trie.queryPrefixSplit(lowerToken, kTopKCandidates, kTopKCandidates,
                                                      m_options.maxPrefixOverreach);
    for (const auto &match : pyPrefixHits.singleChars) {
      const std::string display = match.matchedPinyin + " " + match.surfaceForm;
      tryBuildAndTrack(match.surfaceForm, display, match.weight, CandidateEntry::Source::PrefixPinyinChar,
                       &prefixBuckets[1]);
    }
    for (const auto &match : pyPrefixHits.multiWords) {
      const std::string display = match.matchedPinyin + " " + match.surfaceForm;
      tryBuildAndTrack(match.surfaceForm, display, match.weight, CandidateEntry::Source::PrefixPinyinWord,
                       &prefixBuckets[2]);
    }
  }

  // 汇总与方案 B 首页 9 槽位跨类配额排序
  std::vector<CandidateEntry> merged;
  merged.reserve(kTopKCandidates);

  for (auto &c : exactEntries) {
    if (merged.size() >= kTopKCandidates) {
      break;
    }
    merged.push_back(std::move(c));
  }

  std::array<std::size_t, 3> bucketOffsets{0, 0, 0};

  // 若精确命中未占满第 1 页（9 项），对三类前缀先按基础配额（各至多 3 条）填充首页，
  // 若有类别不足 3 条导致首页仍有空槽，则按同一顺序顺延补满第 1 页。
  if (merged.size() < kCandidatePageSize) {
    for (int g = 0; g < 3 && merged.size() < kCandidatePageSize; ++g) {
      const std::size_t room = kCandidatePageSize - merged.size();
      const std::size_t take =
          std::min({kFirstPagePrefixCategoryQuota, room, prefixBuckets[g].size() - bucketOffsets[g]});
      for (std::size_t k = 0; k < take; ++k) {
        merged.push_back(std::move(prefixBuckets[g][bucketOffsets[g]++]));
      }
    }
    for (int g = 0; g < 3 && merged.size() < kCandidatePageSize; ++g) {
      while (bucketOffsets[g] < prefixBuckets[g].size() && merged.size() < kCandidatePageSize) {
        merged.push_back(std::move(prefixBuckets[g][bucketOffsets[g]++]));
      }
    }
  }

  // 第 2 页起按方案 B 优先级顺序依次展开各前缀类剩余条目直至 kTopKCandidates（90 条）
  for (int g = 0; g < 3 && merged.size() < kTopKCandidates; ++g) {
    while (bucketOffsets[g] < prefixBuckets[g].size() && merged.size() < kTopKCandidates) {
      merged.push_back(std::move(prefixBuckets[g][bucketOffsets[g]++]));
    }
  }

  if (merged.empty()) {
    cell.isZeroHitAlphabetic = true;
    return cell;
  }

  double sum = 0.0;
  for (const auto &c : merged) {
    sum += c.rawWeight;
  }
  if (sum <= 0.0) {
    sum = 1.0;
  }
  for (auto &c : merged) {
    c.normalizedWeight = c.rawWeight / sum;
  }
  cell.isZeroHitAlphabetic = false;
  cell.candidates = std::move(merged);
  return cell;
}

PinyinLattice FastCorrector::buildLattice(const QString &rawInput, int cursorPosition) const {
  PinyinLattice lattice;
  lattice.builtAt = std::chrono::system_clock::now();

  struct TokenSpan {
    int start = 0;
    int end = 0;
    bool isPunctuation = false;
    std::string utf8;
  };
  std::vector<TokenSpan> spans;

  const int len = static_cast<int>(rawInput.size());
  int i = 0;
  while (i < len) {
    const QChar ch = rawInput[i];
    if (ch.isSpace()) {
      ++i;
      continue;
    }
    if (isWordBoundaryDelimiter(ch)) {
      TokenSpan span;
      span.start = i;
      span.end = i + 1;
      span.isPunctuation = true;
      span.utf8 = rawInput.mid(i, 1).toStdString();
      spans.push_back(std::move(span));
      ++i;
      continue;
    }
    const int start = i;
    while (i < len && !rawInput[i].isSpace() && !isWordBoundaryDelimiter(rawInput[i])) {
      ++i;
    }
    TokenSpan span;
    span.start = start;
    span.end = i;
    span.isPunctuation = false;
    span.utf8 = rawInput.mid(start, i - start).toStdString();
    spans.push_back(std::move(span));
  }

  if (cursorPosition >= 0 && !spans.empty()) {
    // 优先匹配非标点词格（例如 "hello,world" 光标紧贴 `,` 左侧时锚定 "hello"）
    for (std::size_t idx = 0; idx < spans.size(); ++idx) {
      if (!spans[idx].isPunctuation && spans[idx].start <= cursorPosition && cursorPosition <= spans[idx].end) {
        lattice.currentTokenIndex = static_cast<int>(idx);
        break;
      }
    }
    if (lattice.currentTokenIndex < 0) {
      for (std::size_t idx = 0; idx < spans.size(); ++idx) {
        if (spans[idx].start <= cursorPosition && cursorPosition <= spans[idx].end) {
          lattice.currentTokenIndex = static_cast<int>(idx);
          break;
        }
      }
    }
  }

  lattice.cells.reserve(spans.size());
  for (std::size_t idx = 0; idx < spans.size(); ++idx) {
    const bool enablePrefixPrediction = (static_cast<int>(idx) == lattice.currentTokenIndex);
    PinyinLatticeCell cell = buildLatticeCell(static_cast<int>(idx), spans[idx].utf8, enablePrefixPrediction);
    cell.tokenStart = spans[idx].start;
    cell.tokenEnd = spans[idx].end;
    lattice.cells.push_back(std::move(cell));
  }
  return lattice;
}

QString FastCorrector::correct(const QString &rawInput) const { return buildLattice(rawInput, -1).toDisplayText(); }

}  // namespace babel::fastpath
