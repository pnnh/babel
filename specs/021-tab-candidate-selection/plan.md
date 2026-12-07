# Implementation Plan: Tab 候选首项确认与移除分隔符隐式直出

**Branch**: `021-tab-candidate-selection` | **Date**: 2026-12-07 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/021-tab-candidate-selection/spec.md)

**Input**: Feature specification from `/specs/021-tab-candidate-selection/spec.md`

## Summary

本计划落实两项交互与快流简化：
1. **彻底移除全部空格与标点隐式自动直出**：删除 `FastCorrectorOptions::autoResolveUnambiguous`、`PinyinLatticeCell::autoResolvedSurface`、`SessionController::autoResolveUnambiguousEnabled`（含 QSettings 持久化与小鹤/国罗方案联动逻辑）及 `SettingsPanel.qml` 对应 UI 开关，使所有输入方案在空格与标点后一律保持纯分词原文。
2. **新增 `Tab` 键确认当前页第 1 候选**：在 IMKit `SessionController::handleImeKeyDown`（处理 `keyCode == 48` 且校验未按 Shift 修饰位 `1 << 17`）与 QML 工作台 `Main.qml`（候选非空且 `Qt.NoModifier` 下拦截 `Qt.Key_Tab`）两侧统一复用现有 `selectCandidate(1)`（严格等同于按数字 `1`，不自动追加空格）；空闲态按 `Tab` 透传宿主，无候选/已收起候选态消费无操作。

## Technical Context

**Language/Version**: C++23 / Qt 6 (QML, Core, Quick) / Swift 6 (macOS IMKit 宿主仅只读验证，本特性无需改动)
**Primary Dependencies**: Qt 6、`spdlog`、GoogleTest (`gtest`)
**Storage**: `QSettings` INI（`inputSchemes` 组停止读写已废弃的 `autoResolveUnambiguous` 与 `autoResolveUserTouched` 键）
**Testing**: CTest / GoogleTest (`FastCorrectorTest`、`FastCorrectorRealDictionaryPerformanceTest`、`SessionControllerTest`)
**Target Platform**: macOS（IMKit 全局输入法 + Qt Quick 桌面工作台）
**Project Type**: 桌面混合输入法与 C++ 快慢流引擎
**Performance Goals**: 保持现有 `FastCorrector::buildLattice` 真实词库 `< 2ms` 与 `handleImeKeyDown` 响应 `< 5ms` 基线，无新增耗时操作
**Constraints**: 遵循 `AGENTS.md` 与 `.specify/memory/constitution.md` 原则 I–VI：仅改授权范围，不修改未授权交互语义
**Scale/Scope**: 涉及 7 个核心源码/UI 文件、3 个测试文件及 1 个用户文档（`README.md`）

## Constitution Check

*GATE: Must pass before Phase 0 research. Re-check after Phase 1 design.*

*Language (宪章《语言与文档规范》)：本 plan 及同特性 research/data-model/quickstart 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

对照 `.specify/memory/constitution.md` 原则 I–VI 逐条核对：
- **原则 I（显式需求是唯一授权范围）**：全部改动严格对应用户本轮明确确认的三项需求（移除空格/标点隐式直出及配置 + 新增 `Tab` 选第 1 候选严格等同按 `1` + 空态透传/无候选消费无操作/`Shift+Tab` 不选词），所有未授权扩充（空格选词、选词后补空格、大写保护规则、Space/Tab 切换配置）已列入 `spec.md` 的 `Out of Scope`。
- **原则 II（未决策不得默认，Assumption 不得充当决策）**：所有影响外部可观察行为的边界均已由用户确认或显式批准默认值（1=A、2=同意一并删除、3=接受默认），零未决 `[NEEDS CLARIFICATION]`。
- **原则 III（推荐不是批准）**：所有设计决策均直接引用用户已确认回复。
- **原则 IV（内部细节低摩擦，外部行为高控制）**：`buildLatticeCell` 移除第 4 参数 `allowAutoResolve`、清理私有成员及更新内部单测断言属纯内部实现（不改变公共需求契约），单行记录于下。
- **原则 V（最小必要修改与实施边界）**：仅触碰存在 `autoResolve*` 引用及需接管 `Tab` 键的文件，不触碰无关模块、Swift 客户端或慢流逻辑。
- **原则 VI（预授权质量基线不得发明产品语义）**：为新增 `Tab` 逻辑补充对应 GoogleTest 单元测试，不放宽已有不相关断言。

**判定程序（(a)–(e) 检查）**：
- 本阶段无任何用户未显式指定且触发 (a)–(e) 为“是”的事项。
- 内部实现细节（原则 IV 单行记录）：在 `FastCorrector::buildLatticeCell` 中删除 `allowAutoResolve` 形参及其传参调用点；在 `SessionController.cpp` 定义 `constexpr int kShiftMask = 1 << 17;` 与既有的 `kControlMask`/`kOptionMask`/`kCommandMask` 并列。

## Project Structure

### Documentation (this feature)

```text
specs/021-tab-candidate-selection/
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
babel/
├── src/
│   ├── fastpath/
│   │   ├── FastCorrector.h          # 移除 FastCorrectorOptions::autoResolveUnambiguous 与 allowAutoResolve 形参
│   │   ├── FastCorrector.cpp        # 移除 autoResolvedSurface 赋值与 allowAutoResolve 判定逻辑
│   │   └── PinyinLattice.h          # 移除 PinyinLatticeCell::autoResolvedSurface，简化 effectiveSurface()
│   └── session/
│       ├── SessionController.h      # 移除 autoResolveUnambiguousEnabled Q_PROPERTY、方法及私有状态
│       └── SessionController.cpp    # 移除 autoResolve* 逻辑与联动；handleImeKeyDown 新增 keyCode==48 Tab 处理
└── content/
    ├── SettingsPanel.qml            # 删除“无歧义编码自动转写”开关控件 Row
    └── Main.qml                     # Keys.onPressed 在候选非空且 Qt.NoModifier 时拦截 Qt.Key_Tab 调用 selectCandidate(1)

tests/
├── fastpath/
│   ├── FastCorrectorTest.cpp                          # 更新原直出测试为验证空格/标点保持原文本
│   └── FastCorrectorRealDictionaryPerformanceTest.cpp # 更新真实词库测试移除 autoResolvedSurface 断言
└── session/
    └── SessionControllerTest.cpp                      # 更新方案配置与工作台测试；新增 IMKit Tab 完整单元测试

README.md                                              # 同步更新 L53/L163 按键与特性说明（移除自动转写，补充 Tab 选首项）
```

**Structure Decision**: 沿用既有 `babel/src/{fastpath,session}`、`babel/content/`、`tests/{fastpath,session}` 布局，不新增模块或目录。

## Implementation Phases

### 阶段 1：移除快流与设置层分隔符隐式直出
1. 修改 `babel/src/fastpath/PinyinLattice.h`：移除 `autoResolvedSurface` 成员并简化 `effectiveSurface()`。
2. 修改 `babel/src/fastpath/FastCorrector.h` 与 `FastCorrector.cpp`：删除 `autoResolveUnambiguous` 字段、`allowAutoResolve` 参数及对应赋值分支，同步更新注释。
3. 修改 `babel/src/session/SessionController.h` 与 `SessionController.cpp`：删除 `autoResolveUnambiguousEnabled` 属性、getter/setter、QSettings 读写（旧键不再读写）及开关小鹤/国罗时的自动开启逻辑。
4. 修改 `babel/content/SettingsPanel.qml`：移除“无歧义编码自动转写”开关 `Row`。

### 阶段 2：新增 IMKit 与 QML 工作台 `Tab` 选中第 1 候选
1. 修改 `babel/src/session/SessionController.cpp` 的 `handleImeKeyDown`：
   - 定义 `constexpr int kShiftMask = 1 << 17;`；
   - 在非空组字态下（`keyCode == 53/36/76/51/49` 同级区域）拦截 `keyCode == 48`（`Tab`）：
     - 若 `(modifiers & kShiftMask) == 0` 且 `activeCandidateCell() != nullptr`，调用 `selectCandidate(1)`；
     - 无论是否选词，均返回 `finishWithLog(buildImePreeditResponse())`（消费按键，不插入字符也不打断预编辑）。
   - 空闲态（`m_imeComposingText.empty()`）保持原分支自然返回 `consumed = false`。
2. 修改 `babel/content/Main.qml` 的 `Keys.onPressed`：
   - 在 `SessionController.currentCandidates.length > 0 && event.modifiers === Qt.NoModifier` 分支内新增 `else if (event.key === Qt.Key_Tab)`：`event.accepted = true; SessionController.selectCandidate(1);`。

### 阶段 3：更新与补充测试及文档
1. 更新 `tests/fastpath/FastCorrectorTest.cpp` 与 `tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp`，清理已删字段并校验纯分词原词保留。
2. 更新 `tests/session/SessionControllerTest.cpp`，移除对 `autoResolveUnambiguousEnabled` 和空格自动直出的旧断言，新增覆盖 `Tab` 选第 1 候选（全拼/英文/国罗/小鹤）、翻页后 `Tab`、空态透传、Esc 后/无候选消费无操作与 `Shift+Tab` 保护的测试。
3. 同步更新根目录 [README.md](file:///Users/Larry/Projects/pnnh/babel/README.md) 中关于按键与无歧义转写的描述。

## Complexity Tracking

> 本方案做减法并复用现有 `selectCandidate(1)` 路径，无任何新增架构复杂度或宪章偏离，无需记录例外。
