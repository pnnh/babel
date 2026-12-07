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

QString LlmEngine::generate(const QString &normalizedInput, bool includeLearningTip,
                            const std::atomic<bool> *cancelFlag) const {
  if (!m_modelAvailable || (cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
    return {};
  }
#if BABEL_HAVE_LLAMA_CPP
  std::lock_guard<std::mutex> generateLock(m_generateMutex);
  if (!m_modelAvailable || !m_ctx || !m_model || (cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
    return {};
  }

  // 每次生成前清空 KV cache，防止前后调用序列位置重叠累积
  llama_memory_clear(llama_get_memory(m_ctx), true);

  static constexpr char kEnglishOnlySystemPrompt[] =
      "你是一个中英混杂草稿转写与英文纠错助手。用户会输入中文、拼音或辅助码混杂草稿，或者存在拼写/语法/冠词/搭配问题的英文草稿。"
      "你的唯一任务是将其改写为一条完整、自然、地道且语法正确的英文整句。"
      "严格规则："
      "1. 必须完整保留原句的全部主语、谓语、宾语、否定词、时态与核心语义，绝不允许删减主句或只输出局部名词短语。"
      "2. 若原文包含英文，必须检查并修正全部语法与用词错误：包括冠词误用（紧接辅音音素词前误用 an 须改为 a，元音音素前误用 a 须改为 an）、主谓一致、时态、单复数、拼写、连字符、介词与多余大写。"
      "3. 只输出这一条最终英文整句本身，不要输出中文，不要添加任何解释或前后缀。\n"
      "示例：\n"
      "输入：我 today不是很happy\n"
      "输出：I'm not very happy today.\n"
      "输入：没有吃饭也会饿为什么\n"
      "输出：Why do I feel hungry even without eating?\n"
      "输入：she want buy an book yesterday\n"
      "输出：She wanted to buy a book yesterday.";

  static constexpr char kEnglishWithZhGlossSystemPrompt[] =
      "你是一个中英混杂草稿转写与英文纠错助手。用户会输入中文、拼音或辅助码混杂草稿，或者存在拼写/语法/冠词/搭配问题的英文草稿。"
      "请严格按“完整英文整句<<<ZH_GLOSS>>>简短简体中文核对句”格式输出两段内容："
      "1. 分隔符 <<<ZH_GLOSS>>> 之前：必须是一条完整、自然、地道且语法正确的英文整句，完整保留原句主语、谓语、宾语、否定与时态语义；若原文包含英文，必须修正冠词误用（紧接辅音音素词前误用 an 须改为 a，元音音素前误用 a 须改为 an）、主谓一致、时态、单复数、拼写、连字符、搭配与多余大写，绝不允许遗漏主句或退化为局部短语。"
      "2. 紧接着原样输出分隔符 <<<ZH_GLOSS>>> 。"
      "3. 分隔符之后：输出一句简短、自然的简体中文语义核对句，仅用于帮助用户确认英文输出是否忠实于原意。"
      "4. 除上述两段与分隔符之外，禁止输出任何解释、标号或多余文字。\n"
      "示例：\n"
      "输入：我 today不是很happy\n"
      "输出：I'm not very happy today.<<<ZH_GLOSS>>>我今天不是很高兴。\n"
      "输入：没有吃饭也会饿为什么\n"
      "输出：Why do I feel hungry even without eating?<<<ZH_GLOSS>>>为什么没吃饭还会觉得饿？\n"
      "输入：she want buy an book yesterday\n"
      "输出：She wanted to buy a book yesterday.<<<ZH_GLOSS>>>她昨天想买一本书。";

  const std::string effectiveSystemPrompt =
      includeLearningTip ? std::string(kEnglishWithZhGlossSystemPrompt) : std::string(kEnglishOnlySystemPrompt);
  const std::string prompt = std::string("<|im_start|>system\n") + effectiveSystemPrompt + "<|im_end|>\n" +
                             "<|im_start|>user\n" + normalizedInput.toStdString() + "<|im_end|>\n" +
                             "<|im_start|>assistant\n";

  const auto genStart = std::chrono::steady_clock::now();
  spdlog::info("[SlowPath] Generate start (zhGloss={}): input='{}'", includeLearningTip,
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

  if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
    spdlog::info("[SlowPath] Generate cancelled before prompt decode");
    return {};
  }

  llama_batch batch = llama_batch_get_one(tokens.data(), static_cast<int32_t>(tokens.size()));
  if (llama_decode(m_ctx, batch) != 0) {
    spdlog::error("LlmEngine: 提示词 llama_decode 失败");
    return {};
  }
  if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
    spdlog::info("[SlowPath] Generate cancelled after prompt decode");
    return {};
  }

  constexpr int kMaxOutputTokens = 256;
  constexpr int kMaxOutputTokensWithGloss = 360;
  const int effectiveMaxOutputTokens = includeLearningTip ? kMaxOutputTokensWithGloss : kMaxOutputTokens;

  auto sparams = llama_sampler_chain_default_params();
  llama_sampler *smpl = llama_sampler_chain_init(sparams);
  // 译写改写场景优先确定性，使用贪心解码避免小模型随机抽样次优 token 导致漏字
  llama_sampler_chain_add(smpl, llama_sampler_init_greedy());

  std::string result;
  for (int i = 0; i < effectiveMaxOutputTokens; ++i) {
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
      spdlog::info("[SlowPath] Generate cancelled at token {}", i);
      llama_sampler_free(smpl);
      return {};
    }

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
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
      spdlog::info("[SlowPath] Generate cancelled after token decode {}", i);
      llama_sampler_free(smpl);
      return {};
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
  Q_UNUSED(cancelFlag);
  return {};
#endif
}

}  // namespace babel::slowpath
