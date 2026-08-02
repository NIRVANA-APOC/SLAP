#include "abstraction_scheme.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>

namespace slap {

bool abstractionApplicable(InformationType tau, AbstractionOperator a) {

    switch (tau) {
        case InformationType::Label:
            return a == AbstractionOperator::Exact ||
                   a == AbstractionOperator::Set ||
                   a == AbstractionOperator::Count;
        case InformationType::Degree:
        case InformationType::LabelDegree:
            return a == AbstractionOperator::Exact || a == AbstractionOperator::Count;
        case InformationType::Structure:
            return true;
    }
    return false;
}

const char* filterKindName(FilterKind kind) {
    switch (kind) {
        case FilterKind::DegreeR0: return "alpha_{degree,Count}(LS_0)";
        case FilterKind::LabelR1Count: return "alpha_{label,Count}(LS_1)";
        case FilterKind::LabelR1Set: return "alpha_{label,Set}(LS_1)";
        case FilterKind::DegreeR1: return "alpha_{degree,Count}(LS_1)";
        case FilterKind::LabelDegreeR1: return "alpha_{label+degree,Count}(LS_1)";
        case FilterKind::StructureCount: return "alpha_{structure,Count}";
        case FilterKind::StructureSet: return "alpha_{structure,Set}";
    }
    return "unknown";
}

QueryDemand buildQueryDemand(const CandidateFilter& filter, VertexId root,
                             const QueryGraph& query,
                             const LocalStructureLibrary& library) {
    QueryDemand demand;
    demand.rootLabel = query.label[static_cast<std::size_t>(root)];
    demand.rootDegree = query.degree[static_cast<std::size_t>(root)];
    const std::vector<VertexId>& neighbors = query.adj[static_cast<std::size_t>(root)];

    const auto neighborLabelCounts = [&]() {
        std::vector<Label> labels;
        labels.reserve(neighbors.size());
        for (const VertexId a : neighbors) {
            labels.push_back(query.label[static_cast<std::size_t>(a)]);
        }
        std::sort(labels.begin(), labels.end());
        demand.neighborLabelCounts.reserve(labels.size());
        for (std::size_t i = 0; i < labels.size();) {
            std::size_t j = i + 1;
            while (j < labels.size() && labels[j] == labels[i]) ++j;
            demand.neighborLabelCounts.emplace_back(labels[i],
                                                    static_cast<int>(j - i));
            i = j;
        }
    };
    const auto neighborDegrees = [&]() {
        demand.neighborDegrees.resize(neighbors.size());
        for (std::size_t i = 0; i < neighbors.size(); ++i) {
            demand.neighborDegrees[i] =
                query.degree[static_cast<std::size_t>(neighbors[i])];
        }
        std::sort(demand.neighborDegrees.begin(), demand.neighborDegrees.end());
    };
    const auto labelDegrees = [&]() {
        std::vector<std::pair<Label, int>> pairs;
        pairs.reserve(neighbors.size());
        for (const VertexId a : neighbors) {
            pairs.emplace_back(query.label[static_cast<std::size_t>(a)],
                               query.degree[static_cast<std::size_t>(a)]);
        }
        std::sort(pairs.begin(), pairs.end());
        std::size_t i = 0;
        while (i < pairs.size()) {
            const Label label = pairs[i].first;
            std::vector<int> degrees;
            while (i < pairs.size() && pairs[i].first == label) {
                degrees.push_back(pairs[i].second);
                ++i;
            }
            demand.labelDegrees.emplace_back(label, std::move(degrees));
        }
    };

    switch (filter.kind) {
        case FilterKind::DegreeR0:
            break;
        case FilterKind::LabelR1Count:
        case FilterKind::LabelR1Set:
            neighborLabelCounts();
            break;
        case FilterKind::DegreeR1:
            neighborDegrees();
            break;
        case FilterKind::LabelDegreeR1:
            labelDegrees();
            break;
        case FilterKind::StructureCount:
        case FilterKind::StructureSet: {
            if (filter.patternClass < 0 ||
                filter.patternClass >= static_cast<int>(library.patterns.size())) {
                throw std::invalid_argument("structure filter without a pattern class");
            }
            demand.structureCount = library.occurrences[static_cast<std::size_t>(root)]
                                                  [static_cast<std::size_t>(filter.patternClass)];
            break;
        }
    }
    return demand;
}

namespace {

bool multisetsDominate(const std::vector<int>& queryValues,
                       const int* dataValues, int dataSize) {

    const int querySize = static_cast<int>(queryValues.size());
    if (querySize > dataSize) return false;
    const int offset = dataSize - querySize;
    for (int i = 0; i < querySize; ++i) {
        if (queryValues[static_cast<std::size_t>(i)] >
            dataValues[offset + i]) {
            return false;
        }
    }
    return true;
}

int labelCountOf(const std::pair<Label, int>* entries, int size, Label label) {
    const auto* begin = entries;
    const auto* end = entries + size;
    const auto* found = std::lower_bound(begin, end, label,
        [](const std::pair<Label, int>& entry, Label value) {
            return entry.first < value;
        });
    if (found == end || found->first != label) return 0;
    return found->second;
}

}

bool abstractionDominates(const CandidateFilter& filter, const QueryDemand& demand,
                          const DataSideMeasurement& measurement) {
    switch (filter.kind) {
        case FilterKind::DegreeR0:

            return demand.rootDegree <= measurement.rootDegree;

        case FilterKind::LabelR1Count:

            for (const auto& entry : demand.neighborLabelCounts) {
                if (labelCountOf(measurement.neighborLabelCounts.entries,
                                 measurement.neighborLabelCounts.size,
                                 entry.first) < entry.second) {
                    return false;
                }
            }
            return true;

        case FilterKind::LabelR1Set:

            for (const auto& entry : demand.neighborLabelCounts) {
                if (labelCountOf(measurement.neighborLabelCounts.entries,
                                 measurement.neighborLabelCounts.size,
                                 entry.first) < 1) {
                    return false;
                }
            }
            return true;

        case FilterKind::DegreeR1:

            return demand.rootDegree <= measurement.rootDegree &&
                   multisetsDominate(demand.neighborDegrees,
                                     measurement.neighborDegrees.entries,
                                     measurement.neighborDegrees.size);

        case FilterKind::LabelDegreeR1: {
            if (demand.rootDegree > measurement.rootDegree) return false;

            const std::pair<Label, int>* entries =
                measurement.neighborhoodLabelDegrees.entries;
            const int size = measurement.neighborhoodLabelDegrees.size;
            int position = 0;
            for (const auto& demandEntry : demand.labelDegrees) {
                const Label label = demandEntry.first;
                while (position < size && entries[position].first < label) ++position;
                int begin = position;
                while (position < size && entries[position].first == label) ++position;
                const int querySize = static_cast<int>(demandEntry.second.size());
                const int dataSize = position - begin;
                if (querySize > dataSize) return false;
                const int offset = dataSize - querySize;
                for (int i = 0; i < querySize; ++i) {
                    if (demandEntry.second[static_cast<std::size_t>(i)] >
                        entries[begin + offset + i].second) {
                        return false;
                    }
                }
            }
            return true;
        }

        case FilterKind::StructureCount:
        case FilterKind::StructureSet:

            return true;
    }
    return true;
}

bool structureKeeps(const CandidateFilter& filter, const QueryDemand& demand,
                    std::uint64_t dataCount) {
    if (filter.kind == FilterKind::StructureSet) {
        return demand.structureCount <= 0 ||
               dataCount >= 1;
    }
    return static_cast<std::uint64_t>(demand.structureCount) <= dataCount;
}

}
