# Quickstart 验证指南：移除早期 Demo 浮窗与全局热键回填模块（012-remove-floating-window）

**Branch**: `012-remove-floating-window` | **Date**: 2026-12-04

**Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/012-remove-floating-window/spec.md) | **Contract Delta**: [qml-cpp-session-interface-delta.md](file:///Users/Larry/Projects/pnnh/babel/specs/012-remove-floating-window/contracts/qml-cpp-session-interface-delta.md)

---

## 一、自动化构建与全量单元测试回归

### 1. 构建全量目标

```bash
cmake --build build/macos --parallel 8
```

期望结果：`** BUILD SUCCEEDED **`（`babel_core`、`Babel` 及全部保留测试目标零错误、零因删减遗留引起的链接或头文件报错）。

### 2. 运行全量 CTest 回归测试

```bash
ctest --test-dir build/macos -C Debug --output-on-failure
```

期望结果：所有测试 **100% 通过**，其中重点确认：
- 已无 `GlobalHotkeyTest`、`PasteInjector*Test`、`ManualPasteHintTest`；
- `SessionControllerTest` 全部保留用例（工作台显示/激活、`submitKeystrokes`、`selectCandidate`、翻页与两段式 `Esc`、`confirmWorkbench()` 写剪贴板与历史区、模型切换、投机解码与学习提示重置）全部通过；
- `ModelUnavailableTest` 在模型缺失场景下通过公开工作台 API 正常通过（快流不崩溃、慢流保持 `Idle`）；
- `FastCorrectorTest`、`PinyinLatticeTest`、`IpcProtocolTest` 全部通过。

---

## 二、端到端手工验收场景

### 场景 1：仅呈现主窗口工作台，无独立浮窗与热键响应（`FR-001` / `FR-002` / `FR-007`）
1. 启动 `Babel` 主程序：
   - **预期**：屏幕仅显示 `Babel 混合输入工作台` 主窗口（含“模型设置”切换能力），不存在任何独立浮窗。
2. 在外部应用内按下原全局浮窗快捷键（如 `⌘⌥Space` / `Alt+Space`）：
   - **预期**：无浮窗弹出，不抢占外部应用按键。
3. 关闭主窗口后点击 Dock / 应用图标再次激活：
   - **预期**：主窗口工作台立即重新显示并获得输入焦点。

### 场景 2：主窗口工作台输入、确认复制与“无手动粘贴提示”（`FR-003` / `FR-004` / `FR-005`）
1. 在工作台输入测试内容、按 `1–9` 选词纠偏并等待慢流生成就绪后点击“确认并复制 (Enter)”：
   - **预期**：输出文本成功写入系统剪贴板、记录到下方历史区、输入草稿清空，且界面始终不出现“请手动粘贴”提示条。

### 场景 3：macOS 系统输入法端到端保持一致（`FR-006`）
1. 在外部文本编辑区切换到 `Babel` 系统输入法正常输入、查看候选、选词与上屏：
   - **预期**：即使主窗口关闭隐藏仅留 Daemon 驻留，系统输入法仍正常通过 IPC 收发预览与候选，提交上屏完全正常。
