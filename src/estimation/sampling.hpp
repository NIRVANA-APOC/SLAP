#ifndef SLAP_ESTIMATION_SAMPLING_HPP
#define SLAP_ESTIMATION_SAMPLING_HPP

#include "filter_space.hpp"
#include "graph_index.hpp"

#include <cstdint>
#include <vector>

namespace slap {

struct BitVector {
    std::vector<std::uint64_t> words;

    void reset(std::size_t bits) {
        words.assign((bits + 63) / 64, 0);
    }
    void set(std::size_t bit) {
        words[bit / 64] |= (std::uint64_t{1} << (bit % 64));
    }
    std::size_t count() const;
};

struct SamplingConfig {
    double gamma = 0.1;
    std::size_t sampleCap = 512;

    std::size_t samplePairBudget = 256;

    std::size_t structuralSamplePairs = 16;

    int structuralProfilingVertexLimit = 500000;
    std::uint64_t seed = 0x534c415054340001ULL;
};

struct QueryProfile {
    int queryVertices = 0;

    std::vector<std::size_t> candidateDomainSizes;

    std::vector<std::vector<VertexId>> samples;

    std::vector<std::vector<BitVector>> keep;

    std::vector<double> primitiveCycles;

    double localStructureCycles = 0.0;

    std::size_t localStructureUnits = 1;
    std::size_t totalSamplePairs = 0;

    bool structuralProfiled = true;

    const GraphIndex* index = nullptr;
};

QueryProfile buildQueryProfile(const GraphIndex& index, const FilterSpace& space,
                               const SamplingConfig& config);

}

#endif
