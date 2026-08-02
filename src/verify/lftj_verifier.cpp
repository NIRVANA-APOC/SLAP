#include "lftj_verifier.hpp"

#include "graph/graph.h"
#include "matching/BuildTable.h"
#include "matching/EvaluateQuery.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace slap {

namespace {

using ui = unsigned int;

std::string writeSunGraph(const std::string& prefix, const GraphBase& graph) {
    std::string pathTemplate = "/tmp/slap_" + prefix + "_XXXXXX.graph";
    std::vector<char> writableTemplate(pathTemplate.begin(), pathTemplate.end());
    writableTemplate.push_back('\0');
    const int fd = mkstemps(writableTemplate.data(), 6);
    if (fd == -1) {
        throw std::runtime_error("failed to create a temporary verifier graph");
    }
    close(fd);
    const std::string path(writableTemplate.data());
    std::ofstream out(path);
    if (!out) {
        std::remove(path.c_str());
        throw std::runtime_error("failed to open a temporary verifier graph");
    }
    out << "t " << graph.n << " " << graph.m << "\n";
    for (int u = 0; u < graph.n; ++u) {
        out << "v " << u << " " << graph.label[static_cast<std::size_t>(u)] << " "
            << graph.degree[static_cast<std::size_t>(u)] << "\n";
    }
    for (int u = 0; u < graph.n; ++u) {
        for (const int v : graph.adj[static_cast<std::size_t>(u)]) {
            if (u < v) out << "e " << u << " " << v << "\n";
        }
    }
    out.close();
    if (!out) {
        std::remove(path.c_str());
        throw std::runtime_error("failed to write a temporary verifier graph");
    }
    return path;
}

}

struct VerifyContext::Impl {
    ::Graph externalData;

    explicit Impl(const GraphBase& data) : externalData(false) {
        const std::string path = writeSunGraph("data", data);
        try {
            externalData.loadGraphFromFile(path);
        } catch (...) {
            std::remove(path.c_str());
            throw;
        }
        std::remove(path.c_str());
    }
};

VerifyContext::VerifyContext(const GraphBase& data)
    : impl_(std::make_unique<Impl>(data)) {}

VerifyContext::~VerifyContext() = default;

std::uint64_t verifyExact(const GraphBase& data, const QueryGraph& query,
                          const std::vector<std::vector<VertexId>>& candidates,
                          const std::vector<int>& order,
                          std::uint64_t outputLimit, VerifyStats& stats,
                          VerifyContext* context) {
    using Clock = std::chrono::steady_clock;
    const auto elapsedUs = [](Clock::time_point begin, Clock::time_point end) {
        return std::chrono::duration_cast<std::chrono::microseconds>(end - begin).count();
    };
    const std::size_t effectiveOutputLimit =
        outputLimit == 0 ? std::numeric_limits<std::size_t>::max() : outputLimit;
    stats.embeddingCount = 0;
    stats.searchElapsedUs = 0;
    stats.setupElapsedUs = 0;

    if (query.n == 1) {
        const std::uint64_t count =
            candidates.empty() ? 0 : candidates.front().size();
        stats.embeddingCount =
            outputLimit == 0 ? count : std::min(count, outputLimit);
        return stats.embeddingCount;
    }

    std::unique_ptr<VerifyContext> ownedContext;
    if (context == nullptr) {
        ownedContext = std::make_unique<VerifyContext>(data);
        context = ownedContext.get();
    }
    ::Graph& externalData = context->impl_->externalData;

    const auto setupBegin = Clock::now();
    const std::string queryPath = writeSunGraph("query", query);
    ::Graph externalQuery(false);
    externalQuery.loadGraphFromFile(queryPath);
    std::remove(queryPath.c_str());

    const ui queryVertices = static_cast<ui>(candidates.size());
    std::vector<std::vector<ui>> storage(queryVertices);
    std::vector<ui> counts(queryVertices);
    std::vector<ui*> offsets(queryVertices);
    for (ui u = 0; u < queryVertices; ++u) {
        storage[u].assign(candidates[u].begin(), candidates[u].end());
        counts[u] = static_cast<ui>(storage[u].size());
        offsets[u] = storage[u].data();
    }
    std::vector<ui> externalOrder(order.begin(), order.end());

    Edges*** edgeMatrix = new Edges**[queryVertices];
    for (ui i = 0; i < queryVertices; ++i) {
        edgeMatrix[i] = new Edges*[queryVertices];
    }
    BuildTable::buildTables(&externalData, &externalQuery, offsets.data(),
                            counts.data(), edgeMatrix);
    stats.setupElapsedUs = elapsedUs(setupBegin, Clock::now());

    const auto searchBegin = Clock::now();
    std::size_t callCount = 0;
    const std::size_t embeddings = EvaluateQuery::LFTJ(
        &externalData, &externalQuery, edgeMatrix, offsets.data(), counts.data(),
        externalOrder.data(), effectiveOutputLimit, callCount);
    stats.searchElapsedUs = elapsedUs(searchBegin, Clock::now());
    stats.embeddingCount = embeddings;

    for (ui i = 0; i < queryVertices; ++i) {
        for (ui j = 0; j < queryVertices; ++j) delete edgeMatrix[i][j];
        delete[] edgeMatrix[i];
    }
    delete[] edgeMatrix;
    return embeddings;
}

}
