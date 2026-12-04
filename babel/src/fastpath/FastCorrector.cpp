#include "babel/src/fastpath/FastCorrector.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <unordered_set>
#include <vector>

#include "babel/src/fastpath/UnspacedDpSegmenter.h"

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
                             FastCorrectorOptions options, XiaoheEncoder::ShapeMap xiaoheShapes,
                             std::vector<DictionaryEntry> gwoyeuEntries)
    : m_entries(std::move(entries)),
      m_commonEnglishWords(std::move(commonEnglishWords)),
      m_options(options),
      m_xiaoheShapes(std::move(xiaoheShapes)),
      m_gwoyeuEntries(std::move(gwoyeuEntries)) {
  rebuildActiveTries();
}

void FastCorrector::updateOptions(FastCorrectorOptions options) {
  m_options = options;
  rebuildActiveTries();
}

void FastCorrector::setAuxiliarySchemeData(XiaoheEncoder::ShapeMap xiaoheShapes,
                                           std::vector<DictionaryEntry> gwoyeuEntries) {
  m_xiaoheShapes = std::move(xiaoheShapes);
  m_gwoyeuEntries = std::move(gwoyeuEntries);
  rebuildActiveTries();
}

void FastCorrector::rebuildActiveTries() {
  if (m_options.enablePinyin) {
    m_trie.build(m_entries);
  } else {
    m_trie.build({});
  }

  if (m_options.enableXiaohe && !m_xiaoheShapes.empty()) {
    const auto xiaoheEntries = XiaoheEncoder::buildXiaoheEntries(m_entries, m_xiaoheShapes, 30000);
    m_xiaoheTrie.build(xiaoheEntries);
  } else {
    m_xiaoheTrie.build({});
  }

  if (m_options.enableGwoyeuRadicals && !m_gwoyeuEntries.empty()) {
    m_gwoyeuTrie.build(m_gwoyeuEntries);
  } else {
    m_gwoyeuTrie.build({});
  }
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
                                                   bool enablePrefixPrediction,
                                                   bool allowAutoResolve) const {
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

  // 2) 纯 ASCII 字母词元：按开启方案收集精确候选，
  //    固定精确优先级：精确英文 > 精确国罗+部首 > 精确全拼 > 精确小鹤，同 surfaceForm 去重；
  //    并同步采集已启用中文方案的全部精确 surface 供零歧义直出判定。
  const std::string lowerToken = toLowerAscii(token);

  std::vector<CandidateEntry> exactEntries;
  std::unordered_set<std::string> seenSurfaces;
  std::unordered_set<std::string> allChineseExactSurfaces;
  bool hasAuxExactHit = false;

  const auto tryBuildAndTrack = [&](const std::string &surface, const std::string &display, double rawWeight,
                                    CandidateEntry::Source source, std::vector<CandidateEntry> *targetVec) {
    if (surface.empty() || !seenSurfaces.insert(surface).second) {
      return;
    }
    CandidateEntry entry;
    entry.surfaceForm = QString::fromStdString(surface);
    entry.displayText = QString::fromStdString(display);
    entry.rawWeight = rawWeight;
    entry.source = source;
    targetVec->push_back(std::move(entry));
  };

  const auto appendChineseExactScheme = [&](const PinyinTrie &trie, CandidateEntry::Source charSrc,
                                            CandidateEntry::Source wordSrc, bool isAuxScheme) -> bool {
    const auto hits = trie.queryExactFullPinyin(lowerToken, kTopKCandidates);
    std::vector<CandidateEntry> chars;
    std::vector<CandidateEntry> words;
    for (const auto &match : hits) {
      if (!match.surfaceForm.empty()) {
        allChineseExactSurfaces.insert(match.surfaceForm);
        if (isAuxScheme) {
          hasAuxExactHit = true;
        }
      }
      const std::string display = match.matchedPinyin + " " + match.surfaceForm;
      if (match.isSingleChar) {
        tryBuildAndTrack(match.surfaceForm, display, match.weight, charSrc, &chars);
      } else {
        tryBuildAndTrack(match.surfaceForm, display, match.weight, wordSrc, &words);
      }
    }
    for (auto &c : chars) {
      exactEntries.push_back(std::move(c));
    }
    for (auto &c : words) {
      exactEntries.push_back(std::move(c));
    }
    return !hits.empty();
  };

  // 第 1 层：精确英文
  if (m_options.enableEnglishCandidates && m_commonEnglishWords.contains(lowerToken)) {
    const double w = std::max(1000.0, m_commonEnglishWords.wordWeight(lowerToken));
    tryBuildAndTrack(lowerToken, lowerToken, w, CandidateEntry::Source::ExactEnglish, &exactEntries);
  }

  // 第 2 层：精确国罗+部首
  bool hasGwoyeuExactHit = false;
  if (m_options.enableGwoyeuRadicals) {
    hasGwoyeuExactHit =
        appendChineseExactScheme(m_gwoyeuTrie, CandidateEntry::Source::ExactGwoyeuChar,
                                 CandidateEntry::Source::ExactGwoyeuWord, true);
  }

  // 第 3 层：精确全拼
  bool hasPinyinExactHit = false;
  if (m_options.enablePinyin) {
    hasPinyinExactHit =
        appendChineseExactScheme(m_trie, CandidateEntry::Source::ExactPinyinChar,
                                 CandidateEntry::Source::ExactPinyinWord, false);
  }

  // 第 4 层：精确小鹤音形
  if (m_options.enableXiaohe) {
    appendChineseExactScheme(m_xiaoheTrie, CandidateEntry::Source::ExactXiaoheChar,
                             CandidateEntry::Source::ExactXiaoheWord, true);
  }

  // 4c/4d 动态切分层（019-unspaced-dp-segmentation）：
  // 静态表未精确命中时，对国罗+部首与全拼执行基于 8105 单字 + 精简词表的 100% 全覆盖 DP 切分；
  // 小鹤音形严禁免空格多字 DP 切分；全拼 DP 仅作跨方案冲突统计与候选手动选词，绝不置 hasAuxExactHit。
  std::vector<CandidateEntry> dpEntries;
  bool dpGwoyeuAmbiguous = false;
  if (m_options.enableGwoyeuRadicals && !hasGwoyeuExactHit) {
    const auto dpGwoyeu = UnspacedDpSegmenter::segment(
        m_gwoyeuTrie, lowerToken, UnspacedDpSegmenter::kMaxGwoyeuInputLength,
        UnspacedDpSegmenter::kDefaultMaxResults);
    if (!dpGwoyeu.candidates.empty()) {
      hasAuxExactHit = true;
      dpGwoyeuAmbiguous = dpGwoyeu.hasMultipleDistinctSurfaces;
      for (const auto &cand : dpGwoyeu.candidates) {
        allChineseExactSurfaces.insert(cand.surfaceForm);
        const std::string display = cand.spacedMatchedCode + " " + cand.surfaceForm;
        tryBuildAndTrack(cand.surfaceForm, display, cand.effectiveWeight,
                         CandidateEntry::Source::DpGwoyeuSegment, &dpEntries);
      }
    }
  }
  if (m_options.enablePinyin && !hasPinyinExactHit) {
    const auto dpPinyin = UnspacedDpSegmenter::segment(
        m_trie, lowerToken, UnspacedDpSegmenter::kMaxPinyinInputLength,
        UnspacedDpSegmenter::kDefaultMaxResults);
    for (const auto &cand : dpPinyin.candidates) {
      allChineseExactSurfaces.insert(cand.surfaceForm);
      const std::string display = cand.spacedMatchedCode + " " + cand.surfaceForm;
      tryBuildAndTrack(cand.surfaceForm, display, cand.effectiveWeight,
                       CandidateEntry::Source::DpPinyinSegment, &dpEntries);
    }
  }

  // 零歧义分隔符自动直出判定（FR-010 / 019 FR-007）：
  // 1) 调用侧允许直出（非当前编辑词元且已由空白/标点分隔符封闭）
  // 2) 开启了“无歧义编码自动转写”及至少一种辅助方案（国罗或小鹤）
  // 3) 不命中高频英文常用词表（即使开启与否均保护常见英文词）
  // 4) 命中至少 1 条辅助方案精确结果或唯一国罗 DP 结果，且全部开启中文方案中无异字冲突
  if (allowAutoResolve && m_options.autoResolveUnambiguous &&
      (m_options.enableGwoyeuRadicals || m_options.enableXiaohe) &&
      !m_commonEnglishWords.contains(lowerToken) && hasAuxExactHit &&
      !dpGwoyeuAmbiguous && allChineseExactSurfaces.size() == 1u) {
    cell.autoResolvedSurface = QString::fromStdString(*allChineseExactSurfaces.begin());
  }

  // 渐进前缀匹配（仅长度 >= 2 触发，最大溢出 maxPrefixOverreach = 6）
  // 桶顺序：[0]=English, [1]=GwoyeuChar, [2]=GwoyeuWord, [3]=PinyinChar, [4]=PinyinWord,
  //         [5]=XiaoheChar, [6]=XiaoheWord
  std::array<std::vector<CandidateEntry>, 7> prefixBuckets;
  if (enablePrefixPrediction && lowerToken.size() >= 2 && m_options.maxPrefixOverreach > 0) {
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

    const auto appendChinesePrefixScheme = [&](const PinyinTrie &trie, CandidateEntry::Source charSrc,
                                               CandidateEntry::Source wordSrc, std::size_t charBucketIdx,
                                               std::size_t wordBucketIdx) {
      const auto hits =
          trie.queryPrefixSplit(lowerToken, kTopKCandidates, kTopKCandidates, m_options.maxPrefixOverreach);
      for (const auto &match : hits.singleChars) {
        const std::string display = match.matchedPinyin + " " + match.surfaceForm;
        tryBuildAndTrack(match.surfaceForm, display, match.weight, charSrc, &prefixBuckets[charBucketIdx]);
      }
      for (const auto &match : hits.multiWords) {
        const std::string display = match.matchedPinyin + " " + match.surfaceForm;
        tryBuildAndTrack(match.surfaceForm, display, match.weight, wordSrc, &prefixBuckets[wordBucketIdx]);
      }
    };

    if (m_options.enableGwoyeuRadicals) {
      appendChinesePrefixScheme(m_gwoyeuTrie, CandidateEntry::Source::PrefixGwoyeuChar,
                                CandidateEntry::Source::PrefixGwoyeuWord, 1, 2);
    }
    if (m_options.enablePinyin) {
      appendChinesePrefixScheme(m_trie, CandidateEntry::Source::PrefixPinyinChar,
                                CandidateEntry::Source::PrefixPinyinWord, 3, 4);
    }
    if (m_options.enableXiaohe) {
      appendChinesePrefixScheme(m_xiaoheTrie, CandidateEntry::Source::PrefixXiaoheChar,
                                CandidateEntry::Source::PrefixXiaoheWord, 5, 6);
    }
  }

  // 汇总与首页 9 槽位跨类公平配额排序
  std::vector<CandidateEntry> merged;
  merged.reserve(kTopKCandidates);

  for (auto &c : exactEntries) {
    if (merged.size() >= kTopKCandidates) {
      break;
    }
    merged.push_back(std::move(c));
  }

  for (auto &c : dpEntries) {
    if (merged.size() >= kTopKCandidates) {
      break;
    }
    merged.push_back(std::move(c));
  }

  std::array<std::size_t, 7> bucketOffsets{};
  if (merged.size() < kCandidatePageSize) {
    for (std::size_t g = 0; g < prefixBuckets.size() && merged.size() < kCandidatePageSize; ++g) {
      const std::size_t room = kCandidatePageSize - merged.size();
      const std::size_t take =
          std::min({kFirstPagePrefixCategoryQuota, room, prefixBuckets[g].size() - bucketOffsets[g]});
      for (std::size_t k = 0; k < take; ++k) {
        merged.push_back(std::move(prefixBuckets[g][bucketOffsets[g]++]));
      }
    }
    for (std::size_t g = 0; g < prefixBuckets.size() && merged.size() < kCandidatePageSize; ++g) {
      while (bucketOffsets[g] < prefixBuckets[g].size() && merged.size() < kCandidatePageSize) {
        merged.push_back(std::move(prefixBuckets[g][bucketOffsets[g]++]));
      }
    }
  }

  for (std::size_t g = 0; g < prefixBuckets.size() && merged.size() < kTopKCandidates; ++g) {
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
    const bool allowAutoResolve =
        !spans[idx].isPunctuation && !enablePrefixPrediction && (spans[idx].end < len);
    PinyinLatticeCell cell =
        buildLatticeCell(static_cast<int>(idx), spans[idx].utf8, enablePrefixPrediction, allowAutoResolve);
    cell.tokenStart = spans[idx].start;
    cell.tokenEnd = spans[idx].end;
    lattice.cells.push_back(std::move(cell));
  }
  return lattice;
}

QString FastCorrector::correct(const QString &rawInput) const { return buildLattice(rawInput, -1).toDisplayText(); }

}  // namespace babel::fastpath
