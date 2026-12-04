# Tasks: 移除早期 Demo 浮窗与全局热键回填模块

**Input**: Design documents from `/specs/012-remove-floating-window/`

**Prerequisites**: `plan.md` (required), `spec.md` (required), `research.md`, `data-model.md`, `contracts/qml-cpp-session-interface-delta.md`, `quickstart.md`

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（涉及不同文件，且对未完成前置任务无阻塞依赖）
- **[Story]**: 所属用户故事标签（`[US1]`、`[US2]`、`[US3]`），Setup / Foundational / Polish 阶段不加故事标签
- 所有任务均附带精确仓库相对路径

---

## Phase 1: Setup（构建与移除基线核对）

**Purpose**: 确认待删/待改清单在当前分支上的精确位置，避免误伤主窗口工作台或系统输入法组件

- [x] T001 核对全仓残留引用并确认清理清单边界（覆核 `babel/content/FloatingWindow.qml`、`babel/src/focus/`、`babel/src/hotkey/`、`babel/src/inject/` 及 `tests/hotkey/`、`tests/inject/`、`tests/session/ManualPasteHintTest.cpp`）

---

## Phase 2: Foundational（核心控制器 `SessionController` 浮窗状态机解耦）

**Purpose**: 解除主控制器对浮窗枚举、全局热键、焦点抓取、模拟粘贴及热键托盘提示的编译与运行期依赖

**⚠️ CRITICAL**: 必须在清理 QML 视图及平台底层模块前完成本阶段接口收敛

- [x] T002 在 `babel/src/session/SessionController.h` 移除 `FloatingSessionState`、`CloseReason`、`manualPasteHintVisible`、`sessionState()`、`setPasteInjector()`、`setGlobalHotkey()`、`confirm()`、`cancel()`、`onHotkeyToggled()`、`sessionInvoked`、`sessionClosed`、`manualPasteHintVisibleChanged` 及私有字段 `m_state`/`m_targetFocus`/`m_manualPasteHintVisible`/`m_pasteInjector`/`m_globalHotkey`/`m_trayIcon`/`m_hotkeyFailureNoticeShown` 和对应 `focus`/`hotkey`/`PasteInjector`/`QSystemTrayIcon` 头文件引用（完整保留 `ClipboardWriter` 及工作台/IMKit 接口）
- [x] T003 在 `babel/src/session/SessionController.cpp` 移除上述浮窗/热键/模拟粘贴/托盘提示实现及 `bootstrapPlatformDefaults()` 中的热键注册与 `PasteInjector` 装配，保持 `ClipboardWriter`、`confirmWorkbench()`、`resetSessionData()`、`submitKeystrokes()` 及全部 `handleImeKeyDown`/`pollImePreview` 链路完好

**Checkpoint**: `SessionController` 接口契约已严格收敛至 [qml-cpp-session-interface-delta.md](file:///Users/Larry/Projects/pnnh/babel/specs/012-remove-floating-window/contracts/qml-cpp-session-interface-delta.md) 定义形态

---

## Phase 3: User Story 1 - 应用仅保留主窗口工作台，不再存在独立浮窗 (Priority: P1) 🎯 MVP

**Goal**: 彻底移除独立浮窗界面并确保应用启动与 Dock/图标激活时仅呈现程序主窗口调试工作台

**Independent Test**: 启动应用与重复点击 Dock/应用图标激活窗口，确认仅显示 `workbenchMainWindow` 且系统中不存在任何独立浮窗

### Implementation for User Story 1

- [x] T004 [P] [US1] 删除早期 Demo 独立浮窗视图文件 `babel/content/FloatingWindow.qml`
- [x] T005 [P] [US1] 修改 `babel/content/Main.qml`，移除 `floatingWindow` 子窗口实例化及双窗口宿主注释，仅保留 `mainWindow`（`workbenchMainWindow`）
- [x] T006 [US1] 修改 `babel/main.cpp`，简化 `ApplicationActivateFilter::tryActivateMainWindow()` 去除已移除的 `FloatingSessionState::Hidden` 判断，仅保留 `--daemon` 600ms 启动宽限期（依赖 T002）

**Checkpoint**: 至此 UI 宿主与入口不再包含或触发任何独立浮窗

---

## Phase 4: User Story 3 - 停止全局快捷键呼出与跨进程模拟粘贴回填机制 (Priority: P3)

**Goal**: 彻底清理全局热键监听、窗口焦点抓取、模拟粘贴注入实现与多余底层系统框架链接

**Independent Test**: 全仓确认无全局热键/模拟粘贴源码与系统框架链接残留，`babel_core` 在移除平台实现后可干净配置与编译

### Implementation for User Story 3

- [x] T007 [P] [US3] 删除焦点上下文模块目录 `babel/src/focus/`（含 `babel/src/focus/FocusContext.h` 与 `babel/src/focus/FocusContext.cpp`）
- [x] T008 [P] [US3] 删除全局热键模块目录 `babel/src/hotkey/`（含 `GlobalHotkey.h`、`HotkeyBinding.h`、`GlobalHotkey_mac.mm`、`GlobalHotkey_win.cpp`、`GlobalHotkey_x11.cpp`）
- [x] T009 [P] [US3] 删除模拟粘贴注入文件 `babel/src/inject/PasteInjector.h`、`babel/src/inject/PasteInjector_mac.mm`、`babel/src/inject/PasteInjector_win.cpp`、`babel/src/inject/PasteInjector_x11.cpp` 与 `babel/src/inject/InjectionResult.h`（原地保留 `ClipboardWriter.h` 与 `ClipboardWriter.cpp`）
- [x] T010 [US3] 修改 `babel/src/CMakeLists.txt`，更新模块列表注释并移除仅服务于已删文件的 macOS `ApplicationServices`/`Carbon`/`AppKit` 与 Linux `X11`/`X11_Xtst` 链接配置（依赖 T007、T008、T009）

**Checkpoint**: 底层热键/焦点/模拟粘贴代码及无用系统框架链接全部移除

---

## Phase 5: User Story 2 - 主窗口工作台与系统输入法既有能力回归保障 (Priority: P2)

**Goal**: 对齐并回归测试套件，确保工作台（含剪贴板写入）、快慢流推理、模型切换、学习提示、词典加载与系统输入法 IPC 全部稳定通过

**Independent Test**: CTest 全量执行除已删浮窗测试外的所有保留测试并达到 100% 通过

### Implementation for User Story 2

- [x] T011 [P] [US2] 删除浮窗与粘贴热键专属测试：`tests/hotkey/GlobalHotkeyTest.cpp`（移除空目录 `tests/hotkey/`）、`tests/inject/` 全部测试文件（移除目录 `tests/inject/`）与 `tests/session/ManualPasteHintTest.cpp`
- [x] T012 [P] [US2] 修改 `tests/session/ModelUnavailableTest.cpp`，去除对 `FloatingSessionState` 与 `onHotkeyToggled()` 的调用，改写为直接验证模型缺失时 `modelAvailable() == false`、工作台 `submitKeystrokes()` 快流输出正常且 `outputPreviewState() == "Idle"`（依赖 T002）
- [x] T013 [US2] 修改 `tests/session/SessionControllerTest.cpp`，删除浮窗专属 `confirm()`/`cancel()`/`PasteInjector`/`manualPasteHintVisible`/`onHotkeyToggled()` 用例，并将 `ResetSessionDataClearsLearningTipFields...` 改为经由 `confirmWorkbench()` 验证会话重置对学习提示的清空逻辑，完整保留工作台、剪贴板、非破坏性纠偏、翻页、两段 `Esc`、模型切换与投机解码测试（依赖 T002、T003）

**Checkpoint**: 全部保留测试覆盖主窗口工作台、剪贴板、模型不可用降级与统一 IME 逻辑

---

## Phase 6: Polish & Cross-Cutting Verification

**Purpose**: 全量编译构建、CTest 回归验证与端到端收尾核查

- [x] T014 执行 `cmake --build build/macos --parallel 8` 全量构建，验证 `babel_core`、`Babel` 及全部测试可执行目标零错误编译链接（依赖 T004–T013）
- [x] T015 执行 `ctest --test-dir build/macos -C Debug --output-on-failure` 运行全量单元测试，确认 100% 通过（依赖 T014）
- [x] T016 全仓执行残留关键字检索（确认 `babel/`、`tests/` 中无残留 `FloatingWindow`、`FloatingSessionState`、`GlobalHotkey`、`PasteInjector`、`manualPasteHintVisible`）并对照 `specs/012-remove-floating-window/quickstart.md` 完成最终验收检查（依赖 T015）

---

## Dependencies & Execution Order

### Phase Dependencies

1. **Setup (Phase 1)**: 无前置依赖，可立即执行。
2. **Foundational (Phase 2: T002 → T003)**: 阻塞 Phase 3（`T006`）与 Phase 5（`T012`、`T013`）。
3. **User Stories & Cleanup (Phase 3 / Phase 4 / Phase 5)**:
   - `T004`、`T005`（US1）与 `T007`、`T008`、`T009`（US3）、`T011`（US2 删测试）相互独立，在 Phase 2 结束后可全部并行推进；
   - 注意 C++ 可编译构建要求 Phase 3、Phase 4 与 Phase 5 全部完成修改后再执行 Phase 6 的 `T014` 构建验收。
4. **Polish (Phase 6: T014 → T015 → T016)**: 严格串行，在前面所有删除与重构完成后统一运行构建与测试门禁。

### Parallel Opportunities

- **Phase 3 (US1)**：`T004`（删 `FloatingWindow.qml`）与 `T005`（改 `Main.qml`）可并行；
- **Phase 4 (US3)**：`T007`（删 `focus/`）、`T008`（删 `hotkey/`）、`T009`（删 `inject/PasteInjector*`）可三路并行，完成后再执行 `T010`（改 `babel/src/CMakeLists.txt`）；
- **Phase 5 (US2)**：`T011`（删旧测试文件）与 `T012`（改 `ModelUnavailableTest.cpp`）可并行；
- **跨阶段并行**：Phase 2 完成后，`T004`、`T005`、`T007`、`T008`、`T009`、`T011`、`T012` 均可同时并行。

---

## Parallel Example: Cleanup Wave (Post-Foundational)

```bash
# Phase 2（T002–T003）完成后可并行执行以下任务：
- T004 删除 babel/content/FloatingWindow.qml
- T005 更新 babel/content/Main.qml
- T007 删除 babel/src/focus/
- T008 删除 babel/src/hotkey/
- T009 删除 babel/src/inject/PasteInjector* 与 InjectionResult.h
- T011 删除 tests/hotkey/、tests/inject/、tests/session/ManualPasteHintTest.cpp
- T012 更新 tests/session/ModelUnavailableTest.cpp
```

---

## Implementation Strategy

### MVP First & Clean Build Guarantee

1. 先执行 Phase 1 + Phase 2（`T001`–`T003`）完成 `SessionController` 接口收敛；
2. 紧接着并行执行 US1（`T004`–`T006`）与 US3（`T007`–`T010`）完成浮窗与热键/粘贴模块彻底剥离（若在仅交付 MVP 的视角下，需注意 CMake 使用 `GLOB_RECURSE` 扫描 `babel/src/`，故实际编过必须将 `T007`–`T010` 与 `T011`–`T013` 一并落地）；
3. 随即执行 Phase 5（`T011`–`T013`）恢复全套测试绿色通过，最后以 Phase 6（`T014`–`T016`）全量编译与 CTest 验证收尾，为后续 `013-unified-prefix-candidate-ux` 提供零浮窗残留的干净代码基线。
