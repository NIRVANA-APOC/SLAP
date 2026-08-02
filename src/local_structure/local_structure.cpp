#include "local_structure.hpp"

#include <algorithm>
#include <deque>
#include <stdexcept>

namespace slap {

LocalStructure buildLocalStructure(const GraphBase& X, VertexId u, int r) {
    if (r < 0) throw std::invalid_argument("local-structure radius must be non-negative");
    if (u < 0 || u >= X.n) throw std::invalid_argument("local-structure root out of range");
    LocalStructure ls;
    std::vector<char> seen(static_cast<std::size_t>(X.n), 0);
    std::vector<int> distance(static_cast<std::size_t>(X.n), -1);
    std::deque<VertexId> queue;
    queue.push_back(u);
    seen[static_cast<std::size_t>(u)] = 1;
    distance[static_cast<std::size_t>(u)] = 0;
    ls.vertices.push_back(u);
    while (!queue.empty()) {
        const VertexId current = queue.front();
        queue.pop_front();
        const int d = distance[static_cast<std::size_t>(current)];
        if (d == r) continue;
        for (const VertexId next : X.adj[static_cast<std::size_t>(current)]) {
            if (seen[static_cast<std::size_t>(next)]) continue;
            seen[static_cast<std::size_t>(next)] = 1;
            distance[static_cast<std::size_t>(next)] = d + 1;
            ls.vertices.push_back(next);
            queue.push_back(next);
        }
    }
    std::sort(ls.vertices.begin(), ls.vertices.end());
    return ls;
}

}
