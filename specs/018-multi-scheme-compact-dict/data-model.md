# 数据模型设计：`018-multi-scheme-compact-dict`

**Branch**: `018-multi-scheme-compact-dict` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/018-multi-scheme-compact-dict/spec.md)

---

## 1. 词典条目模型与 SQLite 表（`DictionaryEntry` / `dictionary_entry`）

### 1.1 C++ 结构体 `babel::fastpath::DictionaryEntry`

位于 [DictionarySchema.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionarySchema.h)：

| 字段 | 类型 | 默认值 | 说明 |
| :--- | :--- | :--- | :--- |
| `entryId` | `int64_t` | `0` | SQLite 主键 |
| `surfaceForm` | `std::string` | `""` | 规范汉字词形（单字或词组） |
| `pinyinFull` | `std::string` | `""` | 去除空格后的连续拼音或国罗编码串（检索 Trie 键） |
| `pinyinAbbrev` | `std::string` | `""` | 各音节首字母拼成的简拼串 |
| `frequencyWeight` | `double` | `1.0` | 语料词频权重 |
| `pinyinSyllables` *(新增)* | `std::string` | `""` | 保留原始音节间空格的字符串（如 `"zhong guo"`），仅用于全拼词库向小鹤四码词的运行时确定性派生 |

> **兼容说明**：`pinyinSyllables` 严格置于结构体末尾且附带默认构造空串，确保既有测试中的 `{0, "中", "zhong", "z", 100.0}` 聚合初始化保持 100% 源码兼容。

### 1.2 SQLite 表 `dictionary_entry` 增量

位于 [DictionarySchema.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionarySchema.cpp)：

```sql
CREATE TABLE IF NOT EXISTS dictionary_entry (
  entry_id INTEGER PRIMARY KEY AUTOINCREMENT,
  surface_form TEXT NOT NULL,
  pinyin_full TEXT,
  pinyin_abbrev TEXT,
  frequency_weight REAL NOT NULL DEFAULT 1.0,
  pinyin_syllables TEXT NOT NULL DEFAULT '',
  UNIQUE(surface_form, pinyin_full)
);
```

- 同步提供旧表列补齐守卫：若检测到已打开的库表缺失 `pinyin_syllables` 列，则执行 `ALTER TABLE dictionary_entry ADD COLUMN pinyin_syllables TEXT NOT NULL DEFAULT '';`（生产环境亦因版本哨兵升级而预先重建全库）。

---

## 2. 辅助方案数据文件与内存模型

### 2.1 随包文件清单（`babel/content/dictionaries/`）

| 相对路径 | 规模 / 条目数 | 作用 | 部署与扫描方式 |
| :--- | :--- | :--- | :--- |
| `8105.dict.yaml` | 8,529 条（8,139 字） | 白霜 `1.0.6` 规范简体单字全表 | 部署至 `<AppData>/dictionaries/` 顶层，写入主全拼 SQLite |
| `base.dict.yaml` | ~86,465 条 | 统一权重 Top 10 万中源自白霜基础表的高频词 | 同上 |
| `ext.dict.yaml` | ~13,535 条 | 统一权重 Top 10 万中源自白霜扩展表的高频词 | 同上 |
| `common-english-words.txt` | ~42,595 词 | 高频英文保护词表 | 保持不变，首次缺失时独立部署 |
| `schemes/xiaohe_shapes.tsv` *(新增)* | 8,139 字 | 单字 -> 鹤形 2 码 TSV（`字\t主形[ 容错形]`） | 部署至 `<AppData>/dictionaries/schemes/`，不进主 SQLite |
| `schemes/gwoyeu_radicals_8105.dict.yaml` *(新增)* | 9,474 条 | 白霜 `1.0.6` 国罗+康熙部首零重码单字表 | 同上，仅开启国罗时按需内存加载至 `m_gwoyeuTrie` |
| `schemes/gwoyeu_radicals_top30k.dict.yaml` *(新增)* | 30,000 条 | 白霜 `base+ext` 统一权重 Top 3 万国罗+部首词表 | 同上 |
| `LICENSE-rime-frost.txt` / `NOTICE-rime-frost.txt` | — | GPLv3 及裁剪/多数据来源履约声明 | 覆盖部署至 `<AppData>/dictionaries/` 顶层 |

- **随包版本哨兵**：`DictionaryPaths::kBundledDictionaryVersion = "rime-frost-1.0.6-compact-100k"`。
- `RimeDictLoader::needsBundledDictionarySync()` 校验上述全部核心随包文件（含 `schemes/` 下 3 文件）及 `.bundled-dict-version` 均完整匹配。

### 2.2 内存数据结构（`XiaoheEncoder` & `FastCorrector`）

- **`XiaoheEncoder`**：
  - `loadShapesFromTsv(const std::filesystem::path &path)`：解析 `schemes/xiaohe_shapes.tsv`（每字按空格拆主/容错 2 位鹤形码）。
  - `pinyinToDoublePinyin(const std::string &syllable)`：纯函数输出 2 码小鹤双拼。
  - `buildXiaoheEntries(const std::vector<DictionaryEntry> &baseEntries, std::size_t maxWordCount = 30000)`：
    1. 对 `baseEntries` 中单字条目结合鹤形码表生成 4 码单字条目（容错形权重按 `idx` 微降保序）；
    2. 对非单字词条按 `frequencyWeight` 降序截断前 `maxWordCount`（`30,000`）条，使用 `pinyinSyllables` 生成 4 码词组条目。

---

## 3. 候选与格位状态模型（`CandidateEntry` / `PinyinLatticeCell` / `FastCorrectorOptions`）

### 3.1 `CandidateEntry::Source` 扩展

位于 [PinyinLattice.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.h)：

```cpp
enum class Source {
  ExactEnglish,         ///< 1. 精确英文单词
  ExactGwoyeuChar,      ///< 2. 精确国罗+部首单字
  ExactGwoyeuWord,      ///< 3. 精确国罗+部首词组
  ExactPinyinChar,      ///< 4. 精确全拼单字
  ExactPinyinWord,      ///< 5. 精确全拼词组
  ExactXiaoheChar,      ///< 6. 精确小鹤音形单字
  ExactXiaoheWord,      ///< 7. 精确小鹤音形词组
  PrefixEnglish,        ///< 8. 渐进英文前缀
  PrefixGwoyeuChar,     ///< 9. 渐进国罗+部首单字前缀
  PrefixGwoyeuWord,     ///< 10. 渐进国罗+部首词组前缀
  PrefixPinyinChar,     ///< 11. 渐进全拼单字前缀
  PrefixPinyinWord,     ///< 12. 渐进全拼词组前缀
  PrefixXiaoheChar,     ///< 13. 渐进小鹤音形单字前缀
  PrefixXiaoheWord,     ///< 14. 渐进小鹤音形词组前缀
  Passthrough,          ///< 非字母词元原样透传
};
```

### 3.2 `PinyinLatticeCell` 扩展

| 字段 / 方法 | 类型 | 说明 |
| :--- | :--- | :--- |
| `autoResolvedSurface` *(新增)* | `QString` | 满足“已由后续分隔符封闭 + 非英文 + 无跨方案异字冲突 + 国罗/小鹤零歧义唯一命中”时填入的目标汉字/词条；未满足时为空 |
| `effectiveSurface()` *(新增)* | `const QString &` | 返回生效显示/提示词形：优先 `manualOverride`，其次 `autoResolvedSurface`，否则回退 `originalToken` |

### 3.3 `FastCorrectorOptions` 扩展

位于 [FastCorrector.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.h)，全部新增成员赋予向后兼容默认值以保证既有单测构造零破坏：

| 字段 | 类型 | 默认值 | 说明 |
| :--- | :--- | :--- | :--- |
| `enableEnglishCandidates` | `bool` | `true` | 是否检索高频英文常用词表 |
| `maxPrefixOverreach` | `std::size_t` | `6` | 渐进前缀最大溢出长度 |
| `enablePinyin` *(新增)* | `bool` | `true` | 是否启用全拼检索 |
| `enableXiaohe` *(新增)* | `bool` | `false` | 是否启用小鹤音形检索 |
| `enableGwoyeuRadicals` *(新增)* | `bool` | `false` | 是否启用国罗+康熙部首检索 |
| `autoResolveUnambiguous` *(新增)* | `bool` | `false` | 是否开启分隔符结束后的非英文零歧义自动直出 |

---

## 4. 设置持久化模型（`QSettings`）

存储路径遵循 Qt 跨平台应用配置规范（macOS 为 `~/Library/Preferences/com.babel.Babel.plist` 或对应 AppName Plist）：

| 键名 | 类型 | 默认值 | 状态流转规则 |
| :--- | :--- | :--- | :--- |
| `inputSchemes/pinyinEnabled` | `bool` | `true` | 与小鹤、国罗共享“至少 1 个方案开启”约束 |
| `inputSchemes/xiaoheEnabled` | `bool` | `false` | 首次变为 `true` 且 `autoResolveUserTouched == false` 时联动置 `autoResolveUnambiguous = true` |
| `inputSchemes/gwoyeuEnabled` | `bool` | `false` | 首次变为 `true` 且 `autoResolveUserTouched == false` 时联动置 `autoResolveUnambiguous = true` |
| `inputSchemes/autoResolveUnambiguous` | `bool` | `false` | 控制 `FastCorrectorOptions::autoResolveUnambiguous` |
| `inputSchemes/autoResolveUserTouched` | `bool` | `false` | 用户手动切换“无歧义编码自动转写”开关后设为 `true`，不再被自动联动覆写 |
