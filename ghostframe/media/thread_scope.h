#pragma once

#include <type_traits>

namespace ce {

class ThreadScope {
public:
    using Body = void (*)(void* arg);
    using RunFn = void (*)(void* context, Body body, void* arg);

    ThreadScope() = default;
    ThreadScope(RunFn run, void* context) : run_(run), context_(context) {}

    template <typename Callable>
    void Run(Callable&& body) const {
        if (!run_) {
            body();
            return;
        }
        run_(context_, [](void* arg) { (*static_cast<std::remove_reference_t<Callable>*>(arg))(); }, &body);
    }

private:
    RunFn run_ = nullptr;
    void* context_ = nullptr;
};

}
