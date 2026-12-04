# 快速验证手册：`019-unspaced-dp-segmentation`

**Branch**: `019-unspaced-dp-segmentation` | **Date**: 2026-12-04 | **Plan**: [plan.md](file:///Users/Larry/Projects/pnnh/babel/specs/019-unspaced-dp-segmentation/plan.md)

---

## 一、编译与全量/专项测试命令

```bash
# 1. 移除可能存在的签名阻断日志并重新配置（因新增 UnspacedDpSegmenterTest.cpp）与构建
rm -f build/macos/babel/Debug/Babel.app/Contents/MacOS/latest.log
cmake build/macos && cmake --build build/macos --parallel 8

# 2. 运行全量 CTest 回归套件（确保全部 122+ 用例 100% PASS）
ctest --test-dir build/macos -C Debug --output-on-failure

# 3. 重点运行 DP 切分器、多方案快流与性能专项测试
ctest --test-dir build/macos -C Debug \
  -R 'UnspacedDpSegmenterTest|PinyinTrieTest|FastCorrectorTest|FastCorrectorRealDictionaryPerformanceTest|IpcProtocolTest|SessionControllerTest' -V
```

---

## 二、端到端验证核查点（对齐 `SC-001`–`SC-004`）

1. **随包静态词表规模零扩容 + 30+ 未登录多字词切分（`SC-001`）**：
   - 核查 `git diff --stat babel/content/dictionaries/ dicts/` 为空；
   - `FastCorrectorRealDictionaryPerformanceTest` 与 `UnspacedDpSegmenterTest` 验证对未收录于 Top 3 万静态国罗表（`8105` + Top 3 万）和未收录于 Top 10 万静态全拼表的 30 组多字词/人名/短语（含 `xian` / `fangan` 边界歧义），动态 DP 切分 `100%` 命中目标汉字组合。
2. **实时延迟与超长异常串安全退回（`SC-002`）**：
   - 2–16 汉字等价长度连写串在真实随包词库下总构网与 DP 切分耗时 `< 8 ms`；
   - 长度超出阈值（全拼 `> 96`、国罗 `> 160`）或含乱码字符的超长异常串 `< 2 ms` 内返回空。
3. **英文保护、跨方案不干扰与全拼绝不直出（`SC-003`）**：
   - 开启全方案时，`code` / `hello` / `banana` 等高频英文优先于 DP 结果且默认保留英文文本；
   - 全拼长串（如 `"wojintian "`）即使 DP 唯一切出 `"我今天"`，敲空格后依然保持策略 A `"wojintian"`，绝不自动直出；
   - 开启国罗+部首及“无歧义编码自动转写”后，未登录国罗唯一切分串（如两字组合 `"jeychyan "`）敲空格自动直出，按退格回到编辑态无缝还原原字母；存在多路径歧义或跨全拼异字冲突时不直出。
4. **残缺前缀零错字输出（`SC-004`）**：
   - 输入尚缺末字/残缺后缀的连写串时，不返回仅覆盖前半段的残缺 DP 切分结果，而是正常触发前缀补全或中性零命中提示。
