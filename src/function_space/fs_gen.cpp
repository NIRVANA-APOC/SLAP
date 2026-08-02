#include "filter_space.hpp"

#include "canonicalize.hpp"
#include "constructor.hpp"
#include "dominance.hpp"

#include <algorithm>
#include <stdexcept>

namespace slap {

FilterSpace fsGen(const QueryGraph& query, const ConstructorLibrary& constructors,
                  const FsGenConfig& config) {
    if (config.maxConstructionDepth < 1) {
        throw std::invalid_argument("construction depth d must be >= 1");
    }
    if (config.maxConjunctionArity < 2) {
        throw std::invalid_argument("conjunction arity bound must be >= 2");
    }
    verifyConstructorLibrary(constructors);

    FilterSpace space;
    space.queryVertices = query.n;
    space.queryLabels = query.label;

    const LocalStructureLibrary library =
        extractLocalStructureLibrary(query, config.structureLibrary);
    space.patterns = library.patterns;

    const std::vector<AbstractionScheme> instantiations =
        instantiatePrimitiveSchemes(query, library);
    space.report.schemesInstantiated = instantiations.size();

    CanonicalPrimitives canonical =
        canonicalizePrimitives(query, library, instantiations);
    space.primitives = canonical.filters;
    space.report.primitivesCanonical = canonical.level2Kept;

    space.nonDominatedPrimitives = pruneDominatedPrimitives(library, space.primitives);

    if (config.maxStructuralPrimitives >= 0) {
        std::vector<int> attributePrimitives;
        std::vector<std::pair<std::uint64_t, int>> structurePrimitives;
        for (const int id : space.nonDominatedPrimitives) {
            const CandidateFilter& filter =
                space.primitives[static_cast<std::size_t>(id)];
            if (filter.kind == FilterKind::StructureCount ||
                filter.kind == FilterKind::StructureSet) {
                std::uint64_t occurrences = 0;
                for (VertexId u = 0; u < query.n; ++u) {
                    occurrences += static_cast<std::uint64_t>(
                        library.occurrences[static_cast<std::size_t>(u)]
                                           [static_cast<std::size_t>(
                                               filter.patternClass)]);
                }
                structurePrimitives.emplace_back(occurrences, id);
            } else {
                attributePrimitives.push_back(id);
            }
        }
        std::sort(structurePrimitives.begin(), structurePrimitives.end(),
                  [&](const std::pair<std::uint64_t, int>& a,
                      const std::pair<std::uint64_t, int>& b) {
                      if (a.first != b.first) return a.first > b.first;
                      return space.primitives[static_cast<std::size_t>(a.second)]
                                 .patternClass <
                             space.primitives[static_cast<std::size_t>(b.second)]
                                 .patternClass;
                  });
        std::vector<int> kept = attributePrimitives;
        for (std::size_t i = 0;
             i < structurePrimitives.size() &&
             static_cast<int>(i) < config.maxStructuralPrimitives;
             ++i) {
            kept.push_back(structurePrimitives[i].second);
        }
        std::sort(kept.begin(), kept.end());
        space.nonDominatedPrimitives = std::move(kept);
    }
    space.report.primitivesNonDominated = space.nonDominatedPrimitives.size();

    space.demandOffset.assign(space.primitives.size(), -1);
    space.demandRows.reserve(space.nonDominatedPrimitives.size() *
                             static_cast<std::size_t>(query.n));
    for (const int primitiveId : space.nonDominatedPrimitives) {
        space.demandOffset[static_cast<std::size_t>(primitiveId)] =
            static_cast<int>(space.demandRows.size());
        for (VertexId u = 0; u < query.n; ++u) {
            space.demandRows.push_back(
                buildQueryDemand(space.primitives[static_cast<std::size_t>(primitiveId)],
                                 u, query, library));
        }
    }

    int maxCompositeConjuncts = 1;
    for (int level = 0; level < config.maxConstructionDepth; ++level) {
        maxCompositeConjuncts *= 2;
    }
    maxCompositeConjuncts =
        std::min(maxCompositeConjuncts, config.maxConjunctionArity);

    const std::vector<int>& primitives = space.nonDominatedPrimitives;
    for (const int primitiveId : primitives) {
        if (primitiveId > 65535) {
            throw std::logic_error("primitive id exceeds the packed composite bound");
        }
    }
    const auto addComposite = [&](const int* ids, int count) {
        CompositeFilter composite;
        composite.count = static_cast<std::uint8_t>(count);
        for (int i = 0; i < count; ++i) {
            composite.conjuncts[static_cast<std::size_t>(i)] =
                static_cast<std::uint16_t>(primitives[static_cast<std::size_t>(ids[i])]);
        }
        space.composites.push_back(composite);
    };
    const int primitiveCount = static_cast<int>(primitives.size());
    for (int i = 0; i < primitiveCount; ++i) {
        for (int j = i + 1; j < primitiveCount; ++j) {
            const int pair[2] = {i, j};
            addComposite(pair, 2);
            if (maxCompositeConjuncts >= 3) {
                for (int k = j + 1; k < primitiveCount; ++k) {
                    const int triple[3] = {i, j, k};
                    addComposite(triple, 3);
                    if (maxCompositeConjuncts >= 4) {
                        for (int l = k + 1; l < primitiveCount; ++l) {
                            const int quadruple[4] = {i, j, k, l};
                            addComposite(quadruple, 4);
                        }
                    }
                }
            }
        }
    }
    space.report.compositesCanonical = space.composites.size();

    space.nonDominatedComposites.resize(space.composites.size());
    for (std::size_t i = 0; i < space.composites.size(); ++i) {
        space.nonDominatedComposites[i] = static_cast<int>(i);
    }
    return space;
}

}
