# 快速验证指南：`016-neural-context-reranker`

**Branch**: `016-neural-context-reranker` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/spec.md)

---

## 1. 编译与自动化测试

```bash
cmake build/macos
cmake --build build/macos --parallel 8
ctest --test-dir build/macos -C Debug --output-on-failure
```

---

## 2. 端到端核心验证场景（对应 `SC-001`–`SC-005`）

### 场景 1：冷启动语义驱动选项 B 跨类浮升（`SC-001`）

- **前置**：`UserLexiconStore` 为空且无 `static-bigrams.tsv`，`INeuralContextPredictor` 对前文 `"我想喝"` 给出高语义概率（如 `"coffee"`/`"茶"` 或 `"和"`）。
- **操作**：输入前文并触发词边界预热待缓存就绪，再输入存在中英同形或同音歧义的触发拼写。
- **预期**：即便无任何历史选词记录，符合语义的目标候选也突破默认分类顺位浮升至列表最前（第 1 项或前 3 项，总浮升数 `<= 3`）；未按 `1–9` 选词前策略 A 原始输入保持不变。

### 场景 2：词边界异步预计算、未命中即时兜底与严格零跳变（`SC-002`）

- **操作**：
  1. 模拟预测耗时 `150ms` 的慢速测试预测器：刚输入 `"wo "`（词边界）或完成选词 `"我"` 后不等待直接连续键入 `"he"` 并立即记录首次渲染的候选列表；
  2. 等待 `200ms` 后台预测完成写入缓存后再次确认已展示的候选顺序未被动改变；
  3. 退格/微调上下文引发新一轮 `submitKeystrokes()` 后核对缓存命中并即时生效；另外测试快速更换前文使旧任务版本号过期。
- **预期**：首次展示耗时 `< 15ms`（零等待）、`200ms` 等待期间已渲染候选发生 `0` 次异步跳变；仅更新输入再次触发同步刷新时命中已就绪缓存，过期任务结果被丢弃不污染新上下文。

### 场景 3：个人学习习惯优先于通用神经先验（`SC-003`）

- **操作**：先让模型预测更偏爱候选 A，但在同一前文后手动选中 1–2 次候选 B 写入 `015` 个人记忆，再清空缓存后重新预热并输入同前文与触发词。
- **预期**：用户习得搭配候选 B 排位稳居第 1 位（优先于通用模型先验 A）。

### 场景 4：无模型/损坏模型静默降级 & 设置页开关即时生效（`SC-004`）

- **操作**：
  1. 将 `BABEL_RERANKER_MODEL_PATH` 指向缺失或损坏文件构造 `LlamaNeuralContextPredictor` 与 `SessionController`；
  2. 在模型就绪状态下将 `SessionController.neuralRerankerEnabled` 设为 `false`。
- **预期**：两种场景均零崩溃、零阻塞、`neuralRerankerAvailable` 准确反映状态（缺失时为 `false`），候选排序完全回退为 `015` 统计重排（无历史时即 `013` 静态排序）。

### 场景 5：桌面工作台与 macOS IMKit 双向实时共享（`SC-005`）

- **操作**：在工作台路径选词/触发预热并确认 IMKit (`handleImeKeyDown`) 读取相同上下文，以及通过开关控制后对比两端候选序列。
- **预期**：两端共享完全一致的开关状态、缓存命中重排排序与降级回归效果。
