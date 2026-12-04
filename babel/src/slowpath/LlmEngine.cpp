#include "babel/src/slowpath/LlmEngine.h"

#include <spdlog/spdlog.h>

#include <filesystem>
#include <system_error>

#if BABEL_HAVE_LLAMA_CPP
#include <llama.h>
#include <chrono>
#include <string>
#include <vector>
#endif

namespace babel::slowpath {

LlmEngine::LlmEngine(std::filesystem::path modelPath) : m_modelPath(std::move(modelPath)) { tryLoadModel(); }

LlmEngine::~LlmEngine() { releaseModel(); }

void LlmEngine::tryLoadModel() {
  std::error_code ec;
  if (!std::filesystem::exists(m_modelPath, ec) || ec) {
    spdlog::warn("LlmEngine: 模型文件不存在（{}），modelAvailable=false", m_modelPath.string());
    m_modelAvailable = false;
    return;
  }
  const auto size = std::filesystem::file_size(m_modelPath, ec);
  if (ec || size == 0) {
    spdlog::warn("LlmEngine: 模型文件损坏/为空（{}），modelAvailable=false", m_modelPath.string());
    m_modelAvailable = false;
    return;
  }

#if BABEL_HAVE_LLAMA_CPP
  llama_backend_init();
  llama_model_params mparams = llama_model_default_params();
#if defined(__APPLE__)
  mparams.n_gpu_layers = 999;  // macOS 启用 Metal 加速
#endif
  m_model = llama_model_load_from_file(m_modelPath.string().c_str(), mparams);
  if (!m_model) {
    spdlog::error("LlmEngine: llama_model_load_from_file 失败（{}），modelAvailable=false", m_modelPath.string());
    m_modelAvailable = false;
    return;
  }
  llama_context_params cparams = llama_context_default_params();
  cparams.n_ctx = 2048;
  m_ctx = llama_init_from_model(m_model, cparams);
  if (!m_ctx) {
    spdlog::error("LlmEngine: llama_init_from_model 失败，modelAvailable=false");
    llama_model_free(m_model);
    m_model = nullptr;
    m_modelAvailable = false;
    return;
  }
  m_modelAvailable = true;
#else
  spdlog::warn("LlmEngine: 本次构建未链接 llama-cpp（BABEL_HAVE_LLAMA_CPP=0），modelAvailable=false");
  m_modelAvailable = false;
#endif
}

void LlmEngine::releaseModel() {
#if BABEL_HAVE_LLAMA_CPP
  if (m_ctx) {
    llama_free(m_ctx);
    m_ctx = nullptr;
  }
  if (m_model) {
    llama_model_free(m_model);
    m_model = nullptr;
  }
#endif
}

QString LlmEngine::generate(const QString &normalizedInput, bool includeLearningTip) const {
  if (!m_modelAvailable) {
    return {};
  }
#if BABEL_HAVE_LLAMA_CPP
  // 每次生成前清空 KV cache，防止前后调用序列位置重叠累积
  llama_memory_clear(llama_get_memory(m_ctx), true);

  static constexpr char kSystemPrompt[] =
      "你是一个把中英文混杂或纯英文草稿整理为自然、通顺简体中文表达的助手。"
      "只输出改写后的标准简体中文句子，不要输出繁体中文，不要添加任何解释或前后缀。"
      "必须逐成分忠实保留原句中的全部实词与语义要素（包括时间词、否定词、程度副词、动词、量词与中心名词），"
      "不要漏译实词，不要擅自改变句式，也不要编造原文不存在的分句。"
      "例如：输入“I today不是很happy”输出“我今天不是很高兴”；"
      "输入“please send me a letter”输出“请给我寄一封信”。";

  static constexpr char kLearningTipInstructionSuffix[] =
      "完成标准中文译写结果后，你还必须紧接着原样输出标记"
      "\"<<<EN_TIP>>>\"，然后在该标记之后输出一句与原始草稿语义相关的地道"
      "英文表达建议；这句英文表达建议只能是地道英文表达本身，不得附加任何语法"
      "点讲解、解释或其他说明文字；除了"
      "\"标准中文译写结果 + <<<EN_TIP>>> + 英文表达建议\" 这三段内容之外，"
      "不得输出任何其他文字。";

  const std::string effectiveSystemPrompt =
      includeLearningTip ? std::string(kSystemPrompt) + kLearningTipInstructionSuffix : std::string(kSystemPrompt);
  const std::string prompt = std::string("<|im_start|>system\n") + effectiveSystemPrompt + "<|im_end|>\n" +
                             "<|im_start|>user\n" + normalizedInput.toStdString() + "<|im_end|>\n" +
                             "<|im_start|>assistant\n";

  const auto genStart = std::chrono::steady_clock::now();
  spdlog::info("[SlowPath] Generate start (learningTip={}): input='{}'", includeLearningTip,
               normalizedInput.toStdString());

  const llama_vocab *vocab = llama_model_get_vocab(m_model);
  std::vector<llama_token> tokens(prompt.size() + 16);
  const int32_t nTokens = llama_tokenize(vocab, prompt.c_str(), static_cast<int32_t>(prompt.size()), tokens.data(),
                                         static_cast<int32_t>(tokens.size()), /*add_special=*/true,
                                         /*parse_special=*/true);
  if (nTokens < 0) {
    spdlog::error("LlmEngine: 提示词 tokenize 失败");
    return {};
  }
  tokens.resize(static_cast<std::size_t>(nTokens));

  llama_batch batch = llama_batch_get_one(tokens.data(), static_cast<int32_t>(tokens.size()));
  if (llama_decode(m_ctx, batch) != 0) {
    spdlog::error("LlmEngine: 提示词 llama_decode 失败");
    return {};
  }

  constexpr int kMaxOutputTokens = 256;
  constexpr int kMaxOutputTokensWithLearningTip = 400;
  const int effectiveMaxOutputTokens = includeLearningTip ? kMaxOutputTokensWithLearningTip : kMaxOutputTokens;

  auto sparams = llama_sampler_chain_default_params();
  llama_sampler *smpl = llama_sampler_chain_init(sparams);
  // 译写改写场景优先确定性，使用贪心解码避免小模型随机抽样次优 token 导致漏字
  llama_sampler_chain_add(smpl, llama_sampler_init_greedy());

  std::string result;
  for (int i = 0; i < effectiveMaxOutputTokens; ++i) {
    const llama_token nextToken = llama_sampler_sample(smpl, m_ctx, -1);
    if (llama_vocab_is_eog(vocab, nextToken)) {
      break;
    }

    char buf[256] = {0};
    const int32_t written = llama_token_to_piece(vocab, nextToken, buf, sizeof(buf), 0, true);
    if (written > 0) {
      result.append(buf, static_cast<std::size_t>(written));
    }

    llama_token nextTokenArr[1] = {nextToken};
    llama_batch nextBatch = llama_batch_get_one(nextTokenArr, 1);
    if (llama_decode(m_ctx, nextBatch) != 0) {
      break;
    }
  }

  llama_sampler_free(smpl);
  const auto elapsedMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - genStart).count();
  spdlog::info("[SlowPath] Generate done ({}ms): output='{}'", elapsedMs, result);
  return QString::fromStdString(result);
#else
  Q_UNUSED(normalizedInput);
  Q_UNUSED(includeLearningTip);
  return {};
#endif
}

}  // namespace babel::slowpath
