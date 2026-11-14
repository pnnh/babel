# Research: Dock 主窗口同屏工作台与混合整句输入统一校准

**Spec**: [spec.md](./spec.md)

## §1 进程架构合并：GUI + Daemon 单进程与 Dock 点击唤醒

- `babel/CMakeLists.txt` 构建产出的后端程序本身就是标准 macOS App Bundle（`xyz.huable.babel`，在 `babel/main.cpp` 启动 `QApplication`），因此在 macOS Dock 栏默认可见且具应用图标。
- 在 `babel/main.cpp` 中：
  - 设置 `app.setQuitOnLastWindowClosed(false);`，防止用户关闭主窗口后导致后台 Unix Domain Socket 服务及 IMKit 通信中断；
  - 统一初始化 `SessionController`、`UnixDomainSocketServer(&sessionController, &app)` 与 `QQmlApplicationEngine`；
  - 依据命令行 `--daemon` 参数决定初始 `sessionController.setMainWindowVisible(!isDaemon)`；
  - 安装自定义 `QObject` 事件过滤器监听 `QApplication` 上的 `QEvent::ApplicationActivate` 事件：当用户在 Dock 栏点击 Babel 图标且当前不处于全局快捷键独立浮窗独占状态（`sessionState() == FloatingSessionState::Hidden`）时，调用 `sessionController.requestShowMainWindow()` 弹出并前置激活 `mainWindow`。
- 商业输入法（搜狗、微信、豆包等）中设置/管理界面均运行在独立主控进程而非 `LSBackgroundOnly=true` 的 `IMKit` 前端插件内。因为 `IMKit` 插件切换激活窗口会导致宿主文本框失去第一响应者焦点，破坏输入会话；本特性直接把主窗口测试台和设置页面承载于后端 `Babel.app` 进程，与 IMKit 完全隔离且零跨进程 UI 状态同步开销。

## §2 回归 `docs/IME.md` 与 `specs/007` 整句混合模式并修复 `009` 偏差

- 核对源码发现：`009` 未能落地 `007` 已规划的 `cursorPosition`、`EnglishWordList` 前缀树、三态分词器、`currentCandidates`/`selectCandidate`，并在 `FloatingWindow.qml` 与 `SessionController::handleImeKeyDown` 引入了阻塞式“逐字拼音入槽并按空格单字提交”状态机，偏离了“输中英混杂整句，快流实时分词 Lattice + 慢流 AI 译写预览，当前词 1–9 仅作可选纠偏逃生舱”的最初意图。
- 本特性在 `babel/src/fastpath/` 完整落实 `specs/007` 设计的三态分词器（含半角/全角分隔标点与 `-`/`_`/`＿` 例外）、`EnglishWordList` 词频前缀树、取消英文短路的英文置顶合并排序（Top-K=9）、前缀联想分支（`tokenEnd == rawInput.length() && token.size() >= 2`，`kMaxPrefixPredictionOverreach = 3`），并额外支持当无全拼精确命中且词 token 可被 `segmentContiguousPinyin` 完整切分为 `>= 2` 音节（如 `wojintian`、`zhege`）时自动合并 `queryImePinyin` 多音节合成候选，使整句混输下的连打词组直接呈现在规整化文本及候选中。
- 在 `SessionController::submitKeystrokes` 移除 `FloatingSessionState::Hidden` 早退限制，使测试台输入、快捷键浮窗输入、IMKit 整句缓冲与单元测试共用同一条快流+慢流管线。

## §3 系统输入法（IMKit）方案 A：整句混合缓冲与 `POLL_PREVIEW` 异步预览

- 在 `SessionController::handleImeKeyDown` 中升级状态机：
  - 非组合态仅对无系统修饰键的 `a-z`/`A-Z` 激活组合态，追加进 `m_imeComposingText` 并调用 `submitKeystrokes`。
  - 空格（`keyCode == 49`）不再强制提交候选词，而是向 `m_imeComposingText` 追加半角 `' '` 作为词分隔符继续整句输入。
  - 末尾正在输入的连续拼音/英文片段由 `buildLattice` 锚定末词并联合 `queryImePinyin` 提供最多 9 项/页的候选与 `-`/`=` 翻页（若已按空格开启新词，末尾无词则返回空候选列表，仅显示整句预览）。
  - 数字键 `1-9` 将当前末尾词（或步进拼音前缀）替换为选定候选，压入 `m_imeHistoryStack` 以便 `Backspace` 一键撤回替换前的原文。
  - `Enter`（`keyCode == 36/76`）优先提交已就绪且非空的 `m_outputPreview.content`，否则回退提交快流 `m_normalizedCandidate.content` 并复位组合会话。
- 在 `IpcMessage` 与 `UnixDomainSocketServer` 中扩展 `POLL_PREVIEW` 消息及 `previewText`/`previewState`/`learningTip` 字段，Swift 端通过 `120ms` 轻量定时器在 `Debouncing`/`Generating` 状态下轮询刷新 `CandidatePanel` 上层整句中文预览区域，实现非阻塞 AI 预览渐进显现。

## §4 主窗口工作台同屏布局与 `FloatingWindow.qml` 隔离复用

- `Main.qml` 同时承载 `FloatingWindow`（全局热键触发）与标准可调节 `Window`（`mainWindow`，`960×640`，支持关闭转隐藏 `close.accepted = false`），内部左右分栏：左侧测试台绑定 `SessionController` 的统一属性与新增 `confirmWorkbench()` / `workbenchCommittedText` / `workbenchHistory` / `clearWorkbenchHistory()`，右侧直接复用 `SettingsPanel { embeddedMode: true }`。
- `FloatingWindow.qml` 恢复 `480×480` 三段式布局 + 竖排 `1–9` 当前词候选列表，与 `docs/IME.md` 和 `specs/007` 完全一致。

