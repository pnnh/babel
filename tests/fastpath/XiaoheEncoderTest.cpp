#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/XiaoheEncoder.h"

using babel::fastpath::DictionaryEntry;
using babel::fastpath::XiaoheEncoder;

namespace {

std::filesystem::path bundledXiaoheShapesPath() {
  return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
         "babel" / "content" / "dictionaries" / "schemes" / "xiaohe_shapes.tsv";
}

}  // namespace

TEST(XiaoheEncoderTest, DoublePinyinAndWordRulesMatchSpecification) {
  // 零声母
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("a").value_or(""), "aa");
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("ang").value_or(""), "ah");
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("er").value_or(""), "er");
  // 翘舌音 zh/ch/sh -> v/i/u 与 ü 区分
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("zhong").value_or(""), "vs");
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("chong").value_or(""), "is");
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("shuang").value_or(""), "ul");
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("lve").value_or(""), "lt");
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("lv").value_or(""), "lv");
  EXPECT_EQ(XiaoheEncoder::pinyinToDoublePinyin("lü").value_or(""), "lv");

  // 2/3/4+ 字词组四码定长规则
  EXPECT_EQ(XiaoheEncoder::encodeWord({"zhong", "guo"}).value_or(""), "vsgo");
  EXPECT_EQ(XiaoheEncoder::encodeWord({"shuang", "pin"}).value_or(""), "ulpb");
  EXPECT_EQ(XiaoheEncoder::encodeWord({"shu", "ru", "fa"}).value_or(""), "urfa");
  EXPECT_EQ(XiaoheEncoder::encodeWord({"zhong", "hua", "ren", "min", "gong", "he", "guo"}).value_or(""), "vhrg");
  EXPECT_EQ(XiaoheEncoder::encodeWord({"xi", "an"}).value_or(""), "xian");
}

TEST(XiaoheEncoderTest, BuildXiaoheEntriesEncodesSingleCharsAndTruncatesWordsByWeight) {
  const auto shapes = XiaoheEncoder::parseShapesContent(
      "# comment\n"
      "中\tll\n"
      "国\tky\n"
      "鸟\twd,wa\n");
  ASSERT_EQ(shapes.size(), 3u);

  std::vector<DictionaryEntry> baseEntries = {
      {0, "中", "zhong", "z", 5000.0, "zhong"},
      {0, "鸟", "niao", "n", 1000.0, "niao"},
      {0, "中国", "zhongguo", "zg", 8000.0, "zhong guo"},
      {0, "输入法", "shurufa", "srf", 4000.0, "shu ru fa"},
      {0, "冷门词", "lengmenci", "lmc", 50.0, "leng men ci"},
  };

  // 限制 maxWordCount = 2 时，“冷门词”因权重最低不应进入派生结果
  const auto derived = XiaoheEncoder::buildXiaoheEntries(baseEntries, shapes, 2);

  const auto containsPair = [&derived](const std::string &surface, const std::string &code4) {
    return std::any_of(derived.begin(), derived.end(), [&](const DictionaryEntry &e) {
      return e.surfaceForm == surface && e.pinyinFull == code4;
    });
  };

  EXPECT_TRUE(containsPair("中", "vsll"));
  EXPECT_TRUE(containsPair("鸟", "nnwd"));
  EXPECT_TRUE(containsPair("鸟", "nnwa"));  // 容错形码同样保留
  EXPECT_TRUE(containsPair("中国", "vsgo"));
  EXPECT_TRUE(containsPair("输入法", "urfa"));
  EXPECT_FALSE(containsPair("冷门词", "lmci"));
}

TEST(XiaoheEncoderTest, BundledShapesFileCovers8105Characters) {
  const auto path = bundledXiaoheShapesPath();
  ASSERT_TRUE(std::filesystem::exists(path)) << "Missing bundled shapes file: " << path.string();

  const auto shapes = XiaoheEncoder::loadShapesFromFile(path);
  EXPECT_GE(shapes.size(), 8100u);
  EXPECT_TRUE(shapes.count("中") == 1u);
  EXPECT_TRUE(shapes.count("国") == 1u);
  EXPECT_TRUE(shapes.count("鹤") == 1u);
}
