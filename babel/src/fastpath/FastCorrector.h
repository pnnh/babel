#pragma once

#include <QString>
#include <cstddef>
#include <string>
#include <vector>

#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/PinyinLattice.h"
#include "babel/src/fastpath/PinyinTrie.h"

namespace babel::fastpath {

/// 快流统一候选生成策略选项（013-unified-prefix-candidate-ux）。
struct FastCorrectorOptions {
  bool enableEnglishCandidates = true;  ///< 是否对字母词元检索英文词表（精确 + 渐进前缀）
  std::size_t maxPrefixOverreach = PinyinTrie::kDefaultPrefixOverreach;  ///< 长度 >= 2 时的最大前缀溢出长度（默认 6）
};

/// 快流统一入口（013-unified-prefix-candidate-ux）：
/// - 统一空格与分隔标点分词（移除反引号引导、简拼、连打切分合成与邻近容错）；
/// - 策略 A：未手动按数字键选择前一律保留原始输入；
/// - 统一渐进前缀（长度 >= 2 触发，maxOverreach = 6）+ 方案 B 六层排序与首页跨类配额。
class FastCorrector {
 public:
  explicit FastCorrector(std::vector<DictionaryEntry> entries = builtinSeedDictionary(),
                         EnglishWordList commonEnglishWords = EnglishWordList(),
                         FastCorrectorOptions options = {});

  const FastCorrectorOptions &options() const { return m_options; }

  /// 将原始击键文本按策略 A（未手动选择则原样透传）规整化为展示文本。
  QString correct(const QString &rawInput) const;

  /// 按统一分词规则（空白、半/全角分隔标点含反引号 `` ` ``，排除 `-`/`_`/`＿`）逐 token
  /// 构建统一候选格位序列，记录 UTF-16 偏移 [tokenStart, tokenEnd) 并计算 `currentTokenIndex`。
  /// 光标锚定格位且词元长度 >= 2 时展开限深渐进前缀与首页配额；其余字母词元仅执行精确查表。
  PinyinLattice buildLattice(const QString &rawInput, int cursorPosition = -1) const;

  /// 判断字符是否为词边界分隔符（空白或指定的半角/全角标点含反引号，排除 `-`/`_`/`＿`）。
  static bool isWordBoundaryDelimiter(QChar ch);

 private:
  PinyinLatticeCell buildLatticeCell(int tokenIndex, const std::string &token,
                                     bool enablePrefixPrediction = false) const;

  PinyinTrie m_trie;
  std::vector<DictionaryEntry> m_entries;
  EnglishWordList m_commonEnglishWords;
  FastCorrectorOptions m_options;
};

}  // namespace babel::fastpath
