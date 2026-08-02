#include "canonicalize.hpp"

#include <algorithm>
#include <map>
#include <unordered_map>
#include <set>
#include <utility>

namespace slap {

std::vector<AbstractionScheme> instantiatePrimitiveSchemes(
    const QueryGraph& query, const LocalStructureLibrary& library) {
    std::vector<AbstractionScheme> instantiations;
    const bool hasEdges = query.m > 0;

    const auto addAttributeSchemes = [&](int radius) {
        const InformationType types[] = {InformationType::Label,
                                         InformationType::Degree,
                                         InformationType::LabelDegree};
        const AbstractionOperator operators[] = {AbstractionOperator::Exact,
                                                 AbstractionOperator::Set,
                                                 AbstractionOperator::Count};
        for (const InformationType tau : types) {
            for (const AbstractionOperator a : operators) {
                if (!abstractionApplicable(tau, a)) continue;
                if (tau == InformationType::Label) {
                    AbstractionScheme scheme;
                    scheme.tau = tau;
                    scheme.a = a;
                    scheme.radius = radius;
                    instantiations.push_back(scheme);
                    continue;
                }
                AbstractionScheme scheme;
                scheme.tau = tau;
                scheme.a = a;
                scheme.radius = radius;
                instantiations.push_back(scheme);
            }
        }
    };

    addAttributeSchemes(0);

    if (hasEdges) addAttributeSchemes(1);

    for (int patternClass = 0;
         patternClass < static_cast<int>(library.patterns.size()); ++patternClass) {
        for (const AbstractionOperator a :
             {AbstractionOperator::Exact, AbstractionOperator::Set,
              AbstractionOperator::Count}) {
            AbstractionScheme scheme;
            scheme.tau = InformationType::Structure;
            scheme.a = a;
            scheme.radius = library.patterns[static_cast<std::size_t>(patternClass)].radius;
            scheme.patternClass = patternClass;
            instantiations.push_back(scheme);
        }
    }
    return instantiations;
}

namespace {

bool canonicalFilterOf(const LocalStructureLibrary& library,
                       const AbstractionScheme& scheme,
                       bool& isSetForm, CandidateFilter& filter) {
    isSetForm = scheme.a == AbstractionOperator::Set;
    filter = CandidateFilter{};
    switch (scheme.tau) {
        case InformationType::Label:
            if (scheme.radius == 0) return false;
            filter.kind = isSetForm ? FilterKind::LabelR1Set : FilterKind::LabelR1Count;
            filter.patternClass = -1;
            return true;
        case InformationType::Degree:
            if (scheme.radius == 0) {
                filter.kind = FilterKind::DegreeR0;
            } else {
                filter.kind = FilterKind::DegreeR1;
            }
            filter.patternClass = -1;
            return true;
        case InformationType::LabelDegree:
            if (scheme.radius == 0) {

                filter.kind = FilterKind::DegreeR0;
                filter.patternClass = -1;
                return true;
            }
            filter.kind = FilterKind::LabelDegreeR1;
            filter.patternClass = -1;
            return true;
        case InformationType::Structure: {
            if (scheme.patternClass < 0) return false;
            const RootedPattern& pattern =
                library.patterns[static_cast<std::size_t>(scheme.patternClass)];
            if (pattern.form == PatternForm::Vertex) return false;
            filter.patternClass = scheme.patternClass;
            if (isSetForm) {
                filter.kind = FilterKind::StructureSet;
            } else {
                filter.kind = FilterKind::StructureCount;
            }
            return true;
        }
    }
    return false;
}

}

CanonicalPrimitives canonicalizePrimitives(
    const QueryGraph& query, const LocalStructureLibrary& library,
    const std::vector<AbstractionScheme>& instantiations) {
    CanonicalPrimitives result;
    result.schemeToFilter.assign(instantiations.size(), -1);

    bool duplicateNeighborLabels = false;
    for (VertexId u = 0; u < query.n && !duplicateNeighborLabels; ++u) {
        std::map<Label, int> counts;
        for (const VertexId a : query.adj[static_cast<std::size_t>(u)]) {
            if (++counts[query.label[static_cast<std::size_t>(a)]] > 1) {
                duplicateNeighborLabels = true;
                break;
            }
        }
    }
    std::vector<bool> patternMultiplicity(library.patterns.size(), false);
    for (VertexId u = 0; u < query.n; ++u) {
        for (std::size_t p = 0; p < library.patterns.size(); ++p) {
            if (library.occurrences[static_cast<std::size_t>(u)][p] > 1) {
                patternMultiplicity[p] = true;
            }
        }
    }

    std::unordered_map<int, int> filterIndex;
    filterIndex.reserve(instantiations.size() * 2);
    for (std::size_t i = 0; i < instantiations.size(); ++i) {
        const AbstractionScheme& scheme = instantiations[i];
        bool isSetForm = false;
        CandidateFilter filter;
        if (!canonicalFilterOf(library, scheme, isSetForm, filter)) {
            continue;
        }

        if (isSetForm) {
            const bool contentDiffers =
                scheme.tau == InformationType::Label
                    ? duplicateNeighborLabels
                    : patternMultiplicity[static_cast<std::size_t>(scheme.patternClass)];
            if (!contentDiffers) {
                if (filter.kind == FilterKind::LabelR1Set) filter.kind = FilterKind::LabelR1Count;
                if (filter.kind == FilterKind::StructureSet) filter.kind = FilterKind::StructureCount;
            }
        }
        const int key = static_cast<int>(filter.kind) * 1024 + (filter.patternClass + 1);
        const auto found = filterIndex.find(key);
        if (found == filterIndex.end()) {
            const int id = static_cast<int>(result.filters.size());
            filterIndex.emplace(key, id);
            result.filters.push_back(filter);
            result.schemeToFilter[i] = id;
        } else {
            result.schemeToFilter[i] = found->second;
        }
    }

    std::vector<CandidateFilter> kept;
    std::vector<int> remap(result.filters.size(), -1);
    for (std::size_t id = 0; id < result.filters.size(); ++id) {
        const CandidateFilter& filter = result.filters[id];
        bool hasNonemptyDemand = false;
        if (filter.kind == FilterKind::LabelR1Count ||
            filter.kind == FilterKind::LabelR1Set) {
            for (VertexId u = 0; u < query.n && !hasNonemptyDemand; ++u) {
                hasNonemptyDemand = !query.adj[static_cast<std::size_t>(u)].empty();
            }
        } else if (filter.kind == FilterKind::DegreeR1 ||
                   filter.kind == FilterKind::LabelDegreeR1) {
            for (VertexId u = 0; u < query.n && !hasNonemptyDemand; ++u) {
                hasNonemptyDemand = !query.adj[static_cast<std::size_t>(u)].empty();
            }
        } else {
            hasNonemptyDemand = true;
        }
        if (!hasNonemptyDemand) continue;
        remap[id] = static_cast<int>(kept.size());
        kept.push_back(filter);
    }
    for (int& mapped : result.schemeToFilter) {
        if (mapped >= 0) mapped = remap[static_cast<std::size_t>(mapped)];
    }
    result.filters = std::move(kept);
    result.level2Kept = result.filters.size();
    return result;
}

}
