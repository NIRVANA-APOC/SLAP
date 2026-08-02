#include "filter_executor.hpp"

#include "filter_kernels.hpp"
#include "rooted_pattern.hpp"

#include <algorithm>

namespace slap {

namespace {

inline bool keepStructure(const GraphIndex& index, const FilterSpace& space,
                          const CandidateFilter& filter,
                          const QueryDemand& demand, VertexId candidate,
                          const ExactEvaluator& evaluator) {
    const RootedPattern& pattern =
        space.patterns[static_cast<std::size_t>(filter.patternClass)];
    std::uint64_t cap = static_cast<std::uint64_t>(demand.structureCount);
    if (filter.kind == FilterKind::StructureSet) cap = 1;
    if (cap == 0) return true;

    if (pattern.form == PatternForm::Triangle &&
        index.triangleCount[static_cast<std::size_t>(candidate)] < cap) {
        return false;
    }
    if (pattern.form == PatternForm::Path &&
        index.twoHopPathCount[static_cast<std::size_t>(candidate)] < cap) {
        return false;
    }
    const std::uint64_t count =
        evaluator.countRootedOccurrences(candidate, pattern, cap);
    return structureKeeps(filter, demand, count);
}

inline bool keepPrimitive(const GraphIndex& index, const FilterSpace& space,
                          int primitiveId, const QueryDemand& demand,
                          VertexId candidate, const ExactEvaluator& evaluator) {
    const CandidateFilter& filter =
        space.primitives[static_cast<std::size_t>(primitiveId)];
    switch (filter.kind) {
        case FilterKind::DegreeR0:
            return keepDegreeR0(index, demand, candidate);
        case FilterKind::LabelR1Count:
            return keepLabelR1CountScan(index, demand, candidate);
        case FilterKind::LabelR1Set:
            return keepLabelR1SetScan(index, demand, candidate);
        case FilterKind::DegreeR1:
            return keepDegreeR1(index, demand, candidate);
        case FilterKind::LabelDegreeR1:
            return keepLabelDegreeR1(index, demand, candidate);
        case FilterKind::StructureCount:
        case FilterKind::StructureSet:
            return keepStructure(index, space, filter, demand, candidate, evaluator);
    }
    return true;
}

bool applyLabelCountIndex(const GraphIndex& index, const FilterSpace& space,
                          int primitiveId, int root, bool rowIsFullBucket,
                          const std::vector<VertexId>& row,
                          std::vector<VertexId>& out, const QueryDemand& demand) {
    if (demand.neighborLabelCounts.empty()) return true;
    const Label rootLabel = space.queryLabels[static_cast<std::size_t>(root)];
    const bool setForm =
        space.primitives[static_cast<std::size_t>(primitiveId)].kind ==
        FilterKind::LabelR1Set;
    const std::vector<VertexId>& bucket = index.labelBucket(rootLabel);
    std::vector<const std::vector<std::uint64_t>*> bitmaps;
    bitmaps.reserve(demand.neighborLabelCounts.size());
    for (const auto& entry : demand.neighborLabelCounts) {
        const int threshold = setForm ? 1 : entry.second;
        const std::vector<std::uint64_t>* bitmap =
            index.labelCountIndex.bitmap(rootLabel, entry.first, threshold);
        if (bitmap == nullptr) return false;
        bitmaps.push_back(bitmap);
    }

    if (!rowIsFullBucket && row.size() * 2 < bucket.size()) {
        out.clear();
        for (const VertexId candidate : row) {
            const std::size_t rank = static_cast<std::size_t>(
                index.labelBucketRank[static_cast<std::size_t>(candidate)]);
            const std::size_t word = rank / 64;
            const std::uint64_t bit = std::uint64_t{1} << (rank % 64);
            bool keep = true;
            for (const std::vector<std::uint64_t>* bitmap : bitmaps) {
                if ((bitmap->at(word) & bit) == 0) {
                    keep = false;
                    break;
                }
            }
            if (keep) out.push_back(candidate);
        }
        return true;
    }

    std::vector<std::uint64_t> result = *bitmaps.front();
    for (std::size_t i = 1; i < bitmaps.size(); ++i) {
        const std::vector<std::uint64_t>& other = *bitmaps[i];
        for (std::size_t w = 0; w < result.size(); ++w) result[w] &= other[w];
    }
    std::vector<VertexId> survivors;
    survivors.reserve(bucket.size() / 8 + 1);
    for (std::size_t w = 0; w < result.size(); ++w) {
        std::uint64_t bits = result[w];
        while (bits != 0) {
            const int bit = __builtin_ctzll(bits);
            bits &= bits - 1;
            const std::size_t position = w * 64 + static_cast<std::size_t>(bit);
            if (position < bucket.size()) survivors.push_back(bucket[position]);
        }
    }
    if (rowIsFullBucket) {
        out.swap(survivors);
        return true;
    }

    out.clear();
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < row.size() && j < survivors.size()) {
        if (row[i] < survivors[j]) {
            ++i;
        } else if (survivors[j] < row[i]) {
            ++j;
        } else {
            out.push_back(row[i]);
            ++i;
            ++j;
        }
    }
    return true;
}

}

bool keepFilter(const GraphIndex& index, const FilterSpace& space,
                const FilterChannel& channel, int root, VertexId candidate,
                const ExactEvaluator& evaluator) {

    for (int c = 0; c < channel.conjunctCountInt(); ++c) {
        const int primitiveId = channel.conjunct(c);
        const QueryDemand& demand = space.demand(
            static_cast<std::size_t>(primitiveId), root);
        if (!keepPrimitive(index, space, primitiveId, demand, candidate,
                           evaluator)) {
            return false;
        }
    }
    return true;
}

ExecutionResult executeFilterPlan(const GraphIndex& index,
                                  const FilterSpace& space,
                                  const FilterPlan& plan) {
    ExecutionResult result;
    const int vertices = space.queryVertices;
    result.candidates.resize(static_cast<std::size_t>(vertices));

    std::vector<const std::vector<VertexId>*> rows(static_cast<std::size_t>(vertices),
                                                  nullptr);

    std::vector<std::vector<VertexId>> ownedRows[2] = {
        std::vector<std::vector<VertexId>>(static_cast<std::size_t>(vertices)),
        std::vector<std::vector<VertexId>>(static_cast<std::size_t>(vertices))};
    int ownedBuffer = 0;
    std::vector<char> rowIsFullBucket(static_cast<std::size_t>(vertices), 1);
    std::vector<char> filtered(static_cast<std::size_t>(vertices), 0);
    for (int u = 0; u < vertices; ++u) {
        rows[static_cast<std::size_t>(u)] =
            &index.labelBucket(space.queryLabels[static_cast<std::size_t>(u)]);
    }
    result.emptyDomain = false;
    for (int u = 0; u < vertices; ++u) {
        if (rows[static_cast<std::size_t>(u)]->empty()) result.emptyDomain = true;
    }

    const ExactEvaluator evaluator(index);
    for (const FilterChannel& channel : plan.actions) {
        if (result.emptyDomain) break;
        const int writeBuffer = ownedBuffer;
        ownedBuffer ^= 1;
        const bool isLabelCountForm =
            channel.conjunctCount == 1 &&
            (space.primitives[static_cast<std::size_t>(channel.conjunct(0))].kind ==
                 FilterKind::LabelR1Count ||
             space.primitives[static_cast<std::size_t>(channel.conjunct(0))].kind ==
                 FilterKind::LabelR1Set);
        for (int u = 0; u < vertices; ++u) {
            const std::size_t root = static_cast<std::size_t>(u);
            const std::vector<VertexId>& input = *rows[root];
            std::vector<VertexId>& output = ownedRows[writeBuffer][root];
            output.clear();
            bool applied = false;
            if (channel.conjunctCount == 1) {
                const int primitiveId = channel.conjunct(0);
                const QueryDemand& demand =
                    space.demand(static_cast<std::size_t>(primitiveId), u);
                if (isLabelCountForm) {
                    applied = applyLabelCountIndex(
                        index, space, primitiveId, u, rowIsFullBucket[root] != 0,
                        input, output, demand);
                }
                if (!applied) {
                    output.reserve(input.size());
                    for (const VertexId candidate : input) {
                        if (keepPrimitive(index, space, primitiveId, demand,
                                          candidate, evaluator)) {
                            output.push_back(candidate);
                        }
                    }
                }
            } else {
                output.reserve(input.size());
                for (const VertexId candidate : input) {
                    if (keepFilter(index, space, channel, u, candidate, evaluator)) {
                        output.push_back(candidate);
                    }
                }
            }
            filtered[root] = 1;
            const std::vector<VertexId>& bucket =
                index.labelBucket(space.queryLabels[root]);
            if (output.size() != bucket.size()) rowIsFullBucket[root] = 0;
            rows[root] = &output;
            if (output.empty()) result.emptyDomain = true;
        }
    }
    result.candidateCounts.resize(static_cast<std::size_t>(vertices));
    for (int u = 0; u < vertices; ++u) {
        const std::size_t root = static_cast<std::size_t>(u);
        if (filtered[root]) {
            result.candidates[root] = std::move(ownedRows[ownedBuffer == 0 ? 1 : 0][root]);
        } else {
            result.candidates[root] = *rows[root];
        }
        result.candidateCounts[root] = result.candidates[root].size();
    }
    return result;
}

}
