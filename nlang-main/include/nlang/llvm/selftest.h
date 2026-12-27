// --==:: N Language. ::==--
// Module: N -> Compiler -> Driver -> LLVM -> SelfTest

#pragma once

namespace nlang {

// Compile a test module to a native object. Return zero on success.
// A null outDir selects the system temporary directory.
int runLlvmSelftest(const char* outDir);

} // namespace nlang
