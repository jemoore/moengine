// Prints as a library might while the output belongs to a protocol. See
// test_protocol_output.cmake.

#include "protocol_output.h"

#include <cstdio>

int main() {
  std::fputs("before ", stdout);
  const auto output = moengine::ProtocolOutput::TakeStandardOutput();
  if (!output.ok()) return 1;
  std::fputs("noise\n", stdout);
  if (!(*output)->Write("message 1\n").ok()) return 1;
  std::fputs("noise\n", stdout);
  return (*output)->Write("message 2\n").ok() ? 0 : 1;
}
