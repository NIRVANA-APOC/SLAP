#ifndef SLAP_ABSTRACTION_ABSTRACTION_SCHEME_HPP
#define SLAP_ABSTRACTION_ABSTRACTION_SCHEME_HPP

#include "graph.hpp"
#include "structure_library.hpp"

#include <cstdint>
#include <utility>
#include <vector>

namespace slap {

enum class InformationType : std::uint8_t {
    Label = 0,
    Degree = 1,
    LabelDegree = 2,
    Structure = 3,
};

enum class AbstractionOperator : std::uint8_t {
    Exact = 0,
    Set = 1,
    Count = 2,
};

struct AbstractionScheme {
    InformationType tau = InformationType::Label;
    AbstractionOperator a = AbstractionOperator::Count;
    int radius = 0;
    int patternClass = -1;
};

bool abstractionApplicable(InformationType tau, AbstractionOperator a);

enum class FilterKind : std::uint8_t {
    DegreeR0 = 0,
    LabelR1Count = 1,
    LabelR1Set = 2,
    DegreeR1 = 3,
    LabelDegreeR1 = 4,
    StructureCount = 5,
    StructureSet = 6,
};

const char* filterKindName(FilterKind kind);

struct CandidateFilter {
    FilterKind kind = FilterKind::DegreeR0;
    int patternClass = -1;

    bool operator==(const CandidateFilter& other) const {
        return kind == other.kind && patternClass == other.patternClass;
    }
    bool operator<(const CandidateFilter& other) const {
        if (kind != other.kind) return kind < other.kind;
        return patternClass < other.patternClass;
    }
};

struct QueryDemand {
    Label rootLabel = -1;
    int rootDegree = 0;

    std::vector<std::pair<Label, int>> neighborLabelCounts;

    std::vector<int> neighborDegrees;

    std::vector<std::pair<Label, std::vector<int>>> labelDegrees;

    int structureCount = 0;
};

QueryDemand buildQueryDemand(const CandidateFilter& filter, VertexId root,
                             const QueryGraph& query,
                             const LocalStructureLibrary& library);

struct NeighborLabelCountsView {
    const std::pair<Label, int>* entries = nullptr;
    int size = 0;
};
struct NeighborDegreesView {
    const int* entries = nullptr;
    int size = 0;
};

struct NeighborhoodLabelDegreesView {
    const std::pair<Label, int>* entries = nullptr;
    int size = 0;
};

struct DataSideMeasurement {
    Label rootLabel = -1;
    int rootDegree = 0;
    NeighborLabelCountsView neighborLabelCounts;
    NeighborDegreesView neighborDegrees;
    NeighborhoodLabelDegreesView neighborhoodLabelDegrees;
};

bool abstractionDominates(const CandidateFilter& filter, const QueryDemand& demand,
                          const DataSideMeasurement& measurement);

bool structureKeeps(const CandidateFilter& filter, const QueryDemand& demand,
                    std::uint64_t dataCount);

}

#endif
