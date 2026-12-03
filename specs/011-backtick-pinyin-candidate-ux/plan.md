# Implementation Plan: 反引号引导精确拼音与非破坏性候选交互（011-backtick-pinyin-candidate-ux）

**Branch**: `011-backtick-pinyin-candidate-ux` | **Date**: 2026-12-03 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/011-backtick-pinyin-candidate-ux/spec.md)

**Input**: Feature specification from `/specs/011-backtick-pinyin-candidate-ux/spec.md`

## Summary

Feature 011 重构 Babel 的混合输入词元界定、候选生成、手动纠偏状态管理与前端输入约束，解决此前英汉同形混排误判与前缀词淹没精确拼音的问题：
1. **反引号 `` ` `` 引导精确拼音 + 默认关闭邻近容错**：以半角反引号 `` ` `` 按单词连续串引导拼音（仅精确全拼 + 连打多音节精确切分，移除前缀溢出污染，默认关闭 `KeyboardProximityMap` 编辑距离回退）；不带 `` ` `` 的单词默认保持英文补全候选（不出现汉语候选），IMKit 端同步统一为同一逻辑。
2. **三端统一多页翻页与两段式 `Esc`**：候选池放宽至 90 条并统一以 `SessionController` 分页状态驱动工作台、浮窗与 IMKit；翻页键统一为 `-`/`=`，存在上下页时左右显示小三角指示；`Esc` 先收起候选（释放数字与 `-`/`=` 输入），空候选时再按执行清空/关闭。
3. **非破坏性手动纠偏与常驻调试预览**：选词不改写原始输入框文本，改为基于空白/标点词数组的首尾对齐算法维护等长 `m_manualOverrides`，改动词时自动清除对应纠偏；主窗口“混合输入测试台”常驻展示候选栏与新增的“调试预览”栏（浮窗与 IMKit 不显示），且主窗口与浮窗原始输入框均强制纯可打印 ASCII 与禁粘贴约束。

## Technical Context

**Language/Version**: C++20（核心服务、快流、慢流、Qt 控制器）、QML / Qt Quick（Qt 6.12 UI）、Swift 5.9+（macOS `BabelInputMethod.app` IMKit 前端）

**Primary Dependencies**: Qt6 (`Core`/`Quick`/`Widgets`/`Gui`)、llama.cpp、spdlog、GoogleTest (`gtest`)、macOS AppKit & InputMethodKit

**Storage**: 内存态会话（纯内存 `m_overrideTokens` / `m_manualOverrides` / 词典前缀 Trie，不新增持久化存储）

**Testing**: `ctest` + GoogleTest（`FastCorrectorTest`、`PinyinLatticeTest`、`SessionControllerTest`、`IpcProtocolTest` 等），配合 macOS Xcode build 构建验证

**Target Platform**: macOS arm64（主开发与 IMKit 验证平台；核心 C++/QML 层保持跨平台兼容性）

**Project Type**: 桌面端混合输入后端守护进程（`babel_core` + `Babel` GUI）与 macOS 原生 IMKit 输入法前端（`BabelInputMethod`）

**Performance Goals**: 快流 `buildLattice` 端到端单次按键延迟 < 15ms；手动翻页、两段式 `Esc` 与纠偏刷新保持 UI 线程 60fps 无卡顿

**Constraints**: 不修改既有外部 IPC 消息字段协议；不修改与本特性无关的模块、日志系统或历史 001–010 规格

**Scale/Scope**: 涉及 `fastpath`（2 组文件）、`session`（1 组文件）、QML（2 个文件）、macOS IMKit Swift（1 个文件）及对应 3 个测试文件

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 `.specify/memory/constitution.md`（v2.0.0）原则 I–VI 与《判定程序》(a)–(e) 核查结果：

- **原则 I（显式需求是唯一授权范围）**：✅ PASS — 全部设计均直接源自 Feature 011 `spec.md` 与用户在对话中的逐条确认；“禁用英文候选开关”和“启用邻近键位纠偏开关”已严格放在 Out of Scope，未擅自扩展 UI 设置项。
- **原则 II（未决策不得默认，Assumption 不得充当决策）**：✅ PASS — 全部影响外部行为的事项（`` ` `` 按词引导、英文补全默认开启、邻近键位容错默认关闭、翻页 `-`/`=`、两段式 `Esc`、主窗口调试栏常驻与浮窗/输入法隐藏、纯 ASCII 与禁粘贴作用域、词数组对齐方式）均已由用户确认或显式委派并记录依据。
- **原则 III（推荐不是批准）**：✅ PASS — 所有推荐均已得到用户确认后才写入设计文档；词数组首尾对齐属于对用户委派事项“以你的建议为准”的落实。
- **原则 IV（内部细节低摩擦，外部行为高控制）**：✅ PASS — 下述内部实现细节全部满足判定程序 (a)–(e) 均为“否”，自主决定并单行记录：
  - `FastCorrectorOptions` 内部结构体命名与构造函数参数重载布局（内部封装细节）；
  - `PinyinLatticeCell` 新增 `isPinyinGuided` / `manualOverride` 字段命名与双端前缀/后缀对齐循环写法（内部数据结构实现）；
  - `SessionController` 移除独立 `m_imeAllCandidates` 双轨容器并统一收敛到当前格位候选分页切片（纯内部状态合并）；
  - QML 候选栏左右箭头采用标准 `◀` / `▶` 字符绘制（复用已有字体渲染，不新增外部图标资源依赖）。
- **原则 V（最小必要修改与实施边界）**：✅ PASS — 未新增任何第三方依赖，未改变 IPC 线协议字段，未改动无关的日志/热键/模型加载模块。
- **原则 VI（预授权质量基线）**：✅ PASS — 为全部新增/修改的公共逻辑补充对应 GoogleTest 单测，异常与越界输入均有安全边界守护，不修改历史测试用例对无关路径的既定断言（涉及 `hqo` 等测试邻近纠偏的历史用例，或为之显式传入 `enableProximityFallback = true` 以保留对可选纠偏能力的测试覆盖，而默认路径则新增严格关闭验证用例）。

## Project Structure

### Documentation (this feature)

```text
specs/011-backtick-pinyin-candidate-ux/
├── spec.md                                     # 需求规格说明
├── plan.md                                     # 本文件（/speckit-plan 输出）
├── research.md                                 # Phase 0 技术调研
├── data-model.md                               # Phase 1 数据模型与状态机
├── quickstart.md                               # Phase 1 验收测试指南
├── checklists/
│   └── requirements.md                         # 规格质量检查清单
└── contracts/
    └── session-candidate-ux-contract.md        # C++/QML 契约与按键/IMKit 行为规范
```

### Source Code (repository root)

```text
babel/
├── src/
│   ├── fastpath/
│   │   ├── FastCorrector.h          # 新增 FastCorrectorOptions（enableProximityFallback=false, enableEnglishCandidates=true）与 kTopKCandidates=90 支持
│   │   ├── FastCorrector.cpp        # 反引号 ` 引导切分与精确全拼匹配、隔离未引导英文词与汉字检索、可选关闭邻近容错与前缀溢出
│   │   ├── PinyinLattice.h          # PinyinLatticeCell 新增 isPinyinGuided、manualOverride
│   │   └── PinyinLattice.cpp        # toDisplayText/toAnnotatedPromptText 优先使用 manualOverride，未引导英文透传纯文本
│   └── session/
│       ├── SessionController.h      # 新增 debugPreviewText、分页属性、previousCandidatePage/nextCandidatePage/dismissCandidates
│       └── SessionController.cpp    # 词数组首尾对齐与 m_manualOverrides、统一多页状态、两段式 Esc、IMKit 接纳 ` 起始并复用统一核心逻辑
└── content/
    ├── Main.qml                     # 原始输入框禁中文/禁粘贴/ASCII过滤、两段式 Esc、-/= 翻页及左右三角箭头、候选栏与调试预览栏常驻
    └── FloatingWindow.qml           # 原始输入框禁中文/禁粘贴/ASCII过滤、两段式 Esc、-/= 翻页及左右三角箭头（无调试预览栏）

macos/BabelInputMethod/
└── CandidatePanel.swift             # 多页候选左右小三角箭头指示（左侧上一页、右侧下一页，不增加调试预览栏）

tests/
├── fastpath/
│   ├── FastCorrectorTest.cpp        # 验证 ` 引导精确匹配、默认关闭邻近纠偏、英文默认补全隔离、90 候选池
│   └── PinyinLatticeTest.cpp        # 验证 manualOverride 覆盖快流与慢流、未引导英文纯文本透传
└── session/
    └── SessionControllerTest.cpp    # 验证非破坏性选词、词数组首尾对齐清除、-/= 翻页、两段式 Esc 与 IMKit ` 引导一致性
```

**Structure Decision**: 完全沿用 Babel 现有 C++ 核心静态库（`babel_core`）+ QML 前端 + Swift IMKit 原生面板的三层目录结构，将候选过滤、多页分页、词数组纠偏与两段式 `Esc` 收口到 `fastpath` 与 `session` 核心层，UI 层与 IMKit 层仅负责渲染指示箭头与输入/按键合规拦截。

## Complexity Tracking

> 无宪法门禁违规项。
