// Log lines of the authored game hooks (declared in the guest kit's rex/logging.h). The game files
// pass plain integers; the text is formatted here, in the prebuilt part of the executable.
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>

#include <fmt/args.h>
#include <fmt/format.h>
#include <rex/logging.h>

extern "C" {
void venom_guest_logn(const char* format, const uint64_t* values, size_t count) {
  std::string text;
  try {
    fmt::dynamic_format_arg_store<fmt::format_context> arguments;
    for (size_t i = 0; i < count; ++i) arguments.push_back(values[i]);
    text = fmt::vformat(format, arguments);
  } catch (const std::exception&) {
    text = format;
  }
  REXLOG_INFO("{}", text);
}
void venom_guest_log0(const char* format) { venom_guest_logn(format, nullptr, 0); }
void venom_guest_log1(const char* format, uint64_t a) { venom_guest_logn(format, &a, 1); }
void venom_guest_log2(const char* format, uint64_t a, uint64_t b) {
  const uint64_t v[] = {a, b};
  venom_guest_logn(format, v, 2);
}
void venom_guest_log3(const char* format, uint64_t a, uint64_t b, uint64_t c) {
  const uint64_t v[] = {a, b, c};
  venom_guest_logn(format, v, 3);
}
}
