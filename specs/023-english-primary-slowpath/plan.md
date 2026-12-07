# Implementation Plan: 英文主输出、中文次核对与慢流协作式取消

**Branch**: `023-english-primary-slowpath` | **Date**: 2026-12-07 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/023-english-primary-slowpath/spec.md)

**Input**: Feature specification from `/specs/023-english-primary-slowpath/spec.md`

## Summary

本计划作为两期重构的第一期，落实三项核心改造：
1. **慢流主次定位反转（全档位生效）**：改造 [LlmEngine.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/LlmEngine.h) 与 [LlmEngine.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/LlmEngine.cpp)，将主输出变为完整、自然、已纠错的地道英文整句，将分隔符 `kLearningTipSeparator` 更新为 `<<<ZH_GLOSS>>>` 并在开启开关时对 3B/7B/14B 全档位输出简短简体中文核对句，通过双套独立提示词与 few-shot 示例消除指令矛盾与英文漏主句缺陷。
2. **`Enter` 提交英文与 `Alt/Option+Enter` 提交中文**：扩展 `SessionController::confirmWorkbench(bool)`、`handleImeKeyEvent` 与 `BabelInputController.swift`（预编辑态放行 `Option+Return/Enter`），以及 [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) / [SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml) / [CandidatePanel.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/CandidatePanel.swift) 的交互与界面文案对齐。
3. **慢流推理协作式取消与过期防污染**：在 `LlmEngine` 增加互斥锁与原子 `cancelFlag` 检查，在 `DebounceScheduler` 增加 `reset()`，在 `SessionController` 维护 `m_slowPathGenerationSeq` 与 `m_activeSlowPathCancel` 丢弃已取消/过期回调并立即归位调度器。

## Technical Context

**Language/Version**: C++23 / Qt 6 (QML, Core, Quick) / Swift 6 (macOS IMKit Client)
**Primary Dependencies**: `llama.cpp`、Qt 6、`spdlog`、GoogleTest (`gtest`)
**Storage**: 无新增持久化存储
**Testing**: CTest / GoogleTest (`LlmEngineGenerateTest`、`SessionControllerTest`) + `macos/build_and_install_imk.sh` Swift 6 构建校验
**Target Platform**: 核心 C++ 引擎跨平台（macOS / Windows / Linux 逻辑统一），系统前端更新 macOS IMKit Stub 与 Qt QML 工作台
**Project Type**: 混合输入法双流核心 + Qt QML 工作台 + macOS IMKit 前端
**Performance Goals**: 单次推理输出英文主句 + 简短中文核对维持既有 7B/3B 生成耗时量级；`cancelFlag` 置位后推理应在下一个 token（通常 `< 50ms`）中止退出
**Constraints**: 遵循 `AGENTS.md` 与 `.specify/memory/constitution.md` 原则 I–VI；严禁在本期越界实施二期 UI（齿轮独立设置页、T 字浮窗、竖排 5 项、🎓 与 `Alt+/` 教学提示）
**Scale/Scope**: 改动 6 个 C++ 核心文件、2 个 QML 文件、2 个 Swift 文件、2 个测试文件及 `README.md`

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 `.specify/memory/constitution.md` 原则 I–VI 逐条核对：
- **原则 I（显式需求是唯一授权范围）**：本特性仅实施用户确认拆分的第一期全部需求；二期 UI 重构、竖排 5 项候选、🎓 按钮与 `Alt+/` 按需教学均列入 `spec.md` 的 `Out of Scope`。
- **原则 II（未决策不得默认，Assumption 不得充当决策）**：主次反转、全档位生效、提交键分工、分两期推进均已由用户逐项拍板，无未决 `[NEEDS CLARIFICATION]`。
- **原则 III（推荐不是批准）**：全部设计均由用户数字选项显式批准。
- **原则 IV（内部细节低摩擦，外部行为高控制）**：`LlmEngine::m_generateMutex`、原子 `cancelFlag`、版本号 `m_slowPathGenerationSeq`、`DebounceScheduler::reset()` 及 `confirmWorkbench(bool commitSecondaryChinese = false)` 默认参数保持向后兼容等纯内部实现细节由 Agent 自主设计（单行记录于下）。
- **原则 V（最小必要修改与实施边界）**：复用既有 `learningTip*` / `learningTip` IPC 通道与 QML 绑定属性承载中文核对句，避免一期引入大规模重命名破坏无关接口。
- **原则 VI（预授权质量基线不得发明产品语义）**：为慢流新提示词、全档位支持、取消令牌及 `Alt+Enter` 提交补充单元测试与边界保护。

**判定程序（(a)–(e) 检查）**：
- 本阶段无未决策而触发 (a)–(e) 为“是”的事项。
- 内部实现细节（原则 IV 单行记录）：`LlmEngine` 内增设 `mutable std::mutex m_generateMutex` 串行保护单 `llama_context`；`SessionController` 增设 `cancelInFlightSlowPath()` 私有方法与 `resolveCurrentImeCommitText(bool commitSecondaryChinese)` 辅助；`DebounceScheduler::reset()` 清空待触发挂起态。

## Project Structure

### Documentation (this feature)

```text
specs/023-english-primary-slowpath/
├── spec.md              # Feature specification (/speckit-specify output)
├── checklists/
│   └── requirements.md  # Specification quality checklist
├── plan.md              # This file (/speckit-plan command output)
├── research.md          # Phase 0 output
├── data-model.md        # Phase 1 output
├── quickstart.md        # Phase 1 output
└── tasks.md             # Phase 2 output (/speckit-tasks command - NOT created here)
```

### Source Code（精确触碰清单）

```text
babel/
├── src/
│   ├── slowpath/
│   │   ├── LlmEngine.h             # Separator 改为 "<<<ZH_GLOSS>>>"；generate 增加可选 cancelFlag 与互斥锁
│   │   ├── LlmEngine.cpp           # 双套英文主输出提示词 + 3 场景 few-shot 示例 + token 循环 cancelFlag 检查
│   │   ├── DebounceScheduler.h     # 新增 reset() 声明
│   │   └── DebounceScheduler.cpp   # 实现 reset() 清空未触发旧会话挂起状态
│   └── session/
│       ├── SessionController.h     # confirmWorkbench(bool commitSecondaryChinese = false)、取消令牌与世代号状态
│       └── SessionController.cpp   # 全档位 wantLearningTip；cancelInFlightSlowPath 防过期；Alt+Enter 提交中文与回退
└── content/
    ├── Main.qml                    # 更新提示标题与文案；Alt+Enter 传 confirmWorkbench(true)，默认传 false
    └── SettingsPanel.qml           # 开关文案改为“中文核对提示（默认开启）”

macos/BabelInputMethod/
├── BabelInputController.swift      # 预编辑态放行 Option+Return/Enter (keyCode 36/76) 给后端
└── CandidatePanel.swift            # 副文本样式优化（可选去掉误导英文提示假设的注释/样式微调，保持现有双行展示）

tests/
├── slowpath/
│   └── LlmEngineGenerateTest.cpp   # 更新断言为校验英文主输出、<<<ZH_GLOSS>>>、3B/7B 中文核对与 cancelFlag 提前中止
└── session/
    └── SessionControllerTest.cpp   # 更新 Enter/confirmWorkbench 断言，新增 Alt+Enter、全档位次提示与取消防覆盖单测

README.md                           # 同步更新慢流主输出语义与 Alt/Option+Enter 提交中文快捷键说明
```

**Structure Decision**: 沿用既有目录结构，一期聚焦核心引擎定位反转、提交语义与取消能力，暂不改动 `CandidatePanel` T 字排版与 `Main.qml` 齿轮分栏结构（留待 024 二期）。

## Implementation Phases

### 阶段 1：慢流提示词反转与可取消推理引擎
1. 更新 `LlmEngine.h/.cpp`：替换分隔符为 `"<<<ZH_GLOSS>>>"`，编写 `kEnglishOnlySystemPrompt` 与 `kEnglishWithZhGlossSystemPrompt`（含中英混杂、纯中文/拼音、带语法错英文 3 条 few-shot），新增 `m_generateMutex` 与 token 级 `cancelFlag` 检查。
2. 更新 `DebounceScheduler.h/.cpp`：新增 `reset()` 清理挂起输入。
3. 在 `LlmEngineGenerateTest.cpp` 对接新英文主输出与取消令牌测试（并在本地真实 3B/7B 模型上实测）。

### 阶段 2：`SessionController` 全档位核对、取消防护与双提交键
1. `SessionController.h/.cpp`：
   - 移除 `wantLearningTip` 的 `Medium/High` 档位过滤；
   - 维护 `m_slowPathGenerationSeq` 与 `m_activeSlowPathCancel`，在输入更新、重置与提交时取消旧推理并防旧回调写回；
   - `handleImeKeyEvent` 支持普通 `Enter` 提交英文主句、`Alt+Enter`（`hasImeModifier(Alt)` + `ImeKey::Enter`）提交中文核对句（未就绪/为空时双双回退快流规整文本）；
   - `confirmWorkbench(bool commitSecondaryChinese = false)` 对齐一致提交逻辑；空闲态 `Alt+Enter` 透传宿主（`consumed = false`）。

### 阶段 3：客户端放行、文案对齐、回归测试与文档
1. `BabelInputController.swift` 放行预编辑态无 Command/Control 的 `Option+Return/Enter`（`keyCode == 36 || keyCode == 76`）。
2. `Main.qml` 传递 `Qt.AltModifier` 至 `confirmWorkbench` 并更新预览标题与操作说明；`SettingsPanel.qml` 更新开关文本为“中文核对提示（默认开启）”。
3. 更新并补充 `SessionControllerTest.cpp` 与 `README.md`，运行全量 CTest 与 macOS IMKit Swift 6 编译验证。

## Complexity Tracking

> 一期未做跨端新窗口或大型 UI 架构改动，且复用 `learningTip*` 渠道与现有 `ImeKeyEvent` 抽象，复杂度受控，无宪章偏离。
