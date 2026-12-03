#include "target_launcher.h"

#include <memory>
#include <string>
#include <utility>

#include "ghostframe/injection/injection.h"

namespace ce::runtime {

namespace {

class InjectionManagerInjector final : public TargetInjector {
public:
    InjectionManagerInjector(const AppConfig& snapshot, std::wstring packageDir)
        : snapshot_(snapshot), packageDir_(std::move(packageDir)) {}

    bool InjectEarly(uint32_t processId, void* suspendedMainThread) override {
        return Manager().InjectEarly(processId, suspendedMainThread);
    }

    bool InjectResumed(uint32_t processId, const std::string& fileName) override {
        return Manager().Inject(processId, fileName);
    }

private:
    InjectionManager& Manager() {
        if (!manager_) {
            manager_ = std::make_unique<InjectionManager>(snapshot_, InjectionEnvironment{packageDir_, false});
        }
        return *manager_;
    }

    AppConfig snapshot_;
    std::wstring packageDir_;
    std::unique_ptr<InjectionManager> manager_;
};

}

TargetLauncher::TargetLauncher(const AppConfig& snapshot, std::wstring packageDir)
    : TargetLauncher(std::make_unique<InjectionManagerInjector>(snapshot, std::move(packageDir))) {}

}
