#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sqlite3.h>
#include <string>
#include <unordered_set>
#include <vector>

#include "babel/src/fastpath/DictionaryPaths.h"
#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/fastpath/RimeDictLoader.h"
#include "babel/src/fastpath/UnspacedDpSegmenter.h"

#include <unordered_map>

using babel::fastpath::CandidateEntry;
using babel::fastpath::DictionaryEntry;
using babel::fastpath::EnglishWordList;
using babel::fastpath::FastCorrector;
using babel::fastpath::FastCorrectorOptions;
using babel::fastpath::RimeDictLoader;
using babel::fastpath::UnspacedDpSegmenter;

namespace {

std::filesystem::path bundledDictionariesDir() {
  return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
         "babel" / "content" / "dictionaries";
}

}  // namespace

TEST(FastCorrectorRealDictionaryPerformanceTest, BuildLatticeStaysFastWithUnifiedSixOverreachPrefixes) {
  const auto dictDir = bundledDictionariesDir();
  std::error_code ec;
  if (!std::filesystem::exists(dictDir, ec) || ec) {
    GTEST_SKIP() << "本地未找到随包词库目录（" << dictDir.string() << "），跳过真实规模延迟验证。";
  }

  sqlite3 *db = nullptr;
  ASSERT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
  ASSERT_TRUE(babel::fastpath::ensureDictionarySchema(db));
  const auto sourceFiles = RimeDictLoader::loadDictionaryDirectory(db, dictDir);
  int totalLoaded = 0;
  for (const auto &sf : sourceFiles) {
    if (sf.loadStatus == babel::fastpath::RimeDictionarySourceFile::LoadStatus::Loaded) {
      totalLoaded += sf.entryCount;
    }
  }
  if (totalLoaded < 10000) {
    GTEST_SKIP() << "词库目录存在但词条数过少（" << totalLoaded << " 条），跳过真实规模延迟验证。";
  }

  // SC-001：白霜 1.0.6 随包精简至 8105（8,529）+ 统一权重 Top 10 万词，合计约 10.85 万条。
  EXPECT_GE(totalLoaded, 105000);
  EXPECT_LE(totalLoaded, 112000);

  // SC-002：验证 schemes/ 子目录不含小鹤冗余大词表，仅保留鹤形码表与国罗+部首文件。
  EXPECT_TRUE(std::filesystem::exists(dictDir / "schemes" / "xiaohe_shapes.tsv"));
  EXPECT_TRUE(std::filesystem::exists(dictDir / "schemes" / "gwoyeu_radicals_8105.dict.yaml"));
  EXPECT_TRUE(std::filesystem::exists(dictDir / "schemes" / "gwoyeu_radicals_top30k.dict.yaml"));
  EXPECT_FALSE(std::filesystem::exists(dictDir / "schemes" / "xiaohe_base.dict.yaml"));
  EXPECT_FALSE(std::filesystem::exists(dictDir / "schemes" / "xiaohe_ext.dict.yaml"));

  const auto entries = babel::fastpath::loadAllDictionaryEntries(db);
  sqlite3_close(db);

  // SC-002：验证 ext.dict.yaml 具备真实语料词频梯度（不再全部退化为常数 100）。
  {
    std::ifstream extStream(dictDir / "ext.dict.yaml", std::ios::binary);
    ASSERT_TRUE(extStream.is_open());
    std::unordered_set<std::string> distinctExtWeights;
    bool inData = false;
    std::string line;
    while (std::getline(extStream, line)) {
      if (!inData) {
        if (line == "..." || line == "...\r") {
          inData = true;
        }
        continue;
      }
      if (line.empty() || line[0] == '#') {
        continue;
      }
      const auto firstTab = line.find('\t');
      const auto secondTab = (firstTab == std::string::npos) ? std::string::npos : line.find('\t', firstTab + 1);
      if (secondTab != std::string::npos && secondTab + 1 < line.size()) {
        distinctExtWeights.insert(line.substr(secondTab + 1));
        if (distinctExtWeights.size() > 50u) {
          break;
        }
      }
    }
    EXPECT_GT(distinctExtWeights.size(), 10u) << "ext.dict.yaml 权重应具备真实语料词频分布";
  }

  // SC-002：旧雾凇高权爬虫废词清零，白霜现代常见高频词可命中。
  bool hasShoucangbenye = false;
  bool hasRuanjianleibie = false;
  bool hasZuochu = false;
  bool hasErshunengxiang = false;
  bool hasPisa = false;
  for (const auto &entry : entries) {
    if (entry.surfaceForm == "收藏本页") hasShoucangbenye = true;
    else if (entry.surfaceForm == "软件类别") hasRuanjianleibie = true;
    else if (entry.surfaceForm == "作出") hasZuochu = true;
    else if (entry.surfaceForm == "耳熟能详") hasErshunengxiang = true;
    else if (entry.surfaceForm == "披萨") hasPisa = true;
  }
  EXPECT_FALSE(hasShoucangbenye);
  EXPECT_FALSE(hasRuanjianleibie);
  EXPECT_TRUE(hasZuochu);
  EXPECT_TRUE(hasErshunengxiang);
  EXPECT_TRUE(hasPisa);

  const auto enWords = EnglishWordList::loadFromFile(dictDir / "common-english-words.txt");
  FastCorrector corrector(entries, enWords);

  // 含多词整句与高频 2 字母前缀光标展开（maxOverreach=6）
  const std::vector<QString> samples = {
      QStringLiteral("wo jintian xinqing hen bu hao wo xiang chi kaorou"),
      QStringLiteral("wo xiang he"),
      QStringLiteral("zhege idea mu"),
      QStringLiteral("wo zh"),
  };

  // SC-001：预热后 10.85 万级精简白霜词库 buildLattice() 单次延迟稳定在 5ms 以内。
  (void)corrector.buildLattice(samples.front(), static_cast<int>(samples.front().size()));

  for (const auto &sample : samples) {
    const auto start = std::chrono::steady_clock::now();
    const auto lattice = corrector.buildLattice(sample, static_cast<int>(sample.size()));
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    EXPECT_GT(lattice.cells.size(), 0u);
    EXPECT_LT(elapsedMs, 5) << "sample = " << sample.toStdString();
  }
}

TEST(FastCorrectorRealDictionaryPerformanceTest, UnspacedDpSegmentationCoversUnindexedPhrasesWithinLatencyBudget) {
  const auto dictDir = bundledDictionariesDir();
  std::error_code ec;
  if (!std::filesystem::exists(dictDir, ec) || ec) {
    GTEST_SKIP() << "本地未找到随包词库目录（" << dictDir.string() << "），跳过真实规模 DP 验证。";
  }

  sqlite3 *db = nullptr;
  ASSERT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
  ASSERT_TRUE(babel::fastpath::ensureDictionarySchema(db));
  (void)RimeDictLoader::loadDictionaryDirectory(db, dictDir);
  const auto pinyinEntries = babel::fastpath::loadAllDictionaryEntries(db);
  sqlite3_close(db);

  const auto enWords = EnglishWordList::loadFromFile(dictDir / "common-english-words.txt");
  const auto gwoyeu8105 = RimeDictLoader::loadEntriesFromFile(dictDir / "schemes" / "gwoyeu_radicals_8105.dict.yaml");
  const auto gwoyeuTop30k =
      RimeDictLoader::loadEntriesFromFile(dictDir / "schemes" / "gwoyeu_radicals_top30k.dict.yaml");
  ASSERT_FALSE(gwoyeu8105.empty());
  ASSERT_EQ(gwoyeuTop30k.size(), 30000u);

  std::vector<DictionaryEntry> gwoyeuEntries = gwoyeu8105;
  gwoyeuEntries.insert(gwoyeuEntries.end(), gwoyeuTop30k.begin(), gwoyeuTop30k.end());

  std::unordered_map<std::string, std::string> charToGwoyeu;
  for (const auto &e : gwoyeu8105) {
    charToGwoyeu.emplace(e.surfaceForm, e.pinyinFull);
  }
  std::unordered_set<std::string> staticGwoyeuCodes;
  for (const auto &e : gwoyeuEntries) {
    staticGwoyeuCodes.insert(e.pinyinFull);
  }

  std::unordered_map<std::string, std::string> charToPinyin;
  std::unordered_set<std::string> staticPinyinCodes;
  for (const auto &e : pinyinEntries) {
    staticPinyinCodes.insert(e.pinyinFull);
  }
  const auto pinyin8105 = RimeDictLoader::loadEntriesFromFile(dictDir / "8105.dict.yaml");
  for (const auto &e : pinyin8105) {
    charToPinyin.emplace(e.surfaceForm, e.pinyinFull);
  }

  FastCorrectorOptions opts;
  opts.enableEnglishCandidates = true;
  opts.enablePinyin = true;
  opts.enableGwoyeuRadicals = true;
  opts.autoResolveUnambiguous = true;
  FastCorrector corrector(pinyinEntries, enWords, opts, {}, gwoyeuEntries);
  (void)corrector.buildLattice(QStringLiteral("ni"), 2);

  // 1) SC-001/SC-002：构造 >= 30 个严格不在 gwoyeu_radicals_top30k 中的未登录多字国罗短语（含西安/方案/边界组合）
  const std::vector<std::vector<std::string>> gwoyeuTestChars = {
      {"我", "今", "天", "走"}, {"北", "京", "风", "光"}, {"上", "海", "夜", "色"}, {"西", "安", "城", "墙"},
      {"方", "案", "落", "地"}, {"反", "感", "这", "权"}, {"李", "明", "远", "行"}, {"张", "伟", "平", "安"},
      {"王", "芳", "归", "来"}, {"陈", "浩", "宇", "航"}, {"中", "国", "人", "好"}, {"快", "乐", "生", "活"},
      {"自", "然", "语", "言"}, {"深", "度", "学", "习", "模"}, {"数", "据", "结", "构", "树"}, {"算", "法", "设", "计"},
      {"网", "络", "通", "信"}, {"安", "全", "防", "护"}, {"系", "统", "架", "构"}, {"版", "本", "控", "制"},
      {"测", "试", "用", "例", "集"}, {"性", "能", "优", "化"}, {"空", "间", "复", "杂"}, {"时", "间", "窗", "口"},
      {"编", "译", "器", "栈"}, {"内", "存", "管", "理"}, {"线", "程", "调", "度"}, {"并", "发", "模", "型"},
      {"文", "件", "读", "写"}, {"键", "盘", "输", "入"}, {"汉", "字", "切", "分"}, {"词", "库", "检", "索"},
  };
  ASSERT_GE(gwoyeuTestChars.size(), 30u);

  for (const auto &chars : gwoyeuTestChars) {
    std::string code;
    std::string expectedSurface;
    for (const auto &ch : chars) {
      const auto it = charToGwoyeu.find(ch);
      ASSERT_NE(it, charToGwoyeu.end()) << "缺少 8105 国罗单字: " << ch;
      code += it->second;
      expectedSurface += ch;
    }
    ASSERT_FALSE(staticGwoyeuCodes.contains(code)) << "意外命中静态国罗表: " << code;
    ASSERT_FALSE(enWords.contains(code));

    const auto start = std::chrono::steady_clock::now();
    const auto lattice = corrector.buildLattice(QString::fromStdString(code), static_cast<int>(code.size()));
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    ASSERT_EQ(lattice.cells.size(), 1u);
    bool matchedExpected = false;
    bool hasDpGwoyeu = false;
    for (const auto &cand : lattice.cells[0].candidates) {
      if (cand.source == CandidateEntry::Source::DpGwoyeuSegment) {
        hasDpGwoyeu = true;
        if (cand.surfaceForm.toStdString() == expectedSurface) {
          matchedExpected = true;
        }
      }
    }
    EXPECT_TRUE(hasDpGwoyeu) << "未生成 DpGwoyeuSegment: " << code << " (" << expectedSurface << ")";
    EXPECT_TRUE(matchedExpected) << "未命中预期表面: " << expectedSurface << " <- " << code;
    EXPECT_LT(elapsedMs, 8) << "国罗 DP 超时: " << code;
  }

  // 2) SC-001/SC-002/SC-003：10 组未登录多字全拼长串（2-16 字）在 < 8ms 内生成 DpPinyinSegment，且永不自动直出
  const std::vector<std::string> unindexedPinyinSamples = {
      "wojintianqubeijing",
      "xianshicunzai",
      "fanganshejitaolun",
      "fanganluodizhixing",
      "zhangweiqushanghai",
      "ziranqingxiguanli",
      "shenduxuexisuanfa",
      "jianpanshuruceshi",
      "hanzidongtaiqiefen",
      "woxiangchikaorouhekele",
  };
  for (const auto &py : unindexedPinyinSamples) {
    ASSERT_FALSE(staticPinyinCodes.contains(py)) << "样本应不在静态全拼表: " << py;
    const auto start = std::chrono::steady_clock::now();
    const auto lattice = corrector.buildLattice(QString::fromStdString(py + " "), static_cast<int>(py.size()) + 1);
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    ASSERT_EQ(lattice.cells.size(), 1u);
    int dpPinyinCount = 0;
    for (const auto &cand : lattice.cells[0].candidates) {
      if (cand.source == CandidateEntry::Source::DpPinyinSegment) {
        ++dpPinyinCount;
      }
    }
    EXPECT_GE(dpPinyinCount, 1) << "未触发全拼 DP: " << py;
    EXPECT_LE(dpPinyinCount, 3) << "全拼 DP 超出 Top-3 限制: " << py;
    EXPECT_TRUE(lattice.cells[0].autoResolvedSurface.isEmpty()) << "全拼 DP 不得自动直出: " << py;
    EXPECT_LT(elapsedMs, 8) << "全拼 DP 超时: " << py;
  }

  // 3) SC-003：高频英文在真实库全开下保持第一优先级与原文输出
  for (const char *en : {"banana ", "hello ", "code ", "because "}) {
    const auto lat = corrector.buildLattice(QString::fromUtf8(en), static_cast<int>(std::strlen(en)));
    ASSERT_EQ(lat.cells.size(), 1u);
    EXPECT_EQ(lat.cells[0].candidates.front().source, CandidateEntry::Source::ExactEnglish);
    EXPECT_TRUE(lat.cells[0].autoResolvedSurface.isEmpty());
  }

  // 4) SC-002：超限异常串与含乱码超长串必须在 < 2ms 内安全退回
  const std::vector<std::string> oversizedSamples = {
      std::string(UnspacedDpSegmenter::kMaxPinyinInputLength + 1, 'a'),
      std::string(UnspacedDpSegmenter::kMaxGwoyeuInputLength + 1, 'a'),
      std::string(80, 'q') + std::string(20, 'z'),
      "xqzjwkpmbvltdrnhcfgy" + std::string(150, 'x'),
  };
  for (const auto &sample : oversizedSamples) {
    const auto start = std::chrono::steady_clock::now();
    const auto lattice = corrector.buildLattice(QString::fromStdString(sample), static_cast<int>(sample.size()));
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    ASSERT_EQ(lattice.cells.size(), 1u);
    for (const auto &cand : lattice.cells[0].candidates) {
      EXPECT_NE(cand.source, CandidateEntry::Source::DpPinyinSegment);
      EXPECT_NE(cand.source, CandidateEntry::Source::DpGwoyeuSegment);
    }
    EXPECT_LT(elapsedMs, 2) << "超长异常串退出耗时超标: len=" << sample.size();
  }

  // 5) SC-004：末尾残缺前缀不输出截断 DP 结果
  const auto truncated = corrector.buildLattice(QStringLiteral("wojintianqubeij"), 15);
  ASSERT_EQ(truncated.cells.size(), 1u);
  for (const auto &cand : truncated.cells[0].candidates) {
    EXPECT_NE(cand.source, CandidateEntry::Source::DpPinyinSegment);
    EXPECT_NE(cand.source, CandidateEntry::Source::DpGwoyeuSegment);
  }
}
