# Quickstart: 022 系统输入法句中编辑与 Stale 同步验证指南

**Feature**: `022-ime-cursor-editing-and-stale-sync` | **Date**: 2026-12-07

## 1. 编译与 CTest 回归

```bash
cmake --build build/macos --config Debug -j
ctest --test-dir build/macos -C Debug --output-on-failure
```

重点验证新增与既有测试目标：
- `IpcProtocolTest`：校验 `KeyDownResponsePayload` 新增 `cursorPosition` 字段在 `KEY_DOWN` 与 `POLL_PREVIEW` 中序列化/默认回退正确。
- `SessionControllerTest`：
  - 验证句中 `Left` / `Right` / `Option+Left` / `Option+Right` / `Home` / `End` / `Backspace` / `ForwardDelete` / 句中插入与改词 / 跨词回跳重弹候选 / 两侧 `manualOverride` 保留 / 句中 `Enter` 提交整句；
  - 验证空闲态上述键位全部返回 `consumed == false` 透传；
  - 验证 macOS（`keyCode`）、Windows（VK）与 Linux（Keysym）按键翻译器映射准确；
  - 验证 `Stale` 状态下 `pollImePreview()` 返回 `"Stale"` 状态且后台生成结束后自动推进至 `"Ready"` 并更新 `previewText` / `learningTip`。

## 2. macOS 宿主应用端到端手工验证

1. 按既有流程构建并安装输入法 Stub：
   ```bash
   bash macos/build_and_install_imk.sh --install
   ```
2. **验证 Stale 慢流同步**：
   - 在文本编辑器中切换至 Babel 输入 `meiyou chifan ye e`，停顿片刻待浮窗出现第 1 轮英文学习提示；
   - 继续追加 ` wei shenme` 并停顿，观察系统输入法浮窗与桌面工作台最终显示完全一致的第 2 轮译写与英文学习提示。
3. **验证句中光标与编辑**：
   - 续上句，按 `←` 或 `Option+←` 将下划线内的系统光标移回 `ye` 与 `e` 之间，输入 `bu `；确认左右已选字保留，宿主光标与预编辑同步更新，而浮窗位置稳固停留在句首不晃动。
   - 再用 `←` 退回已写词元，确认候选框重新弹出；测试 `Home`/`End` 与 `Fn+Backspace`（向前删字），最后在句中按 `Enter` 确认整句上屏。
