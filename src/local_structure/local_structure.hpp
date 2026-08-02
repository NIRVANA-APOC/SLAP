#ifndef SLAP_LOCAL_STRUCTURE_LOCAL_STRUCTURE_HPP
#define SLAP_LOCAL_STRUCTURE_LOCAL_STRUCTURE_HPP

#include "graph.hpp"

#include <cstdint>
#include <vector>

namespace slap {

struct LocalStructure {
    std::vector<VertexId> vertices;
};

LocalStructure buildLocalStructure(const GraphBase& X, VertexId u, int r);

}

#endif
