#ifndef SLAP_INDEX_GRAPH_INDEX_HPP
#define SLAP_INDEX_GRAPH_INDEX_HPP

#include "abstraction_scheme.hpp"
#include "graph.hpp"
#include "rooted_pattern.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace slap {

struct PairCsr {
    std::vector<std::uint32_t> offsets;
    std::vector<std::pair<Label, int>> entries;

    int size(VertexId v) const {
        return static_cast<int>(offsets[static_cast<std::size_t>(v) + 1] -
                                offsets[static_cast<std::size_t>(v)]);
    }
    const std::pair<Label, int>* data(VertexId v) const {
        return entries.data() + offsets[static_cast<std::size_t>(v)];
    }
};

struct IntCsr {
    std::vector<std::uint32_t> offsets;
    std::vector<int> entries;

    int size(VertexId v) const {
        return static_cast<int>(offsets[static_cast<std::size_t>(v) + 1] -
                                offsets[static_cast<std::size_t>(v)]);
    }
    const int* data(VertexId v) const {
        return entries.data() + offsets[static_cast<std::size_t>(v)];
    }
};

struct LabelCountPosting {
    std::vector<std::vector<std::uint64_t>> thresholds;
};

struct LabelCountIndex {
    std::unordered_map<std::uint64_t, LabelCountPosting> postings;

    static std::uint64_t key(Label rootLabel, Label neighborLabel) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(rootLabel)) << 32) |
               static_cast<std::uint32_t>(neighborLabel);
    }
    const LabelCountPosting* find(Label rootLabel, Label neighborLabel) const {
        const auto found = postings.find(key(rootLabel, neighborLabel));
        return found == postings.end() ? nullptr : &found->second;
    }
    const std::vector<std::uint64_t>* bitmap(Label rootLabel, Label neighborLabel,
                                             int minCount) const {
        const LabelCountPosting* posting = find(rootLabel, neighborLabel);
        if (posting == nullptr || minCount < 1 ||
            static_cast<std::size_t>(minCount) > posting->thresholds.size()) {
            return nullptr;
        }
        return &posting->thresholds[static_cast<std::size_t>(minCount - 1)];
    }
};

struct GraphIndex : GraphBase {

    std::unordered_map<Label, std::vector<VertexId>> verticesByLabel;

    std::vector<std::int32_t> labelBucketRank;

    LabelCountIndex labelCountIndex;

    std::vector<std::uint64_t> twoHopPathCount;

    std::vector<std::uint32_t> triangleCount;

    PairCsr neighborhoodLabelCounts;
    IntCsr neighborhoodDegrees;
    PairCsr neighborhoodLabelDegrees;

    mutable std::vector<std::uint32_t> triangleMark;
    mutable std::uint32_t triangleMarkGeneration = 0;

    NeighborLabelCountsView neighborLabelCountsView(VertexId v) const {
        return NeighborLabelCountsView{neighborhoodLabelCounts.data(v),
                                       neighborhoodLabelCounts.size(v)};
    }
    NeighborDegreesView neighborDegreesView(VertexId v) const {
        return NeighborDegreesView{neighborhoodDegrees.data(v),
                                   neighborhoodDegrees.size(v)};
    }
    NeighborhoodLabelDegreesView neighborhoodLabelDegreesView(VertexId v) const {
        return NeighborhoodLabelDegreesView{neighborhoodLabelDegrees.data(v),
                                            neighborhoodLabelDegrees.size(v)};
    }
    DataSideMeasurement measurementOf(VertexId v) const {
        DataSideMeasurement measurement;
        measurement.rootLabel = label[static_cast<std::size_t>(v)];
        measurement.rootDegree = degree[static_cast<std::size_t>(v)];
        measurement.neighborLabelCounts = neighborLabelCountsView(v);
        measurement.neighborDegrees = neighborDegreesView(v);
        measurement.neighborhoodLabelDegrees = neighborhoodLabelDegreesView(v);
        return measurement;
    }

    const std::vector<VertexId>& labelBucket(Label lbl) const {
        static const std::vector<VertexId> kEmpty;
        const auto found = verticesByLabel.find(lbl);
        return found == verticesByLabel.end() ? kEmpty : found->second;
    }
};

GraphIndex buildGraphIndex(const Graph& data);

class ExactEvaluator {
public:
    explicit ExactEvaluator(const GraphIndex& index) : index_(index) {}

    std::uint64_t countRootedOccurrences(VertexId root,
                                        const RootedPattern& pattern,
                                        std::uint64_t cap) const;

private:
    const GraphIndex& index_;
};

}

#endif
