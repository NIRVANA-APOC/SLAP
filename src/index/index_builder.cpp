#include "index_builder.hpp"

#include "graph.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace slap {

namespace {

constexpr std::uint32_t kMagic = 0x50414C53U;

void writeBytes(std::ostream& out, const void* data, std::size_t bytes) {
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(bytes));
    if (!out) throw std::runtime_error("failed to write the SLAP index");
}

template <typename T>
void writePod(std::ostream& out, T value) {
    static_assert(std::is_trivially_copyable_v<T>);
    writeBytes(out, &value, sizeof(T));
}

template <typename T>
T readPod(std::istream& in) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    in.read(reinterpret_cast<char*>(&value), sizeof(T));
    if (!in) throw std::runtime_error("truncated SLAP index file");
    return value;
}

template <typename T>
void writeVector(std::ostream& out, const std::vector<T>& values) {
    writePod<std::uint64_t>(out, static_cast<std::uint64_t>(values.size()));
    if (!values.empty()) writeBytes(out, values.data(), values.size() * sizeof(T));
}

template <typename T>
std::vector<T> readVector(std::istream& in, std::uint64_t maxElements) {
    const std::uint64_t size = readPod<std::uint64_t>(in);
    if (size > maxElements) {
        throw std::runtime_error("SLAP index section exceeds the size bound");
    }
    std::vector<T> values(static_cast<std::size_t>(size));
    if (size > 0) {
        in.read(reinterpret_cast<char*>(values.data()),
                static_cast<std::streamsize>(size * sizeof(T)));
        if (!in) throw std::runtime_error("truncated SLAP index vector");
    }
    return values;
}

void writeNested(std::ostream& out,
                 const std::vector<std::vector<VertexId>>& nested) {
    writePod<std::uint64_t>(out, static_cast<std::uint64_t>(nested.size()));
    for (const auto& row : nested) writeVector(out, row);
}

std::vector<std::vector<VertexId>> readNested(std::istream& in,
                                              std::uint64_t maxVertices) {
    const std::uint64_t rows = readPod<std::uint64_t>(in);
    if (rows > maxVertices) throw std::runtime_error("SLAP index row bound exceeded");
    std::vector<std::vector<VertexId>> nested(static_cast<std::size_t>(rows));
    for (auto& row : nested) row = readVector<VertexId>(in, maxVertices);
    return nested;
}

void writePairCsr(std::ostream& out, const PairCsr& csr) {
    writeVector(out, csr.offsets);
    writePod<std::uint64_t>(out, static_cast<std::uint64_t>(csr.entries.size()));
    for (const auto& entry : csr.entries) {
        writePod<std::int32_t>(out, entry.first);
        writePod<std::int32_t>(out, entry.second);
    }
}

PairCsr readPairCsr(std::istream& in, std::uint64_t maxVertices,
                     std::uint64_t maxEntries) {
    PairCsr csr;
    csr.offsets = readVector<std::uint32_t>(in, maxVertices + 1);
    const std::uint64_t count = readPod<std::uint64_t>(in);
    if (count > maxEntries) {
        throw std::runtime_error("SLAP index pair section exceeds the size bound");
    }
    csr.entries.resize(static_cast<std::size_t>(count));
    for (auto& entry : csr.entries) {
        entry.first = readPod<std::int32_t>(in);
        entry.second = readPod<std::int32_t>(in);
    }
    if (csr.offsets.size() != maxVertices + 1) {
        throw std::runtime_error("SLAP index CSR offset count mismatch");
    }
    return csr;
}

void writeIntCsr(std::ostream& out, const IntCsr& csr) {
    writeVector(out, csr.offsets);
    writeVector(out, csr.entries);
}

IntCsr readIntCsr(std::istream& in, std::uint64_t maxVertices,
                   std::uint64_t maxEntries) {
    IntCsr csr;
    csr.offsets = readVector<std::uint32_t>(in, maxVertices + 1);
    const std::uint64_t count = readPod<std::uint64_t>(in);
    if (count > maxEntries) {
        throw std::runtime_error("SLAP index int section exceeds the size bound");
    }
    csr.entries.resize(static_cast<std::size_t>(count));
    if (count > 0) {
        in.read(reinterpret_cast<char*>(csr.entries.data()),
                static_cast<std::streamsize>(count * sizeof(int)));
        if (!in) throw std::runtime_error("truncated SLAP index int section");
    }
    if (csr.offsets.size() != maxVertices + 1) {
        throw std::runtime_error("SLAP index CSR offset count mismatch");
    }
    return csr;
}

}

IndexBuildReport buildAndSaveGraphIndex(const std::string& dataGraphPath,
                                        const std::string& indexPath) {
    const Graph data = readGraph(dataGraphPath);
    const GraphIndex index = buildGraphIndex(data);
    saveGraphIndex(index, indexPath);
    IndexBuildReport report;
    std::ifstream file(indexPath, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("failed to stat the written SLAP index");
    report.indexBytes = static_cast<std::uint64_t>(file.tellg());
    return report;
}

void saveGraphIndex(const GraphIndex& index, const std::string& path) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("failed to open SLAP index for writing: " + path);
    writePod<std::uint32_t>(out, kMagic);
    writePod<std::int32_t>(out, index.n);
    writePod<std::uint64_t>(out, index.m);
    writeVector(out, index.label);
    writeNested(out, index.adj);
    writeVector(out, index.degree);

    writePod<std::uint64_t>(out, static_cast<std::uint64_t>(index.verticesByLabel.size()));
    std::vector<Label> labels;
    labels.reserve(index.verticesByLabel.size());
    for (const auto& entry : index.verticesByLabel) labels.push_back(entry.first);
    std::sort(labels.begin(), labels.end());
    for (const Label lbl : labels) {
        writePod<std::int32_t>(out, lbl);
        writeVector(out, index.verticesByLabel.at(lbl));
    }

    writeVector(out, index.labelBucketRank);
    {
        std::vector<std::uint64_t> keys;
        keys.reserve(index.labelCountIndex.postings.size());
        for (const auto& entry : index.labelCountIndex.postings) keys.push_back(entry.first);
        std::sort(keys.begin(), keys.end());
        writePod<std::uint64_t>(out, static_cast<std::uint64_t>(keys.size()));
        for (const std::uint64_t key : keys) {
            const LabelCountPosting& posting = index.labelCountIndex.postings.at(key);
            writePod<std::uint64_t>(out, key);
            writePod<std::uint64_t>(out, static_cast<std::uint64_t>(posting.thresholds.size()));
            if (!posting.thresholds.empty()) {
                writePod<std::uint64_t>(
                    out, static_cast<std::uint64_t>(posting.thresholds.front().size()));
            }
            for (const auto& words : posting.thresholds) writeVector(out, words);
        }
    }
    writeVector(out, index.twoHopPathCount);
    writeVector(out, index.triangleCount);
    writePairCsr(out, index.neighborhoodLabelCounts);
    writeIntCsr(out, index.neighborhoodDegrees);
    writePairCsr(out, index.neighborhoodLabelDegrees);
}

GraphIndex loadGraphIndex(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("failed to open SLAP index: " + path);
    if (readPod<std::uint32_t>(in) != kMagic) {
        throw std::runtime_error("not a SLAP index file: " + path);
    }
    GraphIndex index;
    index.n = readPod<std::int32_t>(in);
    index.m = readPod<std::uint64_t>(in);
    if (index.n < 0) throw std::runtime_error("negative vertex count in SLAP index");
    const std::uint64_t maxVertices = static_cast<std::uint64_t>(index.n);
    index.label = readVector<Label>(in, maxVertices);
    index.adj = readNested(in, maxVertices);
    index.degree = readVector<int>(in, maxVertices);

    const std::uint64_t bucketCount = readPod<std::uint64_t>(in);
    if (bucketCount > maxVertices) {
        throw std::runtime_error("SLAP index label bucket bound exceeded");
    }
    for (std::uint64_t i = 0; i < bucketCount; ++i) {
        const Label lbl = readPod<std::int32_t>(in);
        index.verticesByLabel.emplace(lbl, readVector<VertexId>(in, maxVertices));
    }

    index.labelBucketRank = readVector<std::int32_t>(in, maxVertices);
    {
        const std::uint64_t postingCount = readPod<std::uint64_t>(in);
        if (postingCount > 64ULL * 1024ULL * 1024ULL) {
            throw std::runtime_error("SLAP index label-count posting bound exceeded");
        }
        for (std::uint64_t i = 0; i < postingCount; ++i) {
            const std::uint64_t key = readPod<std::uint64_t>(in);
            const std::uint64_t thresholdCount = readPod<std::uint64_t>(in);
            if (thresholdCount > 1ULL << 20) {
                throw std::runtime_error("SLAP index threshold bound exceeded");
            }
            LabelCountPosting posting;
            posting.thresholds.resize(static_cast<std::size_t>(thresholdCount));
            if (thresholdCount > 0) {
                const std::uint64_t wordCount = readPod<std::uint64_t>(in);
                if (wordCount > maxVertices / 64 + 2) {
                    throw std::runtime_error("SLAP index bitmap word bound exceeded");
                }
                for (auto& words : posting.thresholds) {
                    words = readVector<std::uint64_t>(in, wordCount);
                    if (words.size() != wordCount) {
                        throw std::runtime_error("SLAP index bitmap length mismatch");
                    }
                }
            }
            index.labelCountIndex.postings.emplace(key, std::move(posting));
        }
    }
    index.twoHopPathCount = readVector<std::uint64_t>(in, maxVertices);
    index.triangleCount = readVector<std::uint32_t>(in, maxVertices);
    const std::uint64_t maxEntries = 2 * index.m + maxVertices + 1024;
    index.neighborhoodLabelCounts = readPairCsr(in, maxVertices, maxEntries);
    index.neighborhoodDegrees = readIntCsr(in, maxVertices, maxEntries);
    index.neighborhoodLabelDegrees = readPairCsr(in, maxVertices, maxEntries);
    return index;
}

void verifyGraphIndexEqual(const GraphIndex& expected, const GraphIndex& actual) {
    const auto require = [](bool condition, const char* what) {
        if (!condition) {
            throw std::runtime_error(std::string("SLAP index roundtrip mismatch: ") + what);
        }
    };
    require(expected.n == actual.n, "vertex count");
    require(expected.m == actual.m, "edge count");
    require(expected.label == actual.label, "labels");
    require(expected.adj == actual.adj, "adjacency");
    require(expected.degree == actual.degree, "degrees");
    require(expected.verticesByLabel == actual.verticesByLabel, "label buckets");
    require(expected.labelBucketRank == actual.labelBucketRank, "label bucket ranks");
    require(expected.labelCountIndex.postings.size() ==
                actual.labelCountIndex.postings.size(),
            "label-count posting count");
    for (const auto& entry : expected.labelCountIndex.postings) {
        const auto found = actual.labelCountIndex.postings.find(entry.first);
        require(found != actual.labelCountIndex.postings.end(),
                "label-count posting key");
        require(found->second.thresholds == entry.second.thresholds,
                "label-count posting bitmap");
    }
    require(expected.twoHopPathCount == actual.twoHopPathCount, "two-hop counts");
    require(expected.triangleCount == actual.triangleCount, "triangle counts");
    require(expected.neighborhoodLabelCounts.offsets ==
                actual.neighborhoodLabelCounts.offsets,
            "label-count offsets");
    require(expected.neighborhoodLabelCounts.entries ==
                actual.neighborhoodLabelCounts.entries,
            "label counts");
    require(expected.neighborhoodDegrees.offsets == actual.neighborhoodDegrees.offsets,
            "degree offsets");
    require(expected.neighborhoodDegrees.entries == actual.neighborhoodDegrees.entries,
            "neighbour degrees");
    require(expected.neighborhoodLabelDegrees.offsets ==
                actual.neighborhoodLabelDegrees.offsets,
            "label-degree offsets");
    require(expected.neighborhoodLabelDegrees.entries ==
                actual.neighborhoodLabelDegrees.entries,
            "label-degree entries");
}

}
