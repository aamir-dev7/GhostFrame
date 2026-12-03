#pragma once

#include <functional>
#include <memory>

namespace ce::wgc {

enum class BorderAccess : int { Pending = 0, Allowed, Denied, Unavailable };

const char* BorderAccessName(BorderAccess access);

class BorderAccessRequest {
public:
    using Ask = std::function<BorderAccess()>;
    explicit BorderAccessRequest(Ask ask);
    ~BorderAccessRequest();
    BorderAccessRequest(const BorderAccessRequest&) = delete;
    BorderAccessRequest& operator=(const BorderAccessRequest&) = delete;

    void Start();
    BorderAccess State() const;
    bool WaitAnswered(unsigned long timeoutMs) const;

    struct Shared;

private:
    std::shared_ptr<Shared> shared_;
};

BorderAccessRequest& SystemBorderAccess();

}
