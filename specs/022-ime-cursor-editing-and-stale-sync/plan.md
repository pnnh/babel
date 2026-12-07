# Implementation Plan: 系统输入法句中光标编辑、跨平台按键映射与 Stale 慢流同步修复

**Branch**: `022-ime-cursor-editing-and-stale-sync` | **Date**: 2026-12-07 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/022-ime-cursor-editing-and-stale-sync/spec.md)

**Input**: Feature specification from `/specs/022-ime-cursor-editing-and-stale-sync/spec.md`

## Summary

本计划一次性解决截图反映的慢流不同步问题并补齐系统输入法整句编辑核心能力：
1. **修复 `"Stale"` 状态停止轮询 Bug**：在 [BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift#L17-L63) 的轮询判定与停止条件中纳入 `"Stale"`，确保第一轮 `Ready` 后继续编辑触发的新一轮生成能被系统输入法浮窗及时拉取，与工作台结果保持 100% 一致（零额外算力开销）。
2. **句中光标移动、编辑与浮窗句首锚定**：在 `SessionController` 维护 UTF-16 光标偏移 `m_imeCursorPosition` 并传入 `submitKeystrokes`，支持 `←`/`→`、`Option(Alt)+←/→`、`Home`/`End`、`Backspace`、`ForwardDelete` 及任意位置插字改词；在 `KeyDownResponsePayload` / `IpcClient.swift` 新增向后兼容字段 `cursorPosition`，使宿主 `setMarkedText` 真实定位到句中光标，同时候选浮窗继续锚定 `forCharacterIndex: 0`。
3. **跨平台按键抽象**：新增 [ImeKeyEvent.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/ImeKeyEvent.h)（及实现）将 `macOS` 键码/`Option` 与核心逻辑隔离，并提供 Windows (VK) / Linux (Keysym) 映射接口（`Delete` → `ForwardDelete`、`Alt` → `ImeModifier::Alt`）。

## Technical Context

**Language/Version**: C++23 / Qt 6 (Core, Gui, Widgets, Quick) / Swift 6 (macOS IMKit Client)
**Primary Dependencies**: Qt 6、`spdlog`、GoogleTest (`gtest`)、macOS `InputMethodKit` / `Cocoa`
**Storage**: 无新增持久化存储
**Testing**: CTest / GoogleTest (`IpcProtocolTest`、`SessionControllerTest`) + `macos/build_and_install_imk.sh` Swift 编译验证
**Target Platform**: 逻辑核心覆盖 macOS / Windows / Linux 跨平台键码映射；系统客户端本轮更新 macOS IMKit Stub
**Project Type**: 混合输入法核心引擎 + macOS IMKit 宿主插件
**Performance Goals**: 维持 `handleImeKeyDown` 单次按键 `< 5ms` 响应与 `"Stale"` 轮询 `120ms` 间隔不变
**Constraints**: 严格遵守 `AGENTS.md` 与 `.specify/memory/constitution.md` 原则 I–VI；仅改授权范围，不修改无关快捷键与测试断言
**Scale/Scope**: 新增 1 个跨平台按键抽象文件对，改动 5 个核心源码/客户端文件、2 个测试文件与 1 个用户文档（`README.md`）

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 `.specify/memory/constitution.md` 原则 I–VI 逐条核对：
- **原则 I（显式需求是唯一授权范围）**：全部设计严格对应用户确认的 4 项事项（修复 `Stale` 同步 Bug + 支持 `←`/`→`/`Option(Alt)+←/→`/`Home`/`End`/`Backspace`/`ForwardDelete` 跨平台映射 + 浮窗锚定句首选择 A + 句中 `Enter` 提交整句）；其余扩展已明确放入 `Out of Scope`。
- **原则 II（未决策不得默认，Assumption 不得充当决策）**：所有外部可观察行为边界均已确认，无待决 `[NEEDS CLARIFICATION]`。
- **原则 III（推荐不是批准）**：所有交互均直接引用用户已确认回复与既定 `Out of Scope`。
- **原则 IV（内部细节低摩擦，外部行为高控制）**：`ImeKeyEvent.h` 具体命名、基于 `QString` 完成 UTF-8/UTF-16 换算及按词跳转实现细节均属内部实现（单行记录如下）。
- **原则 V（最小必要修改与实施边界）**：仅修改 IPC `cursorPosition` 字段、IMKit 轮询/光标传递、`SessionController` 光标编辑、跨平台键码转换与对应单测。
- **原则 VI（预授权质量基线不得发明产品语义）**：为新增跨平台映射、句中编辑及 `Stale` 状态流补充单测与边界钳位防护。

**判定程序（(a)–(e) 检查）**：
- 本阶段无未决策而触发 (a)–(e) 为“是”的事项。
- 内部实现细节（原则 IV 单行记录）：在 `babel/src/session/ImeKeyEvent.h/.cpp` 封装 `ImeKey`/`ImeModifier`/`ImeKeyEvent` 与三平台映射函数；`SessionController` 内部利用 `QString` 从 `m_imeCursorPosition`（UTF-16 偏移）换算字符边界并在 `handleImeKeyEvent()` 内分发处理。

## Project Structure

### Documentation (this feature)

```text
specs/022-ime-cursor-editing-and-stale-sync/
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
babel/src/
├── ipc/
│   ├── IpcMessage.h              # KeyDownResponsePayload 追加 int cursorPosition = -1
│   └── IpcMessage.cpp            # makeKeyDownResponse 序列化 "cursorPosition" 字段
└── session/
    ├── ImeKeyEvent.h             # 新增：ImeKey / ImeModifier / ImeKeyEvent 及 macOS/Windows/Linux 翻译函数
    ├── ImeKeyEvent.cpp           # 新增：三平台物理键码与修饰键映射实现
    ├── SessionController.h       # 新增 m_imeCursorPosition 与 handleImeKeyEvent(const ImeKeyEvent &)
    └── SessionController.cpp     # 维护 UTF-16 光标移动/按词跳转/前删/后删/句中插字；handleImeKeyDown 经抽象层分发

macos/BabelInputMethod/
├── IpcClient.swift               # KeyDownResult 新增 cursorPosition: Int（缺省 -1）
└── BabelInputController.swift    # 1) 轮询判断补充 "Stale"；2) 预编辑态放行 Option+←/→；3) setMarkedText 使用 cursorPosition（浮窗仍锚定 index 0）

tests/
├── ipc/
│   └── IpcProtocolTest.cpp       # 校验 KeyDownResponsePayload 的 cursorPosition 序列化与默认值
└── session/
    └── SessionControllerTest.cpp # 校验句中编辑、按词跳转、ForwardDelete、三平台映射与 Stale 轮询推进

README.md                         # 在按键速查补充系统输入法 ←/→、Option/Alt+←/→、Home/End、Forward Delete 说明
```

**Structure Decision**: 沿用 `babel/src/{ipc,session}` 与 `macos/BabelInputMethod/` 既有布局；`babel/src/CMakeLists.txt` 已使用 `file(GLOB_RECURSE ... CONFIGURE_DEPENDS *.cpp)`，新增 `ImeKeyEvent.cpp` 自动纳入 `babel_core` 构建目标。

## Implementation Phases

### 阶段 1：IPC `cursorPosition` 与 macOS 客户端修复
1. `babel/src/ipc/IpcMessage.h/.cpp`：在 `KeyDownResponsePayload` 末尾追加 `int cursorPosition = -1;`，在 `makeKeyDownResponse` 写入 JSON 字段 `"cursorPosition"`。
2. `macos/BabelInputMethod/IpcClient.swift`：`KeyDownResult` 新增 `public let cursorPosition: Int` 并在解析中读取 `(payloadObj["cursorPosition"] as? Int) ?? -1`。
3. `macos/BabelInputMethod/BabelInputController.swift`：
   - 第 18 行与第 60 行轮询判定补充 `"Stale"`；
   - 第 100 行修饰键放行预编辑态的仅 `.option` + `keyCode == 123 || keyCode == 124`；
   - 第 147–151 行 `setMarkedText` 使用安全的 `result.cursorPosition`（`>= 0 && <= utf16Len` 时采用，否则用 `utf16Len`），`attributes(forCharacterIndex: 0, ...)` 保持句首锚定不变。

### 阶段 2：跨平台按键抽象与 `SessionController` 句中光标编辑
1. 新增 `babel/src/session/ImeKeyEvent.h/.cpp`，定义 `ImeKey`、`ImeModifier`、`ImeKeyEvent` 与 `translateMacOsKeyEvent`、`translateWindowsKeyEvent`、`translateLinuxKeyEvent`。
2. 更新 `babel/src/session/SessionController.h/.cpp`：
   - 维护 `m_imeCursorPosition`（初始 `0`，`resetImeSession()` 归零）；
   - `syncImeComposingPipeline()` 将 `m_imeCursorPosition` 传入 `submitKeystrokes(qBuffer, m_imeCursorPosition)`；
   - `buildImePreeditResponse()` 填充 `resp.cursorPosition = m_imeCursorPosition`；
   - 新增 `handleImeKeyEvent(const ImeKeyEvent &)` 实现 `Left`、`Right`、`Alt+Left`、`Alt+Right`、`Home`、`End`、`Backspace`、`ForwardDelete`、句中插入与整句 `Enter` 提交，`handleImeKeyDown` 通过 `translateMacOsKeyEvent` 委托调用。

### 阶段 3：测试与文档同步
1. 在 `tests/ipc/IpcProtocolTest.cpp` 补充 `cursorPosition` 序列化校验。
2. 在 `tests/session/SessionControllerTest.cpp` 新增句中插删改、按词跳转、跨词重弹候选、空闲透传、三平台按键映射及 `Stale` 同步单测。
3. 同步更新 [README.md](file:///Users/Larry/Projects/pnnh/babel/README.md) 按键速查并执行全量 CTest 与 macOS IMKit 编译验证。

## Complexity Tracking

> 无宪章偏离或新增外部依赖，跨平台键码隔离遵循最小接口抽象，无需记录例外。
