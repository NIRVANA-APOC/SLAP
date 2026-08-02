#ifndef SLAP_EXECUTION_MATCHING_ORDER_HPP
#define SLAP_EXECUTION_MATCHING_ORDER_HPP

#include "graph.hpp"

#include <vector>

namespace slap {

std::vector<int> candidateGreedyOrder(const QueryGraph& query,
                                      const std::vector<std::size_t>& candidateCounts);

}

#endif
