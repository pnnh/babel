# Implementation Plan: 移除早期 Demo 浮窗与全局热键回填模块

**Branch**: `012-remove-floating-window` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/012-remove-floating-window/spec.md)

**Input**: Feature specification from `/specs/012-remove-floating-window/spec.md`

## Summary

彻底移除早期 Demo 阶段遗留的独立屏幕浮窗（`FloatingWindow.qml`）、全局快捷键注册（`babel/src/hotkey/`）、前台窗口焦点抓取（`babel/src/focus/`）、跨应用模拟粘贴注入与“请手动粘贴”降级流（`babel/src/inject/PasteInjector*`、`InjectionResult.h`、`SessionController` 浮窗状态机与 `QSystemTrayIcon` 热键失败通知），并清理对应的平台系统框架链接与专属测试；完整保留主窗口调试工作台（含 `ClipboardWriter` 写入剪贴板）与 macOS 系统输入法（`UnixDomainSocketServer` ↔ `BabelServer.swift`）的全部既有能力，使双端架构干净收敛，为下一特性 `013-unified-prefix-candidate-ux` 铺平基线。

## Technical Context

**Language/Version**: C++23（核心引擎与 Qt 控制器）、QML / Qt 6、Objective-C++（将随 `GlobalHotkey_mac.mm` / `PasteInjector_mac.mm` 一并从 `babel_core` 移除）、Swift 6（macOS IMKit 客户端，本特性无需改动）

**Primary Dependencies**: Qt6 (`Core`, `Qml`, `Quick`, `Gui`, `QuickControls2`, `Widgets`, `Network`)、`spdlog`、`unofficial-sqlite3`、`llama.cpp`（`babel_core` 移除 `Carbon`/`ApplicationServices`/`AppKit` 与 `X11`/`X11_Xtst` 链接）

**Storage**: SQLite（词库检索表，无变更）+ 内存状态（`SessionController` 移除浮窗相关字段）

**Testing**: GoogleTest + CTest（macOS 保持 `tests/CMakeLists.txt` 的 ad-hoc `codesign` 机制）

**Target Platform**: macOS（主开发验证平台，兼顾跨平台源码树清理 Windows/Linux 对应热键与粘贴实现）

**Project Type**: 跨平台 C++/Qt6 桌面应用 + macOS IMKit 输入法守护进程

**Performance Goals**: 保持现有工作台与系统输入法响应延迟不变；移除浮窗后减少后台热键事件钩子、托盘图标创建与目标焦点抓取开销

**Constraints**: 严格保持主窗口工作台与 macOS 系统输入法 IPC 契约零退化；不提前引入 `013-unified-prefix-candidate-ux` 的任何前缀/反引号改动

**Scale/Scope**: 删除 1 个 QML 视图文件、3 个平台/接口子模块目录中的浮窗专属文件、约 6 个测试文件；精简 `SessionController`、`main.cpp`、`Main.qml`、`babel/src/CMakeLists.txt` 及 2 个会话测试文件

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart/contracts 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 [.specify/memory/constitution.md](file:///Users/Larry/Projects/pnnh/babel/.specify/memory/constitution.md) 原则 I–VI 与《判定程序》(a)–(e) 逐项校验（Phase 0 研究与 Phase 1 设计完成后复核）：

1. **原则 I（显式需求是唯一授权范围）**：全部删减范围（浮窗界面、全局热键、模拟粘贴及手动粘贴提示、保留主窗口调试台与系统输入法）均直接追溯至用户显式指令与 `spec.md` `FR-001`–`FR-008`。待后续实现的 `013-unified-prefix-candidate-ux`（去 `` ` ``、`maxOverreach = 6` 等）已明确划出范围。✅
2. **原则 II（未决策不得默认）**：经对 `SessionController`、`babel/src/CMakeLists.txt`、`main.cpp`、`Main.qml` 核查，所有删除边界在内部细节与用户已决范围内唯一确定；经《判定程序》(a)–(e) 检查：
   - 无未决外部可观察行为（浮窗/热键/手动粘贴提示由用户显式要求移除，主窗口与剪贴板/系统输入法显式要求完整保留）→ **(a) 否**；
   - 仅移除浮窗专属 QML/内部状态属性与枚举，不改变工作台与系统输入法 IPC 公开契约 → **(b) 否**；
   - 仅移除敏感的全局热键钩子与辅助功能焦点嗅探/模拟粘贴，不新增任何隐私或权限风险 → **(c) 否**；
   - 不新增依赖，仅去除多余系统框架链接 → **(d) 否**；
   - 无负向性能影响 → **(e) 否**。✅
3. **原则 III（推荐不是批准）**：无未经批准的顺带重构（例如保留 `ClipboardWriter.h/.cpp` 原路径，未强行改名或合并目录）。✅
4. **原则 IV（内部细节低摩擦）**：`QSystemTrayIcon`（`m_trayIcon`、`m_hotkeyFailureNoticeShown`）在代码核查中已确认仅用于全局热键注册失败警告、`babel/src/CMakeLists.txt` 的 `Carbon`/`ApplicationServices`/`AppKit`/`X11_Xtst` 仅服务于已删文件，清理上述内部实现细节已在 [research.md](file:///Users/Larry/Projects/pnnh/babel/specs/012-remove-floating-window/research.md) 单行记录，无需向用户提问。✅
5. **原则 V（最小必要修改）**：`SettingsPanel.qml`（仅首行注释顺便保持或微调注释）与 `FastCorrector` / `LlmEngine` / `UnixDomainSocketServer` / `macos/` 目录均不受影响，最小必要改动聚焦清理目标。✅
6. **原则 VI（预授权质量基线）**：同步删除不再适用的浮窗测试文件，改写 `SessionControllerTest.cpp` / `ModelUnavailableTest.cpp` 中引用已删符号的用例以继续验证工作台与模型不可用降级路径，确保构建与全量 CTest 100% 通过。✅

**门禁结论**：PASS（无违例，无遗留 `[NEEDS CLARIFICATION]`）。

## Project Structure

### Documentation (this feature)

```text
specs/012-remove-floating-window/
├── spec.md                                              # 需求规格（已完成）
├── checklists/
│   └── requirements.md                                  # 规格质量检查单（已完成）
├── plan.md                                              # 本文件（/speckit-plan 产出）
├── research.md                                          # Phase 0 技术依赖审计
├── data-model.md                                        # Phase 1 实体与状态变更
├── quickstart.md                                        # Phase 1 验证步骤指南
└── contracts/
    └── qml-cpp-session-interface-delta.md               # Phase 1 QML↔C++ 契约删减清单
```

### Source Code (repository root)

```text
babel/
├── main.cpp                                             # [修改] 移除 ApplicationActivateFilter 中的 FloatingSessionState::Hidden 条件
├── content/
│   ├── FloatingWindow.qml                               # [删除] 早期 Demo 独立浮窗视图
│   ├── Main.qml                                         # [修改] 移除 floatingWindow 实例化及相应注释
│   ├── SettingsPanel.qml                                # [不变] 保留工作台模型设置面板
│   └── dictionaries/                                    # [不变]
└── src/
    ├── CMakeLists.txt                                   # [修改] 移除仅服务热键/粘贴的 Carbon/ApplicationServices/AppKit 与 X11/XTest 链接
    ├── focus/                                           # [整体删除] FocusContext.{h,cpp}
    ├── hotkey/                                          # [整体删除] GlobalHotkey*, HotkeyBinding.h
    ├── inject/
    │   ├── ClipboardWriter.h                            # [保留] 供工作台 confirmWorkbench() 使用
    │   ├── ClipboardWriter.cpp                          # [保留]
    │   ├── InjectionResult.h                            # [删除]
    │   ├── PasteInjector.h                              # [删除]
    │   ├── PasteInjector_mac.mm                         # [删除]
    │   ├── PasteInjector_win.cpp                        # [删除]
    │   └── PasteInjector_x11.cpp                        # [删除]
    ├── session/
    │   ├── SessionController.h                          # [修改] 移除 FloatingSessionState/CloseReason/manualPasteHintVisible/invoke/confirm/cancel/热键/注入/托盘成员
    │   └── SessionController.cpp                        # [修改] 移除对应实现与头文件依赖，保留工作台与 IMKit 全部链路
    ├── fastpath/                                        # [不变]（留待 013 改造）
    ├── slowpath/                                        # [不变]
    ├── ipc/                                             # [不变]
    └── logging/                                         # [不变]

macos/                                                   # [不变] IMKit 系统输入法端零改动

tests/
├── hotkey/GlobalHotkeyTest.cpp                          # [删除]
├── inject/                                              # [整体删除] PasteInjector*Test.cpp
├── session/
│   ├── ManualPasteHintTest.cpp                          # [删除]
│   ├── ModelUnavailableTest.cpp                         # [修改] 改为通过工作台 submitKeystrokes/modelAvailable/outputPreviewState 断言
│   └── SessionControllerTest.cpp                        # [修改] 删除浮窗 confirm/cancel/paste/hotkey 用例，更新 resetSessionData 测试经由 confirmWorkbench 验证
├── fastpath/                                            # [不变]
├── slowpath/                                            # [不变]
└── ipc/                                                 # [不变]
```

**Structure Decision**: 按 `babel/src/` 现有六子目录结构就地删除 `focus/`、`hotkey/` 与 `inject/PasteInjector*`，原地保留 `inject/ClipboardWriter.{h,cpp}` 以保持改动面最小化。

## Complexity Tracking

> 无宪法门禁违例，无需额外复杂度豁免论证。
