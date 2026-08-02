cmake_minimum_required(VERSION 3.16)
project(slap LANGUAGES CXX)

find_package(Threads REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG -march=native -Wall -Wextra -pedantic")
set(CMAKE_CXX_FLAGS_DEBUG   "-O0 -g -DDEBUG -Wall -Wextra -pedantic")

set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/src)

set(SLAP_SOURCES
    ${SRC}/preliminaries/graph.cpp
    ${SRC}/local_structure/rooted_pattern.cpp
    ${SRC}/local_structure/local_structure.cpp
    ${SRC}/local_structure/structure_library.cpp
    ${SRC}/abstraction/abstraction_scheme.cpp
    ${SRC}/algebra/constructor.cpp
    ${SRC}/function_space/fs_gen.cpp
    ${SRC}/function_space/canonicalize.cpp
    ${SRC}/function_space/dominance.cpp
    ${SRC}/index/graph_index.cpp
    ${SRC}/index/index_builder.cpp
    ${SRC}/estimation/sampling.cpp
    ${SRC}/estimation/pruning_estimator.cpp
    ${SRC}/estimation/cost_estimator.cpp
    ${SRC}/planning/greedy_filter_plan.cpp
    ${SRC}/execution/filter_executor.cpp
    ${SRC}/execution/matching_order.cpp
    ${SRC}/verify/lftj_verifier.cpp
)

set(SRC_DIRS
    ${SRC}/preliminaries ${SRC}/local_structure ${SRC}/abstraction
    ${SRC}/algebra ${SRC}/function_space ${SRC}/index ${SRC}/estimation
    ${SRC}/planning ${SRC}/execution ${SRC}/verify)
set(SLAP_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} ${SRC_DIRS})

set(SMS_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sms)
set(SMS_BUILD ${SMS_ROOT}/lib)
set(CMAKE_BUILD_RPATH "$ORIGIN/../third_party/sms/lib")

function(slap_link_sms target)
    target_include_directories(${target} SYSTEM PRIVATE ${SMS_ROOT})
    target_link_libraries(${target}
        ${SMS_BUILD}/libsms_verify.a
        ${SMS_BUILD}/libgraph.so
        ${SMS_BUILD}/libutility.so
        Threads::Threads
    )
endfunction()

add_executable(slap ${SRC}/cli/main.cpp ${SLAP_SOURCES})
target_include_directories(slap PRIVATE ${SLAP_INCLUDE_DIRS})
slap_link_sms(slap)

