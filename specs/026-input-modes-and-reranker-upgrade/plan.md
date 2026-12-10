# Implementation Plan: 三态输入模式切换、按应用隔离与 1.5B 重排模型优先

**Branch**: `026-input-modes-and-reranker-upgrade` | **Date**: 2026-12-10 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/026-input-modes-and-reranker-upgrade/spec.md)

**语言（宪章《语言与文档规范》）**：规划文档全部使用简体中文。

## Summary

在既有 `SessionController`、平台无关 `ImeKeyEvent`、Unix Domain Socket IPC 与 macOS Swift IMKit 前端之上，引入轻量三层状态隔离架构：
1. 重资产（词库 / SQLite / 慢流与重排 LLM 实例）继续进程级单例共享；
2. 输入模式 `InputMode`（`DirectEnglish` / `Word` / `Sentence`，默认 `Word`，不跨重启持久化）按 `clientAppId`（宿主 `bundleIdentifier`）与独立 `"workbench"` 轨道隔离；
3. 字词模式滚动前文缓冲（64 字符上限）分为工作台与系统输入法两轨，切焦点/`Reset`/`Enter`/切模式立即清零；
4. 轻量神经重排默认升级优先加载 `qwen2.5-1.5b-instruct-q4_k_m.gguf`，并向下兼容既有 `0.5B`。

## Technical Context

- **核心语言**：C++23 / Qt 6 Core & QML + macOS Swift 6（AppKit / InputMethodKit）
- **关键变更模块**：
  - `babel/src/session/`：`InputMode.h`（新增）、`ImeKeyEvent.h/.cpp`、`SessionController.h/.cpp`
  - `babel/src/ipc/`：`IpcMessage.h/.cpp`、`UnixDomainSocketServer.h/.cpp`
  - `babel/src/slowpath/`：`ModelPaths.h/.cpp`
  - `babel/content/`：`Main.qml`
  - `macos/BabelInputMethod/`：`IpcClient.swift`、`CandidatePanel.swift`、`BabelInputController.swift`
  - `tests/`：`ModelPathsTest.cpp`、`SessionControllerTest.cpp`、`IpcProtocolTest.cpp`
- **构建与测试**：`cmake --build build/macos --config Debug -j`、`ctest --test-dir build/macos -C Debug --output-on-failure`、`swiftc` / `xcodebuild` 验证 IMKit

## Architecture & Module Design

1. **三态枚举与 `Alt+\` 按键映射**：
   - `InputMode`: `DirectEnglish` -> `Word` -> `Sentence` -> `DirectEnglish`。
   - `ImeKey::Backslash`: 映射 macOS `42`、Windows `0xDC`、Linux `0x005C` 与字符 `"\\"`。
2. **IPC 与多应用状态隔离**：
   - `MessageType::SyncMode`（`"SYNC_MODE"`）携带 `clientAppId` 与可选 `requestedMode`。
   - `KeyDownPayload` 携带 `clientAppId`；`HelloResponsePayload` 与 `KeyDownResponsePayload` 回传 `inputMode`（及 `modeChanged`）。
3. **字词模式（`Word`）与整句模式（`Sentence`）状态流转**：
   - `Word` 模式绕过 `m_debounceScheduler` 与 `requestTeachingTip`；候选重排使用滚动前文缓冲 `m_imeRollingContext` / `m_workbenchRollingContext`。
   - `1–5` / `Tab`：记录学习、追加滚动前文、触发下一词神经预取、以 `COMMIT_TEXT` 立即上屏目标词形并清空调词输入。
   - `Space` / 非翻页标点：将原始输入词记入滚动前文，立即以 `COMMIT_TEXT` 提交 `原文 + 符号` 并清空预编辑。
   - `Sentence` 模式按下 `Alt+\` 时，若输入非空，优先输出与 `Enter` 一致的英文主输出（或回退快流）后切换至下一模式。
4. **macOS IMKit 零开销直通与 HUD**：
   - 缓存 `currentInputMode` 与 `currentAppId`；`activateServer` 时调用 `syncMode` 并展示 `showModeHud`；`DirectEnglish` 下除 `Option+\` 外在前端直接 `return false`。
   - 候选浮窗 `CandidatePanel` 在 `Word` 模式下隐藏上栏预览与右侧教学栏，仅渲染紧凑竖排 1–5 候选；同时提供 `menu()` 供用户直接在输入法状态栏切换三种模式。
