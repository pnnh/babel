# Quickstart: Dock 主窗口同屏工作台与混合整句输入验证指南

## 1. 单元与集成测试验证

```bash
./macos/build_and_install_imk.sh
cmake --build /Users/Larry/Projects/pnnh/babel/build/macos --config Debug
ctest --test-dir /Users/Larry/Projects/pnnh/babel/build/macos -C Debug --output-on-failure
```

## 2. 本机手动验真场景

1. **`--daemon` 启动与 Dock 唤醒**：
   - 运行 `./build/macos/bin/Babel --daemon`，确认后台 IPC 启动且主窗口默认不弹出。
   - 点击 macOS Dock 栏 Babel 图标，确认弹出左右双栏工作台主窗口（左侧输入测试台 + 右侧模型设置）。
   - 点击主窗口左上角关闭按钮，确认窗口隐藏但守护进程继续运行，再次点击 Dock 图标可重新唤起。
2. **工作台左侧混合整句输入与 `007` 手动纠偏**：
   - 输入 `wo today bushi very e`，验证无需逐字选词即实时输出规整化展示与慢流中文预览。
   - 输入 `hen`，验证 `1. hen` 置顶同时列出 `2. 很` 等拼音候选；按 `2` 替换为 `很 ` 后继续输入 `bushi`，验证后续拼音正常生效。
   - 按回车确认，验证文本进入已确认输出与历史记录区、剪贴板已同步写入、输入槽清空且窗口保持打开。
3. **全局热键浮窗（`Control+Option+Space`）**：
   - 切换至外部应用按下热键，验证原有 480×480 三段式+竖排候选浮窗正常呼出并在确认后注入粘贴。
4. **系统输入法（IMKit 方案 A 整句缓冲）**：
   - 安装并激活系统输入法后，在文本编辑器输入 `wo today bushi very e`，观察整句停留在 Marked Text 预编辑区、面板上层实时刷新 AI 中文预览、下层提供末尾词 1–9 纠偏，按回车整句上屏。

