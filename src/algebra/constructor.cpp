#include "constructor.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace slap {

ConstructorLibrary ConstructorLibrary::paperDefault() {
    ConstructorLibrary library;

    library.constructors.push_back(
        Constructor{ConstructorKind::Conjunction, 2, 3});

    library.constructors.push_back(
        Constructor{ConstructorKind::DimensionComposition, 2, 3});

    library.constructors.push_back(
        Constructor{ConstructorKind::MonotoneTransform, 1, 1});
    return library;
}

const char* constructorName(ConstructorKind kind) {
    switch (kind) {
        case ConstructorKind::Conjunction: return "Conjunction";
        case ConstructorKind::DimensionComposition: return "DimensionComposition";
        case ConstructorKind::MonotoneTransform: return "MonotoneTransform";
    }
    return "unknown";
}

ConstructorCertificate constructorCertificate(const Constructor& constructor) {
    switch (constructor.kind) {
        case ConstructorKind::Conjunction:
        case ConstructorKind::DimensionComposition:
        case ConstructorKind::MonotoneTransform:
            return {true, true};
    }
    return {false, false};
}

void verifyConstructorLibrary(const ConstructorLibrary& library) {
    if (library.constructors.empty()) {
        throw std::logic_error("the constructor library Omega is empty");
    }
    for (const Constructor& constructor : library.constructors) {
        const ConstructorCertificate certificate =
            constructorCertificate(constructor);
        if (!certificate.safetyPreserving ||
            !certificate.computabilityPreserving) {
            throw std::logic_error(
                std::string("constructor is not certified: ") +
                constructorName(constructor.kind));
        }
        if (constructor.minArity < 1 ||
            constructor.maxArity < constructor.minArity) {
            throw std::logic_error("constructor has an invalid arity bound");
        }
    }
}

}
