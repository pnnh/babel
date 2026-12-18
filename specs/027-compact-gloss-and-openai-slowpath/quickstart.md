# 快速验证指南: 027-compact-gloss-and-openai-slowpath

**特性目录**: [specs/027-compact-gloss-and-openai-slowpath](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath)  
**日期**: 2026-12-18

---

## 1. 自动化编译与 CTest 验证

```bash
# 1) 全量编译主程序与所有 GoogleTest 目标
cmake --build /Users/Larry/Projects/pnnh/babel/build/macos --config Debug --target ALL_BUILD -j 8

# 2) 运行全量 CTest（含紧凑歧义参考表、两档精简、Mock OpenAI HTTP 后端与现有全套回归）
ctest --test-dir /Users/Larry/Projects/pnnh/babel/build/macos -C Debug --output-on-failure

# 3) Swift 6 IMKit 前端编译检查
swiftc -O -parse-as-library -module-cache-path /Users/Larry/Projects/pnnh/babel/build/macos/.cache \
  -framework Cocoa -framework InputMethodKit \
  -o /tmp/BabelIMKCheck /Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/*.swift && rm -f /tmp/BabelIMKCheck
```

---

## 2. 端到端手动实测（对接 DGX Spark Ollama / llama-server）

1. 启动 `Babel.app` 打开工作台，点击右上角 `⚙️` 进入设置页：
   - 确认本地推荐档位仅展示 **低档（7B）** 与 **高档（14B）** 两档。
   - 将慢流推理提供方切换为 **远端服务（OpenAI 兼容 API）**。
   - 填入 DGX Spark 地址（如 `http://<dgx-spark-ip>:11434/v1`）、模型名（如 `qwen3:30b-a3b`）、防抖 `300 ms` 并保存。
2. 切回主视图，切换到「整句」模式，直接输入混合句（**不按 `Tab` 或数字键手动选词**）：
   - 测试用例 A：`I want to mai a xin computer jintian using dgx`
     - 预期：英文主输出正确识别 `mai`→buy、`xin`→new、`jintian`→today、保留 `dgx`，输出如 `"I want to buy a new computer today using DGX."`。
   - 测试用例 B：`he is my friend and wo he ta went home`
     - 预期：前半句 `he` 保留英文 `He`，后半句 `he` 结合 `wo` / `ta` 消歧为“和”，输出语义完整的英文整句，且无 `<think>` 标签残留。
   - 测试用例 C（快速连打中断）：连续键入时确认旧请求被即时取消，不会出现上一词片段覆盖当前句尾的情况。
