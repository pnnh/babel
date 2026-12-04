# Implementation Plan: 统一渐进式前缀候选与纯手动消歧交互

**Branch**: `013-unified-prefix-candidate-ux` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md)

**Input**: Feature specification from `/specs/013-unified-prefix-candidate-ux/spec.md`

## Summary

重构 Babel 快流分词、检索、排序与双前端候选交互：彻底移除反引号 `` ` `` 拼音引导、免空格音节快捷分隔符、多音节连打切分合成、简拼 Trie 索引与 QWERTY 邻近键位编辑距离容错（删除 `KeyboardProximityMap`）；统一由空白和普通标点（含反引号）界定词元，将英文词表与汉语拼音词库合并于同一共享候选列表；执行策略 A（未按 `1–9` 手动选词时一律保留用户原始输入）；在长度 `>= 2` 时启用统一 `maxOverreach = 6` 的渐进前缀补全（长度 `1` 仅精确匹配）与方案 B 六层排序（精确英文 → 精确拼音单字 → 精确拼音词组 → 英文前缀 → 拼音单字前缀 → 拼音词组前缀，含首页跨类配额与顺延）；拼音候选展示 `<完整拼音> <目标汉字>` 并在选词后仅写入纯汉字且立即收起候选；纯字母三类词库零命中时向桌面主窗口工作台与 macOS IMKit 前端同步展示只读中性提醒，保持双端行为 100% 一致。

## Technical Context

**Language/Version**: C++23（`babel_core` 快流检索与会话控制）、QML / Qt 6（主窗口调试工作台）、Swift 6（macOS IMKit 守护客户端）

**Primary Dependencies**: Qt6 (`Core`, `Qml`, `Quick`, `Gui`, `QuickControls2`, `Widgets`, `Network`)、`spdlog`、`unofficial-sqlite3`、`llama.cpp`、macOS AppKit / InputMethodKit

**Storage**: SQLite（现有全拼/词频索引 `dictionary_entry` 无表结构变更）+ 纯文本英文词表（`common-english-words.txt`）+ 内存 Trie 与会话状态

**Testing**: GoogleTest + CTest（保持 `tests/CMakeLists.txt` 的 `PRE_TEST` 枚举与 macOS ad-hoc `codesign` 配置）

**Target Platform**: macOS（桌面工作台 + IMKit 系统输入法双端验证平台；C++ 核心层保持标准 C++/Qt 可移植性）

**Project Type**: 跨平台 C++/Qt6 桌面应用 + macOS IMKit 输入法守护进程

**Performance Goals**: 单次 `FastCorrector::buildLattice()`（含真实几十万条 Rime 词库 + 英文常用词表及 `>= 2` 字符 6 层溢出前缀检索）保持端到端延迟 `<15ms`

**Constraints**: 严格保持现有本地模型推理、学习提示、历史记录与剪贴板功能零退化；`KEY_DOWN` / `POLL_PREVIEW` IPC 协议向后兼容扩展（新增 `candidateHint` 字段，不破坏既有字段语义）

**Scale/Scope**: 删除 2 个过时源代码文件（`KeyboardProximityMap.{h,cpp}`）；修改核心引擎/会话/IPC 6 组文件（`PinyinTrie`、`EnglishWordList`、`PinyinLattice`、`FastCorrector`、`SessionController`、`IpcMessage`）、2 端界面层（`Main.qml` 与 macOS Swift 客户端 3 文件）及 7 个对应 C++ 测试套件

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 [.specify/memory/constitution.md](file:///Users/Larry/Projects/pnnh/babel/.specify/memory/constitution.md) 原则 I–VI 与《判定程序》(a)–(e) 逐项校验（Phase 0 调研与 Phase 1 契约/数据模型设计后复核）：

1. **原则 I（显式需求是唯一授权范围）**：移除反引号引导/连打/简拼/邻近容错/免空格分隔符、策略 A 默认原样、方案 B 六层排序、触发长度 `>= 2`、最大溢出 `6`、拼音 `<完整拼音> <汉字>` 展示与纯目标上屏、零命中中性提醒以及双端一致交互，全部直接追溯至用户明确指令与 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md) `FR-001`–`FR-011`。✅
2. **原则 II（未决策不得默认）**：对工程设计与细化边界逐条执行《判定程序》(a)–(e)：
   - 外部可观察交互（策略 A、方案 B、触发阈值 2、溢出 6、中性提示语义、选词仅写目标字）均已在规格确认阶段由用户亲自决定 → **(a) 否**；
   - IPC 与 QML 接口仅做向后兼容增量字段（`candidateHint` / `candidateHintText`），并按授权移除已废弃的反引号引导契约 → **(b) 否**；
   - 无隐私、权限、凭据或数据安全风险，反而移除启发式纠偏与无声自动替换 → **(c) 否**；
   - 不引入任何新的第三方库或构建依赖，反而删除过时 `KeyboardProximityMap` → **(d) 否**；
   - 6 层溢出通过 `PinyinTrie` 限深采集与 `EnglishWordList` 限深子树实现，不改变既有 `<15ms` 真实词库性能目标 → **(e) 否**。
   - **内部默认细节单行记录**（依据原则 IV）：首页 9 槽位中精确层全量优先，剩余槽位按 3:3:3 基础配额并按英文→拼音单字→拼音词组顺序让渡补满首页；UTF-8 码点 `== 1` 判断单字、`>= 2` 判断词组；零命中中性提醒固定文案 `"词表暂无匹配项，可继续输入或按空格拆分"`；在修改 [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) 时顺带清理第 139 行 `012` 遗留的无效 `&& !floatingWindow.visible` 条件。✅
3. **原则 III（推荐不是批准）**：所有推荐方案（策略 A、方案 B、触发长度 `>= 2`、`maxOverreach = 6`、中性提醒文案要求）均经过用户显式回复批准，未擅自采用未批准变更。✅
4. **原则 IV（内部细节低摩擦）**：`FastCorrector::queryImePinyin()` 已审计为在业务代码零调用、`m_abbrevRoot` 与 `m_entriesByPinyinLength` 仅为已删机制的内部索引结构，清理记录见 [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/research.md)，无需打断用户。✅
5. **原则 V（最小必要修改）**：保留词库 SQLite schema（`DictionarySchema` 无需重建数据库表，忽略 `pinyinAbbrev` 读取消费即可）、`LlmEngine`、`ModelCatalog`、`UnixDomainSocketServer` 传输框架与 `SettingsPanel.qml` 原状，仅改动与统一候选检索/展示/契约强相关的目标模块。✅
6. **原则 VI（预授权质量基线）**：计划明确列出同步更新 5 个 fastpath 测试文件、1 个 session 测试文件与 1 个 ipc 测试文件，去除已删符号（如 `enableProximityFallback`、`isPinyinGuided`、`queryByAbbrev`、`queryImePinyin`）的旧断言并新增对 `SC-001`–`SC-005` 的全量覆盖，保证 `cmake --build` 与全量 `ctest` 100% 通过。✅

**门禁结论**：PASS（无违例，无 `[NEEDS CLARIFICATION]`）。

## Project Structure

### Documentation (this feature)

```text
specs/013-unified-prefix-candidate-ux/
├── spec.md                                              # 需求规格（已完成）
├── checklists/
│   └── requirements.md                                  # 规格质量检查单（已完成）
├── plan.md                                              # 本文件（/speckit-plan 产出）
├── research.md                                          # Phase 0 技术调研与架构决策
├── data-model.md                                        # Phase 1 实体结构、不变式与状态迁移
├── quickstart.md                                        # Phase 1 构建与端到端验证指南
└── contracts/
    └── unified-candidate-and-ipc-contract.md            # Phase 1 检索排序、QML 及 IPC 协议契约
```

### Source Code (repository root)

```text
babel/
├── content/
│   ├── Main.qml                                         # [修改] 更新输入提示语、绑定 candidateHintText 中性提醒，清理遗留 !floatingWindow.visible 引用
│   └── SettingsPanel.qml                                # [不变]
└── src/
    ├── fastpath/
    │   ├── KeyboardProximityMap.h                       # [删除] 彻底移除邻近键位容错权重表
    │   ├── KeyboardProximityMap.cpp                     # [删除]
    │   ├── PinyinTrie.h                                 # [修改] TrieMatch 新增 matchedPinyin；kDefaultPrefixOverreach=6；移除 m_abbrevRoot/query*Abbrev
    │   ├── PinyinTrie.cpp                               # [修改] build/collectCandidates 记录 matchedPinyin 并跳过简拼树构建
    │   ├── EnglishWordList.h                            # [修改] queryByPrefix 支持 maxOverreach=6 限制
    │   ├── EnglishWordList.cpp                          # [修改] 限深子树遍历确保词长不超过 input+maxOverreach
    │   ├── PinyinLattice.h                              # [修改] 更新 CandidateEntry::Source（方案 B 6层+Passthrough）、新增 displayText；Cell 移除 isPinyinGuided、新增 isZeroHitAlphabetic
    │   ├── PinyinLattice.cpp                            # [修改] toDisplayText()/toAnnotatedPromptText() 统一执行策略 A（仅 manualOverride 替换）
    │   ├── FastCorrector.h                              # [修改] 移除 enableProximityFallback/queryImePinyin/editDistanceFallback；新增 maxPrefixOverreach=6
    │   └── FastCorrector.cpp                            # [修改] 移除 `` ` `` 引导/音节切分/连打合成/编辑距离；实现统一检索、minLen>=2、maxOverreach=6、方案 B 排序、首页配额与零命中标记
    ├── session/
    │   ├── SessionController.h                          # [修改] 新增 candidateHintText 属性
    │   └── SessionController.cpp                        # [修改] displayText 输出、selectCandidate 写 surfaceForm 后收起候选、支持零命中提示与 Esc 收起、IMKit 入口移除 `` ` ``
    ├── ipc/
    │   ├── IpcMessage.h                                 # [修改] KeyDownResponsePayload 新增 candidateHint
    │   ├── IpcMessage.cpp                               # [修改] JSON 序列化写入 candidateHint
    │   └── UnixDomainSocketServer.cpp                   # [不变/透传] 既有 handleKeyDown()/pollPreview() 自动携带完整 KeyDownResponsePayload
    ├── inject/                                          # [不变]
    ├── slowpath/                                        # [不变]
    └── logging/                                         # [不变]

macos/BabelInputMethod/
├── IpcClient.swift                                      # [修改] KeyDownResult 解析并暴露 candidateHint
├── BabelInputController.swift                           # [修改] 面板更新透传 candidateHint，非空时保持显示面板
└── CandidatePanel.swift                                 # [修改] 支持展示中性零命中提醒文案（无编号高亮）

tests/
├── fastpath/
│   ├── PinyinTrieTest.cpp                               # [修改] 移除 Abbrev 用例，新增 matchedPinyin 与 maxOverreach=6 校验
│   ├── EnglishWordListTest.cpp                          # [修改] 新增 maxOverreach=6 裁剪边界测试
│   ├── PinyinLatticeTest.cpp                            # [修改] 更新为策略 A 渲染与新 Source/isZeroHitAlphabetic 校验
│   ├── FastCorrectorTest.cpp                            # [修改] 覆盖移除 `` ` ``/连打/容错、策略 A、方案 B、首页配额、displayText 与零命中标记
│   └── FastCorrectorRealDictionaryPerformanceTest.cpp   # [修改] 适配无 `` ` `` 与 6 字母溢出前缀下的真实词库 <15ms 性能回归
├── session/
│   └── SessionControllerTest.cpp                        # [修改] 覆盖 candidateHintText、选词写入纯文本后自动收起、两段 Esc 及 IMKit 按键链路
└── ipc/
    └── IpcProtocolTest.cpp                              # [修改] 校验 candidateHint JSON 序列化与端到端统一候选响应（移除已删 queryImePinyin 测试）
```

**Structure Decision**: 在 `babel/src/fastpath/`、`babel/src/session/`、`babel/src/ipc/`、`babel/content/`、`macos/BabelInputMethod/` 与 `tests/` 既有分层目录下就地收敛实现并仅删除废弃的 `KeyboardProximityMap.{h,cpp}`，保持模块边界与构建系统自动扫描（`CONFIGURE_DEPENDS`）完全一致。

## Complexity Tracking

> 无宪法门禁违例，无需额外复杂度豁免论证。
