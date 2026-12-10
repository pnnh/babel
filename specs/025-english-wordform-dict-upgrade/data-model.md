# 数据模型与文件格式契约: 英文表层词形词表扩容与真实词频权重支持

**Feature**: `025-english-wordform-dict-upgrade` | **Date**: 2026-12-10

---

## 1. `common-english-words.txt` 文件格式规范

路径：`babel/content/dictionaries/common-english-words.txt`（通过 Qt QML 资源与 `deployBundledDictionariesIfNeeded()` 部署至用户数据目录）

### 语法格式
```text
# Babel 英文常用表层词形词频表（word<TAB>weight）
# 数据来源：wordfreq (CC-BY-SA 4.0) + IT/职场补充 + COCA60000 兜底并集
the	537032
be	323594
to	316228
and	295121
...
```

- **注释行**：以 `#` 开头的行（去除前导空白后）与纯空行均在解析时忽略。
- **数据行**：
  - **两列格式（推荐标准）**：`<word>\t<weight>`，其中 `<word>` 为纯小写 `[a-z]+`，`<weight>` 为严格大于 `0` 的正整数或正浮点数（由构建脚本按 $\max(1, \text{round}(10^{\text{zipf} - 2.0}))$ 生成）；
  - **单列向后兼容格式**：仅包含 `<word>` 时，自动回退传统降序行号权重（兼容既有单列词表与单元测试）。

---

## 2. `EnglishWordList` 类接口与加载契约

位置：[babel/src/fastpath/EnglishWordList.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/EnglishWordList.h) & `.cpp`

### 接口契约
- 已有公共方法签名完全保留不变：`loadFromFile()`、`fromWords()`、`contains()`、`wordWeight()`、`queryByPrefix()`、`size()`。
- 内部建表结构新增（或复用私有结构体）：
  - `struct WordEntry { std::string word; double weight = 0.0; std::size_t order = 0; };`
  - `void buildIndexFromEntries(std::vector<WordEntry> entries);`（`buildIndexFromUniqueWords` 可直接构造顺序递减的 `WordEntry` 复用同一条构建逻辑，避免重复代码）。

### 解析与边界处理规则
1. 遍历文件每一行并 `trim`；
2. 若为空行或以 `#` 开头 → 跳过；
3. 按首个空白字符（`\t` 或 `' '`）切分第一段 `rawWord` 与剩余部分 `rawWeightPart`（`trim` 后）；
4. `lowerWord = toLowerAscii(rawWord)`（若为空则跳过）；
5. 解析可选 `rawWeightPart`：
   - 若 `rawWeightPart` 非空，尝试 `std::strtod`：仅当完整消费数值、数值有限（`std::isfinite`）且 `> 0.0` 时采用该显式权重；若存在尾随噪声或解析失败/非正数，则视作无显式权重；
   - 若整个文件或部分行未提供有效显式权重：统一沿用基于出现位置的递减保底权重（对仅有单列文件，保持 `total - idx` 与原有行为完全等价；对混合文件，无显式权重的条目按较低保底权重 `1.0` 排在显式正权重之后或按显式标记处理）；
6. **去重规则**：同一个 `lowerWord` 多次出现时保留较大权重；
7. **排序与建 Trie**：按 `weight` 降序（权重相等按原出现序号 `order` 升序）稳定排序后写入 `m_weights`、`m_orderedWords` 及 ASCII Trie（确保每个节点的 `topIndices` 均存储最高真实权重的前 16 个词形下标）。

---

## 3. 随包版本哨兵契约 (`DictionaryPaths`)

位置：[babel/src/fastpath/DictionaryPaths.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/DictionaryPaths.h)

```cpp
static constexpr const char *kBundledDictionaryVersion = "rime-frost-1.0.6-gwoyeu-aux-100k-en-120k";
```

部署同步列表（[babel/main.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/main.cpp) `kBundledFiles[]`）：
- 新增 `"common-english-words.txt"`
- 新增 `"NOTICE-english-wordfreq.txt"`
- 与原有中文随包词库文件共同接受版本哨兵对比，一旦版本号不一致即原子覆盖更新并刷新 `.bundled-dict-version`。
