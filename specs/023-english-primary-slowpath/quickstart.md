# Quickstart: 023 英文主输出、中文次核对与推理取消验证指南

**Feature**: `023-english-primary-slowpath` | **Date**: 2026-12-07

## 1. 编译与 CTest 全量回归

```bash
cmake --build build/macos --config Debug -j
ctest --test-dir build/macos -C Debug --output-on-failure
```

重点测试覆盖：
- `LlmEngineGenerateTest`：在真实 3B 与 7B 模型下验证：
  - 输入 `"I want to develop an system level Input Method Project."`、`wo today bushi very e` 等句子时，主输出均为完整地道英文整句（不丢失主语或谓语），无 `<<<ZH_GLOSS>>>` 泄漏；
  - `includeLearningTip=true` 时 3B 与 7B 均能产出 `英文<<<ZH_GLOSS>>>中文核对` 双段结果；
  - 传入已置位的 `cancelFlag` 时 `generate()` 立即中止并返回空字符串。
- `SessionControllerTest`：
  - 验证默认 `Enter` / `confirmWorkbench(false)` 提交英文、`Alt+Enter` / `confirmWorkbench(true)` 提交中文、未就绪及无中文核对时回退快流、空闲态 `Option+Enter` 透传；
  - 验证全模型档位开关一致性与会话重置/取消防旧回调覆盖。

## 2. 工作台与 macOS IMKit 手工验证

1. 构建或安装 Swift IMKit 前端：
   ```bash
   bash macos/build_and_install_imk.sh --install
   ```
2. 输入 `"I want to develop an system level Input Method Project."`：
   - 主预览显示地道纠错英文（如 `I want to develop a system-level input method project.`），下方 `💡` 行显示简短简体中文核对句；
   - 按 `Enter` 直接上屏英文整句；重打后按 `Option+Enter`（工作台按 `Alt+Enter`）改提交中文核对句。
3. 输入纯拼音/混杂句 `"wo today bu xiang work"` 并在生成一半时快速追加文本或按 `Esc` 清空，确认不卡顿且旧结果不会闪现覆盖新会话。
