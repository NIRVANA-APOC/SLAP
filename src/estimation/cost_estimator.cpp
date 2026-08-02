#include "cost_estimator.hpp"

#include <algorithm>

namespace slap {

namespace {
FilterKind kindOf(const FilterSpace& space, std::size_t id) {
    return space.primitives[id].kind;
}
double emptyCandidatesFor(const QueryProfile& profile) {
    double sum = 0.0;
    for (const std::size_t size : profile.candidateDomainSizes) sum += static_cast<double>(size);
    return sum;
}

constexpr double kStructuralCostCalibration = 64.0;
constexpr double kLabelDegreeCostCalibration = 16.0;
}

namespace {

double labelIndexCostCycles(const QueryProfile& profile, const FilterSpace& space,
                            std::size_t primitiveId, std::size_t root) {
    const CandidateFilter& filter = space.primitives[primitiveId];
    const QueryDemand& demand = space.demand(primitiveId, static_cast<VertexId>(root));
    if (demand.neighborLabelCounts.empty()) return 0.0;
    const Label rootLabel = space.queryLabels[root];
    if (profile.index == nullptr) return -1.0;
    for (const auto& entry : demand.neighborLabelCounts) {
        const int threshold = filter.kind == FilterKind::LabelR1Set ? 1 : entry.second;
        if (profile.index->labelCountIndex.bitmap(rootLabel, entry.first, threshold) == nullptr) {
            return -1.0;
        }
    }
    const std::size_t bucket = profile.index->labelBucket(rootLabel).size();
    const std::size_t words = (bucket + 63) / 64;
    const std::size_t labels = demand.neighborLabelCounts.size();
    const std::size_t sample = profile.samples[root].size();
    std::size_t alive = 0;
    if (sample > 0) alive = profile.keep[primitiveId][root].count();
    const double survival = sample == 0
        ? 0.0
        : static_cast<double>(alive) / static_cast<double>(sample);
    const double survivors = survival * static_cast<double>(bucket);

    return static_cast<double>(words * labels) * 1.0 +
           static_cast<double>(bucket) * 1.0 + survivors * 2.0;
}

}

CostModel buildCostModel(const QueryProfile& profile, const FilterSpace& space) {
    CostModel model;

    model.tQ = std::max(
        profile.localStructureCycles /
            static_cast<double>(std::max<std::size_t>(1, profile.localStructureUnits)),
        1.0);

    model.primitiveCost.assign(space.primitives.size(), 0.0);
    for (const int primitiveId : space.nonDominatedPrimitives) {
        const std::size_t id = static_cast<std::size_t>(primitiveId);

        double cost = std::max(profile.primitiveCycles[id] / model.tQ, 1e-3);

        if (kindOf(space, id) == FilterKind::LabelR1Count ||
            kindOf(space, id) == FilterKind::LabelR1Set) {
            double totalCycles = 0.0;
            bool available = true;
            for (int u = 0; u < profile.queryVertices; ++u) {
                const double rootCycles = labelIndexCostCycles(
                    profile, space, id, static_cast<std::size_t>(u));
                if (rootCycles < 0.0) {
                    available = false;
                    break;
                }
                totalCycles += rootCycles;
            }
            if (available) {
                const double totalCandidates = std::max(1.0, emptyCandidatesFor(profile));
                const double tqPerPair = std::max(1.0, model.tQ /
                    std::max<std::size_t>(1, profile.totalSamplePairs));
                cost = std::max(totalCycles / totalCandidates / tqPerPair, 1e-4);
            }
        }

        const FilterKind kind = space.primitives[id].kind;
        if (kind == FilterKind::StructureCount || kind == FilterKind::StructureSet) {
            cost *= kStructuralCostCalibration;
        } else if (kind == FilterKind::LabelDegreeR1) {

            cost *= kLabelDegreeCostCalibration;
        }
        model.primitiveCost[id] = cost;
    }
    return model;
}

}
