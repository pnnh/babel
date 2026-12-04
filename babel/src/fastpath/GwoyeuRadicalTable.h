#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace babel::fastpath {

/// 纯 C++ 国语罗马字音形分离按需康熙部首形码辅助映射表（020-gwoyeu-auxiliary-radical）。
class GwoyeuRadicalTable {
 public:
  /// 解析 `gwoyeu_radicals.tsv` 文本内容（`汉字<TAB>纯国罗音码或*<TAB>形码后缀`）。
  static GwoyeuRadicalTable parseContent(const std::string &content);

  /// 从磁盘读取 `gwoyeu_radicals.tsv`；文件缺失或无法打开时返回空表。
  static GwoyeuRadicalTable loadFromFile(const std::filesystem::path &path);

  /// 判断小写 ASCII 字母是否属于 13 个正交康熙部首起始辅音集合 `{b,c,d,f,j,k,m,p,s,t,v,x,z}`。
  static bool isRadicalStartChar(char lowerAscii);

  /// 从 UTF-8 字符串中提取最后一个完整 Unicode 码点切片（1–4 字节）；空串返回空。
  static std::string_view extractLastUtf8Char(std::string_view utf8);

  /// 根据目标词形（取末字）与纯国罗音码查找对应的形码后缀；
  /// 优先匹配末字最长的尾部读音键，未命中时回退至 `*` 默认部首兜底后缀。
  std::string lookupSuffix(std::string_view surfaceForm, std::string_view pureCode) const;

  bool empty() const { return m_charReadings.empty() && m_defaultSuffixes.empty(); }
  std::size_t size() const { return m_defaultSuffixes.size(); }

 private:
  std::unordered_map<std::string, std::vector<std::pair<std::string, std::string>>> m_charReadings;
  std::unordered_map<std::string, std::string> m_defaultSuffixes;
};

}  // namespace babel::fastpath
