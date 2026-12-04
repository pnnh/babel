#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "babel/src/fastpath/StatisticalContextReranker.h"
#include "babel/src/fastpath/UserLexiconStore.h"

namespace {

using babel::fastpath::CandidateEntry;
using babel::fastpath::ContextWindow;
using babel::fastpath::StatisticalContextReranker;
using babel::fastpath::UserLexiconStore;

std::filesystem::path makeCleanTempDir(const char *name) {
  const auto dir = std::filesystem::temp_directory_path() / name;
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  return dir;
}

TEST(UserLexiconStoreTest, PersistsAcrossRestartAndClearsCleanly) {
  const auto dir = makeCleanTempDir("babel_user_lexicon_persist_test");
  const auto dbPath = dir / "user_lexicon.sqlite3";

  std::int64_t now = 1'700'000'000;
  {
    UserLexiconStore store(dbPath, {}, [&now]() { return now; });
    ASSERT_TRUE(store.persistenceAvailable());
    EXPECT_EQ(store.totalUserEntryCount(), 0);

    store.recordSelection("", "我");
    store.recordSelection("我", "和");
    EXPECT_EQ(store.totalUserEntryCount(), 3);  // unigram("我"), unigram("和"), bigram("我","和")
    EXPECT_DOUBLE_EQ(store.queryUnigram("和"), 1.0);
    EXPECT_DOUBLE_EQ(store.queryBigram("我", "和"), 1.0);
  }

  // 新实例从同一 SQLite 文件恢复历史统计
  {
    UserLexiconStore reloaded(dbPath, {}, [&now]() { return now; });
    ASSERT_TRUE(reloaded.persistenceAvailable());
    EXPECT_EQ(reloaded.totalUserEntryCount(), 3);
    EXPECT_DOUBLE_EQ(reloaded.queryUnigram("和"), 1.0);
    EXPECT_DOUBLE_EQ(reloaded.queryBigram("我", "和"), 1.0);

    reloaded.clearAll();
    EXPECT_EQ(reloaded.totalUserEntryCount(), 0);
    EXPECT_DOUBLE_EQ(reloaded.queryUnigram("和"), 0.0);
    EXPECT_DOUBLE_EQ(reloaded.queryBigram("我", "和"), 0.0);
  }

  // 清空后再开新实例依然保持 0 条
  {
    UserLexiconStore afterClear(dbPath, {}, [&now]() { return now; });
    ASSERT_TRUE(afterClear.persistenceAvailable());
    EXPECT_EQ(afterClear.totalUserEntryCount(), 0);
  }

  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
}

TEST(UserLexiconStoreTest, ThirtyDayHalfLifeDecayAllowsRecentHabitToOvertakeOld) {
  const auto dir = makeCleanTempDir("babel_user_lexicon_decay_test");
  const auto dbPath = dir / "user_lexicon.sqlite3";
  constexpr std::int64_t kDaySec = 86400;

  std::int64_t now = 1'700'000'000;
  UserLexiconStore store(dbPath, {}, [&now]() { return now; });

  // 第 0 天连续选中 "旧词" 2 次
  store.recordSelection("我", "旧词");
  store.recordSelection("我", "旧词");
  EXPECT_NEAR(store.queryBigram("我", "旧词"), 2.0, 1e-9);

  // 经过 30 天：半衰期应衰减为 ~1.0；经过 60 天：衰减为 ~0.5
  now += 30 * kDaySec;
  EXPECT_NEAR(store.queryBigram("我", "旧词"), 1.0, 1e-6);

  now += 30 * kDaySec;
  EXPECT_NEAR(store.queryBigram("我", "旧词"), 0.5, 1e-6);

  // 第 60 天选中一次 "新词"，新词频次 1.0 反超衰减后的老记录 0.5
  store.recordSelection("我", "新词");
  EXPECT_GT(store.queryBigram("我", "新词"), store.queryBigram("我", "旧词"));

  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
}

TEST(UserLexiconStoreTest, FiltersPunctuationDigitsAndNormalizesAsciiCase) {
  UserLexiconStore store;

  store.recordSelection(",", "，");
  store.recordSelection("123", "456");
  store.recordSelection("2026-12-04", "3.14");
  store.recordSelection("   ", "\t\n");
  EXPECT_EQ(store.totalUserEntryCount(), 0);

  // ASCII 字母自动小写归一，数字/标点前驱被忽略（不写入无效 bigram，仅写 unigram）
  store.recordSelection("123", "Hello");
  EXPECT_EQ(store.totalUserEntryCount(), 1);
  EXPECT_DOUBLE_EQ(store.queryUnigram("HELLO"), 1.0);
  EXPECT_DOUBLE_EQ(store.queryUnigram("hello"), 1.0);

  store.recordSelection("TODAY", "World");
  EXPECT_DOUBLE_EQ(store.queryBigram("today", "world"), 1.0);
  EXPECT_DOUBLE_EQ(store.queryBigram("Today", "WORLD"), 1.0);
}

TEST(UserLexiconStoreTest, DegradesGracefullyOnCorruptOrUnwritablePaths) {
  const auto dir = makeCleanTempDir("babel_user_lexicon_corrupt_test");

  // 1) 损坏的 SQLite 文件内容 -> 静默降级为纯内存态，不崩溃且可临时学习
  const auto corruptDb = dir / "corrupt.sqlite3";
  {
    std::ofstream ofs(corruptDb, std::ios::binary);
    ofs << "not a valid sqlite database payload!!";
  }
  {
    UserLexiconStore corruptStore(corruptDb);
    EXPECT_FALSE(corruptStore.persistenceAvailable());
    corruptStore.recordSelection("我", "和");
    EXPECT_DOUBLE_EQ(corruptStore.queryBigram("我", "和"), 1.0);
    corruptStore.clearAll();
    EXPECT_EQ(corruptStore.totalUserEntryCount(), 0);
  }

  // 2) 父路径是普通文件（无法创建目录/数据库） -> 静默降级为纯内存态
  const auto blockingFile = dir / "regular_file";
  {
    std::ofstream ofs(blockingFile);
    ofs << "blocker";
  }
  {
    UserLexiconStore unwritableStore(blockingFile / "nested.sqlite3");
    EXPECT_FALSE(unwritableStore.persistenceAvailable());
    unwritableStore.recordSelection("a", "b");
    EXPECT_EQ(unwritableStore.totalUserEntryCount(), 2);
  }

  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
}

TEST(UserLexiconStoreTest, LoadsOptionalStaticBigramsAndIgnoresMalformedOrMissingFiles) {
  const auto dir = makeCleanTempDir("babel_user_lexicon_static_test");

  // 1) 缺失文件静默跳过，条数为 0
  {
    UserLexiconStore storeMissing({}, dir / "nonexistent-static-bigrams.tsv");
    EXPECT_EQ(storeMissing.staticBigramCount(), 0u);
  }

  // 2) 混合合法行、注释、空行与多种畸形行
  const auto tsvPath = dir / "static-bigrams.tsv";
  {
    std::ofstream ofs(tsvPath);
    ofs << "# 注释行应当忽略\n"
        << "\n"
        << "   # 带前导空格注释\n"
        << "我\t喜欢\t2.5\n"
        << "BadColsOnly\n"
        << "我\t零权重\t0\n"
        << "我\t负权重\t-1.2\n"
        << "我\t非数字\tabc\n"
        << "123\t喜欢\t5.0\n"
        << "extra\tcol\t1.0\tgarbage\n"
        << "Good\tPair\t1.5\n";
  }

  auto store = std::make_shared<UserLexiconStore>(std::filesystem::path{}, tsvPath);
  EXPECT_EQ(store->staticBigramCount(), 2u);
  EXPECT_DOUBLE_EQ(store->queryStaticBigram("我", "喜欢"), 2.5);
  EXPECT_DOUBLE_EQ(store->queryStaticBigram("good", "pair"), 1.5);
  EXPECT_DOUBLE_EQ(store->queryStaticBigram("我", "零权重"), 0.0);

  // 静态先验在个人记忆为空时也可触发冷启动静态提权；且 clearAll() 不清空只读静态先验
  StatisticalContextReranker reranker(store);
  CandidateEntry en;
  en.surfaceForm = QStringLiteral("like");
  en.displayText = QStringLiteral("like");
  en.rawWeight = 1000.0;
  en.source = CandidateEntry::Source::ExactEnglish;

  CandidateEntry cn;
  cn.surfaceForm = QStringLiteral("喜欢");
  cn.displayText = QStringLiteral("xihuan 喜欢");
  cn.rawWeight = 100.0;
  cn.source = CandidateEntry::Source::PrefixPinyinWord;

  std::vector<CandidateEntry> cands = {en, cn};
  reranker.rerank(ContextWindow{{"我"}}, cands);
  ASSERT_EQ(cands.size(), 2u);
  EXPECT_EQ(cands[0].surfaceForm, QStringLiteral("喜欢"));

  store->recordSelection("我", "测试");
  EXPECT_GT(store->totalUserEntryCount(), 0);
  store->clearAll();
  EXPECT_EQ(store->totalUserEntryCount(), 0);
  EXPECT_DOUBLE_EQ(store->queryStaticBigram("我", "喜欢"), 2.5);

  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
}

}  // namespace
