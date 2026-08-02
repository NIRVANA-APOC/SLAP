#ifndef SLAP_INDEX_INDEX_BUILDER_HPP
#define SLAP_INDEX_INDEX_BUILDER_HPP

#include "graph_index.hpp"

#include <cstdint>
#include <string>

namespace slap {

struct IndexBuildReport {
    std::uint64_t indexBytes = 0;
};

IndexBuildReport buildAndSaveGraphIndex(const std::string& dataGraphPath,
                                        const std::string& indexPath);

void saveGraphIndex(const GraphIndex& index, const std::string& path);
GraphIndex loadGraphIndex(const std::string& path);

void verifyGraphIndexEqual(const GraphIndex& expected, const GraphIndex& actual);

}

#endif
