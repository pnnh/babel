# Implementation Plan: 桌面工作台设置页分离、系统输入法 T 字布局与按需教学提示面板

**Branch**: `024-ui-redesign-and-teaching-panel` | **Date**: 2026-12-07 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/024-ui-redesign-and-teaching-panel/spec.md)

**Input**: Feature specification from `/specs/024-ui-redesign-and-teaching-panel/spec.md`

---

## Summary

本计划将 Babel 第二期 UI 与教学提示架构升级落地至桌面工作台（Qt QML）与系统输入法（macOS IMKit AppKit）及共享 C++ 核心控制器中：
1. **桌面工作台内置设置与右栏重构**：在 [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml) 顶部右上角新增 ⚙️ 图标，复用既有 `SessionController.openSettings()` / `closeSettings()` 在同一窗口内切换独立 [SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml)（`embeddedMode: false` 显示「返回」按钮）；原右侧常驻设置区域改造为默认隐藏的按需「教学提示」面板。
2. **按需教学提示全链路与非阻塞中止**：`LlmEngine` 新增 `generateTeachingTip(...)` 复用既有 `m_generateMutex` 与协作式 `cancelFlag`；`SessionController` 管理 `TeachingTipState`（`Idle` / `Generating` / `Ready` / `Error`）、代际防过期版本号与 `3B` 提示；慢流 `Ready` 后在主句旁展示 🎓 按钮，点击 🎓 或按 `Alt+/` 展开/触发生成，再按 `Alt+/` 收起；慢流未就绪时按 `Alt+/` 无效；任何新输入、选词纠偏、提交或重置立即置位取消并丢弃未完成推理。
3. **系统输入法 T 字布局与 IPC 扩展**：将 `kImeCandidatePageSize` 由 `9` 改为 `5`；[CandidatePanel.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/CandidatePanel.swift) 重构为「上栏英文主输出+中文核对+🎓 按钮 / 下左竖排 5 项候选 / 下右按需教学提示」T 字两列布局；IPC 协议新增 `REQUEST_TEACHING_TIP` 与 `teachingTip` / `teachingState` / `teachingVisible` 字段并扩展 120ms 轮询至 `teachingState == "Generating"`；[ImeKeyEvent](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/ImeKeyEvent.h) 统一三平台 `Alt+/` 按键映射。

---

## Technical Context

**Language/Version**: C++20（核心引擎与控制器）、Qt 6.12 QML/Quick（桌面工作台）、Swift 6 + AppKit / InputMethodKit（macOS 系统输入法）
**Primary Dependencies**: Qt6 (`Core`, `Qml`, `Quick`, `Network`)、llama.cpp（既有 `LlmEngine` 单模型进程内推理）、spdlog、GoogleTest、AppKit (`NSPanel`, `NSStackView`, `NSButton`)
**Storage**: 无新增持久化存储；教学提示随输入会话临时存活、随提交/重置立即作废
**Testing**: GoogleTest / CTest（139+ C++ 用例，本地无网络运行，真实 GGUF 集成验证可选）、macOS Swift `xcodebuild`（`bash macos/build_and_install_imk.sh`）
**Target Platform**: macOS 为当前完整 UI 验证平台（Qt 工作台 + IMKit 浮窗）；Windows (`VK_OEM_2`) 与 Linux (`XK_slash`) 同步完成 `ImeKeyEvent` 键码适配层与单测
**Project Type**: 跨平台桌面应用 + 原生系统输入法后台守护与前端
**Performance Goals**: 常规输入期间 0 次教学推理；教学中止耗时 < 1 token 解码周期且 UI 主线程零等待；IMKit `REQUEST_TEACHING_TIP` 同步回包 < 5ms，结果通过既有 120ms 轮询平滑呈现
**Constraints**: 不加载第二个 LLM 模型，完全复用单一已加载 `LlmEngine` 实例与 `m_generateMutex`；`.nonactivatingPanel` 内 🎓 点击绝不能抢占宿主焦点
**Scale/Scope**: 涉及 8 个 C++ 头文件/源文件、1 个 QML 页面、3 个 Swift IMKit 文件及 4 个测试文件

---

## Constitution Check

*GATE: 对照 `.specify/memory/constitution.md` (v2.0.0) 原则 I–VI 与《判定程序》(a)–(e) 逐项核查：*

- **原则 I（显式需求是唯一授权范围）**: ✅ PASS。所有改动均直接对应用户两轮需求描述及已确认的 5 项编号决策（仅留中文核对与 `Alt+Enter`、候选每页 5 项、默认隐藏 + 🎓 + `Alt+/`、全档位可用 + 3B 提示、内置设置页切换）。Out of Scope 已显式排除快流排序重构、独立弹窗及教学历史保存。
- **原则 II（未决策不得默认，Assumption 不得充当决策）**: ✅ PASS。三项客观事实（复用 `settingsVisible`/`SettingsPanel` 返回按钮、共用 `kImeCandidatePageSize`、共用 `m_generateMutex`）均源自现有源码与已批准选项，未偷渡未决策外部策略。
- **原则 III（推荐不是批准）**: ✅ PASS。无未批准推荐项被直接作为定案。
- **原则 IV（内部细节低摩擦，外部行为高控制）**: ✅ PASS。按《判定程序》(a)–(e) 检查：
  - 教学提示默认展开态（收起）、触发按钮（🎓）、快捷键（`Alt+/`）及未就绪行为、每页候选数（5）、设置页面切换方式均由用户显式指定；
  - 以下纯内部细节均在 `all (a)-(e) == No` 范围内由 Agent 自主决策：
    - `TeachingTipState` 内部状态枚举与 `m_teachingGenerationId` 防过期版本号机制；
    - 相同草稿重复展开时基于 `m_teachingCacheKey` 的会话内内存缓存复用；
    - 教学 Prompt 格式、输出最大 token 预算（~150 tokens）与 `Error` 内部兜底提示；
    - IPC JSON 新增字段命名（`teachingTip` / `teachingState` / `teachingVisible`）及消息类型 `REQUEST_TEACHING_TIP`。
- **原则 V（最小必要修改与实施边界）**: ✅ PASS。所有修改集中在 UI 排版、教学提示状态机、IPC 协议增量、键码映射及对应测试。注意：`kImeCandidatePageSize` 从 `9` 改为 `5` 属于已授权的行为变化，需在实施时同步更新 [SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp#L510) 与 [IpcProtocolTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/ipc/IpcProtocolTest.cpp#L143) 中期待单页 `9` 项的旧分页测试断言（从 `9` 更新为 `5` 并验证分页切页正确性）。
- **原则 VI（预授权质量基线不得发明产品语义）**: ✅ PASS。为新增公共接口 `LlmEngine::generateTeachingTip`、`SessionController::toggleTeachingTip`、`REQUEST_TEACHING_TIP` 解析与 `ImeKey::Slash` 补充完备输入校验与单元测试。
- **语言与文档规范**: ✅ PASS。全部 Spec Kit 文档均采用简体中文，技术标识符保持英文。

---

## Project Structure

### Documentation (this feature)

```text
specs/024-ui-redesign-and-teaching-panel/
├── spec.md              # 需求规格说明（简体中文）
├── checklists/
│   └── requirements.md  # 需求质量检查清单
├── research.md          # Phase 0 技术调研与架构决策
├── data-model.md        # Phase 1 状态机、QML 属性、IPC 与键码契约
├── quickstart.md        # 构建、自动化测试与双前端手工验收指引
├── plan.md              # 本实现计划文件
└── tasks.md             # 待后续 /speckit-tasks 生成
```

### Source Code Impact (规划精确触碰清单)

```text
babel/
├── content/
│   └── Main.qml                           # 右上角 ⚙️ 切换内置 SettingsPanel；原右栏改为按需教学面板；慢流 Ready 🎓 按钮；Alt+/ 快捷键；1–5 候选提示与数字键上限
└── src/
    ├── session/
    │   ├── OutputPreviewTypes.h           # 新增 TeachingTipState 枚举
    │   ├── ImeKeyEvent.h                  # 新增 ImeKey::Slash
    │   ├── ImeKeyEvent.cpp                # 三平台 keyCode=44 / VK_OEM_2 / XK_slash 映射至 ImeKey::Slash
    │   ├── SessionController.h            # kImeCandidatePageSize=5；新增 teaching* 属性、toggleTeachingTip()/closeTeachingTip() 槽及 cancellation/cache 状态
    │   └── SessionController.cpp          # 实现教学状态机、后台异步调度、协作中止/失效清理、Alt+/ 分发、3B 模型判断
    ├── slowpath/
    │   ├── LlmEngine.h                    # 声明 generateTeachingTip(...)
    │   └── LlmEngine.cpp                  # 实现教学提示 Prompt 构建与 cancelFlag 协作中断推理
    └── ipc/
        ├── IpcMessage.h                   # 新增 MessageType::RequestTeachingTip；KeyDownResponsePayload 扩展 teachingTip/teachingState/teachingVisible
        ├── IpcMessage.cpp                 # 序列化/反序列化新增消息类型与字段（同步更新单页最多 5 项注释）
        ├── UnixDomainSocketServer.h       # 无需新增复杂状态，仅确认 kCandidatePageSize 自动跟踪 5；声明 toggleTeachingTip 转发方法（若按模块拆分）
        └── UnixDomainSocketServer.cpp     # 处理 MessageType::RequestTeachingTip 并转发至 SessionController

macos/BabelInputMethod/
├── IpcClient.swift                        # KeyDownResult 扩展 teaching* 字段；新增 requestTeachingTip()
├── CandidatePanel.swift                   # T 字布局重构（上栏+🎓按钮 / 下左竖排 5 项候选 / 下右按需教学面板）及按钮回调
└── BabelInputController.swift             # 放行预编辑态 Option+keyCode 44；绑定 🎓 点击回调；扩展 120ms 轮询条件覆盖 teachingState == "Generating"

tests/
├── session/
│   ├── ImeKeyEventTest.cpp                # 补充 macOS keyCode=44、Win VK_OEM_2、Linux XK_slash + Alt 映射单元测试
│   └── SessionControllerTest.cpp          # 旧单页 9 项断言更新为 5 项；新增 5 项分页测试、教学状态机/未就绪 Alt+/ 无效/取消作废/缓存复用/3B 提示测试
├── ipc/
│   └── IpcProtocolTest.cpp                # 旧单页 9 项断言更新为 5 项；新增 REQUEST_TEACHING_TIP 与 teaching* 字段序列化/服务器联调测试
└── slowpath/
    └── LlmEngineGenerateTest.cpp          # 新增 generateTeachingTip 单元测试与本地真实模型教学生成/取消测试
```

**Structure Decision**: 完全沿用既有分层架构（`slowpath` 专注单模型 LLM 推理与取消、`session` 持有共享会话状态机与平台无关按键抽象、`ipc` 负责帧编解码、`babel/content` 与 `macos/BabelInputMethod` 分别负责各自前端渲染与交互），不引入任何新依赖或额外进程。

---

## Complexity Tracking

> 无宪法原则违规需要额外审批；全部设计决策均落在既有组件架构与用户显式授权范围内。
