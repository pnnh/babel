#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>

struct sqlite3;

namespace babel::fastpath {

/// 本地持久化选词记忆库与可选静态先验存储（015-context-statistical-reranking）：
/// - 持久化个人一元（`user_unigram`）与二元（`user_bigram`）选词频次至独立 SQLite WAL 数据库；
/// - 启动全量热加载至内存哈希表，确保同步重排查表 O(1) 无磁盘 I/O 阻塞；
/// - 支持 30 天半衰期指数时间衰减与自定义时钟注入（供单元测试验证时间衰减）；
/// - 可选加载 `<AppData>/dictionaries/static-bigrams.tsv` 三列静态先验表；
/// - 异常路径（只读/损坏/缺失）静默降级为纯内存态运行，严禁崩溃。
class UserLexiconStore {
 public:
  /// Unix 秒级时间戳时钟函数类型（默认使用 `std::chrono::system_clock::now()`）。
  using ClockFn = std::function<std::int64_t()>;

  /// 内存热缓存单条统计记录。
  struct LexiconStat {
    double count = 0.0;
    std::int64_t lastUsedSec = 0;
  };

  static constexpr double kDefaultHalfLifeDays = 30.0;

  explicit UserLexiconStore(const std::filesystem::path &dbPath = {},
                            const std::filesystem::path &staticBigramsPath = {},
                            ClockFn clockFn = {});
  ~UserLexiconStore();

  UserLexiconStore(const UserLexiconStore &) = delete;
  UserLexiconStore &operator=(const UserLexiconStore &) = delete;

  /// 是否成功打开并校验持久化 SQLite 数据库（仅用于诊断与测试断言；失败时静默退化为内存态）。
  bool persistenceAvailable() const;

  /// 记入一次选词学习（可选含前驱词元 `prevToken` 与当前选定目标词形 `targetToken`）。
  /// 自动过滤空白/纯标点/纯数字并对 ASCII 字母执行小写归一化；写入前对旧频次先应用 30 天衰减再 +1.0。
  void recordSelection(const std::string &prevToken, const std::string &targetToken);

  /// 查询给定目标词形经当前时间衰减后的个人一元有效频次。
  double queryUnigram(const std::string &targetToken) const;

  /// 查询 `(prevToken, targetToken)` 经当前时间衰减后的个人二元搭配有效频次。
  double queryBigram(const std::string &prevToken, const std::string &targetToken) const;

  /// 查询 `(prevToken, targetToken)` 在可选 `static-bigrams.tsv` 中的静态先验权重。
  double queryStaticBigram(const std::string &prevToken, const std::string &targetToken) const;

  /// 清空全部个人学习记忆（内存 + SQLite），不影响已加载的只读静态先验表。
  void clearAll();

  /// 返回当前已记录的个人一元词条数与二元搭配边数之和（供设置页展示）。
  int totalUserEntryCount() const;

  /// 返回已加载的静态二元先验条数（用于测试与诊断）。
  std::size_t staticBigramCount() const;

  /// 词元归一化与过滤：裁剪空白、要求至少包含一个字母/汉字字符（过滤纯标点与纯数字），
  /// 并将 ASCII 大写字母规整为小写；不合法词元返回空串。
  static std::string normalizeToken(const std::string &raw);

  /// 指数时间衰减计算：`rawCount * exp(-ln(2) * dtDays / halfLifeDays)`。
  static double decayedCount(double rawCount, std::int64_t lastUsedSec, std::int64_t nowSec,
                             double halfLifeDays = kDefaultHalfLifeDays);

 private:
  void initDatabase(const std::filesystem::path &dbPath);
  void loadStaticBigrams(const std::filesystem::path &path);
  std::int64_t currentTimeSec() const;

  ClockFn m_clockFn;
  mutable std::mutex m_mutex;
  sqlite3 *m_db = nullptr;
  bool m_persistenceAvailable = false;

  std::unordered_map<std::string, LexiconStat> m_unigrams;
  std::unordered_map<std::string, std::unordered_map<std::string, LexiconStat>> m_bigrams;
  std::unordered_map<std::string, std::unordered_map<std::string, double>> m_staticBigrams;
};

}  // namespace babel::fastpath
