#include "dominance.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace slap {

namespace {

bool hasLabelCountFilter(const std::vector<CandidateFilter>& primitives) {
    for (const CandidateFilter& filter : primitives) {
        if (filter.kind == FilterKind::LabelR1Count) return true;
    }
    return false;
}

bool hasStructureCountFilter(const std::vector<CandidateFilter>& primitives,
                             int patternClass) {
    for (const CandidateFilter& filter : primitives) {
        if (filter.kind == FilterKind::StructureCount &&
            filter.patternClass == patternClass) {
            return true;
        }
    }
    return false;
}

}

std::vector<int> pruneDominatedPrimitives(
    const LocalStructureLibrary& library,
    const std::vector<CandidateFilter>& primitives) {
    std::vector<int> kept;
    const bool labelCountExists = hasLabelCountFilter(primitives);

    for (int id = 0; id < static_cast<int>(primitives.size()); ++id) {
        const CandidateFilter& filter = primitives[static_cast<std::size_t>(id)];
        bool removed = false;
        if (filter.kind == FilterKind::LabelR1Set && labelCountExists) {

            removed = true;
        } else if (filter.kind == FilterKind::StructureSet &&
                   hasStructureCountFilter(primitives, filter.patternClass)) {

            removed = true;
        } else if (filter.kind == FilterKind::StructureCount && labelCountExists &&
                   library.patterns[static_cast<std::size_t>(filter.patternClass)].form ==
                       PatternForm::Edge) {

            removed = true;
        } else if (filter.kind == FilterKind::StructureCount && labelCountExists &&
                   library.patterns[static_cast<std::size_t>(filter.patternClass)].form ==
                       PatternForm::Tree) {

            removed = true;
        } else if (filter.kind == FilterKind::StructureCount &&
                   library.patterns[static_cast<std::size_t>(filter.patternClass)].form ==
                       PatternForm::Vertex) {

            removed = true;
        }
        if (removed) continue;
        kept.push_back(id);
    }
    return kept;
}

}
