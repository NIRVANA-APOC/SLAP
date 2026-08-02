#ifndef SLAP_LOCAL_STRUCTURE_STRUCTURE_LIBRARY_HPP
#define SLAP_LOCAL_STRUCTURE_STRUCTURE_LIBRARY_HPP

#include "graph.hpp"
#include "local_structure.hpp"
#include "rooted_pattern.hpp"

#include <vector>

namespace slap {

struct StructureLibraryConfig {
    int maxRadius = 2;
    int maxPatternVertices = 4;
    int maxStarLeaves = 3;
};

struct LocalStructureLibrary {
    std::vector<RootedPattern> patterns;

    std::vector<std::vector<int>> occurrences;

    std::vector<LocalStructure> radius0;
    std::vector<LocalStructure> radius1;
};

LocalStructureLibrary extractLocalStructureLibrary(
    const QueryGraph& query, const StructureLibraryConfig& config);

int findPatternClass(const LocalStructureLibrary& library,
                     const RootedPattern& pattern);

}

#endif
