# Tasks: 三态输入模式切换、按应用隔离与 1.5B 重排模型优先

**Input**: Design documents from `/specs/026-input-modes-and-reranker-upgrade/`

**语言（宪章《语言与文档规范》）**：全部任务描述使用简体中文。

---

## Phase 1: 模式枚举与跨平台 `Alt+\` 按键抽象

- [x] T001 新增 [InputMode.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/InputMode.h)（`babel/src/CMakeLists.txt` 自动递归收录模块无需改动），定义 `InputMode { DirectEnglish, Word, Sentence }`、`nextInputMode()`（`DirectEnglish -> Word -> Sentence -> DirectEnglish`）及字符串双向转换
- [x] T002 更新 [ImeKeyEvent.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/ImeKeyEvent.h) 与 [ImeKeyEvent.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/ImeKeyEvent.cpp)，新增 `ImeKey::Backslash` 并覆盖 macOS (`42`)、Windows (`0xDC`)、Linux (`0x005C`) 映射

## Phase 2: IPC 协议与服务端按应用隔离扩展

- [x] T003 更新 [IpcMessage.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/IpcMessage.h) 与 [IpcMessage.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/IpcMessage.cpp)，新增 `MessageType::SyncMode`（`"SYNC_MODE"`）、`clientAppId`、`inputMode` 与 `modeChanged` 字段并保持旧报文向后兼容
- [x] T004 更新 [UnixDomainSocketServer.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/UnixDomainSocketServer.h) 与 [UnixDomainSocketServer.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/UnixDomainSocketServer.cpp)，实现 `KeyDown`/`Hello`/`SyncMode` 对 `clientAppId` 与 `SessionController` 模式接口的透传

## Phase 3: `SessionController` 三模式状态机、隔离与滚动上下文

- [x] T005 更新 [SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h) 与 [SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp)，实现：
  - 工作台独立 `workbenchInputMode` 与外部应用表 `m_appInputModes`（默认 `Word`，不持久化）
  - 工作台与系统输入法隔离滚动前文缓冲（64 字符上限，`Reset`/`Enter`/切模式清空）
  - `handleImeKeyDown` 最高优先级 `Alt+\` 切换（整句切出按 `Enter` 同口径直投）、`DirectEnglish` 零干预直通、`Word` 模式 `1–5`/`Tab` 选词上屏与 `Space`/标点原文直出，以及工作台对应适配

## Phase 4: 轻量重排模型升级至 `1.5B` 优先 + `0.5B` 兼容回退

- [x] T006 更新 [ModelPaths.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/ModelPaths.h) 与 [ModelPaths.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/ModelPaths.cpp)，默认优先加载 `qwen2.5-1.5b-instruct-q4_k_m.gguf` 并兼容回退 `qwen2.5-0.5b-instruct-q4_k_m.gguf`

## Phase 5: macOS IMKit 前端、QML 工作台 UI 与文档更新

- [x] T007 更新 [IpcClient.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/IpcClient.swift)，扩展 `KeyDownResult` 并新增 `syncMode(clientAppId:requestedMode:)`
- [x] T008 更新 [CandidatePanel.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/CandidatePanel.swift)，支持 `Word` 模式紧凑竖排 1–5 候选布局并新增 `showModeHud(mode:cursorRect:)` `0.8s` 自动消隐胶囊
- [x] T009 更新 [BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift)，支持按 `bundleIdentifier` 同步应用模式、`DirectEnglish` 本地短路透传、无条件拦截 `Option+\`、`activateServer` 每次弹 HUD 及状态栏 `menu()` 三模式勾选切换
- [x] T010 更新 [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) 与 [README.md](file:///Users/Larry/Projects/pnnh/babel/README.md)，新增工作台三态模式胶囊、拦截 `Alt+\`、按模式显示/隐藏慢流与提示，并同步 `1.5B / 0.5B` 及三模式文档

## Phase 6: 单元测试适配补充与全量构建验证

- [x] T011 更新 [ModelPathsTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/slowpath/ModelPathsTest.cpp)、[SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp)、[IpcProtocolTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/ipc/IpcProtocolTest.cpp)（[NeuralContextCacheTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/NeuralContextCacheTest.cpp) 自动适配 `kRerankerModelFileName`），适配默认 `Word` / `1.5B` 并新增三模式切换、隔离与滚动上下文单测
- [x] T012 运行全量 CMake 构建、macOS Swift IMKit 编译检查与 `ctest --test-dir build/macos -C Debug --output-on-failure` 确认 100% 通过
