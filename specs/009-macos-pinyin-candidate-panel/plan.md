# Implementation Plan: macOS 原生基础拼音候选与光标跟随 Panel

**Branch**: `009-macos-pinyin-candidate-panel`（当前 Git 所在分支为 `main`，以 `specs/009-macos-pinyin-candidate-panel/` 目录隔离 Feature 产物） | **Date**: 2026-11-14 | **Spec**: [spec.md](./spec.md)

**Input**: Feature specification from `/specs/009-macos-pinyin-candidate-panel/spec.md`

## Summary

本特性为《macOS 原生混合输入法演进方案》的 **Phase 2（Step 2）**，在 Feature 008（IMKit Bundle + UDS IPC 骨架）之上交付完整的基础汉语拼音输入法与原生光标跟随候选窗：
1. **后端拼音音节切分与多层次检索**：扩展 `PinyinTrie::queryExactFullPinyin()` 与 `FastCorrector::queryImePinyin()`，支持 410+ 标准汉语拼音音节正向最大匹配切分、`'` 显式分隔、整词精确匹配、多音节贪心组词合成首选、简拼及前缀/首音节候选集，不经英文常用词表短路。
2. **IPC 分页与步进选词状态机**：在 `IpcMessage::KeyDownResponsePayload` 中补充 `candidates`、`pageIndex`、`totalPages`；在 `UnixDomainSocketServer` 中实现支持数字键 `1~9` 选词、空格确认首选、`-`/`=` 翻页（每页 9 项）、步进部分消费拼音、`Backspace` 可逆回退、`Enter` 原始串上屏、`Esc` 取消及修饰键重置透传的状态机，并修复 `babel/main.cpp` 将 `SessionController::fastCorrector()` 实际注入 `UnixDomainSocketServer`。
3. **Swift 原生 AppKit `NSPanel` 候选窗与交互**：新建 `CandidatePanel.swift`（`.borderless` + `.nonactivatingPanel` + `NSVisualEffectView`），通过 `IMKTextInput.attributes(forCharacterIndex:lineHeightRectangle:)` 获取屏幕光标矩形并在多屏及屏幕边缘自适应翻转；同步扩展 `IpcClient.swift` 与 `BabelInputController.swift` 的 UTF-16 `setMarkedText`、提交与隐藏/重置控制。

---

## Technical Context

**Language/Version**:
* 前端：Swift 6.0+（开启 `-strict-concurrency=complete`，macOS SDK，AppKit + InputMethodKit）；
* 后端：C++23（`babel_core` 静态库）；
* 构建：Xcode / CMake 3.29+ / `build_and_install_imk.sh`。

**Primary Dependencies**:
* Apple `InputMethodKit.framework`、`AppKit.framework`、`os.Logger`；
* Qt 6（`QJsonDocument`/`QJsonArray`/`QLocalServer` 等既有依赖）；
* `FastCorrector`、`PinyinTrie`、`RimeDictLoader`（既有快流基础设施）；
* GoogleTest（C++ 单元测试）。

**Storage**:
* 沿用既有本地词库目录 `~/.local/share/babel/dictionaries`（或平台约定目录）与 `dictionary.sqlite3`；
* 候选列表、分页下标与步进选词历史为内存会话态，无新增持久化存储。

**Testing**:
* GoogleTest（`IpcProtocolTest`、`FastCorrectorTest`、`PinyinTrieTest`）；
* Swift IMKit Bundle 编译与签名验证（`./macos/build_and_install_imk.sh`）；
* TextEdit / 系统任意输入框实机端到端验证。

**Target Platform**: macOS（Apple Silicon / Intel，macOS 14.0+）。

**Project Type**: macOS IMKit Input Method Bundle（Swift）+ C++ Daemon / Standalone Qt App。

**Performance Goals**:
* 后端音节切分与候选生成耗时处于毫秒级，保持输入法按键响应跟手流畅；
* 前端 `CandidatePanel` 更新与 `setFrame` 在主线程微秒/毫秒级完成，不抢夺宿主应用焦点。

**Constraints**:
* 绝不破坏既有 `FastCorrector::correct()`、`buildLattice()` 及 `FastCorrectorTest` 既有断言；
* `BabelInputController` 调用 `@MainActor` 组件需完全满足 Swift 6 严格并发检查；
* 未经授权不修改 `QML` 浮窗模式的核心交互。

---

## Constitution Check

*Language (宪章《语言与文档规范》)：本 plan 及同特性 spec/research/data-model/quickstart/contracts/tasks 的说明性文字 MUST 使用简体中文；API/路径/库名等标识符可保留英文。*

**原则 I–VI 逐条核对**：
* **原则 I（显式需求是唯一授权范围）**：工作范围严格聚焦演进规划 Phase 2 明确规定的三大交付物（`NSPanel` 光标跟随候选窗、拼音切分与 `1~9`/空格/`-=` 状态机、Marked Text 渲染与退格编辑）及修复守护进程空 `FastCorrector` 注入问题，未越权提前实现 Phase 3 慢流 AI Ghost Text 预览。
* **原则 II（未决策不得默认）**：所有技术细节（正向最大匹配 410+ 音节表、多音节贪心组词回退、`NSScreen.visibleFrame` 防越界计算、UTF-16 选区计算）均建立在标准汉语拼音规范与 Apple AppKit/IMKit 客观 API 约束之上。
* **原则 III（推荐不是批准）**：按演进规划与既有工程结构实施，不越界改动无关模块。
* **原则 IV（内部细节低摩擦，外部行为高控制）**：`SelectedSegment` 内部结构、`ImeCandidate::matchedLength` 跟踪字段与面板圆角视觉间距属于内部实现细节，对外行为严格契合常见拼音输入法预期。
* **原则 V（最小必要修改与实施边界）**：`PinyinTrie` 与 `FastCorrector` 均通过新增只读方法实现，完全保留现有方法签名及行为，保障既有测试零回归。
* **原则 VI（预授权质量基线）**：边界守卫（Modifier 键透传、越界页码钳制、异常索引忽略、UTF-16 `NSRange` 安全计算）作为质量基线内建，不改变产品语义。

**Gate 结论**：**PASS**。

---

## Project Structure

### Documentation (this feature)

```text
specs/009-macos-pinyin-candidate-panel/
├── spec.md                                              # Phase 2 需求规范
├── plan.md                                              # 本实施计划
├── research.md                                          # 音节切分、步进选词与 NSPanel 坐标调研
├── data-model.md                                        # 扩展载荷与组合会话状态模型
├── quickstart.md                                        # 编译与中文输入实机验证指南
├── tasks.md                                             # 分阶段任务清单
├── checklists/
│   └── requirements.md                                  # 规范质量检查清单
└── contracts/
    └── ipc-candidate-protocol-contract.md               # Phase 2 IPC 候选分页与重置契约
```

### Source Code (repository root)

```text
# 1. Swift 原生输入法前端
macos/BabelInputMethod/
├── CandidatePanel.swift                                 # [新增] 原生非激活 NSPanel 毛玻璃候选浮窗
├── BabelInputController.swift                           # [更新] 光标坐标读取、Marked Text 与隐藏控制
└── IpcClient.swift                                      # [更新] 解析候选分页字段、新增 sendReset()

# 2. C++ 后端核心逻辑
babel/
├── main.cpp                                             # [更新] 守护进程传入 sessionController.fastCorrector()
└── src/
    ├── session/SessionController.h                      # [更新] m_fastCorrector 改为 shared_ptr 并暴露访问器
    ├── fastpath/PinyinTrie.h/.cpp                       # [更新] 新增 queryExactFullPinyin()
    ├── fastpath/FastCorrector.h/.cpp                    # [更新] 新增 queryImePinyin() 与音节切分器
    └── ipc/
        ├── IpcMessage.h/.cpp                            # [更新] 扩展 KeyDownResponsePayload 候选与页码字段
        └── UnixDomainSocketServer.h/.cpp                # [更新] 完整拼音分页选词与步进回退状态机

# 3. 单元测试
tests/ipc/IpcProtocolTest.cpp                            # [更新] 覆盖切分查询、分页序列化与完整按键状态机
```

---

## 阶段实施里程碑

1. **里程碑 1 (M1)**：完成 Spec Kit Phase 2 全套文档归档与演进文档状态同步。
2. **里程碑 2 (M2)**：完成 `PinyinTrie::queryExactFullPinyin`、`FastCorrector::queryImePinyin` 音节切分及词库装配修复（`SessionController` + `main.cpp`）。
3. **里程碑 3 (M3)**：完成 `IpcMessage` 与 `UnixDomainSocketServer` 分页及步进选词状态机，并补全 `IpcProtocolTest` 单元测试。
4. **里程碑 4 (M4)**：完成 Swift `CandidatePanel`、`IpcClient` 与 `BabelInputController` 集成。
5. **里程碑 5 (M5)**：通过 `build_and_install_imk.sh` 与 `cmake/ctest` 全量校验与实机回归确认。

