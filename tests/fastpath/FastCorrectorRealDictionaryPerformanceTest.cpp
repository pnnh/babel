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
#include "babel/src/fastpath/GwoyeuRadicalTable.h"
#include "babel/src/fastpath/RimeDictLoader.h"
#include "babel/src/fastpath/UnspacedDpSegmenter.h"

#include <unordered_map>

using babel::fastpath::CandidateEntry;
using babel::fastpath::DictionaryEntry;
using babel::fastpath::EnglishWordList;
using babel::fastpath::FastCorrector;
using babel::fastpath::FastCorrectorOptions;
using babel::fastpath::GwoyeuRadicalTable;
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

  // SC-002：验证 schemes/ 子目录不含小鹤冗余大词表与旧版强绑定国罗表，仅保留鹤形码表与 020 音形分离 3 文件。
  EXPECT_TRUE(std::filesystem::exists(dictDir / "schemes" / "xiaohe_shapes.tsv"));
  EXPECT_TRUE(std::filesystem::exists(dictDir / "schemes" / "gwoyeu_8105.dict.yaml"));
  EXPECT_TRUE(std::filesystem::exists(dictDir / "schemes" / "gwoyeu_top100k.dict.yaml"));
  EXPECT_TRUE(std::filesystem::exists(dictDir / "schemes" / "gwoyeu_radicals.tsv"));
  EXPECT_FALSE(std::filesystem::exists(dictDir / "schemes" / "gwoyeu_radicals_8105.dict.yaml"));
  EXPECT_FALSE(std::filesystem::exists(dictDir / "schemes" / "gwoyeu_radicals_top30k.dict.yaml"));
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
  const auto gwoyeu8105 = RimeDictLoader::loadEntriesFromFile(dictDir / "schemes" / "gwoyeu_8105.dict.yaml");
  const auto gwoyeuTop100k =
      RimeDictLoader::loadEntriesFromFile(dictDir / "schemes" / "gwoyeu_top100k.dict.yaml");
  const auto gwoyeuRadicals = GwoyeuRadicalTable::loadFromFile(dictDir / "schemes" / "gwoyeu_radicals.tsv");
  ASSERT_EQ(gwoyeu8105.size(), 9474u);
  ASSERT_EQ(gwoyeuTop100k.size(), 100000u);
  ASSERT_FALSE(gwoyeuRadicals.empty());

  // 020 SC-001：验证 Top 10万纯国罗词频加权平均码长 < 9.0、原生零重码率 >= 93%、补末字形码唯一率 >= 97.5%
  {
    std::unordered_map<std::string, std::unordered_set<std::string>> pureSurfaces;
    std::unordered_map<std::string, std::unordered_set<std::string>> tailSurfaces;
    double weightedLenSum = 0.0;
    double weightTotal = 0.0;
    for (const auto &e : gwoyeuTop100k) {
      pureSurfaces[e.pinyinFull].insert(e.surfaceForm);
      const std::string suf = gwoyeuRadicals.lookupSuffix(e.surfaceForm, e.pinyinFull);
      tailSurfaces[e.pinyinFull + suf].insert(e.surfaceForm);
      weightedLenSum += static_cast<double>(e.pinyinFull.size()) * e.frequencyWeight;
      weightTotal += e.frequencyWeight;
    }
    const double weightedAvgLen = weightedLenSum / weightTotal;
    EXPECT_LT(weightedAvgLen, 9.0);

    std::size_t nativeUnique = 0;
    std::size_t tailUnique = 0;
    for (const auto &e : gwoyeuTop100k) {
      if (pureSurfaces[e.pinyinFull].size() == 1u) {
        ++nativeUnique;
      }
      const std::string suf = gwoyeuRadicals.lookupSuffix(e.surfaceForm, e.pinyinFull);
      if (tailSurfaces[e.pinyinFull + suf].size() == 1u) {
        ++tailUnique;
      }
    }
    EXPECT_GE(static_cast<double>(nativeUnique) / static_cast<double>(gwoyeuTop100k.size()), 0.93);
    EXPECT_GE(static_cast<double>(tailUnique) / static_cast<double>(gwoyeuTop100k.size()), 0.975);
  }

  std::vector<DictionaryEntry> gwoyeuEntries = gwoyeu8105;
  gwoyeuEntries.insert(gwoyeuEntries.end(), gwoyeuTop100k.begin(), gwoyeuTop100k.end());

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
  FastCorrector corrector(pinyinEntries, enWords, opts, {}, gwoyeuEntries, gwoyeuRadicals);
  (void)corrector.buildLattice(QStringLiteral("ni"), 2);

  // 0) 020 & 021：真实 Top 10万词库下按需词尾形码过滤 < 2ms、第 1 候选精准命中且空格后保持原输入文本
  const std::vector<std::pair<std::string, std::string>> realAuxSamples = {
      {"aik ", "哎"},
      {"aikf ", "唉"},
      {"ayc ", "艾"},
      {"aycl ", "爱"},
      {"jehged ", "这个"},
      {"jehgek ", "这歌"},
      {"inweyp ", "音位"},
      {"dannshyh ", "但是"},
      {"suooyii ", "所以"},
  };
  for (const auto &[input, expected] : realAuxSamples) {
    const auto start = std::chrono::steady_clock::now();
    const auto lat = corrector.buildLattice(QString::fromStdString(input), static_cast<int>(input.size()));
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    ASSERT_FALSE(lat.cells.empty());
    ASSERT_FALSE(lat.cells[0].candidates.empty()) << "input=" << input;
    EXPECT_EQ(lat.cells[0].candidates[0].surfaceForm.toStdString(), expected) << "input=" << input;
    EXPECT_EQ(lat.toDisplayText().toStdString(), input.substr(0, input.size() - 1)) << "input=" << input;
    EXPECT_LT(elapsedMs, 2) << "词尾形码过滤超时: " << input;
  }
  // 高频纯国罗单字重合英文保留原文；任意方案组合下均不自动直出
  for (const char *en : {"for ", "man ", "she "}) {
    const auto lat = corrector.buildLattice(QString::fromUtf8(en), static_cast<int>(std::strlen(en)));
    EXPECT_EQ(lat.cells[0].candidates.front().source, CandidateEntry::Source::ExactEnglish);
    EXPECT_EQ(lat.toDisplayText().toStdString(), std::string(en, std::strlen(en) - 1));
  }
  EXPECT_EQ(corrector.correct(QStringLiteral("kongjian ")).toStdString(), "kongjian");
  opts.enablePinyin = false;
  corrector.updateOptions(opts);
  const auto kongjianLat = corrector.buildLattice(QStringLiteral("kongjian "), 9);
  ASSERT_FALSE(kongjianLat.cells[0].candidates.empty());
  EXPECT_EQ(kongjianLat.cells[0].candidates[0].surfaceForm.toStdString(), "空间");
  EXPECT_EQ(kongjianLat.toDisplayText().toStdString(), "kongjian");
  opts.enablePinyin = true;
  corrector.updateOptions(opts);

  // 1) SC-001/SC-002：验证 >= 30 个严格不在 gwoyeu_top100k 中的未登录多字纯国罗短语（仅手选 DP，绝不自动直出）
  const std::vector<std::pair<std::string, std::string>> gwoyeuDpSamples = {
      {"woojintianchiuhbeeijing", "我今天去北京"},
      {"beeijingfengguang", "北京风光"},
      {"shanqhaeyehseh", "上海夜色"},
      {"shiancherngchyang", "西安城墙"},
      {"fangannluohdih", "方案落地"},
      {"faangaanjehchyuan", "反感这权"},
      {"jonggworenhao", "中国人好"},
      {"kuaylehshenghwo", "快乐生活"},
      {"tzyhranyeuyanshyue", "自然语言学"},
      {"suannfaayiinchyng", "算法引擎"},
      {"woangluohgongsy", "网络公司"},
      {"anchyuansheenjih", "安全审计"},
      {"shihtoongroanjiann", "系统软件"},
      {"baanbeenfabuh", "版本发布"},
      {"shinqnengjijoen", "性能基准"},
      {"kongjiandueychyi", "空间对齐"},
      {"shyrjianchuangkoou", "时间窗口"},
      {"bianyihyiinchyng", "编译引擎"},
      {"shiannchernganchyuan", "线程安全"},
      {"binqfashehjih", "并发设计"},
      {"wenjianndaakai", "文件打开"},
      {"jiannparnshuruh", "键盘输入"},
      {"hanntzyhchiefen", "汉字切分"},
      {"tsyrkuhjeansuoo", "词库检索"},
      {"jintiantianchihjenhao", "今天天气真好"},
      {"mingtianchiuhshanqhae", "明天去上海"},
      {"dahjiaichiishyueshyi", "大家一起学习"},
      {"rengongjyhnengjihshuh", "人工智能技术"},
      {"roanjiannyiinchyng", "软件引擎"},
      {"tsehshyhyiinchyng", "测试引擎"},
      {"daymaasheenjih", "代码审计"},
      {"roanjiannsheenjih", "软件审计"},
      {"wenjiannjeansuoo", "文件检索"},
  };
  ASSERT_GE(gwoyeuDpSamples.size(), 30u);

  for (const auto &[code, expectedSurface] : gwoyeuDpSamples) {
    ASSERT_FALSE(staticGwoyeuCodes.contains(code)) << "意外命中静态国罗表: " << code;
    ASSERT_FALSE(enWords.contains(code));

    const auto start = std::chrono::steady_clock::now();
    const auto lattice = corrector.buildLattice(QString::fromStdString(code + " "), static_cast<int>(code.size()) + 1);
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
    EXPECT_EQ(lattice.toDisplayText().toStdString(), code) << "纯国罗 DP 不得自动直出: " << code;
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
    EXPECT_EQ(lattice.toDisplayText().toStdString(), py) << "全拼 DP 不得自动直出: " << py;
    EXPECT_LT(elapsedMs, 8) << "全拼 DP 超时: " << py;
  }

  // 3) SC-003：高频英文在真实库全开下保持第一优先级与原文输出
  for (const char *en : {"banana ", "hello ", "code ", "because "}) {
    const auto lat = corrector.buildLattice(QString::fromUtf8(en), static_cast<int>(std::strlen(en)));
    ASSERT_EQ(lat.cells.size(), 1u);
    EXPECT_EQ(lat.cells[0].candidates.front().source, CandidateEntry::Source::ExactEnglish);
    EXPECT_EQ(lat.toDisplayText().toStdString(), std::string(en, std::strlen(en) - 1));
  }

  // 4) SC-002：超限异常串与含乱码超长串必须在 < 2ms 内安全退回
  const std::vector<std::string> oversizedSamples = {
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
  {
    opts.enableGwoyeuRadicals = false;
    corrector.updateOptions(opts);
    const std::string pyOversized(UnspacedDpSegmenter::kMaxPinyinInputLength + 1, 'a');
    const auto start = std::chrono::steady_clock::now();
    const auto lattice =
        corrector.buildLattice(QString::fromStdString(pyOversized), static_cast<int>(pyOversized.size()));
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    ASSERT_EQ(lattice.cells.size(), 1u);
    for (const auto &cand : lattice.cells[0].candidates) {
      EXPECT_NE(cand.source, CandidateEntry::Source::DpPinyinSegment);
    }
    EXPECT_LT(elapsedMs, 2);
  }

  // 5) SC-004：末尾残缺前缀不输出截断 DP 结果
  const auto truncated = corrector.buildLattice(QStringLiteral("wojintianqubeij"), 15);
  ASSERT_EQ(truncated.cells.size(), 1u);
  for (const auto &cand : truncated.cells[0].candidates) {
    EXPECT_NE(cand.source, CandidateEntry::Source::DpPinyinSegment);
    EXPECT_NE(cand.source, CandidateEntry::Source::DpGwoyeuSegment);
  }
}
