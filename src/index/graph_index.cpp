#include "graph_index.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <numeric>

namespace slap {

namespace {

std::uint64_t cappedBinomial(int n, int k, std::uint64_t cap) {
    if (k < 0 || n < k) return 0;
    if (k == 0) return 1;
    k = std::min(k, n - k);
    std::uint64_t result = 1;
    for (int i = 1; i <= k; ++i) {
        result = result * static_cast<std::uint64_t>(n - k + i) /
                 static_cast<std::uint64_t>(i);
        if (result >= cap) return cap;
    }
    return result;
}

}

GraphIndex buildGraphIndex(const Graph& data) {
    GraphIndex index;
    index.n = data.n;
    index.m = data.m;
    index.label = data.label;
    index.adj = data.adj;
    index.degree = data.degree;

    for (VertexId v = 0; v < index.n; ++v) {
        index.verticesByLabel[index.label[static_cast<std::size_t>(v)]].push_back(v);
    }
    for (auto& entry : index.verticesByLabel) {
        std::sort(entry.second.begin(), entry.second.end());
    }

    index.labelBucketRank.assign(static_cast<std::size_t>(index.n), 0);
    for (const auto& entry : index.verticesByLabel) {
        const std::vector<VertexId>& bucket = entry.second;
        for (std::size_t i = 0; i < bucket.size(); ++i) {
            index.labelBucketRank[static_cast<std::size_t>(bucket[i])] =
                static_cast<std::int32_t>(i);
        }
    }
    {

        std::unordered_map<std::uint64_t, int> maxCount;
        maxCount.reserve(4096);
        std::map<Label, int> counts;
        for (VertexId v = 0; v < index.n; ++v) {
            counts.clear();
            for (const VertexId a : index.adj[static_cast<std::size_t>(v)]) {
                ++counts[index.label[static_cast<std::size_t>(a)]];
            }
            const Label rootLabel = index.label[static_cast<std::size_t>(v)];
            for (const auto& entry : counts) {
                int& maximum = maxCount[LabelCountIndex::key(rootLabel, entry.first)];
                maximum = std::max(maximum, entry.second);
            }
        }
        std::uint64_t estimatedBytes = 0;
        for (const auto& entry : maxCount) {
            const Label rootLabel = static_cast<Label>(entry.first >> 32);
            const std::size_t bucketWords =
                (index.verticesByLabel.at(rootLabel).size() + 63) / 64;
            estimatedBytes += static_cast<std::uint64_t>(entry.second) *
                              bucketWords * sizeof(std::uint64_t);
        }
        constexpr std::uint64_t kMaxBitmapIndexBytes = 1024ULL * 1024ULL * 1024ULL;
        if (estimatedBytes <= kMaxBitmapIndexBytes) {
            index.labelCountIndex.postings.reserve(maxCount.size() * 2);
            for (const auto& entry : maxCount) {
                LabelCountPosting posting;
                const std::size_t bucketWords =
                    (index.verticesByLabel.at(static_cast<Label>(entry.first >> 32)).size() + 63) / 64;
                posting.thresholds.assign(static_cast<std::size_t>(entry.second),
                                          std::vector<std::uint64_t>(bucketWords, 0));
                index.labelCountIndex.postings.emplace(entry.first, std::move(posting));
            }

            for (VertexId v = 0; v < index.n; ++v) {
                counts.clear();
                for (const VertexId a : index.adj[static_cast<std::size_t>(v)]) {
                    ++counts[index.label[static_cast<std::size_t>(a)]];
                }
                const Label rootLabel = index.label[static_cast<std::size_t>(v)];
                const std::int32_t rank =
                    index.labelBucketRank[static_cast<std::size_t>(v)];
                for (const auto& entry : counts) {
                    LabelCountPosting& posting =
                        index.labelCountIndex.postings.at(
                            LabelCountIndex::key(rootLabel, entry.first));
                    const std::uint64_t bit =
                        std::uint64_t{1} << (static_cast<unsigned>(rank) % 64U);
                    const std::size_t word = static_cast<std::size_t>(rank) / 64;
                    for (int threshold = 0; threshold < entry.second; ++threshold) {
                        posting.thresholds[static_cast<std::size_t>(threshold)][word] |= bit;
                    }
                }
            }
        }
    }

    index.twoHopPathCount.assign(static_cast<std::size_t>(index.n), 0);
    for (VertexId v = 0; v < index.n; ++v) {
        std::uint64_t count = 0;
        for (const VertexId a : index.adj[static_cast<std::size_t>(v)]) {
            count += static_cast<std::uint64_t>(
                index.degree[static_cast<std::size_t>(a)] - 1);
        }
        index.twoHopPathCount[static_cast<std::size_t>(v)] = count;
    }

    index.triangleCount.assign(static_cast<std::size_t>(index.n), 0);
    for (VertexId u = 0; u < index.n; ++u) {
        const std::vector<VertexId>& row = index.adj[static_cast<std::size_t>(u)];
        for (std::size_t i = 0; i < row.size(); ++i) {
            const VertexId v = row[i];
            if (v <= u) continue;
            for (std::size_t j = i + 1; j < row.size(); ++j) {
                const VertexId w = row[j];
                if (!index.hasEdge(v, w)) continue;
                ++index.triangleCount[static_cast<std::size_t>(u)];
                ++index.triangleCount[static_cast<std::size_t>(v)];
                ++index.triangleCount[static_cast<std::size_t>(w)];
            }
        }
    }

    index.neighborhoodLabelCounts.offsets.assign(
        static_cast<std::size_t>(index.n) + 1, 0);
    index.neighborhoodDegrees.offsets.assign(
        static_cast<std::size_t>(index.n) + 1, 0);
    index.neighborhoodLabelDegrees.offsets.assign(
        static_cast<std::size_t>(index.n) + 1, 0);
    std::map<Label, int> labelCounts;
    std::vector<int> degrees;
    std::vector<std::pair<Label, int>> labelDegrees;
    for (VertexId v = 0; v < index.n; ++v) {
        const std::vector<VertexId>& row = index.adj[static_cast<std::size_t>(v)];
        labelCounts.clear();
        degrees.clear();
        labelDegrees.clear();
        degrees.reserve(row.size());
        labelDegrees.reserve(row.size());
        for (const VertexId a : row) {
            ++labelCounts[index.label[static_cast<std::size_t>(a)]];
            degrees.push_back(index.degree[static_cast<std::size_t>(a)]);
            labelDegrees.emplace_back(index.label[static_cast<std::size_t>(a)],
                                      index.degree[static_cast<std::size_t>(a)]);
        }
        std::sort(degrees.begin(), degrees.end());
        std::sort(labelDegrees.begin(), labelDegrees.end());
        for (const auto& entry : labelCounts) {
            index.neighborhoodLabelCounts.entries.push_back(
                {entry.first, entry.second});
        }
        index.neighborhoodLabelCounts.offsets[static_cast<std::size_t>(v) + 1] =
            static_cast<std::uint32_t>(index.neighborhoodLabelCounts.entries.size());
        for (const int value : degrees) {
            index.neighborhoodDegrees.entries.push_back(value);
        }
        index.neighborhoodDegrees.offsets[static_cast<std::size_t>(v) + 1] =
            static_cast<std::uint32_t>(index.neighborhoodDegrees.entries.size());
        for (const auto& entry : labelDegrees) {
            index.neighborhoodLabelDegrees.entries.push_back(entry);
        }
        index.neighborhoodLabelDegrees.offsets[static_cast<std::size_t>(v) + 1] =
            static_cast<std::uint32_t>(index.neighborhoodLabelDegrees.entries.size());
    }
    return index;
}

std::uint64_t ExactEvaluator::countRootedOccurrences(
    VertexId root, const RootedPattern& pattern, std::uint64_t cap) const {
    if (root < 0 || root >= index_.n) return 0;
    if (pattern.labels[0] != index_.label[static_cast<std::size_t>(root)]) return 0;
    if (cap == 0) return 0;

    switch (pattern.form) {
        case PatternForm::Vertex:
            return 1;

        case PatternForm::Edge: {

            const Label neighborLabel = pattern.labels[1];
            const auto& view = index_.neighborhoodLabelCounts;
            const auto* entries = view.data(root);
            const int size = view.size(root);
            const auto* found = std::lower_bound(entries, entries + size,
                neighborLabel,
                [](const std::pair<Label, int>& entry, Label value) {
                    return entry.first < value;
                });
            if (found == entries + size || found->first != neighborLabel) return 0;
            return std::min<std::uint64_t>(static_cast<std::uint64_t>(found->second), cap);
        }

        case PatternForm::Triangle: {

            const Label l1 = pattern.labels[1];
            const Label l2 = pattern.labels[2];
            const std::vector<VertexId>& rootNeighbors =
                index_.adj[static_cast<std::size_t>(root)];
            if (index_.triangleMark.size() < static_cast<std::size_t>(index_.n)) {

                index_.triangleMark.assign(static_cast<std::size_t>(index_.n), 0);
                index_.triangleMarkGeneration = 0;
            }
            ++index_.triangleMarkGeneration;
            if (index_.triangleMarkGeneration == 0) {
                std::fill(index_.triangleMark.begin(), index_.triangleMark.end(), 0);
                index_.triangleMarkGeneration = 1;
            }
            const std::uint32_t generation = index_.triangleMarkGeneration;
            for (const VertexId b : rootNeighbors) {
                index_.triangleMark[static_cast<std::size_t>(b)] = generation;
            }
            std::uint64_t count = 0;
            for (const VertexId a : rootNeighbors) {
                if (index_.label[static_cast<std::size_t>(a)] != l1) continue;
                for (const VertexId b : index_.adj[static_cast<std::size_t>(a)]) {
                    if (index_.triangleMark[static_cast<std::size_t>(b)] != generation) continue;
                    if (index_.label[static_cast<std::size_t>(b)] != l2) continue;
                    if (l1 == l2 && b < a) continue;
                    ++count;
                    if (count >= cap) return cap;
                }
            }
            return count;
        }

        case PatternForm::Path: {

            int middle = -1;
            int end = -1;
            for (std::size_t i = 1; i < pattern.labels.size(); ++i) {
                int incident = 0;
                for (const auto& edge : pattern.edges) {
                    if (edge.first == static_cast<int>(i) ||
                        edge.second == static_cast<int>(i)) {
                        ++incident;
                    }
                }
                if (incident == 2) middle = static_cast<int>(i);
                else if (incident == 1) end = static_cast<int>(i);
            }
            if (middle < 0 || end < 0) return 0;
            const Label l1 = pattern.labels[static_cast<std::size_t>(middle)];
            const Label l2 = pattern.labels[static_cast<std::size_t>(end)];
            std::uint64_t count = 0;
            for (const VertexId a : index_.adj[static_cast<std::size_t>(root)]) {
                if (index_.label[static_cast<std::size_t>(a)] != l1) continue;
                const auto& view = index_.neighborhoodLabelCounts;
                const auto* entries = view.data(a);
                const int size = view.size(a);
                const auto* found = std::lower_bound(entries, entries + size, l2,
                    [](const std::pair<Label, int>& entry, Label value) {
                        return entry.first < value;
                    });
                std::uint64_t occurrences = 0;
                if (found != entries + size && found->first == l2) {
                    occurrences = static_cast<std::uint64_t>(found->second);
                }

                if (l2 == index_.label[static_cast<std::size_t>(root)]) {
                    --occurrences;
                }
                count += occurrences;
                if (count >= cap) return cap;
            }
            return count;
        }

        case PatternForm::Tree: {

            std::map<Label, int> demanded;
            for (std::size_t i = 1; i < pattern.labels.size(); ++i) {
                ++demanded[pattern.labels[i]];
            }
            const auto& view = index_.neighborhoodLabelCounts;
            const auto* entries = view.data(root);
            const int size = view.size(root);
            std::uint64_t count = 1;
            for (const auto& demand : demanded) {
                const auto* found = std::lower_bound(entries, entries + size,
                    demand.first,
                    [](const std::pair<Label, int>& entry, Label value) {
                        return entry.first < value;
                    });
                int available = 0;
                if (found != entries + size && found->first == demand.first) {
                    available = found->second;
                }
                const std::uint64_t ways =
                    cappedBinomial(available, demand.second, cap);
                if (ways == 0) return 0;
                count *= ways;
                if (count >= cap) return cap;
            }
            return count;
        }
    }
    return 0;
}

}
