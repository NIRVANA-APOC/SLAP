#ifndef SLAP_PRELIMINARIES_GRAPH_HPP
#define SLAP_PRELIMINARIES_GRAPH_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace slap {

using VertexId = int;
using Label = int;

struct GraphBase {
    int n = 0;
    std::uint64_t m = 0;
    std::vector<Label> label;
    std::vector<std::vector<VertexId>> adj;
    std::vector<int> degree;

    void finalize();
    bool hasEdge(VertexId u, VertexId v) const;
};

struct Graph : GraphBase {};

struct QueryGraph : GraphBase {};

Graph readGraph(const std::string& path);
QueryGraph readQueryGraph(const std::string& path);

}

#endif
