# 数据模型与词库资产清单：`017-rime-frost-dictionary-upgrade`

**Branch**: `017-rime-frost-dictionary-upgrade` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/spec.md)

---

## 1. 随包分发词库资产清单（`babel/content/dictionaries/`）

| 文件名 | 操作 | 规模 / 说明 |
|--------|------|-------------|
| `8105.dict.yaml` | **替换** | 白霜 1.0.6 通用规范汉字表（`8,529` 映射，`8,139` 单字，`~97 KB`） |
| `base.dict.yaml` | **替换** | 白霜 1.0.6 基础词库（`365,756` 映射，`364,988` 词条，`~9.48 MB`） |
| `ext.dict.yaml` | **替换** | 白霜 1.0.6 扩展词库（`235,580` 映射，`234,864` 词条，`~7.35 MB`，真实语料词频） |
| `LICENSE-rime-frost.txt` | **新增** | GNU General Public License v3.0 完整许可证文本（拷贝自白霜 1.0.6 `LICENSE`） |
| `NOTICE-rime-frost.txt` | **新增** | 白霜 1.0.6 来源与衍生声明（注明 `gaboolic/rime-frost 1.0.6` GPL-3.0 与上游 `iDvel/rime-ice` 致谢） |
| `LICENSE-rime-ice.txt` | **删除** | 原雾凇旧许可文件（已由 `LICENSE-rime-frost.txt` 替代） |
| `NOTICE-rime-ice.txt` | **删除** | 原雾凇旧声明文件（已由 `NOTICE-rime-frost.txt` 替代） |
| `common-english-words.txt` | **不变** | 高频英文常用词表保持原样 |

---

## 2. `DictionaryPaths` 与版本同步路径约定

| 符号 | 类型 | 值 / 返回路径 |
|------|------|---------------|
| `kBundledDictionaryVersion` | `static constexpr const char *` | `"rime-frost-1.0.6"` |
| `conventionalDictionaryDbPath()` | `std::filesystem::path` | `conventionalDictionaryDirectory().parent_path() / "dictionary.sqlite3"` |
| `conventionalDictionaryVersionFilePath()` | `std::filesystem::path` | `conventionalDictionaryDirectory() / ".bundled-dict-version"` |

---

## 3. `RimeDictLoader` 版本检测与索引清理接口

| 静态方法 | 签名 / 语义 |
|----------|-------------|
| `needsBundledDictionarySync` | `(dictDir, expectedVersion) -> bool`：当版本文件缺失、不可读或裁剪后内容与 `expectedVersion` 不一致时返回 `true`（或目录本身尚无 `.dict.yaml`） |
| `writeBundledDictionaryVersion` | `(versionFilePath, version) -> bool`：创建父目录并原子/覆写当前随包版本号文本 |
| `resetDictionaryIndexDatabase` | `(dbPath) -> bool`：删除 `dbPath` 及其 `-wal`、`-shm` 伴生文件（不存在时视作成功），用 `std::error_code` 安全吞掉异常不崩溃 |

---

## 4. 数据隔离与保护不变式

升级覆盖与索引重建期间 MUST 严格保留（不得删除、清空或覆写）：
1. `DictionaryPaths::conventionalUserLexiconDbPath()`（`user_lexicon.sqlite3` 及 `-wal`/`-shm`）；
2. `DictionaryPaths::conventionalStaticBigramsFilePath()`（`dictionaries/static-bigrams.tsv`）；
3. `DictionaryPaths::conventionalCommonEnglishWordsFilePath()`（`dictionaries/common-english-words.txt`）；
4. 用户自行放置在 `dictionaries/` 目录下的任何其他自定义 `*.dict.yaml` 文件。
