#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <atomic>
#include <string>

namespace babel::slowpath {

/// 慢流推理提供方类型：Local（本机 llama.cpp 离线推理）/ Remote（OpenAI 兼容远端服务）。
enum class SlowPathProvider {
  Local = 0,
  Remote = 1,
};

inline QString slowPathProviderToString(SlowPathProvider provider) {
  return (provider == SlowPathProvider::Remote) ? QStringLiteral("Remote") : QStringLiteral("Local");
}

inline SlowPathProvider stringToSlowPathProvider(const QString &value) {
  return (value.trimmed().compare(QStringLiteral("Remote"), Qt::CaseInsensitive) == 0) ? SlowPathProvider::Remote
                                                                                        : SlowPathProvider::Local;
}

/// 慢流主输出与简短简体中文核对句之间的纯 ASCII 分隔符。
inline constexpr const char *kSlowPathLearningTipSeparator = "<<<ZH_GLOSS>>>";

/// 判断慢流输入是否附带“歧义词参考：”区块。
inline bool hasAmbiguityGlossBlock(const QString &promptInput) {
  return promptInput.contains(QStringLiteral("歧义词参考："));
}

/// 构造慢流整句改写与消歧共享系统提示词（本地 llama.cpp 与远端 OpenAI 后端共用）。
/// 无歧义词参考表时保持紧凑基线提示词，确保纯英文纠错与零额外 prefill 开销。
inline std::string buildSlowPathSystemPrompt(bool includeLearningTip, bool hasAmbiguityGloss = false) {
  static constexpr char kEnglishOnlySystemPrompt[] =
      "你是一个中英混杂草稿转写与英文纠错助手。用户会输入中文、拼音或辅助码混杂草稿，或者存在拼写/语法/冠词/搭配问题的英文草稿。"
      "你的唯一任务是将其改写为一条完整、自然、地道且语法正确的英文整句。"
      "严格规则："
      "1. 必须完整保留原句的全部主语、谓语、宾语、否定词、时态与核心语义，绝不允许删减主句或只输出局部名词短语。"
      "2. 若原文包含英文，必须检查并修正全部语法与用词错误：包括冠词误用（紧接辅音音素词前误用 an 须改为 a，元音音素前误用 a 须改为 an）、主谓一致、时态、单复数、拼写、连字符、介词与多余大写。"
      "3. 只输出这一条最终英文整句本身，不要输出中文，不要添加任何解释或前后缀。\n"
      "示例：\n"
      "输入：我 today不是很happy\n"
      "输出：I'm not very happy today.\n"
      "输入：没有吃饭也会饿为什么\n"
      "输出：Why do I feel hungry even without eating?\n"
      "输入：she want buy an book yesterday\n"
      "输出：She wanted to buy a book yesterday.";

  static constexpr char kEnglishWithZhGlossSystemPrompt[] =
      "你是一个中英混杂草稿转写与英文纠错助手。用户会输入中文、拼音或辅助码混杂草稿，或者存在拼写/语法/冠词/搭配问题的英文草稿。"
      "请严格按“完整英文整句<<<ZH_GLOSS>>>简短简体中文核对句”格式输出两段内容："
      "1. 分隔符 <<<ZH_GLOSS>>> 之前：必须是一条完整、自然、地道且语法正确的英文整句，完整保留原句主语、谓语、宾语、否定与时态语义；若原文包含英文，必须修正冠词误用（紧接辅音音素词前误用 an 须改为 a，元音音素前误用 a 须改为 an）、主谓一致、时态、单复数、拼写、连字符、搭配与多余大写，绝不允许遗漏主句或退化为局部短语。"
      "2. 紧接着原样输出分隔符 <<<ZH_GLOSS>>> 。"
      "3. 分隔符之后：输出一句简短、自然的简体中文语义核对句，仅用于帮助用户确认英文输出是否忠实于原意。"
      "4. 除上述两段与分隔符之外，禁止输出任何解释、标号或多余文字。\n"
      "示例：\n"
      "输入：我 today不是很happy\n"
      "输出：I'm not very happy today.<<<ZH_GLOSS>>>我今天不是很高兴。\n"
      "输入：没有吃饭也会饿为什么\n"
      "输出：Why do I feel hungry even without eating?<<<ZH_GLOSS>>>为什么没吃饭还会觉得饿？\n"
      "输入：she want buy an book yesterday\n"
      "输出：She wanted to buy a book yesterday.<<<ZH_GLOSS>>>她昨天想买一本书。";

  if (!hasAmbiguityGloss) {
    return includeLearningTip ? std::string(kEnglishWithZhGlossSystemPrompt) : std::string(kEnglishOnlySystemPrompt);
  }

  static constexpr char kAmbiguityGuide[] =
      "\n歧义词参考规则：输入下方若附带“歧义词参考：”区块（格式为“词元=候选1/候选2/...”），"
      "仅表示对应词元命中的高频候选（并非穷举，标注“(en)”表示也可作英文词）。请结合整句语境联合消歧，严禁把“歧义词参考：”抄进输出。\n";

  if (!includeLearningTip) {
    return std::string(kEnglishOnlySystemPrompt) + kAmbiguityGuide +
           "输入：I want to mai a xin computer\n歧义词参考：\nmai=买/卖/迈\nxin=新/心/信\n"
           "输出：I want to buy a new computer.";
  }

  return std::string(kEnglishWithZhGlossSystemPrompt) + kAmbiguityGuide +
         "输入：I want to mai a xin computer\n歧义词参考：\nmai=买/卖/迈\nxin=新/心/信\n"
         "输出：I want to buy a new computer.<<<ZH_GLOSS>>>我想买一台新电脑。";
}

/// 构造远端强模型专用精简慢流系统提示词（降低 Prefill token 开销，避免多轮 Few-Shot 触发续写）。
inline std::string buildRemoteSlowPathSystemPrompt(bool includeLearningTip, bool hasAmbiguityGloss = false) {
  std::string prompt =
      "你是中英混输转写与英文纠错助手。将草稿改写为一条完整、自然、语法正确的英文整句"
      "（保留完整主谓宾、否定与时态，修正冠词a/an、单复数、时态、拼写与大小写）。\n"
      "硬性规则：\n"
      "1. 严格只输出 1 行最终结果，禁止任何解释、分析、标题、表格、前缀（如 Output:/->）或“无需修改/已正确”等评论。\n"
      "2. 若输入本身已是正确英文句子，直接原样输出该英文句";
  if (includeLearningTip) {
    prompt += "并按格式附带中文核对句。\n";
  } else {
    prompt += "。\n";
  }
  prompt += "3. 若输入只有单个词或尚未打完，直接原样保留或输出最简英文片段，严禁说“输入不完整/请提供完整句子”。\n";
  if (hasAmbiguityGloss) {
    prompt +=
        "4. 若附带“歧义词参考：”（词元=候选1/候选2，(en)表示也可作英文词），结合语境消歧，严禁把参考表抄进输出。\n";
  }
  if (!includeLearningTip) {
    prompt += "只输出最终英文整句本身。\n";
    if (hasAmbiguityGloss) {
      prompt += "示例输入：I want to mai a xin computer\n歧义词参考：\nmai=买/卖\nxin=新/心\n"
                "示例输出：I want to buy a new computer.";
    } else {
      prompt += "示例输入：she want buy an book yesterday\n示例输出：She wanted to buy a book yesterday.";
    }
    return prompt;
  }

  prompt += "严格按“完整英文整句<<<ZH_GLOSS>>>简短简体中文核对句”单行输出。\n";
  if (hasAmbiguityGloss) {
    prompt += "示例输入：I want to mai a xin computer\n歧义词参考：\nmai=买/卖\nxin=新/心\n"
              "示例输出：I want to buy a new computer.<<<ZH_GLOSS>>>我想买一台新电脑。";
  } else {
    prompt += "示例输入：she want buy an book yesterday\n"
              "示例输出：She wanted to buy a book yesterday.<<<ZH_GLOSS>>>她昨天想买一本书。";
  }
  return prompt;
}

/// 慢流输出净化结果：剥离模型偶发的分析段落/前缀/元评论，异常诊断文本留作日志记录。
struct SanitizedSlowPathOutput {
  QString englishOutput;
  QString chineseGloss;
  bool chineseGlossPresent = false;
  bool sanitized = false;
  bool rejectedAsMetaCommentary = false;
  QString droppedDiagnostic;
};

namespace detail {

inline bool isMarkdownSeparatorLine(const QString &trimmed) {
  if (trimmed.size() < 3) {
    return false;
  }
  for (const QChar ch : trimmed) {
    if (ch != QLatin1Char('-') && ch != QLatin1Char('*') && ch != QLatin1Char('=') && ch != QLatin1Char('_')) {
      return false;
    }
  }
  return true;
}

inline QString cleanSlowPathOutputLine(QString line) {
  line = line.trimmed();
  static constexpr const char *kPrefixes[] = {
      "->", "=>", "output:", "输出：", "rewrite:", "corrected:", "english:", "result:", "answer:", "> ",
  };
  for (int pass = 0; pass < 6; ++pass) {
    const QString before = line;
    for (const char *rawPrefix : kPrefixes) {
      const QString prefix = QString::fromUtf8(rawPrefix);
      if (line.startsWith(prefix, Qt::CaseInsensitive)) {
        line = line.mid(prefix.size()).trimmed();
      }
    }
    if (line.size() >= 4 && line.startsWith(QStringLiteral("**")) && line.endsWith(QStringLiteral("**"))) {
      line = line.mid(2, line.size() - 4).trimmed();
    } else if (line.size() >= 2 && line.startsWith(QLatin1Char('`')) && line.endsWith(QLatin1Char('`'))) {
      line = line.mid(1, line.size() - 2).trimmed();
    }
    if (line == before) {
      break;
    }
  }
  return line.trimmed();
}

inline QString extractLastValidOutputLine(const QString &block, QString &outDropped) {
  const QStringList rawLines = block.split(QLatin1Char('\n'));
  QStringList nonEmpty;
  nonEmpty.reserve(rawLines.size());
  for (const QString &rawLine : rawLines) {
    const QString t = rawLine.trimmed();
    if (!t.isEmpty()) {
      nonEmpty.append(t);
    }
  }
  if (nonEmpty.isEmpty()) {
    return {};
  }
  if (nonEmpty.size() == 1) {
    return nonEmpty.first();
  }
  int chosenIdx = -1;
  for (int i = nonEmpty.size() - 1; i >= 0; --i) {
    const QString &line = nonEmpty[i];
    if (line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char('|')) || isMarkdownSeparatorLine(line)) {
      continue;
    }
    chosenIdx = i;
    break;
  }
  if (chosenIdx < 0) {
    chosenIdx = nonEmpty.size() - 1;
  }
  QStringList droppedLines;
  for (int i = 0; i < chosenIdx; ++i) {
    droppedLines.append(nonEmpty[i]);
  }
  if (!droppedLines.isEmpty()) {
    outDropped = droppedLines.join(QStringLiteral(" | "));
  }
  return nonEmpty[chosenIdx];
}

inline QString stripSpecialControlTokens(const QString &text) {
  static const QRegularExpression kControlTokenRegex(
      QStringLiteral("<\\|[^<>|\\n]{1,48}\\|>|<｜[^<>｜\\n]{1,48}｜>"));
  QString cleaned = text;
  cleaned.remove(kControlTokenRegex);
  return cleaned;
}

inline QString cleanChineseGlossLine(const QString &block) {
  const QStringList rawLines = block.split(QLatin1Char('\n'));
  QString line;
  for (const QString &rawLine : rawLines) {
    const QString t = rawLine.trimmed();
    if (!t.isEmpty()) {
      line = t;
      break;
    }
  }
  static constexpr const char *kZhPrefixes[] = {"中文核对：", "中文：", "核对：", "zh:"};
  for (const char *rawPrefix : kZhPrefixes) {
    const QString prefix = QString::fromUtf8(rawPrefix);
    if (line.startsWith(prefix, Qt::CaseInsensitive)) {
      line = line.mid(prefix.size()).trimmed();
    }
  }
  return line;
}

}  // namespace detail

/// 检测模型输出是否为助手元评论、诊断或拒答话术（大小写不敏感）。
inline bool isMetaCommentaryOrRefusal(const QString &text) {
  const QString trimmed = text.trimmed();
  if (trimmed.isEmpty()) {
    return false;
  }
  static constexpr const char *kMetaPhrases[] = {
      "the user's input",
      "no corrections are needed",
      "no correction is needed",
      "no corrections needed",
      "already a complete, grammatically correct",
      "grammatically correct english sentence",
      "please provide a full sentence",
      "please provide a complete sentence",
      "please provide more context",
      "as an ai",
      "cannot be translated",
      "unable to translate",
      "无需修改",
      "无需转写",
      "无需纠正",
      "输入不完整",
      "请提供完整",
  };
  for (const char *phrase : kMetaPhrases) {
    if (trimmed.contains(QString::fromUtf8(phrase), Qt::CaseInsensitive)) {
      return true;
    }
  }
  if (trimmed.contains(QStringLiteral("the input"), Qt::CaseInsensitive) &&
      trimmed.contains(QStringLiteral("is incomplete"), Qt::CaseInsensitive)) {
    return true;
  }
  return false;
}

/// 统一净化慢流模型原始输出，剥离元评论/Markdown/多余前缀并在拒答时回退至原草稿。
inline SanitizedSlowPathOutput sanitizeSlowPathOutput(const QString &rawOutput, bool expectZhGloss,
                                                      const QString &fallbackDraft = {}) {
  SanitizedSlowPathOutput result;
  QString normalized = rawOutput;
  normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
  normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
  normalized = normalized.trimmed();
  if (normalized.isEmpty()) {
    return result;
  }

  const QString withoutControlTokens = detail::stripSpecialControlTokens(normalized).trimmed();
  if (withoutControlTokens != normalized) {
    result.sanitized = true;
    result.droppedDiagnostic = normalized;
    normalized = withoutControlTokens;
    if (normalized.isEmpty()) {
      result.englishOutput = fallbackDraft.trimmed();
      return result;
    }
  }

  const QString separator = QString::fromUtf8(kSlowPathLearningTipSeparator);
  const qsizetype sepIdx = expectZhGloss ? normalized.lastIndexOf(separator) : -1;

  if (sepIdx >= 0) {
    const QString beforeSep = normalized.left(sepIdx).trimmed();
    const QString afterSep = normalized.mid(sepIdx + separator.size()).trimmed();
    QString dropped;
    const QString extractedLine = detail::extractLastValidOutputLine(beforeSep, dropped);
    const QString cleanedEn = detail::cleanSlowPathOutputLine(extractedLine);
    if (cleanedEn.isEmpty()) {
      result.sanitized = true;
      result.droppedDiagnostic = normalized;
      result.englishOutput = fallbackDraft.trimmed();
      result.chineseGlossPresent = false;
      return result;
    }
    result.englishOutput = cleanedEn;
    const QString cleanedZh = detail::cleanChineseGlossLine(afterSep);
    if (!cleanedZh.isEmpty()) {
      result.chineseGloss = cleanedZh;
      result.chineseGlossPresent = true;
    }
    if (!dropped.isEmpty() || cleanedEn != beforeSep || (!afterSep.isEmpty() && cleanedZh != afterSep)) {
      result.sanitized = true;
      result.droppedDiagnostic = !dropped.isEmpty() ? dropped : normalized;
    }
  } else {
    QString dropped;
    const QString extractedLine = detail::extractLastValidOutputLine(normalized, dropped);
    const QString cleanedEn = detail::cleanSlowPathOutputLine(extractedLine);
    result.englishOutput = cleanedEn;
    result.chineseGlossPresent = false;
    if (!dropped.isEmpty() || cleanedEn != normalized) {
      result.sanitized = true;
      result.droppedDiagnostic = !dropped.isEmpty() ? dropped : normalized;
    }
  }

  if (isMetaCommentaryOrRefusal(result.englishOutput)) {
    result.rejectedAsMetaCommentary = true;
    result.sanitized = true;
    result.droppedDiagnostic = normalized;
    result.englishOutput = fallbackDraft.trimmed();
    result.chineseGloss.clear();
    result.chineseGlossPresent = false;
  }

  return result;
}

/// 构造按需教学解析共享系统提示词。
inline std::string buildTeachingTipSystemPrompt() {
  return "你是一位简洁精准的英语写作教练。用户刚通过中英混杂输入获得了一条英文输出。\n"
         "请直接用简体中文输出 2 到 3 条要点（总字数不超过 120 字），仅包含对本次输入真正适用的条目：\n"
         "1. 【纠错原因】若原始输入包含英文拼写、冠词(a/an)、时态、单复数或搭配错误，简要说明为何修正；若原句全对则简短肯定并略过无谓挑错。\n"
         "2. 【混输词汇】若原始输入包含拼音或中文过渡词，点出对应的地道英文词组或表达。\n"
         "3. 【表达建议】给出一条最实用的句型或用词优化提示。\n"
         "禁止使用 Markdown 代码块，禁止寒暄、禁止输出“好的”“希望有帮助”等废话。";
}

/// 构造按需教学解析用户提示词。
inline QString buildTeachingTipUserPrompt(const QString &rawDraft, const QString &englishOutput,
                                          const QString &chineseGloss) {
  QString userPrompt = QStringLiteral("原始草稿：%1\n标准英文：%2").arg(rawDraft.trimmed(), englishOutput.trimmed());
  if (!chineseGloss.trimmed().isEmpty()) {
    userPrompt += QStringLiteral("\n中文语义：%1").arg(chineseGloss.trimmed());
  }
  return userPrompt;
}

/// 慢流推理统一抽象接口（由本地 LlmEngine 与远端 OpenAiCompatibleBackend 共同实现）。
class SlowPathBackend {
 public:
  virtual ~SlowPathBackend() = default;

  virtual bool isAvailable() const noexcept = 0;

  virtual QString generate(const QString &promptInput, bool includeLearningTip = false,
                           const std::atomic<bool> *cancelFlag = nullptr) const = 0;

  virtual QString generateTeachingTip(const QString &rawDraft, const QString &englishOutput,
                                      const QString &chineseGloss,
                                      const std::atomic<bool> *cancelFlag = nullptr) const = 0;

  virtual QString lastErrorText() const { return {}; }
};

}  // namespace babel::slowpath
