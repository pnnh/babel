#pragma once

#include <string>
#include <string_view>

namespace babel::session {

/// 工作流输入模式枚举（026-input-modes-and-reranker-upgrade）。
enum class InputMode {
  DirectEnglish,  ///< 纯英文直通模式：前端直接透传全部按键（仅拦截切模式快捷键），零干扰 IDE 与游戏
  Word,           ///< 字词模式（默认）：选词/空格即上屏，跳过慢流整句推理，保留统计与神经重排
  Sentence,       ///< 整句模式：完整中英混输 + 快慢双流 AI 英文整句改写与中文核对
};

/// 单键 `Alt+\` 三态严格循环顺序：纯英文 → 字词 → 整句 → 纯英文。
inline constexpr InputMode nextInputMode(InputMode mode) noexcept {
  switch (mode) {
    case InputMode::DirectEnglish:
      return InputMode::Word;
    case InputMode::Word:
      return InputMode::Sentence;
    case InputMode::Sentence:
      return InputMode::DirectEnglish;
  }
  return InputMode::Word;
}

inline std::string inputModeToString(InputMode mode) {
  switch (mode) {
    case InputMode::DirectEnglish:
      return "DirectEnglish";
    case InputMode::Word:
      return "Word";
    case InputMode::Sentence:
      return "Sentence";
  }
  return "Word";
}

inline InputMode stringToInputMode(std::string_view value) noexcept {
  if (value == "DirectEnglish") {
    return InputMode::DirectEnglish;
  }
  if (value == "Sentence") {
    return InputMode::Sentence;
  }
  return InputMode::Word;
}

}  // namespace babel::session
