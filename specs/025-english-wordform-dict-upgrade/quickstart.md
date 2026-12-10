# 快速验证与构建指南: 英文表层词形词表扩容与真实词频权重支持

**Feature**: `025-english-wordform-dict-upgrade` | **Date**: 2026-12-10

---

## 1. 离线重建新版英文词表（如需复现或微调扩词白名单）

```bash
# 使用 uv 临时环境运行（无需污染系统或项目 Python 环境）
uv run --with wordfreq python3 dicts/scripts/build_english_wordforms.py
```

预期产出：
- 更新 `babel/content/dictionaries/common-english-words.txt`（`100,000–120,000` 条干净 `[a-z]+` 词形，格式 `word<TAB>weight`）
- 更新 `babel/content/dictionaries/NOTICE-english-wordfreq.txt`
- 脚本自动校验所有不规则变形、规则变形与核心技术缩写全部命中。

---

## 2. C++ 编译与自动化测试

```bash
# 编译全量目标（Qt 资源会自动重新打包 common-english-words.txt）
cmake --build build/macos --config Debug -j

# 运行全量 CTest（重点关注 EnglishWordListTest、FastCorrectorTest、FastCorrectorRealDictionaryPerformanceTest、SessionControllerTest）
ctest --test-dir build/macos -C Debug --output-on-failure
```

---

## 3. 桌面工作台 / 系统输入法手工验收

1. 启动 `Babel.app`（确认日志输出版本哨兵已同步最新随包词库与 `common-english-words.txt`）。
2. 在输入框依次键入以下先前缺失的高频词形并观察候选首位与补全：
   - **不规则变形**：`is` / `are` / `was` / `were` / `went` / `bought` → 首位为对应英文单词，不再触发零命中提示或被拼音压制；
   - **规则变形 & 复数**：`children` / `systems` / `developers` → 精确命中英文首位；输入 `implementi` → 弹出 `implementing`；输入 `develope` → 弹出 `developed` / `developer` / `developers`；
   - **现代 IT 高频词**：`api` / `sdk` / `cli` / `ui` / `ux` / `ip` / `ai` / `llm` / `docker` / `github` / `async` / `refactor` → 全部精确命中英文首位，彻底消除 `ui` / `ip` 被当作冷僻汉语的困扰。
