#ifndef SLAP_FUNCTION_SPACE_CANONICALIZE_HPP
#define SLAP_FUNCTION_SPACE_CANONICALIZE_HPP

#include "abstraction_scheme.hpp"
#include "filter_space.hpp"
#include "structure_library.hpp"

#include <cstddef>
#include <vector>

namespace slap {

std::vector<AbstractionScheme> instantiatePrimitiveSchemes(
    const QueryGraph& query, const LocalStructureLibrary& library);

struct CanonicalPrimitives {
    std::vector<CandidateFilter> filters;
    std::vector<int> schemeToFilter;
    std::size_t level2Kept = 0;
};

CanonicalPrimitives canonicalizePrimitives(
    const QueryGraph& query, const LocalStructureLibrary& library,
    const std::vector<AbstractionScheme>& instantiations);

}

#endif
