# Research: 系统输入法句中光标编辑、跨平台按键映射与 Stale 慢流同步修复

**Feature**: `022-ime-cursor-editing-and-stale-sync` | **Date**: 2026-12-07

## 1. `"Stale"` 状态慢流预览不同步根因与修复验证

- **现状核查**：
  - [DebounceScheduler.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/DebounceScheduler.cpp#L14-L27) 在当前状态为 `Generating`、`Ready` 或 `Stale` 且收到新输入时，统一进入 `GenerationState::Stale`。
  - [BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift#L17-L22) 的 `startOrUpdatePreviewPolling(previewState:)` 与第 60 行 `handlePreviewPollTimer` 停止条件仅检查 `previewState == "Debouncing" || previewState == "Generating"`，遗漏 `"Stale"`。
  - 当第一轮 AI 结果到达（`Ready`）后用户继续输入新词，后端变成 `"Stale"`，客户端收到第一个 `"Stale"` 响应便调用 `stopPreviewPolling()`，导致第二轮生成完成后浮窗不拉取新结果，停留在上一轮学习提示；桌面工作台因直接绑定 Qt 属性而更新为新结果。
- **修复方式**：两处均将判断条件扩展为 `previewState == "Debouncing" || previewState == "Generating" || previewState == "Stale"`。两处并发零增加：后台始终共用唯一的 `SessionController` 与 `LlmEngine` 实例。

---

## 2. 跨平台按键与修饰键映射调研

### 2.1 三大桌面平台物理键码对照

| 逻辑按键 (`ImeKey`) | macOS (Cocoa / US ANSI `keyCode`) | Windows (Virtual-Key `VK_*`) | Linux (X11/Wayland `XK_*` / XKB Keysym) |
|---|---|---|---|
| `Left` | `123` (`kVK_LeftArrow`) | `0x25` (`VK_LEFT`) | `0xFF51` (`XK_Left`) |
| `Right` | `124` (`kVK_RightArrow`) | `0x27` (`VK_RIGHT`) | `0xFF53` (`XK_Right`) |
| `Home` | `115` (`kVK_Home`，含 MacBook `Fn+←`) | `0x24` (`VK_HOME`) | `0xFF50` (`XK_Home`) |
| `End` | `119` (`kVK_End`，含 MacBook `Fn+→`) | `0x23` (`VK_END`) | `0xFF57` (`XK_End`) |
| `Backspace` | `51` (`kVK_Delete`) | `0x08` (`VK_BACK`) | `0xFF08` (`XK_BackSpace`) |
| `ForwardDelete` | `117` (`kVK_ForwardDelete`，含 MacBook `Fn+Backspace`) | `0x2E` (`VK_DELETE`) | `0xFFFF` (`XK_Delete`) |
| `Tab` | `48` (`kVK_Tab`) | `0x09` (`VK_TAB`) | `0xFF09` (`XK_Tab`) |
| `Enter` | `36` / `76` (`kVK_Return` / `kVK_ANSI_KeypadEnter`) | `0x0D` (`VK_RETURN`) | `0xFF0D` / `0xFF8D` |
| `Escape` | `53` (`kVK_Escape`) | `0x1B` (`VK_ESCAPE`) | `0xFF1B` (`XK_Escape`) |
| `Space` | `49` (`kVK_Space` 或 `" "`) | `0x20` (`VK_SPACE`) | `0x0020` (`XK_space`) |
| `Minus` / `Equal` | `27` / `24`（或 `"-"` / `"="`） | `0xBD` / `0xBB` | `0x002D` / `0x003D` |

### 2.2 修饰键语义统一

- macOS `NSEvent.ModifierFlags`：`Shift = 1<<17`、`Control = 1<<18`、`Option = 1<<19`、`Command = 1<<20`；其中 `Option` 在跨平台模型中映射为逻辑 `ImeModifier::Alt`，`Command` 映射为 `ImeModifier::Meta`。
- 引入轻量跨平台抽象 header `babel/src/session/ImeKeyEvent.h`：
  - 定义 `ImeKey`、`ImeModifier` 枚举与 `ImeKeyEvent` 结构体；
  - 提供 `translateMacOsKeyEvent(int keyCode, const std::string &characters, int modifiers)`，供既有 `SessionController::handleImeKeyDown(keyCode, characters, modifiers)` 保持 100% 兼容调用；
  - 同时提供平台无关核心入口 `SessionController::handleImeKeyEvent(const ImeKeyEvent &event)` 以及 `translateWindowsVirtualKey(...)` / `translateLinuxKeysym(...)` 静态映射函数，便于后续 Windows (TSF) 与 Linux (IBus/Fcitx) 直接接入复用并可在当前 macOS 环境完成单元测试。

---

## 3. macOS `Option+←/→` 放行边界与 UTF-16 光标维护

1. **客户端拦截改造（[BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift#L100-L153)）**：
   - 第 100 行目前检测到 `[.command, .control, .option]` 任一修饰即清预编辑并 `sendReset()`。
   - 改为仅放行“处于组字态（`hasMarkedText`）且不含 `.command`/`.control`、仅含 `.option` 的 `keyCode == 123 || keyCode == 124`”发往后端 `sendKeyDown`。其它系统快捷键行为完全不变。
   - 收到 `UPDATE_PREEDIT` 时，将 `result.cursorPosition`（当 `>= 0 && <= utf16Len` 时采用，否则回退 `utf16Len`）写入 `setMarkedText(..., selectionRange: NSRange(location: safeCursor, length: 0), ...)`。
   - 按用户选定的方案 A，浮窗定位保持 `_ = activeClient.attributes(forCharacterIndex: 0, lineHeightRectangle: &lineHeightRect)`，句中移光标时浮窗锚定句首不动。
2. **后端 UTF-16 光标编辑（[SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp#L1146-L1393)）**：
   - 预编辑缓冲 `m_imeComposingText` 虽以 UTF-8 存储（目前主要由 ASCII 与少数标点组成，亦允许插入多字节 UTF-8 字符），但对外与 `FastCorrector::buildLattice` / Cocoa `NSRange` 对齐的均是 **UTF-16 偏移** `m_imeCursorPosition`。
   - 借助 `QString::fromStdString(m_imeComposingText)` 完成 UTF-16 精确增删与光标移动（避免手写 UTF-8 字节边界出错）：
     - `Left` / `Right`：按完整 Unicode 码点步进 UTF-16 偏移（ASCII 为 1，代理对为 2）；
     - `Alt+Left` / `Alt+Right`：基于 `QString` 与 `FastCorrector::isWordBoundaryDelimiter`（或 `QChar::isSpace`）跳过连续分隔符及一个词元到达词首/词尾；
     - `Backspace`：删除 `m_imeCursorPosition` 左侧 1 个完整码点并左移 `m_imeCursorPosition`；
     - `ForwardDelete`：删除 `m_imeCursorPosition` 右侧 1 个完整码点且 `m_imeCursorPosition` 不变；
     - 插入可打印字符 / 空格 / 标点：在 `m_imeCursorPosition` 处插入并将 `m_imeCursorPosition` 增加插入串的 `size()`；
     - 调用 `syncImeComposingPipeline()` 时传入 `m_imeCursorPosition` 替代原先硬编码的 `qBuffer.size()`。
3. **IPC 契约兼容（[IpcMessage.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/IpcMessage.h#L29-L41) / [IpcProtocolTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/ipc/IpcProtocolTest.cpp#L90-L117)）**：
   - `KeyDownResponsePayload` 末尾追加 `int cursorPosition = -1;` 不破坏已有 10 字段聚合初始化；
   - `IpcProtocolTest` 仅断言具体键名，不检查 JSON 键数量，完全向后兼容。
