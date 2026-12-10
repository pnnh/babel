#include "babel/src/session/MacOsAppNapGuard.h"

#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

namespace babel::session {

MacOsAppNapGuard::MacOsAppNapGuard() {
  @autoreleasepool {
    const NSActivityOptions options =
        NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical;
    id<NSObject> activity = [[NSProcessInfo processInfo]
        beginActivityWithOptions:options
                          reason:@"Babel IME daemon requires low-latency IPC handling"];
    if (activity != nil) {
      m_token = const_cast<void *>(CFRetain((__bridge CFTypeRef)activity));
    }
  }
}

MacOsAppNapGuard::~MacOsAppNapGuard() {
  if (m_token != nullptr) {
    @autoreleasepool {
      id<NSObject> activity = (__bridge id<NSObject>)m_token;
      [[NSProcessInfo processInfo] endActivity:activity];
      CFRelease(static_cast<CFTypeRef>(m_token));
      m_token = nullptr;
    }
  }
}

}  // namespace babel::session
