#ifndef SLAP_EXECUTION_FILTER_KERNELS_HPP
#define SLAP_EXECUTION_FILTER_KERNELS_HPP

#include "abstraction_scheme.hpp"
#include "graph_index.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace slap {

inline bool keepDegreeR0(const GraphIndex& index, const QueryDemand& demand,
                         VertexId candidate) {
    return index.degree[static_cast<std::size_t>(candidate)] >= demand.rootDegree;
}

inline bool keepLabelR1SetScan(const GraphIndex& index, const QueryDemand& demand,
                               VertexId candidate) {
    const auto& view = index.neighborhoodLabelCounts;
    const auto* entries = view.data(candidate);
    const int size = view.size(candidate);
    int position = 0;
    for (const auto& demandEntry : demand.neighborLabelCounts) {
        while (position < size && entries[position].first < demandEntry.first) ++position;
        if (position >= size || entries[position].first != demandEntry.first) {
            return false;
        }
        ++position;
    }
    return true;
}

inline bool keepLabelR1CountScan(const GraphIndex& index,
                                 const QueryDemand& demand,
                                 VertexId candidate) {
    const auto& view = index.neighborhoodLabelCounts;
    const auto* entries = view.data(candidate);
    const int size = view.size(candidate);
    int position = 0;
    for (const auto& demandEntry : demand.neighborLabelCounts) {
        while (position < size && entries[position].first < demandEntry.first) ++position;
        if (position >= size || entries[position].first != demandEntry.first) {
            return false;
        }
        if (entries[position].second < demandEntry.second) return false;
        ++position;
    }
    return true;
}

inline bool multisetDominates(const std::vector<int>& queryValues,
                              const int* dataValues, int dataSize) {
    const int querySize = static_cast<int>(queryValues.size());
    if (querySize > dataSize) return false;
    const int offset = dataSize - querySize;
    for (int i = 0; i < querySize; ++i) {
        if (queryValues[static_cast<std::size_t>(i)] >
            dataValues[offset + i]) {
            return false;
        }
    }
    return true;
}

inline bool keepDegreeR1(const GraphIndex& index, const QueryDemand& demand,
                         VertexId candidate) {
    if (index.degree[static_cast<std::size_t>(candidate)] < demand.rootDegree) {
        return false;
    }
    const auto& view = index.neighborhoodDegrees;
    return multisetDominates(demand.neighborDegrees, view.data(candidate),
                             view.size(candidate));
}

inline bool keepLabelDegreeR1(const GraphIndex& index,
                              const QueryDemand& demand, VertexId candidate) {
    if (index.degree[static_cast<std::size_t>(candidate)] < demand.rootDegree) {
        return false;
    }
    const auto& view = index.neighborhoodLabelDegrees;
    const auto* entries = view.data(candidate);
    const int size = view.size(candidate);
    int position = 0;
    for (const auto& demandEntry : demand.labelDegrees) {
        const Label label = demandEntry.first;
        while (position < size && entries[position].first < label) ++position;
        int begin = position;
        while (position < size && entries[position].first == label) ++position;
        const int querySize = static_cast<int>(demandEntry.second.size());
        const int dataSize = position - begin;
        if (querySize > dataSize) return false;
        const int offset = dataSize - querySize;
        for (int i = 0; i < querySize; ++i) {
            if (demandEntry.second[static_cast<std::size_t>(i)] >
                entries[begin + offset + i].second) {
                return false;
            }
        }
    }
    return true;
}

}

#endif
