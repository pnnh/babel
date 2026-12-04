# 随包词库升级、索引重建与开源署名契约：`017-rime-frost-dictionary-upgrade`

**Branch**: `017-rime-frost-dictionary-upgrade` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/spec.md)

---

## 一、启动随包词库部署与版本同步契约

1. `babel/main.cpp` 的 `deployBundledDictionariesIfNeeded()` 在每次应用启动（工作台模式与 `--daemon` 模式均包含，位于 `SessionController::bootstrapPlatformDefaults()` 之前）调用 `RimeDictLoader::needsBundledDictionarySync(destDir, DictionaryPaths::kBundledDictionaryVersion)`：
   - 若版本标记与 `"rime-frost-1.0.6"` 一致且核心随包文件均存在，直接跳过部署与索引清理（保持冷启动高速读取既有 `dictionary.sqlite3`）。
   - 若版本标记缺失或不一致（含首次安装与老版本升级）：
     1. 覆盖写入 5 个随包文件（`base.dict.yaml`、`ext.dict.yaml`、`8105.dict.yaml`、`LICENSE-rime-frost.txt`、`NOTICE-rime-frost.txt`）；
     2. 删除遗留旧署名文件（`LICENSE-rime-ice.txt`、`NOTICE-rime-ice.txt`）；
     3. 调用 `RimeDictLoader::resetDictionaryIndexDatabase(DictionaryPaths::conventionalDictionaryDbPath())` 清理旧版索引库及 `-wal`/`-shm`；
     4. 当且仅当随包文件部署与旧索引清理未失败时，调用 `RimeDictLoader::writeBundledDictionaryVersion(...)` 写入 `"rime-frost-1.0.6"`（失败时不落盘版本标记，使下次启动可重试）。
2. `SessionController.cpp` 中的 `loadProductionDictionaryEntries()` 复用 `DictionaryPaths::conventionalDictionaryDbPath()`，在 `dictionary.sqlite3` 被清理后自动从 `dictionaries/` 全量重建全新白霜索引（连同用户自行放置的其他 `.dict.yaml`）。

---

## 二、用户数据与自定义资产隔离保护契约

- 升级覆盖与 `resetDictionaryIndexDatabase()` **严禁**删除、清空或覆写：
  - `user_lexicon.sqlite3`（个人一元/二元选词记忆）；
  - `dictionaries/common-english-words.txt`（高频英文词表）；
  - `dictionaries/static-bigrams.tsv`（可选静态二元先验）；
  - 用户自行拷贝进 `dictionaries/` 的任何非随包 `*.dict.yaml` 文件。

---

## 三、GPLv3 开源合规与 `SettingsPanel.qml` 展示契约

1. `babel/CMakeLists.txt` 的 `DICTIONARY_SOURCES` 内嵌 Qt 资源更新为随包 `*.dict.yaml`、`LICENSE-rime-frost.txt`、`NOTICE-rime-frost.txt` 与 `common-english-words.txt`。
2. [SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml) 底部致谢文本更新为：
   `"拼音词库数据来源于 gaboolic/rime-frost（1.0.6，GPLv3，衍生自 iDvel/rime-ice），详见随包 LICENSE-rime-frost.txt / NOTICE-rime-frost.txt"`。

---

## 四、不变边界（Out of Scope）

- 仓库根目录 `dicts/` 下国语罗马字与小鹤音形衍生方案目录及构建脚本保持零改动；
- `PinyinTrie`、`FastCorrector`、`UserLexiconStore`、`StatisticalContextReranker`、`HybridContextReranker`、`slowpath/`、`ipc/` 与 `macos/` 保持零改动。
