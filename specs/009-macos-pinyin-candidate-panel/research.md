# Research: macOS 原生基础拼音候选与光标跟随 Panel

**Feature**: `009-macos-pinyin-candidate-panel` | **Date**: 2026-11-14

---

## 1. 汉语拼音音节切分与多层次候选检索设计

### 1.1 现有实现瓶颈分析
在 Phase 1 中，`UnixDomainSocketServer` 仅将按键拼接后在按下空格时调用 `m_fastCorrector->buildLattice()`：
1. `babel/main.cpp` 在 `--daemon` 模式下构造 `UnixDomainSocketServer(nullptr, &app)` 时传入了空指针，导致运行时根本没有挂载词库；
2. `FastCorrector::buildLattice()` 默认按空格分词，且会先经由 `EnglishWordList`（60,000 词表）拦截高频英文单词，从而误伤 `hao`、`hen`、`you`、`wan`、`tian` 等常见汉语拼音音节；
3. `PinyinTrie::queryByFullPinyin()` 硬编码了 `kMaxFullPinyinPrefixOverreach = 1`，用于防英文前缀误判，不适合在纯拼音组合态下作为单字与精确全拼的唯一入口，但对于既有的 `FastCorrectorTest` 又必须保持零变更。

### 1.2 设计决策：正交扩展而非篡改既有接口
* **精确检索接口 `PinyinTrie::queryExactFullPinyin()`**：传入 `maxOverreach = 0`，专供输入法获取完整匹配某个拼音串的字/词，同时不影响 `queryByFullPinyin()`（仍供 `buildLattice()` 与既有测试复用）。
* **连续拼音音节切分器**：
  * 内置《汉语拼音方案》全部 410+ 标准合法音节集合，支持单引号 `'` 作为用户显式音节分隔符（如 `xi'an` → `xi`, `an`）。
  * 对无分隔符字母串采用正向最大匹配（长度 6 → 1），并补充防尾字母孤立启发式：若切出当前音节后剩余首字不能合法续接而回退 1 位（使余下串组成合法音节或规避单辅音孤立，如 `nihao` → `ni` + `hao` 而非其他错误切分、`fangan` 等双辅音边界），生成 `formattedPreedit` 与每个音节在原串中的结束字节偏移 `syllableEndOffsets`。
* **五层候选排序与去重策略**：
  1. **整串精确全拼**：如 `zhege` → `这个`；
  2. **多音节贪心组词合成首选**：如 `wojintian` 拆为 `wo`+`jin`+`tian`，从左到右贪心匹配词库最长精确词组合出 `我今天`（若无整词直接命中则置于第 1 位，方便用户输入常规句子空格一键上屏）；
  3. **整串简拼**：长度 `<= 6` 时检索 `queryByAbbrev`（如 `zg` → `这个`）；
  4. **多音节前缀词精确匹配**：从 `k = syllables.size() - 1` 递减到 `2`，检索前 `k` 个音节组合（如 `wojintian` 中包含前缀双音节词，供步进局部选词）；
  5. **首音节候选集（含编辑距离单音节兜底）**：保证长串首部单字可随时选出并进入步进组合。

---

## 2. 步进选词与可逆退格状态机

* 用户输入长拼音（如 `wojintian`）时，既可能整句选中 `"我今天"` 一次上屏，也可能选择前缀词 `"我"`（仅消耗前 2 字节 `"wo"`）。
* 通过在 `ImeCandidate` 记录 `matchedLength`，后端用 `SelectedSegment{surfaceForm, consumedPinyin}` 栈保存已选定片段：
  * 选词消耗部分拼音后：`m_currentComposingText` 截除已消费前缀，继续对剩余拼音 `"jintian"` 生成新候选，并向前端返回拼接后的预编辑字符串 `"我 jin tian"`；
  * 当 `Backspace` 按下且需要撤销已选词或剩余串为空时：支持弹出最后一个 `SelectedSegment` 并将 `consumedPinyin` 恢复到 `m_currentComposingText` 头部，做到所见即可逆修改。

---

## 3. 原生 AppKit `NSPanel` 候选窗与光标跟随技术方案

### 3.1 非激活浮窗特性
* 若使用普通 `NSWindow`，`orderFront` 时可能激活输入法进程、导致宿主编辑器失焦并中断 `IMKInputController` 会话。
* 因此必须使用 `NSPanel` 并配置：
  * `styleMask: [.borderless, .nonactivatingPanel]`
  * `level: NSWindow.Level(rawValue: Int(CGShieldingWindowLevel()) + 1)`（确保盖过全屏应用、弹窗与菜单层级）
  * `collectionBehavior: [.canJoinAllSpaces, .fullScreenAuxiliary]`
  * `hidesOnDeactivate = false`
  * 内嵌 `NSVisualEffectView(material: .popover, blendingMode: .behindWindow)` 贴合 macOS 原生系统风格。

### 3.2 光标坐标获取与边缘防溢出算法
* 在 `BabelInputController` 中通过 `IMKTextInput` 协议调用：
  ```swift
  var lineHeightRect = NSRect.zero
  _ = client.attributes(forCharacterIndex: 0, lineHeightRectangle: &lineHeightRect)
  ```
  `lineHeightRectangle` 返回的即为以左下角为原点的 AppKit 全局屏幕坐标系矩形（单位 pt）。
* 注意 `attributes(forCharacterIndex: 0, ...)` 在极少数跨进程终端或自绘控件中可能返回 `.zero`，此时回退到 `NSEvent.mouseLocation` 作为安全兜底锚点。
* 面板定位规则：
  1. 优先将候选窗置于光标正下方 `y = anchorRect.minY - panelSize.height - 6`，`x = anchorRect.minX`；
  2. 定位光标点所属的 `NSScreen`（取其 `visibleFrame`，自动避开菜单栏与 Dock）；
  3. 若下边缘低于 `visibleFrame.minY`，翻转显示在光标上方 `y = anchorRect.maxY + 6`；
  4. 若右边缘超出 `visibleFrame.maxX`，左移至 `visibleFrame.maxX - panelSize.width - 8`；左边缘低于 `visibleFrame.minX` 则钳制在 `visibleFrame.minX + 8`。

### 3.3 UTF-16 Marked Text 光标范围问题
* `IMKTextInput.setMarkedText(_:selectionRange:replacementRange:)` 使用 Objective-C `NSString` 的 UTF-16 码元索引作为 `NSRange.location`。
* 当 `markedText` 包含已选定中文汉字时（如 `"我 jin tian"`），Swift 的 `String.count` 返回字符数与 UTF-16 长度虽在此例恰巧相同，但对于扩展汉字或 Emoji 必然不等；显式使用 `(result.markedText as NSString).length` 可杜绝越界或光标错位风险。

