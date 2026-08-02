#ifndef SLAP_FUNCTION_SPACE_FILTER_SPACE_HPP
#define SLAP_FUNCTION_SPACE_FILTER_SPACE_HPP

#include "abstraction_scheme.hpp"
#include "constructor.hpp"
#include "graph.hpp"
#include "local_structure.hpp"
#include "structure_library.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace slap {

struct FsGenConfig {
    int maxConstructionDepth = 2;
    int maxConjunctionArity = 3;

    int maxStructuralPrimitives = 4;
    StructureLibraryConfig structureLibrary;
};

struct FilterSpaceReport {
    std::size_t schemesInstantiated = 0;
    std::size_t primitivesCanonical = 0;
    std::size_t primitivesNonDominated = 0;
    std::size_t compositesCanonical = 0;
};

struct CompositeFilter {
    std::array<std::uint16_t, 4> conjuncts{};
    std::uint8_t count = 0;
};

struct FilterSpace {
    int queryVertices = 0;

    std::vector<RootedPattern> patterns;

    std::vector<Label> queryLabels;

    std::vector<CandidateFilter> primitives;
    std::vector<int> demandOffset;
    std::vector<QueryDemand> demandRows;

    std::vector<CompositeFilter> composites;

    std::vector<int> nonDominatedPrimitives;
    std::vector<int> nonDominatedComposites;

    FilterSpaceReport report;

    const QueryDemand& demand(std::size_t primitiveId, VertexId root) const {
        return demandRows[static_cast<std::size_t>(demandOffset[primitiveId]) +
                          static_cast<std::size_t>(root)];
    }
};

FilterSpace fsGen(const QueryGraph& query, const ConstructorLibrary& constructors,
                  const FsGenConfig& config);

}

#endif
