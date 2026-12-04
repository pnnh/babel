#include <gtest/gtest.h>

#include <string>

#include "babel/src/fastpath/GwoyeuRadicalTable.h"

using babel::fastpath::GwoyeuRadicalTable;

TEST(GwoyeuRadicalTableTest, ParsesReadingsAndWildcardFallbacksSafely) {
  const std::string tsv =
      "# comment\n"
      "\n"
      "invalid_line\n"
      "too\tmany\tcols\textra\n"
      "艾\t*\tc\n"
      "艾\tay\tc\n"
      "艾\tyih\tct\n"
      "唉\t*\tk\n"
      "唉\tai\tkf\n"
      "唉\tay\tk\n"
      "爱\tay\tclt\n"
      "这\t*\tz\n";

  const GwoyeuRadicalTable table = GwoyeuRadicalTable::parseContent(tsv);
  EXPECT_FALSE(table.empty());
  EXPECT_EQ(table.size(), 4u);

  // 同字不同纯国罗读音命中各自精确后缀
  EXPECT_EQ(table.lookupSuffix("艾", "ay"), "c");
  EXPECT_EQ(table.lookupSuffix("艾", "yih"), "ct");
  EXPECT_EQ(table.lookupSuffix("唉", "ai"), "kf");
  EXPECT_EQ(table.lookupSuffix("唉", "ay"), "k");
  EXPECT_EQ(table.lookupSuffix("爱", "ay"), "clt");

  // 多字词仅提取末字 UTF-8 码点并做尾部读音最长匹配
  EXPECT_EQ(table.lookupSuffix("恩爱", "enay"), "clt");
  EXPECT_EQ(table.lookupSuffix("自艾", "tzyhyih"), "ct");

  // 未命中具体读音时回退至 '*' 默认部首兜底
  EXPECT_EQ(table.lookupSuffix("艾", "unknown"), "c");
  EXPECT_EQ(table.lookupSuffix("唉", ""), "k");
  EXPECT_EQ(table.lookupSuffix("不在表", "foo"), "");
}

TEST(GwoyeuRadicalTableTest, ExtractsLastUtf8CharAndValidatesOrthogonalInitials) {
  EXPECT_EQ(GwoyeuRadicalTable::extractLastUtf8Char(""), "");
  EXPECT_EQ(GwoyeuRadicalTable::extractLastUtf8Char("abc"), "c");
  EXPECT_EQ(GwoyeuRadicalTable::extractLastUtf8Char("我今天"), "天");
  // 4 字节扩展区 UTF-8 汉字（𠮷 U+20BB7）
  EXPECT_EQ(GwoyeuRadicalTable::extractLastUtf8Char("你好𠮷"), "𠮷");

  // 13 个永不作纯国罗音节收尾的部首起始辅音
  for (const char ch : {'b', 'c', 'd', 'f', 'j', 'k', 'm', 'p', 's', 't', 'v', 'x', 'z'}) {
    EXPECT_TRUE(GwoyeuRadicalTable::isRadicalStartChar(ch)) << ch;
  }
  // 13 个纯国罗音节收尾字母全部返回 false（零交集）
  for (const char ch : {'a', 'e', 'g', 'h', 'i', 'l', 'n', 'o', 'q', 'r', 'u', 'w', 'y'}) {
    EXPECT_FALSE(GwoyeuRadicalTable::isRadicalStartChar(ch)) << ch;
  }
}
