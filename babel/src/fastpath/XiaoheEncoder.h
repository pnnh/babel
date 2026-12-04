#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "babel/src/fastpath/DictionarySchema.h"

namespace babel::fastpath {

/// 纯 C++ 小鹤音形（Flypy）四码定长运行时派生器（018-multi-scheme-compact-dict）。
///
/// 规则对齐 `dicts/xiaohe/scripts/build_xiaohe_dict.py`：
/// - 单字全码：`小鹤双拼(2码) + 鹤形辅助码(2码)`（来自 `xiaohe_shapes.tsv`）；
/// - 两字词 AB：`sp(A) + sp(B)`；
/// - 三字词 ABC：`sp(A)[0] + sp(B)[0] + sp(C)`；
/// - 四字及多字词 ABC…Z：`sp(A)[0] + sp(B)[0] + sp(C)[0] + sp(Z)[0]`。
class XiaoheEncoder {
 public:
  using ShapeMap = std::unordered_map<std::string, std::vector<std::string>>;

  /// 解析 `xiaohe_shapes.tsv` 文本内容（`汉字<TAB>主形[,容错形]`）。
  static ShapeMap parseShapesContent(const std::string &content);

  /// 从磁盘读取 `xiaohe_shapes.tsv`；文件缺失时返回空映射表。
  static ShapeMap loadShapesFromFile(const std::filesystem::path &path);

  /// 计算 UTF-8 字符串的 Unicode 码点个数（汉字个数）。
  static std::size_t utf8CodepointCount(const std::string &utf8);

  /// 将单个无调汉语拼音音节转换为 2 位小鹤双拼；不支持的音节返回 `std::nullopt`。
  static std::optional<std::string> pinyinToDoublePinyin(const std::string &syllable);

  /// 将 >=2 字词条的音节序列编码为 4 位小鹤双拼词码；含无效音节时返回 `std::nullopt`。
  static std::optional<std::string> encodeWord(const std::vector<std::string> &syllables);

  /// 从主词库条目（全拼）派生小鹤单字与按 `frequencyWeight` 降序前 `maxWordCount`
  /// 条多字词的四码 `DictionaryEntry` 列表。
  static std::vector<DictionaryEntry> buildXiaoheEntries(const std::vector<DictionaryEntry> &baseEntries,
                                                         const ShapeMap &shapes,
                                                         std::size_t maxWordCount = 30000);
};

}  // namespace babel::fastpath
