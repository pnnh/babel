#pragma once

#include <QString>
#include <chrono>
#include <vector>

namespace babel::fastpath {

/// 单个候选条目（data-model.md §4），是 `PinyinLatticeCell` 的组成单元。
struct CandidateEntry {
  /// 方案 B 六层统一来源分类 + 非字母原样透传
  enum class Source {
    ExactEnglish,      ///< 1. 精确匹配英文单词
    ExactPinyinChar,   ///< 2. 精确匹配拼音单字
    ExactPinyinWord,   ///< 3. 精确匹配拼音词组
    PrefixEnglish,     ///< 4. 渐进英文前缀
    PrefixPinyinChar,  ///< 5. 渐进拼音单字前缀
    PrefixPinyinWord,  ///< 6. 渐进拼音词组前缀
    Passthrough,       ///< 非字母词元（数字、标点、既有中文等）原样透传
  };

  QString surfaceForm;          ///< 选中后写入/替换的纯净目标文本（英文原词或纯汉字）
  QString displayText;          ///< 面向用户展示的候选文案（英文同 surfaceForm；拼音为 "<完整拼音> <目标汉字>"）
  double rawWeight = 0.0;       ///< 候选来源的原始权重，未归一化
  double normalizedWeight = 0.0;  ///< 同一格位内截断后归一化的比例值（0.0-1.0）
  Source source = Source::Passthrough;
};

/// 统一候选格位（data-model.md §5）：对应原始输入中以空白或分隔标点切分的一个词元。
struct PinyinLatticeCell {
  int tokenIndex = 0;         ///< 格位在原始输入中的序号（从 0 开始）
  int tokenStart = 0;         ///< 该 token 在原始输入中的起始 UTF-16 偏移（含）
  int tokenEnd = 0;           ///< 该 token 在原始输入中的结束 UTF-16 偏移（不含）
  QString originalToken;      ///< 用户原始击键产生的该 token 文本
  QString manualOverride;     ///< 非空时表示用户手动按数字键选定的目标词形，覆盖输出
  bool isZeroHitAlphabetic = false;  ///< 纯字母词元在三类词库（含渐进前缀规则内）均无命中时为 true
  /// 按方案 B 排序及首页跨类配额排列的候选列表（上限 90 项）；
  /// 零命中字母词元时为空列表；非字母词元恒为长度 1 的 `Source::Passthrough` 列表。
  std::vector<CandidateEntry> candidates;

  /// 派生字段：候选数 >= 2 即存在多选歧义。
  bool isAmbiguous() const { return candidates.size() >= 2; }
};

/// 统一候选格序列（data-model.md §5）：一次 `submitKeystrokes()` 调用对应的完整格位序列。
struct PinyinLattice {
  std::vector<PinyinLatticeCell> cells;             ///< 按原始输入 token 顺序排列
  int currentTokenIndex = -1;                       ///< 光标当前锚定的词单元下标，-1 表示无有效锚点
  std::chrono::system_clock::time_point builtAt{};  ///< 构建时间

  /// 策略 A 渲染输出：仅 `cell.manualOverride` 非空时替换为手动选定文本，
  /// 否则一律保留 `cell.originalToken` 原样输出（绝不自动采用第 1 候选）。
  QString toDisplayText() const;

  /// 向慢流 AI 传递的干净纯文本：与 `toDisplayText()` 一致执行策略 A，不输出 `⟦...⟧` 标注。
  QString toAnnotatedPromptText() const;
};

}  // namespace babel::fastpath
