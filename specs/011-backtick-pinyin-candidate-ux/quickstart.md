# Quickstart 验证指南：反引号引导精确拼音与非破坏性候选交互（011-backtick-pinyin-candidate-ux）

**Branch**: `011-backtick-pinyin-candidate-ux` | **Date**: 2026-12-03

**Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/011-backtick-pinyin-candidate-ux/spec.md) | **Contract**: [session-candidate-ux-contract.md](file:///Users/Larry/Projects/pnnh/babel/specs/011-backtick-pinyin-candidate-ux/contracts/session-candidate-ux-contract.md)

## 一、自动化构建与单元测试验证

### 1. 构建全量 macOS 目标

```bash
cmake --build build/macos --parallel 8
```

期望结果：`** BUILD SUCCEEDED **`（`babel_core`、`Babel` 及全部测试目标零错误编译）。

### 2. 运行核心测试套件

```bash
ctest --test-dir build/macos -C Debug -R "FastCorrectorTest|PinyinLatticeTest|SessionControllerTest|IpcProtocolTest" --output-on-failure
```

期望验收点：
- `FastCorrectorTest`：验证不带 `` ` `` 的英文单词保持原词且仅返回英文补全候选；带 `` ` `` 的拼音仅走精确全拼 + 连打多音节切分；邻近键位回退默认关闭；单格位最多返回多页规模候选且精确词优先。
- `PinyinLatticeTest`：验证 `manualOverride` 覆盖快流 `toDisplayText()` 与慢流 `toAnnotatedPromptText()`，非引导英文格位纯文本输出。
- `SessionControllerTest`：验证选词不改写原文、词数组首尾对齐与改动词纠偏清除、`-`/`=` 翻页及边界、两段式 `Esc` 行为、IMKit `handleImeKeyDown` 接纳 `` ` `` 起始并同步纠偏与翻页逻辑。

---

## 二、端到端手工验收场景

### 场景 1：工作台常驻区与反引号精确选“咋”

1. 启动 `Babel` 主窗口（`Babel 混合输入工作台`），空输入状态下观察左侧测试台：
   - 候选栏已常驻显示占位提示文字；
   - 候选栏与“快流整句规整化预览”之间可见“调试预览”栏且展示空态占位文案。
2. 在原始输入框依次键入 ``I today `bu `za `xiang `chi `fan``，然后将光标移回 `` `za `` 末尾：
   - **预期**：英文词 `I`、`today` 未被转化为汉字；`` `za `` 候选第 1 页前 9 位即出现“咋”等精确同音字，无 `zap`/`zai`/`zao` 噪声。
3. 若精确同音字超过 9 个，按 `=` 键（或点击候选栏右侧 `▶` 三角箭头）翻到第 2 页，按 `-` 键（或点击左侧 `◀`）翻回第 1 页：
   - **预期**：首页不显示左箭头、末页不显示右箭头，翻页平滑无越界。
4. 按对应数字键（如 `1`–`9`）选中“咋”：
   - **预期**：原始输入框文本 **保持为 ``I today `bu `za `xiang `chi `fan`` 不变**；调试预览栏显示 `I today `bu 咋 `xiang `chi `fan`（或对应空格格式）；快流整句预览与慢流提示中该位置直接锁定为“咋”。

### 场景 2：编辑已有词自动清除纠偏 & 词对齐不漂移

1. 延续场景 1（`za` 已手动纠偏为“咋”），将光标移到 `I` 之前插入 `maybe `：
   - **预期**：原 `` `za `` 的纠偏“咋”仍然准确对应 `` `za ``，不会因多了一个前置词而错位。
2. 将 `` `za `` 末尾删除 `a` 变为 `` `z `` 或补充为 `` `zai ``：
   - **预期**：`` `za `` 原纠偏“咋”立即清除，调试预览与快流实时随新词重算。

### 场景 3：两段式 Esc 与数字 / 减号等号输入

1. 光标停留在 ``I today`` 的 `today` 或 `` `bu`` 处，此时候选栏非空；
2. 按一下 `Esc` 键：
   - **预期**：候选栏收起变为空列表（显示空态占位），原始输入框文本不被清空。
3. 紧接着键入 ` 123-4=5`：
   - **预期**：数字与 `-`/`=` 直接正常写入原始输入框，未误触选词或翻页。
4. 在候选栏为空的状态下再按一次 `Esc` 键：
   - **预期**：工作台清空输入与纠偏数组；若在全局浮窗中执行相同操作则关闭浮窗。

### 场景 4：原始输入框纯 ASCII + 禁粘贴（主窗口 & 浮窗）

1. 先复制一段含中文和全角标点的文本（例如 `测试粘贴，你好！`）到系统剪贴板；
2. 分别激活主窗口测试台输入框与全局浮窗（`⌘⌥Space`）输入框：
   - 尝试 `⌘V` 粘贴与右键点击粘贴；
   - 尝试切换系统中文输入法输入汉字与中文全角逗号；
   - **预期**：粘贴均无任何内容进入输入框，非半角 ASCII 字符均被屏蔽；同时全局浮窗内不显示“调试预览”栏。

### 场景 5：macOS 系统输入法（IMKit）行为一致验证

1. 在系统任意文本编辑区切换到 `Babel` 输入法，先输入 `today `：
   - **预期**：输入 `t` 即启动组合，候选栏展示英文补全（不混入中文拼音），按空格继续混合整句；
2. 接着输入 `` `za ``：
   - **预期**：候选面板展示 `` `za `` 精确汉字候选，多页时面板左右两侧可见小三角指示，按 `-`/`=` 翻页、按 `1`–`9` 纠偏不破坏 `markedText` 原文、按两段 `Esc` 先收起候选再取消组字。
