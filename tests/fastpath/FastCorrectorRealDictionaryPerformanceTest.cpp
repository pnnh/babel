#include <gtest/gtest.h>

#include <chrono>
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

using babel::fastpath::EnglishWordList;
using babel::fastpath::FastCorrector;
using babel::fastpath::RimeDictLoader;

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
