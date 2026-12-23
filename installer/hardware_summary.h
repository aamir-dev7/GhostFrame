#pragma once

#include <string>

namespace ce::setup {

// Multi-line, user-facing hardware summary shown by the setup wizard so the
// user can see what was detected on their machine. Every probe is optional: a
// failed one is omitted, never fatal.
std::wstring DescribeHardwareSummary(const std::wstring& installDirectory);

}  // namespace ce::setup
