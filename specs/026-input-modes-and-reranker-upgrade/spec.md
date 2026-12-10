# Feature Specification: 三态输入模式切换、按应用隔离与 1.5B 重排模型优先

**Feature Branch**: `026-input-modes-and-reranker-upgrade`

**Created**: 2026-12-10

**Status**: Draft

**Input**: 用户确认以下需求与设计约束：
1. 实现三种工作流输入模式并统一通过跨平台快捷键 `Alt+\`（macOS 为 `Option+\`）按固定顺序循环切换：`纯英文 (DirectEnglish) → 字词 (Word) → 整句 (Sentence) → 纯英文 (DirectEnglish)`；
2. 首次启动或新接入应用的默认模式为 **字词模式（`Word`）**，且模式状态仅在会话运行期按应用标识（`clientAppId` + 独立 `"workbench"`）隔离保持，不跨重启持久化；
3. **字词模式**：面向传统字词混输手感，`1–5` / `Tab` 立即提交选中候选并清空调词前编辑区；`Space` 或非翻页标点将当前原始输入连同空格/标点直接上屏且绝不自动替换中文候选；关闭慢流整句推理与教学提示，系统浮窗收拢为紧凑竖排 1–5 候选条；维护按轨道/窗口隔离且随 `Enter`/切模式/`Reset` 立即清空的轻量滚动前文缓冲（最近 64 字符），专供统计重排与神经重排；
4. **整句模式**：完整保留现有中英混输 + 快/慢流 AI 英文整句译写 + 中文核对与按需教学提示能力；当存在未上屏内容时通过 `Alt+\` 切出整句模式，按与 `Enter` 相同的口径（慢流就绪交英文主句，否则回退快流）直接提交上屏；
5. **纯英文模式**：macOS IMKit 前端除 `Option+\` 以外的所有按键全部本地零 IPC 直接短路透传（`return false`），保障 IDE 代码补全与游戏按键零延迟、零弹窗干扰；
6. **macOS 系统输入法 HUD 与菜单**：切入窗口（`activateServer`）及手动按 `Alt+\` 切换模式时均弹出轻量非激活 HUD（`0.8s` 自动隐藏），输入法菜单展示三态勾选列表支持鼠标切换；QML 调试工作台顶部提供独立三态模式切换胶囊；
7. **神经重排模型升级**：优先自动发现并加载 `qwen2.5-1.5b-instruct-q4_k_m.gguf`，向下兼容并自动回退至既有 `qwen2.5-0.5b-instruct-q4_k_m.gguf`。

**语言（宪章《语言与文档规范》）**：本规格说明书全部说明文字均使用简体中文；代码标识、路径与协议字段保持英文。

---

## User Scenarios & Testing *(mandatory)*

### User Story 1 - `Alt+\` 三态循环切换与按应用/工作台隔离 (Priority: P1)

作为在终端、IDE、聊天工具和 Babel 调试工作台之间频繁切换的桌面用户，我希望用跨平台一致的 `Alt+\`（macOS `Option+\`）按 `纯英文 → 字词 → 整句 → 纯英文` 顺序在三种模式间切换，且不同应用之间、以及系统输入法与 QML 调试工作台之间的模式互不串扰。

**Why this priority**: 模式枚举、按键跨平台映射与按应用隔离表是整个三态架构的基础底座，所有前端与会话行为均依赖它正确运行。

**Independent Test**: 通过 `SessionControllerTest` 与 `IpcProtocolTest` 验证：新应用默认为 `Word`；针对 `com.microsoft.VSCode` 连续按 `Alt+\` 严格按 `Word → Sentence → DirectEnglish → Word` 推进，同时 `com.tencent.xinWeChat` 与 `workbench` 模式保持各自独立状态；macOS `keyCode=42`、Windows `0xDC`、Linux `0x005C` 均映射为 `ImeKey::Backslash`。

**Acceptance Scenarios**:

1. **Given** 守护进程刚启动且尚未切换过任何模式，**When** 查询工作台或任意新接入应用的初始输入模式，**Then** 均为 `Word`（字词模式）。
2. **Given** 在应用 A（如 VS Code）按下 `Option+\`，在应用 B（如微信）未做任何切换，同时在 QML 工作台切换到 `Sentence`，**When** 再次分别查询 A、B 与工作台当前模式，**Then** 三者彼此完全独立，修改工作台模式不会影响任意外部应用。
3. **Given** 在预编辑态或纯英文直通态下按下 `Alt+\`（且无 Ctrl/Meta 修饰），**When** 系统前端或守护进程处理该按键，**Then** 必须无条件拦截执行模式循环并反馈 `modeChanged=true` 与最新 `inputMode`。

---

### User Story 2 - 字词模式选词即上屏、空格直出原文与滚动前文隔离 (Priority: P1)

作为在日常轻量聊天或中英夹杂短语输入场景下使用默认“字词模式”的用户，我希望候选框给出准确的中文与英文补全提示，按 `1–5` 或 `Tab` 立即把目标词上屏，而直接按 `Space` 或标点时只把原始输入连同空格/标点直接上屏；同时不启动慢流大模型整句改写，但在连续选词过程中由统计重排与神经重排结合前文词序优化候选顺序，并在切换焦点或换行发送后自动清空前文上下文。

**Why this priority**: 字词模式是用户确认的首次启动默认模式，必须做到零延迟跟手、空格绝不误上屏中文候选，且绝不发生多窗口前文串扰。

**Independent Test**: 在 `Word` 模式下输入拼音前缀后分别验证 `1–5`/`Tab` 提交目标词并清空预编辑、输入英文前缀按 `Space` 或标点直接提交 `原文 + 分隔符`、连续选词使 `m_imeRollingContext` 积累有效前文并在 `Enter`/`Reset`/切模式后立即清空，且全程不触发慢流防抖任务。

**Acceptance Scenarios**:

1. **Given** 当前为 `Word` 模式并输入 `ni`，**When** 按 `1` 或 `Tab`，**Then** 立即触发 `COMMIT_TEXT` 将第 1 候选（如 `你`）上屏并清空预编辑串，同时不触发任何慢流整句生成。
2. **Given** 当前为 `Word` 模式并输入 `ip` 或 `ai`，**When** 直接按下 `Space`（或 `,`/`.`）未按 `Tab`/`1–5`，**Then** 立即触发 `COMMIT_TEXT` 输出 `ip `（或 `ai,`）并清空预编辑，绝不误替换为汉字。
3. **Given** 用户在字词模式下连续选词积累了滚动前文，**When** 触发 `Reset`（如 macOS 失焦 `deactivateServer`）、按 `Enter` 或切换模式，**Then** 对应滚动前文缓冲立即清空，下一焦点窗口从干净状态起步。

---

### User Story 3 - 整句模式安全切出直投、纯英文零延迟短路与 1.5B 重排模型优先 (Priority: P1)

作为在编码/游戏场景切换纯英文或在整句模式临时切出的用户，我希望：
1. 在整句模式已输入内容时按 `Alt+\` 切至纯英文，当前草稿（慢流就绪则为英文主句，否则回退快流）直接提交上屏避免文字丢失；
2. 切到 `DirectEnglish` 后所有普通按键与功能键在前端就地短路放行，不影响 IDE 智能补全与游戏按键；
3. 本地模型目录同时存在 `1.5B` 与 `0.5B` 时优先采用 `1.5B` 神经重排，仅存在 `0.5B` 时无缝向下兼容。

**Why this priority**: 直接保障编码/游戏场景零卡顿与整句草稿不丢字，并落地用户确认的 `1.5B` 重排模型升级策略。

**Acceptance Scenarios**:

1. **Given** 处于 `Sentence` 模式，慢流已输出 `Ready` 英文主句（或尚未就绪仅存在快流文本），**When** 按下 `Alt+\` 切入 `DirectEnglish`，**Then** 先将与 `Enter` 一致的文本通过 `COMMIT_TEXT` 提交（工作台同步写入历史与剪贴板），同时把模式切换为 `DirectEnglish`。
2. **Given** macOS IMKit 当前缓存为 `DirectEnglish`，**When** 敲击除 `Option+\` 以外的任意按键（如字母、空格、方向键、IDE 触发键），**Then** 前端直接返回 `false` 透传，不发 `KEY_DOWN` IPC、不创建 `markedText`、不弹出候选窗。
3. **Given** 本地 `~/.local/models/` 同时存在 `qwen2.5-1.5b-instruct-q4_k_m.gguf` 与 `qwen2.5-0.5b-instruct-q4_k_m.gguf`，**When** 调用 `ModelPaths::resolveRerankerModelFilePath()`，**Then** 优先解析到 `1.5B`；若仅存在 `0.5B`，则回退解析到 `0.5B`。

---

## Functional Requirements *(mandatory)*

- **FR-001（三态枚举与严格顺序）**: 新增 `InputMode { DirectEnglish, Word, Sentence }`，按 `Alt+\` 循环顺序严格为 `DirectEnglish → Word → Sentence → DirectEnglish`，首次启动默认 `Word`，运行期不持久化。
- **FR-002（跨平台 `Alt+\` 按键映射）**: `ImeKey` 新增 `Backslash`，统一适配 macOS (`keyCode=42`)、Windows (`VK_OEM_5=0xDC`) 与 Linux (`XK_backslash=0x005C`)；无论是否处于预编辑态或直通态，`Alt+\` 均具有最高处理优先级。
- **FR-003（IPC 与多应用隔离）**: IPC 协议扩展 `SYNC_MODE` 消息及 `clientAppId` / `inputMode` / `modeChanged` 字段，Daemon 侧按 `clientAppId` 维护独立模式表，工作台使用 `"workbench"` 轨道与所有外部应用彻底隔离。
- **FR-004（字词模式交互与隔离滚动上下文）**: 字词模式下 `1–5`/`Tab` 选词即上屏，`Space`/标点直出原文+符号；禁用慢流整句生成与教学提示；系统输入法与工作台分别维护最多 64 字符滚动前文，并在 `Reset`、`Enter`、切模式时清空。
- **FR-005（整句切出安全提交）**: 从 `Sentence` 切出且存在未提交内容时，按 `resolveCurrentImePreviewText(false)` / `confirmWorkbench(false)` 语义立即提交。
- **FR-006（前端零开销短路与可视化 HUD/菜单/胶囊）**: macOS IMKit 在 `DirectEnglish` 模式对非 `Option+\` 击键本地直接透传；在 `activateServer`（每次激活）与 `Alt+\` 切换时显示 `0.8s` 自动隐藏的非激活模式 HUD；系统菜单栏与 QML 工作台顶部均可直观查看与切换三模式；`Word` 模式下浮窗与工作台自动隐去慢流预览与教学区。
- **FR-007（1.5B 重排优先与 0.5B 兼容）**: `ModelPaths::kRerankerModelFileName` 升级为 `qwen2.5-1.5b-instruct-q4_k_m.gguf`，新增 `kLegacyRerankerModelFileName = "qwen2.5-0.5b-instruct-q4_k_m.gguf"`，环境变量未覆盖时按 `1.5B` → `0.5B` → 默认 `1.5B` 路径解析。
