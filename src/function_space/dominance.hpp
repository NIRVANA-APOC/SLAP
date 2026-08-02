#ifndef SLAP_FUNCTION_SPACE_DOMINANCE_HPP
#define SLAP_FUNCTION_SPACE_DOMINANCE_HPP

#include "abstraction_scheme.hpp"
#include "filter_space.hpp"
#include "structure_library.hpp"

#include <cstddef>
#include <vector>

namespace slap {

std::vector<int> pruneDominatedPrimitives(
    const LocalStructureLibrary& library,
    const std::vector<CandidateFilter>& primitives);

}

#endif
