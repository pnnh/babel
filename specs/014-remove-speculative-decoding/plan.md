# Implementation Plan: 移除实验性投机解码加速、草稿模型与禁用字符黑名单机制

**Branch**: `014-remove-speculative-decoding` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/spec.md)

**Input**: Feature specification from `/specs/014-remove-speculative-decoding/spec.md`

## Summary

彻底移除早期实验性“投机解码加速”机制、草稿模型管理与推荐、设置界面实验开关，以及因 `013` 移除 `⟦...⟧` 标注而不再使用的 `ForbiddenTokenMask`（全词表禁用字符黑名单扫描）：将 `LlmEngine` 收窄为纯单参数构造函数与单一目标模型上下文，单模型自回归采样回归原生轻量级 `llama_sampler_chain`；从 `ModelCatalog` 剥离草稿模型枚举与搭配表，完整保留低/中/高配主模型识别与防抖时长映射；从 `SessionController` 与 `SettingsPanel.qml` 清理草稿推荐、开关与提示绑定；并同步清理慢流及会话测试中的过时投机解码与 `⟦...⟧` 禁用过滤用例。快流引擎、`ipc` 协议与 macOS IMKit 前端零改动。

## Technical Context

**Language/Version**: C++23（`babel_core` 慢流引擎与会话控制）、QML / Qt 6（`SettingsPanel.qml`）

**Primary Dependencies**: Qt6 (`Core`, `Qml`, `Quick`, `Gui`, `QuickControls2`, `Widgets`, `Network`)、`spdlog`、`unofficial-sqlite3`、`llama.cpp`（移除草稿上下文和双词表黑名单后运行时资源占用大幅下降）

**Storage**: 进程内存状态（`ActiveModelRuntimeState`、单模型 `llama_model*` / `llama_context*`），目录枚举兼容既有 `*.gguf` 扫描

**Testing**: GoogleTest + CTest（保持 `tests/CMakeLists.txt` 的 `PRE_TEST` 发现模式与 macOS ad-hoc `codesign`）

**Target Platform**: macOS（同步保持跨平台 C++ 代码零平台专属新增）

**Project Type**: 跨平台 C++/Qt6 桌面应用 + macOS IMKit 输入法守护进程（本次不改动 `macos/`）

**Performance Goals**: 单模型路径无额外草稿模型加载开销、高配场景消除约 5.5 GB RSS 双上下文内存占用，并省去模型加载期的全词表 UTF-8 预扫描（~15 万 token）与逐 token 词表数组分配

**Constraints**: 严格保持主模型目录扫描、低/中/高配防抖时长（200ms / 500ms / 800ms）、热切换级联回退、中/高配学习提示及 `013` 双端输入逻辑零退化；不主动删除磁盘中遗留的任何模型文件

**Scale/Scope**: 精简 6 个核心 C++ 文件（`LlmEngine.{h,cpp}`、`ModelCatalog.{h,cpp}`、`SessionController.{h,cpp}`）、1 个 QML 视图（`SettingsPanel.qml`）及 3 个 C++ 测试文件（`ModelCatalogTest.cpp`、`LlmEngineGenerateTest.cpp`、`SessionControllerTest.cpp`）

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 [.specify/memory/constitution.md](file:///Users/Larry/Projects/pnnh/babel/.specify/memory/constitution.md) 原则 I–VI 与《判定程序》(a)–(e) 逐项校验（Phase 0 与 Phase 1 设计后复核）：

1. **原则 I（显式需求是唯一授权范围）**：移除实验性投机解码（含开关/提示/草稿推荐/双模型生成与回滚）及顺带清理 `ForbiddenTokenMask` 均直接源于用户明确授权与 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/spec.md) `FR-001`–`FR-007`。✅
2. **原则 II（未决策不得默认）**：对工程删减边界逐条执行《判定程序》(a)–(e)：
   - 外部可观察行为变化（移除设置界面投机解码相关控件与草稿提示、回归单模型路径、移除旧版符号禁用黑名单）全部由用户显式要求并记录于 `spec.md` → **(a) 否**；
   - QML 属性移除随同仓 `SettingsPanel.qml` 同步删减，无外部稳定 IPC 契约变更 → **(b) 否**；
   - 不涉及权限、凭据、隐私或删用户磁盘文件 → **(c) 否**；
   - 不新增依赖，减少运行期内存和句柄占用 → **(d) 否**；
   - 消除全词表预处理及每 token 数组复制、消除双模型 5.5 GB RSS，整体正向改善性能与内存 → **(e) 否**。
   - **内部默认细节单行记录**（依据原则 IV）：单模型采样回退使用 `llama_sampler_chain`（挂载 `llama_sampler_init_temp(0.3f)` 与 `llama_sampler_init_dist(0)`）并在 `LlmEngine` 中去除不再使用的 `m_draft*`、`makeSingleTokenBatch()` 与 `ForbiddenTokenMask`。✅
3. **原则 III（推荐不是批准）**：因用户专门补充确认“顺带清理 ForbiddenTokenMask”，才将其写入 `spec.md` 与 `plan.md`，未私自夹带其他重构。✅
4. **原则 IV（内部细节低摩擦）**：`ForbiddenTokenMask` 在全仓中仅存在于 `LlmEngine.cpp` 注释/实现、`LlmEngine.h` 成员注释与 `LlmEngineGenerateTest.cpp`，清理已记录于 [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/research.md) §1/§5。✅
5. **原则 V（最小必要修改）**：`fastpath/`、`ipc/`、`inject/`、`macos/`、`Main.qml` 均原封不动，改动严格限制在 `slowpath`、`session`、`SettingsPanel.qml` 及对应 3 个测试文件。✅
6. **原则 VI（预授权质量基线）**：同步删除 3 个测试文件中不再适用的草稿与旧版 `⟦`/`⟧`/`|` 过滤用例，保留并验证所有单模型生成、KV 清空防崩、档位热切换防抖、学习提示与双端混合输入用例 100% 通过。✅

**门禁结论**：PASS（无违例，无 `[NEEDS CLARIFICATION]`）。

## Project Structure

### Documentation (this feature)

```text
specs/014-remove-speculative-decoding/
├── spec.md                                              # 需求规格（已完成，含用户追加清理范围）
├── checklists/
│   └── requirements.md                                  # 规格质量检查单（已完成）
├── plan.md                                              # 本文件（/speckit-plan 产出）
├── research.md                                          # Phase 0 调研决策
├── data-model.md                                        # Phase 1 实体与状态变更
├── quickstart.md                                        # Phase 1 验证指南
└── contracts/
    └── slowpath-and-settings-removal-delta.md           # Phase 1 慢流与设置界面契约删减清单
```

### Source Code (repository root)

```text
babel/
├── content/
│   ├── Main.qml                                         # [不变]
│   └── SettingsPanel.qml                                # [修改] 移除草稿推荐区块、投机解码开关及 notice 文案展示
└── src/
    ├── slowpath/
    │   ├── LlmEngine.h                                  # [修改] 收窄为单参构造；移除 m_draft* 与 m_forbiddenTokenMask*
    │   ├── LlmEngine.cpp                                # [修改] 删除 ForbiddenTokenMask、makeSingleTokenBatch、双模型加载/释放与投机解码分支，回归原生 llama_sampler_chain
    │   ├── ModelCatalog.h                               # [修改] 删除 DraftCandidate、RecommendedDraftModelProfile 及 3 个草稿静态方法
    │   ├── ModelCatalog.cpp                             # [修改] 删除草稿分类、推荐与配对实现，完整保留主模型扫描/档位/防抖映射
    │   ├── DebounceScheduler.*                          # [不变]
    │   └── ModelPaths.*                                 # [不变]
    ├── session/
    │   ├── SessionController.h                          # [修改] 移除 recommendedDraftProfiles / speculativeDecodingNoticeText / speculativeDecodingEnabled 及其方法/信号/字段
    │   └── SessionController.cpp                        # [修改] 移除 lookupPairedDraftModelPath / updateSpeculativeDecodingNoticeText 等；bootstrap/switchModel 改用单参 LlmEngine(path)
    ├── fastpath/                                        # [不变]
    ├── ipc/                                             # [不变]
    ├── inject/                                          # [不变]
    └── logging/                                         # [不变]

macos/                                                   # [不变]

tests/
├── slowpath/
│   ├── ModelCatalogTest.cpp                             # [修改] 移除 4 个草稿相关用例，保留 7 个主模型测试
│   └── LlmEngineGenerateTest.cpp                        # [修改] 移除 5 个投机解码草稿用例与 3 个 ForbiddenTokenMask 旧断言用例，更新单参数接口测试为纯混合短句
└── session/
    └── SessionControllerTest.cpp                        # [修改] 移除 7 个投机解码/草稿测试及临时目录/符号链接 helper
```

**Structure Decision**: 保持现有 `babel/src/slowpath/`、`babel/src/session/` 与 `babel/content/` 分层结构，原地就地精简、无新增文件或模块目录。

## Complexity Tracking

> 无宪法门禁违例，无需额外复杂度豁免论证。
