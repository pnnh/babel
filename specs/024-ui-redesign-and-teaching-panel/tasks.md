# Tasks: 桌面工作台设置页分离、系统输入法 T 字布局与按需教学提示面板

**Input**: Design documents from `/specs/024-ui-redesign-and-teaching-panel/`

**Prerequisites**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/024-ui-redesign-and-teaching-panel/plan.md)（必需）、[spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/024-ui-redesign-and-teaching-panel/spec.md)（必需）、[research.md](file:///Users/Larry/Projects/pnnh/babel/specs/024-ui-redesign-and-teaching-panel/research.md)、[data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/024-ui-redesign-and-teaching-panel/data-model.md)、[quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/024-ui-redesign-and-teaching-panel/quickstart.md)

**语言（宪章《语言与文档规范》）**：任务描述 MUST 使用简体中文；文件路径、符号名、命令可保留英文。

**Format**: `- [ ] [TaskID] [P?] [Story?] Description with file path`
- **[P]**: 可并行执行（涉及不同文件且无未完成前置依赖）
- **[US1]/[US2]/[US3]**: 对应 [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/024-ui-redesign-and-teaching-panel/spec.md) 中的用户故事

---

## Phase 1: Setup（基线核对）

**Purpose**: 确认干净基线与各待改造模块文件签名，确保实施边界精确。

- [x] T001 核对工作区 `git status -s` 及待改动基线文件（`babel/src/session/OutputPreviewTypes.h`、`babel/src/session/ImeKeyEvent.h/.cpp`、`babel/src/slowpath/LlmEngine.h/.cpp`、`babel/src/session/SessionController.h/.cpp`、`babel/src/ipc/IpcMessage.h/.cpp`、`babel/src/ipc/UnixDomainSocketServer.h/.cpp`、`babel/content/Main.qml`、`macos/BabelInputMethod/IpcClient.swift`、`macos/BabelInputMethod/CandidatePanel.swift`、`macos/BabelInputMethod/BabelInputController.swift`），确认无残留未提交业务代码修改

---

## Phase 2: Foundational（阻塞前置：共享类型、跨平台 `Alt+/` 键码抽象、`LlmEngine` 按需教学推理、每页 5 项候选常量）

**Purpose**: 建立跨工作台与系统输入法共用的底层类型、大模型按需教学接口、跨平台按键转换与每页 5 项候选基础配置；完成前不得进入任何 User Story 阶段。

- [x] T002 [P] 在 `babel/src/session/OutputPreviewTypes.h` 中新增 `TeachingTipState` 枚举（`Idle` / `Generating` / `Ready` / `Error`）及状态转字符串辅助声明
- [x] T003 [P] 在 `babel/src/session/ImeKeyEvent.h` 与 `babel/src/session/ImeKeyEvent.cpp` 中新增 `ImeKey::Slash` 枚举值，并在 `translateMacOsKeyEvent`（`keyCode == 44`）、`translateWindowsKeyEvent`（`virtualKey == 0xBFu`）与 `translateLinuxKeyEvent`（`keysym == 0x002Fu`）中完成映射
- [x] T004 [P] 在 `babel/src/slowpath/LlmEngine.h` 与 `babel/src/slowpath/LlmEngine.cpp` 中实现 `generateTeachingTip(rawDraft, englishOutput, chineseGloss, cancelFlag)`：复用 `m_generateMutex` 互斥保护 llama.cpp 上下文与 `cancelFlag` 协作中止检查，构建面向语法纠错/拼音混输词汇映射/表达优化的精炼 Prompt，输出 2–3 条简体中文解析（上限约 150 tokens，清理围栏/多余前缀）
- [x] T005 在 `babel/src/session/SessionController.h` 中将 `kImeCandidatePageSize` 由 `9` 修改为 `5`，并核对 `babel/src/session/SessionController.cpp` 中所有数字选词检查（包括 `handleImeKeyEvent` 与 `selectCandidate`）及分页逻辑均严格受 `kImeCandidatePageSize` 约束（禁止硬编码 `'1'..'9'` 越界选词）

**Checkpoint**: 底层共享枚举、三平台 `Alt+/` 转换、`LlmEngine::generateTeachingTip` 与单页 5 项候选基线就绪，US1/US2/US3 可并行或按顺序展开。

---

## Phase 3: User Story 1 — 调试主窗口设置页内置切换与按需教学提示区 (Priority: P1) 🎯 MVP

**Goal**: 实现桌面工作台右上角 ⚙️ 齿轮内置切换独立设置页（保留原输入状态）与原右侧区域改造为默认隐藏的按需「教学提示」面板（🎓 图标 + `Alt+/` 开关 + 未就绪无效 + 新输入/提交协作中止）。

**Independent Test**: 启动 `Babel.app` 调试工作台，分别验证：右上角 ⚙️ 进入带「返回」的设置页并返回保留草稿；慢流未就绪时按 `Alt+/` 无效且不输入 `÷`；慢流 `Ready` 后出现 🎓，点击 🎓 与按 `Alt+/` 正常展开/收起教学提示并显示 3B 提示（如适用）；生成途中打字/提交立即中止并清空教学区；候选分页展示 `1–5` 项。

- [x] T006 [US1] 在 `babel/src/session/SessionController.h` 与 `babel/src/session/SessionController.cpp` 中实现教学提示状态机与调度逻辑：新增 `canShowTeachingTip`、`teachingTipVisible`、`teachingTipState`、`teachingTipText`、`isLowTierTeachingModel` 只读 `Q_PROPERTY` 与对应信号；实现 `toggleTeachingTip()` 与 `closeTeachingTip()` 槽；实现后台线程调用 `LlmEngine::generateTeachingTip`、`m_teachingGenerationId` 代际校验、同草稿内存缓存复用、以及在 `submitKeystrokes` / `selectCandidate` / `confirmWorkbench` / `resetImeSession` 中的即时 `cancelFlag` 作废清理
- [x] T007 [US1] 在 `babel/content/Main.qml` 中实现主视图与内置设置页互斥切换：在工作台顶部右上角添加 ⚙️ 图标按钮触发 `SessionController.openSettings()`，同 `mainWindow` 内部使用 `visible: !SessionController.settingsVisible` 保留工作台实例与输入焦点，并以 `SettingsPanel { anchors.fill: parent; anchors.margins: 12; embeddedMode: false; visible: SessionController.settingsVisible }` 承载带「返回」按钮的独立设置页，切回主视图时重新聚焦 `workbenchInput`
- [x] T008 [US1] 重构 `babel/content/Main.qml` 右栏与慢流交互：移除原常驻右侧 `SettingsPanel`，替换为默认隐藏/收起的右侧「教学提示」面板（含标题、关闭按钮、生成中状态、结构化中文要点显示与 `SessionController.isLowTierTeachingModel` 3B 升级建议条）；在慢流 `Ready` 结果行旁增加 🎓 图标按钮；在 `workbenchInput` 的 `Keys.onPressed` 中拦截 `Alt+/`（含 `Qt.Key_Slash` 及 macOS `Option+/` 产生的 `"÷"`，确保非就绪时 no-op 且不泄漏字符），并将候选提示文案及数字按键选词区间同步更新为 `1–5`
- [x] T009 [US1] 在 `tests/session/SessionControllerTest.cpp` 中更新依赖每页 `9` 项的旧分页断言（原第 510 行改为 `5` 并验证第 2 页与边界），并新增 US1 单元测试覆盖：慢流未就绪调用 `toggleTeachingTip()` 为空操作、慢流 `Ready` 切换开关、同草稿重复打开复用缓存、新输入/纠偏/`confirmWorkbench` 立即置位 `cancelFlag` 并丢弃过期异步回调、以及 3B 档位 `isLowTierTeachingModel` 判定

**Checkpoint**: 桌面工作台 MVP 完整可用且所有工作台单测通过，可独立演示与验证。

---

## Phase 4: User Story 2 — 系统输入法 T 字浮窗、竖排 5 项候选与按需教学右栏 (Priority: P1)

**Goal**: 将 macOS 系统输入法浮窗改造为上栏（英文主输出+中文核对+🎓 按钮）+ 下左栏（竖排最多 5 项候选）+ 下右栏（默认收起、按需向右展开的「教学提示」区）T 字布局，并打通 IPC `REQUEST_TEACHING_TIP`、`Option+/` 放行及无焦点点击轮询闭环。

**Independent Test**: 在第三方宿主应用中激活 Babel 输入法输入混杂拼音草稿，验证常规态浮窗紧凑且仅左下竖排显示 1–5 候选；慢流就绪后点击上栏 🎓（不失焦）或按 `Option+/` 展开完整 T 字双栏展示教学提示、再按 `Option+/` 收起；慢流未就绪按 `Option+/` 不输入 `÷` 且不中止预编辑；闲置态 `Option+/` 透传给宿主应用。

- [x] T010 [P] [US2] 在 `babel/src/ipc/IpcMessage.h` 与 `babel/src/ipc/IpcMessage.cpp` 中新增 `MessageType::RequestTeachingTip`（`"REQUEST_TEACHING_TIP"`）编解码，在 `KeyDownResponsePayload` 中新增 `teachingTip`、`teachingState`（默认 `"Idle"`）、`teachingVisible`（默认 `false`）字段序列化（并更新 `candidates` 单页最多 5 项注释）
- [x] T011 [US2] 在 `babel/src/session/SessionController.cpp` 与 `babel/src/ipc/UnixDomainSocketServer.h/.cpp` 中完成服务端 IME 闭环：更新 `buildImePreeditResponse()` 填充 `teachingTip`/`teachingState`/`teachingVisible`；更新 `handleImeKeyEvent()` 在预编辑态识别 `ImeKey::Slash + ImeModifier::Alt`（就绪时调用 `toggleTeachingTip()`，未就绪时直接返回当前 `buildImePreeditResponse()` 保持 no-op，非预编辑态透传）；在 `UnixDomainSocketServer::processMessage()` 中处理 `MessageType::RequestTeachingTip` 调用 `m_sessionController->toggleTeachingTip()` 并返回 `pollPreview()` 响应
- [x] T012 [P] [US2] 在 `macos/BabelInputMethod/IpcClient.swift` 中为 `KeyDownResult` 新增 `teachingTip: String`、`teachingState: String`、`teachingVisible: Bool` 字段解析（含向后兼容默认值），并实现 `requestTeachingTip() -> KeyDownResult?` 发送 `"REQUEST_TEACHING_TIP"` 请求
- [x] T013 [US2] 重构 `macos/BabelInputMethod/CandidatePanel.swift` 为 T 字布局：上栏横向排布 `previewLabel` 与 `teachingCapButton`（🎓，仅 `previewState == "Ready"` 可见，`target/action` 触发 `onTeachingCapClicked` 回调，在 `.nonactivatingPanel` 下点击不抢占宿主焦点）；下层横向容器左侧改为竖排 `candidateColumnStack`（每项独占一行最多 5 项 + 底部分页箭头/页码），右侧新增默认隐藏的 `teachingPanelStack`（仅当 `teachingVisible == true` 时显示竖向分隔线与右栏教学正文/加载态/3B 提示并横向扩展浮窗）
- [x] T014 [US2] 更新 `macos/BabelInputMethod/BabelInputController.swift`：将 `keyCode == 44`（`Option+/`）纳入预编辑态 `isComposingAltShortcut` 放行范围（无 Command/Control）；在 `activateServer`/初始化处绑定 `CandidatePanel.shared.onTeachingCapClicked` 调用 `ipcClient.requestTeachingTip()` 并立即刷新 `CandidatePanel.shared.update(...)`；将 `startOrUpdatePreviewPolling` 与 `handlePreviewPollTimer` 轮询继续条件扩展为包含 `teachingState == "Generating"`
- [x] T015 [US2] 在 `tests/ipc/IpcProtocolTest.cpp` 中更新依赖单页 `9` 项的旧分页断言（原第 143 行与第 323 行改为 `5` 并验证 12 个候选分 3 页且第 2 页为后 5 项），并新增 `REQUEST_TEACHING_TIP`、`teachingTip`/`teachingState`/`teachingVisible` 序列化往返及 `UnixDomainSocketServer` 预编辑态 `Option+/` 行为测试

**Checkpoint**: 系统输入法 T 字浮窗与全双工教学 IPC 闭环完成，C++ IPC 测试及 Swift 6 编译验证就绪。

---

## Phase 5: User Story 3 — 跨平台 `Alt+/` 键码与全档位教学推理引擎测试覆盖 (Priority: P2)

**Goal**: 补全跨平台 `Alt+/` 键码转换回归测试与 `LlmEngine::generateTeachingTip` 单测/本地模型集成测试，锁定三平台一致性与线程取消可靠性。

**Independent Test**: 运行 `SessionControllerTest` 与 `LlmEngineGenerateTest` 验证 macOS/Windows/Linux 键码统一输出 `ImeKey::Slash + ImeModifier::Alt` 以及 `generateTeachingTip` 模型缺失保护、预设 `cancelFlag` 秒退与本地 Qwen2.5 3B/7B 输出质量。

- [x] T016 [P] [US3] 在 `tests/session/SessionControllerTest.cpp` 中新增 `ImeKey::Slash + ImeModifier::Alt` 三平台键码转换测试（macOS `keyCode=44, chars="÷", mod=1<<19`、Windows `0xBF, mod=0x01`、Linux `0x002F, mod=1<<3`）
- [x] T017 [P] [US3] 在 `tests/slowpath/LlmEngineGenerateTest.cpp` 中新增 `generateTeachingTip` 测试：无模型实例返回空串、预先置位 `cancelFlag=true` 立即返回空串、本地可用 Qwen2.5 3B/7B 模型下输入语法错误与拼音混杂句子后非空简体中文教学条目输出检查

**Checkpoint**: 底层跨平台键码适配与推理引擎取消边界具备完整自动化回归保障。

---

## Phase 6: Polish & Verification（全量构建、测试与文档验证）

**Purpose**: 汇总验证 C++ 全量测试集、Swift 6 系统输入法编译打包及文档一致性。

- [x] T018 运行 `cmake --build build/macos --config Debug -j` 与 `ctest --test-dir build/macos -C Debug --output-on-failure` 验证全量目标编译与 100% 单元测试通过
- [x] T019 运行 `bash macos/build_and_install_imk.sh` 验证 macOS Swift 6 `BabelInputMethod` 零错误零警告构建，并按 [quickstart.md](file:///Users/Larry/Projects/pnnh/babel/specs/024-ui-redesign-and-teaching-panel/quickstart.md) 核对工作台与输入法验收清单
- [x] T020 [P] 检查并根据实际改动最小化更新根目录 [README.md](file:///Users/Larry/Projects/pnnh/babel/README.md)（补充工作台右上角设置页入口、T 字输入法 5 项竖排候选与 `Alt+/` 教学提示快捷键说明）

---

## Dependencies & Execution Order

### Story & Phase Dependencies

```text
Phase 1 (T001)
   └─▶ Phase 2 (T002, T003, T004, T005)
          ├─▶ Phase 3 [US1] (T006 ─▶ T007, T008 ─▶ T009)
          ├─▶ Phase 4 [US2] (T010 ─▶ T011, T012 ─▶ T013 ─▶ T014 ─▶ T015)  [注：T011 依赖 T006 的教学状态机实现]
          └─▶ Phase 5 [US3] (T016, T017)
                 └─▶ Phase 6 (T018, T019, T020)
```

### Parallel Opportunities

- **Phase 2 内部**：`T002`（`OutputPreviewTypes.h`）、`T003`（`ImeKeyEvent.h/.cpp`）、`T004`（`LlmEngine.h/.cpp`）操作完全互不重叠文件，可全部并行。
- **跨 Story 并行**：完成 `T006` 后，`Main.qml` UI 改造（`T007`–`T008`）、IPC 协议扩展（`T010`）、Swift 客户端/面板改造（`T012`–`T013`）及 `ImeKeyEvent`/`LlmEngine` 单测（`T016`–`T017`）互不阻塞，可并行推进。

### Implementation Strategy (MVP First)

1. **MVP 闭环**：优先完成 Phase 1 + Phase 2 + Phase 3（`T001`–`T009`），率先交付可独立运行与测试的桌面工作台内置设置页、🎓/`Alt+/` 教学提示区及 `1–5` 分页能力。
2. **增量扩展**：接着完成 Phase 4（`T010`–`T015`）将同一教学引擎与 T 字布局落地到 macOS 系统输入法浮窗，最后执行 Phase 5–6 完成全量回归验证。

### Format Validation

- 全部 20 个任务均严格遵循 `- [ ] TXXX [P?] [US?] 描述 + 文件路径` 清单格式；Setup（T001）与 Foundational（T002–T005）及 Polish（T018–T020）不带 `[US]` 标签，US1/US2/US3 任务均准确标注所属 Story 与精确文件路径。
