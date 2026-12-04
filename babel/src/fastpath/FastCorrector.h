#pragma once

#include <QString>
#include <cstddef>
#include <string>
#include <vector>

#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/GwoyeuRadicalTable.h"
#include "babel/src/fastpath/PinyinLattice.h"
#include "babel/src/fastpath/PinyinTrie.h"
#include "babel/src/fastpath/XiaoheEncoder.h"

namespace babel::fastpath {

/// 快流统一候选生成策略选项（013-unified-prefix-candidate-ux + 018-multi-scheme-compact-dict）。
struct FastCorrectorOptions {
  bool enableEnglishCandidates = true;  ///< 是否对字母词元检索英文词表（精确 + 渐进前缀）
  std::size_t maxPrefixOverreach = PinyinTrie::kDefaultPrefixOverreach;  ///< 长度 >= 2 时的最大前缀溢出长度（默认 6）
  bool enablePinyin = true;             ///< 018：是否启用全拼（默认开启）
  bool enableXiaohe = false;            ///< 018：是否启用小鹤音形（8105 + Top 3万动态派生，默认关闭）
  bool enableGwoyeuRadicals = false;    ///< 018：是否启用国罗+康熙部首（默认关闭）
  bool autoResolveUnambiguous = false;  ///< 018：分隔符结束后的非英文零歧义自动直出开关
};

/// 快流统一入口（013 / 018）：
/// - 统一空格与分隔标点分词；
/// - 默认策略 A（全拼与歧义词未手动选词前保留原文）；
/// - 按需多方案检索、固定优先级（精确英文 > 精确国罗+部首 > 精确全拼 > 精确小鹤）与分隔符零歧义直出。
class FastCorrector {
 public:
  explicit FastCorrector(std::vector<DictionaryEntry> entries = builtinSeedDictionary(),
                         EnglishWordList commonEnglishWords = EnglishWordList(),
                         FastCorrectorOptions options = {},
                         XiaoheEncoder::ShapeMap xiaoheShapes = {},
                         std::vector<DictionaryEntry> gwoyeuEntries = {},
                         GwoyeuRadicalTable gwoyeuRadicals = {});

  const FastCorrectorOptions &options() const { return m_options; }

  /// 运行时更新方案与自动直出开关（按需重建或释放辅助方案 Trie，不重新扫描磁盘）。
  void updateOptions(FastCorrectorOptions options);

  /// 设置或替换小鹤鹤形码表、纯国罗词条与音形辅助后缀表，并按当前 `options` 重建对应辅助检索树。
  void setAuxiliarySchemeData(XiaoheEncoder::ShapeMap xiaoheShapes,
                              std::vector<DictionaryEntry> gwoyeuEntries,
                              GwoyeuRadicalTable gwoyeuRadicals = {});

  /// 将原始击键文本按策略 A（叠加分隔符零歧义自动直出）规整化为展示文本。
  QString correct(const QString &rawInput) const;

  /// 按统一分词规则（空白、半/全角分隔标点含反引号 `` ` ``，排除 `-`/`_`/`＿`）逐 token
  /// 构建统一候选格位序列，记录 UTF-16 偏移 [tokenStart, tokenEnd) 并计算 `currentTokenIndex`。
  /// 光标锚定格位且词元长度 >= 2 时展开限深渐进前缀与首页配额；其余字母词元仅执行精确查表。
  PinyinLattice buildLattice(const QString &rawInput, int cursorPosition = -1) const;

  /// 判断字符是否为词边界分隔符（空白或指定的半角/全角标点含反引号，排除 `-`/`_`/`＿`）。
  static bool isWordBoundaryDelimiter(QChar ch);

 private:
  void rebuildActiveTries();
  PinyinLatticeCell buildLatticeCell(int tokenIndex, const std::string &token,
                                     bool enablePrefixPrediction = false,
                                     bool allowAutoResolve = false) const;

  PinyinTrie m_trie;
  PinyinTrie m_xiaoheTrie;
  PinyinTrie m_gwoyeuTrie;
  std::vector<DictionaryEntry> m_entries;
  EnglishWordList m_commonEnglishWords;
  FastCorrectorOptions m_options;
  XiaoheEncoder::ShapeMap m_xiaoheShapes;
  std::vector<DictionaryEntry> m_gwoyeuEntries;
  GwoyeuRadicalTable m_gwoyeuRadicals;
};

}  // namespace babel::fastpath
