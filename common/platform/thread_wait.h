#pragma once

#include <windows.h>
#include <thread>

#if defined(__has_include)
#if __has_include(<pthread.h>)
#include <pthread.h>
#endif
#endif

namespace ce {
namespace detail {

inline HANDLE ToWin32ThreadHandle(HANDLE nativeHandle) {
    return nativeHandle;
}

template <typename NativeHandle>
inline HANDLE ToWin32ThreadHandle(NativeHandle nativeHandle) {
    return static_cast<HANDLE>(pthread_gethandle(nativeHandle));
}

}

inline HANDLE Win32ThreadHandle(std::thread& thread) {
    return detail::ToWin32ThreadHandle(thread.native_handle());
}

}
