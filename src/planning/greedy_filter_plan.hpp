#ifndef SLAP_PLANNING_GREEDY_FILTER_PLAN_HPP
#define SLAP_PLANNING_GREEDY_FILTER_PLAN_HPP

#include "filter_plan.hpp"
#include "pruning_estimator.hpp"
#include "sampling.hpp"

#include <cstddef>
#include <vector>

namespace slap {

struct PlannerConfig {
    int maxPlanLength = 4;
    double lambda = 2.0;
    std::size_t poolCap = 32;
    bool applyPoolPruning = true;

    double evaluationBudget = 0.0;

    double benefitNoiseZ = 1.0;
};

FilterPlan greedyFilterPlan(const QueryProfile& profile,
                            const FilterSpace& space,
                            const PlannerConfig& config);

}

#endif
