#include "babel/src/fastpath/DictionarySchema.h"

#include <spdlog/spdlog.h>

namespace babel::fastpath {

bool ensureDictionarySchema(sqlite3 *db) {
  static constexpr char kCreateTableSql[] =
      "CREATE TABLE IF NOT EXISTS dictionary_entry ("
      "entry_id INTEGER PRIMARY KEY AUTOINCREMENT,"
      "surface_form TEXT NOT NULL,"
      "pinyin_full TEXT,"
      "pinyin_abbrev TEXT,"
      "frequency_weight REAL NOT NULL DEFAULT 1.0,"
      "pinyin_syllables TEXT NOT NULL DEFAULT '',"
      "UNIQUE(surface_form, pinyin_full)"
      ");";
  char *errMsg = nullptr;
  const int rc = sqlite3_exec(db, kCreateTableSql, nullptr, nullptr, &errMsg);
  if (rc != SQLITE_OK) {
    spdlog::error("ensureDictionarySchema 失败: {}", errMsg ? errMsg : "unknown");
    sqlite3_free(errMsg);
    return false;
  }

  // 兼容已有测试库的增量迁移检查：若缺少 pinyin_syllables 列则自动补列
  sqlite3_stmt *pragmaStmt = nullptr;
  bool hasSyllablesCol = false;
  if (sqlite3_prepare_v2(db, "PRAGMA table_info(dictionary_entry);", -1, &pragmaStmt, nullptr) == SQLITE_OK) {
    while (sqlite3_step(pragmaStmt) == SQLITE_ROW) {
      if (const auto *colName = sqlite3_column_text(pragmaStmt, 1)) {
        if (std::string(reinterpret_cast<const char *>(colName)) == "pinyin_syllables") {
          hasSyllablesCol = true;
          break;
        }
      }
    }
    sqlite3_finalize(pragmaStmt);
  }
  if (!hasSyllablesCol) {
    char *alterErr = nullptr;
    if (sqlite3_exec(db, "ALTER TABLE dictionary_entry ADD COLUMN pinyin_syllables TEXT NOT NULL DEFAULT '';",
                     nullptr, nullptr, &alterErr) != SQLITE_OK) {
      spdlog::error("ensureDictionarySchema 补列 pinyin_syllables 失败: {}", alterErr ? alterErr : "unknown");
      sqlite3_free(alterErr);
      return false;
    }
  }
  return true;
}

bool insertDictionaryEntries(sqlite3 *db, const std::vector<DictionaryEntry> &entries) {
  static constexpr char kInsertSql[] =
      "INSERT OR IGNORE INTO dictionary_entry "
      "(surface_form, pinyin_full, pinyin_abbrev, frequency_weight, pinyin_syllables) "
      "VALUES (?, ?, ?, ?, ?);";
  sqlite3_stmt *stmt = nullptr;
  if (sqlite3_prepare_v2(db, kInsertSql, -1, &stmt, nullptr) != SQLITE_OK) {
    spdlog::error("insertDictionaryEntries prepare 失败: {}", sqlite3_errmsg(db));
    return false;
  }
  // 002-lattice-dict-model-switch：真实词库规模下（单文件可达数十万条，
  // research.md §1）逐行独立 autocommit 事务的写入耗时不可接受（数十万次磁盘
  // fsync）；显式包裹为单个事务（纯内部性能实现细节，不改变 INSERT OR IGNORE
  // 语义与最终持久化结果，宪章原则 IV）。
  char *errMsg = nullptr;
  sqlite3_exec(db, "BEGIN TRANSACTION;", nullptr, nullptr, &errMsg);
  sqlite3_free(errMsg);
  bool ok = true;
  for (const auto &entry : entries) {
    sqlite3_reset(stmt);
    sqlite3_bind_text(stmt, 1, entry.surfaceForm.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, entry.pinyinFull.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, entry.pinyinAbbrev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 4, entry.frequencyWeight);
    sqlite3_bind_text(stmt, 5, entry.pinyinSyllables.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
      spdlog::error("insertDictionaryEntries step 失败: {}", sqlite3_errmsg(db));
      ok = false;
    }
  }
  sqlite3_finalize(stmt);
  errMsg = nullptr;
  sqlite3_exec(db, "COMMIT;", nullptr, nullptr, &errMsg);
  sqlite3_free(errMsg);
  return ok;
}

std::vector<DictionaryEntry> loadAllDictionaryEntries(sqlite3 *db) {
  std::vector<DictionaryEntry> result;
  static constexpr char kSelectSql[] =
      "SELECT entry_id, surface_form, pinyin_full, pinyin_abbrev, frequency_weight, pinyin_syllables "
      "FROM dictionary_entry;";
  sqlite3_stmt *stmt = nullptr;
  if (sqlite3_prepare_v2(db, kSelectSql, -1, &stmt, nullptr) != SQLITE_OK) {
    spdlog::error("loadAllDictionaryEntries prepare 失败: {}", sqlite3_errmsg(db));
    return result;
  }
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    DictionaryEntry entry;
    entry.entryId = sqlite3_column_int64(stmt, 0);
    if (const auto *text = sqlite3_column_text(stmt, 1)) {
      entry.surfaceForm = reinterpret_cast<const char *>(text);
    }
    if (const auto *text = sqlite3_column_text(stmt, 2)) {
      entry.pinyinFull = reinterpret_cast<const char *>(text);
    }
    if (const auto *text = sqlite3_column_text(stmt, 3)) {
      entry.pinyinAbbrev = reinterpret_cast<const char *>(text);
    }
    entry.frequencyWeight = sqlite3_column_double(stmt, 4);
    if (const auto *text = sqlite3_column_text(stmt, 5)) {
      entry.pinyinSyllables = reinterpret_cast<const char *>(text);
    }
    result.push_back(std::move(entry));
  }
  sqlite3_finalize(stmt);
  return result;
}

std::vector<DictionaryEntry> builtinSeedDictionary() {
  // 最小内置种子词典：覆盖 quickstart.md 验证场景一的典型中英拼音混排样例
  // （如 "wo xiang shuo zhege idea hen hao"）。生产环境词库由用户/运维按需扩充，
  // 不随本特性引入网络下载能力（Assumptions：全程本地离线运行）。
  return {
      {0, "我", "wo", "w", 100.0},
      {0, "想", "xiang", "x", 100.0},
      {0, "说", "shuo", "s", 100.0},
      {0, "这个", "zhege", "zg", 100.0},
      {0, "这", "zhe", "z", 90.0},
      {0, "个", "ge", "g", 90.0},
      {0, "很", "hen", "h", 100.0},
      {0, "好", "hao", "h", 100.0},
      {0, "的", "de", "d", 100.0},
      {0, "是", "shi", "s", 100.0},
      {0, "不", "bu", "b", 100.0},
      {0, "了", "le", "l", 100.0},
      {0, "在", "zai", "z", 100.0},
      {0, "有", "you", "y", 100.0},
      {0, "idea", "", "", 80.0},
  };
}

}  // namespace babel::fastpath
