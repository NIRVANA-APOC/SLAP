#include "matching_order.hpp"

#include <algorithm>

namespace slap {

std::vector<int> candidateGreedyOrder(const QueryGraph& query,
                                      const std::vector<std::size_t>& candidateCounts) {
    const int n = query.n;
    std::vector<int> order;
    order.reserve(static_cast<std::size_t>(n));
    std::vector<char> selected(static_cast<std::size_t>(n), 0);
    std::vector<int> boundNeighborCount(static_cast<std::size_t>(n), 0);
    for (int step = 0; step < n; ++step) {
        int best = -1;
        const auto better = [&](int candidate, int current) {
            if (current < 0) return true;

            if (boundNeighborCount[static_cast<std::size_t>(candidate)] !=
                boundNeighborCount[static_cast<std::size_t>(current)]) {
                return boundNeighborCount[static_cast<std::size_t>(candidate)] >
                       boundNeighborCount[static_cast<std::size_t>(current)];
            }

            if (candidateCounts[static_cast<std::size_t>(candidate)] !=
                candidateCounts[static_cast<std::size_t>(current)]) {
                return candidateCounts[static_cast<std::size_t>(candidate)] <
                       candidateCounts[static_cast<std::size_t>(current)];
            }

            if (query.degree[static_cast<std::size_t>(candidate)] !=
                query.degree[static_cast<std::size_t>(current)]) {
                return query.degree[static_cast<std::size_t>(candidate)] >
                       query.degree[static_cast<std::size_t>(current)];
            }

            return candidate < current;
        };

        if (step > 0) {
            for (int v = 0; v < n; ++v) {
                if (selected[static_cast<std::size_t>(v)]) continue;
                if (boundNeighborCount[static_cast<std::size_t>(v)] == 0) continue;
                if (better(v, best)) best = v;
            }
        }
        if (best < 0) {
            for (int v = 0; v < n; ++v) {
                if (selected[static_cast<std::size_t>(v)]) continue;
                if (better(v, best)) best = v;
            }
        }
        selected[static_cast<std::size_t>(best)] = 1;
        order.push_back(best);
        for (const int neighbor : query.adj[static_cast<std::size_t>(best)]) {
            ++boundNeighborCount[static_cast<std::size_t>(neighbor)];
        }
    }
    return order;
}

}
