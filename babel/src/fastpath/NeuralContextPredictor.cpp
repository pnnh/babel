#include "babel/src/fastpath/NeuralContextPredictor.h"

#include <QString>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <system_error>
#include <utility>
#include <vector>

#include "babel/src/fastpath/UserLexiconStore.h"

#if BABEL_HAVE_LLAMA_CPP
#include <llama.h>
#endif

namespace babel::fastpath {

double NeuralPredictionSnapshot::scoreForSurface(const std::string &surface) const {
  if (pieceProbs.empty() || surface.empty()) {
    return 0.0;
  }
  const std::string norm = UserLexiconStore::normalizeToken(surface);
  if (norm.empty()) {
    return 0.0;
  }

  const auto exactIt = pieceProbs.find(norm);
  if (exactIt != pieceProbs.end()) {
    return exactIt->second;
  }

  // 多汉字中文词组若未被 tokenizer 合并成单一词片，回退为首字语义概率 × 0.5
  const QString qNorm = QString::fromUtf8(norm.data(), static_cast<int>(norm.size()));
  if (qNorm.size() > 1 && qNorm[0].unicode() > 127 && qNorm[0].isLetter()) {
    const std::string firstCharUtf8 = qNorm.left(1).toUtf8().toStdString();
    const auto firstIt = pieceProbs.find(firstCharUtf8);
    if (firstIt != pieceProbs.end()) {
      return firstIt->second * kCjkFirstCharDecay;
    }
  }
  return 0.0;
}

LlamaNeuralContextPredictor::LlamaNeuralContextPredictor(std::filesystem::path modelPath)
    : m_modelPath(std::move(modelPath)) {
  tryLoadModel();
}

LlamaNeuralContextPredictor::~LlamaNeuralContextPredictor() {
  std::lock_guard<std::mutex> lock(m_mutex);
  releaseModel();
}

std::string LlamaNeuralContextPredictor::modelName() const {
  if (!m_available || m_modelPath.empty()) {
    return {};
  }
  return m_modelPath.filename().string();
}

void LlamaNeuralContextPredictor::tryLoadModel() {
  if (m_modelPath.empty()) {
    m_available = false;
    return;
  }
  std::error_code ec;
  if (!std::filesystem::is_regular_file(m_modelPath, ec) || ec) {
    spdlog::warn("LlamaNeuralContextPredictor: 轻量重排模型不存在（{}），自动降级使用统计重排",
                 m_modelPath.string());
    m_available = false;
    return;
  }
  const auto fileSize = std::filesystem::file_size(m_modelPath, ec);
  if (ec || fileSize < 4) {
    spdlog::warn("LlamaNeuralContextPredictor: 轻量重排模型文件过小或不可读（{}），降级",
                 m_modelPath.string());
    m_available = false;
    return;
  }

  // 快速校验 GGUF 4 字节魔数，拦截非模型/损坏占位文件
  {
    std::ifstream ifs(m_modelPath, std::ios::binary);
    char magic[4] = {0, 0, 0, 0};
    if (!ifs.read(magic, 4) || magic[0] != 'G' || magic[1] != 'G' || magic[2] != 'U' || magic[3] != 'F') {
      spdlog::warn("LlamaNeuralContextPredictor: 轻量重排模型 GGUF 魔数非法（{}），降级",
                   m_modelPath.string());
      m_available = false;
      return;
    }
  }

#if BABEL_HAVE_LLAMA_CPP
  llama_backend_init();
  llama_model_params mparams = llama_model_default_params();
#if defined(__APPLE__)
  mparams.n_gpu_layers = 999;
#endif
  m_model = llama_model_load_from_file(m_modelPath.string().c_str(), mparams);
  if (!m_model) {
    spdlog::warn("LlamaNeuralContextPredictor: llama_model_load_from_file 失败（{}），降级",
                 m_modelPath.string());
    m_available = false;
    return;
  }

  llama_context_params cparams = llama_context_default_params();
  cparams.n_ctx = kContextSize;
  cparams.n_batch = kContextSize;
  m_ctx = llama_init_from_model(m_model, cparams);
  if (!m_ctx) {
    spdlog::warn("LlamaNeuralContextPredictor: llama_init_from_model 失败（{}），降级",
                 m_modelPath.string());
    llama_model_free(m_model);
    m_model = nullptr;
    m_available = false;
    return;
  }
  m_available = true;
  spdlog::info("LlamaNeuralContextPredictor: 已就绪（{}）", m_modelPath.filename().string());
#else
  spdlog::warn("LlamaNeuralContextPredictor: 构建未链接 llama-cpp（BABEL_HAVE_LLAMA_CPP=0），降级");
  m_available = false;
#endif
}

void LlamaNeuralContextPredictor::releaseModel() {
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
  m_available = false;
}

std::optional<NeuralPredictionSnapshot> LlamaNeuralContextPredictor::predictNextTokenProbs(
    const std::string &promptText) {
  std::lock_guard<std::mutex> lock(m_mutex);
  if (!m_available || promptText.empty()) {
    return std::nullopt;
  }

#if BABEL_HAVE_LLAMA_CPP
  if (!m_model || !m_ctx) {
    return std::nullopt;
  }
  llama_memory_clear(llama_get_memory(m_ctx), true);

  const llama_vocab *vocab = llama_model_get_vocab(m_model);
  if (!vocab) {
    return std::nullopt;
  }

  std::vector<llama_token> tokens(promptText.size() + 16);
  int32_t nTokens = llama_tokenize(vocab, promptText.c_str(), static_cast<int32_t>(promptText.size()),
                                   tokens.data(), static_cast<int32_t>(tokens.size()),
                                   /*add_special=*/true, /*parse_special=*/false);
  if (nTokens < 0) {
    tokens.resize(static_cast<std::size_t>(-nTokens));
    nTokens = llama_tokenize(vocab, promptText.c_str(), static_cast<int32_t>(promptText.size()),
                             tokens.data(), static_cast<int32_t>(tokens.size()),
                             /*add_special=*/true, /*parse_special=*/false);
  }
  if (nTokens <= 0) {
    return std::nullopt;
  }
  tokens.resize(static_cast<std::size_t>(nTokens));

  constexpr std::size_t kMaxPromptTokens = kContextSize - 4;
  if (tokens.size() > kMaxPromptTokens) {
    tokens.erase(tokens.begin(), tokens.end() - static_cast<std::ptrdiff_t>(kMaxPromptTokens));
  }

  llama_batch batch = llama_batch_get_one(tokens.data(), static_cast<int32_t>(tokens.size()));
  if (llama_decode(m_ctx, batch) != 0) {
    spdlog::warn("LlamaNeuralContextPredictor: llama_decode 失败");
    return std::nullopt;
  }

  const float *logits = llama_get_logits_ith(m_ctx, -1);
  const int32_t nVocab = llama_vocab_n_tokens(vocab);
  if (!logits || nVocab <= 0) {
    return std::nullopt;
  }

  double maxLogit = -1e30;
  std::vector<std::pair<llama_token, float>> scoredTokens;
  scoredTokens.reserve(static_cast<std::size_t>(nVocab));
  for (int32_t i = 0; i < nVocab; ++i) {
    const float v = logits[i];
    if (std::isfinite(v)) {
      if (static_cast<double>(v) > maxLogit) {
        maxLogit = static_cast<double>(v);
      }
      scoredTokens.emplace_back(static_cast<llama_token>(i), v);
    }
  }
  if (scoredTokens.empty()) {
    return std::nullopt;
  }

  double sumExp = 0.0;
  for (const auto &[tid, v] : scoredTokens) {
    sumExp += std::exp(static_cast<double>(v) - maxLogit);
  }
  const double logSumExp = maxLogit + std::log(std::max(1e-12, sumExp));

  const std::size_t topK = std::min(kTopKTokens, scoredTokens.size());
  std::nth_element(scoredTokens.begin(), scoredTokens.begin() + static_cast<std::ptrdiff_t>(topK),
                   scoredTokens.end(), [](const auto &a, const auto &b) { return a.second > b.second; });

  NeuralPredictionSnapshot snapshot;
  snapshot.pieceProbs.reserve(topK);
  char buf[256] = {0};
  for (std::size_t i = 0; i < topK; ++i) {
    const llama_token tid = scoredTokens[i].first;
    if (llama_vocab_is_eog(vocab, tid)) {
      continue;
    }
    const int32_t written = llama_token_to_piece(vocab, tid, buf, sizeof(buf), 0, false);
    if (written <= 0 || written >= static_cast<int32_t>(sizeof(buf))) {
      continue;
    }
    const std::string normPiece =
        UserLexiconStore::normalizeToken(std::string(buf, static_cast<std::size_t>(written)));
    if (normPiece.empty()) {
      continue;
    }
    const double prob = std::exp(static_cast<double>(scoredTokens[i].second) - logSumExp);
    double &slot = snapshot.pieceProbs[normPiece];
    if (prob > slot) {
      slot = prob;
    }
  }
  return snapshot;
#else
  return std::nullopt;
#endif
}

}  // namespace babel::fastpath
