#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <sqlite3.h>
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

  const auto entries = babel::fastpath::loadAllDictionaryEntries(db);
  sqlite3_close(db);

  const auto enWords = EnglishWordList::loadFromFile(dictDir / "common-english-words.txt");
  FastCorrector corrector(entries, enWords);

  // 含多词整句与高频 2 字母前缀光标展开（maxOverreach=6）
  const std::vector<QString> samples = {
      QStringLiteral("wo jintian xinqing hen bu hao wo xiang chi kaorou"),
      QStringLiteral("wo xiang he"),
      QStringLiteral("zhege idea mu"),
      QStringLiteral("wo zh"),
  };

  for (const auto &sample : samples) {
    const auto start = std::chrono::steady_clock::now();
    const auto lattice = corrector.buildLattice(sample, static_cast<int>(sample.size()));
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    EXPECT_GT(lattice.cells.size(), 0u);
    EXPECT_LT(elapsedMs, 100) << "sample = " << sample.toStdString();
  }
}
