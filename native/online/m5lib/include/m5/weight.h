// Venom Online M5: the fight's weight class in results, rival records, boards and OWC belts.
//
// The game's online weight-class setting is the GameManager game attribute "FNWeightClass" (game
// attribute key table 0x82EFFE6C..; labels TXT_WEIGHTCLASS_HEAVYWEIGHT / MIDDLEWEIGHT / LIGHTWEIGHT, in
// that order, string tables at 0x82007DDC.. [C]). Venom's code follows the OWC BeltData class enum
// (BCTP, 0x8300380c [C]): 0 light, 1 middle, 2 heavy.
//
// The class is gymlib's signed field (G-M5-4, gymlib D62): ResultP / RivalResultP / Setup
// `weight_class`, signed by both fighters and never touched by redaction. (Before v0.1.12-online-test it
// rode the author personal blob "VWC1" + class; that stopgap is gone.)
#pragma once
#include <string>

#include "gymlib/model.h"

namespace venom::m5 {

constexpr uint8_t kWcLight = 0, kWcMiddle = 1, kWcHeavy = 2;
constexpr uint8_t kWcUnknown = 0xFF;  // not recorded (older record, redacted, or not an online fight)
constexpr uint8_t kWcAny = 0xFE;      // board / belt filter: every class

// FNWeightClass attribute value -> class. Numeric values follow the label order (0 heavy, 1 middle,
// 2 light) [I: checked in-game, M5_TEST_PLAN E]; names are matched case-insensitively.
uint8_t weight_class_from_attr(const std::string& v);
const char* weight_class_name(uint8_t wc);
static_assert(kWcLight == gym::kWeightLight && kWcMiddle == gym::kWeightMiddle &&
                  kWcHeavy == gym::kWeightHeavy && kWcUnknown == gym::kWeightUnknown,
              "m5 and gymlib weight-class codes must agree");
// The class a Result / RivalResult event carries in its signed payload, kWcUnknown otherwise.
uint8_t event_weight_class(const gym::MemberEvent& e);

}  // namespace venom::m5
