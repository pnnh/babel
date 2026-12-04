# 数据模型与持久化结构：`015-context-statistical-reranking`

**Branch**: `015-context-statistical-reranking` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/015-context-statistical-reranking/spec.md)

---

## 1. 上下文重排抽象（`babel/src/fastpath/ContextReranker.h`）

### `ContextWindow`

| 字段 | 类型 | 说明 |
|------|------|------|
| `precedingTokens` | `std::vector<std::string>` | 活跃词元左侧按出现顺序排列的有效非标点/非数字词元（UTF-8；中文取目标汉字，英文保留文本） |
| `immediatePrevToken()` | 成员函数 | 返回紧邻前驱词元（`precedingTokens` 末元素），空上下文时返回空字符串 |

### `IContextReranker`

```cpp
class IContextReranker {
 public:
  virtual ~IContextReranker() = default;
  virtual void rerank(const ContextWindow &context,
                      std::vector<CandidateEntry> &candidates) const = 0;
};
```

- **设计用途**：`015` 由 `StatisticalContextReranker` 实现；后续 `016-neural-context-reranker` 可直接实现或装饰本接口。

---

## 2. 用户持久化记忆与静态先验存储（`babel/src/fastpath/UserLexiconStore`）

### 2.1 SQLite 表结构（`user_lexicon.sqlite3`）

```sql
CREATE TABLE IF NOT EXISTS user_unigram (
  token TEXT PRIMARY KEY,
  count REAL NOT NULL,
  last_used_sec INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS user_bigram (
  prev_token TEXT NOT NULL,
  token TEXT NOT NULL,
  count REAL NOT NULL,
  last_used_sec INTEGER NOT NULL,
  PRIMARY KEY (prev_token, token)
);
```

- 数据库初始化启用 `PRAGMA journal_mode=WAL;` 与 `PRAGMA synchronous=NORMAL;`。
- 所有写入记录对 ASCII 纯字母 token 执行小写归一化，过滤空串、纯标点（`FastCorrector::isWordBoundaryDelimiter` 或 Unicode 标点）及纯数字。

### 2.2 内存热缓存与可选静态表

| 内存字段 | 结构 | 说明 |
|----------|------|------|
| `m_unigrams` | `std::unordered_map<std::string, LexiconStat>` | `count`（累计有效频次）+ `lastUsedSec`（Unix 秒级时间戳） |
| `m_bigrams` | `std::unordered_map<std::string, std::unordered_map<std::string, LexiconStat>>` | `prev_token -> (token -> LexiconStat)` |
| `m_staticBigrams` | `std::unordered_map<std::string, std::unordered_map<std::string, double>>` | 从可选 TSV `prev\ttarget\tweight` 加载的静态先验映射 |
| `m_persistenceAvailable` | `bool` | 打开/建表失败时置为 `false`，静默降级为纯内存态运行 |

### 2.3 核心方法与不变式

- `recordSelection(const std::string &prevToken, const std::string &targetToken)`：先用当前时钟对旧 `count` 执行 30 天半衰期时间衰减再 `+ 1.0`，同步更新内存表及 SQLite（若 `m_persistenceAvailable == true`）；无有效 `prevToken` 时仅写 `user_unigram`。
- `clearAll()`：事务内执行 `DELETE FROM user_unigram; DELETE FROM user_bigram;` 并清空内存 `m_unigrams`、`m_bigrams`（不影响可选静态先验 `m_staticBigrams`）。
- `totalUserEntryCount()`：返回 `m_unigrams.size() + m_bigrams` 边总数，供设置面板展示学习条目数。

---

## 3. 统计重排器参数与打分模型（`StatisticalContextReranker`）

| 常量 / 字段 | 默认值 | 说明 |
|-------------|--------|------|
| `kHalfLifeDays` | `30.0` | 时间衰减半衰期（天），`decay = exp(-ln(2) * dtDays / 30.0)` |
| `kBigramPromoteThreshold` | `0.8` | 触发选项 B 跨类浮升的用户二元搭配有效频次阈值 |
| `kStaticPromoteThreshold` | `1.0` | 触发选项 B 跨类浮升的静态二元先验阈值 |
| `kUnigramPromoteThreshold` | `1.8` | 触发选项 B 跨类浮升的个人一元有效频次阈值 |
| `kMaxPromotedCandidates` | `3` | 单次首页至多允许破格浮升的候选条目数上限 |

- **打分公式**：`contextScore = 10.0 * log1p(b) + 4.0 * log1p(s) + 3.0 * log1p(u)`。
- **冷启动零扰动不变式**：当所有候选均 `u == 0 && b == 0 && s == 0` 时，保持原 `candidates` 向量逐项完全不变。

---

## 4. `DictionaryPaths` 与 `SessionController` 扩展

- `DictionaryPaths::conventionalUserLexiconDbPath()`：`QStandardPaths::AppDataLocation / "user_lexicon.sqlite3"`
- `DictionaryPaths::conventionalStaticBigramsFilePath()`：`conventionalDictionaryDirectory() / "static-bigrams.tsv"`
- `SessionController` 新增：
  - `Q_PROPERTY(int userLexiconEntryCount READ userLexiconEntryCount NOTIFY userLexiconChanged)`
  - `Q_INVOKABLE void clearUserLexiconMemory()`
  - 信号 `void userLexiconChanged()`
  - 测试注入接口 `setUserLexiconStore(std::shared_ptr<UserLexiconStore>)` 与 `setContextReranker(std::shared_ptr<IContextReranker>)`
