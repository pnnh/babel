#include "babel/src/session/ImeKeyEvent.h"

namespace babel::session {
namespace {

bool isPrintableAsciiOrUtf8(const std::string &characters) {
  if (characters.empty()) {
    return false;
  }
  const unsigned char first = static_cast<unsigned char>(characters[0]);
  return first >= 0x20 && first != 0x7F;
}

void finalizeCharacterFallback(ImeKeyEvent &event) {
  if (event.characters == " ") {
    event.key = ImeKey::Space;
  } else if (event.characters == "-") {
    event.key = ImeKey::Minus;
  } else if (event.characters == "=") {
    event.key = ImeKey::Equal;
  } else if (event.characters == "\\") {
    event.key = ImeKey::Backslash;
  } else if (isPrintableAsciiOrUtf8(event.characters)) {
    event.key = ImeKey::Printable;
  }
}

}  // namespace

ImeKeyEvent translateMacOsKeyEvent(int keyCode, const std::string &characters, int nativeModifiers) {
  ImeKeyEvent event;
  event.characters = characters;

  // macOS NSEventModifierFlag: Shift(1<<17), Control(1<<18), Option(1<<19), Command(1<<20)
  if ((nativeModifiers & (1 << 17)) != 0) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Shift);
  }
  if ((nativeModifiers & (1 << 19)) != 0) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Alt);
  }
  if ((nativeModifiers & (1 << 18)) != 0) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Control);
  }
  if ((nativeModifiers & (1 << 20)) != 0) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Meta);
  }

  switch (keyCode) {
    case 123:
      event.key = ImeKey::Left;
      return event;
    case 124:
      event.key = ImeKey::Right;
      return event;
    case 115:
      event.key = ImeKey::Home;
      return event;
    case 119:
      event.key = ImeKey::End;
      return event;
    case 51:
      event.key = ImeKey::Backspace;
      return event;
    case 117:
      event.key = ImeKey::ForwardDelete;
      return event;
    case 48:
      event.key = ImeKey::Tab;
      return event;
    case 36:
    case 76:
      event.key = ImeKey::Enter;
      return event;
    case 53:
      event.key = ImeKey::Escape;
      return event;
    case 49:
      event.key = ImeKey::Space;
      return event;
    case 27:
      event.key = ImeKey::Minus;
      return event;
    case 24:
      event.key = ImeKey::Equal;
      return event;
    case 44:
      event.key = ImeKey::Slash;
      return event;
    case 42:
      event.key = ImeKey::Backslash;
      return event;
    default:
      break;
  }

  finalizeCharacterFallback(event);
  return event;
}

ImeKeyEvent translateWindowsKeyEvent(unsigned int virtualKey, const std::string &characters,
                                     unsigned int nativeModifiers) {
  ImeKeyEvent event;
  event.characters = characters;

  // Win32 MOD_ALT(0x1), MOD_CONTROL(0x2), MOD_SHIFT(0x4), MOD_WIN(0x8)
  if ((nativeModifiers & 0x04u) != 0u) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Shift);
  }
  if ((nativeModifiers & 0x01u) != 0u) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Alt);
  }
  if ((nativeModifiers & 0x02u) != 0u) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Control);
  }
  if ((nativeModifiers & 0x08u) != 0u) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Meta);
  }

  // Win32 Virtual-Key Codes
  switch (virtualKey) {
    case 0x25u:  // VK_LEFT
      event.key = ImeKey::Left;
      return event;
    case 0x27u:  // VK_RIGHT
      event.key = ImeKey::Right;
      return event;
    case 0x24u:  // VK_HOME
      event.key = ImeKey::Home;
      return event;
    case 0x23u:  // VK_END
      event.key = ImeKey::End;
      return event;
    case 0x08u:  // VK_BACK
      event.key = ImeKey::Backspace;
      return event;
    case 0x2Eu:  // VK_DELETE
      event.key = ImeKey::ForwardDelete;
      return event;
    case 0x09u:  // VK_TAB
      event.key = ImeKey::Tab;
      return event;
    case 0x0Du:  // VK_RETURN
      event.key = ImeKey::Enter;
      return event;
    case 0x1Bu:  // VK_ESCAPE
      event.key = ImeKey::Escape;
      return event;
    case 0x20u:  // VK_SPACE
      event.key = ImeKey::Space;
      return event;
    case 0xBDu:  // VK_OEM_MINUS
      event.key = ImeKey::Minus;
      return event;
    case 0xBBu:  // VK_OEM_PLUS ('=')
      event.key = ImeKey::Equal;
      return event;
    case 0xBFu:  // VK_OEM_2 ('/')
      event.key = ImeKey::Slash;
      return event;
    case 0xDCu:  // VK_OEM_5 ('\\')
      event.key = ImeKey::Backslash;
      return event;
    default:
      break;
  }

  finalizeCharacterFallback(event);
  return event;
}

ImeKeyEvent translateLinuxKeyEvent(unsigned int keysym, const std::string &characters, unsigned int nativeModifiers) {
  ImeKeyEvent event;
  event.characters = characters;

  // X11 / Wayland 状态掩码：Shift(1<<0), Control(1<<2), Mod1/Alt(1<<3), Mod4/Super(1<<6)
  if ((nativeModifiers & (1u << 0)) != 0u) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Shift);
  }
  if ((nativeModifiers & (1u << 3)) != 0u) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Alt);
  }
  if ((nativeModifiers & (1u << 2)) != 0u) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Control);
  }
  if ((nativeModifiers & (1u << 6)) != 0u) {
    event.modifiers |= static_cast<unsigned int>(ImeModifier::Meta);
  }

  // X11 / XKB Keysyms
  switch (keysym) {
    case 0xFF51u:  // XK_Left
      event.key = ImeKey::Left;
      return event;
    case 0xFF53u:  // XK_Right
      event.key = ImeKey::Right;
      return event;
    case 0xFF50u:  // XK_Home
      event.key = ImeKey::Home;
      return event;
    case 0xFF57u:  // XK_End
      event.key = ImeKey::End;
      return event;
    case 0xFF08u:  // XK_BackSpace
      event.key = ImeKey::Backspace;
      return event;
    case 0xFFFFu:  // XK_Delete
      event.key = ImeKey::ForwardDelete;
      return event;
    case 0xFF09u:  // XK_Tab
      event.key = ImeKey::Tab;
      return event;
    case 0xFF0Du:  // XK_Return
    case 0xFF8Du:  // XK_KP_Enter
      event.key = ImeKey::Enter;
      return event;
    case 0xFF1Bu:  // XK_Escape
      event.key = ImeKey::Escape;
      return event;
    case 0x0020u:  // XK_space
      event.key = ImeKey::Space;
      return event;
    case 0x002Du:  // XK_minus
      event.key = ImeKey::Minus;
      return event;
    case 0x003Du:  // XK_equal
      event.key = ImeKey::Equal;
      return event;
    case 0x002Fu:  // XK_slash
      event.key = ImeKey::Slash;
      return event;
    case 0x005Cu:  // XK_backslash
      event.key = ImeKey::Backslash;
      return event;
    default:
      break;
  }

  finalizeCharacterFallback(event);
  return event;
}

}  // namespace babel::session
