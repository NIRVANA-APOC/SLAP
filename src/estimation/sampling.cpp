#include "sampling.hpp"

#include "filter_kernels.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <map>
#include <unordered_set>
#include <numeric>
#include <random>
#include <chrono>

namespace slap {

namespace {

inline std::uint64_t readCycles() {
#if defined(__x86_64__) || defined(__i386__)
    return __builtin_ia32_rdtsc();
#else
    return static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

std::vector<VertexId> sampleLabelBucket(const std::vector<VertexId>& bucket,
                                        std::size_t take, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::unordered_set<std::size_t> positions;
    positions.reserve(take * 2);
    for (std::size_t j = bucket.size() - take; j < bucket.size(); ++j) {
        const std::size_t candidate = static_cast<std::size_t>(rng() % (j + 1));
        if (!positions.insert(candidate).second) positions.insert(j);
    }
    std::vector<VertexId> result;
    result.reserve(take);
    for (const std::size_t position : positions) result.push_back(bucket[position]);
    std::sort(result.begin(), result.end());
    return result;
}

}

std::size_t BitVector::count() const {
    std::size_t total = 0;
    for (const std::uint64_t word : words) total += __builtin_popcountll(word);
    return total;
}

QueryProfile buildQueryProfile(const GraphIndex& index, const FilterSpace& space,
                               const SamplingConfig& config) {
    QueryProfile profile;
    profile.index = &index;
    profile.queryVertices = space.queryVertices;
    const int vertices = space.queryVertices;
    profile.candidateDomainSizes.assign(static_cast<std::size_t>(vertices), 0);
    profile.samples.resize(static_cast<std::size_t>(vertices));

    std::map<Label, std::vector<VertexId>> sampleByLabel;
    std::map<Label, std::size_t> takeByLabel;

    std::size_t distinctLabels = 0;
    {
        std::vector<Label> labels;
        for (int u = 0; u < vertices; ++u) {
            labels.push_back(space.queryLabels[static_cast<std::size_t>(u)]);
        }
        std::sort(labels.begin(), labels.end());
        labels.erase(std::unique(labels.begin(), labels.end()), labels.end());
        distinctLabels = labels.size();
    }
    const std::size_t labelBudget = distinctLabels == 0
        ? config.sampleCap
        : std::max<std::size_t>(8, config.samplePairBudget / distinctLabels);
    for (int u = 0; u < vertices; ++u) {
        const Label label = space.queryLabels[static_cast<std::size_t>(u)];
        const std::vector<VertexId>& bucket = index.labelBucket(label);
        profile.candidateDomainSizes[static_cast<std::size_t>(u)] = bucket.size();
        const std::size_t domain = bucket.size();
        std::size_t take = 0;
        if (domain > 0) {
            take = static_cast<std::size_t>(
                std::ceil(config.gamma * static_cast<double>(domain)));
            take = std::max<std::size_t>(1, take);
            take = std::min(take, config.sampleCap);
            take = std::min(take, labelBudget);
            take = std::min(take, domain);
        }
        takeByLabel[label] = take;
        auto& cached = sampleByLabel[label];
        if (cached.empty() && take > 0) {
            std::uint64_t seed = config.seed ^
                (static_cast<std::uint64_t>(label) * 0x9E3779B97F4A7C15ULL);
            cached = sampleLabelBucket(bucket, take, seed);
        }
        profile.samples[static_cast<std::size_t>(u)] = cached;
    }
    std::size_t totalSamplePairs = 0;
    for (int u = 0; u < vertices; ++u) {
        totalSamplePairs += profile.samples[static_cast<std::size_t>(u)].size();
    }
    profile.totalSamplePairs = totalSamplePairs;

    const std::size_t primitiveCount = space.primitives.size();
    profile.keep.assign(primitiveCount, {});
    for (std::size_t p = 0; p < primitiveCount; ++p) {
        profile.keep[p].resize(static_cast<std::size_t>(vertices));
        for (int u = 0; u < vertices; ++u) {
            profile.keep[p][static_cast<std::size_t>(u)].reset(
                profile.samples[static_cast<std::size_t>(u)].size());
        }
    }
    profile.primitiveCycles.assign(primitiveCount, 0.0);

    const std::uint64_t structureBegin = readCycles();
    const ExactEvaluator evaluator(index);
    std::vector<int> neededPatterns;
    std::vector<std::uint64_t> patternCaps(space.patterns.size(), 0);
    for (const int primitiveId : space.nonDominatedPrimitives) {
        const CandidateFilter& filter = space.primitives[static_cast<std::size_t>(primitiveId)];
        if (filter.kind != FilterKind::StructureCount &&
            filter.kind != FilterKind::StructureSet) {
            continue;
        }
        if (patternCaps[static_cast<std::size_t>(filter.patternClass)] == 0) {
            neededPatterns.push_back(filter.patternClass);
        }
        for (int u = 0; u < vertices; ++u) {
            patternCaps[static_cast<std::size_t>(filter.patternClass)] = std::max(
                patternCaps[static_cast<std::size_t>(filter.patternClass)],
                static_cast<std::uint64_t>(
                    space.demand(static_cast<std::size_t>(primitiveId), u).structureCount));
        }
    }
    std::sort(neededPatterns.begin(), neededPatterns.end());

    std::vector<std::vector<std::vector<std::uint32_t>>> structureCounts(
        static_cast<std::size_t>(vertices));
    std::vector<std::vector<DataSideMeasurement>> measurements(
        static_cast<std::size_t>(vertices));
    std::size_t structuralPairsMeasured = 0;
    std::vector<std::size_t> structurePairCount(static_cast<std::size_t>(vertices), 0);
    const bool profileStructural =
        !neededPatterns.empty() &&
        static_cast<long long>(index.n) < config.structuralProfilingVertexLimit;
    for (int u = 0; u < vertices; ++u) {
        const std::vector<VertexId>& sample = profile.samples[static_cast<std::size_t>(u)];
        auto& counts = structureCounts[static_cast<std::size_t>(u)];
        auto& views = measurements[static_cast<std::size_t>(u)];
        counts.resize(sample.size(), std::vector<std::uint32_t>(neededPatterns.size(), 0));
        views.resize(sample.size());
        for (std::size_t s = 0; s < sample.size(); ++s) {
            views[s] = index.measurementOf(sample[s]);
            if (!profileStructural) continue;
            if (structuralPairsMeasured >= config.structuralSamplePairs &&
                config.structuralSamplePairs > 0) {
                continue;
            }
            ++structuralPairsMeasured;
            ++structurePairCount[static_cast<std::size_t>(u)];
            for (std::size_t k = 0; k < neededPatterns.size(); ++k) {
                counts[s][k] = static_cast<std::uint32_t>(evaluator.countRootedOccurrences(
                    sample[s], space.patterns[static_cast<std::size_t>(neededPatterns[k])],
                    patternCaps[static_cast<std::size_t>(neededPatterns[k])]));
            }
        }
    }
    profile.structuralProfiled = profileStructural || neededPatterns.empty();
    {
        const double measured = static_cast<double>(
            std::max<std::size_t>(1, structuralPairsMeasured));
        const double scale = profileStructural
            ? static_cast<double>(totalSamplePairs) / measured
            : 1.0;
        profile.localStructureCycles =
            static_cast<double>(readCycles() - structureBegin) * scale;
    }
    profile.localStructureUnits = std::max<std::size_t>(1, neededPatterns.size());

    const auto evaluatePrimitive = [&](int primitiveId) {
        const CandidateFilter& filter =
            space.primitives[static_cast<std::size_t>(primitiveId)];
        std::vector<BitVector>& keepByRoot =
            profile.keep[static_cast<std::size_t>(primitiveId)];
        for (int u = 0; u < vertices; ++u) {
            keepByRoot[static_cast<std::size_t>(u)].words.assign(
                keepByRoot[static_cast<std::size_t>(u)].words.size(), 0);
        }

        int patternSlot = -1;
        if (filter.kind == FilterKind::StructureCount ||
            filter.kind == FilterKind::StructureSet) {
            patternSlot = static_cast<int>(std::lower_bound(
                neededPatterns.begin(), neededPatterns.end(), filter.patternClass) -
                neededPatterns.begin());
        }
        std::uint64_t cycles = 0;
        const std::uint64_t begin = readCycles();
        for (int u = 0; u < vertices; ++u) {
            const std::size_t root = static_cast<std::size_t>(u);
            const QueryDemand& demand = space.demand(static_cast<std::size_t>(primitiveId), u);
            BitVector& bits = keepByRoot[root];
            const auto& sample = profile.samples[root];
            if (filter.kind == FilterKind::StructureCount ||
                filter.kind == FilterKind::StructureSet) {
                if (!profile.structuralProfiled) {
                    for (std::size_t s = 0; s < sample.size(); ++s) bits.set(s);
                    continue;
                }
                const auto& counts = structureCounts[root];
                for (std::size_t s = 0; s < sample.size(); ++s) {
                    if (counts[s][static_cast<std::size_t>(patternSlot)] == 0 &&
                        config.structuralSamplePairs > 0) {

                        const bool measured = structurePairCount[root] > s;
                        if (!measured) {
                            bits.set(s);
                            continue;
                        }
                    }
                    if (structureKeeps(filter, demand,
                                       counts[s][static_cast<std::size_t>(patternSlot)])) {
                        bits.set(s);
                    }
                }
                continue;
            }
            const auto& views = measurements[root];
            std::size_t sampleIndex = 0;
            switch (filter.kind) {
                case FilterKind::DegreeR0:
                    for (const VertexId candidate : sample) {
                        if (keepDegreeR0(index, demand, candidate)) bits.set(sampleIndex);
                        ++sampleIndex;
                    }
                    break;
                case FilterKind::LabelR1Count:
                    for (const VertexId candidate : sample) {
                        if (keepLabelR1CountScan(index, demand, candidate)) bits.set(sampleIndex);
                        ++sampleIndex;
                    }
                    break;
                case FilterKind::LabelR1Set:
                    for (const VertexId candidate : sample) {
                        if (keepLabelR1SetScan(index, demand, candidate)) bits.set(sampleIndex);
                        ++sampleIndex;
                    }
                    break;
                case FilterKind::DegreeR1:
                    for (const VertexId candidate : sample) {
                        if (keepDegreeR1(index, demand, candidate)) bits.set(sampleIndex);
                        ++sampleIndex;
                    }
                    break;
                case FilterKind::LabelDegreeR1:
                    for (const VertexId candidate : sample) {
                        if (keepLabelDegreeR1(index, demand, candidate)) bits.set(sampleIndex);
                        ++sampleIndex;
                    }
                    break;
                default:
                    for (std::size_t s = 0; s < sample.size(); ++s) {
                        if (abstractionDominates(filter, demand, views[s])) bits.set(s);
                    }
                    break;
            }
        }
        cycles = readCycles() - begin;
        return cycles;
    };

    const auto measureStructuralCost = [&](int primitiveId) -> double {
        const CandidateFilter& filter =
            space.primitives[static_cast<std::size_t>(primitiveId)];
        const RootedPattern& pattern =
            space.patterns[static_cast<std::size_t>(filter.patternClass)];
        std::uint64_t cap = 1;
        for (int u = 0; u < vertices; ++u) {
            cap = std::max<std::uint64_t>(
                cap, static_cast<std::uint64_t>(
                         space.demand(static_cast<std::size_t>(primitiveId), u)
                             .structureCount));
        }

        std::vector<int> demandedRoots;
        for (int u = 0; u < vertices; ++u) {
            if (space.demand(static_cast<std::size_t>(primitiveId), u).structureCount > 0) {
                demandedRoots.push_back(u);
            }
        }
        if (demandedRoots.empty()) return 1.0;
        std::vector<std::pair<int, std::size_t>> timedPairs;
        constexpr std::size_t kMaxTimedPairs = 8;
        for (std::size_t round = 0;
             timedPairs.size() < kMaxTimedPairs && round < 64; ++round) {
            bool added = false;
            for (const int u : demandedRoots) {
                const std::size_t count =
                    profile.samples[static_cast<std::size_t>(u)].size();
                if (round >= count) continue;
                timedPairs.emplace_back(u, round);
                added = true;
                if (timedPairs.size() >= kMaxTimedPairs) break;
            }
            if (!added) break;
        }
        if (timedPairs.empty()) return 1.0;
        std::uint64_t best = 0;
        for (int repetition = 0; repetition < 1; ++repetition) {
            std::uint64_t sink = 0;
            const std::uint64_t begin = readCycles();
            for (const auto& pair : timedPairs) {
                const std::uint64_t occurrences =
                    evaluator.countRootedOccurrences(
                        profile.samples[static_cast<std::size_t>(pair.first)]
                                       [pair.second],
                        pattern, cap);
                sink += occurrences;
            }
            const std::uint64_t cycles = readCycles() - begin;
            best = repetition == 0 ? cycles : std::min(best, cycles);
            if (sink == 123456789ULL) break;
        }
        const double perPair = static_cast<double>(best) /
                               static_cast<double>(timedPairs.size());
        return perPair * static_cast<double>(profile.totalSamplePairs) + 1.0;
    };

    for (const int primitiveId : space.nonDominatedPrimitives) {
        const std::size_t indexOf = static_cast<std::size_t>(primitiveId);
        const CandidateFilter& filter =
            space.primitives[static_cast<std::size_t>(primitiveId)];
        if (filter.kind == FilterKind::StructureCount ||
            filter.kind == FilterKind::StructureSet) {

            (void)evaluatePrimitive(primitiveId);
            profile.primitiveCycles[indexOf] = profile.structuralProfiled
                ? measureStructuralCost(primitiveId)
                : 1e9;
            continue;
        }
        std::uint64_t best = evaluatePrimitive(primitiveId);

        int repetitions = 1;
        while (best < 300 && repetitions < 8) {
            best = std::min(best, evaluatePrimitive(primitiveId));
            ++repetitions;
        }
        profile.primitiveCycles[indexOf] = static_cast<double>(best) + 1.0;
    }
    return profile;
}

}
