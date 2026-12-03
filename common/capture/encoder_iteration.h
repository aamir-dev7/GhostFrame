#pragma once

namespace ce::encoder_iteration {

template <typename Steps, typename RunStep, typename IsTerminal, typename NextIteration>
bool RunSteps(const Steps& steps, RunStep&& runStep, IsTerminal&& isTerminal,
              NextIteration&& nextIteration) {
    for (const auto& step : steps) {
        runStep(step);
        if (isTerminal()) {
            return false;
        }
        if (nextIteration()) {
            return true;
        }
    }
    return true;
}

}
