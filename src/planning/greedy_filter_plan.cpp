#include "greedy_filter_plan.hpp"

#include "cost_estimator.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace slap {

FilterPlan greedyFilterPlan(const QueryProfile& profile,
                            const FilterSpace& space,
                            const PlannerConfig& config) {
    if (config.maxPlanLength < 1) {
        throw std::invalid_argument("maximum plan length K must be >= 1");
    }
    const int vertices = profile.queryVertices;
    if (vertices != static_cast<int>(profile.candidateDomainSizes.size())) {
        throw std::invalid_argument("query profile is inconsistent");
    }
    FilterPlan plan;
    double emptyCandidates = 0.0;
    for (const std::size_t size : profile.candidateDomainSizes) {
        emptyCandidates += static_cast<double>(size);
    }
    if (emptyCandidates <= 0.0) {
        plan.stopReason = "empty-candidate-domain";
        return plan;
    }

    const CostModel costs = buildCostModel(profile, space);
    std::vector<FilterChannel> channels;
    channels.reserve(space.nonDominatedPrimitives.size() +
                     space.nonDominatedComposites.size());
    for (const int primitiveId : space.nonDominatedPrimitives) {
        FilterChannel channel;
        channel.filter = space.primitives[static_cast<std::size_t>(primitiveId)];
        channel.conjuncts[0] = static_cast<std::uint16_t>(primitiveId);
        channel.conjunctCount = 1;
        channel.cost = costs.primitiveCost[static_cast<std::size_t>(primitiveId)];
        channels.push_back(channel);
    }
    for (const int compositeId : space.nonDominatedComposites) {
        const CompositeFilter& composite =
            space.composites[static_cast<std::size_t>(compositeId)];
        FilterChannel channel;
        channel.conjuncts = composite.conjuncts;
        channel.conjunctCount = composite.count;
        for (int c = 0; c < composite.count; ++c) {
            channel.cost += costs.primitiveCost[static_cast<std::size_t>(
                composite.conjuncts[static_cast<std::size_t>(c)])];
        }
        channels.push_back(channel);
    }
    std::vector<ComputeUnit> units;
    units.reserve(channels.size());
    for (const FilterChannel& channel : channels) {
        ComputeUnit unit;
        unit.conjuncts = channel.conjuncts;
        unit.conjunctCount = channel.conjunctCount;
        unit.cost = channel.cost;
        units.push_back(unit);
    }

    std::vector<int> primitiveChannel(space.primitives.size(), -1);
    for (std::size_t i = 0; i < space.nonDominatedPrimitives.size(); ++i) {
        primitiveChannel[static_cast<std::size_t>(space.nonDominatedPrimitives[i])] =
            static_cast<int>(i);
    }

    const double kappaBase = emptyCandidates + 32.0 * static_cast<double>(vertices);
    const double budget = config.evaluationBudget > 0.0
        ? config.evaluationBudget
        : config.lambda * kappaBase;
    if (budget <= 0.0) {
        throw std::invalid_argument("evaluation budget B must be positive");
    }

    PruningEstimator estimator(profile, units);

    std::vector<std::size_t> pool(channels.size());
    std::iota(pool.begin(), pool.end(), std::size_t{0});
    if (config.applyPoolPruning && channels.size() > config.poolCap) {
        struct Ranked {
            std::size_t channel = 0;
            double density = 0.0;
        };
        std::vector<Ranked> ranked;
        ranked.reserve(channels.size());
        for (std::size_t channelId = 0; channelId < channels.size(); ++channelId) {
            const FilterChannel& channel = channels[channelId];
            double rate = 1.0;
            for (int c = 0; c < channel.conjunctCountInt(); ++c) {

                const int primitiveId = channel.conjunct(c);
                rate *= estimator.primitiveRetention(
                            primitiveChannel[static_cast<std::size_t>(primitiveId)]) /
                        emptyCandidates;
            }
            const double deltaG = emptyCandidates * (1.0 - rate);
            const double deltaKappa = emptyCandidates * channel.cost;
            ranked.push_back(Ranked{channelId, deltaG / std::max(1.0, deltaKappa)});
        }
        std::sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) {
            if (a.density != b.density) return a.density > b.density;
            return a.channel < b.channel;
        });
        pool.clear();
        for (std::size_t i = 0; i < config.poolCap; ++i) pool.push_back(ranked[i].channel);
    }
    plan.poolSize = pool.size();

    double noiseFloor = 0.0;
    for (int u = 0; u < vertices; ++u) {
        const double domain =
            static_cast<double>(profile.candidateDomainSizes[static_cast<std::size_t>(u)]);
        const std::size_t sample =
            profile.samples[static_cast<std::size_t>(u)].size();
        if (sample > 0) noiseFloor += domain * domain / static_cast<double>(sample);
    }
    noiseFloor = config.benefitNoiseZ * std::sqrt(noiseFloor);

    PlanState current = estimator.initialState();

    std::vector<char> used(pool.size(), 0);
    std::string stopReason = "maximum-plan-length";
    while (static_cast<int>(plan.actions.size()) < config.maxPlanLength) {
        int bestPool = -1;
        PlanState bestState;
        double bestDensity = -1.0;
        for (std::size_t poolIndex = 0; poolIndex < pool.size(); ++poolIndex) {
            if (used[poolIndex]) continue;
            const std::size_t channelId = pool[poolIndex];
            PlanState trial = estimator.extend(current, static_cast<int>(channelId));
            const double deltaG = current.candidates - trial.candidates;
            if (deltaG <= 0.0) continue;

            if (deltaG <= noiseFloor) continue;
            if (trial.kappa > budget) continue;
            const double deltaKappa = trial.kappa - current.kappa;
            const double density = deltaG / std::max(1.0, deltaKappa);
            if (density > bestDensity + 1e-15 ||
                (std::abs(density - bestDensity) <= 1e-15 &&
                 (bestPool < 0 || static_cast<int>(channelId) <
                                      static_cast<int>(pool[static_cast<std::size_t>(bestPool)])))) {
                bestDensity = density;
                bestPool = static_cast<int>(poolIndex);
                bestState = std::move(trial);
            }
        }
        if (bestPool < 0) {
            stopReason = "no-feasible-filter";
            break;
        }
        used[static_cast<std::size_t>(bestPool)] = 1;
        plan.actions.push_back(channels[pool[static_cast<std::size_t>(bestPool)]]);
        current = std::move(bestState);
    }
    plan.kappa = current.kappa;
    plan.estimatedCandidates = current.candidates;
    plan.stopReason = stopReason;
    return plan;
}

}
