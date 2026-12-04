# 技术调研与架构决策：`017-rime-frost-dictionary-upgrade`

**Branch**: `017-rime-frost-dictionary-upgrade` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/spec.md)

---

## 1. 数据源选型：直接整体切换至白霜拼音 `rime-frost 1.0.6` 核心三表

- **Decision**: 将 `babel/content/dictionaries/` 中的 `8105.dict.yaml`、`base.dict.yaml`、`ext.dict.yaml` 直接原样替换为 `temp/rime-frost-1.0.6/cn_dicts/` 下的对应三文件，不与旧版 `rime-ice` 执行合并，不纳入墨奇辅助码文件、10 万级大字表（`41448` / `GB18030-2022`）、`cn_dicts_cell` 或 `tencent.dict.yaml`。
- **Rationale**（已通过脚本量化实测验证）:
  1. **墨奇与白霜同源同构**：将 `temp/rime-shuangpin-fuzhuma-1.0.9/cn_dicts/{base,ext}.dict.yaml` 剥离 `;` 后辅助码后，与 `rime-frost 1.0.6` 的 `(词条, 拼音)` 及权重差异均为 **`0`**；而白霜原生使用标准全拼三列 TSV 格式，直接被 [RimeDictLoader.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/RimeDictLoader.cpp#L51-L60) 原生解析。
  2. **减噪提纯与真实语料权重**：多字词总量由现行 `880,225`（`27.2 MB`）精简至 `599,846`（`16.8 MB`，条目 `-31.8%`、体积 `-38.2%`）；与白霜交集达 `563,483`（覆盖白霜 `93.9%`），旧版独占的 `316,742` 词大量为高权断片/网页垃圾词（`在这里的 505573`、`的是 502222`、`收藏本页 500318`、`软件类别 500305`）及冷僻生造词；白霜 `ext.dict.yaml` 由全员固定常数 `100` 恢复为 `1–220,490` 真实语料权重，`8105.dict.yaml` 严格保持 `8,139` 个规范简体字。
  3. **量纲冲突禁止混合**：旧版雾凇 `base` 权重最高 `19,260,817`（中位数 `550`），而白霜 `base` 最高 `662,839`（中位数 `34`），直接合并会导致旧废词以 16–30 倍权重碾压白霜高频词。
- **Alternatives Considered**:
  - *以 Python 脚本取两家并集或差集增量修补*：引发词频量纲不可比与废词回流问题，且破坏随包原文件自证的 GPLv3 纯净性；被否决。
  - *同时引入 `cn_dicts_cell/`（131.5 万词）或 `tencent.dict.yaml`（34.2 万 0 权重词）*：将使 Trie 膨胀至 200 万+，拖慢部署与候选查询；违背用户选项 (2)=A 且无益于输入信噪比，被排除。

---

## 2. 零权重条目兼容性核实

- **Decision**: 无需修改 `PinyinTrie`、`FastCorrector`、`StatisticalContextReranker` 与 `HybridContextReranker` 的核心权重算法代码，`rime-frost` 中 `2,884` 条权重为 `0` 的合法词条（`8105: 642`、`base: 1,167`、`ext: 1,075`）已受全链路天然安全保护。
- **Rationale**（已在源码逐一核实）:
  1. [PinyinTrie.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinTrie.cpp#L98-L106)：空节点子树权重哨兵为 `-1.0`，`0.0 >= 0.0` 仍高于空节点，不会阻断精确/前缀遍历；
  2. [FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp#L193-L202)：归一化时当 `sum <= 0.0` 兜底置 `sum = 1.0`，杜绝除零 `NaN`；
  3. `StatisticalContextReranker.cpp` 与 `HybridContextReranker.cpp`：重算 `normalizedWeight` 前对 `rawWeight` 执行 `std::max(1e-6, entry.rawWeight)`。
- **Alternatives Considered**: 强行在加载期过滤 `weight == 0` 词条——可能误删 `8105` 中的合法少见规范单字或白霜兜底词，且无必要；保留原文最安全。

---

## 3. 随包词库版本标记与旧 `dictionary.sqlite3` 干净重建机制

- **Decision**: 在 `DictionaryPaths` 增加版本常量 `kBundledDictionaryVersion = "rime-frost-1.0.6"`、索引库路径 `conventionalDictionaryDbPath()` 与版本标记文件路径 `conventionalDictionaryVersionFilePath()`（`<AppData>/dictionaries/.bundled-dict-version`）；在 `RimeDictLoader` 增加纯 C++ 版本比对、写入及索引重建辅助函数（`needsBundledDictionarySync`、`resetDictionaryIndexDatabase`、`writeBundledDictionaryVersion`），并在 `babel/main.cpp` `deployBundledDictionariesIfNeeded()` 统一调度。
- **Rationale**:
  1. 既有 `babel/main.cpp:29-51` 只要目录内已有任意 `.dict.yaml` 即直接跳过复制，且 [SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp#L55-L63) 使用 `INSERT OR IGNORE`，导致升级后老环境永远残留旧版雾凇 88 万词条；
  2. 通过 `.bundled-dict-version` 比对：首次启动或版本号不一致时，覆盖 5 个随包资产（`8105.dict.yaml`、`base.dict.yaml`、`ext.dict.yaml`、`LICENSE-rime-frost.txt`、`NOTICE-rime-frost.txt`），清理旧署名文件（`LICENSE-rime-ice.txt`、`NOTICE-rime-ice.txt`），删除旧 `dictionary.sqlite3`（及 `-wal`/`-shm` 伴生文件）后写回新版本标记，让随后的 `loadProductionDictionaryEntries()` 从纯净白霜源文件一次重建全新索引；
  3. 用户个人记忆 `user_lexicon.sqlite3`、高频英文词表 `common-english-words.txt`、可选 `static-bigrams.tsv` 及用户额外自放 `.dict.yaml` 均不受任何触碰，实现无缝无损升级。
- **Alternatives Considered**:
  - *仅手动在命令行删本机库而不写代码检测*：无法覆盖后续其他开发机/测试环境或二次迭代升级，不满足 `FR-003` 与 `SC-003` 可测试性；采用代码内确定性版本标记方案既简单又可单测验证。

---

## 4. GPL-3.0 开源合规与衍生码表边界隔离

- **Decision**: 原样拷贝 `temp/rime-frost-1.0.6/LICENSE` 至 `babel/content/dictionaries/LICENSE-rime-frost.txt`，编写 `NOTICE-rime-frost.txt`（详述 `gaboolic/rime-frost` 1.0.6 GPLv3 来源及 `iDvel/rime-ice` 衍生历史），删除旧 `LICENSE-rime-ice.txt` / `NOTICE-rime-ice.txt`，更新 `babel/CMakeLists.txt` Qt 资源清单与 `babel/content/SettingsPanel.qml` 底部致谢文本；同时确保 `dicts/`（国语罗马字、小鹤音形）零改动。
- **Rationale**: 与 [NOTICE-rime-ice.txt](file:///Users/Larry/Projects/pnnh/babel/babel/content/dictionaries/NOTICE-rime-ice.txt) 确立的 GPLv3 copyleft 随包分发履约方式完全一致，不新增依赖、不侵扰无关衍生方案。
