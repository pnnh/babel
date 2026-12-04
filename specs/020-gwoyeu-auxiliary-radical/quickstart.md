# 快速验证手册：`020-gwoyeu-auxiliary-radical`

**Branch**: `020-gwoyeu-auxiliary-radical` | **Date**: 2026-12-04 | **Plan**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/020-gwoyeu-auxiliary-radical/plan.md)

---

## 一、重新导出新随包词库、构建与测试命令

```bash
# 1. 重新导出 020 随包词库资产（全拼 10万保持不变 + 国罗音形分离 8105 / Top 10万 / 形码表）
python3 dicts/scripts/export_bundled_dicts.py --gr-top-words 100000

# 2. 清理签名阻断日志，重新配置并编译（自动发现 GwoyeuRadicalTable & GwoyeuRadicalTableTest）
rm -f build/macos/babel/Debug/Babel.app/Contents/MacOS/latest.log
cmake build/macos && cmake --build build/macos --parallel 8

# 3. 运行全量 CTest 回归套件（确保全部用例 100% PASS）
ctest --test-dir build/macos -C Debug --output-on-failure

# 4. 专项运行音形分离、快流与真实 10万词库回归测试
ctest --test-dir build/macos -C Debug \
  -R 'GwoyeuRadicalTableTest|RimeDictLoaderTest|FastCorrectorTest|FastCorrectorRealDictionaryPerformanceTest|SessionControllerTest|IpcProtocolTest' -V
```

---

## 二、端到端验收核查点（对齐 `SC-001`–`SC-005`）

1. **随包资产与 Top 10 万纯国罗扩充（`SC-001`）**：
   - `babel/content/dictionaries/schemes/` 仅包含 `xiaohe_shapes.tsv`、`gwoyeu_8105.dict.yaml`（9,474 条）、`gwoyeu_top100k.dict.yaml`（100,000 条）与 `gwoyeu_radicals.tsv`；旧 `gwoyeu_radicals_{8105,top30k}.dict.yaml` 已移除并在 `main.cpp` 同步清理；
   - `FastCorrectorRealDictionaryPerformanceTest` 校验 Top 10 万纯国罗词条加权平均码长 `< 9.0`（相对 `12.52` 降幅 `>= 30%`）、原生零重码率 `>= 93%`、按需末字形码唯一率 `>= 97.5%`。
2. **词尾按需形码过滤与唯一自动直出（`SC-002`）**：
   - 单字重码场景：输入纯国罗显示带完整后缀的候选；追加 1–2 位形码实时收窄候选，精确匹配唯一（如 `aik ` → `哎`、`ayc ` → `艾`）或前缀早停唯一（如 `aycl ` → `爱`）在分隔符触发自动直出，按退格回到编辑态无缝还原原始字母；
   - 词组重码场景：93%+ 无重码词组直接输入纯国罗后敲空格自动直出（如 `"tzyhji "` → `"自己"`）；~5%–6.7% 重码词组在词尾追加 1–2 位末字形码筛至唯一后同样直接直出；
   - 词中禁插码：多字词中间音节后插入部首字母不命中静态词组、不输出截断错字。
3. **英文保护与双开保守跨方案阻断（`SC-003`、`Q2=A`）**：
   - `for`、`men`、`she`、`ban`、`code` 等与纯国罗重合的高频英文词始终保持 `ExactEnglish` 第 1 位且空格后原样保留，0% 误转写；
   - 全拼 + 国罗双开时，全阴平同码词（如 `jintian `）保守阻断自动直出，关闭全拼仅开国罗时直接自动直出 `"今天"`；
   - 未登录纯国罗多字 DP（`DpGwoyeuSegment`）返回 Top 1–3 手动候选且永不自动直出。
4. **实时性能与既有回归（`SC-004`、`SC-005`）**：
   - 词尾形码过滤与 Top 10 万纯国罗构网耗时 `< 2 ms`，未登录纯国罗 DP `< 8 ms`；
   - 全拼（`8105` + Top 10 万 + DP）、小鹤音形（4 码派生）与全量 CTest `100% PASS`。
