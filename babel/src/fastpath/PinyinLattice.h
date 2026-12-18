#pragma once

#include <QString>
#include <chrono>
#include <vector>

namespace babel::fastpath {

/// 单个候选条目（data-model.md §4），是 `PinyinLatticeCell` 的组成单元。
struct CandidateEntry {
  /// 统一输入方案候选来源分类（018-multi-scheme-compact-dict 扩充多方案固定优先级 + 非字母透传）
  enum class Source {
    ExactEnglish,       ///< 1. 精确匹配英文单词
    ExactGwoyeuChar,    ///< 2a. 精确匹配国罗+部首单字
    ExactGwoyeuWord,    ///< 2b. 精确匹配国罗+部首词组
    ExactPinyinChar,    ///< 3a. 精确匹配全拼单字
    ExactPinyinWord,    ///< 3b. 精确匹配全拼词组
    ExactXiaoheChar,    ///< 4a. 精确匹配小鹤音形单字
    ExactXiaoheWord,    ///< 4b. 精确匹配小鹤音形词组
    DpGwoyeuSegment,    ///< 4c. 019：国罗+部首未登录免空格多字 DP 切分合成
    DpPinyinSegment,    ///< 4d. 019：全拼未登录免空格多字 DP 切分合成（仅手动选词，永不自动直出）
    PrefixEnglish,      ///< 5. 渐进英文前缀
    PrefixGwoyeuChar,   ///< 6a. 渐进国罗+部首单字前缀
    PrefixGwoyeuWord,   ///< 6b. 渐进国罗+部首词组前缀
    PrefixPinyinChar,   ///< 7a. 渐进全拼单字前缀
    PrefixPinyinWord,   ///< 7b. 渐进全拼词组前缀
    PrefixXiaoheChar,   ///< 8a. 渐进小鹤音形单字前缀
    PrefixXiaoheWord,   ///< 8b. 渐进小鹤音形词组前缀
    Passthrough,        ///< 非字母词元（数字、标点、既有中文等）原样透传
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
  QString originalToken;       ///< 用户原始击键产生的该 token 文本
  QString manualOverride;      ///< 非空时表示用户手动按 Tab 或数字键选定的目标词形，最高优先级覆盖输出
  bool isZeroHitAlphabetic = false;  ///< 纯字母词元在全部开启方案（含渐进前缀规则内）均无命中时为 true

  /// 返回生效词形（`manualOverride > originalToken`）。
  const QString &effectiveSurface() const {
    if (!manualOverride.isEmpty()) {
      return manualOverride;
    }
    return originalToken;
  }
  /// 按方案 B 排序及首页跨类配额排列的候选列表（上限 90 项）；
  /// 零命中字母词元时为空列表；非字母词元恒为长度 1 的 `Source::Passthrough` 列表。
  std::vector<CandidateEntry> candidates;

  /// 派生字段：候选数 >= 2 即存在多选歧义。
  bool isAmbiguous() const { return candidates.size() >= 2; }
};

/// 单个未锁定撞码词元的紧凑参考项（供整句慢流联合消歧使用）。
struct AmbiguousTokenGloss {
  QString originalToken;
  bool hasEnglishExact = false;
  std::vector<QString> chineseCandidates;
};

/// 整句慢流的完整结构化输入：干净草稿 + 紧凑行式歧义词参考。
struct SlowPathPromptInput {
  QString draftText;
  std::vector<AmbiguousTokenGloss> glosses;

  /// 序列化为发往慢流的最终输入文本；无歧义词元时直接返回 `draftText`。
  QString formatForSlowPath() const;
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

  /// 构建「干净草稿 + 自适应紧凑歧义参考表」供整句慢流消歧使用。
  SlowPathPromptInput toSlowPathPromptInput() const;
};

}  // namespace babel::fastpath
