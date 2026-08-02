#include "pruning_estimator.hpp"

#include <algorithm>

namespace slap {

namespace {

std::size_t sampleSizeOf(const QueryProfile& profile, int root) {
    return profile.samples[static_cast<std::size_t>(root)].size();
}

std::size_t sampleWords(const QueryProfile& profile, int root) {
    return (sampleSizeOf(profile, root) + 63) / 64;
}

}

PruningEstimator::PruningEstimator(const QueryProfile& profile,
                                   const std::vector<ComputeUnit>& units)
    : profile_(profile), units_(units) {
    for (const std::size_t size : profile_.candidateDomainSizes) {
        emptyCandidates_ += static_cast<double>(size);
    }
}

PlanState PruningEstimator::initialState() const {
    const int vertices = profile_.queryVertices;
    PlanState result;
    result.alive.resize(static_cast<std::size_t>(vertices));
    for (int u = 0; u < vertices; ++u) {
        result.alive[static_cast<std::size_t>(u)].assign(sampleWords(profile_, u), ~0ULL);
    }
    result.candidates = emptyCandidates_;
    return result;
}

PlanState PruningEstimator::extend(const PlanState& parent, int unit) const {
    const int vertices = profile_.queryVertices;
    const ComputeUnit& computeUnit = units_[static_cast<std::size_t>(unit)];
    PlanState child;
    child.alive = parent.alive;
    child.kappa = parent.kappa + parent.candidates * computeUnit.cost;
    for (int c = 0; c < computeUnit.conjunctCount; ++c) {
        const int primitive = computeUnit.conjuncts[static_cast<std::size_t>(c)];
        for (int u = 0; u < vertices; ++u) {
            const BitVector& keep =
                profile_.keep[static_cast<std::size_t>(primitive)]
                             [static_cast<std::size_t>(u)];
            std::vector<std::uint64_t>& row = child.alive[static_cast<std::size_t>(u)];
            const std::size_t count = std::min(row.size(), keep.words.size());
            for (std::size_t w = 0; w < count; ++w) row[w] &= keep.words[w];
        }
    }
    child.candidates = 0.0;
    for (int u = 0; u < vertices; ++u) {
        std::size_t aliveCount = 0;
        for (const std::uint64_t word : child.alive[static_cast<std::size_t>(u)]) {
            aliveCount += __builtin_popcountll(word);
        }
        const std::size_t sample = sampleSizeOf(profile_, u);
        child.candidates += sample == 0
            ? 0.0
            : static_cast<double>(profile_.candidateDomainSizes[
                  static_cast<std::size_t>(u)]) *
                  static_cast<double>(aliveCount) / static_cast<double>(sample);
    }
    return child;
}

double PruningEstimator::primitiveRetention(int unit) const {
    const int vertices = profile_.queryVertices;
    const ComputeUnit& computeUnit = units_[static_cast<std::size_t>(unit)];
    double candidates = 0.0;
    for (int u = 0; u < vertices; ++u) {
        const std::size_t sample = sampleSizeOf(profile_, u);
        if (sample == 0) continue;
        std::size_t aliveCount = 0;
        for (int c = 0; c < computeUnit.conjunctCount; ++c) {
            const int primitive = computeUnit.conjuncts[static_cast<std::size_t>(c)];
            for (const std::uint64_t word :
                 profile_.keep[static_cast<std::size_t>(primitive)]
                              [static_cast<std::size_t>(u)].words) {
                aliveCount += __builtin_popcountll(word);
            }
        }
        candidates += static_cast<double>(
                          profile_.candidateDomainSizes[static_cast<std::size_t>(u)]) *
                      static_cast<double>(aliveCount) / static_cast<double>(sample);
    }
    return candidates;
}

}
