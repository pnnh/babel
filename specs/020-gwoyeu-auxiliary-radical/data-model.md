# 数据模型设计：`020-gwoyeu-auxiliary-radical`

**Branch**: `020-gwoyeu-auxiliary-radical` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/spec.md)

---

## 1. 随包国罗音形分离资产模型（`babel/content/dictionaries/schemes/`）

替代旧版 `gwoyeu_radicals_8105.dict.yaml`（9,474 条）与 `gwoyeu_radicals_top30k.dict.yaml`（30,000 条），共部署 3 个资产文件：

| 文件名 | 格式 | 条目规模 | 内容与职责 |
| :--- | :--- | :---: | :--- |
| `schemes/gwoyeu_8105.dict.yaml` | 标准 Rime `.dict.yaml` 三列 TSV | `9,474` 条 | 简体 `8105` 单字与全纯国罗带调音节（`汉字\t纯国罗音码\t权重`），无部首后缀 |
| `schemes/gwoyeu_top100k.dict.yaml` | 标准 Rime `.dict.yaml` 三列 TSV | `100,000` 条 | 从 `dicts/gwoyeu_{base,ext}.dict.yaml` 去重后按白霜 7 亿语料权重取前 10 万高频纯国罗多字词组（`词组\t空格分隔纯国罗音节\t权重`） |
| `schemes/gwoyeu_radicals.tsv` | 纯文本三列 TSV（`#` 注释跳过） | `~9,474` + `*` 兜底 | 音形分离后缀映射：`汉字\t纯国罗音码或*\t康熙部首与末形后缀` |

> 说明：版本哨兵 `DictionaryPaths::kBundledDictionaryVersion` 同步更新为 `"rime-frost-1.0.6-gwoyeu-aux-100k"`；主全拼表（`8105`、`base`、`ext`）、`xiaohe_shapes.tsv`、`common-english-words.txt` 与 SQLite 数据库结构均保持零改动。

---

## 2. 轻量形码辅助映射表（`babel::fastpath::GwoyeuRadicalTable`）

新增纯 C++ 类 [babel/src/fastpath/GwoyeuRadicalTable.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/GwoyeuRadicalTable.h)：

### 2.1 存储与接口成员

| 成员/方法 | 签名/类型 | 说明 |
| :--- | :--- | :--- |
| `m_readingSuffixes` | `std::unordered_map<std::string, std::string>` | 键为 `"<单字UTF-8>\t<纯国罗音节>"`，值为对应精确定位后缀（用于消除同字多音不同消歧码） |
| `m_defaultSuffixes` | `std::unordered_map<std::string, std::string>` | 键为 `"<单字UTF-8>"`，值为基于 `char_kangxi_radical` + `kangxi_214_suffixes` 的默认部首后缀兜底 |
| `parseContent` | `static GwoyeuRadicalTable parseContent(const std::string &content)` | 解析 `gwoyeu_radicals.tsv`（支持单元/单元测试直接构造） |
| `loadFromFile` | `static GwoyeuRadicalTable loadFromFile(const std::filesystem::path &path)` | 从磁盘加载 `schemes/gwoyeu_radicals.tsv`；文件缺失返回空表 |
| `isRadicalStartChar` | `static bool isRadicalStartChar(char lowerAscii)` | 判断字母是否属于 13 个康熙部首起始辅音集合 `{b,c,d,f,j,k,m,p,s,t,v,x,z}` |
| `lookupSuffix` | `std::string lookupSuffix(std::string_view surfaceForm, std::string_view pureCode) const` | 提取 `surfaceForm` 最后 1 个 UTF-8 码点 `lastChar`，按 `pureCode` 尾部最短匹配优先命中 `m_readingSuffixes`，未命中时回退至 `m_defaultSuffixes` |
| `extractLastUtf8Char` | `static std::string_view extractLastUtf8Char(std::string_view utf8)` | 正确切出末尾 1–4 字节完整 UTF-8 汉字 |

---

## 3. 词尾形码过滤状态与枚举语义映射

不新增 `PinyinTrie::TrieNode` 字段或 `CandidateEntry::Source` 枚举破坏外部兼容性，复用现有 `ExactGwoyeuChar` / `ExactGwoyeuWord` / `DpGwoyeuSegment` / `PrefixGwoyeuChar` / `PrefixGwoyeuWord`：

| 匹配状态 | 来源枚举 `CandidateEntry::Source` | `displayText` 展示格式 | 是否可触发分隔符自动直出 |
| :--- | :--- | :--- | :--- |
| **纯音码单字精确命中** | `ExactGwoyeuChar` | 有非空形码展示 `"<音码><全形码> <汉字>"`，原生无形码展示 `"<音码> <汉字>"` | 仅当纯音码在全部开启中文方案下唯一且不撞高频英文 |
| **纯音码词组精确命中** | `ExactGwoyeuWord` | `"<纯音码> <词组>"` | 仅当纯音码在全部开启中文方案下唯一且不撞高频英文 |
| **词尾形码精确命中（`ExactSuffix`）** | `ExactGwoyeuChar` / `ExactGwoyeuWord` | `"<纯音前缀><完整形码> <词形>"` | 允许：当 `ExactSuffix` 严格唯一（且无跨方案/英文冲突）时直出 |
| **词尾形码前缀早停（`PrefixSuffix`）** | `ExactGwoyeuChar` / `ExactGwoyeuWord` | `"<纯音前缀><完整形码> <词形>"` | 允许：当 `ExactSuffix` 为空且 `PrefixSuffix` 收窄至仅剩 1 条互异汉字时早停直出 |
| **未登录纯国罗多字 DP** | `DpGwoyeuSegment` | `"<空格分隔纯音序列> <目标汉字>"` | **禁止**（`020 FR-005`：纯国罗同音多解，仅限 Top 1–3 手动选词） |
| **纯音码渐进前缀联想** | `PrefixGwoyeuChar` / `PrefixGwoyeuWord` | `"<完整纯音码> <目标汉字>"` | 禁止（仍属渐进前缀层，遵守首页 3 槽位配额） |

---

## 4. `DictionaryPaths` 与 `FastCorrector` 接口扩展模型

- [DictionaryPaths.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionaryPaths.h)：
  - `kBundledDictionaryVersion = "rime-frost-1.0.6-gwoyeu-aux-100k"`；
  - `conventionalGwoyeu8105FilePath()` 返回 `conventionalSchemesDirectory() / "gwoyeu_8105.dict.yaml"`；
  - `conventionalGwoyeuWordsFilePath()` 返回 `conventionalSchemesDirectory() / "gwoyeu_top100k.dict.yaml"`；
  - 新增 `conventionalGwoyeuRadicalsFilePath()` 返回 `conventionalSchemesDirectory() / "gwoyeu_radicals.tsv"`。
- [FastCorrector.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.h)：
  - 构造函数与 `setAuxiliarySchemeData()` 末尾新增带默认空值的 `GwoyeuRadicalTable gwoyeuRadicals = {}` 参数，保证全部既有 4/5 参调用方零源码修改无缝兼容。
