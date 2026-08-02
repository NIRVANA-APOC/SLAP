#ifndef SLAP_ESTIMATION_PRUNING_ESTIMATOR_HPP
#define SLAP_ESTIMATION_PRUNING_ESTIMATOR_HPP

#include "sampling.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace slap {

struct ComputeUnit {
    std::array<std::uint16_t, 4> conjuncts{};
    std::uint8_t conjunctCount = 0;
    double cost = 1.0;
};

struct PlanState {
    std::vector<std::vector<std::uint64_t>> alive;
    double candidates = 0.0;
    double kappa = 0.0;
};

class PruningEstimator {
public:
    PruningEstimator(const QueryProfile& profile,
                     const std::vector<ComputeUnit>& units);

    PlanState initialState() const;
    PlanState extend(const PlanState& parent, int unit) const;
    double primitiveRetention(int unit) const;

private:
    const QueryProfile& profile_;
    const std::vector<ComputeUnit>& units_;
    double emptyCandidates_ = 0.0;
};

}

#endif
