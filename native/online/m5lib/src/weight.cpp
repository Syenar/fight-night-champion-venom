// Venom Online M5: weight class (see weight.h).
#include "m5/weight.h"

#include <cctype>

#include "gymlib/model.h"

namespace venom::m5 {

uint8_t weight_class_from_attr(const std::string& v) {
  std::string s;
  for (char c : v) s.push_back(char(std::tolower(uint8_t(c))));
  if (s.find("heavy") != std::string::npos) return kWcHeavy;
  if (s.find("middle") != std::string::npos) return kWcMiddle;
  if (s.find("light") != std::string::npos) return kWcLight;
  if (s == "0") return kWcHeavy;
  if (s == "1") return kWcMiddle;
  if (s == "2") return kWcLight;
  return kWcUnknown;
}

const char* weight_class_name(uint8_t wc) {
  switch (wc) {
    case kWcLight: return "light";
    case kWcMiddle: return "middle";
    case kWcHeavy: return "heavy";
    default: return "unknown";
  }
}

uint8_t event_weight_class(const gym::MemberEvent& e) {
  if (e.type == gym::EvType::Result) {
    gym::ResultP p;
    if (gym::decode(e.payload, p)) return p.weight_class;
  } else if (e.type == gym::EvType::RivalResult) {
    gym::RivalResultP p;
    if (gym::decode(e.payload, p)) return p.weight_class;
  }
  return kWcUnknown;
}

}  // namespace venom::m5
