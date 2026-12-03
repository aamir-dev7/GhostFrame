#pragma once

#include <filesystem>

#include "common/logging/logging.h"
#include "common/graphics/vulkan_layer_registration.h"
#include "common/platform/package_module.h"

inline ce::vulkan_layer::RegistrationPlan BuildControllerVulkanRegistrationPlan() {
    const std::filesystem::path baseDir(ce::package::PackageDirectory());
    if (baseDir.empty()) {
        LogError("[Controller] Failed to resolve the package directory for Vulkan layer registration");
        return {};
    }

    return ce::vulkan_layer::BuildRegistrationPlan(baseDir, ce::vulkan_layer::RegistrationMode::Auto,
                                                   ce::vulkan_layer::IsCurrentProcessElevated());
}

class VulkanLayerResidency {
public:
    VulkanLayerResidency() : plan_(BuildControllerVulkanRegistrationPlan()) {
        ce::vulkan_layer::LogRegistrationPlan(plan_);
        if (!ce::vulkan_layer::RepairOwnedRegistrations(plan_)) {
            LogWarn("[Controller] Vulkan layer registration repair was incomplete");
        }
        active_ = ce::vulkan_layer::ApplyRegistrationPlan(plan_, true);
        if (!active_) {
            LogError("[Controller] Vulkan layer registration failed");
        } else {
            LogInfo(
                "[Controller] Vulkan layer registration is resident; it survives this process so Vulkan titles "
                "started before GhostFrame can still be injected late");
        }
    }

    bool IsActive() const {
        return active_;
    }

private:
    ce::vulkan_layer::RegistrationPlan plan_;
    bool active_ = false;
};
