#include "graph.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace slap {

void GraphBase::finalize() {
    m = 0;
    degree.assign(static_cast<std::size_t>(n), 0);
    for (int u = 0; u < n; ++u) {
        std::vector<VertexId>& row = adj[static_cast<std::size_t>(u)];
        std::sort(row.begin(), row.end());
        row.erase(std::unique(row.begin(), row.end()), row.end());
        row.erase(std::remove(row.begin(), row.end(), u), row.end());
        degree[static_cast<std::size_t>(u)] = static_cast<int>(row.size());
        m += row.size();
    }
    m /= 2;
}

bool GraphBase::hasEdge(VertexId u, VertexId v) const {
    const std::vector<VertexId>& row = adj[static_cast<std::size_t>(u)];
    return std::binary_search(row.begin(), row.end(), v);
}

namespace {

void readSunGraph(const std::string& path, GraphBase& graph) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("failed to open graph file: " + path);

    auto skipWs = [](const char*& p) {
        while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
    };
    auto parseInt = [&skipWs](const char*& p) -> long long {
        skipWs(p);
        int sign = 1;
        if (*p == '-') { sign = -1; ++p; }
        long long value = 0;
        while (*p >= '0' && *p <= '9') {
            value = value * 10 + (*p - '0');
            ++p;
        }
        return sign * value;
    };
    auto growTo = [&graph](int size) {
        if (size <= graph.n) return;
        graph.label.resize(static_cast<std::size_t>(size), -1);
        graph.adj.resize(static_cast<std::size_t>(size));
        graph.n = size;
    };

    std::string line;
    while (std::getline(in, line)) {
        const char* p = line.data();
        skipWs(p);
        if (*p == '\0' || *p == '#') continue;
        if (*p == 't') {
            ++p;
            const int vertices = static_cast<int>(parseInt(p));
            (void)parseInt(p);
            growTo(vertices);
        } else if (*p == 'v') {
            ++p;
            const int id = static_cast<int>(parseInt(p));
            const int lbl = static_cast<int>(parseInt(p));
            if (id < 0) throw std::runtime_error("negative vertex id in " + path);
            growTo(id + 1);
            graph.label[static_cast<std::size_t>(id)] = lbl;
        } else if (*p == 'e') {
            ++p;
            const int u = static_cast<int>(parseInt(p));
            const int v = static_cast<int>(parseInt(p));
            growTo(std::max(u, v) + 1);
            if (u != v) {
                graph.adj[static_cast<std::size_t>(u)].push_back(v);
                graph.adj[static_cast<std::size_t>(v)].push_back(u);
            }
        } else {
            throw std::runtime_error("unknown graph file token in " + path);
        }
    }
    for (int u = 0; u < graph.n; ++u) {
        if (graph.label[static_cast<std::size_t>(u)] < 0) {
            throw std::runtime_error("graph file has a vertex without a label: " + path);
        }
    }
    graph.finalize();
}

}

Graph readGraph(const std::string& path) {
    Graph graph;
    readSunGraph(path, graph);
    return graph;
}

QueryGraph readQueryGraph(const std::string& path) {
    QueryGraph query;
    readSunGraph(path, query);
    return query;
}

}
