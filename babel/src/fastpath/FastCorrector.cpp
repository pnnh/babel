#include "babel/src/fastpath/FastCorrector.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <optional>
#include <sstream>
#include <unordered_set>
#include <vector>

#include "babel/src/fastpath/KeyboardProximityMap.h"

namespace babel::fastpath {

namespace {
bool looksLikeLatin(const std::string &token) {
  return !token.empty() && std::all_of(token.begin(), token.end(), [](unsigned char ch) { return std::isalpha(ch) != 0; });
}

std::string toLowerAscii(const std::string &input) {
  std::string out(input.size(), '\0');
  std::transform(input.begin(), input.end(), out.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return out;
}

/// 近似匹配回退阈值：与 001 既有实现一致（FR-003 容错范围）。
constexpr double kMaxAcceptableDistance = 1.5;

/// Top-K 候选规模上限（007/010 统一对齐为 9 个候选以匹配数字键 1–9）。
constexpr std::size_t kTopKCandidates = 9;

/// bugfix: english-word-pinyin-misdetection 候选方向 2 —— 编辑距离回退最小 token
/// 长度：短于该长度的全字母 token（典型如单字母 "I"）不参与编辑距离模糊匹配。
/// assessment.md 确认 `I`→级 等单字母碰撞源于此路径对任意长度 token 一视同仁；
/// 单/双字母 token 与词库中单字拼音（如 "e"/"a"）的编辑距离天然很小，极易产生
/// 与语义无关的"巧合"命中，而真实拼音场景下用户不会仅用单个字母表达一个完整
/// 拼音音节（最短合法拼音音节至少 2 个字母，如 "a"/"e" 除外的韵母音节，但这类
/// 极短合法拼音在真实输入中通常伴随完整词语场景出现，非孤立 token）。已用
/// `FastCorrectorTest.cpp` 既有正例（`hqo` 长度 3）验证该最小长度不影响既有编
/// 辑距离纠错召回率。
constexpr std::size_t kMinEditDistanceFallbackTokenLength = 2;

/// 标准现代汉语拼音合法音节表（含 "m", "n", "ng", "lv", "lve", "nv", "nve"）
const std::unordered_set<std::string> &validPinyinSyllables() {
  static const std::unordered_set<std::string> kSyllables = {
      "a",     "ai",    "an",    "ang",   "ao",    "ba",    "bai",   "ban",   "bang",  "bao",   "bei",   "ben",   "beng",
      "bi",    "bian",  "biao",  "bie",   "bin",   "bing",  "bo",    "bu",    "ca",    "cai",   "can",   "cang",  "cao",
      "ce",    "cei",   "cen",   "ceng",  "cha",   "chai",  "chan",  "chang", "chao",  "che",   "chen",  "cheng", "chi",
      "chong", "chou",  "chu",   "chua",  "chuai", "chuan", "chuang","chui",  "chun",  "chuo",  "ci",    "cong",  "cou",
      "cu",    "cuan",  "cui",   "cun",   "cuo",   "da",    "dai",   "dan",   "dang",  "dao",   "de",    "dei",   "den",
      "deng",  "di",    "dia",   "dian",  "diao",  "die",   "ding",  "diu",   "dong",  "dou",   "du",    "duan",  "dui",
      "dun",   "duo",   "e",     "ei",    "en",    "eng",   "er",    "fa",    "fan",   "fang",  "fei",   "fen",   "feng",
      "fo",    "fou",   "fu",    "ga",    "gai",   "gan",   "gang",  "gao",   "ge",    "gei",   "gen",   "geng",  "gong",
      "gou",   "gu",    "gua",   "guai",  "guan",  "guang", "gui",   "gun",   "guo",   "ha",    "hai",   "han",   "hang",
      "hao",   "he",    "hei",   "hen",   "heng",  "hong",  "hou",   "hu",    "hua",   "huai",  "huan",  "huang", "hui",
      "hun",   "huo",   "ji",    "jia",   "jian",  "jiang", "jiao",  "jie",   "jin",   "jing",  "jiong", "jiu",   "ju",
      "juan",  "jue",   "jun",   "ka",    "kai",   "kan",   "kang",  "kao",   "ke",    "kei",   "ken",   "keng",  "kong",
      "kou",   "ku",    "kua",   "kuai",  "kuan",  "kuang", "kui",   "kun",   "kuo",   "la",    "lai",   "lan",   "lang",
      "lao",   "le",    "lei",   "leng",  "li",    "lia",   "lian",  "liang", "liao",  "lie",   "lin",   "ling",  "liu",
      "lo",    "long",  "lou",   "lu",    "luan",  "lue",   "lun",   "luo",   "lv",    "lve",   "m",     "ma",    "mai",
      "man",   "mang",  "mao",   "me",    "mei",   "men",   "meng",  "mi",    "mian",  "miao",  "mie",   "min",   "ming",
      "miu",   "mo",    "mou",   "mu",    "n",     "na",    "nai",   "nan",   "nang",  "nao",   "ne",    "nei",   "nen",
      "neng",  "ng",    "ni",    "nian",  "niang", "niao",  "nie",   "nin",   "ning",  "niu",   "nong",  "nou",   "nu",
      "nuan",  "nue",   "nuo",   "nv",    "nve",   "o",     "ou",    "pa",    "pai",   "pan",   "pang",  "pao",   "pei",
      "pen",   "peng",  "pi",    "pian",  "piao",  "pie",   "pin",   "ping",  "po",    "pou",   "pu",    "qi",    "qia",
      "qian",  "qiang", "qiao",  "qie",   "qin",   "qing",  "qiong", "qiu",   "qu",    "quan",  "que",   "qun",   "ran",
      "rang",  "rao",   "re",    "ren",   "reng",  "ri",    "rong",  "rou",   "ru",    "rua",   "ruan",  "rui",   "run",
      "ruo",   "sa",    "sai",   "san",   "sang",  "sao",   "se",    "sen",   "seng",  "sha",   "shai",  "shan",  "shang",
      "shao",  "she",   "shei",  "shen",  "sheng", "shi",   "shou",  "shu",   "shua",  "shuai", "shuan", "shuang","shui",
      "shun",  "shuo",  "si",    "song",  "sou",   "su",    "suan",  "sui",   "sun",   "suo",   "ta",    "tai",   "tan",
      "tang",  "tao",   "te",    "teng",  "ti",    "tian",  "tiao",  "tie",   "ting",  "tong",  "tou",   "tu",    "tuan",
      "tui",   "tun",   "tuo",   "wa",    "wai",   "wan",   "wang",  "wei",   "wen",   "weng",  "wo",    "wu",    "xi",
      "xia",   "xian",  "xiang", "xiao",  "xie",   "xin",   "xing",  "xiong", "xiu",   "xu",    "xuan",  "xue",   "xun",
      "ya",    "yan",   "yang",  "yao",   "ye",    "yi",    "yin",   "ying",  "yo",    "yong",  "you",   "yu",    "yuan",
      "yue",   "yun",   "za",    "zai",   "zan",   "zang",  "zao",   "ze",    "zei",   "zen",   "zeng",  "zha",   "zhai",
      "zhan",  "zhang", "zhao",  "zhe",   "zhei",  "zhen",  "zheng", "zhi",   "zhong", "zhou",  "zhu",   "zhua",  "zhuai",
      "zhuan", "zhuang","zhui",  "zhun",  "zhuo",  "zi",    "zong",  "zou",   "zu",    "zuan",  "zui",   "zun",   "zuo",
  };
  return kSyllables;
}

/// 所有合法拼音音节的前缀集合（用于切分末尾未打完的不完整拼音片段，如 "zh" / "ti"）
const std::unordered_set<std::string> &validPinyinPrefixes() {
  static const std::unordered_set<std::string> kPrefixes = []() {
    std::unordered_set<std::string> prefixes;
    for (const auto &syl : validPinyinSyllables()) {
      for (std::size_t len = 1; len <= syl.size(); ++len) {
        prefixes.insert(syl.substr(0, len));
      }
    }
    return prefixes;
  }();
  return kPrefixes;
}

/// 对不含分隔符的一段连续小写拼音串执行带回溯的最优正向最大匹配切分
void segmentContiguousPinyin(const std::string &chunk, std::size_t chunkStartOffset,
                             std::vector<std::string> *outSyllables, std::vector<std::size_t> *outEndOffsets) {
  const std::size_t n = chunk.size();
  if (n == 0) {
    return;
  }

  const auto &syllables = validPinyinSyllables();
  const auto &prefixes = validPinyinPrefixes();

  struct DpCost {
    int unmatched = std::numeric_limits<int>::max() / 4;
    int trailingPrefix = 0;
    int syllableCount = std::numeric_limits<int>::max() / 4;

    bool operator<(const DpCost &other) const {
      if (unmatched != other.unmatched) return unmatched < other.unmatched;
      if (trailingPrefix != other.trailingPrefix) return trailingPrefix < other.trailingPrefix;
      return syllableCount < other.syllableCount;
    }
  };

  std::vector<DpCost> dp(n + 1);
  std::vector<std::size_t> nextStep(n, 1);
  dp[n] = DpCost{0, 0, 0};

  for (std::size_t i = n; i-- > 0;) {
    DpCost bestCost;
    std::size_t bestLen = 1;
    const std::size_t maxLen = std::min<std::size_t>(6, n - i);

    // 1. 尝试合法完整音节（从最长到最短优先，确保相同代价时采用正向最大匹配）
    for (std::size_t len = maxLen; len >= 1; --len) {
      const std::string sub = chunk.substr(i, len);
      if (syllables.count(sub) > 0) {
        const DpCost &tail = dp[i + len];
        const DpCost candidate{tail.unmatched, tail.trailingPrefix, 1 + tail.syllableCount};
        if (candidate < bestCost) {
          bestCost = candidate;
          bestLen = len;
        }
      }
    }

    // 2. 允许尾部未完结前缀片段（如 "zh", "ch", "sh" 等），避免强拆前序已成音节
    const std::size_t remLen = n - i;
    if (remLen <= 6 && prefixes.count(chunk.substr(i, remLen)) > 0) {
      const DpCost candidate{0, 1, 1};
      if (candidate < bestCost) {
        bestCost = candidate;
        bestLen = remLen;
      }
    }

    // 3. 兜底单字符步进（应对简拼如 "zg" 或生僻非法字母序列）
    {
      const DpCost &tail = dp[i + 1];
      const DpCost fallback{1 + tail.unmatched, tail.trailingPrefix, 1 + tail.syllableCount};
      if (fallback < bestCost) {
        bestCost = fallback;
        bestLen = 1;
      }
    }

    dp[i] = bestCost;
    nextStep[i] = bestLen;
  }

  std::size_t pos = 0;
  while (pos < n) {
    const std::size_t step = nextStep[pos];
    outSyllables->push_back(chunk.substr(pos, step));
    outEndOffsets->push_back(chunkStartOffset + pos + step);
    pos += step;
  }
}

/// 解析输入拼音串（支持 '\'' 显式分隔），输出切分音节及每个音节在 rawPinyin 中的结束字节偏移
void segmentRawPinyin(const std::string &normalizedRaw, std::vector<std::string> *outSyllables,
                      std::vector<std::size_t> *outEndOffsets, std::string *outCleanPinyin,
                      std::string *outFormattedPreedit) {
  outSyllables->clear();
  outEndOffsets->clear();
  outCleanPinyin->clear();
  outFormattedPreedit->clear();

  const std::size_t len = normalizedRaw.size();
  std::size_t i = 0;
  while (i < len) {
    if (normalizedRaw[i] == '\'') {
      // 将孤立或分隔的 '\'' 合并归入前一个音节消费区间，避免残留前导分隔符
      if (!outEndOffsets->empty()) {
        outEndOffsets->back() = i + 1;
      }
      ++i;
      continue;
    }

    const std::size_t start = i;
    while (i < len && normalizedRaw[i] != '\'') {
      ++i;
    }
    const std::string chunk = normalizedRaw.substr(start, i - start);
    *outCleanPinyin += chunk;
    segmentContiguousPinyin(chunk, start, outSyllables, outEndOffsets);
  }

  for (std::size_t idx = 0; idx < outSyllables->size(); ++idx) {
    if (idx > 0) {
      outFormattedPreedit->push_back(' ');
    }
    *outFormattedPreedit += (*outSyllables)[idx];
  }
}

struct MultiSyllableCandidate {
  std::string surfaceForm;
  double weight = 0.0;
};

/// 贪心最长词多音节组合（如 "wojintian" -> "我今天"、"zhege" -> "这个"）
std::optional<MultiSyllableCandidate> synthesizeMultiSyllableCandidate(
    const PinyinTrie &trie, const std::vector<std::string> &syllables, bool allowTrailingPrefixFallback) {
  if (syllables.size() < 2) {
    return std::nullopt;
  }
  std::string combinedSurface;
  double combinedWeight = 0.0;
  std::size_t idx = 0;

  while (idx < syllables.size()) {
    bool matchedPart = false;
    for (std::size_t endIdx = syllables.size(); endIdx > idx; --endIdx) {
      std::string subPinyin;
      for (std::size_t k = idx; k < endIdx; ++k) {
        subPinyin += syllables[k];
      }
      const auto exactHits = trie.queryExactFullPinyin(subPinyin, 1);
      if (!exactHits.empty()) {
        combinedSurface += exactHits.front().surfaceForm;
        combinedWeight += exactHits.front().weight;
        idx = endIdx;
        matchedPart = true;
        break;
      }
    }

    if (!matchedPart && allowTrailingPrefixFallback && idx + 1 == syllables.size()) {
      const std::string &single = syllables[idx];
      const auto prefixHits = trie.queryByFullPinyin(single, 1);
      if (!prefixHits.empty()) {
        combinedSurface += prefixHits.front().surfaceForm;
        combinedWeight += prefixHits.front().weight;
        ++idx;
        matchedPart = true;
      } else if (single.size() <= 2) {
        const auto abbrevHits = trie.queryExactAbbrev(single, 1);
        if (!abbrevHits.empty()) {
          combinedSurface += abbrevHits.front().surfaceForm;
          combinedWeight += abbrevHits.front().weight;
          ++idx;
          matchedPart = true;
        }
      }
    }

    if (!matchedPart) {
      return std::nullopt;
    }
  }

  if (combinedSurface.empty()) {
    return std::nullopt;
  }
  return MultiSyllableCandidate{std::move(combinedSurface), combinedWeight};
}

}  // namespace

FastCorrector::FastCorrector(std::vector<DictionaryEntry> entries, EnglishWordList commonEnglishWords)
    : m_entries(std::move(entries)), m_commonEnglishWords(std::move(commonEnglishWords)) {
  m_trie.build(m_entries);
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (!m_entries[i].pinyinFull.empty()) {
      m_entriesByPinyinLength[m_entries[i].pinyinFull.size()].push_back(i);
    }
  }
  // 按 frequencyWeight 降序排列每个长度桶内的下标：编辑距离回退命中 kMaxDpEvaluations
  // 安全阀截断时，优先消耗评估预算于高频词条，最大化在有限 DP 调用次数内找到
  // 高质量候选的概率（而非任由词库文件加载顺序决定评估优先级）。
  for (auto &[length, indices] : m_entriesByPinyinLength) {
    std::sort(indices.begin(), indices.end(), [this](std::size_t a, std::size_t b) {
      return m_entries[a].frequencyWeight > m_entries[b].frequencyWeight;
    });
  }
}

double FastCorrector::weightedEditDistance(const std::string &a, const std::string &b) const {
  const std::size_t n = a.size();
  const std::size_t m = b.size();
  std::vector<std::vector<double>> dp(n + 1, std::vector<double>(m + 1, 0.0));
  for (std::size_t i = 0; i <= n; ++i) {
    dp[i][0] = static_cast<double>(i);
  }
  for (std::size_t j = 0; j <= m; ++j) {
    dp[0][j] = static_cast<double>(j);
  }
  for (std::size_t i = 1; i <= n; ++i) {
    for (std::size_t j = 1; j <= m; ++j) {
      const double substCost = KeyboardProximityMap::proximityWeight(a[i - 1], b[j - 1]);
      dp[i][j] = std::min({
          dp[i - 1][j] + 1.0,            // 删除
          dp[i][j - 1] + 1.0,            // 插入
          dp[i - 1][j - 1] + substCost,  // 替换（含键位邻近加权）
      });
    }
  }
  return dp[n][m];
}

std::vector<CandidateEntry> FastCorrector::editDistanceFallbackCandidates(const std::string &token) const {
  std::vector<CandidateEntry> result;
  const std::size_t tokenLen = token.size();
  if (tokenLen == 0) {
    return result;
  }
  // bugfix: english-word-pinyin-misdetection 候选方向 2 —— 短于最小长度的
  // token（典型如单字母 "I"）不参与编辑距离模糊匹配，避免与词库单字拼音发生
  // "巧合"碰撞（assessment.md 确认的 I→级 根因）。
  if (tokenLen < kMinEditDistanceFallbackTokenLength) {
    return result;
  }
  // 长度差超过可接受阈值时，编辑距离下界（至少需要该数量次插入/删除）必然超过
  // kMaxAcceptableDistance，可安全跳过而不改变最终结果（纯性能优化）。
  const std::size_t maxLenDelta = static_cast<std::size_t>(kMaxAcceptableDistance);
  const std::size_t lowLen = (tokenLen > maxLenDelta) ? (tokenLen - maxLenDelta) : 0;
  const std::size_t highLen = tokenLen + maxLenDelta;
  const char tokenFirstChar = token.front();
  // 真实词库规模下（research.md §1，数十万条），单纯按长度分桶仍可能在某些
  // 长度桶留下数以万计的候选，对每一个都执行完整 DP 不可接受（曾实测单次
  // buildLattice() 调用触及该病态情形耗时达数秒，远超 FR-003/SC-002 的
  // <15ms 目标）。补充一条低成本启发式预筛：仅对"首字符相同或 QWERTY 键位
  // 邻近"的候选词条才执行完整编辑距离 DP——这不是对 kMaxAcceptableDistance
  // 语义的严格数学下界推导（存在插入/删除导致对齐错位的极端反例），而是一
  // 个在"近似键入纠错"场景下合理的性能/召回折衷（内部实现细节，宪章原则
  // IV），不改变 FR-003 对外承诺的延迟目标优先级。
  // 另设硬性 DP 调用次数上限（kMaxDpEvaluations）作为最后安全阀：无论长度分
  // 桶+首字符预筛后剩余候选规模如何，单次 buildLattice() 调用的最坏情况耗时
  // 均有确定上界，避免极端病态输入（如长串随机字母）阻塞 UI 线程。
  constexpr int kMaxDpEvaluations = 300;
  int dpEvaluations = 0;
  for (std::size_t len = lowLen; len <= highLen && dpEvaluations < kMaxDpEvaluations; ++len) {
    const auto it = m_entriesByPinyinLength.find(len);
    if (it == m_entriesByPinyinLength.end()) {
      continue;
    }
    for (const std::size_t idx : it->second) {
      if (dpEvaluations >= kMaxDpEvaluations) {
        break;
      }
      const auto &entry = m_entries[idx];
      if (entry.pinyinFull.empty()) {
        continue;
      }
      if (KeyboardProximityMap::proximityWeight(tokenFirstChar, entry.pinyinFull.front()) > 0.3) {
        continue;
      }
      ++dpEvaluations;
      const double distance = weightedEditDistance(token, entry.pinyinFull);
      if (distance > kMaxAcceptableDistance) {
        continue;
      }
      CandidateEntry c;
      c.surfaceForm = QString::fromStdString(entry.surfaceForm);
      // 距离越小、词频越高越可信；距离为 0 时等价于原始词频权重。
      c.rawWeight = entry.frequencyWeight / (1.0 + distance);
      c.source = CandidateEntry::Source::EditDistanceFallback;
      // bugfix: english-word-pinyin-misdetection 候选方向 4（纵深防御）——
      // 命中词条全拼长度与原始 token 长度不等时标记为"高风险"：编辑距离允许
      // 的插入/删除天然导致长度不等，这正是 `meeting`（7 字母）与候选词条全
      // 拼 `keting`（6 字母）这类合法英文单词被误判为拼音时的长度特征
      // （assessment.md 发现的 meeting→客厅 坍缩问题）。
      c.latinOriginLengthMismatch = (entry.pinyinFull.size() != tokenLen);
      result.push_back(std::move(c));
    }
  }
  return result;
}

bool FastCorrector::isWordBoundaryDelimiter(QChar ch) {
  if (ch.isSpace()) {
    return true;
  }
  // 连字符 `-`、下划线 `_` 与全角下划线 `＿` 不视为词边界（保留英文复合词或标识符完整）
  if (ch == QLatin1Char('-') || ch == QLatin1Char('_') || ch == QChar(0xFF3F)) {
    return false;
  }
  static const QString kPunctuation = QStringLiteral(",.!?;:()[]{}\"'/\\，。！？；：、（）【】《》“”‘’");
  return kPunctuation.contains(ch);
}

PinyinLatticeCell FastCorrector::buildLatticeCell(int tokenIndex, const std::string &token,
                                                   bool enablePrefixPrediction) const {
  PinyinLatticeCell cell;
  cell.tokenIndex = tokenIndex;
  cell.originalToken = QString::fromStdString(token);

  if (!looksLikeLatin(token)) {
    // 非拼音 token（已是中文或含标点）：透传格位，恒为单候选，权重 1.0
    CandidateEntry passthrough;
    passthrough.surfaceForm = QString::fromStdString(token);
    passthrough.rawWeight = 1.0;
    passthrough.normalizedWeight = 1.0;
    passthrough.source = CandidateEntry::Source::Passthrough;
    cell.candidates = {std::move(passthrough)};
    return cell;
  }

  const std::string lowerToken = toLowerAscii(token);
  std::vector<CandidateEntry> merged;
  std::unordered_set<std::string> seen;

  // 0) 精确英文常用词命中：取消短路逻辑，保留原大小写形式并参与与拼音候选的混合合并
  if (m_commonEnglishWords.contains(lowerToken)) {
    CandidateEntry enExact;
    enExact.surfaceForm = QString::fromStdString(token);
    enExact.rawWeight = std::max(1.0, m_commonEnglishWords.wordWeight(lowerToken));
    enExact.source = CandidateEntry::Source::EnglishWordListPassthrough;
    seen.insert(token);
    seen.insert(lowerToken);
    merged.push_back(std::move(enExact));
  }

  // 0b) 英文前缀联想（光标所在词且长度 >= 2 时触发）
  if (enablePrefixPrediction && lowerToken.size() >= 2) {
    for (const auto &match : m_commonEnglishWords.queryByPrefix(lowerToken, kTopKCandidates)) {
      if (!seen.insert(match.word).second) {
        continue;
      }
      CandidateEntry enPrefix;
      enPrefix.surfaceForm = QString::fromStdString(match.word);
      enPrefix.rawWeight = std::max(1.0, match.weight);
      enPrefix.source = CandidateEntry::Source::EnglishPrefixTrie;
      merged.push_back(std::move(enPrefix));
    }
  }

  // 1) 全拼 Trie 命中（前缀联想分支放宽溢出深度至 kMaxPrefixPredictionOverreach）
  const std::size_t pinyinOverreach = enablePrefixPrediction && lowerToken.size() >= 2
                                          ? PinyinTrie::kMaxPrefixPredictionOverreach
                                          : PinyinTrie::kMaxFullPinyinPrefixOverreach;
  for (const auto &match : m_trie.queryByFullPinyin(lowerToken, kTopKCandidates, pinyinOverreach)) {
    if (!seen.insert(match.surfaceForm).second) {
      continue;
    }
    CandidateEntry c;
    c.surfaceForm = QString::fromStdString(match.surfaceForm);
    c.rawWeight = match.weight;
    c.source = CandidateEntry::Source::FullPinyinTrie;
    c.latinOriginLengthMismatch = !match.exactLengthMatch;
    merged.push_back(std::move(c));
  }

  // 1b) 无整词精确命中时的连打多音节词组合成（如 "wojintian" -> "我今天"、"zhege" -> "这个"）
  if (lowerToken.size() >= 2 && m_trie.queryExactFullPinyin(lowerToken, 1).empty()) {
    std::vector<std::string> syllables;
    std::vector<std::size_t> endOffsets;
    segmentContiguousPinyin(lowerToken, 0, &syllables, &endOffsets);
    const auto &validSylls = validPinyinSyllables();
    const bool allValidSyllables =
        syllables.size() >= 2 &&
        std::all_of(syllables.begin(), syllables.end(),
                    [&validSylls](const std::string &syl) { return validSylls.count(syl) > 0; });
    if (allValidSyllables) {
      if (const auto combined = synthesizeMultiSyllableCandidate(m_trie, syllables, false)) {
        if (seen.insert(combined->surfaceForm).second) {
          CandidateEntry c;
          c.surfaceForm = QString::fromStdString(combined->surfaceForm);
          c.rawWeight = combined->weight;
          c.source = CandidateEntry::Source::FullPinyinTrie;
          merged.push_back(std::move(c));
        }
      }
    }
  }

  // 2) 简拼命中（token 较短，典型为首字母串，如 "zg" -> "这个"）
  if (lowerToken.size() <= 4) {
    for (const auto &match : m_trie.queryByAbbrev(lowerToken, kTopKCandidates)) {
      if (!seen.insert(match.surfaceForm).second) {
        continue;
      }
      CandidateEntry c;
      c.surfaceForm = QString::fromStdString(match.surfaceForm);
      c.rawWeight = match.weight;
      c.source = CandidateEntry::Source::AbbrevTrie;
      merged.push_back(std::move(c));
    }
  }

  // 3) 编辑距离近似匹配回退：仅当 Trie 全拼/简拼命中不足 Top-K 时才补充触发
  //    （合并而非仅取单一最优解，取代 001 correctToken() "任一来源命中即返回
  //    单值" 的提前截断逻辑）。真实词库规模下（research.md §1，数十万词条）
  //    若对每个 token 无条件触发编辑距离搜索：① 性能不可接受（即便已按长度
  //    分桶剪枝）；② 会把大量与原拼音实际无关、仅因候选词本身极高频而在
  //    "距离惩罚后权重"上意外反超真实 Trie 精确命中的噪声词注入候选集合，
  //    显著劣化 Lattice 候选质量（SC-001 语义正确率）。故严格延续 001
  //    "优先信任 Trie 精确/前缀命中，仅在其命中不足时才回退近似匹配"的既定
  //    优先级语义，仅将"回退单值"扩展为"回退补足多候选"。
  if (merged.size() < kTopKCandidates) {
    for (auto &c : editDistanceFallbackCandidates(lowerToken)) {
      const std::string key = c.surfaceForm.toStdString();
      if (!seen.insert(key).second) {
        continue;
      }
      merged.push_back(std::move(c));
    }
  }

  if (merged.empty()) {
    // 无任何命中：原样保留用户输入，避免丢失用户输入（延续 001 既有行为）。
    CandidateEntry c;
    c.surfaceForm = QString::fromStdString(token);
    c.rawWeight = 1.0;
    c.source = CandidateEntry::Source::EditDistanceFallback;
    merged.push_back(std::move(c));
  }

  // 按 rawWeight 降序排列，并将最佳英文候选（精确命中优先于前缀联想）置顶在编号 1，再截断 Top-K=9
  std::sort(merged.begin(), merged.end(),
            [](const CandidateEntry &a, const CandidateEntry &b) { return a.rawWeight > b.rawWeight; });
  auto bestEnglishIt = merged.end();
  for (auto it = merged.begin(); it != merged.end(); ++it) {
    if (it->source == CandidateEntry::Source::EnglishWordListPassthrough) {
      bestEnglishIt = it;
      break;
    }
    if (it->source == CandidateEntry::Source::EnglishPrefixTrie && bestEnglishIt == merged.end()) {
      bestEnglishIt = it;
    }
  }
  if (bestEnglishIt != merged.end() && bestEnglishIt != merged.begin()) {
    std::rotate(merged.begin(), bestEnglishIt, bestEnglishIt + 1);
  }

  if (merged.size() > kTopKCandidates) {
    merged.resize(kTopKCandidates);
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

ImeSegmentationResult FastCorrector::queryImePinyin(const std::string &rawPinyin, std::size_t maxCandidates) const {
  ImeSegmentationResult result;
  if (rawPinyin.empty() || maxCandidates == 0) {
    return result;
  }

  std::string normalizedRaw;
  normalizedRaw.reserve(rawPinyin.size());
  for (const unsigned char ch : rawPinyin) {
    normalizedRaw.push_back(static_cast<char>(std::tolower(ch)));
  }

  std::vector<std::size_t> syllableEndOffsets;
  std::string cleanPinyin;
  segmentRawPinyin(normalizedRaw, &result.syllables, &syllableEndOffsets, &cleanPinyin, &result.formattedPreedit);

  if (cleanPinyin.empty() || result.syllables.empty()) {
    result.candidates.push_back(ImeCandidate{normalizedRaw, normalizedRaw.size(), 1.0});
    if (result.formattedPreedit.empty()) {
      result.formattedPreedit = normalizedRaw;
    }
    return result;
  }

  std::unordered_set<std::string> seen;
  const auto appendCandidate = [&](const std::string &surfaceForm, std::size_t matchedLength, double weight) {
    if (result.candidates.size() >= maxCandidates || surfaceForm.empty()) {
      return;
    }
    if (!seen.insert(surfaceForm).second) {
      return;
    }
    result.candidates.push_back(ImeCandidate{surfaceForm, matchedLength, weight});
  };

  // 层级 1：整串精确全拼匹配（不经英文常用词表拦截）
  for (const auto &hit : m_trie.queryExactFullPinyin(cleanPinyin, maxCandidates)) {
    appendCandidate(hit.surfaceForm, normalizedRaw.size(), hit.weight);
  }

  // 层级 2：多音节贪心最长词合成整句候选（如 "wojintian" -> "我今天"）
  if (const auto combined = synthesizeMultiSyllableCandidate(m_trie, result.syllables, true)) {
    appendCandidate(combined->surfaceForm, normalizedRaw.size(), combined->weight);
  }

  // 层级 3：整串简拼匹配（如 "zg" -> "这个"、"n" -> "你"）
  if (cleanPinyin.size() <= 6) {
    for (const auto &hit : m_trie.queryExactAbbrev(cleanPinyin, 20)) {
      appendCandidate(hit.surfaceForm, normalizedRaw.size(), hit.weight);
    }
    if (cleanPinyin.size() == 1 && result.candidates.size() < 9) {
      for (const auto &hit : m_trie.queryByAbbrev(cleanPinyin, 20)) {
        appendCandidate(hit.surfaceForm, normalizedRaw.size(), hit.weight);
      }
    }
  }

  // 层级 4：多音节前缀词精确匹配（供步进选词消费前缀多音节词组）
  if (result.syllables.size() >= 2) {
    for (std::size_t k = result.syllables.size() - 1; k >= 2; --k) {
      std::string prefixPinyin;
      for (std::size_t i = 0; i < k; ++i) {
        prefixPinyin += result.syllables[i];
      }
      const std::size_t matchedBytes = syllableEndOffsets[k - 1];
      for (const auto &hit : m_trie.queryExactFullPinyin(prefixPinyin, 15)) {
        appendCandidate(hit.surfaceForm, matchedBytes, hit.weight);
      }
    }
  }

  // 层级 5：首音节候选集（供单字精确/前缀/简拼及容错兜底）
  const std::string &firstSyllable = result.syllables.front();
  const std::size_t firstMatchedBytes = syllableEndOffsets.front();

  for (const auto &hit : m_trie.queryExactFullPinyin(firstSyllable, maxCandidates)) {
    appendCandidate(hit.surfaceForm, firstMatchedBytes, hit.weight);
  }
  for (const auto &hit : m_trie.queryByFullPinyin(firstSyllable, 20)) {
    appendCandidate(hit.surfaceForm, firstMatchedBytes, hit.weight);
  }
  if (firstSyllable.size() <= 2 && firstSyllable != cleanPinyin) {
    for (const auto &hit : m_trie.queryExactAbbrev(firstSyllable, 20)) {
      appendCandidate(hit.surfaceForm, firstMatchedBytes, hit.weight);
    }
  }

  if (result.candidates.empty() && result.syllables.size() == 1 && cleanPinyin.size() >= 3) {
    auto fallback = editDistanceFallbackCandidates(cleanPinyin);
    std::sort(fallback.begin(), fallback.end(),
              [](const CandidateEntry &a, const CandidateEntry &b) { return a.rawWeight > b.rawWeight; });
    for (const auto &entry : fallback) {
      appendCandidate(entry.surfaceForm.toStdString(), normalizedRaw.size(), entry.rawWeight);
    }
  }

  // 兜底：若完全无命中则原样保留
  if (result.candidates.empty()) {
    appendCandidate(cleanPinyin, normalizedRaw.size(), 1.0);
  }

  return result;
}

}  // namespace babel::fastpath
