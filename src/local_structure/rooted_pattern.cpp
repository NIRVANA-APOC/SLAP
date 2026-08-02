#include "rooted_pattern.hpp"

#include <algorithm>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace slap {

namespace {

std::string serializePattern(PatternForm form, int vertexCount,
                             const std::vector<Label>& labels,
                             const std::vector<std::pair<int, int>>& edges) {
    std::ostringstream os;
    os << static_cast<int>(form) << ':' << vertexCount << ':';
    for (int i = 0; i < vertexCount; ++i) {
        if (i) os << ',';
        os << labels[static_cast<std::size_t>(i)];
    }
    os << ':';
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (i) os << ',';
        os << edges[i].first << '-' << edges[i].second;
    }
    return os.str();
}

void validatePattern(const RootedPattern& pattern) {
    if (pattern.vertexCount < 1 || pattern.root < 0 ||
        pattern.root >= pattern.vertexCount) {
        throw std::invalid_argument("rooted pattern has an invalid root");
    }
    if (static_cast<int>(pattern.labels.size()) != pattern.vertexCount) {
        throw std::invalid_argument("rooted pattern label/vertex count mismatch");
    }
    for (const auto& edge : pattern.edges) {
        if (edge.first < 0 || edge.second < 0 ||
            edge.first >= pattern.vertexCount ||
            edge.second >= pattern.vertexCount || edge.first == edge.second) {
            throw std::invalid_argument("rooted pattern has an invalid edge");
        }
    }
}

}

void RootedPattern::canonicalize() {
    validatePattern(*this);
    const int n = vertexCount;
    int minLabel = 0;
    for (int i = 0; i < n; ++i) minLabel = std::min(minLabel, labels[i]);
    std::vector<int> order(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) order[static_cast<std::size_t>(i)] = i;

    std::string bestKey;
    std::vector<Label> bestLabels;
    std::vector<std::pair<int, int>> bestEdges;
    std::vector<int> position(static_cast<std::size_t>(n));
    do {
        for (int i = 0; i < n; ++i) position[static_cast<std::size_t>(order[static_cast<std::size_t>(i)])] = i;
        std::vector<Label> candidateLabels(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            candidateLabels[static_cast<std::size_t>(position[static_cast<std::size_t>(i)])] = labels[static_cast<std::size_t>(i)];
        }
        std::vector<std::pair<int, int>> candidateEdges = edges;
        for (auto& edge : candidateEdges) {
            int a = position[static_cast<std::size_t>(edge.first)];
            int b = position[static_cast<std::size_t>(edge.second)];
            if (a > b) std::swap(a, b);
            edge = {a, b};
        }
        std::sort(candidateEdges.begin(), candidateEdges.end());
        const std::string key = serializePattern(form, n, candidateLabels, candidateEdges);
        if (bestKey.empty() || key < bestKey) {
            bestKey = key;
            bestLabels = candidateLabels;
            bestEdges = candidateEdges;
        }
    } while (std::next_permutation(order.begin() + 1, order.end()));
    canonicalKey = bestKey;
    labels = std::move(bestLabels);
    edges = std::move(bestEdges);
    root = 0;
}

namespace {

RootedPattern makePattern(PatternForm form, int vertexCount, int radius,
                          std::vector<Label> labels,
                          std::vector<std::pair<int, int>> edges) {
    RootedPattern pattern;
    pattern.form = form;
    pattern.vertexCount = vertexCount;
    pattern.root = 0;
    pattern.labels = std::move(labels);
    pattern.edges = std::move(edges);
    pattern.radius = radius;
    pattern.canonicalize();
    return pattern;
}

}

RootedPattern makeRootedVertex(Label rootLabel) {
    return makePattern(PatternForm::Vertex, 1, 0, {rootLabel}, {});
}

RootedPattern makeRootedEdge(Label rootLabel, Label neighborLabel) {
    return makePattern(PatternForm::Edge, 2, 1, {rootLabel, neighborLabel}, {{0, 1}});
}

RootedPattern makeRootedTriangle(Label rootLabel, Label aLabel, Label bLabel) {
    return makePattern(PatternForm::Triangle, 3, 1, {rootLabel, aLabel, bLabel},
                       {{0, 1}, {0, 2}, {1, 2}});
}

RootedPattern makeRootedPath2(Label l0, Label l1, Label l2) {
    return makePattern(PatternForm::Path, 3, 2, {l0, l1, l2}, {{0, 1}, {1, 2}});
}

RootedPattern makeRootedStar(Label rootLabel, std::vector<Label> leafLabels) {
    std::vector<Label> labels;
    labels.push_back(rootLabel);
    labels.insert(labels.end(), leafLabels.begin(), leafLabels.end());
    const int vertexCount = static_cast<int>(labels.size());
    std::vector<std::pair<int, int>> edges;
    for (int i = 1; i < vertexCount; ++i) edges.push_back({0, i});
    return makePattern(PatternForm::Tree, vertexCount, 1, std::move(labels),
                       std::move(edges));
}

namespace {

RootedPattern makeCanonicalPattern(PatternForm form, int vertexCount, int radius,
                                   std::vector<Label> labels,
                                   std::vector<std::pair<int, int>> edges,
                                   std::string canonicalKey) {
    RootedPattern pattern;
    pattern.form = form;
    pattern.vertexCount = vertexCount;
    pattern.root = 0;
    pattern.labels = std::move(labels);
    pattern.edges = std::move(edges);
    pattern.radius = radius;
    pattern.canonicalKey = std::move(canonicalKey);
    return pattern;
}

template <std::size_t N>
std::string buildKey(const char* formTag, int vertexCount,
                     const Label* labels, const std::pair<int, int>* edges,
                     int edgeCount) {
    char buffer[N];
    const auto appendInt = [](char* out, int value) -> int {
        char digits[12];
        int count = 0;
        if (value == 0) {
            digits[count++] = '0';
        }
        const bool negative = value < 0;
        unsigned int magnitude = negative
            ? static_cast<unsigned int>(-(value + 1)) + 1U
            : static_cast<unsigned int>(value);
        while (magnitude > 0) {
            digits[count++] = static_cast<char>('0' + magnitude % 10U);
            magnitude /= 10U;
        }
        int written = 0;
        if (negative) out[written++] = '-';
        while (count > 0) out[written++] = digits[--count];
        return written;
    };
    int position = 0;
    while (*formTag != '\0' && position + 1 < static_cast<int>(N)) {
        buffer[position++] = *formTag++;
    }
    buffer[position++] = ':';
    position += appendInt(buffer + position, vertexCount);
    buffer[position++] = ':';
    for (int i = 0; i < vertexCount; ++i) {
        if (i) buffer[position++] = ',';
        position += appendInt(buffer + position, labels[i]);
    }
    buffer[position++] = ':';
    for (int i = 0; i < edgeCount; ++i) {
        if (i) buffer[position++] = ',';
        position += appendInt(buffer + position, edges[i].first);
        buffer[position++] = '-';
        position += appendInt(buffer + position, edges[i].second);
    }
    return std::string(buffer, static_cast<std::size_t>(position));
}

}

RootedPattern makeRootedEdgeCanonical(Label rootLabel, Label neighborLabel) {
    const Label labels[2] = {rootLabel, neighborLabel};
    const std::pair<int, int> edges[1] = {{0, 1}};
    return makeCanonicalPattern(PatternForm::Edge, 2, 1,
                                {rootLabel, neighborLabel}, {{0, 1}},
                                buildKey<128>("1", 2, labels, edges, 1));
}

RootedPattern makeRootedTriangleCanonical(Label rootLabel, Label aLabel,
                                          Label bLabel) {
    if (bLabel < aLabel) std::swap(aLabel, bLabel);
    const Label labels[3] = {rootLabel, aLabel, bLabel};
    const std::pair<int, int> edges[3] = {{0, 1}, {0, 2}, {1, 2}};
    return makeCanonicalPattern(PatternForm::Triangle, 3, 1,
                                {rootLabel, aLabel, bLabel},
                                {{0, 1}, {0, 2}, {1, 2}},
                                buildKey<160>("2", 3, labels, edges, 3));
}

RootedPattern makeRootedPath2Canonical(Label l0, Label l1, Label l2) {

    const bool identityIsSmaller = l1 <= l2;
    const Label labels[3] = {l0, identityIsSmaller ? l1 : l2,
                             identityIsSmaller ? l2 : l1};
    const std::pair<int, int> firstEdge =
        identityIsSmaller ? std::pair<int, int>{0, 1} : std::pair<int, int>{0, 2};
    const std::pair<int, int> edgeList[2] = {firstEdge, {1, 2}};
    return makeCanonicalPattern(PatternForm::Path, 3, 2,
                                {labels[0], labels[1], labels[2]},
                                {edgeList[0], edgeList[1]},
                                buildKey<160>("3", 3, labels, edgeList, 2));
}

RootedPattern makeRootedStarCanonical(Label rootLabel, std::vector<Label> leafLabels) {
    std::sort(leafLabels.begin(), leafLabels.end());
    Label labels[8] = {rootLabel, 0, 0, 0, 0, 0, 0, 0};
    std::pair<int, int> edges[7];
    const int vertexCount = static_cast<int>(leafLabels.size()) + 1;
    if (vertexCount > 8) throw std::invalid_argument("rooted star is too large");
    for (int i = 1; i < vertexCount; ++i) {
        labels[i] = leafLabels[static_cast<std::size_t>(i - 1)];
        edges[i - 1] = {0, i};
    }
    std::vector<Label> storedLabels(labels, labels + vertexCount);
    std::vector<std::pair<int, int>> storedEdges(edges, edges + vertexCount - 1);
    return makeCanonicalPattern(PatternForm::Tree, vertexCount, 1,
                                std::move(storedLabels), std::move(storedEdges),
                                buildKey<200>("4", vertexCount, labels, edges,
                                              vertexCount - 1));
}

std::uint64_t countRootedEmbeddings(const GraphBase& graph, VertexId root,
                                    const RootedPattern& pattern,
                                    std::uint64_t cap) {
    if (pattern.vertexCount < 1 || pattern.vertexCount > 6) {
        throw std::invalid_argument("countRootedEmbeddings supports patterns up to 6 vertices");
    }
    if (root < 0 || root >= graph.n) return 0;
    if (pattern.labels[0] != graph.label[static_cast<std::size_t>(root)]) return 0;

    std::vector<VertexId> image(static_cast<std::size_t>(pattern.vertexCount), -1);
    image[0] = root;
    std::uint64_t count = 0;
    const auto matches = [&](int patternVertex, VertexId candidate) {
        if (graph.label[static_cast<std::size_t>(candidate)] !=
            pattern.labels[static_cast<std::size_t>(patternVertex)]) {
            return false;
        }
        for (VertexId previous = 0; previous < patternVertex; ++previous) {
            const int p = image[static_cast<std::size_t>(previous)];
            if (p < 0) continue;
            const bool patternEdge = std::find(pattern.edges.begin(), pattern.edges.end(),
                std::make_pair(std::min(previous, patternVertex),
                               std::max(previous, patternVertex))) != pattern.edges.end();
            if (patternEdge && !graph.hasEdge(p, candidate)) return false;
        }
        return true;
    };
    const auto recurse = [&](auto&& self, int next) -> void {
        if (count >= cap) return;
        if (next == pattern.vertexCount) {
            ++count;
            return;
        }

        std::vector<VertexId> candidates;
        int anchor = -1;
        for (const auto& edge : pattern.edges) {
            if (edge.first == next && image[static_cast<std::size_t>(edge.second)] >= 0) {
                anchor = image[static_cast<std::size_t>(edge.second)];
                break;
            }
            if (edge.second == next && image[static_cast<std::size_t>(edge.first)] >= 0) {
                anchor = image[static_cast<std::size_t>(edge.first)];
                break;
            }
        }
        if (anchor >= 0) {
            candidates = graph.adj[static_cast<std::size_t>(anchor)];
        } else {
            candidates.resize(static_cast<std::size_t>(graph.n));
            std::iota(candidates.begin(), candidates.end(), 0);
        }
        for (const VertexId candidate : candidates) {
            bool used = false;
            for (int p = 0; p < next; ++p) {
                if (image[static_cast<std::size_t>(p)] == candidate) { used = true; break; }
            }
            if (used) continue;
            if (!matches(next, candidate)) continue;
            image[static_cast<std::size_t>(next)] = candidate;
            self(self, next + 1);
            image[static_cast<std::size_t>(next)] = -1;
            if (count >= cap) return;
        }
    };
    recurse(recurse, 1);
    return count;
}

}
