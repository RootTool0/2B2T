// --==:: N Language. ::==--
// Module: N -> Tests -> Plugin -> bad_abi

#include <nbindapi/nbindapi.h>

namespace {

bool init(const nbindapi::Host*) {
    return true;
}

const nbindapi::Plugin incompatible{nbindapi::abi_version + 1, sizeof(nbindapi::Plugin), init};

} // namespace

NBINDAPI_ENTRY {
    return &incompatible;
}
