// --==:: N Language. ::==--
// Module: N -> Examples -> nbindapi -> plugin

#include <nbindapi/nbindapi.h>

#include <string>

namespace {

void twice(void*, const nbindapi::Invocation* call, const nbindapi::Result* result) {
    if (call->arguments.size == 0) {
        result->error(result->context, nbindapi::text("twice expects an expression"));
        return;
    }
    std::string source = "(2 * (";
    source.append(call->arguments.view());
    source += "))";
    result->replace(result->context, nbindapi::text(source));
}

bool initialize(const nbindapi::Host* host) {
    return host->register_expansion(host->context, nbindapi::Syntax::Directive, nbindapi::text("twice"), twice,
                                    nullptr) &&
           host->register_expansion(host->context, nbindapi::Syntax::Keyword, nbindapi::text("double_it"), twice,
                                    nullptr);
}

const nbindapi::Plugin plugin{nbindapi::abi_version, sizeof(nbindapi::Plugin), initialize};

} // namespace

NBINDAPI_ENTRY {
    return &plugin;
}
