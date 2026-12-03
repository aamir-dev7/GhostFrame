#pragma once

#include <windows.h>

#include <optional>

#include "common/ipc/shared_defs_detail/session_namespace.h"

namespace ce::runtime {

inline constexpr wchar_t kSessionClaimName[] = CE_SESSION_CLAIM_NAME;

class SessionClaim {
public:
    enum class Refusal { None, Held, Unavailable };

    static std::optional<SessionClaim> TryAcquire(const wchar_t* name, Refusal* refusal = nullptr,
                                                  DWORD* error = nullptr);

    SessionClaim(SessionClaim&& other) noexcept;
    SessionClaim& operator=(SessionClaim&& other) noexcept;
    SessionClaim(const SessionClaim&) = delete;
    SessionClaim& operator=(const SessionClaim&) = delete;
    ~SessionClaim();

private:
    explicit SessionClaim(HANDLE handle) : handle_(handle) {}
    HANDLE handle_ = nullptr;
};

}
