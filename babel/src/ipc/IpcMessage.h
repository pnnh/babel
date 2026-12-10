#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace babel::ipc {

enum class MessageType {
  Unknown,
  Hello,
  KeyDown,
  PollPreview,
  Reset,
  Commit,
  Heartbeat,
  RequestTeachingTip,
  SyncMode
};

std::string messageTypeToString(MessageType type);
MessageType stringToMessageType(const std::string &str);

struct KeyDownPayload {
  int keyCode = 0;
  int modifiers = 0;
  std::string characters;
  std::string clientAppId = "default";
};

struct KeyDownResponsePayload {
  bool consumed = false;
  std::string action;  // "NONE", "UPDATE_PREEDIT", "COMMIT_TEXT"
  std::string markedText;
  std::string commitText;
  std::vector<std::string> candidates;  ///< 当前页候选词列表（最多 5 项，对应 1~5）
  int pageIndex = 0;                    ///< 当前页码（从 0 开始）
  int totalPages = 0;                   ///< 总页数
  std::string previewText;              ///< 整句实时英文主输出（快流规整或慢流 AI 译写）
  std::string previewState;             ///< 预览生成状态（Idle/Debouncing/Generating/Ready/Stale）
  std::string learningTip;              ///< 慢流简短中文语义核对句（开启开关时非空）
  std::string candidateHint;            ///< 纯字母词元三类词库零命中时的中性提醒文案（不可选中）
  int cursorPosition = -1;              ///< markedText 内 UTF-16 光标偏移（-1 表示回退至末尾）
  std::string teachingTip;              ///< 按需生成的简体中文教学解析正文
  std::string teachingState = "Idle";   ///< 教学提示状态（Idle/Generating/Ready/Error）
  bool teachingVisible = false;         ///< 系统输入法浮窗右下教学提示栏是否展开
  std::string inputMode;                ///< 当前生效输入模式（默认空串，由 SessionController 按当前 appKey 填充；线缆层兜底 "Word"）
  bool modeChanged = false;             ///< 本次按键或同步是否触发模式切换
};

struct HelloResponsePayload {
  std::string version = "0.1.0";
  std::string daemonStatus = "READY";
  bool modelAvailable = false;
  std::string modelPath;
  std::string inputMode = "Word";
};

struct IpcMessage {
  uint64_t seq = 0;
  MessageType type = MessageType::Unknown;
  std::string rawPayloadJson = "{}";

  /// 序列化为 [4字节网络大端序长度] + [JSON 字节流]
  std::vector<uint8_t> serialize() const;

  /// 从 JSON 字符串解析消息实体
  static std::optional<IpcMessage> fromJson(const std::string &jsonStr);

  /// 快捷构造响应报文
  static IpcMessage makeKeyDownResponse(uint64_t seq, const KeyDownResponsePayload &payload,
                                        MessageType responseType = MessageType::KeyDown);
  static IpcMessage makeHelloResponse(uint64_t seq, const HelloResponsePayload &payload);
};

/// 分帧解码助手：从字节缓冲区尝试提取一帧完整的报文。
/// 成功提取则返回该报文并从 buffer 前端移除已消费数据；字节不足返回 std::nullopt。
std::optional<IpcMessage> tryExtractFrame(std::vector<uint8_t> &buffer);

}  // namespace babel::ipc

