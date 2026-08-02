#ifndef SLAP_EXECUTION_FILTER_EXECUTOR_HPP
#define SLAP_EXECUTION_FILTER_EXECUTOR_HPP

#include "filter_plan.hpp"
#include "filter_space.hpp"
#include "graph_index.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace slap {

struct ExecutionResult {

    std::vector<std::vector<VertexId>> candidates;
    std::vector<std::size_t> candidateCounts;
    bool emptyDomain = false;
};

ExecutionResult executeFilterPlan(const GraphIndex& index,
                                  const FilterSpace& space,
                                  const FilterPlan& plan);

bool keepFilter(const GraphIndex& index, const FilterSpace& space,
                const FilterChannel& channel, int root, VertexId candidate,
                const ExactEvaluator& evaluator);

}

#endif
