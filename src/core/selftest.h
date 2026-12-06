// LATCH — automated end-to-end self-test suite.
#pragma once
#include "common.h"

namespace lch {

// Runs all self-tests and writes a detailed report to `<reportDir>\selftest_report.txt`.
// Returns 0 if every test passed, non-zero otherwise.
int RunSelfTest(const std::wstring& reportDir);

} // namespace lch
