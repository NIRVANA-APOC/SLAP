#ifndef SLAP_ALGEBRA_CONSTRUCTOR_HPP
#define SLAP_ALGEBRA_CONSTRUCTOR_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

namespace slap {

enum class ConstructorKind : std::uint8_t {
    Conjunction = 0,
    DimensionComposition = 1,
    MonotoneTransform = 2,
};

struct Constructor {
    ConstructorKind kind = ConstructorKind::Conjunction;
    int minArity = 2;
    int maxArity = 2;
};

struct ConstructorLibrary {
    std::vector<Constructor> constructors;
    static ConstructorLibrary paperDefault();
};

const char* constructorName(ConstructorKind kind);

struct ConstructorCertificate {
    bool safetyPreserving = false;
    bool computabilityPreserving = false;
};

ConstructorCertificate constructorCertificate(const Constructor& constructor);

void verifyConstructorLibrary(const ConstructorLibrary& library);

}

#endif
