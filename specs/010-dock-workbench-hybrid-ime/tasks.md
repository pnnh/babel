# Tasks: Dock 主窗口同屏工作台与混合整句输入统一校准

**Input**: Design documents from `specs/010-dock-workbench-hybrid-ime/`

## Phase 1: Speckit 文档与快流 `007` 基础设施

- [x] T001 更新 `.specify/feature.json`、`CLAUDE.md` 并创建 `specs/010-dock-workbench-hybrid-ime/` 完整规格、设计、契约文档
- [x] T002 更新 `babel/src/fastpath/PinyinLattice.h`，新增 `EnglishPrefixTrie`、`tokenStart`/`tokenEnd`、`currentTokenIndex`
- [x] T003 更新 `babel/src/fastpath/PinyinTrie.{h,cpp}`，导出双溢出上限常量并为 `queryByFullPinyin` 增加 `maxOverreach` 参数
- [x] T004 重构 `babel/src/fastpath/EnglishWordList.{h,cpp}` 为支持词频权重的英文前缀树（新增 `queryByPrefix` 与 `wordWeight`）
- [x] T005 升级 `babel/src/fastpath/FastCorrector.{h,cpp}`：实现 `007` 三态分词器、`isWordBoundaryDelimiter`、`kTopKCandidates = 9`、取消英文词表短路并置顶最优英文候选、集成连打多音节词组候选

## Phase 2: 统一整句混输会话核心与 IPC 协议

- [x] T006 更新 `babel/src/ipc/IpcMessage.{h,cpp}` 与 `UnixDomainSocketServer.{h,cpp}`：新增 `POLL_PREVIEW` 消息类型及 `previewText`/`previewState`/`learningTip` 载荷字段
- [x] T007 升级 `babel/src/session/SessionController.{h,cpp}`：校准 `submitKeystrokes`/`currentCandidates`/`selectCandidate`、新增主窗口显隐与工作台确认方法、将 `handleImeKeyDown` 升级为方案 A 整句混合缓冲模式

## Phase 3: 单进程入口、QML 双栏工作台与 Swift IMKit 双层面板

- [x] T008 更新 `babel/main.cpp`：合并 Daemon+GUI 单进程、禁止关窗退出、`--daemon` 默认隐藏主窗口、监听 `ApplicationActivate` 唤醒主窗口
- [x] T009 更新 `babel/content/SettingsPanel.qml`（支持 `embeddedMode`）、`FloatingWindow.qml`（回归 `480×480` 007 竖排候选交互）与 `Main.qml`（构建左右同屏工作台与测试台历史记录区）
- [x] T010 升级 `macos/BabelInputMethod/{IpcClient,CandidatePanel,BabelInputController}.swift`：解析整句预览字段、重构上下双层原生毛玻璃面板、实现 120ms 慢流异步刷新轮询

## Phase 4: 全量测试补齐与构建验证

- [x] T011 新增 `tests/fastpath/EnglishWordListTest.cpp`，更新 `FastCorrectorTest.cpp`、`PinyinTrieTest.cpp`、`PinyinLatticeTest.cpp`、`SessionControllerTest.cpp` 与 `IpcProtocolTest.cpp`
- [x] T012 运行 `./macos/build_and_install_imk.sh`、`cmake --build` 与全量 `ctest` 验证 100% 通过
