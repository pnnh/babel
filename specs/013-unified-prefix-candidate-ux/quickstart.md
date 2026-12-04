# 快速验证指南：`013-unified-prefix-candidate-ux`

**Branch**: `013-unified-prefix-candidate-ux` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/spec.md)

本指南提供实现完成后的编译、自动化回归及双前端端到端验收场景。契约细节参见 [unified-candidate-and-ipc-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/contracts/unified-candidate-and-ipc-contract.md) 与 [data-model.md](file:///Users/Larry/Projects/pnnh/babel/specs/013-unified-prefix-candidate-ux/data-model.md)。

---

## 1. 构建与自动化测试

在仓库根目录执行编译与全量单元测试（包含真实词库延迟基线测试）：

```bash
cmake --build build/macos --parallel 8
ctest --test-dir build/macos -C Debug --output-on-failure
```

若需单独验证 macOS IMKit 宿主集成（Swift 客户端编译与打包），按项目既定脚本或 Xcode/Swift 构建目标重新编译并重载 `BabelInputMethod.app`。

---

## 2. 端到端核心验证场景

### 场景 1：策略 A 保留原样与移除反引号引导

- **操作**：
  1. 在工作台输入框中依次输入 `"he"`，不按 `1–9` 选词；
  2. 另行输入 ``"`wo"`` 及连续串 `"wojintian"`。
- **预期结果**：
  - `"he"` 的快流规整化预览与原始调试文本均严格保持 `"he"`（不自动选定首位英文或拼音汉字）。
  - ``"`wo"`` 不再进入特殊反引号拼音引导，反引号作为独立标点保留，`"wo"` 按普通词元查表。
  - `"wojintian"` 不自动拆成 `"我今天"`。

### 场景 2：渐进前缀触发长度（`>= 2`）与最大溢出 `6`

- **操作**：
  1. 输入单字母 `"a"`，检查候选列表；
  2. 输入 `"mu"`，检查全部英文与拼音前缀候选的拼写键长度。
- **预期结果**：
  - `"a"` 仅包含精确匹配项（拼写长度为 1 的英文词或单字拼音），不包含长度 `>= 2` 的前缀补全。
  - `"mu"` 返回的前缀候选键长度全部满足 `len <= 2 + 6 = 8`，不提前出现超长单词（如 `"multimillionaire"`）或超长四字成语（如 `"muniuliuma"`）。

### 场景 3：方案 B 六层排序与首页跨类配额

- **操作**：输入短前缀 `"he"`，观察第 1 页（1–9 项）与按 `=` 翻至第 2 页后的候选序列。
- **预期结果**：
  - 精确匹配（精确英文 `"he"` → 精确拼音单字 `"he 和"` 等 → 精确拼音词组）严格排在所有前缀匹配之前；
  - 若精确匹配不足 9 项，第 1 页同时呈现来自 `PrefixEnglish`、`PrefixPinyinChar` 与 `PrefixPinyinWord` 的样本（不被某一类前缀占满首页），空余槽位由其余已命中类别顺延补足；
  - 按 `=` 翻页可继续浏览第 2 页及后续前缀候选。

### 场景 4：拼音 `<完整拼音> <目标汉字>` 展示与纯净上屏

- **操作**：输入 `"he"` 或 `"hei"`，观察候选显示文案后按下对应数字键选定某条拼音单字或词组（如 `hei 黑`、`heqi 和气`）。
- **预期结果**：
  - 候选胶囊与 macOS 候选面板展示格式为 `"hei 黑"` / `"heqi 和气"`；
  - 选词后调试预览/快流预览仅替换对应词元为纯目标汉字 `"黑"` / `"和气"`（不含拼音前缀），且当前词候选栏立即收起；
  - 原始输入编辑框文本保持非破坏性原样。

### 场景 5：零命中中性提醒与防误选

- **操作**：
  1. 输入 `"wojintian"` 后按下数字键 `1`；
  2. 连续退格至 `"wo"`；
  3. 再清空后输入 `"123"` 与 `","`。
- **预期结果**：
  - `"wojintian"` 时候选区展示中性提示 `"词表暂无匹配项，可继续输入或按空格拆分"`，按下 `1` 不触发任何上屏或文本替换；
  - 退格至 `"wo"` 后，提示立即消失并恢复正常候选列表；
  - 输入 `"123"` 或 `","` 时，不展示零命中提醒。

### 场景 6：双端（主窗口工作台 vs macOS 系统输入法）一致性校验

- **操作**：在 macOS 任意文本编辑器中切换至 Babel 输入法，依次使用场景 1–5 相同键序（含 `-`/`=` 翻页、两段 `Esc` 收起与清空、输入空格拆分 `wo jintian`）。
- **预期结果**：
  - 空组字态键入 `` ` `` 不再强制劫持开启组字（交由系统输入），键入英文字母正常进入组字；
  - 候选展示顺序、`displayText` 文案、页码、`Esc` 两段行为、中性零命中提示及 `Enter` 提交结果与主窗口工作台 100% 一致。
