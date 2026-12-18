# 数据模型与状态定义: 027-compact-gloss-and-openai-slowpath

**特性目录**: [specs/027-compact-gloss-and-openai-slowpath](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath)  
**日期**: 2026-12-18

---

## 1. `SlowPathProvider`（慢流推理提供方）

- **定义位置**: `babel/src/slowpath/SlowPathBackend.h`
- **枚举值**:
  - `Local`（默认值）：使用本机 `llama.cpp`（`LlmEngine`）离线推理。
  - `Remote`：使用 `OpenAiCompatibleBackend` 请求远端 OpenAI `/v1/chat/completions` 接口。
- **字符串序列化**: `"Local"` / `"Remote"`（大小写不敏感解析，非法值回退 `"Local"`）。

---

## 2. `RemoteSlowPathConfig`（远端慢流连接配置）

- **定义位置**: `babel/src/slowpath/OpenAiCompatibleBackend.h`
- **字段**:
  - `baseUrl` (`std::string`): 远端服务地址（例如 `http://dgx-spark.local:11434/v1`；末尾斜杠自动规范化）。
  - `modelName` (`std::string`): 远端模型标识符（例如 `qwen3:30b-a3b` 或 `qwen2.5-14b-instruct`）。
  - `apiKey` (`std::string`): 可选鉴权 Bearer Token（为空时不发送 `Authorization` 头）。
  - `debounceMs` (`int`): 远端触发防抖窗口毫秒数，默认 `300`（合法范围限制 `[100, 2000]`）。
  - `disableThinking` (`bool`): 是否默认关闭思考过程并剥离 `<think>` 标签，默认 `true`。
  - `timeoutMs` (`int`): 单次 HTTP 请求超时毫秒数，默认 `15000`。
- **环境变量优先级覆盖**:
  - `BABEL_REMOTE_BASE_URL` 覆盖 `baseUrl`
  - `BABEL_REMOTE_MODEL` 覆盖 `modelName`
  - `BABEL_REMOTE_API_KEY` 覆盖 `apiKey`

---

## 3. `QSettings` 持久化键（组织 `Babel` / 应用 `Babel`）

- 分组 `[slowPath]`：
  - `provider` (`QString`): `"Local"` 或 `"Remote"`
  - `remoteBaseUrl` (`QString`)
  - `remoteModelName` (`QString`)
  - `remoteApiKey` (`QString`)
  - `remoteDebounceMs` (`int`, 默认 `300`)
  - `remoteDisableThinking` (`bool`, 默认 `true`)

---

## 4. `SlowPathPromptInput` 与 `AmbiguousTokenGloss`（紧凑歧义参考表结构）

- **定义位置**: `babel/src/fastpath/PinyinLattice.h`
- **`AmbiguousTokenGloss`**:
  - `originalToken` (`QString`): 用户输入的原始字母词元（保留原始大小写）。
  - `hasEnglishExact` (`bool`): 该词元是否同时精确命中高频英文词表。
  - `chineseCandidates` (`std::vector<QString>`): 去重且经自适应配额截断后的候选中文词面列表（不含拼音编码前缀与概率数值）。
- **`SlowPathPromptInput`**:
  - `draftText` (`QString`): 等价于 `PinyinLattice::toDisplayText()` 的干净草稿文本。
  - `glosses` (`std::vector<AmbiguousTokenGloss>`): 按词元出现顺序排列的非空歧义词表。
  - `formatForSlowPath() const -> QString`:
    - 当 `glosses.empty()` 时返回 `draftText`；
    - 非空时返回：
      ```text
      <draftText>
      歧义词参考：
      <token>=<token(en)/><cand1>/<cand2>/...
      ```

---

## 5. 精简后的本地模型档位（`ModelCatalog` / `ModelPaths`）

- **`ModelDescriptor::TierHint`**:
  - `Low`：文件名含 `7b` / `7-b`（对应 `qwen2.5-7b-instruct-q4_k_m.gguf`，防抖 `500 ms`）
  - `High`：文件名含 `14b` / `32b`（对应 `qwen2.5-14b-instruct-q4_k_m.gguf`，防抖 `800 ms`）
  - `Unknown`：其他自定义本地 GGUF（默认防抖 `500 ms`）
- **`RecommendedModelProfile::Tier`**: 仅保留 `Low`（`7B`，约 `4.6 GB`）与 `High`（`14B`，约 `9 GB`），移除 `Medium` 与 `3B`。
