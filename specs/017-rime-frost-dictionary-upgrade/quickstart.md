# 快速验证指南：`017-rime-frost-dictionary-upgrade`

**Branch**: `017-rime-frost-dictionary-upgrade` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/017-rime-frost-dictionary-upgrade/spec.md)

---

## 1. 编译与全量自动化测试

```bash
cmake build/macos
cmake --build build/macos --parallel 8
ctest --test-dir build/macos -C Debug --output-on-failure
```

---

## 2. 本机旧库清理与核心验证场景（对应 `SC-001`–`SC-005`）

### 场景 1：白霜 1.0.6 随包资产精简规模与词频质量校验（`SC-001`, `SC-002`）

- **校验点**：
  1. `babel/content/dictionaries/{8105,base,ext}.dict.yaml` 与 `temp/rime-frost-1.0.6/cn_dicts/` 完全一致；
  2. `8105` 单字维持 `8,139` 字规范简体集合；`base + ext` 多字词总量为 `599,846` 词（约 `16.8 MB`，较旧版 `880,225` / `27.2 MB` 精简 `>30%`）；
  3. `ext.dict.yaml` 不再全部为 `100` 固定权重，且旧版废词（如 `收藏本页`、`软件类别`）不再出现。

### 场景 2：升级模拟索引重建与个人记忆无损保留（`SC-003`）

- **操作**：在隔离临时目录预设旧版本 `dictionary.sqlite3`（写入旧版独有废词 `收藏本页`）、旧版 `NOTICE-rime-ice.txt` 以及包含真实记录的 `user_lexicon.sqlite3` 与用户自定义 `.dict.yaml`，模拟执行版本检测、文件覆盖、索引删除重建与 `RimeDictLoader` 重载。
- **预期**：旧废词 `收藏本页` 清除率 `100%`，白霜新词覆盖率 `100%`，用户自定义 `.dict.yaml` 与 `user_lexicon.sqlite3` 保留率 `100%`。

### 场景 3：真实全量白霜词库端到端性能验证（`SC-004`）

- **操作**：运行 `FastCorrectorRealDictionaryPerformanceTest.BuildLatticeStaysFastWithUnifiedSixOverreachPrefixes`。
- **预期**：加载升级后的 `babel/content/dictionaries/` 真实白霜词库并构建混合整句候选，全部样例通过且延迟继续优于 `<15ms` 基线。

### 场景 4：本机开发环境旧索引清理与衍生目录边界核查（`SC-005`）

- **操作**：删除本机既有应用数据目录内的旧版 `dictionary.sqlite3` 与旧 `.dict.yaml`（或直接运行新版 `Babel.app` 触发自动升级清理），不触碰 `user_lexicon.sqlite3`；确认 `git diff dicts/` 为空。
- **预期**：`Babel.app` 启动后自动在本地重建纯净的白霜 1.0.6 `dictionary.sqlite3`，设置页底部显示 `gaboolic/rime-frost（1.0.6，GPLv3，衍生自 iDvel/rime-ice）`，全量 CTest `100%` 通过。
