#pragma once

namespace babel::session {

/// 进程级 macOS App Nap 防休眠 RAII 守护（析构时自动释放系统 Activity token）。
/// 防止后台 `Babel.app` 守护进程因系统节电被挂起或降频，从而导致 IMKit 按键 IPC 超时。
class MacOsAppNapGuard {
 public:
#if defined(__APPLE__)
  MacOsAppNapGuard();
  ~MacOsAppNapGuard();
#else
  MacOsAppNapGuard() = default;
  ~MacOsAppNapGuard() = default;
#endif

  MacOsAppNapGuard(const MacOsAppNapGuard &) = delete;
  MacOsAppNapGuard &operator=(const MacOsAppNapGuard &) = delete;
  MacOsAppNapGuard(MacOsAppNapGuard &&) = delete;
  MacOsAppNapGuard &operator=(MacOsAppNapGuard &&) = delete;

 private:
  void *m_token = nullptr;
};

}  // namespace babel::session
