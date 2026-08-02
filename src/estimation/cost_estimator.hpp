#ifndef SLAP_ESTIMATION_COST_ESTIMATOR_HPP
#define SLAP_ESTIMATION_COST_ESTIMATOR_HPP

#include "filter_space.hpp"
#include "sampling.hpp"

#include <vector>

namespace slap {

struct CostModel {
    double tQ = 1.0;
    std::vector<double> primitiveCost;
};

CostModel buildCostModel(const QueryProfile& profile, const FilterSpace& space);

}

#endif
