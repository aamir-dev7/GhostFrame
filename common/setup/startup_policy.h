#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ce::startup {

struct Preferences {
    bool service = false;
    bool elevated = false;
    bool autostart = false;
};

enum class Registration { None, UserRun, ElevatedTask };

enum class Action : uint32_t { Launch, InstallService, RemoveService, Autostart };

inline Registration SelectRegistration(const Preferences& preferences, bool administratorAccount) {
    if (!preferences.autostart)
        return Registration::None;
    return preferences.elevated && administratorAccount ? Registration::ElevatedTask : Registration::UserRun;
}

inline bool ShouldRequestElevation(bool controllerLaunch, bool alreadyElevated, const Preferences& preferences) {
    return controllerLaunch && !alreadyElevated && preferences.elevated;
}

template <typename Apply, typename Persist, typename Rollback>
unsigned long ApplyTransaction(Apply apply, Persist persist, Rollback rollback, unsigned long persistenceError,
                               unsigned long& rollbackError) {
    rollbackError = 0;
    const unsigned long error = apply();
    if (error)
        return error;
    if (persist())
        return 0;
    rollbackError = rollback();
    return persistenceError;
}

struct SetupPlan {
    Preferences desired;
    Action action = Action::Autostart;
    bool preferenceOnly = false;
    bool needsElevatedHelper = false;
};

inline SetupPlan PlanElevationService(const Preferences& stored, bool install) {
    SetupPlan plan;
    plan.desired = stored;
    plan.desired.service = install;
    plan.action = install ? Action::InstallService : Action::RemoveService;
    plan.needsElevatedHelper = true;
    return plan;
}

inline SetupPlan PlanRegistrationChange(const Preferences& stored, const Preferences& desired,
                                        bool administratorAccount) {
    SetupPlan plan;
    plan.desired = desired;
    plan.action = Action::Autostart;
    plan.needsElevatedHelper = SelectRegistration(stored, administratorAccount) == Registration::ElevatedTask ||
                               SelectRegistration(desired, administratorAccount) == Registration::ElevatedTask;
    return plan;
}

inline SetupPlan PlanApplicationAutostart(const Preferences& stored, bool enable, bool administratorAccount) {
    Preferences desired = stored;
    desired.autostart = enable;
    return PlanRegistrationChange(stored, desired, administratorAccount);
}

inline SetupPlan PlanLaunchElevated(const Preferences& stored, bool elevated, bool administratorAccount) {
    Preferences desired = stored;
    desired.elevated = elevated;
    if (stored.autostart)
        return PlanRegistrationChange(stored, desired, administratorAccount);
    SetupPlan plan;
    plan.desired = desired;
    plan.preferenceOnly = true;
    return plan;
}

template <typename Persist, typename Launch, typename ApplyNow>
unsigned long ExecutePlan(const SetupPlan& plan, bool processElevated, unsigned long persistenceError,
                          Persist persistPreferences, Launch launchHelper, ApplyNow applyInProcess) {
    if (plan.preferenceOnly)
        return persistPreferences(plan.desired) ? 0 : persistenceError;
    return plan.needsElevatedHelper && !processElevated ? launchHelper(plan) : applyInProcess(plan);
}

inline const char* ActionName(Action action) {
    switch (action) {
        case Action::Launch:
            return "launch";
        case Action::InstallService:
            return "service-install";
        case Action::RemoveService:
            return "service-remove";
        case Action::Autostart:
            return "autostart";
    }
    return "unknown";
}

enum class ElevationServiceState : int { Unknown = -1, Absent = 0, Installed = 1, Running = 2 };

inline const wchar_t* ElevationServiceLabel(ElevationServiceState state) {
    switch (state) {
        case ElevationServiceState::Running:
            return L"Use elevation service (running)";
        case ElevationServiceState::Installed:
            return L"Use elevation service (installed, stopped)";
        case ElevationServiceState::Absent:
        case ElevationServiceState::Unknown:
            break;
    }
    return L"Use elevation service (not installed)";
}

enum class AutostartState : int {
    Unknown = -1,
    Absent = 0,
    UserRun = 1,
    ElevatedTask = 2,
    Mismatch = 3,
};

inline AutostartState ClassifyAutostart(bool hasRun, bool runMatches, bool hasTask, bool taskMatches) {
    if (!hasRun && !hasTask)
        return AutostartState::Absent;
    if (hasRun && runMatches && !hasTask)
        return AutostartState::UserRun;
    if (hasTask && taskMatches && !hasRun)
        return AutostartState::ElevatedTask;
    return AutostartState::Mismatch;
}

inline bool AutostartSatisfies(AutostartState state, Registration expected) {
    switch (expected) {
        case Registration::None:
            return state == AutostartState::Absent;
        case Registration::UserRun:
            return state == AutostartState::UserRun;
        case Registration::ElevatedTask:
            return state == AutostartState::ElevatedTask;
    }
    return false;
}

inline bool PreferencesEqual(const Preferences& left, const Preferences& right) {
    return left.service == right.service && left.elevated == right.elevated && left.autostart == right.autostart;
}

// Self-heal decision used at application startup: repair is needed only when
// the user has autostart on (a stored preference) but the actual registration
// no longer matches it - the installer role failed, the entry was deleted, or
// the install folder moved. Absent preferences (portable first run, never
// installed) are all-false, so this stays false and nothing is registered.
inline bool NeedsAutostartRepair(const Preferences& stored, AutostartState current, bool administratorAccount) {
    if (!stored.autostart)
        return false;
    return !AutostartSatisfies(current, SelectRegistration(stored, administratorAccount));
}

inline bool AutostartPlanApplied(const SetupPlan& plan, const Preferences& stored, AutostartState current,
                                 bool administratorAccount) {
    return plan.action == Action::Autostart && !plan.preferenceOnly && PreferencesEqual(plan.desired, stored) &&
           AutostartSatisfies(current, SelectRegistration(plan.desired, administratorAccount));
}

inline std::optional<Registration> PlainAutostartChange(AutostartState current, bool enable) {
    if (enable)
        return current == AutostartState::UserRun ? std::nullopt : std::optional(Registration::UserRun);
    return current == AutostartState::Absent ? std::nullopt : std::optional(Registration::None);
}

inline constexpr wchar_t kApplicationAutostartName[] = L"GhostFrame";
inline constexpr wchar_t kApplicationAutostartArguments[] = L"--autostart --minimized";

struct AutostartTarget {
    std::wstring executable;
    std::wstring arguments;
    std::wstring name = kApplicationAutostartName;
};

inline bool IsValidAutostartName(std::wstring_view name) {
    if (name.empty() || name.size() > 64)
        return false;
    for (const wchar_t character : name) {
        const bool plain = (character >= L'0' && character <= L'9') || (character >= L'a' && character <= L'z') ||
                           (character >= L'A' && character <= L'Z');
        if (!plain && character != L'.' && character != L'-' && character != L'_')
            return false;
    }
    return true;
}

inline bool IsValidAutostartTarget(const AutostartTarget& target) {
    const std::wstring_view path = target.executable;
    const bool letter = !path.empty() && ((path[0] >= L'a' && path[0] <= L'z') || (path[0] >= L'A' && path[0] <= L'Z'));
    const bool drive = path.size() >= 4 && letter && path[1] == L':' && path[2] == L'\\';
    const bool unc = path.size() >= 4 && path[0] == L'\\' && path[1] == L'\\';
    if (!IsValidAutostartName(target.name) || (!drive && !unc) || path.size() + target.arguments.size() > 32000)
        return false;
    for (const wchar_t character : path) {
        if (character < L' ' || character == L'"')
            return false;
    }
    for (const wchar_t character : target.arguments) {
        if (character < L' ')
            return false;
    }
    return true;
}

}
