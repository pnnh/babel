# 接口与协议契约: 027-compact-gloss-and-openai-slowpath

**特性目录**: [specs/027-compact-gloss-and-openai-slowpath](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath)  
**日期**: 2026-12-18

---

## 一、`SlowPathBackend` C++ 抽象契约

定义于 `babel/src/slowpath/SlowPathBackend.h`：

```cpp
class SlowPathBackend {
 public:
  virtual ~SlowPathBackend() = default;
  virtual bool isAvailable() const noexcept = 0;
  virtual QString generate(const QString &promptInput, bool includeLearningTip,
                           const std::atomic<bool> *cancelFlag = nullptr) const = 0;
  virtual QString generateTeachingTip(const QString &rawDraft, const QString &englishOutput,
                                      const QString &chineseGloss,
                                      const std::atomic<bool> *cancelFlag = nullptr) const = 0;
};
```

- **实现类 1**: `LlmEngine` 继承 `SlowPathBackend`（`isAvailable()` 委托 `modelAvailable()`）。
- **实现类 2**: `OpenAiCompatibleBackend` 继承 `SlowPathBackend`：
  - `isAvailable()`：当 `baseUrl` 与 `modelName` 均非空时返回 `true`；
  - `generate()` / `generateTeachingTip()`：在调用线程（`SessionController` 已派发至后台 `std::thread`）内建立局部 `QNetworkAccessManager` 与 `QEventLoop`，发出 `POST <normalizedBaseUrl>/chat/completions`；每 25ms 检查一次 `cancelFlag`，若置位则调用 `reply->abort()` 并返回空 `QString`；
  - 响应文本经 `stripThinkingMarkup()` 剥离 `<think>...</think>`（含无闭合前导 `<think>`）后返回。

---

## 二、OpenAI 兼容 HTTP 协议契约

- **请求路径规范化**：
  - `http://host:11434` → `http://host:11434/v1/chat/completions`
  - `http://host:11434/v1` 或 `http://host:11434/v1/` → `http://host:11434/v1/chat/completions`
  - 任何已显式包含 `/chat/completions` 的 URL 原样保留。
- **请求体**：
  ```json
  {
    "model": "<modelName>",
    "messages": [
      {"role": "system", "content": "<systemPrompt>"},
      {"role": "user", "content": "<userPrompt>"}
    ],
    "temperature": 0.1,
    "max_tokens": 192,
    "stream": false,
    "reasoning_effort": "none"
  }
  ```
  - 当 `disableThinking == true` 时附带 `"reasoning_effort": "none"`；若远端返回 HTTP 400 且响应体提示未知字段 `reasoning_effort`，自动剔除该字段并立即重试一次（仅重试 1 次）。
- **错误状态回传**：最近一次远端请求失败时记录人类可读简短原因（`lastErrorText`），供设置页展示与日志排查，不影响输入法前后台按键通道。

---

## 三、紧凑歧义参考表文本契约与 Prompt 规范

- **输入格式**：
  - 无歧义词元：`<draftText>`（与 `023` 完全一致）
  - 存在歧义词元：
    ```text
    <draftText>
    歧义词参考：
    mai=买/卖/迈/麦/埋
    he=he(en)/和/河/喝/合
    ```
- **Prompt 规则**：
  - 在 `kEnglishOnlySystemPrompt` 与 `kEnglishWithZhGlossSystemPrompt` 中追加说明：
    - 若输入下方附带 `歧义词参考：`，仅表示对应英文/拼音/国罗/小鹤编码的高频候选，**并非穷举**；
    - 英文功能词标注 `(en)` 表示既可作英文词也可作汉字编码；未出现在参考表中的词可能是英文词、拼写有误英文或专有名词；
    - 模型须结合全句上下文联合消歧并输出一条完整地道英文整句（及 `<<<ZH_GLOSS>>>` 简短中文核对句），严禁把参考表原文抄入输出。

---

## 四、`SessionController` QML 接口增量契约

新增 `Q_PROPERTY` 与 `Q_INVOKABLE`（其余已有属性与 IPC 协议完全不变）：
- `slowPathProvider` (`QString`, READ/WRITE/NOTIFY): `"Local"` | `"Remote"`
- `remoteBaseUrl` (`QString`, READ/WRITE/NOTIFY)
- `remoteModelName` (`QString`, READ/WRITE/NOTIFY)
- `remoteApiKey` (`QString`, READ/WRITE/NOTIFY)
- `remoteDebounceMs` (`int`, READ/WRITE/NOTIFY)
- `remoteDisableThinking` (`bool`, READ/WRITE/NOTIFY)
- `remoteLastError` (`QString`, READ/NOTIFY)
- `Q_INVOKABLE void applyRemoteSlowPathConfig(const QString &baseUrl, const QString &modelName, const QString &apiKey, int debounceMs, bool disableThinking)`
