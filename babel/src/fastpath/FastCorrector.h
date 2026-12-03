#pragma once

#include <QString>
#include <string>
#include <unordered_map>
#include <vector>

#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/PinyinLattice.h"
#include "babel/src/fastpath/PinyinTrie.h"

namespace babel::fastpath {

/// 输入法单条候选词及其消费的原始拼音长度
struct ImeCandidate {
  std::string surfaceForm;        ///< 候选中文词形（如 "我今天"、"我"）
  std::size_t matchedLength = 0;  ///< 消费的 rawPinyin 字节长度（含其中的 '\'' 分隔符）
  double weight = 0.0;            ///< 排序权重
};

/// 输入法连续拼音切分与候选检索结果
struct ImeSegmentationResult {
  std::string formattedPreedit;          ///< 以空格分隔音节的预编辑文本（如 "wo jin tian"）
  std::vector<std::string> syllables;    ///< 切分出的拼音音节序列
  std::vector<ImeCandidate> candidates;  ///< 排序去重后的候选词列表（支持多页翻页）
};

/// 快流候选生成策略选项（011-backtick-pinyin-candidate-ux）。
struct FastCorrectorOptions {
  bool enableProximityFallback = false;  ///< 是否启用邻近键位编辑距离回退容错（默认关闭）
  bool enableEnglishCandidates = true;   ///< 未加反引号的普通英文词是否默认提供拼写补全候选（默认开启）
};

/// 快流统一入口（research.md §2 自研选型）：击键 → 规整化候选文本 / 多候选格
/// （002-lattice-dict-model-switch 新增 `buildLattice()`）。
/// 对外行为：精确全拼 / 连打多音节匹配（反引号 `` ` `` 引导）+ 英文拼写补全
/// （默认开启）+ 可选 QWERTY 键位邻近容错（默认关闭），目标端到端延迟 <15ms。
class FastCorrector {
 public:
  /// `commonEnglishWords` 为高频英文常用词表（随包分发）；`options` 控制邻近
  /// 键位容错（默认关闭）及未引导英文拼写补全（默认开启）。
  explicit FastCorrector(std::vector<DictionaryEntry> entries = builtinSeedDictionary(),
                         EnglishWordList commonEnglishWords = EnglishWordList(),
                         FastCorrectorOptions options = {});

  const FastCorrectorOptions &options() const { return m_options; }

  /// 将原始击键文本（中英拼音混排）规整化为候选展示文本。
  /// 002-lattice-dict-model-switch：实现改为 `buildLattice(rawInput).toDisplayText()`
  /// 的薄封装，对外签名/行为保持向后兼容（data-model.md §1）。
  QString correct(const QString &rawInput) const;

  /// 按三态分词规则（空白、半/全角分隔标点、反引号 `` ` `` 引导起始、词字符）逐 token
  /// 构建拼音/英文候选格序列，记录每个格位的 UTF-16 偏移 [tokenStart, tokenEnd) 并计算
  /// 光标锚定的 `currentTokenIndex`。
  /// - 以 `` ` `` 引导的拼音词：仅走精确全拼与连打多音节切分（默认关闭邻近容错与前缀溢出）；
  /// - 未以 `` ` `` 引导的纯英文词：保留原词并按需附带英文拼写补全候选，不触发中文拼音检索。
  /// 单格位候选上限放宽至 90 条以支持多页翻页。
  PinyinLattice buildLattice(const QString &rawInput, int cursorPosition = -1) const;

  /// 判断字符是否为词边界分隔符（空白或指定的半角/全角标点，排除 `-`/`_`/`＿`）。
  static bool isWordBoundaryDelimiter(QChar ch);

  /// 针对输入法连续拼音串（如 "wojintian"、"nihao"、"zg"）执行音节切分与多候选检索
  ImeSegmentationResult queryImePinyin(const std::string &rawPinyin, std::size_t maxCandidates = 90) const;

 private:
  PinyinLatticeCell buildLatticeCell(int tokenIndex, const std::string &token,
                                     bool enablePrefixPrediction = false) const;
  std::vector<CandidateEntry> editDistanceFallbackCandidates(const std::string &token) const;
  double weightedEditDistance(const std::string &a, const std::string &b) const;

  PinyinTrie m_trie;
  std::vector<DictionaryEntry> m_entries;
  /// `m_entries` 按 `pinyinFull.size()` 分桶的索引（值为 `m_entries` 下标），供编辑
  /// 距离回退时按长度差做无损剪枝（仅性能优化，不改变候选匹配结果）。
  std::unordered_map<std::size_t, std::vector<std::size_t>> m_entriesByPinyinLength;
  /// bugfix: english-word-pinyin-misdetection 候选方向 1 —— 高频英文常用词表，
  /// `looksLikeLatin()` 判定为真且未加反引号引导时用于拼写补全。
  EnglishWordList m_commonEnglishWords;
  FastCorrectorOptions m_options;
};

}  // namespace babel::fastpath
