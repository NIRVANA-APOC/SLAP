#ifndef SLAP_PLANNING_FILTER_PLAN_HPP
#define SLAP_PLANNING_FILTER_PLAN_HPP

#include "abstraction_scheme.hpp"
#include "filter_space.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace slap {

struct FilterChannel {
    CandidateFilter filter;
    std::array<std::uint16_t, 4> conjuncts{};
    std::uint8_t conjunctCount = 0;
    double cost = 1.0;

    int conjunctCountInt() const { return static_cast<int>(conjunctCount); }
    int conjunct(int i) const { return static_cast<int>(conjuncts[static_cast<std::size_t>(i)]); }
};

struct FilterPlan {
    std::vector<FilterChannel> actions;
    double kappa = 0.0;
    double estimatedCandidates = 0.0;
    std::size_t poolSize = 0;
    std::string stopReason;
};

}

#endif
