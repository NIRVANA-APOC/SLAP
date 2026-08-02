#include "structure_library.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace slap {

namespace {

std::uint64_t binomial(int n, int k) {
    if (k < 0 || n < k) return 0;
    if (k == 0) return 1;
    k = std::min(k, n - k);
    std::uint64_t result = 1;
    for (int i = 1; i <= k; ++i) {
        result = result * static_cast<std::uint64_t>(n - k + i) /
                 static_cast<std::uint64_t>(i);
    }
    return result;
}

}

LocalStructureLibrary extractLocalStructureLibrary(
    const QueryGraph& query, const StructureLibraryConfig& config) {
    LocalStructureLibrary library;
    const int n = query.n;
    library.radius0.resize(static_cast<std::size_t>(n));
    library.radius1.resize(static_cast<std::size_t>(n));
    library.occurrences.assign(static_cast<std::size_t>(n), {});

    struct LabelPairHash {
        std::size_t operator()(const std::pair<Label, Label>& key) const {
            return static_cast<std::size_t>(
                (static_cast<std::uint64_t>(static_cast<std::uint32_t>(key.first)) << 32) ^
                static_cast<std::uint32_t>(key.second));
        }
    };
    struct LabelTripleHash {
        std::size_t operator()(const std::tuple<Label, Label, Label>& key) const {
            std::uint64_t h = static_cast<std::uint32_t>(std::get<0>(key));
            h = h * 0x9E3779B97F4A7C15ULL + static_cast<std::uint32_t>(std::get<1>(key));
            h = h * 0x9E3779B97F4A7C15ULL + static_cast<std::uint32_t>(std::get<2>(key));
            return static_cast<std::size_t>(h ^ (h >> 32));
        }
    };
    struct LabelQuadHash {
        std::size_t operator()(const std::array<Label, 4>& key) const {
            std::uint64_t h = 0x9E3779B97F4A7C15ULL;
            for (const Label label : key) {
                h = h * 0x100000001B3ULL + static_cast<std::uint32_t>(label);
            }
            return static_cast<std::size_t>(h ^ (h >> 32));
        }
    };
    std::unordered_map<Label, int> vertexClass;
    std::unordered_map<std::pair<Label, Label>, int, LabelPairHash> edgeClass;
    std::unordered_map<std::tuple<Label, Label, Label>, int, LabelTripleHash> triangleClass;
    std::unordered_map<std::tuple<Label, Label, Label>, int, LabelTripleHash> pathClass;
    std::unordered_map<std::array<Label, 4>, int, LabelQuadHash> starClass;
    vertexClass.reserve(static_cast<std::size_t>(n));
    edgeClass.reserve(static_cast<std::size_t>(n) * 4);
    triangleClass.reserve(static_cast<std::size_t>(n) * 4);
    pathClass.reserve(static_cast<std::size_t>(n) * 8);
    starClass.reserve(static_cast<std::size_t>(n) * 8);

    const auto registerClass = [&](const RootedPattern& pattern, int& classId) {
        classId = static_cast<int>(library.patterns.size());
        library.patterns.push_back(pattern);
        for (auto& row : library.occurrences) row.push_back(0);
    };
    const auto addOccurrence = [&](VertexId root, int classId,
                                   std::uint64_t count) {
        library.occurrences[static_cast<std::size_t>(root)]
                           [static_cast<std::size_t>(classId)] +=
            static_cast<int>(count);
    };

    for (VertexId u = 0; u < n; ++u) {
        library.radius0[static_cast<std::size_t>(u)] = buildLocalStructure(query, u, 0);
        library.radius1[static_cast<std::size_t>(u)] =
            (config.maxRadius >= 1 ? buildLocalStructure(query, u, 1)
                                   : library.radius0[static_cast<std::size_t>(u)]);

        const Label rootLabel = query.label[static_cast<std::size_t>(u)];
        const std::vector<VertexId>& neighbors = query.adj[static_cast<std::size_t>(u)];

        {
            const auto found = vertexClass.find(rootLabel);
            if (found == vertexClass.end()) {
                int id = 0;
                const auto inserted = vertexClass.emplace(rootLabel, 0);
                registerClass(makeRootedVertex(rootLabel), id);
                inserted.first->second = id;
                addOccurrence(u, id, 1);
            } else {
                addOccurrence(u, found->second, 1);
            }
        }

        if (config.maxRadius < 1) continue;

        std::vector<std::pair<Label, int>> neighborLabelCounts;
        {
            std::vector<Label> labels;
            labels.reserve(neighbors.size());
            for (const VertexId a : neighbors) {
                labels.push_back(query.label[static_cast<std::size_t>(a)]);
            }
            std::sort(labels.begin(), labels.end());
            for (std::size_t i = 0; i < labels.size();) {
                std::size_t j = i + 1;
                while (j < labels.size() && labels[j] == labels[i]) ++j;
                neighborLabelCounts.emplace_back(labels[i], static_cast<int>(j - i));
                i = j;
            }
        }

        for (const auto& entry : neighborLabelCounts) {
            const std::pair<Label, Label> key(rootLabel, entry.first);
            const auto found = edgeClass.find(key);
            if (found == edgeClass.end()) {
                int id = 0;
                const auto inserted = edgeClass.emplace(key, 0);
                registerClass(makeRootedEdgeCanonical(rootLabel, entry.first), id);
                inserted.first->second = id;
                addOccurrence(u, id, static_cast<std::uint64_t>(entry.second));
            } else {
                addOccurrence(u, found->second,
                              static_cast<std::uint64_t>(entry.second));
            }
        }

        for (std::size_t i = 0; i < neighbors.size(); ++i) {
            for (std::size_t j = i + 1; j < neighbors.size(); ++j) {
                if (!query.hasEdge(neighbors[i], neighbors[j])) continue;
                Label a = query.label[static_cast<std::size_t>(neighbors[i])];
                Label b = query.label[static_cast<std::size_t>(neighbors[j])];
                if (b < a) std::swap(a, b);
                const std::tuple<Label, Label, Label> key(rootLabel, a, b);
                const auto found = triangleClass.find(key);
                if (found == triangleClass.end()) {
                    int id = 0;
                    const auto inserted = triangleClass.emplace(key, 0);
                    registerClass(
                        makeRootedTriangleCanonical(rootLabel, a, b), id);
                    inserted.first->second = id;
                    addOccurrence(u, id, 1);
                } else {
                    addOccurrence(u, found->second, 1);
                }
            }
        }

        if (config.maxPatternVertices >= 4 && config.maxStarLeaves >= 3) {
            const std::size_t labelCount = neighborLabelCounts.size();
            for (std::size_t i = 0; i < labelCount; ++i) {
                for (std::size_t j = i; j < labelCount; ++j) {
                    for (std::size_t k = j; k < labelCount; ++k) {
                        const Label li = neighborLabelCounts[i].first;
                        const Label lj = neighborLabelCounts[j].first;
                        const Label lk = neighborLabelCounts[k].first;
                        std::uint64_t ways = 0;
                        if (i == j && j == k) {
                            ways = binomial(neighborLabelCounts[i].second, 3);
                        } else if (i == j) {
                            ways = binomial(neighborLabelCounts[i].second, 2) *
                                   static_cast<std::uint64_t>(
                                       neighborLabelCounts[k].second);
                        } else if (j == k) {
                            ways = static_cast<std::uint64_t>(
                                       neighborLabelCounts[i].second) *
                                   binomial(neighborLabelCounts[j].second, 2);
                        } else {
                            ways = static_cast<std::uint64_t>(
                                       neighborLabelCounts[i].second) *
                                   static_cast<std::uint64_t>(
                                       neighborLabelCounts[j].second) *
                                   static_cast<std::uint64_t>(
                                       neighborLabelCounts[k].second);
                        }
                        if (ways == 0) continue;
                        const std::array<Label, 4> key = {rootLabel, li, lj, lk};
                        const auto found = starClass.find(key);
                        if (found == starClass.end()) {
                            int id = 0;
                            const auto inserted = starClass.emplace(key, 0);
                            registerClass(
                                makeRootedStarCanonical(rootLabel, {li, lj, lk}),
                                id);
                            inserted.first->second = id;
                            addOccurrence(u, id, ways);
                        } else {
                            addOccurrence(u, found->second, ways);
                        }
                    }
                }
            }
        }

        if (config.maxRadius < 2) continue;

        for (const VertexId a : neighbors) {
            const Label aLabel = query.label[static_cast<std::size_t>(a)];
            for (const VertexId b : query.adj[static_cast<std::size_t>(a)]) {
                if (b == u) continue;
                const Label bLabel = query.label[static_cast<std::size_t>(b)];
                const std::tuple<Label, Label, Label> key(rootLabel, aLabel, bLabel);
                const auto found = pathClass.find(key);
                if (found == pathClass.end()) {
                    int id = 0;
                    const auto inserted = pathClass.emplace(key, 0);
                    registerClass(
                        makeRootedPath2Canonical(rootLabel, aLabel, bLabel), id);
                    inserted.first->second = id;
                    addOccurrence(u, id, 1);
                } else {
                    addOccurrence(u, found->second, 1);
                }
            }
        }
    }
    return library;
}

int findPatternClass(const LocalStructureLibrary& library,
                     const RootedPattern& pattern) {
    for (std::size_t i = 0; i < library.patterns.size(); ++i) {
        if (library.patterns[i].canonicalKey == pattern.canonicalKey) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

}
