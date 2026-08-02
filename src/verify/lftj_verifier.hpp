#ifndef SLAP_VERIFY_LFTJ_VERIFIER_HPP
#define SLAP_VERIFY_LFTJ_VERIFIER_HPP

#include "graph.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace slap {

struct VerifyStats {
    std::uint64_t embeddingCount = 0;
    long long searchElapsedUs = 0;
    long long setupElapsedUs = 0;
};

class VerifyContext {
public:
    explicit VerifyContext(const GraphBase& data);
    ~VerifyContext();
    VerifyContext(const VerifyContext&) = delete;
    VerifyContext& operator=(const VerifyContext&) = delete;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend std::uint64_t verifyExact(const GraphBase&, const QueryGraph&,
                                     const std::vector<std::vector<VertexId>>&,
                                     const std::vector<int>&, std::uint64_t,
                                     VerifyStats&, VerifyContext*);
};

std::uint64_t verifyExact(const GraphBase& data, const QueryGraph& query,
                          const std::vector<std::vector<VertexId>>& candidates,
                          const std::vector<int>& order,
                          std::uint64_t outputLimit,
                          VerifyStats& stats,
                          VerifyContext* context = nullptr);

}

#endif
