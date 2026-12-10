#pragma once

#include <string>

namespace babel::session {

/// 平台无关输入法逻辑键枚举（隔离 macOS / Windows / Linux 物理键码差异）。
enum class ImeKey {
  Unknown,
  Left,
  Right,
  Home,
  End,
  Backspace,
  ForwardDelete,
  Enter,
  Escape,
  Space,
  Tab,
  Minus,
  Equal,
  Slash,
  Backslash,
  Printable,
};

/// 平台无关修饰键标志位。
enum class ImeModifier : unsigned int {
  None = 0,
  Shift = 1u << 0,
  Alt = 1u << 1,      ///< macOS Option / Windows Alt / Linux Alt
  Control = 1u << 2,
  Meta = 1u << 3,     ///< macOS Command / Windows Win / Linux Super
};

inline constexpr unsigned int operator|(ImeModifier lhs, ImeModifier rhs) {
  return static_cast<unsigned int>(lhs) | static_cast<unsigned int>(rhs);
}

inline constexpr bool hasImeModifier(unsigned int mask, ImeModifier mod) {
  return (mask & static_cast<unsigned int>(mod)) != 0u;
}

/// 平台无关按键事件载荷，由各平台适配器转换为统一结构后交由 SessionController 处理。
struct ImeKeyEvent {
  ImeKey key = ImeKey::Unknown;
  std::string characters;
  unsigned int modifiers = 0;
};

/// macOS 物理键码（US ANSI）与 NSEvent.ModifierFlags 转换适配器。
ImeKeyEvent translateMacOsKeyEvent(int keyCode, const std::string &characters, int nativeModifiers);

/// Windows 虚拟键码（VK_*）与 Win32 修饰键位（MOD_ALT=0x1, MOD_CONTROL=0x2, MOD_SHIFT=0x4, MOD_WIN=0x8）转换适配器。
ImeKeyEvent translateWindowsKeyEvent(unsigned int virtualKey, const std::string &characters,
                                     unsigned int nativeModifiers);

/// Linux X11/Wayland Keysym（XK_*）与 X11 State 修饰位（Shift=1<<0, Control=1<<2, Mod1/Alt=1<<3, Mod4/Super=1<<6）转换适配器。
ImeKeyEvent translateLinuxKeyEvent(unsigned int keysym, const std::string &characters, unsigned int nativeModifiers);

}  // namespace babel::session
