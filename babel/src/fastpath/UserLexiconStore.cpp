#include "babel/src/fastpath/UserLexiconStore.h"

#include <QString>
#include <spdlog/spdlog.h>
#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace babel::fastpath {

namespace {

constexpr double kSecondsPerDay = 86400.0;
constexpr double kLn2 = 0.69314718055994530942;

bool execSqlite(sqlite3 *db, const char *sql, const char *context) {
  char *errMsg = nullptr;
  const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &errMsg);
  if (rc != SQLITE_OK) {
    spdlog::warn("UserLexiconStore SQLite {} failed (rc={}): {}", context, rc,
                 errMsg ? errMsg : sqlite3_errmsg(db));
    sqlite3_free(errMsg);
    return false;
  }
  return true;
}

std::string trimAsciiWhitespace(const std::string &input) {
  std::size_t begin = 0;
  while (begin < input.size() && std::isspace(static_cast<unsigned char>(input[begin])) != 0) {
    ++begin;
  }
  std::size_t end = input.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(input[end - 1])) != 0) {
    --end;
  }
  return input.substr(begin, end - begin);
}

}  // namespace

UserLexiconStore::UserLexiconStore(const std::filesystem::path &dbPath,
                                   const std::filesystem::path &staticBigramsPath, ClockFn clockFn)
    : m_clockFn(std::move(clockFn)) {
  if (!m_clockFn) {
    m_clockFn = []() -> std::int64_t {
      return std::chrono::duration_cast<std::chrono::seconds>(
                 std::chrono::system_clock::now().time_since_epoch())
          .count();
    };
  }

  if (!dbPath.empty()) {
    initDatabase(dbPath);
  }
  if (!staticBigramsPath.empty()) {
    loadStaticBigrams(staticBigramsPath);
  }
}

UserLexiconStore::~UserLexiconStore() {
  std::lock_guard<std::mutex> lock(m_mutex);
  if (m_db != nullptr) {
    sqlite3_close(m_db);
    m_db = nullptr;
  }
}

bool UserLexiconStore::persistenceAvailable() const {
  std::lock_guard<std::mutex> lock(m_mutex);
  return m_persistenceAvailable;
}

std::int64_t UserLexiconStore::currentTimeSec() const {
  return m_clockFn ? m_clockFn() : 0;
}

std::string UserLexiconStore::normalizeToken(const std::string &raw) {
  if (raw.empty()) {
    return {};
  }
  const QString trimmed = QString::fromUtf8(raw.data(), static_cast<int>(raw.size())).trimmed();
  if (trimmed.isEmpty()) {
    return {};
  }

  // 至少包含一个字母或汉字字符，过滤纯标点、纯数字及数字标点组合（如 "2026-12-04"）
  bool hasLetter = false;
  for (const QChar ch : trimmed) {
    if (ch.isLetter()) {
      hasLetter = true;
      break;
    }
  }
  if (!hasLetter) {
    return {};
  }

  std::string utf8 = trimmed.toUtf8().toStdString();
  for (char &ch : utf8) {
    const unsigned char uch = static_cast<unsigned char>(ch);
    if (uch >= 'A' && uch <= 'Z') {
      ch = static_cast<char>(uch - 'A' + 'a');
    }
  }
  return utf8;
}

double UserLexiconStore::decayedCount(double rawCount, std::int64_t lastUsedSec, std::int64_t nowSec,
                                      double halfLifeDays) {
  if (rawCount <= 0.0) {
    return 0.0;
  }
  if (halfLifeDays <= 0.0) {
    return rawCount;
  }
  const std::int64_t dtSec = std::max<std::int64_t>(0, nowSec - lastUsedSec);
  if (dtSec == 0) {
    return rawCount;
  }
  const double dtDays = static_cast<double>(dtSec) / kSecondsPerDay;
  return rawCount * std::exp(-kLn2 * dtDays / halfLifeDays);
}

void UserLexiconStore::initDatabase(const std::filesystem::path &dbPath) {
  std::error_code ec;
  const std::filesystem::path parentDir = dbPath.parent_path();
  if (!parentDir.empty()) {
    std::filesystem::create_directories(parentDir, ec);
    if (ec) {
      spdlog::warn("UserLexiconStore: 创建数据库目录失败，降级为纯内存态 ({}: {})", dbPath.string(),
                   ec.message());
      m_persistenceAvailable = false;
      return;
    }
  }

  sqlite3 *db = nullptr;
  const int openRc =
      sqlite3_open_v2(dbPath.string().c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
  if (openRc != SQLITE_OK || db == nullptr) {
    spdlog::warn("UserLexiconStore: 打开 SQLite 失败，降级为纯内存态 ({}: {})", dbPath.string(),
                 db ? sqlite3_errmsg(db) : "null handle");
    if (db != nullptr) {
      sqlite3_close(db);
    }
    m_persistenceAvailable = false;
    return;
  }

  const auto failAndFallback = [&]() {
    m_unigrams.clear();
    m_bigrams.clear();
    sqlite3_close(db);
    m_db = nullptr;
    m_persistenceAvailable = false;
  };

  if (!execSqlite(db, "PRAGMA journal_mode=WAL;", "WAL") ||
      !execSqlite(db, "PRAGMA synchronous=NORMAL;", "synchronous") ||
      !execSqlite(db,
                  "CREATE TABLE IF NOT EXISTS user_unigram ("
                  "token TEXT PRIMARY KEY,"
                  "count REAL NOT NULL,"
                  "last_used_sec INTEGER NOT NULL"
                  ");",
                  "create user_unigram") ||
      !execSqlite(db,
                  "CREATE TABLE IF NOT EXISTS user_bigram ("
                  "prev_token TEXT NOT NULL,"
                  "token TEXT NOT NULL,"
                  "count REAL NOT NULL,"
                  "last_used_sec INTEGER NOT NULL,"
                  "PRIMARY KEY (prev_token, token)"
                  ");",
                  "create user_bigram")) {
    failAndFallback();
    return;
  }

  // 全量热加载 user_unigram
  {
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT token, count, last_used_sec FROM user_unigram;", -1, &stmt,
                           nullptr) != SQLITE_OK) {
      spdlog::warn("UserLexiconStore: 读取 user_unigram 失败，降级为纯内存态: {}", sqlite3_errmsg(db));
      failAndFallback();
      return;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
      const auto *tokPtr = sqlite3_column_text(stmt, 0);
      if (!tokPtr) {
        continue;
      }
      const std::string token = normalizeToken(reinterpret_cast<const char *>(tokPtr));
      const double count = sqlite3_column_double(stmt, 1);
      const std::int64_t lastUsedSec = sqlite3_column_int64(stmt, 2);
      if (!token.empty() && count > 0.0) {
        m_unigrams[token] = LexiconStat{count, lastUsedSec};
      }
    }
    sqlite3_finalize(stmt);
  }

  // 全量热加载 user_bigram
  {
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT prev_token, token, count, last_used_sec FROM user_bigram;", -1, &stmt,
                           nullptr) != SQLITE_OK) {
      spdlog::warn("UserLexiconStore: 读取 user_bigram 失败，降级为纯内存态: {}", sqlite3_errmsg(db));
      failAndFallback();
      return;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
      const auto *prevPtr = sqlite3_column_text(stmt, 0);
      const auto *tokPtr = sqlite3_column_text(stmt, 1);
      if (!prevPtr || !tokPtr) {
        continue;
      }
      const std::string prevToken = normalizeToken(reinterpret_cast<const char *>(prevPtr));
      const std::string token = normalizeToken(reinterpret_cast<const char *>(tokPtr));
      const double count = sqlite3_column_double(stmt, 2);
      const std::int64_t lastUsedSec = sqlite3_column_int64(stmt, 3);
      if (!prevToken.empty() && !token.empty() && count > 0.0) {
        m_bigrams[prevToken][token] = LexiconStat{count, lastUsedSec};
      }
    }
    sqlite3_finalize(stmt);
  }

  m_db = db;
  m_persistenceAvailable = true;
}

void UserLexiconStore::loadStaticBigrams(const std::filesystem::path &path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) {
    return;
  }
  std::ifstream ifs(path);
  if (!ifs.is_open()) {
    spdlog::warn("UserLexiconStore: 无法读取静态二元表 {}，将忽略加载", path.string());
    return;
  }

  std::string line;
  while (std::getline(ifs, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::string trimmedLine = trimAsciiWhitespace(line);
    if (trimmedLine.empty() || trimmedLine[0] == '#') {
      continue;
    }

    const std::size_t tab1 = line.find('\t');
    if (tab1 == std::string::npos) {
      continue;
    }
    const std::size_t tab2 = line.find('\t', tab1 + 1);
    if (tab2 == std::string::npos || line.find('\t', tab2 + 1) != std::string::npos) {
      continue;
    }

    const std::string normPrev = normalizeToken(line.substr(0, tab1));
    const std::string normTarget = normalizeToken(line.substr(tab1 + 1, tab2 - tab1 - 1));
    const std::string weightStr = trimAsciiWhitespace(line.substr(tab2 + 1));
    if (normPrev.empty() || normTarget.empty() || weightStr.empty()) {
      continue;
    }

    char *endPtr = nullptr;
    const double weight = std::strtod(weightStr.c_str(), &endPtr);
    if (endPtr == weightStr.c_str() || *endPtr != '\0' || !std::isfinite(weight) || weight <= 0.0) {
      continue;
    }

    double &slot = m_staticBigrams[normPrev][normTarget];
    if (weight > slot) {
      slot = weight;
    }
  }
}

void UserLexiconStore::recordSelection(const std::string &prevToken, const std::string &targetToken) {
  const std::string normTarget = normalizeToken(targetToken);
  if (normTarget.empty()) {
    return;
  }
  const std::string normPrev = normalizeToken(prevToken);

  std::lock_guard<std::mutex> lock(m_mutex);
  const std::int64_t nowSec = currentTimeSec();

  auto &uniStat = m_unigrams[normTarget];
  const double decayedUni = decayedCount(uniStat.count, uniStat.lastUsedSec, nowSec);
  uniStat.count = decayedUni + 1.0;
  uniStat.lastUsedSec = nowSec;

  LexiconStat updatedBigram;
  if (!normPrev.empty()) {
    auto &biStat = m_bigrams[normPrev][normTarget];
    const double decayedBi = decayedCount(biStat.count, biStat.lastUsedSec, nowSec);
    biStat.count = decayedBi + 1.0;
    biStat.lastUsedSec = nowSec;
    updatedBigram = biStat;
  }

  if (!m_persistenceAvailable || m_db == nullptr) {
    return;
  }

  if (!execSqlite(m_db, "BEGIN IMMEDIATE;", "begin recordSelection")) {
    return;
  }

  bool ok = true;
  {
    sqlite3_stmt *stmt = nullptr;
    static constexpr char kUpsertUni[] =
        "INSERT INTO user_unigram (token, count, last_used_sec) VALUES (?, ?, ?) "
        "ON CONFLICT(token) DO UPDATE SET count = excluded.count, last_used_sec = excluded.last_used_sec;";
    if (sqlite3_prepare_v2(m_db, kUpsertUni, -1, &stmt, nullptr) == SQLITE_OK) {
      sqlite3_bind_text(stmt, 1, normTarget.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_double(stmt, 2, uniStat.count);
      sqlite3_bind_int64(stmt, 3, uniStat.lastUsedSec);
      if (sqlite3_step(stmt) != SQLITE_DONE) {
        spdlog::warn("UserLexiconStore: upsert user_unigram failed: {}", sqlite3_errmsg(m_db));
        ok = false;
      }
      sqlite3_finalize(stmt);
    } else {
      spdlog::warn("UserLexiconStore: prepare user_unigram failed: {}", sqlite3_errmsg(m_db));
      ok = false;
    }
  }

  if (ok && !normPrev.empty()) {
    sqlite3_stmt *stmt = nullptr;
    static constexpr char kUpsertBi[] =
        "INSERT INTO user_bigram (prev_token, token, count, last_used_sec) VALUES (?, ?, ?, ?) "
        "ON CONFLICT(prev_token, token) DO UPDATE SET count = excluded.count, "
        "last_used_sec = excluded.last_used_sec;";
    if (sqlite3_prepare_v2(m_db, kUpsertBi, -1, &stmt, nullptr) == SQLITE_OK) {
      sqlite3_bind_text(stmt, 1, normPrev.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(stmt, 2, normTarget.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_double(stmt, 3, updatedBigram.count);
      sqlite3_bind_int64(stmt, 4, updatedBigram.lastUsedSec);
      if (sqlite3_step(stmt) != SQLITE_DONE) {
        spdlog::warn("UserLexiconStore: upsert user_bigram failed: {}", sqlite3_errmsg(m_db));
        ok = false;
      }
      sqlite3_finalize(stmt);
    } else {
      spdlog::warn("UserLexiconStore: prepare user_bigram failed: {}", sqlite3_errmsg(m_db));
      ok = false;
    }
  }

  if (ok) {
    execSqlite(m_db, "COMMIT;", "commit recordSelection");
  } else {
    execSqlite(m_db, "ROLLBACK;", "rollback recordSelection");
  }
}

double UserLexiconStore::queryUnigram(const std::string &targetToken) const {
  const std::string normTarget = normalizeToken(targetToken);
  if (normTarget.empty()) {
    return 0.0;
  }
  std::lock_guard<std::mutex> lock(m_mutex);
  const auto it = m_unigrams.find(normTarget);
  if (it == m_unigrams.end()) {
    return 0.0;
  }
  return decayedCount(it->second.count, it->second.lastUsedSec, currentTimeSec());
}

double UserLexiconStore::queryBigram(const std::string &prevToken, const std::string &targetToken) const {
  const std::string normPrev = normalizeToken(prevToken);
  const std::string normTarget = normalizeToken(targetToken);
  if (normPrev.empty() || normTarget.empty()) {
    return 0.0;
  }
  std::lock_guard<std::mutex> lock(m_mutex);
  const auto prevIt = m_bigrams.find(normPrev);
  if (prevIt == m_bigrams.end()) {
    return 0.0;
  }
  const auto tokIt = prevIt->second.find(normTarget);
  if (tokIt == prevIt->second.end()) {
    return 0.0;
  }
  return decayedCount(tokIt->second.count, tokIt->second.lastUsedSec, currentTimeSec());
}

double UserLexiconStore::queryStaticBigram(const std::string &prevToken,
                                           const std::string &targetToken) const {
  const std::string normPrev = normalizeToken(prevToken);
  const std::string normTarget = normalizeToken(targetToken);
  if (normPrev.empty() || normTarget.empty()) {
    return 0.0;
  }
  std::lock_guard<std::mutex> lock(m_mutex);
  const auto prevIt = m_staticBigrams.find(normPrev);
  if (prevIt == m_staticBigrams.end()) {
    return 0.0;
  }
  const auto tokIt = prevIt->second.find(normTarget);
  return (tokIt == prevIt->second.end()) ? 0.0 : tokIt->second;
}

void UserLexiconStore::clearAll() {
  std::lock_guard<std::mutex> lock(m_mutex);
  m_unigrams.clear();
  m_bigrams.clear();

  if (!m_persistenceAvailable || m_db == nullptr) {
    return;
  }

  if (!execSqlite(m_db, "BEGIN IMMEDIATE;", "begin clearAll")) {
    return;
  }
  if (execSqlite(m_db, "DELETE FROM user_unigram;", "delete user_unigram") &&
      execSqlite(m_db, "DELETE FROM user_bigram;", "delete user_bigram")) {
    execSqlite(m_db, "COMMIT;", "commit clearAll");
  } else {
    execSqlite(m_db, "ROLLBACK;", "rollback clearAll");
  }
}

int UserLexiconStore::totalUserEntryCount() const {
  std::lock_guard<std::mutex> lock(m_mutex);
  std::size_t total = m_unigrams.size();
  for (const auto &[prev, targets] : m_bigrams) {
    total += targets.size();
  }
  return static_cast<int>(total);
}

std::size_t UserLexiconStore::staticBigramCount() const {
  std::lock_guard<std::mutex> lock(m_mutex);
  std::size_t total = 0;
  for (const auto &[prev, targets] : m_staticBigrams) {
    total += targets.size();
  }
  return total;
}

}  // namespace babel::fastpath
