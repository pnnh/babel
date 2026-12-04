# Implementation Plan: 国语罗马字音形分离按需形码辅助与词库合理扩充

**Branch**: `020-gwoyeu-auxiliary-radical` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/spec.md)  
**Input**: Feature specification from `/specs/020-gwoyeu-auxiliary-radical/spec.md`

## Summary

将随包国语罗马字体系从旧版“每字强制拼接康熙部首（8105 + Top 3 万词，加权码长 `12.52` 键）”升级为**音形分离 + 词尾按需形码辅助 + Top 10 万词扩充**：
1. **词库资产重导出**：[export_bundled_dicts.py](file:///Users/Larry/Projects/pnnh/babel/dicts/scripts/export_bundled_dicts.py) 保留全拼 Top 10 万与小鹤 8105 形码不变，将随包 `schemes/` 下的国罗资产替换为纯国罗 `gwoyeu_8105.dict.yaml`（9,474 条）、纯国罗 `gwoyeu_top100k.dict.yaml`（100,000 条）与音形辅助映射 `gwoyeu_radicals.tsv`（覆盖精确读音与 `*` 单字默认部首兜底），升级哨兵 `kBundledDictionaryVersion` 并同步清理老版本旧两文件。
2. **零 Trie 膨胀运行时架构**：`PinyinTrie`（`m_gwoyeuTrie`）仅索引纯国罗音码；新建纯 C++ `GwoyeuRadicalTable` 在内存中按 `O(1)`/`O(k)` 维护 `(末字, 纯国罗读音) -> 形码后缀`；当输入词元未精确命中纯音码且尾部 `1–4` 位以 13 个正交部首辅音之一开头时，[FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp) 执行按需词尾形码过滤（`ExactSuffix` 优先于 `PrefixSuffix`），支持唯一 `ExactSuffix` 与唯一早停 `PrefixSuffix` 触发分隔符自动直出；未登录纯国罗长串走 `DpGwoyeuSegment`（手动选词、绝不直出），并与全拼双开时遵守保守跨方案阻断（`Q2 = A`）。

## Technical Context

**Language/Version**: C++20、Python 3（仅离线词库导出脚本 `export_bundled_dicts.py` 扩展）、CMake 3.21+（零新增第三方 C++ 或 Python 库）  
**Primary Dependencies**: 仅 C++ 标准库 + 既有 `babel_core` / Qt6Core（`GwoyeuRadicalTable` 为纯 C++ 无 Qt 依赖）  
**Storage**: 随包静态文件替换（`schemes/gwoyeu_8105.dict.yaml`、`schemes/gwoyeu_top100k.dict.yaml`、`schemes/gwoyeu_radicals.tsv`）；版本号哨兵升级为 `"rime-frost-1.0.6-gwoyeu-aux-100k"` 自动触发本地旧资产替换与 `dictionary.sqlite3` 刷新，`user_lexicon.sqlite3` 零改动  
**Testing**: GoogleTest / CTest（新增 `GwoyeuRadicalTableTest`；按已审计范围更新 `RimeDictLoaderTest`、`FastCorrectorTest`、`FastCorrectorRealDictionaryPerformanceTest`；保持全量 130+ 用例 100% PASS）  
**Target Platform**: macOS 与既有 CMake 跨平台构建目标  
**Project Type**: 桌面端混合输入法（聚焦 `dicts/scripts/`、`babel/content/dictionaries/schemes/`、`babel/src/fastpath/`、`SessionController` 资源接入与 `SettingsPanel.qml` 方案标题更新）  
**Performance Goals**: 真实 10 万纯国罗词库 + 词尾按需形码过滤单次构网 `< 2 ms`；未登录纯国罗多字 DP `< 8 ms`；超长异常串 `< 2 ms` 安全退回  
**Constraints**:
- 严格采用 `Q1 = A`（Top 10 万纯国罗词）与 `Q2 = A`（全拼双开保守阻断全阴平异字直出）；
- 词中禁止插拔形码；未登录纯国罗 DP 切分不触发自动直出；
- 高频英文（含纯国罗碰撞的 ~152 个单字码与 ~60 个词组码）保持第 1 优先级且绝不误直出；
- 保持全拼（Top 10 万 + DP）、小鹤音形（Top 3 万 4 码）、两类上下文重排器与慢流模型行为 100% 不受破坏。  
**Scale/Scope**: 新增 1 对纯 C++ 文件（`GwoyeuRadicalTable.{h,cpp}`）+ 1 个单元测试（`GwoyeuRadicalTableTest.cpp`），扩展 `export_bundled_dicts.py`、`DictionaryPaths`、`RimeDictLoader`、`FastCorrector`、`SessionController`、`main.cpp`、`CMakeLists.txt`、`SettingsPanel.qml:265`、`NOTICE-rime-frost.txt` 及对应测试；利用 `babel/src/CMakeLists.txt` 与 `tests/CMakeLists.txt` 的 `GLOB_RECURSE CONFIGURE_DEPENDS` 自动发现新源码。

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

### 原则 I–VI 与判定程序核查

| 条款 | 核查结论 | 说明 |
| :--- | :--- | :--- |
| **I. 显式需求是唯一授权范围** | 通过 | 严格实现用户显式批准的 `020` 音形分离、按需词尾形码辅助、`Q1=A` Top 10 万扩词与 `Q2=A` 全拼双开保守阻断；不引入词中插码、不新增设置开关、不改慢流或重排器。 |
| **II. 未决策不得默认** | 通过 | 外部决策 `Q1`（Top 10 万词）与 `Q2`（保守跨方案阻断）均由用户在 `Session 2026-12-04` 选定 `1A`、`2A` 并回写至 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/spec.md)，`checklists/requirements.md` 达到 `16/16 PASS`。 |
| **III. 推荐不是批准** | 通过 | 全部外显策略均锚定用户所选 `1A`、`2A`，未采纳未批准备选 `B`。 |
| **IV. 内部细节低摩擦** | 通过 | `GwoyeuRadicalTable` 数据结构与 `isRadicalStartChar` 查找、`kMaxRadicalSuffixLen = 4`、`ExactSuffix > PrefixSuffix` 内部优先级、版本号 `"rime-frost-1.0.6-gwoyeu-aux-100k"` 及单字展示附加全后缀提示经判定程序 (a)–(e) 核查属内部实现/既有模式延续，单行记录于下文。 |
| **V. 最小必要修改与实施边界** | 通过 | 仅修改完成 `020` 所必需的导出脚本、随包 `schemes/` 资产、`DictionaryPaths`/`RimeDictLoader`/`FastCorrector`/`SessionController`/`main.cpp`/`CMakeLists.txt`/`SettingsPanel.qml:265` 文案与审计后对应的 4 个测试文件，不改动 `dicts/gwoyeu_*.dict.yaml` 源表、全拼/小鹤静表、`slowpath/`、`ipc/` 或重排器。 |
| **VI. 预授权质量基线** | 通过 | 为 `GwoyeuRadicalTable` 补充畸形 TSV 行/UTF-8 边界校验与单元测试，并在真实 10 万词库性能测试补齐量化门禁验收。 |

**Post-Design Re-Check（Phase 1 完成后复核）**：[data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/data-model.md) 与 [contracts/gwoyeu-auxiliary-radical-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/contracts/gwoyeu-auxiliary-radical-contract.md) 已确认 `FastCorrector` 末尾默认参数向后兼容、`UnspacedDpSegmenter` 直接复用且不破坏 `IpcProtocolTest` 或 `Statistical/HybridContextReranker`。

## Project Structure

### Documentation (this feature)

```text
specs/020-gwoyeu-auxiliary-radical/
├── plan.md                                      # 本文件（/speckit-plan 产出）
├── research.md                                  # Phase 0 量化实测、正交证明与测试审计
├── data-model.md                                # Phase 1 音形分离资产格式与类模型
├── quickstart.md                                # Phase 1 导出、编译与验收手册
├── contracts/
│   └── gwoyeu-auxiliary-radical-contract.md     # Phase 1 形码查表、词尾过滤与双开阻断契约
├── checklists/
│   └── requirements.md                          # 16/16 规格检查清单
└── spec.md                                      # 需求规格说明书（Clarified）
```

### Source Code & Bundled Assets (repository root)

```text
dicts/scripts/
└── export_bundled_dicts.py                      # [修改] 默认 --gr-top-words 100000；导出纯国罗 8105/Top10万 + gwoyeu_radicals.tsv

babel/content/
├── SettingsPanel.qml                            # [修改] L265 方案名称更新为“国语罗马字 + 形码辅助（8105单字 + Top 10万词）”
└── dictionaries/
    ├── NOTICE-rime-frost.txt                    # [修改] 同步 schemes/ 新 3 文件与条目数说明
    └── schemes/
        ├── xiaohe_shapes.tsv                    # [保留] 不改动
        ├── gwoyeu_8105.dict.yaml                # [新增] 替代旧 gwoyeu_radicals_8105.dict.yaml
        ├── gwoyeu_top100k.dict.yaml             # [新增] 替代旧 gwoyeu_radicals_top30k.dict.yaml（Top 10 万纯国罗）
        └── gwoyeu_radicals.tsv                  # [新增] 音形分离辅助后缀表（精确读音 + '*' 默认部首兜底）

babel/CMakeLists.txt                             # [修改] 嵌入 resources 清单更新为新 3 个 schemes 文件
babel/main.cpp                                   # [修改] kBundledFiles 同步新 3 文件并删除旧版遗留 gwoyeu_radicals_* 两文件

babel/src/fastpath/
├── DictionaryPaths.h/.cpp                       # [修改] 升级 kBundledDictionaryVersion；更新/新增 3 个国罗资产路径
├── RimeDictLoader.cpp                           # [修改] needsBundledDictionarySync() 更新必需文件名清单
├── GwoyeuRadicalTable.h/.cpp                    # [新增] 纯 C++ 音形分离查表与末字读音/部首兜底引擎
├── FastCorrector.h/.cpp                         # [修改] 接入 GwoyeuRadicalTable、词尾 1-4 位形码过滤及 DpGwoyeuSegment 禁直出调整

babel/src/session/
└── SessionController.h/.cpp                     # [修改] 新增 m_gwoyeuRadicals 成员，按需加载 gwoyeu_radicals.tsv 并传入 FastCorrector

tests/fastpath/
├── GwoyeuRadicalTableTest.cpp                   # [新增] 音形表解析、多音字同字异形、UTF-8 末字切分与兜底单测
├── RimeDictLoaderTest.cpp                       # [修改] 同步校验新 3 文件名清单与版本同步检测
├── FastCorrectorTest.cpp                        # [修改] 适配 020 纯国罗词尾形码过滤、早停直出、退格还原、DP 仅手选及双开 Q2=A
└── FastCorrectorRealDictionaryPerformanceTest.cpp  # [修改] 校验 Top 10万国罗真实库加权码长 <9、原生唯一 >=93%、形码消歧 <2ms
```

**Structure Decision**: 延续既有 `XiaoheEncoder` 模式，新增独立纯 C++ 辅助表类 `GwoyeuRadicalTable.{h,cpp}` 与 `SessionController` 按需加载机制，保持 `PinyinTrie` 零结构扩张、零多余内存副本，并依托 `GLOB_RECURSE` 自动纳管新源码。

## Design Decisions & Internal Details

以下内部细节经宪章《判定程序》(a)–(e) 核查均为“否”（不改变既定用户交互语义或沿用仓库 `018` 同类模式）：

- **正交切分门禁**：词尾过滤严格限定 `suffixLen` ∈ `[1, 4]` 且 `isRadicalStartChar(typedSuffix[0])`（13 个永不作纯国罗音节尾字母的部首辅音），保证零误拆与 `O(4)` 时间上限。
- **短全后缀与早停唯一规则**：存在 `艾(c)` vs `爱(clt)` 等前缀包含关系时，`ExactSuffix` 唯一即允许直出，避免短全后缀单字失去唯一直出路径；仅在 `ExactSuffix` 为空且 `PrefixSuffix` 收窄到 1 条时早停直出。
- **原生唯一字兜底查找**：`gwoyeu_radicals.tsv` 借助现有 `dicts/gwoyeu_radicals/data/{char_kangxi_radical,kangxi_214_suffixes}.tsv` 补充 `*` 默认部首，保障 200 个单字原生唯一字（与轻声词末字）位于多字重码词尾时仍能用末字部首过滤。
- **版本号更新规范**：沿用 [DictionaryPaths.h:32](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionaryPaths.h#L32) 机制将哨兵更新为 `"rime-frost-1.0.6-gwoyeu-aux-100k"`，确保所有已有客户端无缝触发资源替换与旧版文件清理。

## Verification Plan

1. **导出新资产**：运行 `python3 dicts/scripts/export_bundled_dicts.py --gr-top-words 100000`，确认输出 `schemes/gwoyeu_8105.dict.yaml`（9,474 条）、`schemes/gwoyeu_top100k.dict.yaml`（100,000 条）与 `schemes/gwoyeu_radicals.tsv`（无空部首兜底漏洞），旧版 `gwoyeu_radicals_{8105,top30k}.dict.yaml` 已从 `babel/content/dictionaries/schemes/` 移除。
2. **重配与构建**：运行 `rm -f build/macos/babel/Debug/Babel.app/Contents/MacOS/latest.log && cmake build/macos && cmake --build build/macos --parallel 8`。
3. **全量与专项 CTest**：运行 `ctest --test-dir build/macos -C Debug --output-on-failure`（100% PASS）与 `-R 'GwoyeuRadicalTableTest|RimeDictLoaderTest|FastCorrectorTest|FastCorrectorRealDictionaryPerformanceTest|SessionControllerTest|IpcProtocolTest' -V`，对照 [quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/quickstart.md) 核查 `SC-001`–`SC-005`。
4. **不变边界核查**：确认 `git diff --stat dicts/gwoyeu_8105.dict.yaml dicts/gwoyeu_base.dict.yaml dicts/gwoyeu_ext.dict.yaml babel/content/dictionaries/8105.dict.yaml babel/content/dictionaries/base.dict.yaml babel/content/dictionaries/ext.dict.yaml babel/content/dictionaries/schemes/xiaohe_shapes.tsv babel/src/slowpath/ babel/src/ipc/` 均为空。

## Complexity Tracking

*(无宪章门禁豁免或架构违例，无需额外复杂度登记。)*
