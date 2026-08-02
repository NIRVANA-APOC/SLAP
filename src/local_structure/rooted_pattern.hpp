#ifndef SLAP_LOCAL_STRUCTURE_ROOTED_PATTERN_HPP
#define SLAP_LOCAL_STRUCTURE_ROOTED_PATTERN_HPP

#include "graph.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace slap {

enum class PatternForm : std::uint8_t { Vertex = 0, Edge = 1, Triangle = 2,
                                       Path = 3, Tree = 4 };

struct RootedPattern {
    PatternForm form = PatternForm::Vertex;
    int vertexCount = 1;
    int root = 0;
    std::vector<Label> labels;
    std::vector<std::pair<int, int>> edges;
    int radius = 0;
    std::string canonicalKey;

    void canonicalize();

    bool operator==(const RootedPattern& other) const {
        return canonicalKey == other.canonicalKey;
    }
    bool operator<(const RootedPattern& other) const {
        return canonicalKey < other.canonicalKey;
    }
};

RootedPattern makeRootedVertex(Label rootLabel);
RootedPattern makeRootedEdge(Label rootLabel, Label neighborLabel);
RootedPattern makeRootedTriangle(Label rootLabel, Label aLabel, Label bLabel);
RootedPattern makeRootedPath2(Label l0, Label l1, Label l2);
RootedPattern makeRootedStar(Label rootLabel, std::vector<Label> leafLabels);

RootedPattern makeRootedEdgeCanonical(Label rootLabel, Label neighborLabel);
RootedPattern makeRootedTriangleCanonical(Label rootLabel, Label aLabel, Label bLabel);
RootedPattern makeRootedPath2Canonical(Label l0, Label l1, Label l2);
RootedPattern makeRootedStarCanonical(Label rootLabel, std::vector<Label> leafLabels);

std::uint64_t countRootedEmbeddings(const GraphBase& graph, VertexId root,
                                    const RootedPattern& pattern,
                                    std::uint64_t cap);

}

#endif
