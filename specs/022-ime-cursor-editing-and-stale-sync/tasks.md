---
description: "022-ime-cursor-editing-and-stale-sync 实现任务清单"
---

# Tasks: 系统输入法句中光标编辑、跨平台按键映射与 Stale 慢流同步修复

**Input**: Design documents from `/specs/022-ime-cursor-editing-and-stale-sync/`

**Prerequisites**: `plan.md`、`spec.md`、`research.md`、`data-model.md`、`quickstart.md`

**Tests**: 按宪章原则 VI 及 `plan.md` 阶段 3 要求，为新增跨平台按键映射、IPC `cursorPosition` 字段、句中光标编辑与 `Stale` 轮询流补充 GoogleTest 单测。

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

**Organization**: 任务按基础架构前置与用户故事（US1 → US2 → US3 → US4）分组，支持独立实施与验证。

## Format: `[ID] [P?] [Story] Description`

- **[P]**: 可并行执行（涉及不同文件且无未完成前置依赖）
- **[Story]**: 任务所属用户故事（`[US1]`、`[US2]`、`[US3]`、`[US4]`；Setup/Foundational/Polish 不标 Story）

---

## Phase 1: Setup（构建与接口基线核对）

**Purpose**: 确认本地构建及 macOS IMKit 编译工具链可用，梳理公共契约边界

- [x] T001 核对本地 CMake (`build/macos`) 与 macOS IMKit 编译脚本可用性，复核 `KeyDownResponsePayload` 与 `BabelInputController` 光标接口边界 in `specs/022-ime-cursor-editing-and-stale-sync/research.md`

---

## Phase 2: Foundational（IPC `cursorPosition` 与跨平台按键抽象）

**Purpose**: 扩展向后兼容的 IPC `cursorPosition` 字段并建立平台无关 `ImeKey`/`ImeModifier`/`ImeKeyEvent` 抽象层

**⚠️ CRITICAL**: 句中光标回显、三平台键码转换与 `SessionController` 重构依赖本阶段完成

- [x] T002 [P] 在 `KeyDownResponsePayload` 末尾追加可选字段 `int cursorPosition = -1` 并在 JSON 序列化中添加 `"cursorPosition"` 字段 in `babel/src/ipc/IpcMessage.h` and `babel/src/ipc/IpcMessage.cpp`
- [x] T003 [P] 在 `KeyDownResult` 结构体与 `sendRequest` JSON 解析中新增 `public let cursorPosition: Int`（缺省回退 `-1`） in `macos/BabelInputMethod/IpcClient.swift`
- [x] T004 [P] 定义平台无关 `ImeKey`、`ImeModifier` 枚举、`ImeKeyEvent` 结构与 macOS/Windows/Linux 键码转换函数声明 in `babel/src/session/ImeKeyEvent.h`
- [x] T005 实现 `translateMacOsKeyEvent`（含 `123/124/115/119/51/117/48/36/76/53/49/27/24`、`Option→Alt`）、`translateWindowsKeyEvent`（`VK_LEFT/RIGHT/HOME/END/BACK/DELETE/TAB/RETURN/ESCAPE/SPACE`）与 `translateLinuxKeyEvent`（X11/Wayland `XK_*` Keysym）（依赖 T004） in `babel/src/session/ImeKeyEvent.cpp`
- [x] T006 [P] 新增 `KeyDownResponsePayload` 的 `cursorPosition` 序列化与默认值兼容单元测试（依赖 T002） in `tests/ipc/IpcProtocolTest.cpp`

**Checkpoint**: IPC 协议契约与三平台按键抽象就绪，可开始按用户故事推进

---

## Phase 3: User Story 1 - 修复系统输入法慢流 Stale 状态停滞 Bug (Priority: P1) 🎯 MVP

**Goal**: 让系统输入法悬浮面板在第一轮慢流完成后继续编辑触发 `"Stale"` 状态时持续轮询直至拿到新一轮 `"Ready"` 译写与英文学习提示，消除两端结果不一致且不增加模型算力消耗。

**Independent Test**: 触发后端慢流 `Ready → Stale → Generating → Ready` 流程，验证 macOS 客户端轮询判定与后台状态推进后拉取到最新 `previewText` 与 `learningTip`。

### Implementation & Tests for User Story 1

- [x] T007 [US1] 在 `startOrUpdatePreviewPolling`（第 18 行）与 `handlePreviewPollTimer`（第 60 行）的进行中状态判定中补入 `"Stale"` 条件 in `macos/BabelInputMethod/BabelInputController.swift`
- [x] T008 [P] [US1] 新增慢流 `Ready → Stale → Generating → Ready` 状态下 `pollImePreview()` 状态追踪与最新译写/学习提示同步单元测试 in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: `"Stale"` 状态不同步问题解决，可独立编译并验证通过（MVP-1 完成）

---

## Phase 4: User Story 2 - 系统输入法支持左右键句中移动光标与原地增删改词 (Priority: P1)

**Goal**: 在 `SessionController` 中维护基于 UTF-16 偏移的句中光标 `m_imeCursorPosition`，支持 `←`/`→` 字符级移动、句中任意位置插字/空格/标点、`Backspace` 删除左侧字符、跨越词元自动重弹候选、双端保留未改动词元 `manualOverride`、句中 `Enter` 提交整句及宿主 `setMarkedText` 光标同步。

**Independent Test**: 用 `handleImeKeyDown` 输入 `"meiyou chifan ye e"` 并对前后词选词后，按 `←` 退回句中插入 `"bu "` 与修改已有词元，验证 `cursorPosition`、重弹候选、前后已选词保留及句中 `Enter` 提交整句预览。

### Implementation for User Story 2

- [x] T009 [US2] 在 `SessionController` 声明 `m_imeCursorPosition = 0` 与公共逻辑入口 `handleImeKeyEvent(const babel::session::ImeKeyEvent &event)` in `babel/src/session/SessionController.h`
- [x] T010 [US2] 在 `SessionController` 中维护 `m_imeCursorPosition` 生命周期（`resetImeSession()` 归零、`syncImeComposingPipeline()` 传入该光标、`buildImePreeditResponse()` 写入 `resp.cursorPosition`），并基于 `QString` UTF-16 换算实现 `Left`/`Right`/`Backspace`/句中字符与空格插入及整句 `Enter` 提交（依赖 T004, T005, T009） in `babel/src/session/SessionController.cpp`
- [x] T011 [US2] 将 `handleImeKeyDown(keyCode, characters, modifiers)` 改造为调用 `translateMacOsKeyEvent(...)` 后委托 `handleImeKeyEvent(...)`，并核查 `Tab` / `Esc` / `1–9` / `-` / `=` 全部复用新入口且语义无回归（依赖 T010） in `babel/src/session/SessionController.cpp`
- [x] T012 [P] [US2] 在 `BabelInputController` 更新 `setMarkedText` 的 `selectionRange` 为合法钳位后的 `result.cursorPosition`（缺省或越界时回退至 `utf16Len`）（依赖 T003） in `macos/BabelInputMethod/BabelInputController.swift`

### Tests for User Story 2

- [x] T013 [US2] 新增系统输入法句中 `Left`/`Right` 移动光标、跨词自动重弹候选、句中插词保留前后 `manualOverride`、多字节 UTF-8 安全删除与句中 `Enter` 提交整句单元测试（依赖 T011） in `tests/session/SessionControllerTest.cpp`
- [x] T014 [P] [US2] 确认句中移动光标选词后不丢失 `userLexiconStore` 上下文记录与 `m_imeCursorPosition` 钳位一致性测试（依赖 T013） in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: 句中光标编辑主流程与宿主光标同步可独立验证通过（MVP-2 完成）

---

## Phase 5: User Story 3 - 按词跳转、Home/End、Forward Delete 与跨平台按键映射抽象 (Priority: P2)

**Goal**: 完善 `Option+←/→`（`Alt+←/→`）按词元边界跳转、`Home`/`End` 跳句首句尾、`ForwardDelete`（macOS `Fn+Backspace`/`117` 与 Windows/Linux `Delete`）向右删字，并放行 macOS 客户端预编辑态 `Option+←/→` 组合键。

**Independent Test**: 分别使用 macOS 物理键码与 Windows/Linux 抽象映射调用 `SessionController`，验证按词跳转停在词边界、`Home`/`End` 跳首尾、`ForwardDelete` 向右删字、以及三平台键码翻译等价性。

### Implementation for User Story 3

- [x] T015 [US3] 在 `BabelInputController.handle(_:client:)` 修饰键门禁中放行“预编辑态（`hasMarkedText`）且仅含 `.option`（不含 `.command`/`.control`）的左右箭头（`keyCode == 123 || keyCode == 124`）”发往后端，其余系统组合键维持原重置透传策略 in `macos/BabelInputMethod/BabelInputController.swift`
- [x] T016 [US3] 在 `SessionController::handleImeKeyEvent` 中放行仅含 `ImeModifier::Alt` 的 `Left`/`Right` 按词跳转（复用 `FastCorrector::isWordBoundaryDelimiter` 与 `QChar::isSpace`），并实现 `Home`、`End` 与 `ForwardDelete` 编辑处理（依赖 T010） in `babel/src/session/SessionController.cpp`

### Tests for User Story 3

- [x] T017 [P] [US3] 新增 `ImeKeyEvent` 跨平台映射单元测试，验证 macOS（含 `Option→Alt`、`115/119/117`）、Windows（`VK_LEFT/RIGHT/HOME/END/DELETE` + `Alt`）与 Linux（`XK_Left/Right/Home/End/Delete` + `Alt`）翻译一致性 in `tests/session/SessionControllerTest.cpp`
- [x] T018 [US3] 新增 `Option/Alt+Left`、`Option/Alt+Right` 连续按词跳转、`Home`/`End` 句首句尾跳转及 `ForwardDelete`（含删空最后字符重置会话）单元测试（依赖 T016） in `tests/session/SessionControllerTest.cpp`
- [x] T019 [P] [US3] 验证非导航 `Option` 快捷键与 `Command`/`Control` 组合键在后端仍维持重置会话与 `consumed == false` 原策略（依赖 T016） in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: 全部高效率长句编辑键位与跨平台抽象逻辑全部验证通过

---

## Phase 6: User Story 4 - 空闲态透传、光标边界保护与浮窗稳定锚定 (Priority: P2)

**Goal**: 确保空闲态下全部导航与删除键均透传宿主应用，句首/句尾边界不越界，且悬浮候选窗位置始终锚定在预编辑串起始位置（`forCharacterIndex: 0`）。

**Independent Test**: 空闲态依次发送各类导航与删除键确认返回 `consumed == false`；句首按 `Left`/`Backspace` 与句尾按 `Right`/`ForwardDelete` 确认无异常；核查客户端浮窗锚定偏移参数为 `0`。

### Verification & Tests for User Story 4

- [x] T020 [US4] 复核 `BabelInputController.swift` 候选浮窗坐标查询继续固定传 `attributes(forCharacterIndex: 0, lineHeightRectangle: ...)` 且空闲态导航键透传逻辑完整 in `macos/BabelInputMethod/BabelInputController.swift`
- [x] T021 [P] [US4] 新增空闲态透传（`Left`/`Right`/`Option+Left`/`Option+Right`/`Home`/`End`/`ForwardDelete` 均 `consumed == false`）与首尾边界钳位（句首 `Left`/`Backspace`、句尾 `Right`/`ForwardDelete`、`Shift+方向键` 不崩溃）单元测试（依赖 T016） in `tests/session/SessionControllerTest.cpp`

**Checkpoint**: 全部 4 个用户故事正常流程与边界保护全部覆盖并独立可测

---

## Phase 7: Polish & Cross-Cutting Concerns（文档同步、IMKit 构建与全量回归）

**Purpose**: 同步更新日常按键文档并验证 C++ 核心测试与 macOS Swift IMKit 编译

- [x] T022 [P] 同步更新快捷键速查表，补充系统输入法 `←/→`、`Option/Alt+←/→`、`Home/End` 与 `Forward Delete (Fn+Backspace / Delete)` 句中整句编辑说明 in `README.md`
- [x] T023 执行全量 CMake 构建与 CTest 回归验证（`cmake --build build/macos --config Debug -j && ctest --test-dir build/macos -C Debug --output-on-failure`）
- [x] T024 执行 macOS IMKit Swift 客户端编译校验（`bash macos/build_and_install_imk.sh` 或对应构建检查），确认 `IpcClient.swift` 与 `BabelInputController.swift` 在 Swift 6 严格并发模式下零报错

---

## Dependencies & Execution Order

### Phase Dependencies

- **Phase 1 (Setup)**: 立即执行，无依赖。
- **Phase 2 (Foundational)**: 依赖 Phase 1；`T002`、`T003`、`T004` 可并行；`T005` 依赖 `T004`，`T006` 依赖 `T002`。
- **Phase 3 (US1)**: 可与 Phase 2 并行推进（仅涉及 `BabelInputController.swift` 两行判定与 `SessionControllerTest.cpp`），完成后优先解决截图中的 Stale 同步 Bug。
- **Phase 4 (US2)**: 依赖 Phase 2（`T002`–`T005`）；`T012`（Swift）可与 `T009`–`T011`（C++）并行。
- **Phase 5 (US3)**: 依赖 Phase 4 中的 `T010`；`T015`（Swift）可与 `T016`（C++）并行。
- **Phase 6 (US4)**: 依赖 Phase 5 完成。
- **Phase 7 (Polish)**: 依赖 Phase 3–6 全部完成。

### Parallel Opportunities

- Phase 2 中 `T002`（IPC C++）、`T003`（IPC Swift）、`T004`（`ImeKeyEvent.h`）互不冲突可并行。
- Phase 4 中 `T012`（`BabelInputController.swift` 光标设定）可与 `T009`/`T010`（`SessionController`）并行。
- Phase 5 中 `T015`（`BabelInputController.swift` 放行 `Option+←/→`）可与 `T016`（`SessionController.cpp` 按词跳转/前向删）并行。
- Phase 7 中 `T022`（`README.md`）可先更新再统一执行 `T023` 与 `T024`。

---

## Implementation Strategy

### Incremental Delivery

1. 先完成 Phase 2（基础契约）与 Phase 3（US1 `Stale` 轮询修复），立刻消除两端 AI 结果不一致问题。
2. 随后完成 Phase 4（US2 `←`/`→` 句中光标与插删改），交付整句句中编辑 MVP。
3. 再完成 Phase 5–6（US3 按词跳转/`Home`/`End`/`ForwardDelete` 与三平台映射 + US4 边界保护）。
4. 最后完成 Phase 7（文档同步 + CTest 全量 + macOS Swift IMKit 编译回归）。
