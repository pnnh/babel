# Quickstart: macOS 原生基础拼音候选与光标跟随 Panel

**Feature**: `009-macos-pinyin-candidate-panel` | **Date**: 2026-11-14

---

## 1. 编译 C++ 后端并运行单元测试

```bash
# 1. 编译 Qt 主程序（含守护进程）及单元测试目标
cmake --build build/macos --target Babel IpcProtocolTest FastCorrectorTest PinyinTrieTest

# 2. 运行快流与 IPC 状态机单元测试
ctest --test-dir build/macos -R "IpcProtocolTest|FastCorrectorTest|PinyinTrieTest" -C Debug --output-on-failure
```

---

## 2. 构建并安装 Swift IMKit 输入法 Bundle

```bash
# 重新生成图标、编译 Swift 6 输入法前端并安装到系统目录
sudo ./macos/build_and_install_imk.sh --install-system
```

*若刚刚升级新版本或替换了二进制，请切换一次输入源（如切到 ABC 再切回 `Babel 拼音`）或按需注销重登以重载 `Babel` 输入法进程。*

---

## 3. 端到端中文拼音打字验证

### 步骤 1：启动后台守护进程
```bash
./build/macos/bin/Babel --daemon
```
确认控制台或 `~/.local/state/babel/daemon.log` 显示已加载词库并监听 `$HOME/.local/run/babel.sock`。

### 步骤 2：打字与光标跟随验证
在 TextEdit / 备忘录 / 浏览器中切换到 `Babel 拼音`：
1. 输入 `nihao`：
   * 光标处出现下划线预编辑文本 `ni hao`；
   * 光标下方紧贴弹出毛玻璃 `1~9` 横向候选窗（不抢占窗口焦点）。
2. 按空格键确认首选上屏，或按 `=`/`-` 翻页并用数字键 `1~9` 选择同音字词。
3. 输入 `wojintian`：
   * 候选窗第 1 项显示贪心组合整句 `我今天`；
   * 选择单字 `我` 后，预编辑变为 `我 jin tian`，继续选定 `今天` 后合并上屏 `我今天`。
4. 测试边界行为：将 TextEdit 窗口挪至屏幕最底端输入拼音验证候选窗上翻；测试 `Backspace`、`Esc` 与 `Cmd+A` 快捷键透传。

### 步骤 3：查看实时调试日志
```bash
log stream --predicate 'subsystem == "xyz.huable.inputmethod.babel"' --level debug
```

