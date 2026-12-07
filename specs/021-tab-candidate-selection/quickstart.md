# Quickstart: Tab 候选首项确认与移除分隔符隐式直出验证指南

**Feature**: `021-tab-candidate-selection` | **Date**: 2026-12-07

## 1. 编译与自动化测试

在仓库根目录执行现有 CMake 构建与 CTest 全量回归（实际构建目录以工作区既有配置为准）：

```bash
cmake --build build -j
ctest --test-dir build --output-on-failure
```

重点关注的测试集：
- `FastCorrectorTest`：验证移除 `autoResolveUnambiguous` 后，国罗/小鹤/全拼在空格或标点后一律保持原字母，`candidates[0]` 排序与形码过滤仍精准命中。
- `FastCorrectorRealDictionaryPerformanceTest`：验证真实 8105/Top 10 万词库下按需词尾形码过滤 `< 2ms` 且不再出现 `autoResolvedSurface` 隐式替换。
- `SessionControllerTest`：验证配置持久化无自动直出残留、空格纯分词不改写（含 `"ip "` 场景），以及 IMKit `handleImeKeyDown` 对 `Tab`（`keyCode == 48`）、翻页后 `Tab`、空闲态透传、无候选/收起态无操作、`Shift+Tab` 不选词的全部场景。

## 2. 手工功能验证要点

1. **QML 工作台验证**：
   - 打开设置面板：确认已无“无歧义编码自动转写”开关。
   - 开启国罗+形码辅助，在工作台输入 `ip dizhi `：确认预览始终保留 `ip dizhi`，不会被转为 `依`。
   - 输入 `wor`（或 `jint`、`aik`），确认候选栏高亮第 1 候选后按 `Tab`：首项词写入预览、候选栏收起，且焦点未跳出输入框；按 `=` 翻页后再按 `Tab`：确认选中的是第 2 页第 1 项。
2. **macOS IMKit 宿主应用验证**：
   - 切到终端或编辑器，在空闲态（无蓝色预编辑文字）按 `Tab`：确认宿主应用正常执行补全或缩进。
   - 输入字母进入组字态后按 `Tab`：选中第 1 候选；按 `Esc` 收起候选后再按 `Tab`：不插制表符且保持预编辑；按 `Shift+Tab`：不触发选第 1 候选。
