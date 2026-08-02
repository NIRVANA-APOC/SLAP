#include "filter_executor.hpp"
#include "filter_space.hpp"
#include "greedy_filter_plan.hpp"
#include "graph.hpp"
#include "graph_index.hpp"
#include "index_builder.hpp"
#include "lftj_verifier.hpp"
#include "matching_order.hpp"
#include "pruning_estimator.hpp"
#include "sampling.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using slap::CandidateFilter;
using slap::FilterChannel;
using slap::FilterPlan;
using slap::FilterSpace;
using slap::FsGenConfig;
using slap::CompositeFilter;
using slap::Graph;
using slap::GraphIndex;
using slap::PlannerConfig;
using slap::QueryGraph;
using slap::SamplingConfig;

long long micros(Clock::time_point begin, Clock::time_point end) {
    return std::chrono::duration_cast<std::chrono::microseconds>(end - begin).count();
}

struct MatchConfig {
    std::string indexPath;
    std::string dataPath;
    std::vector<std::string> queryPaths;
    std::string queriesFile;
    SamplingConfig sampling;
    PlannerConfig planner;
    FsGenConfig fsGen;
    std::uint64_t outputLimit = 1000000;
    bool csv = false;
    bool checkSafety = false;
    bool listFilters = false;
    std::string reportFamilyPath;
    bool evaluationBudgetSet = false;
    double evaluationBudget = 0.0;
};

struct QueryRunResult {
    std::string queryPath;
    FilterSpace space;
    FilterPlan plan;
    std::vector<std::size_t> candidateCounts;
    std::vector<int> order;
    std::uint64_t embeddings = 0;
    bool emptyDomain = false;
    long long loadUs = 0;
    long long featureUs = 0;
    long long sampleUs = 0;
    long long planUs = 0;
    long long filterUs = 0;
    long long orderUs = 0;
    long long verifyUs = 0;
    long long backendUs = 0;
    long long onlineUs = 0;
    long long totalUs = 0;
};

void printUsage(const char* program) {
    std::cerr <<
        "Usage:\n"
        "  " << program << " build --data <graph> -o <index>\n"
        "  " << program << " match --index <index> --data <graph> --query <query.graph>\n"
        "      [--query <query2.graph> ... | --queries-file <list>]\n"
        "      [--depth D]                 constructor depth d (default 2)\n"
        "      [--sample-ratio G]          sampling ratio gamma (default 0.1)\n"
        "      [--sample-cap N]            per-label sample cap (default 512)\n"
        "      [--max-plan-length K]       plan length bound K (default 4)\n"
        "      [--lambda L]                budget multiplier lambda (default 2)\n"
        "      [--evaluation-budget B]     override B = lambda * kappa_base(Q)\n"
        "      [--pool-cap N]              pool pruning bound (default 32)\n"
        "      [--no-pool-pruning]         optimize over the full non-dominated space\n"
        "      [--max-radius R] [--pattern-max-vertices V] [--star-leaves L]\n"
        "      [--output-limit N]          embedding cap (default 1000000, 0=none)\n"
        "      [--csv]                     emit CSV rows\n"
        "      [--check-safety]            planned vs empty-plan (soundness self-check)\n"
        "      [--list-filters]            print the query's filter space and exit\n"
        "      [--report-family FILE]      append per-query family/plan diagnostics CSV\n";
}

std::vector<std::string> readQueriesFile(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("failed to open queries file: " + path);
    std::vector<std::string> queries;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        queries.push_back(line);
    }
    return queries;
}

QueryRunResult runQuery(const GraphIndex& index, const QueryGraph& query,
                        const std::string& queryPath, const MatchConfig& config,
                        slap::VerifyContext* verifyContext, long long loadUs,
                        bool forcedEmptyPlan) {
    QueryRunResult result;
    result.queryPath = queryPath;
    result.loadUs = loadUs;

    const auto featureBegin = Clock::now();
    result.space = slap::fsGen(query, slap::ConstructorLibrary::paperDefault(),
                               config.fsGen);
    result.featureUs = micros(featureBegin, Clock::now());

    const auto sampleBegin = Clock::now();
    const slap::QueryProfile profile =
        slap::buildQueryProfile(index, result.space, config.sampling);
    result.sampleUs = micros(sampleBegin, Clock::now());

    const auto planBegin = Clock::now();
    PlannerConfig plannerConfig = config.planner;
    if (config.evaluationBudgetSet) {
        plannerConfig.evaluationBudget = config.evaluationBudget;
    }
    result.plan = forcedEmptyPlan
        ? FilterPlan{}
        : slap::greedyFilterPlan(profile, result.space, plannerConfig);
    result.planUs = micros(planBegin, Clock::now());

    const auto filterBegin = Clock::now();
    const slap::ExecutionResult execution =
        slap::executeFilterPlan(index, result.space, result.plan);
    result.filterUs = micros(filterBegin, Clock::now());
    result.candidateCounts = execution.candidateCounts;
    result.emptyDomain = execution.emptyDomain;

    const auto orderBegin = Clock::now();
    result.order = slap::candidateGreedyOrder(query, execution.candidateCounts);
    result.orderUs = micros(orderBegin, Clock::now());

    slap::VerifyStats verifyStats;
    std::uint64_t embeddings = 0;
    if (!execution.emptyDomain) {
        embeddings = slap::verifyExact(index, query, execution.candidates, result.order,
                                       config.outputLimit, verifyStats, verifyContext);
    }
    result.verifyUs = verifyStats.searchElapsedUs;
    result.backendUs = verifyStats.setupElapsedUs;
    result.embeddings = embeddings;
    result.onlineUs = result.featureUs + result.sampleUs + result.planUs +
                      result.filterUs + result.orderUs + result.verifyUs;
    result.totalUs = result.onlineUs + result.backendUs;
    return result;
}

void printCsvHeader() {
    std::cout << "template,empty_domain,total_candidates,embeddings,load_us,"
                 "feature_us,sample_us,plan_us,filter_us,order_us,verify_us,"
                 "online_us,backend_us,total_us\n";
}

void printCsvRow(const QueryRunResult& result) {
    std::size_t totalCandidates = 0;
    for (const std::size_t size : result.candidateCounts) totalCandidates += size;
    std::cout << "SLAP," << (result.emptyDomain ? "true" : "false") << ','
              << totalCandidates << ',' << result.embeddings << ','
              << result.loadUs << ',' << result.featureUs << ','
              << result.sampleUs << ',' << result.planUs << ','
              << result.filterUs << ',' << result.orderUs << ','
              << result.verifyUs << ',' << result.onlineUs << ','
              << result.backendUs << ',' << result.totalUs << '\n';
}

void printHuman(const QueryRunResult& result) {
    const FilterSpace& space = result.space;
    std::cout << "query=" << result.queryPath << "\n";
    std::cout << "  filter_space: patterns=" << space.patterns.size()
              << " schemes=" << space.report.schemesInstantiated
              << " primitives=" << space.report.primitivesCanonical
              << " non_dominated_primitives=" << space.report.primitivesNonDominated
              << " composites=" << space.report.compositesCanonical << "\n";
    std::cout << "  plan=[";
    for (std::size_t i = 0; i < result.plan.actions.size(); ++i) {
        if (i) std::cout << ", ";
        const slap::FilterChannel& action = result.plan.actions[i];
        std::cout << slap::filterKindName(action.filter.kind);
        if (action.filter.patternClass >= 0) {
            std::cout << '['
                      << space.patterns[static_cast<std::size_t>(
                             action.filter.patternClass)].canonicalKey
                      << ']';
        } else if (action.conjunctCount > 1) {
            std::cout << '{';
            for (int j = 0; j < action.conjunctCountInt(); ++j) {
                if (j) std::cout << '&';
                std::cout << action.conjunct(j);
            }
            std::cout << '}';
        }
    }
    std::cout << "] stop_reason=" << result.plan.stopReason
              << " kappa_hat=" << result.plan.kappa
              << " M_hat=" << result.plan.estimatedCandidates
              << " pool=" << result.plan.poolSize << "\n";
    std::cout << "  candidate_counts=[";
    for (std::size_t i = 0; i < result.candidateCounts.size(); ++i) {
        if (i) std::cout << ',';
        std::cout << result.candidateCounts[i];
    }
    std::cout << "] order=[";
    for (std::size_t i = 0; i < result.order.size(); ++i) {
        if (i) std::cout << ',';
        std::cout << result.order[i];
    }
    std::cout << "] embeddings=" << result.embeddings << "\n";
    std::cout << "  elapsed_us: feature=" << result.featureUs
              << " sample=" << result.sampleUs << " plan=" << result.planUs
              << " filter=" << result.filterUs << " order=" << result.orderUs
              << " verify=" << result.verifyUs
              << " online=" << result.onlineUs
              << " backend=" << result.backendUs
              << " total=" << result.totalUs << "\n";
}

MatchConfig parseMatchConfig(int argc, char** argv) {
    MatchConfig config;
    const auto requireValue = [&](int& i, const char* flag) -> std::string {
        if (i + 1 >= argc) throw std::runtime_error(std::string("missing value for ") + flag);
        return argv[++i];
    };
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--index") config.indexPath = requireValue(i, "--index");
        else if (arg == "--data") config.dataPath = requireValue(i, "--data");
        else if (arg == "--query") config.queryPaths.push_back(requireValue(i, "--query"));
        else if (arg == "--queries-file") config.queriesFile = requireValue(i, "--queries-file");
        else if (arg == "--depth") config.fsGen.maxConstructionDepth =
            std::stoi(requireValue(i, "--depth"));
        else if (arg == "--max-radius") config.fsGen.structureLibrary.maxRadius =
            std::stoi(requireValue(i, "--max-radius"));
        else if (arg == "--pattern-max-vertices")
            config.fsGen.structureLibrary.maxPatternVertices =
                std::stoi(requireValue(i, "--pattern-max-vertices"));
        else if (arg == "--star-leaves") config.fsGen.structureLibrary.maxStarLeaves =
            std::stoi(requireValue(i, "--star-leaves"));
        else if (arg == "--sample-ratio") config.sampling.gamma =
            std::stod(requireValue(i, "--sample-ratio"));
        else if (arg == "--sample-cap") config.sampling.sampleCap =
            static_cast<std::size_t>(std::stoull(requireValue(i, "--sample-cap")));
        else if (arg == "--max-plan-length") config.planner.maxPlanLength =
            std::stoi(requireValue(i, "--max-plan-length"));
        else if (arg == "--lambda") config.planner.lambda =
            std::stod(requireValue(i, "--lambda"));
        else if (arg == "--evaluation-budget") {
            config.evaluationBudgetSet = true;
            config.evaluationBudget = std::stod(requireValue(i, "--evaluation-budget"));
        } else if (arg == "--pool-cap") config.planner.poolCap =
            static_cast<std::size_t>(std::stoull(requireValue(i, "--pool-cap")));
        else if (arg == "--no-pool-pruning") config.planner.applyPoolPruning = false;
        else if (arg == "--output-limit") config.outputLimit =
            static_cast<std::uint64_t>(std::stoull(requireValue(i, "--output-limit")));
        else if (arg == "--csv") config.csv = true;
        else if (arg == "--check-safety") config.checkSafety = true;
        else if (arg == "--list-filters") config.listFilters = true;
        else if (arg == "--report-family") config.reportFamilyPath = requireValue(i, "--report-family");
        else throw std::runtime_error("unknown match option: " + arg);
    }
    if (!config.queriesFile.empty()) {
        const std::vector<std::string> fromFile = readQueriesFile(config.queriesFile);
        config.queryPaths.insert(config.queryPaths.end(), fromFile.begin(), fromFile.end());
    }
    if (config.indexPath.empty()) throw std::runtime_error("match requires --index");
    if (config.queryPaths.empty()) throw std::runtime_error("match requires --query or --queries-file");
    return config;
}

int runMatch(int argc, char** argv) {
    const MatchConfig config = parseMatchConfig(argc, argv);
    const auto loadBegin = Clock::now();
    GraphIndex index = slap::loadGraphIndex(config.indexPath);
    const long long loadUs = micros(loadBegin, Clock::now());

    const Graph data = slap::readGraph(config.dataPath);
    if (data.n != index.n || data.m != index.m) {
        throw std::runtime_error("data graph does not match the index");
    }
    slap::VerifyContext verifyContext(index);

    if (config.csv) printCsvHeader();
    std::ofstream familyReport;
    if (!config.reportFamilyPath.empty()) {
        familyReport.open(config.reportFamilyPath, std::ios::app);
        if (familyReport.tellp() == 0) {
            familyReport << "query,patterns,schemes,primitives,non_dominated_primitives,"
                            "composites,pool,plan_length,embeddings\n";
        }
    }
    for (const std::string& queryPath : config.queryPaths) {
        const QueryGraph query = slap::readQueryGraph(queryPath);
        if (config.listFilters) {
            const FilterSpace space = slap::fsGen(
                query, slap::ConstructorLibrary::paperDefault(), config.fsGen);
            for (const int id : space.nonDominatedPrimitives) {
                const CandidateFilter& filter =
                    space.primitives[static_cast<std::size_t>(id)];
                std::cout << "F_nd primitive " << id << ": "
                          << slap::filterKindName(filter.kind);
                if (filter.patternClass >= 0) {
                    std::cout << '['
                              << space.patterns[static_cast<std::size_t>(
                                     filter.patternClass)].canonicalKey
                              << ']';
                }
                std::cout << "\n";
            }
            for (const CompositeFilter& composite : space.composites) {
                std::cout << "F_composite:";
                for (int c = 0; c < composite.count; ++c) {
                    std::cout << ' '
                              << static_cast<int>(composite.conjuncts[static_cast<std::size_t>(c)]);
                }
                std::cout << "\n";
            }
            continue;
        }
        QueryRunResult result = runQuery(index, query, queryPath, config,
                                         &verifyContext, loadUs, false);
        if (config.checkSafety) {
            QueryRunResult empty = runQuery(index, query, queryPath, config,
                                            &verifyContext, loadUs, true);
            const bool ok = result.embeddings == empty.embeddings;
            std::cerr << "safety_check: query=" << queryPath
                      << " plan=" << result.embeddings
                      << " empty_plan=" << empty.embeddings
                      << (ok ? " OK" : " FAILED") << "\n";
            if (!ok) return 2;
        }
        if (config.csv) printCsvRow(result);
        else printHuman(result);
        if (familyReport.is_open()) {
            familyReport << queryPath << ',' << result.space.patterns.size() << ','
                         << result.space.report.schemesInstantiated << ','
                         << result.space.report.primitivesCanonical << ','
                         << result.space.report.primitivesNonDominated << ','
                         << result.space.report.compositesCanonical << ','
                         << result.plan.poolSize << ','
                         << result.plan.actions.size() << ','
                         << result.embeddings << '\n';
        }
    }
    return 0;
}

int runBuild(int argc, char** argv) {
    std::string dataPath;
    std::string outputPath;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto requireValue = [&](const char* flag) -> std::string {
            if (i + 1 >= argc) throw std::runtime_error(std::string("missing value for ") + flag);
            return argv[++i];
        };
        if (arg == "--data") dataPath = requireValue("--data");
        else if (arg == "-o" || arg == "--output") outputPath = requireValue("--output");
        else throw std::runtime_error("unknown build option: " + arg);
    }
    if (dataPath.empty() || outputPath.empty()) {
        throw std::runtime_error("build requires --data and -o");
    }
    const auto begin = Clock::now();
    const slap::IndexBuildReport report =
        slap::buildAndSaveGraphIndex(dataPath, outputPath);
    const long long elapsedUs = micros(begin, Clock::now());
    std::cout << "index=" << outputPath << "\n";
    std::cout << "  index_file_bytes=" << report.indexBytes << "\n";
    std::cout << "  elapsed_us: total=" << elapsedUs << "\n";
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            printUsage(argv[0]);
            return 1;
        }
        const std::string command = argv[1];
        if (command == "build") return runBuild(argc, argv);
        if (command == "match") return runMatch(argc, argv);
        printUsage(argv[0]);
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}
