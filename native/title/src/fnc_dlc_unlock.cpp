// [FNC-DLC] Unlock all downloadable content (TU2 build).
//
// Fight Night Champion only treats DLC as owned after its DLC system (DIME) has confirmed the
// purchase with EA's servers, which are closed. The game's own lock checks are answered here:
//
//   * Boxers. Every boxer that was sold or unlocked through the store: the Legends Pack boxers,
//     the Champion Mode boxers ("All Champion Mode Boxers" and the single-boxer packs) and the
//     George Foreman pre-order bonus. In practice this is every locked boxer.
//       - sub_82D0F410(field, boxer_id), the boxer database getter: field 24 = LOCKED
//         (Boxer Gallery and other boxer lists).
//       - sub_82DA0C38(boxer_id) = IsBoxerUnlocked, behind the UI's IsCharacterLocked
//         (Fight Now boxer select).
//   * The Legends Pack venues 200 and 201: sub_82D98E08(venue_id) = IsVenueUnlocked, behind the
//     UI's IsVenueLocked.
//   * Bare Knuckles (the "Bare Knuckles Game Mode" item):
//       - sub_82DAC548(this, feature) = DLCAdapter::IsFeatureAvailable (ION_DLC), which the main
//         menu asks (feature 0) before listing Bare Knuckles Mode;
//       - sub_82D66AB0(game_mode_id) = an unlocked dlc_license_map row for that mode (mode 2).
//
//   * Athleticism boosts (Strength/Speed/... Bronze/Silver/Gold): sub_82D669D0(boost_id) asks the
//     dlc_license_map table for an Unlocked row with that BoostID. It is answered with "has a
//     row", so every boost sold as DLC is owned; boosts earned in Legacy Mode stay as they are.
//   * XP packs (Boxer Experience Point Pack 1000/5000/10000/25000 XP): these were consumables
//     whose remaining count came from EA's servers, and using one asked the servers to take it
//     away before the XP was added. Here every pack is always in stock, and ApplyConsumable adds
//     the XP to the boxer directly (the same fields the game updates after a successful
//     purchase: ExperiencePoints and ExperiencePointsPurchased).
//
// The venues and Bare Knuckles use files from the Legends Pack (dlc_main.big), so they are only
// unlocked while that pack is installed; the Legends boxers only exist when it is installed.
//
// Also here (v0.1.26), because it uses the same boxer records: RESET SKILL POINTS in Legacy Mode.
// See "Reset skill points" below. And the skill point limit a gym leader can set; see "Gym skill point limit".
//
// LEGACY > BAREKNUCKLE FIGHTS (Settings): every Legacy Mode fight is set up with the game's own Bare
// Knuckles flag. See "Bareknuckle Legacy Mode" below.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>

REXCVAR_DEFINE_BOOL(fnc_dlc_unlock, true, "Game",
                    "Unlock all DLC: boxers, Legends venues, Bare Knuckles (EA's servers are closed)");

extern "C" {
void __imp__sub_82D6AF30(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82D311A8(PPCContext& __restrict ctx, uint8_t* base);
void sub_82D86D28(PPCContext& __restrict ctx, uint8_t* base);  // face slot: move its files to a boxer id
void __imp__sub_82D3BCD8(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82D0F410(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82DA0C38(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82D98E08(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82D66AB0(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82DAC548(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82D669D0(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82D2D3B0(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82D01F60(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82DABA70(PPCContext& __restrict ctx, uint8_t* base);
// Database query helpers (as used by the game's own lookups).
void sub_82E80840(PPCContext& __restrict ctx, uint8_t* base);  // column(this, field)
void sub_82E80B08(PPCContext& __restrict ctx, uint8_t* base);  // column == value
void sub_82E80260(PPCContext& __restrict ctx, uint8_t* base);  // database handle
void sub_82E81A58(PPCContext& __restrict ctx, uint8_t* base);  // select from table
void sub_82E7E350(PPCContext& __restrict ctx, uint8_t* base);  // where
void sub_82E89640(PPCContext& __restrict ctx, uint8_t* base);  // run query -> result
void sub_82438E68(PPCContext& __restrict ctx, uint8_t* base);  // release handle
void sub_82E7D478(PPCContext& __restrict ctx, uint8_t* base);  // ~column
void sub_82E7DD28(PPCContext& __restrict ctx, uint8_t* base);  // result row count
void sub_82E895D8(PPCContext& __restrict ctx, uint8_t* base);  // ~result
void sub_8260E950(PPCContext& __restrict ctx, uint8_t* base);  // row(out, result, index)
void sub_82E81A20(PPCContext& __restrict ctx, uint8_t* base);  // row value(field) -> int*
void sub_82E7DBD8(PPCContext& __restrict ctx, uint8_t* base);  // ~row
// Licenses.
void __imp__sub_82D405B0(PPCContext& __restrict ctx, uint8_t* base);
void sub_82D6BD70(PPCContext& __restrict ctx, uint8_t* base);  // apply one license
// Consumables and boxer records.
void sub_82D963E0(PPCContext& __restrict ctx, uint8_t* base);  // consumable row ctor
void sub_82D3BB90(PPCContext& __restrict ctx, uint8_t* base);  // load consumable row by id
void sub_82D7BC68(PPCContext& __restrict ctx, uint8_t* base);  // consumable row dtor
void sub_82DA2080(PPCContext& __restrict ctx, uint8_t* base);  // boxer record by boxer id
void sub_82D6AE20(PPCContext& __restrict ctx, uint8_t* base);  // release boxer record
void sub_82DB6D50(PPCContext& __restrict ctx, uint8_t* base);  // UI event sender
void sub_82DAC6A0(PPCContext& __restrict ctx, uint8_t* base);  // send consume result (1, result)
// Skill growth.
void __imp__sub_82E01590(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82E033A0(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82DA2EE8(PPCContext& __restrict ctx, uint8_t* base);
void sub_82E01418(PPCContext& __restrict ctx, uint8_t* base);  // online starting levels (tables, archetype, out)
void sub_82D057C0(PPCContext& __restrict ctx, uint8_t* base);  // weight class of record field 5
void sub_82D0C388(PPCContext& __restrict ctx, uint8_t* base);  // online XP changed (this, weight class, XP)
void __imp__sub_82DE6400(PPCContext& __restrict ctx, uint8_t* base);
void sub_82DB6CF8(PPCContext& __restrict ctx, uint8_t* base);  // boxer record being edited (this, boxer id)
void sub_82D00F88(PPCContext& __restrict ctx, uint8_t* base);  // game services
void sub_82A14CE0(PPCContext& __restrict ctx, uint8_t* base);  // growth tables (services)
void sub_82E01310(PPCContext& __restrict ctx, uint8_t* base);  // starting levels (tables, growth info with archetype first, 1)
void sub_82E03310(PPCContext& __restrict ctx, uint8_t* base);  // XP cost (tables, archetype, skill, level)
}

namespace {

constexpr uint32_t kFieldLocked = 24;
constexpr uint32_t kDlcVenues[] = {200, 201};  // dlc_venue_200.xml / dlc_venue_201.xml
constexpr uint32_t kBareKnucklesFeature = 0;
constexpr uint32_t kBareKnucklesGameMode = 2;
// The Fight Night Legends Pack package (its folder name under ...\45410915\00000002).
constexpr const char* kLegendsPackage = "E40F674A98DA244CD018C51ACA9815966328CED345";

int RuntimeValue(const char* name) {  // 0 with a runtime that does not have it
  HMODULE m = GetModuleHandleW(L"rexruntimerd.dll");
  if (!m) m = GetModuleHandleW(L"rexruntime.dll");
  auto fn = m ? reinterpret_cast<int (*)()>(GetProcAddress(m, name)) : nullptr;
  return fn ? fn() : 0;
}
bool OnlineActive() {  // started with Online on
  static const bool active = RuntimeValue("VenomOnline_IsActive") != 0;
  return active;
}

// --- Extras (Settings > EXTRAS, and the camera adjustments in Settings > CAMERA) ---
// Each row is a choice index, saved in venom-settings as venom_extra_<name>=<index> by the Settings screen
// (venom_ui_settings::Save). Not cvars on purpose: the online join check compares every cvar it does not
// know between two players, and none of these changes an online fight.
struct Extra {
  int id;            // Settings row
  const char* name;  // venom_extra_<name>
  int max, def;
};
constexpr Extra kExtras[] = {
    {224, "camera_distance", 8, 2}, {225, "camera_height", 7, 2},  {226, "camera_side", 5, 2},
    {227, "camera_zoom", 4, 2},     {228, "camera_fp_zoom", 4, 2}, {229, "camera_smooth", 4, 2},
    {351, "skill_cap", 4, 0},       {352, "dlc", 1, 1},            {353, "skip_movies", 1, 1},
    {354, "developer_menu", 1, 0},  {355, "stat_block", 1, 0},
    {356, "texture_memory", 2, 0},  // used by the launcher
};
constexpr size_t kExtraCount = sizeof(kExtras) / sizeof(kExtras[0]);
std::array<std::atomic<int>, kExtraCount> g_extra;
std::array<int, kExtraCount> g_extra_start;  // as the game started

int ExtraIndex(int id) {
  for (size_t i = 0; i < kExtraCount; ++i)
    if (kExtras[i].id == id) return int(i);
  return -1;
}
// The saved choices, read once; false while the game's folders are not known yet.
bool LoadExtras() {
  static std::atomic<bool> loaded{false};
  if (loaded.load(std::memory_order_acquire)) return true;
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  if (loaded.load()) return true;
  auto* runtime = rex::Runtime::instance();
  if (!runtime) return false;
  for (size_t i = 0; i < kExtraCount; ++i) g_extra[i].store(kExtras[i].def);
  std::ifstream in(runtime->user_data_root() / "venom-settings");
  for (std::string line; std::getline(in, line);) {
    for (size_t i = 0; i < kExtraCount; ++i) {
      const std::string key = std::string("venom_extra_") + kExtras[i].name + "=";
      if (line.rfind(key, 0) != 0) continue;
      const std::string value = line.substr(key.size(), line.find_last_not_of("\r \t") + 1 - key.size());
      if (value.size() == 1 && value[0] >= '0' && value[0] - '0' <= kExtras[i].max) g_extra[i].store(value[0] - '0');
    }
  }
  for (size_t i = 0; i < kExtraCount; ++i) g_extra_start[i] = g_extra[i].load();
  loaded.store(true, std::memory_order_release);
  return true;
}
int ExtraValue(int id) {
  const int i = ExtraIndex(id);
  return i < 0 ? 0 : LoadExtras() ? g_extra[size_t(i)].load(std::memory_order_relaxed) : kExtras[i].def;
}

// EXTRAS > DOWNLOADABLE CONTENT: LOCKED behaves like a console without EA's servers. As the game started
// (the licenses are applied once, at start-up); always unlocked while Online is on, so both players have
// the same content.
bool Enabled() {
  static const bool wanted = ExtraValue(352) != 0;
  return REXCVAR_GET(fnc_dlc_unlock) && (wanted || OnlineActive());
}

bool LegendsPackInstalled() {
  static const bool installed = [] {
    auto* runtime = rex::Runtime::instance();
    std::error_code ec;
    bool found = runtime && std::filesystem::is_directory(
                                runtime->user_data_root() / "0000000000000000" / "45410915" /
                                    "00000002" / kLegendsPackage,
                                ec);
    REXLOG_INFO("[FNC-DLC] all DLC unlocked; Legends Pack {}", found ? "installed" : "not installed");
    return found;
  }();
  return installed;
}

// Generated TU2 callers use direct C++ calls for these two predicates, so the
// exported dispatch wrappers below are bypassed. Keep the direct-call gate in
// this source module so both paths share the same entitlement and package test.
extern "C" bool fnc_dlc_force_feature(uint32_t feature) {
  return Enabled() && feature == kBareKnucklesFeature && LegendsPackInstalled();
}

extern "C" bool fnc_dlc_force_game_mode(uint32_t mode) {
  return Enabled() && mode == kBareKnucklesGameMode && LegendsPackInstalled();
}

// --- Bareknuckle Legacy Mode ---
// The fight setup (FightSetupInfo, *0x82FE1E30) has one byte, +444, that makes a fight bareknuckle
// (sub_8236DF58 writes it, sub_8236DF60 reads it). The bare hands, the attribdb_gameplay_bare damage
// data, blood and sound all follow it. The Bare Knuckles menu sets it, and entering another game mode
// clears it. sub_82D3BCD8(manager) builds the setup of the coming fight: manager+16 is the game mode
// object (its +8 is 1 in Legacy Mode), setup+52 is the kind of bout (0 = a real fight, 1 to 10 =
// training and sparring, which keep their own gloves).
std::atomic<int> g_legacy_bareknuckle{-1};  // -1 = not read from venom-settings yet

bool LegacyBareknuckle() {
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  if (g_legacy_bareknuckle.load() < 0) {
    auto* runtime = rex::Runtime::instance();
    if (!runtime) return false;
    bool on = false;
    std::ifstream in(runtime->user_data_root() / "venom-settings");
    for (std::string line; std::getline(in, line);)
      if (line.rfind("venom_legacy_bareknuckle=true", 0) == 0) on = true;
    g_legacy_bareknuckle.store(on);
  }
  return g_legacy_bareknuckle.load() == 1;
}

// Logs the first time each item is reported as unlocked.
void LogOnce(const char* what, uint32_t id) {
  static std::mutex mutex;
  static std::unordered_set<uint64_t> seen;
  uint64_t key = (uint64_t(what[0]) << 32) | id;
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (!seen.insert(key).second) return;
  }
  REXLOG_INFO("[FNC-DLC] {} {} reported as unlocked", what, id);
}

// Preserve the first observed result even when the title-side predicate does not unlock the item.
// This distinguishes "the title never called the predicate" from "the predicate returned locked".
void LogProbeOnce(const char* what, uint32_t arg, uint32_t result) {
  static std::mutex mutex;
  static std::unordered_set<uint64_t> seen;
  uint64_t key = (uint64_t(reinterpret_cast<uintptr_t>(what)) >> 4) ^
                 (uint64_t(arg) << 1) ^ uint64_t(result & 1);
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (!seen.insert(key).second) return;
  }
  REXLOG_INFO("[FNC-DLC-PROBE] {} arg={} result={}", what, arg, result & 0xFF);
}

inline uint32_t Ld(uint8_t* base, uint32_t a) {
  return __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + a));
}

void Call(PPCContext& ctx, uint8_t* base, uint32_t fn) {
  rex::runtime::ResolveIndirectFunction(fn)(ctx, base);
}
// obj->vtable[off](obj, a, b)
uint32_t VCall(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t off, uint32_t a = 0,
               uint32_t b = 0) {
  ctx.r3.u64 = obj;
  ctx.r4.u64 = a;
  ctx.r5.u64 = b;
  Call(ctx, base, Ld(base, Ld(base, obj) + off));
  return ctx.r3.u32;
}

constexpr uint32_t kLicenseMapTable = 0x82FA6208;  // dlc_license_map columns
constexpr uint32_t kLicenseBoostId = 28;           // BoostID column offset in that list
constexpr uint32_t kDbSchema = 0x83061C44;
constexpr uint32_t kLicenseMapName = 0x82FA6238;

// True if dlc_license_map has a row for this BoostID, whether or not it is unlocked. This is
// sub_82D669D0 without its "Unlocked" condition.
bool BoostHasLicenseRow(PPCContext& ctx, uint8_t* base, uint32_t boost_id) {
  constexpr uint32_t kSize = 256;
  uint32_t saved_sp = ctx.r1.u32;
  uint32_t sp = saved_sp - kSize;
  *reinterpret_cast<uint32_t*>(base + sp) = __builtin_bswap32(saved_sp);
  ctx.r1.u64 = sp;

  ctx.r3.u64 = sp + 96;
  ctx.r4.u64 = Ld(base, kLicenseMapTable + kLicenseBoostId);
  sub_82E80840(ctx, base);
  ctx.r4.u64 = boost_id;
  sub_82E80B08(ctx, base);
  uint32_t condition = ctx.r3.u32;
  ctx.r3.u64 = sp + 84;
  ctx.r4.u64 = Ld(base, kDbSchema);
  sub_82E80260(ctx, base);
  ctx.r4.u64 = ctx.r3.u64;
  ctx.r3.u64 = sp + 80;
  ctx.r5.u64 = Ld(base, kLicenseMapName);
  sub_82E81A58(ctx, base);
  ctx.r4.u64 = condition;
  ctx.r5.u64 = 1;
  sub_82E7E350(ctx, base);
  ctx.r4.u64 = ctx.r3.u64;
  ctx.r3.u64 = sp + 160;
  sub_82E89640(ctx, base);
  ctx.r3.u64 = sp + 80;
  sub_82438E68(ctx, base);
  ctx.r3.u64 = sp + 84;
  sub_82438E68(ctx, base);
  ctx.r3.u64 = sp + 96;
  sub_82E7D478(ctx, base);
  ctx.r3.u64 = sp + 160;
  sub_82E7DD28(ctx, base);
  bool found = (ctx.r3.u32 & 0xFFFF) != 0;
  ctx.r3.u64 = sp + 160;
  sub_82E895D8(ctx, base);

  ctx.r1.u64 = saved_sp;
  return found;
}

// dlc_license_map columns (offsets in the column list at kLicenseMapTable).
constexpr uint32_t kLicenseLicenseId = 4, kLicenseVenueId = 12, kLicenseGameModeId = 24;

// Every license in dlc_license_map: {LicenseID, VenueId, GameModeID}.
struct LicenseRow {
  int32_t license, venue, game_mode;
};
std::vector<LicenseRow> AllLicenses(PPCContext& ctx, uint8_t* base) {
  constexpr uint32_t kSize = 256;
  uint32_t saved_sp = ctx.r1.u32;
  uint32_t sp = saved_sp - kSize;
  *reinterpret_cast<uint32_t*>(base + sp) = __builtin_bswap32(saved_sp);
  ctx.r1.u64 = sp;

  // SELECT * FROM dlc_license_map
  ctx.r3.u64 = sp + 84;
  ctx.r4.u64 = Ld(base, kDbSchema);
  sub_82E80260(ctx, base);
  ctx.r4.u64 = ctx.r3.u64;
  ctx.r3.u64 = sp + 80;
  ctx.r5.u64 = Ld(base, kLicenseMapName);
  sub_82E81A58(ctx, base);
  ctx.r4.u64 = ctx.r3.u64;
  ctx.r3.u64 = sp + 160;
  sub_82E89640(ctx, base);
  ctx.r3.u64 = sp + 80;
  sub_82438E68(ctx, base);
  ctx.r3.u64 = sp + 84;
  sub_82438E68(ctx, base);

  ctx.r3.u64 = sp + 160;
  sub_82E7DD28(ctx, base);
  uint32_t rows = ctx.r3.u32 & 0xFFFF;
  auto value = [&](uint32_t column) {
    ctx.r3.u64 = sp + 88;
    ctx.r4.u64 = Ld(base, kLicenseMapTable + column);
    sub_82E81A20(ctx, base);
    return int32_t(Ld(base, ctx.r3.u32));
  };
  std::vector<LicenseRow> result;
  for (uint32_t i = 0; i < rows; ++i) {
    ctx.r3.u64 = sp + 88;
    ctx.r4.u64 = sp + 160;
    ctx.r5.u64 = i;
    sub_8260E950(ctx, base);
    result.push_back({value(kLicenseLicenseId), value(kLicenseVenueId), value(kLicenseGameModeId)});
    ctx.r3.u64 = sp + 88;
    sub_82E7DBD8(ctx, base);
  }
  ctx.r3.u64 = sp + 160;
  sub_82E895D8(ctx, base);

  ctx.r1.u64 = saved_sp;
  return result;
}

// Applies every license the way the game does for one EA has confirmed (sub_82D6BD70: marks its
// dlc_license_map rows Unlocked and unlocks the boxer, venue or gear each row names). Licenses
// for the Legends venues or Bare Knuckles are skipped without the Legends Pack (their files are
// in it).
void UnlockAllLicenses(PPCContext& ctx, uint8_t* base) {
  auto rows = AllLicenses(ctx, base);
  std::unordered_set<int32_t> skip, done;
  if (!LegendsPackInstalled()) {
    for (const auto& r : rows) {
      bool dlc_venue = r.venue == int32_t(kDlcVenues[0]) || r.venue == int32_t(kDlcVenues[1]);
      if (dlc_venue || r.game_mode == int32_t(kBareKnucklesGameMode)) skip.insert(r.license);
    }
  }
  for (const auto& r : rows) {
    if (r.license <= 0 || skip.count(r.license) || !done.insert(r.license).second) continue;
    ctx.r3.u64 = uint32_t(r.license);
    sub_82D6BD70(ctx, base);
  }
  REXLOG_INFO("[FNC-DLC] applied {} licenses ({} rows, {} skipped without the Legends Pack)", done.size(),
              rows.size(), skip.size());
}

// Boxer record fields (columns of the boxer table).
constexpr uint32_t kFieldExperiencePoints = 199;
constexpr uint32_t kFieldExperiencePointsPurchased = 204;
// Record vtable: +28 get(field), +40 set(field, value), +68 save.
constexpr uint32_t kRecGet = 28, kRecSet = 40, kRecSave = 68;
constexpr uint32_t kCachedRecordHolder = 0x82FE7FA4;  // holder; record at +12 (sub_82B327C8)
constexpr uint32_t kConsumableTypeXp = 1;
constexpr uint32_t kXpPackStock = 99;

// Looks up the consumable; returns its XP amount, or 0 if it isn't an XP pack.
uint32_t XpPackAmount(PPCContext& ctx, uint8_t* base, uint32_t consumable_id) {
  constexpr uint32_t kSize = 224;
  uint32_t saved_sp = ctx.r1.u32;
  uint32_t sp = saved_sp - kSize;
  *reinterpret_cast<uint32_t*>(base + sp) = __builtin_bswap32(saved_sp);
  ctx.r1.u64 = sp;
  uint32_t row_obj = sp + 80;

  ctx.r3.u64 = row_obj;
  sub_82D963E0(ctx, base);
  ctx.r3.u64 = consumable_id;
  ctx.r4.u64 = row_obj;
  sub_82D3BB90(ctx, base);
  uint32_t row = Ld(base, row_obj + 36);
  uint32_t type = row ? Ld(base, row + 4) : 0;
  uint32_t amount = row ? Ld(base, row + 8) : 0;
  ctx.r3.u64 = row_obj;
  sub_82D7BC68(ctx, base);

  ctx.r1.u64 = saved_sp;
  return type == kConsumableTypeXp ? amount : 0;
}

void AddXp(PPCContext& ctx, uint8_t* base, uint32_t record, uint32_t amount, uint32_t old_purchased) {
  uint32_t xp = VCall(ctx, base, record, kRecGet, kFieldExperiencePoints);
  VCall(ctx, base, record, kRecSet, kFieldExperiencePoints, xp + amount);
  VCall(ctx, base, record, kRecSet, kFieldExperiencePointsPurchased, old_purchased + amount);
  VCall(ctx, base, record, kRecSave);
}

// Adds an XP pack to a boxer; returns false if the consumable isn't an XP pack.
bool ApplyXpPack(PPCContext& ctx, uint8_t* base, uint32_t boxer_id, uint32_t consumable_id) {
  uint32_t amount = XpPackAmount(ctx, base, consumable_id);
  if (!amount) return false;

  constexpr uint32_t kSize = 112;
  uint32_t saved_sp = ctx.r1.u32;
  uint32_t sp = saved_sp - kSize;
  *reinterpret_cast<uint32_t*>(base + sp) = __builtin_bswap32(saved_sp);
  ctx.r1.u64 = sp;

  ctx.r3.u64 = boxer_id;
  sub_82DA2080(ctx, base);
  uint32_t record = ctx.r3.u32;
  *reinterpret_cast<uint32_t*>(base + sp + 80) = __builtin_bswap32(record);
  uint32_t purchased = VCall(ctx, base, record, kRecGet, kFieldExperiencePointsPurchased);
  uint32_t xp_before = VCall(ctx, base, record, kRecGet, kFieldExperiencePoints);
  AddXp(ctx, base, record, amount, purchased);
  ctx.r3.u64 = sp + 80;
  sub_82D6AE20(ctx, base);

  // The game also updates its in-memory copy of the boxer being edited (if it is this one).
  uint32_t holder = Ld(base, kCachedRecordHolder);
  uint32_t cached = holder ? Ld(base, holder + 12) : 0;
  if (cached && VCall(ctx, base, cached, kRecGet, kFieldExperiencePointsPurchased) == purchased &&
      VCall(ctx, base, cached, kRecGet, kFieldExperiencePoints) == xp_before) {
    AddXp(ctx, base, cached, amount, purchased);
  }

  // Tell the boosts screen (it waits for XP_PACK_CONSUMED): result 0 = success, "XP applied".
  sub_82DB6D50(ctx, base);
  ctx.r4.u64 = 1;
  ctx.r5.u64 = 0;
  sub_82DAC6A0(ctx, base);

  ctx.r1.u64 = saved_sp;
  REXLOG_INFO("[FNC-DLC] XP pack {} used on boxer {}: +{} XP ({} -> {})", consumable_id, boxer_id, amount,
              xp_before, xp_before + amount);
  return true;
}

// Reset skill points (v0.1.26). The game has no way to take back XP spent on a Legacy boxer's 17
// skills. The Skills screen (offensivedefensive.big, patched at launch by
// build-offline-xp-overlay.py) offers it on Y and asks here through GetGrowthSkillLevelInfo
// (boxer, skill, level) with two skill ids the game does not have:
//   9000: COST = the XP a reset would give back (0 = nothing to reset);
//   9001: resets, COST = the XP given back.
// A new career starts with the starting levels of the boxer's archetype (sub_82E01310;
// not sub_82E01418, which is for online boxers and differs in a few skills), and every
// level above that was bought at the price sub_82E03310 returns, so the reset puts the skills back
// to those levels and returns the sum of these prices. Athleticism, boosts, record and career stay.
constexpr uint32_t kResetQuery = 9000, kResetCommit = 9001;
constexpr uint32_t kSkills = 17, kMaxSkillLevel = 20;
constexpr uint32_t kFieldArchetype = 109;
constexpr uint32_t kRecHasGrowth = 12, kRecGetLevels = 148, kRecSetLevels = 152;
constexpr uint32_t kCostName = 0x822024C8;  // "COST"

// Gym skill point limit. The game has one total for every boxer, 220 (table XpMaxSlots). Only sub_82E01590
// (the total) and sub_82E033A0 (what is left of it) read it, and the Skills screen refuses to buy above it.
// A gym leader can set a lower one (GYM > SKILL POINT LIMIT). It counts for online boxers only
// (game mode 2), never in Legacy Mode.
uint32_t GameMode(PPCContext& ctx, uint8_t* base) {  // 0: skills are free, 1 Legacy Mode, 2 online
  sub_82D00F88(ctx, base);
  const uint32_t state = Ld(base, ctx.r3.u32 + 16);
  return state ? Ld(base, state + 8) : 0;
}

int GymLimitForEditing(PPCContext& ctx, uint8_t* base) {  // changes ctx.r3
  return GameMode(ctx, base) == 2 ? RuntimeValue("VenomOnline_GymSkillLimit") : 0;
}

// EXTRAS > LEGACY SKILL LEVEL CAP. 17 skills x 20 levels = 340 exist. Legacy Mode only (game mode 1).
// The two functions that read the total were found by FNC Reborn TU2 (fork of FNC Reborn by Whompay, Apache-2.0).
constexpr int kGameSkillCap = 220;
int LegacySkillCap(PPCContext& ctx, uint8_t* base) {  // 0 = the game's own; changes ctx.r3
  static constexpr int kCaps[] = {kGameSkillCap, 260, 300, 320, 340};
  const int cap = kCaps[ExtraValue(351)];
  return cap > kGameSkillCap && GameMode(ctx, base) == 1 ? cap : 0;
}

// Scales skill levels down to a total of `limit`, in proportion, so the boxer keeps its style. Whole numbers
// only: both players' games must get the same result.
constexpr size_t kSkillCount = 17;
bool ScaleSkills(std::array<uint32_t, kSkillCount>& level, uint32_t limit) {
  uint32_t sum = 0;
  for (uint32_t v : level) {
    if (v > 20) return false;
    sum += v;
  }
  if (sum <= limit) return false;
  std::array<uint32_t, kSkillCount> rest;
  uint32_t left = limit;
  for (size_t i = 0; i < kSkillCount; ++i) {
    rest[i] = level[i] * limit % sum;
    level[i] = level[i] * limit / sum;
    left -= level[i];
  }
  for (; left; --left) {  // the points lost by rounding go to the largest remainders, first skill first
    const size_t i = std::max_element(rest.begin(), rest.end()) - rest.begin();
    ++level[i];
    rest[i] = 0;
  }
  return true;
}

uint32_t ResetSkillPoints(PPCContext& ctx, uint8_t* base, uint32_t boxer_id, bool commit) {
  constexpr uint32_t kSize = 320;
  const uint32_t saved_sp = ctx.r1.u32;
  const uint32_t sp = saved_sp - kSize;
  const uint32_t current = sp + 96, growth = sp + 176, start = growth + 48;  // growth: 116 bytes
  auto st = [&](uint32_t a, uint32_t v) {
    *reinterpret_cast<volatile uint32_t*>(base + a) = __builtin_bswap32(v);
  };
  st(sp, saved_sp);
  ctx.r1.u64 = sp;

  // The same record the game buys skills on (sub_82DDF228).
  ctx.r3.u64 = 0;
  ctx.r4.u64 = boxer_id;
  sub_82DB6CF8(ctx, base);
  const uint32_t record = ctx.r3.u32;
  st(sp + 80, record);
  uint64_t refund = 0;
  uint32_t mode = 0, archetype = 0;
  if (record && (VCall(ctx, base, record, kRecHasGrowth) & 0xFF)) {
    sub_82D00F88(ctx, base);
    const uint32_t services = ctx.r3.u32;
    const uint32_t state = Ld(base, services + 16);
    mode = state ? Ld(base, state + 8) : 0;  // 0: skills are free (sub_82D663A0)
    sub_82A14CE0(ctx, base);
    const uint32_t tables = ctx.r3.u32;
    archetype = VCall(ctx, base, record, kRecGet, kFieldArchetype);
    VCall(ctx, base, record, kRecGetLevels, current, kSkills);
    if (mode == 2) {  // online boxers have their own starting levels
      ctx.r3.u64 = tables;
      ctx.r4.u64 = archetype;
      ctx.r5.u64 = start;
      sub_82E01418(ctx, base);
    } else {
      ctx.r3.u64 = tables;
      ctx.r4.u64 = growth;
      ctx.r5.u64 = 1;
      st(growth, archetype);
      sub_82E01310(ctx, base);
    }

    // Online, a reset is offered only in a gym with a skill point limit, to spend the points again below it.
    bool valid = mode != 0 && (mode != 2 || RuntimeValue("VenomOnline_GymSkillLimit") > 0);
    for (uint32_t skill = 0; valid && skill < kSkills; ++skill) {
      const uint32_t from = Ld(base, start + skill * 4), to = Ld(base, current + skill * 4);
      if (from > kMaxSkillLevel || to > kMaxSkillLevel) valid = false;
      for (uint32_t level = from + 1; valid && level <= to; ++level) {
        ctx.r3.u64 = tables;
        ctx.r4.u64 = archetype;
        ctx.r5.u64 = skill;
        ctx.r6.u64 = level;
        sub_82E03310(ctx, base);
        if (ctx.r3.s32 < 0) valid = false;
        else refund += ctx.r3.u32;
      }
      if (to < from) st(start + skill * 4, to);  // never raise a skill
    }
    if (!valid || refund > 0x3FFFFFFF) refund = 0;

    if (commit && refund) {
      const uint32_t xp = VCall(ctx, base, record, kRecGet, kFieldExperiencePoints);
      VCall(ctx, base, record, kRecSetLevels, start, kSkills);
      VCall(ctx, base, record, kRecSet, kFieldExperiencePoints, xp + uint32_t(refund));
      if (mode == 2) {  // as the game does after buying skills (sub_82DDF228)
        ctx.r3.u64 = VCall(ctx, base, record, kRecGet, 5);
        sub_82D057C0(ctx, base);
        const uint32_t weight_class = ctx.r3.u32;
        sub_82D00F88(ctx, base);
        ctx.r3.u64 = Ld(base, ctx.r3.u32 + 84);
        ctx.r4.u64 = weight_class;
        ctx.r5.u64 = xp + uint32_t(refund);
        sub_82D0C388(ctx, base);
      }
      VCall(ctx, base, record, kRecSave);
      REXLOG_INFO("VENOM_SKILL_RESET boxer {} archetype {} mode {}: +{} XP ({} -> {})", boxer_id, archetype,
                  mode, refund, xp, VCall(ctx, base, record, kRecGet, kFieldExperiencePoints));
    }
  }
  static uint64_t logged = ~0ull;
  if (!commit && logged != ((uint64_t(boxer_id) << 32) | refund)) {
    logged = (uint64_t(boxer_id) << 32) | refund;
    REXLOG_INFO("VENOM_SKILL_RESET_QUERY boxer {} archetype {} mode {}: {} XP spent", boxer_id, archetype, mode,
                refund);
  }
  ctx.r3.u64 = sp + 80;
  sub_82D6AE20(ctx, base);
  ctx.r1.u64 = saved_sp;
  return uint32_t(refund);
}

// --- Live stat block (EXTRAS > LIVE STAT BLOCK) ---
// Adapted from FNC Reborn TU2 (fnc_stat_editor.cpp, a fork of FNC Reborn by Whompay, Apache-2.0; see NOTICE).
// The game copies a boxer's database row into a short-lived record for every read, so a memory editor such
// as Cheat Engine finds only stale copies. fnc_stats is one fixed, exported block (little-endian int32). When
// the game loads the record of your Legacy boxer, numbers changed in the block are written to the record and
// saved, then the block is refreshed. Off by default, and never while Online is on.
constexpr uint32_t kStatFields[] = {
    127, 128, 129, 130, 131, 132,  // strength, speed, endurance, conditioning, toughness, reflex
    133, 134, 199, 235,            // cuts, swelling, XP, money
    110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126};  // the 17 skills
constexpr uint32_t kStatCount = sizeof(kStatFields) / sizeof(kStatFields[0]);
int32_t ClampStat(uint32_t field, int32_t v) {
  if (field >= 110 && field <= 126) return std::clamp(v, 0, 20);
  if (field >= 127 && field <= 134) return std::clamp(v, 0, 100);
  return std::max(v, 0);
}
std::atomic<uint32_t> g_stat_boxer{0};  // the boxer the Legacy screens ask about

}  // namespace

// +0x00 "FNCSTATS", +0x08 version, +0x0C boxer id (0 = none yet), +0x10 refreshes, +0x14 edits applied,
// +0x18 reserved, +0x20 values[27] in kStatFields order. Same layout as FNC Reborn TU2.
struct FncStatBlock {
  char magic[8];
  int32_t version, boxer_id, refreshes, edits_applied, reserved[2], values[kStatCount];
};
extern "C" __declspec(dllexport) volatile FncStatBlock fnc_stats = {
    {'F', 'N', 'C', 'S', 'T', 'A', 'T', 'S'}, 1, 0, 0, 0, {0, 0}, {}};

// After the game's boxer lookup sub_82DA2080 (hooked in fnc_hooks.cpp); ctx.r3 = the record.
extern "C" void fnc_stat_block_sync(PPCContext& ctx, uint8_t* base, uint32_t boxer_id) {
  const uint32_t record = ctx.r3.u32;
  if (!record || !boxer_id || boxer_id != g_stat_boxer.load() || !ExtraValue(355) || OnlineActive()) return;
  static std::mutex mutex;
  static int32_t shadow[kStatCount];  // the numbers last written to the block here
  thread_local bool busy = false;     // the record functions can look a boxer up themselves
  if (busy) return;
  std::unique_lock lock(mutex, std::try_to_lock);
  if (!lock.owns_lock()) return;
  busy = true;
  const PPCContext saved = ctx;
  // Room for a stack frame of our own, as the other callers here do.
  const uint32_t sp = saved.r1.u32 - 112;
  *reinterpret_cast<volatile uint32_t*>(base + sp) = __builtin_bswap32(saved.r1.u32);
  ctx.r1.u64 = sp;
  int applied = 0;
  if (uint32_t(fnc_stats.boxer_id) == boxer_id) {
    for (uint32_t i = 0; i < kStatCount; ++i) {
      const int32_t want = fnc_stats.values[i];
      if (want == shadow[i]) continue;
      const int32_t v = ClampStat(kStatFields[i], want);
      VCall(ctx, base, record, kRecSet, kStatFields[i], uint32_t(v));
      REXLOG_INFO("VENOM_STAT_BLOCK boxer {} field {}: {} -> {}", boxer_id, kStatFields[i], shadow[i], v);
      ++applied;
    }
    if (applied) {
      VCall(ctx, base, record, kRecSave);
      fnc_stats.edits_applied = fnc_stats.edits_applied + applied;
    }
  }
  for (uint32_t i = 0; i < kStatCount; ++i)
    fnc_stats.values[i] = shadow[i] = int32_t(VCall(ctx, base, record, kRecGet, kStatFields[i]));
  if (uint32_t(fnc_stats.boxer_id) != boxer_id) REXLOG_INFO("VENOM_STAT_BLOCK shows boxer {}", boxer_id);
  fnc_stats.boxer_id = int32_t(boxer_id);
  fnc_stats.refreshes = fnc_stats.refreshes + 1;
  ctx = saved;
  busy = false;
}

// GetBoxerInfoForSkillGrowth(this, boxer id, out): the Legacy Calendar, Skills and Athleticism screens.
extern "C" void __imp__sub_82DC7B08(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82DC7B08(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t boxer_id = ctx.r4.u32;
  if (boxer_id && boxer_id != 98 && boxer_id != 99) g_stat_boxer.store(boxer_id);  // 98, 99: aliases
  __imp__sub_82DC7B08(ctx, base);
}

extern "C" bool fnc_extra_is(int id) { return ExtraIndex(id) >= 0; }
extern "C" int fnc_extra_get(int id) { return ExtraValue(id); }
extern "C" void fnc_extra_set(int id, int value) {
  const int i = ExtraIndex(id);
  if (i >= 0 && LoadExtras()) g_extra[size_t(i)].store(std::clamp(value, 0, kExtras[i].max));
}
extern "C" bool fnc_extra_changed(int id) {  // since the game started
  const int i = ExtraIndex(id);
  return i >= 0 && LoadExtras() && g_extra[size_t(i)].load() != g_extra_start[size_t(i)];
}
std::string fnc_extra_lines() {  // for venom-settings
  std::string text;
  for (const auto& e : kExtras)
    text += std::string("venom_extra_") + e.name + "=" + std::to_string(ExtraValue(e.id)) + "\n";
  return text;
}

extern "C" bool fnc_legacy_bareknuckle_get() { return LegacyBareknuckle(); }
extern "C" void fnc_legacy_bareknuckle_set(bool on) { g_legacy_bareknuckle.store(on); }

extern "C" void sub_82D3BCD8(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t mode = Ld(base, ctx.r3.u32 + 16);
  const uint32_t setup = Ld(base, 0x82FE1E30);
  if (mode && setup && Ld(base, mode + 8) == 1) {
    // Written both ways, so switching the option off gives the next fight its gloves back.
    const bool bare = Ld(base, setup + 52) == 0 && LegacyBareknuckle() && LegendsPackInstalled();
    base[setup + 444] = bare;
    REXLOG_INFO("VENOM_LEGACY_BAREKNUCKLE bout_kind={} option={} bare={}", Ld(base, setup + 52),
                LegacyBareknuckle(), bare);
  }
  __imp__sub_82D3BCD8(ctx, base);
}

// Created boxers as Legacy Mode opponents: keeps every imported boxer's face files apart.
//
// The boxer manager (*0x82FE7FA4) has 20 face slots for career boxers: a list of boxer ids (pointer at
// +0x22B9C, -1 = free) and the slots themselves (+0x22BFC, 0x580 bytes each, the boxer id at +4). The id in the
// slot names the slot's files ("cboxer%d_face.fg" and four more).
//
// Importing a created boxer (sub_82D24A98) gives it the first free career id and a slot, then swaps that id with
// the id of the ranked boxer it replaces (sub_82D6AF30). The swap updates the list but not the id in the slot,
// so the next import gets the same first free id, and its files overwrite the previous boxer's.
//
// Nothing counts the slots either: a 21st boxer is written behind the list and over the manager.
namespace venom_cab {

constexpr uint32_t kSlots = 20, kSlotSize = 0x580, kSlotIds = 0x22B9C, kSlotData = 0x22BFC;
constexpr uint32_t kFree = 0xFFFFFFFF, kTempId = 8999;  // career ids are 7500 to 8749
constexpr uint32_t kClasses = 8;

inline uint32_t Rd(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}
inline void Wr(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + a, &v, 4);
}

// Gives every used slot whose id is out of date its new id, through rename(slot address, id), which moves the
// files. A slot whose new id is still another slot's old one goes through kTempId, so no file is overwritten.
template <class Rename>
int SyncSlots(uint8_t* base, uint32_t manager, Rename rename) {
  const uint32_t ids = Rd(base, manager + kSlotIds);
  uint32_t todo[kSlots];
  int count = 0;
  for (uint32_t i = 0; i < kSlots; ++i) {
    const uint32_t id = Rd(base, ids + i * 4), slot = manager + kSlotData + i * kSlotSize;
    if (id != kFree && Rd(base, slot + 4) != id) todo[count++] = i;
  }
  if (count > 1)
    for (int n = 0; n < count; ++n) rename(manager + kSlotData + todo[n] * kSlotSize, kTempId + n);
  for (int n = 0; n < count; ++n)
    rename(manager + kSlotData + todo[n] * kSlotSize, Rd(base, ids + todo[n] * 4));
  return count;
}

// lists: the wanted ranking of each weight class (begin, end, capacity, allocator). Created boxers that do not
// fit in the free slots give their place to a ranked boxer of that class who is not in the list.
inline int LimitImports(uint8_t* base, uint32_t manager, uint32_t roster, uint32_t lists) {
  const uint32_t ids = Rd(base, manager + kSlotIds);
  uint32_t free_slots = 0;
  for (uint32_t i = 0; i < kSlots; ++i) free_slots += Rd(base, ids + i * 4) == kFree;
  int replaced = 0;
  for (uint32_t c = 0; c < kClasses; ++c) {
    const uint32_t begin = Rd(base, lists + c * 16), end = Rd(base, lists + c * 16 + 4);
    const uint32_t ranking = Rd(base, roster + (c + 28) * 4);
    for (uint32_t p = begin; p < end; p += 4) {
      const uint32_t id = Rd(base, p);
      if (id < 200 || id > 299) continue;
      if (free_slots) {
        --free_slots;
        continue;
      }
      // The ranking is two lists of boxers (champions, then the rest); the boxer id is at +4.
      bool done = false;
      for (uint32_t part = 0; ranking && !done && part < 2; ++part) {
        uint32_t q = Rd(base, ranking + (part ? 8 : 0xEC));
        const uint32_t q_end = Rd(base, ranking + (part ? 12 : 0xF0));
        for (; !done && q < q_end; q += 4) {
          const uint32_t other = Rd(base, Rd(base, q) + 4);
          bool listed = false;
          for (uint32_t k = begin; !listed && k < end; k += 4) listed = Rd(base, k) == other;
          if (!listed) {
            Wr(base, p, other);
            ++replaced;
            done = true;
          }
        }
      }
    }
  }
  return replaced;
}

}  // namespace venom_cab

// Swaps the ids of two career boxers (manager, record, record).
extern "C" void sub_82D6AF30(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t manager = ctx.r3.u32;
  __imp__sub_82D6AF30(ctx, base);
  const uint64_t r1 = ctx.r1.u64, lr = ctx.lr;
  const uint32_t sp = uint32_t(r1) - 112;
  venom_cab::Wr(base, sp, uint32_t(r1));
  ctx.r1.u64 = sp;
  venom_cab::SyncSlots(base, manager, [&](uint32_t slot, uint32_t id) {
    REXLOG_INFO("VENOM_LEGACY_IMPORT face slot {:08X}: boxer {} -> {}", slot, Ld(base, slot + 4), id);
    ctx.r3.u64 = slot;
    ctx.r4.u64 = id;
    sub_82D86D28(ctx, base);
  });
  ctx.r1.u64 = r1;
  ctx.lr = lr;
}

// Takes the wanted rankings of a new career (Legacy Mode object, 8 lists of boxer ids).
extern "C" void sub_82D311A8(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t manager = Ld(base, 0x82FE7FA4), roster = Ld(base, ctx.r3.u32 + 364);
  if (manager && roster) {
    const int left_out = venom_cab::LimitImports(base, manager, roster, ctx.r4.u32);
    if (left_out) REXLOG_WARN("VENOM_LEGACY_IMPORT {} created boxers left out: no free face slot", left_out);
  }
  __imp__sub_82D311A8(ctx, base);
}

// GetGrowthSkillLevelInfo(this, boxer_id, skill, level, result).
extern "C" void sub_82DE6400(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t boxer_id = ctx.r4.u32, skill = ctx.r5.u32, result = ctx.r7.u32;
  if (skill != kResetQuery && skill != kResetCommit) return __imp__sub_82DE6400(ctx, base);
  const uint64_t lr = ctx.lr;
  const uint32_t refund = ResetSkillPoints(ctx, base, boxer_id, skill == kResetCommit);
  VCall(ctx, base, result, 8, kCostName, refund);
  ctx.lr = lr;
}

// The most skill points a boxer may use (this).
extern "C" void sub_82E01590(PPCContext& __restrict ctx, uint8_t* base) {
  const uint64_t tables = ctx.r3.u64, lr = ctx.lr;
  const int limit = GymLimitForEditing(ctx, base), cap = LegacySkillCap(ctx, base);
  ctx.r3.u64 = tables;
  ctx.lr = lr;
  __imp__sub_82E01590(ctx, base);
  if (limit > 0 && ctx.r3.s32 > limit) ctx.r3.u64 = uint32_t(limit);
  if (cap > ctx.r3.s32) ctx.r3.u64 = uint32_t(cap);
}

// The skill points a boxer has left (this, its 17 levels).
extern "C" void sub_82E033A0(PPCContext& __restrict ctx, uint8_t* base) {
  const uint64_t tables = ctx.r3.u64, levels = ctx.r4.u64, lr = ctx.lr;
  const int limit = GymLimitForEditing(ctx, base), cap = LegacySkillCap(ctx, base);
  int used = 0;
  for (uint32_t i = 0; (limit > 0 || cap > 0) && i < kSkills; ++i) used += int(Ld(base, uint32_t(levels) + i * 4));
  ctx.r3.u64 = tables;
  ctx.r4.u64 = levels;
  ctx.lr = lr;
  __imp__sub_82E033A0(ctx, base);
  if (limit > 0) ctx.r3.u64 = uint32_t(std::clamp(limit - used, 0, std::max(0, ctx.r3.s32)));
  else if (cap > 0) ctx.r3.u64 = uint32_t(std::max(cap - used, 0));
}

// Makes a boxer's fight data (this, corner, boxer id, ...). In an online fight both corners are copies made for
// that fight (ids 500 and 501), on both players' machines. In a gym with a limit, a boxer above it is scaled down
// here, so the saved boxer is never changed and both machines fight with the same numbers.
extern "C" void sub_82DA2EE8(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t boxer_id = ctx.r5.u32;
  const uint32_t net = Ld(base, 0x82FE9BD0), session = net ? Ld(base, net + 4) : 0;
  const int limit = boxer_id >= 500 && boxer_id <= 501 && session && base[session + 6]
                        ? RuntimeValue("VenomOnline_FightSkillLimit") : 0;
  if (limit > 0) {
    const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, r5 = ctx.r5.u64, r6 = ctx.r6.u64, r1 = ctx.r1.u64, lr = ctx.lr;
    const uint32_t sp = uint32_t(r1) - 112;
    *reinterpret_cast<volatile uint32_t*>(base + sp) = __builtin_bswap32(uint32_t(r1));
    ctx.r1.u64 = sp;
    ctx.r3.u64 = boxer_id;
    sub_82DA2080(ctx, base);
    const uint32_t record = ctx.r3.u32;
    *reinterpret_cast<volatile uint32_t*>(base + sp + 80) = __builtin_bswap32(record);
    if (record) {
      std::array<uint32_t, kSkillCount> level;
      uint32_t before = 0, after = 0;
      for (uint32_t i = 0; i < kSkills; ++i) before += level[i] = VCall(ctx, base, record, kRecGet, 110 + i);
      const bool scaled = ScaleSkills(level, uint32_t(limit));
      for (uint32_t i = 0; i < kSkills; ++i) {
        if (scaled) VCall(ctx, base, record, kRecSet, 110 + i, level[i]);
        after += VCall(ctx, base, record, kRecGet, 110 + i);
      }
      REXLOG_INFO("VENOM_GYM_SKILL_LIMIT fight corner {} limit {}: {} -> {} points", uint32_t(r4), limit, before, after);
    }
    ctx.r3.u64 = sp + 80;
    sub_82D6AE20(ctx, base);
    ctx.r1.u64 = r1;
    ctx.r3.u64 = r3;
    ctx.r4.u64 = r4;
    ctx.r5.u64 = r5;
    ctx.r6.u64 = r6;
    ctx.lr = lr;
  }
  __imp__sub_82DA2EE8(ctx, base);
}

// Applies the licenses EA's servers confirmed (none, offline); then every license.
extern "C" void sub_82D405B0(PPCContext& __restrict ctx, uint8_t* base) {
  __imp__sub_82D405B0(ctx, base);
  if (Enabled()) {
    uint64_t r3 = ctx.r3.u64;
    UnlockAllLicenses(ctx, base);
    ctx.r3.u64 = r3;
  }
}

extern "C" void sub_82D669D0(PPCContext& __restrict ctx, uint8_t* base) {
  uint32_t boost_id = ctx.r3.u32;
  __imp__sub_82D669D0(ctx, base);
  if ((ctx.r3.u32 & 0xFF) == 0 && Enabled() && BoostHasLicenseRow(ctx, base, boost_id)) {
    LogOnce("boost", boost_id);
    ctx.r3.u64 = 1;
  }
}

// Consumable inventory (only used by the Legacy Mode consumables list): every pack in stock.
extern "C" void sub_82D2D3B0(PPCContext& __restrict ctx, uint8_t* base) {
  if (!Enabled()) return __imp__sub_82D2D3B0(ctx, base);
  ctx.r3.u64 = 1;
}
extern "C" void sub_82D01F60(PPCContext& __restrict ctx, uint8_t* base) {
  if (!Enabled()) return __imp__sub_82D01F60(ctx, base);
  ctx.r3.u64 = kXpPackStock;
}

// ApplyConsumable(this, boxer_id, consumable_id).
extern "C" void sub_82DABA70(PPCContext& __restrict ctx, uint8_t* base) {
  uint32_t boxer_id = ctx.r4.u32, consumable_id = ctx.r5.u32;
  if (Enabled() && ApplyXpPack(ctx, base, boxer_id, consumable_id)) {
    ctx.r3.u64 = 1;
    return;
  }
  __imp__sub_82DABA70(ctx, base);
}

extern "C" void sub_82D0F410(PPCContext& __restrict ctx, uint8_t* base) {
  uint32_t field = ctx.r3.u32, boxer_id = ctx.r4.u32;
  __imp__sub_82D0F410(ctx, base);
  if (field == kFieldLocked && ctx.r3.u32 == 1 && Enabled()) {
    LogOnce("boxer", boxer_id);
    ctx.r3.u64 = 0;
  }
}

extern "C" void sub_82DA0C38(PPCContext& __restrict ctx, uint8_t* base) {
  uint32_t boxer_id = ctx.r3.u32;
  __imp__sub_82DA0C38(ctx, base);
  if ((ctx.r3.u32 & 0xFF) == 0 && Enabled()) {
    LogOnce("boxer", boxer_id);
    ctx.r3.u64 = 1;
  }
}

extern "C" void sub_82D98E08(PPCContext& __restrict ctx, uint8_t* base) {
  uint32_t venue_id = ctx.r3.u32;
  __imp__sub_82D98E08(ctx, base);
  if ((ctx.r3.u32 & 0xFF) != 0 || !Enabled()) return;
  for (uint32_t v : kDlcVenues) {
    if (venue_id == v && LegendsPackInstalled()) {
      LogOnce("venue", venue_id);
      ctx.r3.u64 = 1;
    }
  }
}

extern "C" void sub_82D66AB0(PPCContext& __restrict ctx, uint8_t* base) {
  uint32_t mode = ctx.r3.u32;
  __imp__sub_82D66AB0(ctx, base);
  uint32_t result = ctx.r3.u32;
  if (mode == kBareKnucklesGameMode) LogProbeOnce("game-mode", mode, result);
  if ((ctx.r3.u32 & 0xFF) == 0 && mode == kBareKnucklesGameMode && Enabled() &&
      LegendsPackInstalled()) {
    LogOnce("game mode", mode);
    ctx.r3.u64 = 1;
  }
}

extern "C" void sub_82DAC548(PPCContext& __restrict ctx, uint8_t* base) {
  uint32_t feature = ctx.r4.u32;
  __imp__sub_82DAC548(ctx, base);
  uint32_t result = ctx.r3.u32;
  if (feature == kBareKnucklesFeature) LogProbeOnce("feature", feature, result);
  if ((ctx.r3.u32 & 0xFF) == 0 && feature == kBareKnucklesFeature && Enabled() &&
      LegendsPackInstalled()) {
    LogOnce("feature", feature);
    ctx.r3.u64 = 1;
  }
}

// Unspent online XP (gyms, World Championship). EA's servers kept a record of it (32 numbers, sent with
// Util.boxerDataSave); after every save the game copies the record over the XP of the saved boxers. Venom has no
// such server: the save is refused, the game clears its record and the boxers' XP became 0. Field 16 is the
// record's state, below 0 while it was never loaded. Then the XP saved with the boxers on this PC stays.
extern "C" void __imp__sub_82D0BB38(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82D0BB38(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t record = ctx.r3.u32;
  if (int32_t(Ld(base, record + 16)) >= 0) return __imp__sub_82D0BB38(ctx, base);
  *reinterpret_cast<volatile uint8_t*>(base + record + 10) = 1;  // "copied", as the game sets it
  REXLOG_INFO("VENOM_ONLINE_XP server record not loaded: the boxers keep their saved XP");
}
