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

#if BABEL_HAVE_LLAMA_CPP
namespace {

bool runCompletionWithPrompt(llama_model *model, llama_context *ctx, const std::string &systemPrompt,
                             const std::string &userPrompt, int maxOutputTokens,
                             const std::atomic<bool> *cancelFlag, const char *logTag, std::string &outResult) {
  outResult.clear();
  llama_memory_clear(llama_get_memory(ctx), true);

  const std::string prompt = std::string("<|im_start|>system\n") + systemPrompt + "<|im_end|>\n" +
                             "<|im_start|>user\n" + userPrompt + "<|im_end|>\n" + "<|im_start|>assistant\n";

  const llama_vocab *vocab = llama_model_get_vocab(model);
  std::vector<llama_token> tokens(prompt.size() + 16);
  const int32_t nTokens = llama_tokenize(vocab, prompt.c_str(), static_cast<int32_t>(prompt.size()), tokens.data(),
                                         static_cast<int32_t>(tokens.size()), /*add_special=*/true,
                                         /*parse_special=*/true);
  if (nTokens < 0) {
    spdlog::error("LlmEngine [{}]: 提示词 tokenize 失败", logTag);
    return false;
  }
  tokens.resize(static_cast<std::size_t>(nTokens));

  if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
    spdlog::info("[{}] Cancelled before prompt decode", logTag);
    return false;
  }

  llama_batch batch = llama_batch_get_one(tokens.data(), static_cast<int32_t>(tokens.size()));
  if (llama_decode(ctx, batch) != 0) {
    spdlog::error("LlmEngine [{}]: 提示词 llama_decode 失败", logTag);
    return false;
  }
  if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
    spdlog::info("[{}] Cancelled after prompt decode", logTag);
    return false;
  }

  auto sparams = llama_sampler_chain_default_params();
  llama_sampler *smpl = llama_sampler_chain_init(sparams);
  llama_sampler_chain_add(smpl, llama_sampler_init_greedy());

  for (int i = 0; i < maxOutputTokens; ++i) {
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
      spdlog::info("[{}] Cancelled at token {}", logTag, i);
      llama_sampler_free(smpl);
      outResult.clear();
      return false;
    }

    const llama_token nextToken = llama_sampler_sample(smpl, ctx, -1);
    if (llama_vocab_is_eog(vocab, nextToken)) {
      break;
    }

    char buf[256] = {0};
    const int32_t written = llama_token_to_piece(vocab, nextToken, buf, sizeof(buf), 0, true);
    if (written > 0) {
      outResult.append(buf, static_cast<std::size_t>(written));
    }

    llama_token nextTokenArr[1] = {nextToken};
    llama_batch nextBatch = llama_batch_get_one(nextTokenArr, 1);
    if (llama_decode(ctx, nextBatch) != 0) {
      break;
    }
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
      spdlog::info("[{}] Cancelled after token decode {}", logTag, i);
      llama_sampler_free(smpl);
      outResult.clear();
      return false;
    }
  }

  llama_sampler_free(smpl);
  return true;
}

}  // namespace
#endif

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

  const std::string effectiveSystemPrompt =
      buildSlowPathSystemPrompt(includeLearningTip, hasAmbiguityGlossBlock(normalizedInput));
  constexpr int kMaxOutputTokens = 256;
  constexpr int kMaxOutputTokensWithGloss = 360;
  const int effectiveMaxOutputTokens = includeLearningTip ? kMaxOutputTokensWithGloss : kMaxOutputTokens;

  const auto genStart = std::chrono::steady_clock::now();
  spdlog::info("[SlowPath] Generate start (zhGloss={}): input='{}'", includeLearningTip,
               normalizedInput.toStdString());

  std::string result;
  if (!runCompletionWithPrompt(m_model, m_ctx, effectiveSystemPrompt, normalizedInput.toStdString(),
                               effectiveMaxOutputTokens, cancelFlag, "SlowPath", result)) {
    return {};
  }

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

QString LlmEngine::generateTeachingTip(const QString &rawDraft, const QString &englishOutput,
                                       const QString &chineseGloss, const std::atomic<bool> *cancelFlag) const {
  if (!m_modelAvailable || englishOutput.trimmed().isEmpty() ||
      (cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
    return {};
  }
#if BABEL_HAVE_LLAMA_CPP
  std::lock_guard<std::mutex> generateLock(m_generateMutex);
  if (!m_modelAvailable || !m_ctx || !m_model || (cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
    return {};
  }

  const std::string teachingSystemPrompt = buildTeachingTipSystemPrompt();
  const QString userPrompt = buildTeachingTipUserPrompt(rawDraft, englishOutput, chineseGloss);

  const auto genStart = std::chrono::steady_clock::now();
  spdlog::info("[TeachingTip] Generate start: english='{}'", englishOutput.toStdString());

  std::string result;
  constexpr int kMaxTeachingTokens = 160;
  if (!runCompletionWithPrompt(m_model, m_ctx, teachingSystemPrompt, userPrompt.toStdString(),
                               kMaxTeachingTokens, cancelFlag, "TeachingTip", result)) {
    return {};
  }

  const auto elapsedMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - genStart).count();
  QString cleaned = QString::fromStdString(result).trimmed();
  spdlog::info("[TeachingTip] Generate done ({}ms, {} chars)", elapsedMs, cleaned.size());
  return cleaned;
#else
  Q_UNUSED(rawDraft);
  Q_UNUSED(englishOutput);
  Q_UNUSED(chineseGloss);
  Q_UNUSED(cancelFlag);
  return {};
#endif
}

}  // namespace babel::slowpath
