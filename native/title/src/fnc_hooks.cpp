// Game-specific function overrides for Fight Night Champion (default.xex v0.0.0.3 + title update 2 (v0.0.2.3),
// media 2DC50868). Addresses are only valid for that executable.
//
// Recompiled functions are weak symbols; defining one here replaces it, and
// __imp__<name> is always the original.

#include <atomic>
#include <cmath>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <optional>
#include <string>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/logging/api.h>
#include <rex/ppc.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/vfs.h>
#include <rex/runtime.h>

REXCVAR_DEFINE_DOUBLE(fnc_frame_rate, 60.0, "Game",
                      "Frame rate cap. The retail game runs at 30. Set 30 to restore it.");

// ---------------------------------------------------------------------------
// 60 FPS.
// sub_827C9378 builds one of the game's fixed-rate frame timers; f1 = rate in Hz,
// which a helper turns into a tick period (timebase / rate). The game makes
// exactly two, each once:
//   sub_822A9540 -> 30 Hz (constant 0x82008574), returns to 0x822A9564  <- changed
//   sub_822AA530 -> 60 Hz, returns to 0x822AA558  <- untouched
// The community "Unlock FPS" patch for TU2 (illusion, xenia-canary/game-patches)
// raises the same 30.0 constant (it sits at 0x82008574 in TU2).
// ---------------------------------------------------------------------------
// Debug menu (community "Debug Menu" patch for TU2, Adrian, xenia-canary/game-patches): the
// UI's native method "IsFinal" at 0x82218884 is renamed "IsDebug", which turns on the
// developer menu (hold left on the left stick and click it). Applied once at startup, from
// the frame timer hook below.
REXCVAR_DEFINE_BOOL(fnc_debug_menu, false, "Game",
                    "Enable the game's developer menu (hold left on the left stick and click it)");

extern "C" void __imp__sub_827C9378(PPCContext& __restrict ctx, uint8_t* base);
// Settings > EXTRAS and the camera adjustments (fnc_dlc_unlock.cpp): row id -> choice index.
extern "C" bool fnc_extra_is(int id);
extern "C" int fnc_extra_get(int id);
extern "C" void fnc_extra_set(int id, int value);
extern "C" bool fnc_extra_changed(int id);
std::string fnc_extra_lines();
extern "C" void fnc_stat_block_sync(PPCContext& ctx, uint8_t* base, uint32_t boxer_id);

// ===========================================================================
// Venom Online M1 (title side). The runtime's virtual Live layer is reached through two exported C
// functions resolved with GetProcAddress, so this title links against any runtime: with an older
// runtime, or with the Online switch off, both report "not active / no override" and every hook
// below behaves exactly as before.
//   VenomOnline_IsActive()                        1 only when started with venom_online=true
//   VenomOnline_LockdownOverride(name, buf, len)  fight-lockdown value while a session is active
// ===========================================================================
namespace venom_online_title {
using IsActiveFn = int (*)();
using OverrideFn = int (*)(const char*, char*, int);

inline HMODULE RuntimeModule() {
  HMODULE m = GetModuleHandleW(L"rexruntimerd.dll");
  return m ? m : GetModuleHandleW(L"rexruntime.dll");
}

inline bool Active() {
  static const int active = [] {
    HMODULE m = RuntimeModule();
    auto fn = m ? reinterpret_cast<IsActiveFn>(GetProcAddress(m, "VenomOnline_IsActive")) : nullptr;
    return fn ? fn() : 0;
  }();
  return active != 0;
}

inline OverrideFn Override() {
  static const OverrideFn fn = [] {
    HMODULE m = RuntimeModule();
    return m ? reinterpret_cast<OverrideFn>(GetProcAddress(m, "VenomOnline_LockdownOverride"))
             : nullptr;
  }();
  return fn;
}

// Effective cvar values for fight-relevant reads. Settings persistence keeps reading the cvars
// themselves (REXCVAR_GET), never these, so a crash mid-fight can't save a forced value.
inline int32_t EffectiveI32(const char* name, int32_t own) {
  char buf[32];
  auto fn = Override();
  if (fn && fn(name, buf, sizeof(buf))) return std::atoi(buf);
  return own;
}
// Venom Online M4: the ONLINE tab (category 300, rows 301-307) and the role-filtered GYM tab
// (category 310, rows 311-328) are served by the runtime (venom_online_gyms.cpp):
//   VenomOnline_GymRowValue(row) / VenomOnline_GymRowSet(row, value or kGymPress) /
//   VenomOnline_GymVariant(category) (visibility mask) / VenomOnline_GymDirty() / VenomOnline_GymFocus(row).
// With an older runtime (no such exports) the rows answer 0, ignore changes and every row is listed.
using GymRowValueFn = int (*)(int);
using GymRowSetFn = int (*)(int, int);
using GymFocusFn = void (*)(int);
using GymVariantFn = int (*)(int);
using GymDirtyFn = int (*)();
template <typename Fn>
inline Fn RuntimeFn(const char* name) {
  HMODULE m = RuntimeModule();
  return m ? reinterpret_cast<Fn>(GetProcAddress(m, name)) : nullptr;
}
inline bool GymApi() {
  static const bool ok = RuntimeFn<GymRowValueFn>("VenomOnline_GymRowValue") != nullptr;
  return ok;
}
inline int GymRowValue(int row) {
  static const GymRowValueFn fn = RuntimeFn<GymRowValueFn>("VenomOnline_GymRowValue");
  return fn ? fn(row) : 0;
}
inline int GymRowSet(int row, int value) {
  static const GymRowSetFn fn = RuntimeFn<GymRowSetFn>("VenomOnline_GymRowSet");
  return fn ? fn(row, value) : 0;
}
inline void GymFocus(int row) {
  static const GymFocusFn fn = RuntimeFn<GymFocusFn>("VenomOnline_GymFocus");
  if (fn) fn(row);
}
inline int GymVariant(int category) {  // older runtime: every row visible
  static const GymVariantFn fn = RuntimeFn<GymVariantFn>("VenomOnline_GymVariant");
  return fn ? fn(category) : (category == 300 ? 1 : 63);
}
inline int GymDirty() {
  static const GymDirtyFn fn = RuntimeFn<GymDirtyFn>("VenomOnline_GymDirty");
  return fn ? fn() : 0;
}
// ux-fix (2026-11-30): popups driven by the pad, the restart question and the hold-to-restart
// prompt (venom_online_gyms.cpp, VenomUi_*). With an older runtime: no popups, no prompt.
using UiPadFn = int (*)(uint32_t, int, int);
using UiTextFn = void (*)(const char*);
using UiPromptFn = void (*)(int, const char*);
using UiIntFn = int (*)();
inline int UiPad(uint32_t buttons, int lx, int ly) {
  static const UiPadFn fn = RuntimeFn<UiPadFn>("VenomUi_Pad");
  return fn ? fn(buttons, lx, ly) : 0;
}
inline void UiShowRestart(const char* text) {
  static const UiTextFn fn = RuntimeFn<UiTextFn>("VenomUi_ShowRestart");
  if (fn) fn(text);
}
inline void UiSetPrompt(int visible, const char* text) {
  static const UiPromptFn fn = RuntimeFn<UiPromptFn>("VenomUi_SetPrompt");
  if (fn) fn(visible, text);
}
inline int UiTakeRestart() {
  static const UiIntFn fn = RuntimeFn<UiIntFn>("VenomUi_TakeRestart");
  return fn ? fn() : 0;
}
constexpr uint32_t kOnlineCategory = 300, kGymCategory = 310;
constexpr int kGymPress = 1000;
constexpr uint32_t kVariantQueryBase = 9000;  // get(4996, 9000 + category) -> visibility mask
inline bool IsGymTab(uint32_t cat) { return cat == kOnlineCategory || cat == kGymCategory; }
// Press rows: A performs the row's action (the label then shows the result).
inline bool IsGymPressRow(uint32_t id) {
  switch (id) {
    case 302: case 303: case 305: case 307: case 313: case 317: case 318: case 319: case 320: case 321: case 322:
    case 323: case 324: case 326: case 327: case 328: case 329:  // 329: M5 verify
      return true;
  }
  return false;
}
// Visible rows per mask; identical to the overlay's VARIANT_TABS (m4\tools\apply_m4_overlay_edits.py).
// ONLINE: bit0 in a gym. GYM: bit0 in a gym, bit1 host or GM, bit2 creator, bit3 dispute waiting,
// bit4 lost key to re-admit, bit5 re-found offered or needed.
inline std::vector<uint32_t> VenomGymRows(uint32_t cat, int mask) {
  std::vector<uint32_t> v;
  if (cat == kOnlineCategory) {
    // ux-fix: INVITE A FRIEND (1V1) is row 307, listed second.
    v = {301, 307, 302, 303, 304, 305};
    if (mask & 1) v.push_back(306);
    return v;
  }
  if (!(mask & 1)) return {311};
  const bool gm = mask & 2, creator = mask & 4;
  bool want[19] = {};  // 311..329 (329: M5 verify)
  auto add = [&](uint32_t id) { want[id - 311] = true; };
  add(311); add(312);
  if (!creator) add(313);
  const size_t skill_limit_after = creator ? 2 : 3;  // SKILL POINT LIMIT (330) follows the top rows
  if (gm) for (uint32_t id = 314; id <= 321; ++id) add(id);
  if (creator) { add(316); add(322); add(323); add(324); }
  if (gm && (mask & 8)) { add(325); add(326); }
  if (gm && (mask & 16)) { add(316); add(327); }
  if (mask & 32) add(328);
  if (mask & 64) add(329);  // M5: a fight this player may verify
  for (uint32_t id = 311; id <= 329; ++id)
    if (want[id - 311]) v.push_back(id);
  v.insert(v.begin() + skill_limit_after, 330);
  return v;
}

inline bool EffectiveBool(const char* name, bool own) {
  char buf[16];
  auto fn = Override();
  if (fn && fn(name, buf, sizeof(buf))) return std::strcmp(buf, "true") == 0 || std::strcmp(buf, "1") == 0;
  return own;
}
}  // namespace venom_online_title

// ux-fix (2026-11-30): Venom popups on the pad, restart question, hold-to-restart prompt (below,
// after venom_rows).
namespace venom_ui {
void Start();
void OnOnlineRowChanged(const char* via);
void FilterPad(PPCContext& ctx, uint8_t* base);
}  // namespace venom_ui

// ux-fix: VENOM_INPUT_* trace lines (authored hooks in the generated code and the hooks below) are
// diagnostics: off by default (they wrote ~6,700 lines in a few seconds and rotated 5 MB logs).
REXCVAR_DEFINE_BOOL(venom_input_trace, false, "Input/Research",
                    "Log the per-poll input trace lines (VENOM_INPUT_RESULT / BRANCH / DISPATCH / UPDATE ...)");
bool venom_input_trace_on() { return REXCVAR_GET(venom_input_trace); }

// -nosecure force (M0 section 1.5). sub_828ABBE8 is the OSDK settings constructor and the only
// writer of settings+60 (stw r11,60(r31) at 0x828ABCB4, value 0). It runs once, from
// sub_828CAC10 <- sub_82910348, before NetConnStartup (0x8291042C) and BlazeHub init
// (0x8291043C); both read the same word, so NetConn and BlazeHub agree on mode 2 and the
// BlazeHub 'sset' consistency check passes. Online mode only.
extern "C" void __imp__sub_828ABBE8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_828ABBE8(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t self = ctx.r3.u32;
  __imp__sub_828ABBE8(ctx, base);
  if (!venom_online_title::Active() || self == 0) return;
  const uint32_t a = self + 60;
  uint8_t* p = base + a + (a >= 0xE0000000u ? 0x1000u : 0u);
  const uint32_t before = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
  p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 2;  // big-endian 2 = -nosecure
  REXLOG_INFO("[VENOM-ONLINE-M1] OSDK settings {:#010x}: security mode {} -> 2 (-nosecure: "
              "xbox360Insecure_v3, no XLSP/gateway)", self, before);
}
void VenomGraphicsPresetOnFrameTimer();                        // v019-graphics (end of file)
void VenomGraphicsPresetPoll(PPCContext& ctx, uint8_t* base);  // v019-graphics (end of file)
// fps-resolution-r2: guest address of the 30 Hz frame timer object (this of the sub_822A9540
// construction), so the DISPLAY menu can change its rate live through sub_827C8E58.
std::atomic<uint32_t> g_fnc_frame_timer{0};
extern "C" void sub_827C9378(PPCContext& __restrict ctx, uint8_t* base) {
  if (ctx.lr == 0x822A9564 && ctx.f1.f64 == 30.0) {
    g_fnc_frame_timer.store(ctx.r3.u32, std::memory_order_release);
  }
  // EXTRAS > DEVELOPER MENU; never while Online is on.
  if (ctx.lr == 0x822A9564 &&
      (REXCVAR_GET(fnc_debug_menu) || (fnc_extra_get(354) && !venom_online_title::Active()))) {
    char* name = reinterpret_cast<char*>(base + 0x82218884);
    if (std::memcmp(name, "IsFinal", 8) == 0) {
      // The string sits in read-only image data.
      DWORD old_protect;
      if (VirtualProtect(name, 8, PAGE_READWRITE, &old_protect)) {
        std::memcpy(name, "IsDebug", 8);
        VirtualProtect(name, 8, old_protect, &old_protect);
        REXLOG_INFO("[FNC-DEBUG] developer menu enabled (fnc_debug_menu)");
      } else {
        REXLOG_WARN("[FNC-DEBUG] could not make the IsFinal string writable");
      }
    }
  }
  if (ctx.lr == 0x822A9564 && ctx.f1.f64 == 30.0) {
    VenomGraphicsPresetOnFrameTimer();  // v019-graphics: saved graphics settings + startup preset
    double rate = REXCVAR_GET(fnc_frame_rate);
    if (rate >= 10.0 && rate <= 240.0 && rate != 30.0) {
      REXLOG_INFO("[FNC-60FPS] frame timer 30 Hz -> {:.0f} Hz (fnc_frame_rate)", rate);
      ctx.f1.f64 = rate;
    } else {
      REXLOG_INFO("[FNC-60FPS] frame timer left at 30 Hz (fnc_frame_rate = {})", rate);
    }
  }
  __imp__sub_827C9378(ctx, base);
}

// Input manager probe. The title's menu path is expected to poll XamInputGetState
// through sub_82801C40 before dispatching the controller state to the active menu.
// Keep this observation at the title boundary so a missing callback can be
// distinguished from an input-device failure.
extern "C" void __imp__sub_82801C40(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82802370(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8280D1A8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8280D128(PPCContext& __restrict ctx, uint8_t* base);
REXCVAR_DEFINE_BOOL(venom_force_menu_input, false, "Input/Research",
                    "Opt-in bounded title input-manager callback probe");
REXCVAR_DEFINE_INT32(venom_force_menu_window_seconds, 0, "Input/Research",
                     "Stop title input overrides after this many seconds; 0 uses the full probe")
    .range(0, 300);
REXCVAR_DEFINE_BOOL(venom_log_boxer_growth_tabs, false, "Game/Research",
                    "Log Athleticism and Boosts tab queries without changing their results");
REXCVAR_DEFINE_BOOL(venom_log_menu_input_translation, false, "Input/Research",
                    "Observe title menu input masks and key dispatch without changing them");

extern "C" void __imp__sub_82DABA08(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82DAB960(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82DF13C0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82DF1910(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82D4A480(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82836E98(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82838888(PPCContext& __restrict ctx, uint8_t* base);

static uint32_t ReadMenuWord(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return __builtin_bswap32(value);
}

extern "C" void sub_82D4A480(PPCContext& __restrict ctx, uint8_t* base) {
  if (REXCVAR_GET(venom_log_menu_input_translation) && ctx.r3.u32 != 0) {
    const auto input = ctx.r3.u32;
    const auto previous = ReadMenuWord(base, input);
    const auto buttons = ReadMenuWord(base, input + 32);
    const auto directions = ReadMenuWord(base, input + 48);
    if (previous || buttons || directions) {
      REXLOG_INFO("VENOM_APT_POLL prior={:#x} current={:#x} directions={:#x} connected={} enabled={} suppressed={}",
                  previous, buttons, directions, base[input + 52],
                  base[0x8306182F], base[0x8306183E]);
    }
  }
  __imp__sub_82D4A480(ctx, base);
}

extern "C" void sub_82836E98(PPCContext& __restrict ctx, uint8_t* base) {
  if (REXCVAR_GET(venom_log_menu_input_translation) && ctx.r3.u32 != 0) {
    const auto menu = ctx.r3.u32;
    REXLOG_INFO("VENOM_APT_KEY index={} release={} user={} max_user={} mode={} filter={}",
                ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ReadMenuWord(base, menu + 360),
                base[menu + 380], base[menu + 381]);
  }
  __imp__sub_82836E98(ctx, base);
}

extern "C" void sub_82838888(PPCContext& __restrict ctx, uint8_t* base) {
  if (REXCVAR_GET(venom_log_menu_input_translation)) {
    REXLOG_INFO("VENOM_APT_TRANSLATE index={} release={} user={}",
                ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  }
  __imp__sub_82838888(ctx, base);
}

extern "C" void sub_82DABA08(PPCContext& __restrict ctx, uint8_t* base) {
  __imp__sub_82DABA08(ctx, base);
  if (REXCVAR_GET(venom_log_boxer_growth_tabs)) {
    REXLOG_INFO("VENOM_GROWTH_TAB athleticism result={}", ctx.r3.u32 & 0xFF);
  }
}

extern "C" void sub_82DAB960(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t category = ctx.r4.u32;
  __imp__sub_82DAB960(ctx, base);
  if (REXCVAR_GET(venom_log_boxer_growth_tabs)) {
    REXLOG_INFO("VENOM_GROWTH_TAB boosts category={} result={}", category, ctx.r3.u32 & 0xFF);
  }
}

extern "C" void sub_82DF13C0(PPCContext& __restrict ctx, uint8_t* base) {
  if (REXCVAR_GET(venom_log_boxer_growth_tabs)) {
    REXLOG_INFO("VENOM_GROWTH_APPLY Athleticism boost bridge entered");
  }
  __imp__sub_82DF13C0(ctx, base);
}

extern "C" void sub_82DF1910(PPCContext& __restrict ctx, uint8_t* base) {
  if (REXCVAR_GET(venom_log_boxer_growth_tabs)) {
    REXLOG_INFO("VENOM_GROWTH_APPLY ConfirmChanges bridge entered");
  }
  __imp__sub_82DF1910(ctx, base);
}
REXCVAR_DEFINE_BOOL(venom_clean_roster_route, false, "Input/Research",
                    "Disable legacy probe pulses and run only the fighter-select route");
REXCVAR_DEFINE_BOOL(venom_bare_knuckles_route, false, "Input/Research",
                    "Run the bounded Game Modes and bout setup confirmation replay");
REXCVAR_DEFINE_BOOL(venom_legacy_route, false, "Input/Research",
                    "Run the bounded replay into Legacy Mode");
REXCVAR_DEFINE_STRING(venom_legacy_route_steps, "", "Input/Research",
                      "Up to 24 Legacy replay steps: a accept, b back, d down, u up, . wait");
REXCVAR_DEFINE_INT32(venom_bout_roster_steps, 0, "Input/Research",
                     "Move up or down in fighter select before confirming the bout")
    .range(-32, 32);
REXCVAR_DEFINE_BOOL(venom_direct_roster_route, false, "Input/Research",
                    "Assume the fresh main menu starts on Fight Now");
REXCVAR_DEFINE_BOOL(venom_combat_stick_probe, false, "Input/Research",
                    "Inject a bounded right-stick diagnostic pulse after menu routing");
REXCVAR_DEFINE_INT32(venom_combat_stick_start_seconds, 40, "Input/Research",
                     "Seconds after launch before the combat stick probe begins")
    .range(0, 600);
REXCVAR_DEFINE_INT32(venom_combat_stick_period_ms, 700, "Input/Research",
                     "Milliseconds per combat stick pulse")
    .range(100, 5000);
REXCVAR_DEFINE_STRING(venom_title_live_pad_file, "", "Input/Research",
                      "Read a bounded title-side live-pad pulse file at the input stack boundary");
REXCVAR_DEFINE_BOOL(venom_combat_start_probe, false, "Input/Research",
                    "Inject a bounded XInput Start pulse before the combat stick probe");
REXCVAR_DEFINE_INT32(venom_combat_start_duration_ms, 1500, "Input/Research",
                     "Milliseconds for the diagnostic Start pulse")
    .range(250, 5000);
REXCVAR_DEFINE_BOOL(venom_combat_menu_accept_probe, false, "Input/Research",
                    "Inject bounded A pulses after Start to advance the research route");
// ux-fix r48 (test aid, launcher -OnlineTestInput -OnlineTestQuickMatch only): timed pad steps from the
// first pad poll, e.g. "w20000 s w3000 a d d a". Tokens: wNNNN = wait NNNN ms; a b x y = face buttons,
// s = Start, k = Back, u d l r = d-pad, lb rb = shoulders. Each button is held 150 ms, then released
// 450 ms. Every step is logged ([VENOM_TEST_ROUTE]).
REXCVAR_DEFINE_STRING(venom_online_test_route, "", "Input/Research",
                      "TEST ONLY (launcher -OnlineTestQuickMatch): timed pad steps from launch");
static std::atomic<uint32_t> g_forced_input_code{0};
static std::atomic<uint32_t> g_forced_input_value{4};
enum class RouteEvent : uint8_t {
  kNone,
  kAccept,
  kDpad,
  kBack,
  kProbe12,
  kProbe13,
  kUp,
  kProbe15,
  kLateUp,
  kLateFighterDown,
  kLateFighterAccept,
};
static std::atomic<uint32_t> g_route_event_index{0};
static void InjectTitleLivePad(PPCContext& ctx, uint8_t* base) {
  if (ctx.r26.u32 != 0) return;
  const auto pad_file = REXCVAR_GET(venom_title_live_pad_file);
  if (pad_file.empty()) return;
  struct LivePadState {
    std::mutex mutex;
    uint32_t sequence = 0;
    uint32_t buttons = 0;
    int64_t expiry = 0;
  };
  static LivePadState state;
  const std::lock_guard lock(state.mutex);
  std::ifstream command(pad_file);
  int64_t expiry = 0;
  uint32_t sequence = 0;
  uint32_t buttons = 0;
  if (command >> expiry >> sequence >> buttons && sequence > state.sequence && buttons != 0 &&
      (buttons & ~0x3F3FFu) == 0) {  // v019-camera: also accept Back (0x20); r76: stick clicks LS/RS (0x40/0x80) for the player hub
    state.sequence = sequence;
    state.buttons = buttons;
    state.expiry = expiry;
    REXLOG_INFO("[VENOM_TITLE_LIVE_PAD] sequence={} buttons={:04X}", sequence, buttons);
  }
  const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
  if (state.sequence != 0 && state.expiry != 0) {
    if (venom_input_trace_on()) REXLOG_INFO("[VENOM_TITLE_LIVE_PAD_WINDOW] sequence={} expiry={} now={} delta_ms={}",
                state.sequence, state.expiry, now, state.expiry - now);
  }
  if (state.expiry > now && state.expiry - now <= 2000) {
    *reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 100) =
        __builtin_bswap16(static_cast<uint16_t>(state.buttons));
    // sbs-preview-r1 test input: 0x10000 = left trigger, 0x20000 = right trigger (full press).
    if (state.buttons & 0x30000u) {
      base[ctx.r1.u32 + 102] = (state.buttons & 0x10000u) ? 255 : 0;
      base[ctx.r1.u32 + 103] = (state.buttons & 0x20000u) ? 255 : 0;
    }
    if (venom_input_trace_on()) REXLOG_INFO("[VENOM_TITLE_LIVE_PAD_WRITE] sequence={} buttons={:#x} r1={:#x} readback={:#x}",
                state.sequence, state.buttons, ctx.r1.u32,
                __builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 100)));
    if (ctx.r31.u32 != 0) {
      *reinterpret_cast<volatile uint8_t*>(base + ctx.r31.u32 + 176) = 0;
      if (venom_input_trace_on()) REXLOG_INFO("[VENOM_TITLE_LIVE_PAD_EDGE_RESET] state={:#x}", ctx.r31.u32);
    }
  } else if (state.expiry != 0 && state.expiry <= now) {
    state.buttons = 0;
  }
}
static void InjectTestRoute(PPCContext& ctx, uint8_t* base) {
  if (ctx.r26.u32 != 0) return;
  struct Step { int64_t at; uint32_t buttons; std::string token; };
  static const std::vector<Step> steps = [] {
    std::vector<Step> out;
    const std::string route = REXCVAR_GET(venom_online_test_route);
    int64_t t = 0;
    size_t i = 0;
    while (i < route.size() && out.size() < 256) {
      while (i < route.size() && (route[i] == ' ' || route[i] == ',' || route[i] == ';')) ++i;
      size_t j = i;
      while (j < route.size() && route[j] != ' ' && route[j] != ',' && route[j] != ';') ++j;
      std::string tok = route.substr(i, j - i);
      i = j;
      if (tok.empty()) continue;
      if (tok[0] == 'w' && tok.size() > 1) { t += std::strtoll(tok.c_str() + 1, nullptr, 10); continue; }
      uint32_t b = tok == "a" ? 0x1000u : tok == "b" ? 0x2000u : tok == "x" ? 0x4000u : tok == "y" ? 0x8000u
                 : tok == "s" ? 0x0010u : tok == "k" ? 0x0020u : tok == "u" ? 0x0001u : tok == "d" ? 0x0002u
                 : tok == "l" ? 0x0004u : tok == "r" ? 0x0008u : tok == "lb" ? 0x0100u : tok == "rb" ? 0x0200u : 0u;
      if (!b) { REXLOG_WARN("[VENOM_TEST_ROUTE] unknown step '{}' ignored", tok); continue; }
      out.push_back({t, b, tok});
      t += 600;
    }
    if (!out.empty()) REXLOG_INFO("[VENOM_TEST_ROUTE] {} step(s), {} ms: {}", out.size(), t, route);
    return out;
  }();
  if (steps.empty()) return;
  static const auto start = std::chrono::steady_clock::now();
  static std::atomic<size_t> logged_step{0};
  const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  for (size_t k = 0; k < steps.size(); ++k) {
    if (now < steps[k].at || now >= steps[k].at + 150) continue;
    *reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 100) = __builtin_bswap16(static_cast<uint16_t>(steps[k].buttons));
    if (ctx.r31.u32 != 0) *reinterpret_cast<volatile uint8_t*>(base + ctx.r31.u32 + 176) = 0;
    size_t seen = logged_step.load();
    if (seen <= k && logged_step.compare_exchange_strong(seen, k + 1))
      REXLOG_INFO("[VENOM_TEST_ROUTE] step {}/{} '{}' at {} ms", k + 1, steps.size(), steps[k].token, now);
    break;
  }
}
static void InjectCombatStick(PPCContext& ctx, uint8_t* base) {
  InjectTitleLivePad(ctx, base);
  InjectTestRoute(ctx, base);
  if (!REXCVAR_GET(venom_combat_stick_probe) || ctx.r26.u32 != 0) return;
  static const auto start = std::chrono::steady_clock::now();
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - start);
  if (elapsed.count() < REXCVAR_GET(venom_combat_start_duration_ms)) {
    *reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 100) =
        __builtin_bswap16(static_cast<uint16_t>(0x0010u));
    g_forced_input_code.store(4, std::memory_order_relaxed);
    g_forced_input_value.store(4, std::memory_order_relaxed);
    if (elapsed.count() < 250) {
      REXLOG_INFO("[VENOM_COMBAT_START] buttons1=0x0010 forced_event=4");
    }
    return;
  }
  if (REXCVAR_GET(venom_combat_menu_accept_probe) &&
      elapsed.count() >= 5000 && elapsed.count() < 120000 &&
      ((elapsed.count() / 800) % 2 == 0)) {
    *reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 100) =
        __builtin_bswap16(static_cast<uint16_t>(0x1000u));
    return;
  }
  const auto start_ms = static_cast<int64_t>(REXCVAR_GET(venom_combat_stick_start_seconds)) * 1000;
  if (elapsed.count() < start_ms) return;
  const auto period = static_cast<int64_t>(REXCVAR_GET(venom_combat_stick_period_ms));
  const uint64_t pulse = static_cast<uint64_t>((elapsed.count() - start_ms) / period);
  const bool active = ((elapsed.count() - start_ms) % period) < (period / 2);
  int16_t right_x = 0;
  int16_t right_y = 0;
  if (active) {
    switch (pulse % 4) {
      case 0: right_x = 30000; break;
      case 1: right_x = -30000; break;
      case 2: right_y = 30000; break;
      default: right_y = -30000; break;
    }
  }
  *reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 108) =
      __builtin_bswap16(static_cast<uint16_t>(right_x));
  *reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 110) =
      __builtin_bswap16(static_cast<uint16_t>(right_y));
  if (active && (pulse % 4 == 0)) {
    REXLOG_INFO("[VENOM_COMBAT_STICK] pulse={} right_x={} right_y={}", pulse, right_x, right_y);
  }
}

static bool MenuReplayActive() {
  if (!REXCVAR_GET(venom_force_menu_input)) return false;
  const int seconds = REXCVAR_GET(venom_force_menu_window_seconds);
  if (seconds == 0) return true;
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::steady_clock::now() - start < std::chrono::seconds(seconds);
}

// >>> v019-camera: Back / F2 camera cycle reads the pad words here (definition at the end of the file).
namespace venom_camera { void OnPadPoll(PPCContext& ctx, uint8_t* base); }
namespace venom_rows { void OnPadPoll(PPCContext& ctx, uint8_t* base); }
// <<< v019-camera
extern "C" void fnc_inject_menu_state(PPCContext& __restrict ctx, uint8_t* base) {
  static uint32_t entry_trace_calls = 0;
  static uint32_t body_trace_calls = 0;
  if (body_trace_calls++ < 8) {
    REXLOG_INFO("[VENOM_HOOK_BODY_ALWAYS] user={} r1={:#x}", ctx.r26.u32, ctx.r1.u32);
  }
  if (entry_trace_calls++ < 8) {
    REXLOG_INFO("[VENOM_INPUT_HOOK_ENTRY] user={} r1={:#x}", ctx.r26.u32, ctx.r1.u32);
  }
  InjectCombatStick(ctx, base);
  venom_ui::FilterPad(ctx, base);      // ux-fix: Venom popups / hold-to-restart take the pad first
  venom_rows::OnPadPoll(ctx, base);    // v0.1.9 press-to-bind / A on Venom rows
  venom_camera::OnPadPoll(ctx, base);  // v019-camera
  static uint32_t trace_calls = 0;
  if (ctx.r26.u32 == 0 && trace_calls++ < 4) {
    REXLOG_INFO("[VENOM_INPUT_STACK_ENTRY] force={} user={} r1={:#x}",
                REXCVAR_GET(venom_force_menu_input), ctx.r26.u32, ctx.r1.u32);
  }
  if (ctx.r26.u32 != 0 || !MenuReplayActive()) return;
  static std::atomic<uint64_t> user_polls{0};
  const uint64_t poll = user_polls.fetch_add(1, std::memory_order_relaxed);
  const bool clean_route = REXCVAR_GET(venom_clean_roster_route);
  const bool bare_knuckles_route = REXCVAR_GET(venom_bare_knuckles_route);
  const bool legacy_route = REXCVAR_GET(venom_legacy_route);
  // The callback can skip many polls while a menu loads, and multiple callback
  // threads can mature thresholds together. Advance one ordered event at a time.
  struct RoutePulse {
    uint64_t threshold;
    RouteEvent event;
  };
  static constexpr RoutePulse full_route[] = {
      {300, RouteEvent::kAccept}, {720, RouteEvent::kDpad}, {840, RouteEvent::kDpad},
      {960, RouteEvent::kAccept}, {1080, RouteEvent::kBack}, {1200, RouteEvent::kProbe12},
      {1260, RouteEvent::kAccept}, {1320, RouteEvent::kProbe13}, {1380, RouteEvent::kAccept},
      {1440, RouteEvent::kUp}, {1500, RouteEvent::kAccept}, {1560, RouteEvent::kProbe15},
      {1620, RouteEvent::kAccept}, {3000, RouteEvent::kLateUp}, {3120, RouteEvent::kLateUp},
      {3240, RouteEvent::kLateUp}, {3360, RouteEvent::kLateUp}, {3480, RouteEvent::kLateUp},
      {3600, RouteEvent::kLateUp}, {3840, RouteEvent::kLateFighterAccept},
      {4500, RouteEvent::kLateFighterDown}, {4620, RouteEvent::kLateFighterAccept},
  };
  // Confirm the profile, open Game Modes from the main menu, and confirm
  // the first entry after the submenu has loaded. Allow each setup screen
  // to settle before confirming its default selection.
  static const auto bare_knuckles_pulses = [] {
    std::vector<RoutePulse> pulses{
        {300, RouteEvent::kAccept}, {720, RouteEvent::kDpad}, {840, RouteEvent::kDpad},
        {960, RouteEvent::kAccept}, {1140, RouteEvent::kAccept}, {1380, RouteEvent::kAccept},
    };
    const int steps = REXCVAR_GET(venom_bout_roster_steps);
    const auto direction = steps < 0 ? RouteEvent::kUp : RouteEvent::kDpad;
    const auto count = static_cast<uint64_t>(steps < 0 ? -steps : steps);
    for (uint64_t i = 0; i < count; ++i) {
      pulses.push_back({1560 + 120 * i, direction});
    }
    for (uint64_t poll = 1560; poll <= 2280; poll += 180) {
      pulses.push_back({poll + 120 * count, RouteEvent::kAccept});
    }
    return pulses;
  }();
  static const auto legacy_pulses = [] {
    std::vector<RoutePulse> pulses{
        {300, RouteEvent::kAccept}, {720, RouteEvent::kDpad}, {840, RouteEvent::kDpad},
        {960, RouteEvent::kAccept}, {1200, RouteEvent::kDpad}, {1380, RouteEvent::kAccept},
    };
    const auto steps = REXCVAR_GET(venom_legacy_route_steps);
    uint64_t threshold = 1740;
    for (size_t i = 0; i < steps.size() && i < 24; ++i, threshold += 240) {
      switch (steps[i]) {
        case 'a': pulses.push_back({threshold, RouteEvent::kAccept}); break;
        case 'b': pulses.push_back({threshold, RouteEvent::kBack}); break;
        case 'd': pulses.push_back({threshold, RouteEvent::kDpad}); break;
        case 'u': pulses.push_back({threshold, RouteEvent::kUp}); break;
      }
    }
    return pulses;
  }();
  const RoutePulse* pulses = full_route;
  size_t route_count = std::size(full_route);
  if (legacy_route) {
    pulses = legacy_pulses.data();
    route_count = legacy_pulses.size();
  } else if (bare_knuckles_route) {
    pulses = bare_knuckles_pulses.data();
    route_count = bare_knuckles_pulses.size();
  }
  RouteEvent route_event = RouteEvent::kNone;
  uint32_t route_index = g_route_event_index.load(std::memory_order_relaxed);
  if (clean_route && !bare_knuckles_route && !legacy_route) {
    if (route_index == 0 && poll >= 300 &&
        g_route_event_index.compare_exchange_strong(route_index, 1,
                                                    std::memory_order_relaxed)) {
      route_event = RouteEvent::kAccept;
    }
  } else if (route_index < route_count && poll >= pulses[route_index].threshold) {
    const RouteEvent next_event = pulses[route_index].event;
    if (g_route_event_index.compare_exchange_strong(route_index, route_index + 1,
                                                    std::memory_order_relaxed)) {
      route_event = next_event;
    }
  }
  const bool back = route_event == RouteEvent::kBack;
  const bool dpad = route_event == RouteEvent::kDpad;
  const bool probe_code_12 = route_event == RouteEvent::kProbe12;
  const bool probe_code_13 = route_event == RouteEvent::kProbe13;
  const bool probe_code_14 = route_event == RouteEvent::kUp;
  const bool probe_code_15 = route_event == RouteEvent::kProbe15;
  const bool up = probe_code_14 || route_event == RouteEvent::kLateUp;
  const bool direction_probe = probe_code_12 || probe_code_13 || probe_code_14 || probe_code_15;
  const bool late_fight_now = false;
  const bool late_roster_down = route_event == RouteEvent::kLateFighterDown;
  const bool late_menu_up = route_event == RouteEvent::kLateUp;
  const bool late_menu_accept = false;
  const bool late_fighter_down = route_event == RouteEvent::kLateFighterDown;
  const bool late_fighter_accept = route_event == RouteEvent::kLateFighterAccept;
  const bool main_menu_fight_now = false;
  const bool fighter_roster_down = false;
  const bool accept = route_event == RouteEvent::kAccept || late_fighter_accept;
  if (!back && !up && !dpad && !accept && !direction_probe && !late_fight_now && !late_roster_down &&
      !main_menu_fight_now && !fighter_roster_down && !late_menu_up && !late_menu_accept &&
      !late_fighter_down && !late_fighter_accept) return;
  const uint32_t button_mask = back ? 0x2000u :
    (up || late_menu_up ? 0x0001u : ((dpad || late_roster_down || direction_probe || fighter_roster_down || late_fighter_down) ? 0x0002u : 0x1000u));
  const uint32_t probe_code = probe_code_12 ? 12u : (probe_code_13 ? 13u : (probe_code_14 ? 14u : (probe_code_15 ? 15u : 4u)));
  g_forced_input_code.store(back ? 5u : (late_menu_up ? 14u : ((dpad || late_roster_down || fighter_roster_down || late_fighter_down) ? 13u : probe_code)), std::memory_order_relaxed);
  g_forced_input_value.store(back ? 5u : 4u, std::memory_order_relaxed);
  *reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 100) =
      __builtin_bswap16(static_cast<uint16_t>(button_mask));
  *reinterpret_cast<volatile uint16_t*>(base + ctx.r1.u32 + 212) = 0;
  *reinterpret_cast<volatile uint8_t*>(base + ctx.r31.u32 + 176) = 0;
  REXLOG_INFO("[VENOM_INPUT_STACK] kind={} user=0 buttons1={:#x} buttons2=0",
              back ? "back" : ((up || late_menu_up) ? "up" : ((dpad || late_roster_down || fighter_roster_down || late_fighter_down) ? "dpad" :
                (direction_probe ? "probe" : "accept"))), button_mask);
}
extern "C" void fnc_apply_forced_menu_event(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t code = g_forced_input_code.exchange(0, std::memory_order_relaxed);
  const uint32_t value = g_forced_input_value.exchange(4, std::memory_order_relaxed);
  if (code == 0 || !MenuReplayActive()) return;
  *reinterpret_cast<volatile uint32_t*>(base + ctx.r1.u32 + 112) = __builtin_bswap32(1u);
  *reinterpret_cast<volatile uint32_t*>(base + ctx.r1.u32 + 116) = __builtin_bswap32(value);
  *reinterpret_cast<volatile uint32_t*>(base + ctx.r1.u32 + 120) = __builtin_bswap32(code);
  REXLOG_INFO("[VENOM_MENU_EVENT_FORCE] code={} value={}", code, value);
}
extern "C" void sub_82801C40(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t object = ctx.r3.u32;
  const uint32_t user = ctx.r4.u32;
  static uint32_t polls = 0;
  if ((polls++ & 0x3FFu) == 0) {
    if (venom_input_trace_on()) REXLOG_INFO("[VENOM_INPUT_MANAGER] user={} poll={}", user, polls);
  }
  uint8_t saved_active = 0;
  const bool force_active = user == 0 && object != 0 && MenuReplayActive();
  if (force_active) {
    saved_active = *reinterpret_cast<volatile uint8_t*>(base + object + 41);
    REXLOG_INFO("[VENOM_INPUT_ACTIVE] object={:#x} byte41={:#x} -> 0", object, saved_active);
    *reinterpret_cast<volatile uint8_t*>(base + object + 41) = 0;
  }
  VenomGraphicsPresetPoll(ctx, base);  // v019-graphics: live preset frame rate (registers restored)
  __imp__sub_82801C40(ctx, base);
  if (force_active && (polls & 0x3FFu) == 0) {
    REXLOG_INFO("[VENOM_INPUT_RETURN] user={} state={:#x} callback={:#x} buttons1={:#x} buttons2={:#x}",
                user, object + 64, __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + object + 0)),
                __builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(base + object + 64 + 96)),
                __builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(base + object + 64 + 120)));
  }
  if (force_active) {
    *reinterpret_cast<volatile uint8_t*>(base + object + 41) = saved_active;
  }
  if (!force_active) return;
  static const auto first_poll = std::chrono::steady_clock::now();
  const double age = std::chrono::duration<double>(std::chrono::steady_clock::now() - first_poll).count();
  // The title's input poll can begin just after the original half-second probe
  // window. Keep the same single navigation pulse available for one second so
  // at least one title poll observes it without changing the selected action.
  const bool dpad = age >= 30.0 && age < 31.0;
  const bool accept = age >= 33.0 && age < 33.5;
  if (!dpad && !accept) return;
  const uint32_t state_object = object + 64;
  const uint32_t offset = dpad ? 96u : 120u;
  // These fields are the title's digital button masks. The previous probe wrote
  // 1.0f bits here, which logged timing but never asserted a usable XInput button.
  // XInput's canonical masks are D-pad down = 0x0002 and A = 0x1000.
  const uint32_t button_mask = dpad ? 0x0002u : 0x1000u;
  const auto guest_u32 = [&](uint32_t address) {
    return __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + address));
  };
  REXLOG_INFO("[VENOM_INPUT_STATE] kind={} state={:#x} down={:#x} accept={:#x} digital={:#x}",
              dpad ? "dpad" : "accept", state_object, guest_u32(state_object + 96),
              guest_u32(state_object + 120), guest_u32(state_object + 168));
  *reinterpret_cast<volatile uint32_t*>(base + state_object + offset) =
      __builtin_bswap32(button_mask);
  REXLOG_INFO("[VENOM_INPUT_DIRECT] kind={} user={} state={:#x} button_mask={:#x} offset={}",
              dpad ? "dpad" : "accept", user, state_object, button_mask, offset);
}

extern "C" void sub_82802370(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t object = ctx.r3.u32;
  const uint32_t update = __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + object + 20));
  const uint32_t update_arg = __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + object + 24));
  if (venom_input_trace_on())
    REXLOG_INFO("[VENOM_INPUT_UPDATE] object={:#x} callback={:#x} arg={:#x}", object, update, update_arg);
  __imp__sub_82802370(ctx, base);
}

extern "C" void sub_8280D1A8(PPCContext& __restrict ctx, uint8_t* base) {
  if (venom_input_trace_on())
    REXLOG_INFO("[VENOM_INPUT_REGISTER] r3={:#x} r4={:#x} r5={:#x} r6={:#x}",
                ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  __imp__sub_8280D1A8(ctx, base);
}

extern "C" void sub_8280D128(PPCContext& __restrict ctx, uint8_t* base) {
  if (venom_input_trace_on())
    REXLOG_INFO("[VENOM_INPUT_SET_CALLBACK] object={:#x} callback={:#x} context={:#x}",
                ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  __imp__sub_8280D128(ctx, base);
}











// ---------------------------------------------------------------------------
// cache: drive.
// On a console the game mounts the hard drive's cache partition as cache: (a "utility drive")
// and keeps working files there, including its replay data. The runtime has no such drive (its
// Cache0/Cache1 partitions are placeholders), so the game's cache stayed unavailable and it
// skipped knockdown replays and round highlights. A folder in the save folder is mounted as
// cache: instead, before the game starts (FncApp::OnPreLaunchModule).
REXCVAR_DEFINE_BOOL(fnc_cache_drive, true, "Game",
                    "Give the game a cache: drive (needed for replays); stored in the save folder");

namespace fnc_cache {
void Mount() {
  if (!REXCVAR_GET(fnc_cache_drive)) return;
  auto* runtime = rex::Runtime::instance();
  if (!runtime || !runtime->file_system()) return;
  auto dir = runtime->user_data_root() / "cache_drive";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    REXLOG_WARN("[FNC-CACHE] could not create {}: {}", dir.string(), ec.message());
    return;
  }
  std::filesystem::create_directories(dir / "replay", ec);
  if (ec) {
    REXLOG_WARN("[FNC-CACHE] could not create replay directory under {}: {}", dir.string(), ec.message());
    return;
  }
  // The title addresses replay slots by nested round/fight directories before
  // it writes replay frames. Seed the known slot roots so those writes do not
  // fail with STATUS_OBJECT_NAME_NOT_FOUND during knockdowns or round highlights.
  std::filesystem::create_directories(dir / "replay" / "1" / "1", ec);
  if (ec) {
    REXLOG_WARN("[FNC-CACHE] could not create replay slot 1/1 under {}: {}", dir.string(), ec.message());
    return;
  }
  std::filesystem::create_directories(dir / "replay" / "1" / "5", ec);
  if (ec) {
    REXLOG_WARN("[FNC-CACHE] could not create replay slot 1/5 under {}: {}", dir.string(), ec.message());
    return;
  }
  std::filesystem::create_directories(dir / "replay_metadata", ec);
  if (ec) {
    REXLOG_WARN("[FNC-CACHE] could not create replay metadata directory under {}: {}", dir.string(), ec.message());
    return;
  }
  // Replay and round-highlight resources are created by the title during play.
  // The cache device therefore must allow guest writes.
  // HostPathDevice's third argument is read_only. Replay and round-highlight
  // resources are created by the title during play, so keep this false.
  auto device = std::make_unique<rex::filesystem::HostPathDevice>("\\CACHE", dir, false);
  if (!device->Initialize() || !runtime->file_system()->RegisterDevice(std::move(device))) {
    REXLOG_WARN("[FNC-CACHE] could not mount {} as cache:", dir.string());
    return;
  }
  runtime->file_system()->UnregisterSymbolicLink("cache:");
  if (!runtime->file_system()->RegisterSymbolicLink("cache:", "\\CACHE")) {
    REXLOG_WARN("[FNC-CACHE] could not register cache: link for {}", dir.string());
    return;
  }
  REXLOG_INFO("[FNC-CACHE] cache: is {}", dir.string());
}
}  // namespace fnc_cache

// ---------------------------------------------------------------------------
// Skip the start-up movies.
// At start-up sub_82DBC770 tells the menus to begin the boot flow: "StartFullBootflow" (EA
// logo, intro movie) or, when the game is returning to the menus, "StartQuickBootflow". Both
// go through sub_82837D38(?, scope "_global", event name, args, ...). With fnc_skip_intro the
// full boot flow is replaced by the quick one, the game's own short path (no EA logo).
REXCVAR_DEFINE_BOOL(fnc_skip_intro, false, "Game", "Skip the EA logo and intro movies at start-up");
// The launcher asks to skip them; EXTRAS > SKIP START-UP MOVIES = OFF plays them.
static bool SkipIntro() { return REXCVAR_GET(fnc_skip_intro) && fnc_extra_get(353); }

namespace venom_sbs_profile { void EnsureLoaded(); }
extern "C" void __imp__sub_82837D38(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82837D38(PPCContext& __restrict ctx, uint8_t* base) {
  constexpr uint32_t kStartFullBootflow = 0x821FFE60;   // "StartFullBootflow"
  constexpr uint32_t kQuickScope = 0x821FFE90;          // "_global"
  constexpr uint32_t kStartQuickBootflow = 0x821FFE7C;  // "StartQuickBootflow"
  if (ctx.r5.u32 == kStartFullBootflow && SkipIntro()) {
    REXLOG_INFO("[FNC-INTRO] start-up movies skipped (fnc_skip_intro)");
    ctx.r4.u64 = kQuickScope;
    ctx.r5.u64 = kStartQuickBootflow;
    ctx.r6.u64 = 0;  // the quick boot flow takes no arguments
  }
  venom_sbs_profile::EnsureLoaded();  // publish the saved SBS state at boot
  __imp__sub_82837D38(ctx, base);
}

// The quick boot flow still plays the Fight Night intro movie (boot screen CUSTOM_FN4): the menu
// asks ION_Media.GetVideoAttributes (implementation sub_82DD8CE0, r4 = video type) for its
// path. Type 3 is that intro (type 0 the EA logo, 1 the attract video). With fnc_skip_intro the
// first type-3 request of the session gets no attributes, so the boot flow finds no movie and
// moves on to the title screen; later requests (watching it from a menu) are answered normally.
extern "C" void __imp__sub_82DD8CE0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82DD8CE0(PPCContext& __restrict ctx, uint8_t* base) {
  constexpr uint32_t kIntroVideoType = 3;
  static bool boot_intro_seen = false;
  if (ctx.r4.u32 == kIntroVideoType && !boot_intro_seen) {
    boot_intro_seen = true;
    if (SkipIntro()) {
      REXLOG_INFO("[FNC-INTRO] intro movie skipped (fnc_skip_intro)");
      return;  // the caller's result holder stays empty: no movie
    }
  }
  __imp__sub_82DD8CE0(ctx, base);
}

// Online requests cancelled by accident (v0.1.27). When a game object goes away it cancels its
// pending requests: sub_824A63F8(job, owner) says whether a job is the owner's by comparing the
// owner with the job's fields 16 (the owner) and 60. No job constructor ever sets field 60, so it
// holds whatever was in that memory before, often the address of an earlier owner, and a job that
// belongs to somebody else is then thrown away without an answer, an error or a timeout. At
// sign-in this hit the gym (clubs) settings request: the game waited for it forever and kept the
// network symbol on every screen. sub_82606C58 is the base constructor of all jobs (the smallest
// is 88 bytes); field 60 now starts as the job's own address, which is never an owner.
extern "C" void __imp__sub_82606C58(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82606C58(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t job = ctx.r3.u32;
  *reinterpret_cast<volatile uint32_t*>(base + job + 60) = __builtin_bswap32(job);
  __imp__sub_82606C58(ctx, base);
}


#include "venom_fnc_canonical_tu2_pch.h"
#include <optional>
#include <windows.h>

REXCVAR_DEFINE_BOOL(venom_sbs_settings_trace, false, "Venom/Research",
                    "Observe TU2 settings callbacks without changing their results.");

extern "C" {
void __imp__sub_82E6A610(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82E6A698(PPCContext& __restrict ctx, uint8_t* base);
void __imp__sub_82E6A720(PPCContext& __restrict ctx, uint8_t* base);
}

namespace {
struct SettingsArg {
  uint32_t type = UINT32_MAX;
  uint32_t word = 0;
};

std::optional<uint32_t> ReadSettingsWord(uint8_t* base, uint32_t address) {
  if (!address || (address & 3u)) return std::nullopt;
  const auto host = reinterpret_cast<uintptr_t>(base) + address +
                    (address >= 0xE0000000u ? 0x1000u : 0u);
  MEMORY_BASIC_INFORMATION region{};
  if (!VirtualQuery(reinterpret_cast<void*>(host), &region, sizeof(region)) ||
      region.State != MEM_COMMIT ||
      region.Protect & (PAGE_NOACCESS | PAGE_GUARD) ||
      host + sizeof(uint32_t) > reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize) {
    return std::nullopt;
  }
  uint32_t word;
  std::memcpy(&word, reinterpret_cast<void*>(host), sizeof(word));
  return __builtin_bswap32(word);
}

SettingsArg ObserveSettingsValue(uint8_t* base, uint32_t address) {
  if (address < 4 || address > UINT32_MAX - 8) return {};
  const auto flags = ReadSettingsWord(base, address + 4);
  const auto word = ReadSettingsWord(base, address + 8);
  if (!flags || !word) return {};
  return {*flags & 0x7F, *word};
}

SettingsArg ObserveSettingsArg(uint8_t* base, uint32_t index) {
  constexpr uint32_t argv_count = 0x83002940u;
  constexpr uint32_t argv_address = 0x83002948u;
  const auto count = ReadSettingsWord(base, argv_count);
  const auto table = ReadSettingsWord(base, argv_address);
  if (!count || !table || index >= *count || *count > 64 ||
      *table > UINT32_MAX - 4 * *count) return {};
  const auto address = ReadSettingsWord(base, *table + (*count - index - 1) * 4);
  return address ? ObserveSettingsValue(base, *address) : SettingsArg{};
}

using SettingsCallback = void (*)(PPCContext&, uint8_t*);

void ObserveSettingsCallback(const char* operation, SettingsCallback callback,
                             PPCContext& ctx, uint8_t* base, bool setting_write) {
  static std::atomic_uint observed{0};
  const bool trace = REXCVAR_GET(venom_sbs_settings_trace) &&
                     observed.fetch_add(1, std::memory_order_relaxed) < 240;
  SettingsArg first{}, second{}, value{};
  if (trace) {
    first = ObserveSettingsArg(base, 0);
    second = ObserveSettingsArg(base, 1);
    if (setting_write) value = ObserveSettingsArg(base, 2);
  }
  std::optional<uint32_t> manager, vtable, default_handler, current_handler, setter;
  if (trace) {
    manager = ReadSettingsWord(base, 0x83068730u);
    vtable = manager ? ReadSettingsWord(base, *manager) : std::nullopt;
    if (vtable && *vtable <= UINT32_MAX - 12) {
      default_handler = ReadSettingsWord(base, *vtable + 4);
      current_handler = ReadSettingsWord(base, *vtable + 8);
      setter = ReadSettingsWord(base, *vtable + 12);
    }
  }
  callback(ctx, base);
  if (trace) {
    const auto holder = setting_write ? std::nullopt : ReadSettingsWord(base, 0x82FB5880u);
    const auto result_header = ReadSettingsWord(base, ctx.r3.u32);
    REXLOG_INFO("VENOM_SETTINGS_OWNERSHIP operation={} manager={:08x} vtable={:08x} "
                "default_handler={:08x} current_handler={:08x} setter={:08x} "
                "result={:08x} result_header={:08x} holder={:08x}",
                operation, manager.value_or(0), vtable.value_or(0),
                default_handler.value_or(0), current_handler.value_or(0), setter.value_or(0),
                ctx.r3.u32, result_header.value_or(0), holder.value_or(0));
  }
  if (trace) {
    const auto result = ObserveSettingsValue(base, ctx.r3.u32);
    REXLOG_INFO("VENOM_GAME_SETTINGS operation={} a0_type={} a0={} a1_type={} a1={} "
                "input_type={} input={} result_type={} result={}",
                operation, first.type, first.word, second.type, second.word,
                value.type, value.word, result.type, result.word);
  }
}
}

extern "C" void sub_82E6A610(PPCContext& __restrict ctx, uint8_t* base) {
  ObserveSettingsCallback("default", __imp__sub_82E6A610, ctx, base, false);
}
extern "C" void sub_82E6A698(PPCContext& __restrict ctx, uint8_t* base) {
  ObserveSettingsCallback("current", __imp__sub_82E6A698, ctx, base, false);
}
extern "C" void sub_82E6A720(PPCContext& __restrict ctx, uint8_t* base) {
  ObserveSettingsCallback("set", __imp__sub_82E6A720, ctx, base, true);
}



#include "venom_fnc_canonical_tu2_pch.h"

REXCVAR_DEFINE_BOOL(venom_native_sbs_settings, false, "Venom/Research",
                   "Enable SBS controls in the private Display menu.");

#include <charconv>

// ---------------------------------------------------------------------------
// DRAFT (r2): register the Display-menu SBS settings and persist them.
// Inserted after `REXCVAR_DEFINE_BOOL(venom_native_sbs_settings, ...)` in the
// merged hooks source. Before this, venom_sbs_output/behind/front were never
// registered, so FindDisplayControl's GetFlagInfo() check failed and every menu
// change fell through to the game's own handler (no VENOM_NATIVE_DISPLAY log).
// ---------------------------------------------------------------------------
REXCVAR_DEFINE_BOOL(venom_sbs_output, false, "Venom/Display",
                    "Side-by-side stereo output (Display menu).");
REXCVAR_DEFINE_INT32(venom_sbs_behind, 5, "Venom/Display",
                     "SBS depth behind the screen, step 0-10 (Display menu).");
REXCVAR_DEFINE_INT32(venom_sbs_front, 5, "Venom/Display",
                     "SBS depth in front of the screen, step 0-10 (Display menu).");

// rexgpu-xenosrd.dll (nov21, 8d28556c) reads this every frame through
// rex::cvar::GetFlagByName but never registers it (REA). Packed as
// 1 (SBS on) | behind << 4 | front << 8, decimal text; "0" means off.
REXCVAR_DEFINE_STRING(venom_sbs_render_state, "0", "Venom/Display",
                      "Packed SBS state for the GPU plugin, derived from the Display menu.");

// ---------------------------------------------------------------------------
// fps-resolution-r2: FRAME RATE / RESOLUTION rows of the DISPLAY tab.
// venom_display_frame_rate: 0..3 = 30 / 60 / 120 / 144 Hz (applied live).
// venom_display_resolution: 0..2 = draw resolution scale 1x / 2x / 3x (next launch).
// Persisted in <user_data_root>/venom-display-settings as
// "VENOM_DISPLAY_1\n<frame rate Hz>\n<scale>\n"; the launcher reads the same file and passes
// --fnc_frame_rate and --draw_resolution_scale_x/y, so the running values match the file.
// ---------------------------------------------------------------------------
REXCVAR_DEFINE_INT32(venom_display_frame_rate, 1, "Venom/Display",
                     "Frame rate (Display menu): 0=30, 1=60, 2=120, 3=144 Hz.");
REXCVAR_DEFINE_INT32(venom_display_resolution, 0, "Venom/Display",
                     "Resolution scale for the next launch (Display menu): 0=1x, 1=2x, 2=3x.");
extern std::atomic<uint32_t> g_fnc_frame_timer;

// ux-fix (2026-11-30): Venom Online forces DISPLAY > RESOLUTION to 1x (design 3.1: resolution scale is
// a launch-only setting; online fights need the default). The design's lockdown is an in-memory
// override layer that settings persistence never reads, so the player's own scale stays in
// venom-display-settings and comes back when Online is off:
//  - g_player_scale_index is the player's choice (what venom-display-settings holds);
//  - while the game runs online the venom_display_resolution cvar holds the forced 1x (0), so the
//    fight-fixed digest and the join check see the default; the launcher passes no scale while
//    venom-settings holds venom_online=true;
//  - while Online is on, or switched on for the next start, the RESOLUTION row shows
//    "1X (ONLINE LOCK)" and ignores changes.
namespace venom_online_lock {
bool OnlineNextStart();  // ONLINE (NEXT START) row value (runtime), below
bool Locked();           // online now or at the next start
}  // namespace venom_online_lock

namespace venom_display_settings {
constexpr int kRates[] = {30, 60, 120, 144};
constexpr int kScales[] = {1, 2, 3};
std::atomic<int> g_player_scale_index{0};
inline int PlayerScale() { return kScales[std::clamp(g_player_scale_index.load(), 0, 2)]; }
// The player's choice (row, preset or load): the cvar follows unless the game runs online.
inline void SetPlayerScaleIndex(int index) {
  g_player_scale_index.store(std::clamp(index, 0, 2));
  if (!venom_online_title::Active()) rex::cvar::SetFlagByName("venom_display_resolution", std::to_string(index));
}

inline std::filesystem::path Path() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->user_data_root() / "venom-display-settings" : std::filesystem::path{};
}

inline int RateIndex(double hz) {
  int best = 1;
  for (int i = 0; i < 4; ++i) {
    if (std::abs(hz - kRates[i]) < std::abs(hz - kRates[best])) best = i;
  }
  return best;
}

inline void Save() {
  const auto path = Path();
  if (path.empty()) return;
  const int rate = kRates[std::clamp(REXCVAR_GET(venom_display_frame_rate), 0, 3)];
  const int scale = PlayerScale();  // ux-fix: never the online-forced value
  const std::string text = "VENOM_DISPLAY_1\n" + std::to_string(rate) + "\n" + std::to_string(scale) + "\n";
  auto temp = path;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
    if (!out) return;
  }
  std::error_code ec;
  std::filesystem::rename(temp, path, ec);
  REXLOG_INFO("VENOM_DISPLAY_SETTINGS saved={} frame_rate={} scale={} path={}", !ec, rate, scale,
              path.string());
}

// Change the running frame timer's rate. Runs on the guest thread that handles the menu
// change (inside the sub_82DDDFC0 hook), using the game's own locked setter.
inline void ApplyFrameRate(PPCContext& ctx, uint8_t* base, int rate) {
  rex::cvar::SetFlagByName("fnc_frame_rate", std::to_string(rate));
  const uint32_t timer = g_fnc_frame_timer.load(std::memory_order_acquire);
  auto* set_rate = timer ? REX_LOOKUP_FUNC(base, 0x827C8E58u) : nullptr;
  if (!set_rate) {
    REXLOG_WARN("VENOM_DISPLAY_FRAME_RATE live=false rate={} timer={:08x}", rate, timer);
    return;
  }
  const auto saved_lr = ctx.lr;
  ctx.r3.u64 = timer;
  ctx.f1.f64 = double(rate);
  set_rate(ctx, base);
  ctx.lr = saved_lr;
  uint8_t* host = base + timer;
  uint64_t period_be;
  std::memcpy(&period_be, host + 72, 8);
  const uint64_t period = __builtin_bswap64(period_be);
  const uint64_t limit_be = __builtin_bswap64(period * 3);
  std::memcpy(host + 88, &limit_be, 8);
  REXLOG_INFO("VENOM_DISPLAY_FRAME_RATE live=true rate={} timer={:08x} period={}", rate, timer, period);
}

void EnsureLoaded() {
  static std::once_flag once;
  std::call_once(once, [] {
    using rex::cvar::Source;
    // The running frame rate is whatever the launcher passed (fnc_frame_rate); the saved
    // resolution comes from the file (it may differ from the running scale until a restart).
    int rate_index = RateIndex(REXCVAR_GET(fnc_frame_rate));
    int scale_index = 0;
    bool loaded = false;
    std::ifstream in(Path(), std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    std::erase(text, '\r');
    if (in && text.rfind("VENOM_DISPLAY_1\n", 0) == 0) {
      std::vector<std::string> lines;
      size_t start = 0;
      for (size_t nl; (nl = text.find('\n', start)) != std::string::npos; start = nl + 1) {
        lines.push_back(text.substr(start, nl - start));
      }
      if (lines.size() >= 3) {
        int scale{};
        auto [p, ec] = std::from_chars(lines[2].data(), lines[2].data() + lines[2].size(), scale);
        if (ec == std::errc{} && scale >= 1 && scale <= 3) {
          scale_index = scale - 1;
          loaded = true;
        }
      }
    }
    if (!loaded) {
      int scale{};
      const auto running = rex::cvar::GetFlagByName("draw_resolution_scale_x");
      auto [p, ec] = std::from_chars(running.data(), running.data() + running.size(), scale);
      if (ec == std::errc{} && scale >= 1 && scale <= 3) scale_index = scale - 1;
    }
    if (rex::cvar::GetFlagSource("venom_display_frame_rate") < Source::kCommandLine)
      rex::cvar::SetFlagByName("venom_display_frame_rate", std::to_string(rate_index));
    if (rex::cvar::GetFlagSource("venom_display_resolution") < Source::kCommandLine) {
      SetPlayerScaleIndex(scale_index);
    } else {
      g_player_scale_index.store(std::clamp(REXCVAR_GET(venom_display_resolution), 0, 2));
    }
    if (venom_online_title::Active()) rex::cvar::SetFlagByName("venom_display_resolution", "0");
    REXLOG_INFO("VENOM_DISPLAY_SETTINGS loaded={} frame_rate_index={} scale_index={} player_scale_index={} online={}",
                loaded, REXCVAR_GET(venom_display_frame_rate), REXCVAR_GET(venom_display_resolution),
                g_player_scale_index.load(), venom_online_title::Active());
  });
}
}  // namespace venom_display_settings

// LEGACY > BAREKNUCKLE FIGHTS (row 341 of the settings overlay).
// The switch lives in fnc_dlc_unlock.cpp, next to the Bare Knuckles unlock it depends on. It is not a
// cvar on purpose: the online join check compares every cvar it does not know between two players.
extern "C" bool fnc_legacy_bareknuckle_get();
extern "C" void fnc_legacy_bareknuckle_set(bool on);

// ---------------------------------------------------------------------------
// v0.1.9 Settings tabs (DISPLAY FPS COUNTER, GRAPHICS, CAMERA, CONTROLS, UPDATE).
// Rows set cvars owned by the title, runtime or GPU plugin (rex::cvar::SetFlagByName works across
// modules). Values are saved as flag=value lines in <user_data_root>\venom-settings; the launcher
// passes them back as --flag=value on the next start, which is when restart-only rows apply.
// ---------------------------------------------------------------------------
namespace venom_ui_settings {
struct Saved {
  const char* flag;
  bool restart_only;
};
constexpr Saved kSaved[] = {
    // FPS counter and GRAPHICS rows persist in venom-graphics-settings (v019-graphics section).
    {"venom_camera_mode", false},
    {"venom_camera_first_person", false}, {"venom_camera_cycle_button", false},
    {"venom_keyboard", false}, {"venom_vibration", false},          {"venom_button_prompts", true},
    // v0.1.20 DualSense adaptive triggers (runtime cvars, live).
    {"venom_trigger_haptics", false}, {"venom_trigger_strength", false},
    // v0.1.21 DISPLAY > 3D MODE (GPU plugin cvar; the launcher generates the stereo frame script).
    {"venom_true_stereo", true},
    // v0.1.9 controller layout + bindings (venom_pad_* are runtime cvars).
    {"venom_controller_layout", false}, {"venom_pad_a", false}, {"venom_pad_b", false},
    {"venom_pad_x", false}, {"venom_pad_y", false}, {"venom_pad_lb", false}, {"venom_pad_rb", false},
    {"venom_pad_lt", false}, {"venom_pad_rt", false}, {"venom_pad_l3", false}, {"venom_pad_r3", false},
};

inline std::filesystem::path Path() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->user_data_root() / "venom-settings" : std::filesystem::path{};
}

inline bool IsSaved(const char* flag) {
  for (const auto& s : kSaved) {
    if (std::strcmp(s.flag, flag) == 0) return true;
  }
  return false;
}

// Values of the restart-only flags as the game started (snapshot at boot).
inline std::vector<std::pair<std::string, std::string>>& Boot() {
  static std::vector<std::pair<std::string, std::string>> boot;
  return boot;
}

inline void SnapshotBoot() {
  static std::once_flag once;
  std::call_once(once, [] {
    for (const auto& s : kSaved) {
      if (s.restart_only && rex::cvar::GetFlagInfo(s.flag)) {
        Boot().emplace_back(s.flag, rex::cvar::GetFlagByName(s.flag));
      }
    }
  });
}

inline bool PendingRestart() {
  SnapshotBoot();
  for (const auto& [flag, value] : Boot()) {
    if (rex::cvar::GetFlagByName(flag) != value) return true;
  }
  return false;
}

// v0.1.21: one restart-only flag differs from its value at boot.
inline bool PendingRestartFlag(const char* flag) {
  SnapshotBoot();
  for (const auto& [name, value] : Boot()) {
    if (name == flag) return rex::cvar::GetFlagByName(flag) != value;
  }
  return false;
}

inline void Save() {
  const auto path = Path();
  if (path.empty()) return;
  std::string text = "# Venom settings (written by the game; read by the launcher)\n";
  for (const auto& s : kSaved) {
    if (!rex::cvar::GetFlagInfo(s.flag)) continue;
    text += std::string(s.flag) + "=" + rex::cvar::GetFlagByName(s.flag) + "\n";
  }
  text += std::string("venom_legacy_bareknuckle=") + (fnc_legacy_bareknuckle_get() ? "true" : "false") + "\n";
  text += fnc_extra_lines();
  if (venom_online_title::GymApi()) {  // M4: the Online switch for the next start (row 301)
    text += std::string("venom_online=") + (venom_online_title::GymRowValue(301) ? "true" : "false") + "\n";
  }
  auto temp = path;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
    if (!out) return;
  }
  std::error_code ec;
  std::filesystem::rename(temp, path, ec);
  REXLOG_INFO("VENOM_UI_SETTINGS saved={} path={}", !ec, path.string());
}
}  // namespace venom_ui_settings

// ---------------------------------------------------------------------------
// sbs-preview-r1: DISPLAY-row focus -> depth-slider preview state for the GPU plugin, and the
// RESTART TO APPLY row (206).
//
// Focus signal (true focus, not a timeout): the settings overlay (Build-SbsSettingsOverlay.py)
// wraps the Settings movie's onChangeCallback. The settings screen (gamesettings.big) calls
// mcData.onChangeCallback(0, category, setting, value) from its row highlightCallback whenever
// the highlighted row changes, and (1, ...) after a value change or while it fills a tab. The
// wrapper runs the stock callback, then calls
// ION_Settings.GetCurrentSettingValue(category + 5000, setting, callbackType); only
// callbackType 0 counts as focus. The wrapped onScreenExit / goToPreviousScreen (B) /
// goToNextScreen call GetCurrentSettingValue(4999, 0 / 1 / 2) when the screen closes. Those
// marker gets reach sub_82DBA5E0 (lr 0x82E6A6FC) and are answered here, never passed to the game.
//
// venom_sbs_preview (int, read by the GPU plugin through rex::cvar::GetFlagByName, like
// venom_sbs_render_state): 0 off, 1 BEHIND SCREEN (202) focused, 2 IN FRONT OF SCREEN (203)
// focused. venom_sbs_preview_row: zero-based row index of the focused slider in the DISPLAY tab
// (1 or 2), -1 when off. The row's pixel position is not known to the title.
// Fallback when no focus marker was ever seen this session (an overlay without the wrappers):
// a slider value change turns the preview on, another DISPLAY setter or 4 s without a slider
// change turns it off.
// ---------------------------------------------------------------------------
REXCVAR_DEFINE_INT32(venom_sbs_preview, 0, "Venom/Display",
                     "Depth-slider preview for the GPU plugin: 0 off, 1 behind slider, 2 in-front "
                     "slider (published by the title; not a user setting).");
REXCVAR_DEFINE_INT32(venom_sbs_preview_row, -1, "Venom/Display",
                     "Zero-based DISPLAY-tab row of the focused depth slider, -1 when no preview.");
REXCVAR_DEFINE_DOUBLE(venom_sbs_preview_row_y, -1.0, "Venom/Display",
                      "Vertical centre of the focused depth-slider row as a fraction of the eye image "
                      "height (fixed DISPLAY-tab layout), -1 when no preview.");
REXCVAR_DEFINE_BOOL(venom_display_restart, false, "Venom/Display",
                    "RESTART TO APPLY row (Display menu); any change restarts when the saved resolution differs from the running scale; reads NO.");
REXCVAR_DEFINE_STRING(venom_relaunch_file, "", "Venom/Display",
                      "File holding the launcher command line used by RESTART TO APPLY (set by the launcher).");

REXCVAR_DEFINE_STRING(venom_capture_test_key_file, "", "Venom/Research",
                      "QA: file with '<seq> <key>' fed to the press-to-bind keyboard capture (empty in releases)");
REXCVAR_DEFINE_INT32(venom_settings_accept_code, 302, "Venom/Display",
                     "Key code of A (accept) in the Settings screen's local key handler (UPDATE GAME press)");
REXCVAR_DEFINE_INT32(venom_controller_layout, 0, "Venom/Input",
                     "CONTROLLER LAYOUT row: 0 XBOX, 1 PLAYSTATION (bumpers and triggers swapped), 2 CUSTOM; "
                     "XBOX/PLAYSTATION fill venom_pad_*");

namespace venom_sbs_preview {
constexpr uint32_t kCategory = 200;
constexpr uint32_t kFocusMarkerBase = 5000;
constexpr uint32_t kExitMarker = 4999;
constexpr uint32_t kKeyMarker = 4998;    // v0.1.9: get(4998, keyCode) from the screen's key handler
constexpr uint32_t kPollMarker = 4997;   // v0.1.9: get(4997, 0) -> next row id to redraw (0 none)
constexpr uint32_t kValueMarker = 4996;  // v0.1.9: get(4996, id) -> that row's current value
std::atomic<uint32_t> g_focus_category{0};  // last focused row (any Venom tab)
std::atomic<uint32_t> g_focus_setting{0};
std::atomic<int> g_state{0};
std::atomic<bool> g_focus_seen{false};
std::atomic<int64_t> g_last_slider_ms{0};

inline int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Set(int state, const char* reason, uint32_t category, uint32_t setting) {
  const int previous = g_state.exchange(state);
  if (previous == state) return;
  rex::cvar::SetFlagByName("venom_sbs_preview", std::to_string(state));
  rex::cvar::SetFlagByName("venom_sbs_preview_row", std::to_string(state ? state : -1));
  // Fixed layout of the Settings list (rows 0..5 of DISPLAY at y = 0.2840 + 0.0398 * row of the
  // 16:9 eye image), measured on the in-fight pause Settings screen at 3840x2160 SBS output.
  rex::cvar::SetFlagByName("venom_sbs_preview_row_y",
                           state ? std::to_string(0.2840 + 0.0398 * state) : std::string("-1"));
  REXLOG_INFO("VENOM_SBS_PREVIEW value={} previous={} reason={} category={} setting={} mode={}",
              state, previous, reason, category, setting,
              g_focus_seen.load() ? "focus" : "fallback");
}

inline int StateFor(uint32_t category, uint32_t setting) {
  if (category != kCategory) return 0;
  return setting == 202 ? 1 : setting == 203 ? 2 : 0;
}

// Fallback timer (only while no focus marker has been seen).
void EnsureWatchdog() {
  static std::once_flag once;
  std::call_once(once, [] {
    std::thread([] {
      for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        if (g_focus_seen.load() || g_state.load() == 0) continue;
        if (NowMs() - g_last_slider_ms.load() >= 4000) Set(0, "timeout", kCategory, 0);
      }
    }).detach();
  });
}

// Marker get from the wrapped Settings-movie callbacks. callback_type: the onChangeCallback
// type (0 focus, 1 value/fill), or UINT32_MAX when the overlay passed no third argument.
// Returns true when handled.
bool OnMarker(uint32_t category, uint32_t setting, uint32_t callback_type) {
  if (category == kExitMarker) {
    g_focus_category.store(0);
    g_focus_setting.store(0);
    venom_online_title::GymFocus(0);  // M4
    static const char* const kExit[] = {"screen_exit", "screen_back", "screen_next"};
    Set(0, setting < 3 ? kExit[setting] : "screen_exit", kCategory, setting);
    return true;
  }
  if (category < kFocusMarkerBase || category >= kFocusMarkerBase + 1000) return false;
  const uint32_t real = category - kFocusMarkerBase;
  if (callback_type == 1) return true;  // value change / tab fill: the setter covers changes
  g_focus_category.store(real);
  g_focus_setting.store(setting);
  venom_online_title::GymFocus(venom_online_title::IsGymTab(real) ? int(setting) : 0);  // M4
  static std::atomic_uint logged{0};
  if (!g_focus_seen.exchange(true) || logged.fetch_add(1) < 64) {
    REXLOG_INFO("VENOM_SBS_FOCUS category={} setting={}", real, setting);
  }
  Set(StateFor(real, setting), "focus", real, setting);
  return true;
}

// A DISPLAY setter ran (value change on `setting`).
void OnSetter(uint32_t setting) {
  if (g_focus_seen.load()) {
    // A value change also implies focus on that row (covers a missed highlight).
    Set(StateFor(kCategory, setting), "value", kCategory, setting);
    return;
  }
  const int state = StateFor(kCategory, setting);
  if (state) {
    g_last_slider_ms.store(NowMs());
    EnsureWatchdog();
  }
  Set(state, state ? "value" : "other_row", kCategory, setting);
}
}  // namespace venom_sbs_preview

namespace venom_restart {
constexpr int kExitCode = 75;

inline int RunningScale() {
  int scale = 1;
  const auto text = rex::cvar::GetFlagByName("draw_resolution_scale_x");
  auto [p, ec] = std::from_chars(text.data(), text.data() + text.size(), scale);
  return (ec == std::errc{} && scale >= 1 && scale <= 3) ? scale : 1;
}

// ux-fix: the scale the next start will use (1x while Online is on at the next start).
inline int SavedScale() {
  return venom_online_lock::OnlineNextStart() ? 1 : venom_display_settings::PlayerScale();
}

// ux-fix: every setting that applies at the next start and differs from the running value, as
// prompt text ("" = nothing pending). RESOLUTION (incl. the online 1x lock), BUTTON PICTURES and the
// other restart-only rows (venom_ui_settings), ONLINE (NEXT START). FRAME RATE applies live.
inline std::string PendingText() {
  std::string t;
  auto add = [&](const char* what) { t += t.empty() ? what : std::string(", ") + what; };
  if (SavedScale() != RunningScale()) add("RESOLUTION");
  if (venom_ui_settings::PendingRestartFlag("venom_button_prompts")) add("BUTTON PICTURES");
  if (venom_ui_settings::PendingRestartFlag("venom_true_stereo")) add("3D MODE");
  if (fnc_extra_changed(352)) add("DOWNLOADABLE CONTENT");
  if (fnc_extra_changed(354)) add("DEVELOPER MENU");
  if (fnc_extra_changed(356)) add("TEXTURE MEMORY");
  if (venom_online_title::GymApi() && venom_online_lock::OnlineNextStart() != venom_online_title::Active())
    add(venom_online_lock::OnlineNextStart() ? "ONLINE ON" : "ONLINE OFF");
  return t;
}

// Starts the launcher command from venom_relaunch_file with -RelaunchAfterPid <this pid>; the
// launcher waits for this process to end, then prepares assets and starts the game again (it
// reads venom-display-settings, so the new scale applies). This process then ends with exit
// code 75. The runtime's window-close shutdown does not complete (test runs end it with a forced
// kill), and the DISPLAY settings are already on disk, so the process ends directly after the
// log is flushed.
void Request(const char* via = "row") {
  const int running = RunningScale();
  const int saved = SavedScale();
  const std::string pending = PendingText();
  if (pending.empty()) {
    REXLOG_INFO("VENOM_DISPLAY_RESTART skipped reason=nothing_pending scale={} via={}", running, via);
    return;
  }
  // ux-fix: settings are on disk before the relaunch (the launcher reads them).
  venom_ui_settings::Save();
  venom_display_settings::Save();
  REXLOG_INFO("VENOM_DISPLAY_RESTART requested via={} pending={}", via, pending);
  const std::string file = REXCVAR_GET(venom_relaunch_file);
  std::string command;
  if (!file.empty()) {
    std::ifstream in(std::filesystem::path(file), std::ios::binary);
    std::getline(in, command);
    std::erase(command, '\r');
  }
  if (command.empty()) {
    REXLOG_WARN("VENOM_DISPLAY_RESTART unavailable reason=no_relaunch_command file={} running={} saved={}",
                file, running, saved);
    return;
  }
  command += " -RelaunchAfterPid " + std::to_string(GetCurrentProcessId());
  const int wide_len = MultiByteToWideChar(CP_UTF8, 0, command.data(), int(command.size()), nullptr, 0);
  std::wstring wide(size_t(wide_len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, command.data(), int(command.size()), wide.data(), wide_len);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const DWORD base_flags = CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT;
  std::vector<wchar_t> buffer(wide.begin(), wide.end());
  buffer.push_back(L'\0');
  BOOL ok = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE,
                           base_flags | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &si, &pi);
  if (!ok) {  // breakaway not permitted by the job: start it inside the job instead
    buffer.assign(wide.begin(), wide.end());
    buffer.push_back(L'\0');
    ok = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE, base_flags, nullptr,
                        nullptr, &si, &pi);
  }
  if (!ok) {
    REXLOG_ERROR("VENOM_DISPLAY_RESTART failed reason=create_process error={} command={}",
                 GetLastError(), command);
    return;
  }
  REXLOG_INFO("VENOM_DISPLAY_RESTART relaunch_pid={} running={} saved={} exit_code={} command={}",
              pi.dwProcessId, running, saved, kExitCode, command);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  rex::FlushLogging();
  TerminateProcess(GetCurrentProcess(), kExitCode);
}
}  // namespace venom_restart

// ---------------------------------------------------------------------------
// v019-updater BEGIN: in-game update check / update request (launcher-driven).
//
// The installed launcher (Start-Installed-TU2.ps1) checks GitHub for a newer Venom release in
// the background at start-up and writes the result to the file passed as
// --venom_update_status_file. Format (LF, UTF-8):
//   VENOM_UPDATE_1
//   <state>            up_to_date | available | offline | error | checking | updating
//   <latest version>   e.g. v0.1.9 (empty when unknown)
//   <installed version>
//   <checked UTC, ISO 8601>
//   <one-line message>
// The title polls that file (every 2 s, cheap stat) and publishes:
//   venom_update_status       0 unknown, 1 up to date, 2 update available, 3 no internet,
//                             4 check failed, 5 checking, 6 updating, 7 update ready (read-only
//                             DISPLAY row value)
//   venom_update_status_text  e.g. "UPDATE AVAILABLE V0.1.9" (for a label; upper case)
// --venom_update_file names a file whose line 1 is the launcher's check command and line 2 its
// update command (both written by the launcher per run, like venom_relaunch_file).
// venom_update_request (bool; set to true by the UPDATE tab's UPDATE GAME row, category 240 /
// setting 241, or by --venom_update_request=true): the watcher below sees it within a second,
// resets it to false and runs the check command (hidden, up to 45 s) on a
// worker thread and re-reads the status. v0.1.16 (in-game update): a press while an update is
// available starts the update command with " -StageUpdate" hidden; the game keeps running while the
// launcher downloads, verifies and prepares the new release (status "updating", then "ready").
// The row then reads RESTART TO UPDATE; a press there saves the settings, starts the update command
// with " -RelaunchAfterPid <this pid>" and ends this process with exit code 76 after the log is
// flushed. The launcher waits for this process to end, installs the prepared release (progress
// window; saves and settings are kept) and starts the game again. A prepared release is also
// installed at the next normal start. The cvar is polled every second after a 10 s start-up delay,
// so it reads false again right after a request.
// ---------------------------------------------------------------------------
#include <cctype>

REXCVAR_DEFINE_BOOL(venom_update_request, false, "Venom/Update",
                    "UPDATE row (Display menu): YES checks for a newer Venom release, prepares it "
                    "while the game runs and, once ready, restarts the game to install it; reads NO.");
REXCVAR_DEFINE_INT32(venom_update_status, 0, "Venom/Update",
                     "Update state published by the title from venom_update_status_file: 0 unknown, "
                     "1 up to date, 2 update available, 3 no internet, 4 check failed, 5 checking, "
                     "6 updating, 7 update ready (not a user setting).");
REXCVAR_DEFINE_STRING(venom_update_status_text, "", "Venom/Update",
                      "Update state as display text, e.g. UPDATE AVAILABLE V0.1.9 (published by the title).");
REXCVAR_DEFINE_STRING(venom_update_status_file, "", "Venom/Update",
                      "File with the launcher's latest update-check result (set by the launcher).");
REXCVAR_DEFINE_STRING(venom_update_file, "", "Venom/Update",
                      "File holding the launcher's update-check (line 1) and update (line 2) command "
                      "lines (set by the launcher).");

namespace venom_rows { void MarkDirty(uint32_t id); }

namespace venom_update {
constexpr int kExitCode = 76;
std::atomic<bool> g_busy{false};
// v0.1.9: UPDATE GAME row label index (see the overlay's UPDATE_LABELS).
// v0.1.16: kUpdating = preparing in the background, kReady = prepared, a press restarts to install it.
enum RowState : int { kPressA = 0, kChecking, kUpToDate, kNoConnection, kAvailable, kUpdating, kFailed, kReady };
std::atomic<int> g_row_state{kPressA};
inline void SetRowState(int state) {
  if (g_row_state.exchange(state) != state) {
    REXLOG_INFO("VENOM_UPDATE_ROW state={}", state);
    venom_rows::MarkDirty(241);
  }
}

struct Status {
  int code = 0;
  std::string state;
  std::string latest;
  std::string installed;
  std::string message;
};

inline std::string Upper(std::string text) {
  for (auto& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return text;
}

inline std::vector<std::string> ReadLines(const std::string& file, size_t max_lines) {
  std::vector<std::string> lines;
  if (file.empty()) return lines;
  std::ifstream in(std::filesystem::path(file), std::ios::binary);
  std::string line;
  while (lines.size() < max_lines && std::getline(in, line)) {
    std::erase(line, '\r');
    if (line.size() > 4096) line.resize(4096);
    lines.push_back(line);
  }
  return lines;
}

Status ReadStatus() {
  Status status;
  const auto lines = ReadLines(REXCVAR_GET(venom_update_status_file), 6);
  if (lines.size() < 2 || lines[0] != "VENOM_UPDATE_1") return status;
  status.state = lines[1];
  if (lines.size() > 2) status.latest = lines[2];
  if (lines.size() > 3) status.installed = lines[3];
  if (lines.size() > 5) status.message = lines[5];
  static const std::pair<const char*, int> kStates[] = {
      {"up_to_date", 1}, {"available", 2}, {"offline", 3},
      {"error", 4},      {"checking", 5},  {"updating", 6}, {"ready", 7}};
  for (const auto& [name, code] : kStates) {
    if (status.state == name) status.code = code;
  }
  return status;
}

std::string TextFor(const Status& status) {
  switch (status.code) {
    case 1: return "UP TO DATE " + Upper(status.installed);
    case 2: return "UPDATE AVAILABLE " + Upper(status.latest);
    case 3: return "NO INTERNET";
    case 4: return "UPDATE CHECK FAILED";
    case 5: return "CHECKING FOR UPDATES";
    case 6: return "UPDATING";
    case 7: return "UPDATE READY " + Upper(status.latest);
    default: return "";
  }
}

// Publishes venom_update_status / _text when they change. Returns the status read.
Status Publish(const char* reason) {
  const Status status = ReadStatus();
  static std::mutex mutex;
  static int last_code = -1;
  static std::string last_text;
  const std::string text = TextFor(status);
  std::lock_guard lock(mutex);
  if (last_code != status.code || last_text != text) {
    last_code = status.code;
    last_text = text;
    rex::cvar::SetFlagByName("venom_update_status", std::to_string(status.code));
    rex::cvar::SetFlagByName("venom_update_status_text", text);
    REXLOG_INFO("VENOM_UPDATE_STATUS value={} state={} latest={} installed={} reason={} text=\"{}\"",
                status.code, status.state, status.latest, status.installed, reason, text);
  }
  return status;
}

std::wstring Wide(const std::string& text) {
  const int len = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
  std::wstring wide(size_t(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), len);
  return wide;
}

// Starts `command`; tries to break away from the runtime's job first (the update must outlive
// this process). Returns the process handle (caller closes) or nullptr.
HANDLE Start(const std::string& command, DWORD window_flag, DWORD* pid_out) {
  const DWORD base_flags = CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT | window_flag;
  const std::wstring wide = Wide(command);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> buffer(wide.begin(), wide.end());
  buffer.push_back(L'\0');
  BOOL ok = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE,
                           base_flags | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &si, &pi);
  if (!ok) {  // breakaway not permitted by the job: start it inside the job instead
    buffer.assign(wide.begin(), wide.end());
    buffer.push_back(L'\0');
    ok = CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE, base_flags, nullptr,
                        nullptr, &si, &pi);
  }
  if (!ok) {
    REXLOG_ERROR("VENOM_UPDATE failed reason=create_process error={} command={}", GetLastError(),
                 command);
    return nullptr;
  }
  CloseHandle(pi.hThread);
  if (pid_out) *pid_out = pi.dwProcessId;
  return pi.hProcess;
}

void RunRequest(bool install) {
  const std::string file = REXCVAR_GET(venom_update_file);
  const auto commands = ReadLines(file, 2);
  if (commands.size() < 2 || commands[0].empty() || commands[1].empty()) {
    REXLOG_WARN("VENOM_UPDATE unavailable reason=no_update_command file={}", file);
    SetRowState(kFailed);
    return;
  }
  if (install) {
    const Status status = Publish("install");
    if (status.code == 7) {
      // v0.1.16: prepared: restart now. The launcher installs it before the game starts again.
      SetRowState(kReady);
      venom_ui_settings::Save();
      venom_display_settings::Save();
      const std::string command =
          commands[1] + " -RelaunchAfterPid " + std::to_string(GetCurrentProcessId());
      DWORD relaunch_pid = 0;
      HANDLE relaunch = Start(command, CREATE_NO_WINDOW, &relaunch_pid);
      if (!relaunch) {
        SetRowState(kFailed);
        return;
      }
      CloseHandle(relaunch);
      REXLOG_INFO("VENOM_UPDATE restart_to_install pid={} latest={} installed={} exit_code={} command={}",
                  relaunch_pid, status.latest, status.installed, kExitCode, command);
      rex::FlushLogging();
      TerminateProcess(GetCurrentProcess(), kExitCode);
      return;
    }
    if (status.code == 2) {
      // v0.1.16: prepare the update in the background; the game keeps running.
      SetRowState(kUpdating);
      const std::string command = commands[1] + " -StageUpdate";
      DWORD stage_pid = 0;
      HANDLE stage = Start(command, CREATE_NO_WINDOW, &stage_pid);
      if (!stage) {
        SetRowState(kFailed);
        return;
      }
      REXLOG_INFO("VENOM_UPDATE stage_started pid={} latest={} installed={} command={}", stage_pid,
                  status.latest, status.installed, command);
      const DWORD wait = WaitForSingleObject(stage, 60u * 60u * 1000u);
      DWORD code = 0;
      GetExitCodeProcess(stage, &code);
      CloseHandle(stage);
      const Status after = Publish("stage");
      SetRowState(after.code == 7 ? kReady : after.code == 3 ? kNoConnection
                  : after.code == 1 ? kUpToDate : kFailed);
      REXLOG_INFO("VENOM_UPDATE stage_finished wait={} exit_code={} state={} latest={} message=\"{}\"",
                  wait == WAIT_OBJECT_0 ? "done" : "timeout", code, after.state, after.latest,
                  after.message);
      return;
    }
    // The shown result is stale: check again.
  }
  SetRowState(kChecking);
  // 1) Check now (the start-up check may be old or still running).
  DWORD check_pid = 0;
  if (HANDLE check = Start(commands[0], CREATE_NO_WINDOW, &check_pid)) {
    REXLOG_INFO("VENOM_UPDATE check_started pid={}", check_pid);
    const DWORD wait = WaitForSingleObject(check, 45000);
    DWORD code = 0;
    GetExitCodeProcess(check, &code);
    CloseHandle(check);
    REXLOG_INFO("VENOM_UPDATE check_finished wait={} exit_code={}",
                wait == WAIT_OBJECT_0 ? "done" : "timeout", code);
  }
  const Status status = Publish("request");
  // 2) Show the result; a second press while "NEW VERSION" shows prepares it (v0.1.16).
  SetRowState(status.code == 1 ? kUpToDate : status.code == 2 ? kAvailable : status.code == 7 ? kReady
              : status.code == 3 ? kNoConnection : kFailed);
  REXLOG_INFO("VENOM_UPDATE check_result state={} latest={} installed={} message=\"{}\"", status.state,
              status.latest, status.installed, status.message);
}

// Called from the DISPLAY-row setter and the watcher; never blocks the caller.
void Request(const char* source) {
  if (g_busy.exchange(true)) {
    REXLOG_INFO("VENOM_UPDATE request_ignored reason=busy source={}", source);
    venom_rows::MarkDirty(241);  // redraw the current state (a Left/Right press changed the label)
    return;
  }
  const int row_state = g_row_state.load();
  const bool install = row_state == kAvailable || row_state == kReady;
  REXLOG_INFO("VENOM_UPDATE request source={} action={}", source,
              row_state == kReady ? "restart" : install ? "prepare" : "check");
  if (!install) SetRowState(kChecking);  // immediate feedback
  std::thread([install] {
    RunRequest(install);
    g_busy.store(false);
  }).detach();
}

void WatchLoop() {
  std::this_thread::sleep_for(std::chrono::seconds(10));
  std::filesystem::file_time_type last_write{};
  bool published_once = false;
  for (int tick = 0;; ++tick) {
    if (REXCVAR_GET(venom_update_request)) {
      rex::cvar::SetFlagByName("venom_update_request", "false");
      Request("cvar");
    }
    if (tick % 2 == 0) {
      const std::string file = REXCVAR_GET(venom_update_status_file);
      if (!file.empty()) {
        std::error_code ec;
        const auto write = std::filesystem::last_write_time(std::filesystem::path(file), ec);
        if (!ec && (!published_once || write != last_write)) {
          last_write = write;
          published_once = true;
          // ux-fix r22: a finished start-up check is shown at once, without a press: "up to date" (for a
          // v0.1.13 release the row reads UP TO DATE (V0.1.13); the v0.1.12-online-test build showed TEST
          // BUILD (V0.1.12) - NO UPDATES here). Only from the initial PRESS A TO CHECK state.
          const Status shown = Publish("file");
          // v0.1.16: a release already prepared (status "ready") shows RESTART TO UPDATE the same way.
          if ((shown.code == 1 || shown.code == 7) && !g_busy.load()) {
            const int target = shown.code == 7 ? kReady : kUpToDate;
            int expected = kPressA;
            if (g_row_state.compare_exchange_strong(expected, target)) {
              REXLOG_INFO("VENOM_UPDATE_ROW state={} (start-up check result)", target);
              venom_rows::MarkDirty(241);
            }
          }
        }
      }
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
  }
}

const bool g_watch_started = [] {
  std::thread(&WatchLoop).detach();
  return true;
}();
}  // namespace venom_update
// v019-updater END
// ---------------------------------------------------------------------------


namespace venom_sbs_profile {
// File format shared with sbs_profile.h: "VENOM_SBS_1\n<on|off>\n<behind>\n<front>\n".
// The reader also accepts CRLF line endings (a hand-edited CRLF profile was
// silently rejected by the strict sbs_profile.h parser).
struct Profile {
  bool enabled = false;
  int behind = 5;
  int front = 5;
};

inline std::filesystem::path Path() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->user_data_root() / "venom-sbs-profile" : std::filesystem::path{};
}

inline std::optional<Profile> Parse(std::string text) {
  std::erase(text, '\r');
  std::vector<std::string> lines;
  size_t start = 0;
  for (size_t nl; (nl = text.find('\n', start)) != std::string::npos; start = nl + 1) {
    lines.push_back(text.substr(start, nl - start));
  }
  if (start < text.size()) lines.push_back(text.substr(start));
  if (lines.size() < 4 || lines[0] != "VENOM_SBS_1") return std::nullopt;
  if (lines[1] != "on" && lines[1] != "off") return std::nullopt;
  auto step = [](const std::string& s) -> std::optional<int> {
    int v{};
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size() || v < 0 || v > 10) return std::nullopt;
    return v;
  };
  auto behind = step(lines[2]);
  auto front = step(lines[3]);
  if (!behind || !front) return std::nullopt;
  return Profile{lines[1] == "on", *behind, *front};
}

inline void Save() {
  const auto path = Path();
  if (path.empty()) return;
  const std::string text = std::string("VENOM_SBS_1\n") +
                           (REXCVAR_GET(venom_sbs_output) ? "on\n" : "off\n") +
                           std::to_string(REXCVAR_GET(venom_sbs_behind)) + "\n" +
                           std::to_string(REXCVAR_GET(venom_sbs_front)) + "\n";
  auto temp = path;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
    if (!out) return;
  }
  std::error_code ec;
  std::filesystem::rename(temp, path, ec);  // replaces existing on Windows (MoveFileEx)
  REXLOG_INFO("VENOM_SBS_PROFILE saved={} path={}", !ec, path.string());
}

inline void PublishRenderState() {
  const int behind = std::clamp(REXCVAR_GET(venom_sbs_behind), 0, 10);
  const int front = std::clamp(REXCVAR_GET(venom_sbs_front), 0, 10);
  const uint32_t packed =
      REXCVAR_GET(venom_sbs_output) ? (1u | uint32_t(behind) << 4 | uint32_t(front) << 8) : 0u;
  const bool ok = rex::cvar::SetFlagByName("venom_sbs_render_state", std::to_string(packed));
  REXLOG_INFO("VENOM_SBS_RENDER_STATE value={} on={} behind={} front={} saved={}", packed,
              REXCVAR_GET(venom_sbs_output), behind, front, ok);
}

// Load once, the first time the Display menu asks for an SBS control (the
// runtime and user_data_root exist by then). Values set on the command line
// win over the file, matching the cvar source priority rules.
void EnsureLoaded() {
  venom_display_settings::EnsureLoaded();
  static std::once_flag once;
  std::call_once(once, [] {
    const auto path = Path();
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    if (const auto p = in ? Parse(text) : std::nullopt) {
      using rex::cvar::Source;
      if (rex::cvar::GetFlagSource("venom_sbs_output") < Source::kCommandLine)
        rex::cvar::SetFlagByName("venom_sbs_output", p->enabled ? "true" : "false");
      if (rex::cvar::GetFlagSource("venom_sbs_behind") < Source::kCommandLine)
        rex::cvar::SetFlagByName("venom_sbs_behind", std::to_string(p->behind));
      if (rex::cvar::GetFlagSource("venom_sbs_front") < Source::kCommandLine)
        rex::cvar::SetFlagByName("venom_sbs_front", std::to_string(p->front));
      REXLOG_INFO("VENOM_SBS_PROFILE loaded on={} behind={} front={}", p->enabled, p->behind, p->front);
    } else {
      REXLOG_INFO("VENOM_SBS_PROFILE not loaded path={} (missing or invalid)", path.string());
    }
    for (const char* name : {"venom_sbs_output", "venom_sbs_behind", "venom_sbs_front"}) {
      rex::cvar::RegisterChangeCallback(name, [](std::string_view, std::string_view) {
        Save();
        PublishRenderState();
      });
    }
    PublishRenderState();
  });
}
}  // namespace venom_sbs_profile

extern "C" {
void __imp__sub_82DBA438(PPCContext&, uint8_t*);
void __imp__sub_82DBA5E0(PPCContext&, uint8_t*);
void __imp__sub_82DDDFC0(PPCContext&, uint8_t*);
}

// ---------------------------------------------------------------------------
// v0.1.9 settings rows: dirty-row queue (live label refresh), controller bindings, keyboard rows.
// ---------------------------------------------------------------------------
namespace venom_rows {
std::mutex g_dirty_mutex;
std::vector<uint32_t> g_dirty;
void MarkDirty(uint32_t id) {
  std::lock_guard lock(g_dirty_mutex);
  if (std::find(g_dirty.begin(), g_dirty.end(), id) == g_dirty.end()) g_dirty.push_back(id);
}
uint32_t PopDirty() {
  std::lock_guard lock(g_dirty_mutex);
  if (g_dirty.empty()) return 0;
  const uint32_t id = g_dirty.front();
  g_dirty.erase(g_dirty.begin());
  return id;
}

// Controller bindings: game input i (row 251 + i) <- physical button venom_pad_<i> (0..9).
constexpr const char* kPadFlags[10] = {"venom_pad_a",  "venom_pad_b",  "venom_pad_x", "venom_pad_y",
                                       "venom_pad_lb", "venom_pad_rb", "venom_pad_lt", "venom_pad_rt",
                                       "venom_pad_l3", "venom_pad_r3"};
constexpr uint32_t kPadFirstRow = 251;
constexpr int kPresets[2][10] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9},   // XBOX (stock)
                                 {0, 1, 2, 3, 6, 7, 4, 5, 8, 9}};  // PLAYSTATION: bumpers <-> triggers
int PadGet(int i) {
  int v = i;
  const auto text = rex::cvar::GetFlagByName(kPadFlags[i]);
  std::from_chars(text.data(), text.data() + text.size(), v);
  return (v >= 0 && v <= 9) ? v : i;
}
void PadSetAll(const int* map, const char* reason) {
  for (int i = 0; i < 10; ++i) rex::cvar::SetFlagByName(kPadFlags[i], std::to_string(map[i]));
  for (int i = 0; i < 10; ++i) MarkDirty(kPadFirstRow + i);
  REXLOG_INFO("VENOM_PAD_BINDINGS_SET reason={} a={} b={} x={} y={} lb={} rb={} lt={} rt={} l3={} r3={}",
              reason, map[0], map[1], map[2], map[3], map[4], map[5], map[6], map[7], map[8], map[9]);
}
// The bindings always stay a permutation (every game input on exactly one physical button, no
// button driving two inputs), so A and B can never be lost or doubled: picking a button that
// another input uses swaps the two.
void PadBind(int input, int physical) {
  int map[10];
  for (int i = 0; i < 10; ++i) map[i] = PadGet(i);
  for (int i = 0; i < 10; ++i) {
    if (i != input && map[i] == physical) map[i] = map[input];
  }
  map[input] = physical;
  PadSetAll(map, "row");
  rex::cvar::SetFlagByName("venom_controller_layout", "2");
  MarkDirty(234);
}
void Layout(int layout) {
  rex::cvar::SetFlagByName("venom_controller_layout", std::to_string(layout));
  if (layout == 0 || layout == 1) PadSetAll(kPresets[layout], layout ? "playstation" : "xbox");
  MarkDirty(234);
}

// Keyboard rows (261 + i): one per keyboard.txt control; labels = kKeys (index), 0 NONE, last OTHER.
struct KeyControl { const char* name; const char* default_key; };
constexpr KeyControl kKeyControls[] = {
    {"a", "Enter"}, {"b", "Backspace"}, {"x", "R"}, {"y", "F"}, {"lb", "Q"}, {"rb", "E"},
    {"lt", "Shift"}, {"rt", "Space"}, {"start", "Esc"}, {"back", "Tab"}, {"ls_press", "C"},
    {"rs_press", "V"}, {"dpad_up", "Up"}, {"dpad_down", "Down"}, {"dpad_left", "Left"},
    {"dpad_right", "Right"}, {"ls_up", "W"}, {"ls_down", "S"}, {"ls_left", "A"}, {"ls_right", "D"},
    {"ls_up_left", "none"}, {"ls_up_right", "none"}, {"ls_down_left", "none"}, {"ls_down_right", "none"},
    {"rs_up", "I"}, {"rs_down", "K"}, {"rs_left", "J"}, {"rs_right", "L"}, {"rs_up_left", "U"},
    {"rs_up_right", "O"}, {"rs_down_left", "none"}, {"rs_down_right", "none"}};
constexpr uint32_t kKeyFirstRow = 261;
constexpr uint32_t kKeyRows = sizeof(kKeyControls) / sizeof(kKeyControls[0]);
// keyboard.txt key names in the order of the overlay's KEY_LABELS (F1/F2 are taken by the game).
constexpr const char* kKeys[] = {
    "none", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R",
    "S", "T", "U", "V", "W", "X", "Y", "Z", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "Up",
    "Down", "Left", "Right", "Space", "Enter", "Backspace", "Tab", "Esc", "Shift", "Ctrl", "Alt", "F3",
    "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12"};
constexpr uint32_t kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);
constexpr uint32_t kKeyOther = kKeyCount;  // label "OTHER": a key not in the list (or several keys)

std::string Lower(std::string s) {
  for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string Trim(const std::string& s) {
  const auto b = s.find_first_not_of(" \t");
  if (b == std::string::npos) return {};
  return s.substr(b, s.find_last_not_of(" \t") - b + 1);
}
uint32_t KeyIndex(std::string name) {
  name = Lower(Trim(name));
  if (name == "escape") name = "esc";
  if (name == "return") name = "enter";
  if (name == "control") name = "ctrl";
  for (uint32_t i = 0; i < kKeyCount; ++i) {
    if (Lower(kKeys[i]) == name) return i;
  }
  return kKeyOther;
}
std::filesystem::path KeyboardPath() {
  const auto configured = rex::cvar::GetFlagByName("venom_keyboard_file");
  if (!configured.empty()) return std::filesystem::path(configured);
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->user_data_root() / "keyboard.txt" : std::filesystem::path{};
}
std::vector<std::string> ReadKeyboardLines() {
  std::vector<std::string> lines;
  std::ifstream in(KeyboardPath(), std::ios::binary);
  std::string line;
  while (std::getline(in, line)) {
    std::erase(line, '\r');
    lines.push_back(line);
  }
  return lines;
}
// Index of the control's (first) key in keyboard.txt; the default when the file has no line for it.
uint32_t KeyGet(uint32_t row) {
  const auto& c = kKeyControls[row];
  for (const auto& line : ReadKeyboardLines()) {
    const auto body = line.substr(0, line.find('#'));
    const auto eq = body.find('=');
    if (eq == std::string::npos || Lower(Trim(body.substr(0, eq))) != c.name) continue;
    const auto keys = Trim(body.substr(eq + 1));
    if (keys.find(',') != std::string::npos) return kKeyOther;
    return KeyIndex(keys);
  }
  return KeyIndex(c.default_key);
}
// Guard: A, B and Start keep a key (menus stay reachable from the keyboard); OTHER is display-only.
bool KeySet(uint32_t row, uint32_t index) {
  const auto& c = kKeyControls[row];
  if (index >= kKeyCount) return false;
  if (index == 0 && (std::strcmp(c.name, "a") == 0 || std::strcmp(c.name, "b") == 0 ||
                     std::strcmp(c.name, "start") == 0)) {
    REXLOG_INFO("VENOM_KEYBOARD_ROW refused control={} key=none (must stay bound)", c.name);
    return false;
  }
  const auto path = KeyboardPath();
  if (path.empty()) return false;
  auto lines = ReadKeyboardLines();
  const std::string entry = std::string(c.name) + " = " + kKeys[index];
  bool replaced = false;
  for (auto& line : lines) {
    const auto hash = line.find('#');
    const auto body = line.substr(0, hash);
    const auto eq = body.find('=');
    if (eq == std::string::npos || Lower(Trim(body.substr(0, eq))) != c.name) continue;
    std::string padded = entry;
    if (hash != std::string::npos) {
      while (padded.size() < 28) padded += ' ';
      padded += line.substr(hash);
    }
    line = padded;
    replaced = true;
    break;
  }
  if (!replaced) lines.push_back(entry);
  std::string text;
  for (const auto& line : lines) text += line + "\n";
  auto temp = path;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
    if (!out) return false;
  }
  std::error_code ec;
  std::filesystem::rename(temp, path, ec);
  REXLOG_INFO("VENOM_KEYBOARD_ROW control={} key={} saved={} path={}", c.name, kKeys[index], !ec,
              path.string());
  return !ec;
}

// ---- v0.1.9 press-to-bind --------------------------------------------------------------------
constexpr uint32_t kResetRow = 293;
constexpr uint32_t kPadCaptureLabel = 10;   // "PRESS A BUTTON..." (overlay PAD_LABELS + 1)
constexpr uint32_t kKeyCaptureLabel = 60;   // "PRESS A KEY..."    (overlay KEY_LABELS + 1)
enum CaptureKind : int { kNone = 0, kPad = 1, kKey = 2 };
std::atomic<int> g_capture{kNone};
std::atomic<uint32_t> g_capture_row{0};
std::atomic<int64_t> g_capture_ms{0};
std::atomic<bool> g_reset_done{false};
inline int64_t SteadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline bool IsPadRow(uint32_t id) { return id >= kPadFirstRow && id < kPadFirstRow + 10; }
inline bool IsKeyRow(uint32_t id) { return id >= kKeyFirstRow && id < kKeyFirstRow + kKeyRows; }
// Row order of the Venom tabs (must match the overlay's TABS).
uint32_t FocusedRowIndex() {
  static const std::vector<uint32_t> display = {201, 202, 203, 204, 205, 208, 211, 213, 215, 212, 207, 206};
  static const std::vector<uint32_t> camera = {221, 222, 223, 224, 225, 226, 227, 228, 229};
  static const std::vector<uint32_t> extras = {351, 352, 353, 354, 355, 356};
  static const std::vector<uint32_t> input = [] {
    std::vector<uint32_t> v{234};
    for (uint32_t i = 0; i < 10; ++i) v.push_back(251 + i);
    v.push_back(231);
    v.push_back(235);
    v.push_back(236);
    v.push_back(232);
    for (uint32_t i = 0; i < 32; ++i) v.push_back(261 + i);
    v.push_back(233);
    v.push_back(293);
    return v;
  }();
  const uint32_t cat = venom_sbs_preview::g_focus_category.load();
  const uint32_t row = venom_sbs_preview::g_focus_setting.load();
  std::vector<uint32_t> gym_rows;  // M4: the rows the movie lists for the current mask
  if (venom_online_title::IsGymTab(cat)) gym_rows = venom_online_title::VenomGymRows(cat, venom_online_title::GymVariant(int(cat)));
  const auto* order = cat == 200 ? &display : cat == 220 ? &camera : cat == 230 ? &input : cat == 350 ? &extras
                    : venom_online_title::IsGymTab(cat) ? &gym_rows : nullptr;
  if (!order) return 0;
  const auto it = std::find(order->begin(), order->end(), row);
  if (it == order->end()) return 0u;
  // v0.1.11: the overlay lists BEHIND SCREEN / IN FRONT OF SCREEN (202, 203) only while
  // SIDE-BY-SIDE 3D is ON; with SBS off every DISPLAY row after them sits two rows higher.
  const uint32_t index = uint32_t(it - order->begin());
  if (cat == 200 && !REXCVAR_GET(venom_sbs_output) && index > 2) return index - 2;
  return index;
}
bool Capturing(uint32_t id) { return g_capture.load() != kNone && g_capture_row.load() == id; }

void StartCapture(uint32_t id, const char* source) {
  if (g_capture.load() != kNone) return;
  if (!IsPadRow(id) && !IsKeyRow(id)) return;
  g_capture_row.store(id);
  g_capture_ms.store(SteadyMs());
  g_capture.store(IsPadRow(id) ? kPad : kKey);
  REXLOG_INFO("VENOM_BIND capture_start row={} kind={} source={}", id, IsPadRow(id) ? "pad" : "key", source);
  MarkDirty(id);
}
std::atomic<bool> g_drain{false};
void EndCapture(const char* result) {
  const uint32_t id = g_capture_row.load();
  g_drain.store(true);
  g_capture.store(kNone);
  REXLOG_INFO("VENOM_BIND capture_end row={} result={}", id, result);
  MarkDirty(id);
}

// Keyboard: swap when the key is already used by another control (keeps every key on one control).
void KeyBindSwap(uint32_t row, uint32_t index) {
  const uint32_t old = KeyGet(row);
  if (index == old) return;
  for (uint32_t r = 0; r < kKeyRows; ++r) {
    if (r != row && KeyGet(r) == index && index != 0) {
      if (old < kKeyCount) {
        KeySet(r, old);
        MarkDirty(kKeyFirstRow + r);
        REXLOG_INFO("VENOM_BIND swap control={} key={}", kKeyControls[r].name, kKeys[old]);
      }
      break;
    }
  }
  KeySet(row, index);
}

void ResetDefaults() {
  Layout(0);
  for (uint32_t r = 0; r < kKeyRows; ++r) {
    const uint32_t def = KeyIndex(kKeyControls[r].default_key);
    if (KeyGet(r) != def) KeySet(r, def);
    MarkDirty(kKeyFirstRow + r);
  }
  venom_ui_settings::Save();
  g_reset_done.store(true);
  MarkDirty(kResetRow);
  REXLOG_INFO("VENOM_BIND reset_defaults");
}

// Keys the capture can bind (index into kKeys) and their virtual-key codes.
struct VkKey { int vk; uint32_t index; };
const std::vector<VkKey>& CaptureKeys() {
  static const std::vector<VkKey> keys = [] {
    std::vector<VkKey> v;
    for (int c = 'A'; c <= 'Z'; ++c) v.push_back({c, uint32_t(1 + c - 'A')});
    for (int d = 0; d <= 9; ++d) v.push_back({'0' + d, uint32_t(27 + d)});
    const std::pair<int, uint32_t> named[] = {{VK_UP, 37}, {VK_DOWN, 38}, {VK_LEFT, 39}, {VK_RIGHT, 40},
                                              {VK_SPACE, 41}, {VK_RETURN, 42}, {VK_BACK, 43}, {VK_TAB, 44},
                                              {VK_SHIFT, 46}, {VK_CONTROL, 47}, {VK_MENU, 48}};
    for (const auto& [vk, i] : named) v.push_back({vk, i});
    for (int n = 3; n <= 12; ++n) v.push_back({VK_F1 + n - 1, uint32_t(49 + n - 3)});
    return v;
  }();
  return keys;
}
bool GameForeground() {
  HWND fg = GetForegroundWindow();
  DWORD pid = 0;
  if (fg) GetWindowThreadProcessId(fg, &pid);
  return pid == GetCurrentProcessId();
}
// QA: venom_capture_test_key_file holds "<seq> <key name>" (a key press for the capture; the test
// driver cannot give the game window keyboard focus). Empty in releases.
uint32_t TestKey() {
  static uint32_t last_seq = 0;
  const auto file = rex::cvar::GetFlagByName("venom_capture_test_key_file");
  if (file.empty()) return kKeyOther;
  std::ifstream in{std::filesystem::path(file)};
  uint32_t seq = 0;
  std::string name;
  if (!(in >> seq >> name) || seq <= last_seq) return kKeyOther;
  last_seq = seq;
  if (Lower(name) == "esc") return 1000;  // cancel
  return KeyIndex(name);
}

// Physical button index (0 A .. 9 R3) of a game-visible input index, through the permutation.
int PhysicalOf(int game_input) { return PadGet(game_input); }

void OnPadPoll(PPCContext& ctx, uint8_t* base) {
  if (ctx.r26.u32 != 0) return;
  static constexpr uint16_t kBit[10] = {0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0, 0, 0x0040, 0x0080};
  uint8_t* w1 = base + ctx.r1.u32 + 100;
  uint8_t* w2 = base + ctx.r1.u32 + 212;
  const uint16_t buttons = uint16_t((w1[0] << 8 | w1[1]) | (w2[0] << 8 | w2[1]));
  const uint8_t lt = std::max(w1[2], w2[2]), rt = std::max(w1[3], w2[3]);
  bool down[10];
  for (int i = 0; i < 10; ++i) down[i] = (i == 6) ? lt > 30 : (i == 7) ? rt > 30 : (buttons & kBit[i]) != 0;
  const bool any_pad = buttons != 0 || lt > 30 || rt > 30;
  static bool was_a = false;
  const bool a = down[0];
  const bool a_edge = a && !was_a;
  was_a = a;
  // After a capture ends, keep the game blind until every input is released (no leftover press).
  static bool drain = false;
  static int64_t drain_ms = 0;
  if (g_drain.exchange(false)) { drain = true; drain_ms = SteadyMs(); }
  if (drain) {
    w1[0] = w1[1] = w2[0] = w2[1] = 0;
    w1[2] = w1[3] = w2[2] = w2[3] = 0;
    if (!any_pad) { if (SteadyMs() - drain_ms > 250) drain = false; } else { drain_ms = SteadyMs(); }
    was_a = true;  // a held A must not start a new capture
    return;
  }
  const int capture = g_capture.load();
  if (capture == kNone) {
    // X (video calibration), B (back) and Start leave the Settings list: forget the highlighted row so a
    // later A on another screen never starts a capture (the row is known again on the next highlight).
    static uint16_t was_leave = 0;
    const uint16_t leave = uint16_t(buttons & 0x6010);
    if (leave & ~was_leave) {
      venom_sbs_preview::g_focus_category.store(0);
      venom_sbs_preview::g_focus_setting.store(0);
    }
    was_leave = leave;
    if (!a_edge) return;
    const uint32_t cat = venom_sbs_preview::g_focus_category.load();
    const uint32_t row = venom_sbs_preview::g_focus_setting.load();
    if (cat == 230 && (IsPadRow(row) || IsKeyRow(row))) {
      StartCapture(row, "a");
    } else if (cat == 230 && row == kResetRow) {
      ResetDefaults();
    } else if (cat == 240 && row == 241) {
      venom_update::Request("a");
    } else if (venom_online_title::IsGymTab(cat) && venom_online_title::IsGymPressRow(row)) {
      venom_online_title::GymRowSet(int(row), venom_online_title::kGymPress);  // M4
      venom_rows::MarkDirty(row);
    } else {
      return;
    }
    // the game never sees this A
    w1[0] = w1[1] = w2[0] = w2[1] = 0;
    return;
  }
  // Capturing: the game sees nothing.
  w1[0] = w1[1] = w2[0] = w2[1] = 0;
  w1[2] = w1[3] = w2[2] = w2[3] = 0;
  static bool armed = false;
  static int64_t armed_for = 0;
  const int64_t started = g_capture_ms.load();
  if (armed_for != started) {  // a new capture: wait until every input is released
    armed_for = started;
    armed = false;
  }
  bool any_key = false;
  const bool fg = GameForeground();
  if (fg) {
    for (const auto& k : CaptureKeys()) any_key = any_key || (GetAsyncKeyState(k.vk) & 0x8000);
    any_key = any_key || (GetAsyncKeyState(VK_ESCAPE) & 0x8000);
  }
  static int64_t quiet_since = 0;
  if (!armed) {  // armed after every input has been released for 250 ms (the starting press is ignored)
    if (any_pad || any_key) quiet_since = 0;
    else if (!quiet_since) quiet_since = SteadyMs();
    if (quiet_since && SteadyMs() - quiet_since > 250) armed = true;
    else if (SteadyMs() - started > 5000) EndCapture("timeout");
    return;
  }
  if (SteadyMs() - started > 5000) {
    EndCapture("timeout");
    return;
  }
  const uint32_t row = g_capture_row.load();
  if (buttons & 0x0020) {  // Back cancels
    EndCapture("cancel_back");
    return;
  }
  if (capture == kPad) {
    for (int g = 0; g < 10; ++g) {
      if (!down[g]) continue;
      const int physical = PhysicalOf(g);
      PadBind(int(row - kPadFirstRow), physical);
      venom_ui_settings::Save();
      REXLOG_INFO("VENOM_BIND pad row={} physical={}", row, physical);
      EndCapture("bound");
      return;
    }
    return;
  }
  // keyboard capture
  uint32_t key = kKeyOther;
  if (fg && (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) key = 1000;
  if (key == kKeyOther && fg) {
    for (const auto& k : CaptureKeys()) {
      if (GetAsyncKeyState(k.vk) & 0x8000) { key = k.index; break; }
    }
  }
  if (key == kKeyOther) key = TestKey();
  if (key == 1000) {
    EndCapture("cancel_esc");
    return;
  }
  if (key < kKeyCount) {
    KeyBindSwap(row - kKeyFirstRow, key);
    REXLOG_INFO("VENOM_BIND key row={} key={}", row, kKeys[key]);
    EndCapture("bound");
  }
}
}  // namespace venom_rows

// ---------------------------------------------------------------------------
// ux-fix (2026-11-30): Venom Online in-game flow.
//  - venom_online_lock: RESOLUTION shows 1X and is locked while Online is on now or at the next start.
//  - venom_ui::FilterPad: at every input poll (user 0) the pad words go to the runtime's popups
//    first (VenomUi_Pad); while a popup is open the game gets neutral input, while the
//    hold-to-restart prompt shows the game does not see Y.
//  - venom_ui watcher (100 ms): rows changed by popups (the first-time notice), the restart
//    question after ONLINE (NEXT START) changes, the hold-to-restart prompt in the Settings screen
//    (any next-start setting that differs from the running value), and the restart itself
//    (RESTART NOW or a completed 1.5 s hold) through venom_restart::Request: settings saved, then
//    the launcher command line from venom_relaunch_file (the same path as RESTART TO APPLY and
//    UPDATE GAME, so -StockFeBigPath, the window mode and -NoUpdateCheck are kept).
// ---------------------------------------------------------------------------

namespace venom_online_lock {
bool OnlineNextStart() { return venom_online_title::GymApi() && venom_online_title::GymRowValue(301) != 0; }
bool Locked() { return venom_online_title::Active() || OnlineNextStart(); }
}  // namespace venom_online_lock

namespace venom_ui {
std::string RestartText(bool next_online) {
  const int player = venom_display_settings::PlayerScale();
  std::string t;
  if (next_online) {
    t = "Online starts after a restart.\n\n"
        "DISPLAY > RESOLUTION is set to 1X while Online is on";
    t += player > 1 ? "\n(your " + std::to_string(player) + "X comes back when you turn Online off)." : std::string(".");
  } else {
    t = "Online stops after a restart.";
    if (player > 1) t += "\n\nDISPLAY > RESOLUTION goes back to your " + std::to_string(player) + "X.";
  }
  t += "\n\nRestart now? (LATER: hold Y in Settings to restart.)";
  return t;
}

void OnOnlineRowChanged(const char* via) {
  venom_ui_settings::Save();  // venom_online= for the next start (only true after the notice)
  const bool next = venom_online_lock::OnlineNextStart();
  const bool now = venom_online_title::Active();
  REXLOG_INFO("VENOM_ONLINE_SWITCH via={} next_start={} running={}", via, next, now);
  venom_rows::MarkDirty(205);
  if (next != now) venom_online_title::UiShowRestart(RestartText(next).c_str());
}

std::string YLabel() {
  std::string t = "Y";
  if (rex::cvar::GetFlagByName("venom_keyboard") != "0") {
    const uint32_t k = venom_rows::KeyGet(3);  // keyboard key of the Y input (keyboard.txt "y")
    if (k > 0 && k < venom_rows::kKeyCount) t += std::string(" (KEY ") + venom_rows::kKeys[k] + ")";
  }
  for (auto& c : t) c = char(std::toupper(static_cast<unsigned char>(c)));
  return t;
}

void Watch() {
  bool shown = false;
  std::string shown_text;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    while (const int row = venom_online_title::GymDirty()) {
      venom_rows::MarkDirty(uint32_t(row));
      if (row == 301) OnOnlineRowChanged("popup");
    }
    const uint32_t cat = venom_sbs_preview::g_focus_category.load();
    std::string pending;
    if (cat >= 200 && cat < 400) pending = venom_restart::PendingText();  // Venom tabs of Settings
    const bool visible = !pending.empty();
    const std::string text = visible ? "HOLD " + YLabel() + " TO RESTART   -   " + pending : std::string();
    if (visible != shown || text != shown_text) {
      venom_online_title::UiSetPrompt(visible ? 1 : 0, text.c_str());
      shown = visible;
      shown_text = text;
    }
    if (const int k = venom_online_title::UiTakeRestart()) venom_restart::Request(k == 1 ? "restart_now" : "hold");
  }
}

void Start() {
  static std::once_flag once;
  std::call_once(once, [] { std::thread(Watch).detach(); });
}

void FilterPad(PPCContext& ctx, uint8_t* base) {
  if (ctx.r26.u32 != 0) return;
  Start();
  uint8_t* first = base + ctx.r1.u32 + 100;   // XINPUT_GAMEPAD of the first poll
  uint8_t* second = base + ctx.r1.u32 + 212;  // and of the second (any-device) poll
  const uint16_t buttons = __builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(first));
  const int16_t lx = int16_t(__builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(first + 4)));
  const int16_t ly = int16_t(__builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(first + 6)));
  const int r = venom_online_title::UiPad(buttons, lx, ly);
  if (r == 1) {
    std::memset(first, 0, 12);
    std::memset(second, 0, 12);
  } else if (r == 2 || r == 3) {  // 2: Y measures the hold; 3: a short Y tap replayed for the screen
    for (uint8_t* p : {first, second}) {
      uint16_t b = __builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(p)) & ~uint16_t(0x8000u);
      if (r == 3) b |= 0x8000u;
      *reinterpret_cast<volatile uint16_t*>(p) = __builtin_bswap16(b);
    }
  }
}
}  // namespace venom_ui

// ---------------------------------------------------------------------------
// ux-fix (2026-11-30): the main menu's "Xbox LIVE" entry reads ONLINE.
// The main-menu items come from the mainMenuItems Apt movie embedded in the TU2 image (refpack
// stream at image offset 0x10846C0: buildTollboothMenuItem -> name "TXT_XBOX_LIVE", MenuCallback
// gotoOnlineHub); mainmenunew.big's AddMenu shows ltxt(item.name), and ltxt (main.big) calls the
// native ION_Localization.LocalizeString. That native is sub_82E68C08 (registered by sub_82E692A0:
// sub_825C8E30(0x82E68C08), then sub_825D0F98 with the name 0x82218B08 "LocalizeString"): it reads
// argument 0 with sub_824C64B8, localizes it and returns a new Apt string (sub_82EAA860 ->
// sub_825BFCA8(string, text)). The hook below lets it run, then, for the id TXT_XBOX_LIVE only,
// assigns "ONLINE" (the image's own read-only "ONLINE" at 0x8220ACB4) to the returned string.
// Choosing the entry with Online off reaches XamShowSigninUI(.., 2) in the runtime, which shows
// the Venom first-time notice / restart question (venom_online_gyms.cpp OfflineSigninRequested).
// ---------------------------------------------------------------------------

REXCVAR_DEFINE_BOOL(venom_online_menu_label, true, "Venom/Online",
                    "Main menu: show the Xbox LIVE entry as ONLINE (Venom Online)");

// ux-fix r2 (2026-11-30, in-game result claude-r1): choosing ONLINE with Online off reaches the
// sign-in UI as XamShowSigninUI(1, 0) from the OSDK login (sub_828AA848, through the import thunk
// sub_82C65070; NetConn's own call sub_826FFD50 uses flags 2), so the runtime's flags-2 gate never
// fired and the stock "You must be signed in to Xbox LIVE and the EA servers" message followed.
// With Online off, any sign-in UI request now goes to Venom (all of them are online features):
// the runtime's OfflineSigninRequested() shows the first-time notice, or turns Online on for the
// next start when it was accepted before, then the title's restart question; the game's sign-in
// UI notifications are sent once those popups are closed.
// VENOM_ONLINE_SIGNIN_MODE (environment, test aid; no cvar so the fight digest is unchanged):
//   unset / 0: report success, notifications after the popups (default);
//   1: report the sign-in UI as cancelled at once (ERROR_CANCELLED), notifications after the popups;
//   2: off (stock behaviour: the runtime's sign-in UI stub).
//
// Legacy Mode also signs in on the way in, to look for purchased XP packs. That is not a wish to play
// online, so it gets the game's own answer (not connected) and Online stays as the player set it.
// Both requests look the same here (same caller and flags); the game mode tells them apart. The FE
// manager (sub_82D00F88 returns *0x83061020) has the mode object at +16, whose +8 is 1 in Legacy Mode.
extern "C" void __imp__sub_82C65070(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82C65070(PPCContext& __restrict ctx, uint8_t* base) {
  static const int mode = [] {
    char v[8] = {};
    return GetEnvironmentVariableA("VENOM_ONLINE_SIGNIN_MODE", v, sizeof(v)) ? std::atoi(v) : 0;
  }();
  using OfflineSigninFn = bool (*)();
  static const OfflineSigninFn offline_signin = venom_online_title::RuntimeFn<OfflineSigninFn>(
      "?OfflineSigninRequested@venom_online@xam@kernel@rex@@YA_NXZ");
  static std::atomic_uint logged{0};
  const auto manager = ReadSettingsWord(base, 0x83061020);
  const auto mode_object = manager && *manager ? ReadSettingsWord(base, *manager + 16) : manager;
  const auto game_mode = mode_object && *mode_object ? ReadSettingsWord(base, *mode_object + 8) : mode_object;
  const bool legacy = mode_object && *mode_object && game_mode && *game_mode == 1;
  const bool venom = mode != 2 && !legacy && REXCVAR_GET(venom_online_menu_label) && offline_signin &&
                     !venom_online_title::Active();
  if (logged.fetch_add(1) < 16)
    REXLOG_INFO("VENOM_ONLINE_SIGNIN_UI users={} flags={:#x} lr={:08x} online={} venom_flow={} mode={} game_mode={}", ctx.r3.u32,
                ctx.r4.u32, uint32_t(ctx.lr), venom_online_title::Active(), venom, mode,
                mode_object && *mode_object && game_mode ? int(*game_mode) : -1);
  if (venom && offline_signin()) {
    ctx.r3.u64 = mode == 1 ? 1223u /* ERROR_CANCELLED */ : 0u;
    return;
  }
  __imp__sub_82C65070(ctx, base);
}
// ux-fix r16 (2026-11-30, UX15 result: HEAD-TO-HEAD crashed at once, read of guest 0 in
// sub_828A3D28 <- sub_829A7FA0 <- Apt native sub_8299A230). The OSDK settings code never checks a
// lookup: a setting group's vf20 (sub_828A3D28) takes a view by name (vf56) and then, for every
// setting of the group, that view's entry (view vf28) and calls methods on both; the settings
// adaptor natives (vtable 0x82113938: SetContext sub_829A7FA0, GetAll sub_829A8060, GetSetting
// sub_829A8148, SetSetting sub_829A8870, Persist sub_829A88C8, global set sub_829A8A40) do the
// same with the group/view of the current context (+24/+28), which stay null when the screen named
// a group the server did not send (O_SG_SYSS "DEF" for the club warning, for example) or are left
// from an earlier screen. EA's servers always had every group, view and entry; Venom's embedded
// server sends a fixed tree, and the client also builds a local MUPSET group of its own
// (sub_828FC570) that has no views besides its default one. These guards make a missing group,
// view, setting or entry a no-op (logged as VENOM_OSDK_GUARD) instead of a crash; when everything
// is present the original function runs unchanged.
namespace venom_osdk_guard {
uint32_t Word(uint8_t* base, uint32_t address) {
  const auto w = ReadSettingsWord(base, address);
  return w ? *w : 0u;
}

bool CodeAddress(uint32_t fn) {
  return fn && !(fn & 3u) && fn >= REX_CODE_BASE && fn - REX_CODE_BASE < REX_CODE_SIZE;
}

uint32_t CallAt(PPCContext& ctx, uint8_t* base, uint32_t fn, uint32_t r3, uint32_t r4,
                uint32_t r5 = 0) {
  if (!CodeAddress(fn)) return 0;
  auto* f = REX_LOOKUP_FUNC(base, fn);
  if (!f) return 0;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = int64_t(int32_t(r5));
  ctx.ctr.u64 = fn;
  f(ctx, base);
  return ctx.r3.u32;
}

// obj->vfunc(offset)(r4); 0 when obj, its vtable or the slot is not readable.
uint32_t VCall(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t offset, uint32_t r4 = 0,
               uint32_t r5 = 0) {
  if (!obj) return 0;
  const uint32_t vtable = Word(base, obj);
  if (!vtable) return 0;
  return CallAt(ctx, base, Word(base, vtable + offset), obj, r4, r5);
}

std::string Text(uint8_t* base, uint32_t address) {
  std::string s;
  for (uint32_t i = 0; address && i < 48; ++i) {
    const auto w = ReadSettingsWord(base, (address + i) & ~3u);
    if (!w) break;
    const char c = char((*w >> (8 * (3 - ((address + i) & 3u)))) & 0xFF);
    if (!c) break;
    s.push_back(c >= 0x20 && c < 0x7F ? c : '?');
  }
  return s;
}

void Log(const char* site, const std::string& a, const std::string& b) {
  static std::atomic_uint logged{0};
  if (logged.fetch_add(1) < 64) REXLOG_INFO("VENOM_OSDK_GUARD {} [{}] [{}]", site, a, b);
}

// Saved argument and link registers of a guarded call (the probes clobber r3-r5 and lr).
struct Args {
  explicit Args(const PPCContext& ctx)
      : r3(ctx.r3.u64), r4(ctx.r4.u64), r5(ctx.r5.u64), r6(ctx.r6.u64), r7(ctx.r7.u64),
        r8(ctx.r8.u64), r9(ctx.r9.u64), r10(ctx.r10.u64), lr(ctx.lr) {}
  void Restore(PPCContext& ctx) const {
    ctx.r3.u64 = r3; ctx.r4.u64 = r4; ctx.r5.u64 = r5; ctx.r6.u64 = r6; ctx.r7.u64 = r7;
    ctx.r8.u64 = r8; ctx.r9.u64 = r9; ctx.r10.u64 = r10; ctx.lr = lr;
  }
  uint64_t r3, r4, r5, r6, r7, r8, r9, r10, lr;
};

// The first setting of `group` (vf40 count, vf36 item, item vf8 name) without an entry in `view`
// (view vf28); 0 when every setting has one.
uint32_t MissingEntry(PPCContext& ctx, uint8_t* base, uint32_t group, uint32_t view) {
  const uint32_t count = VCall(ctx, base, group, 40);
  for (uint32_t i = 0; i < count && i < 1024; ++i) {
    const uint32_t name = VCall(ctx, base, VCall(ctx, base, group, 36, i), 8);
    if (!VCall(ctx, base, view, 28, name)) return name ? name : 1u;
  }
  return 0;
}

// ux-fix r18 (UX17: H2H_QM had no entry for O_MYT). The client adds settings of its own to a group
// after the server's views were made (sub_828EC188 creates O_MYT / O_OPT; group vf24 sub_828E7370
// adds a setting and an entry for it to the default view "DEF" only), so the other views lack
// them; EA's server listed them. Each missing entry is added to the view as the default view's
// entry object through the view's own add method (view vtable 0x820DED10: vf20 sub_828DAC08,
// entry, index -1 = append; the list holds a counted reference, sub_828BF7C0). Returns the first
// setting still missing (0 when the view is complete).
uint32_t RepairView(PPCContext& ctx, uint8_t* base, uint32_t group, uint32_t view, int* added) {
  const uint32_t def = VCall(ctx, base, group, 72);  // group vf72: view "DEF"
  const uint32_t count = VCall(ctx, base, group, 40);
  for (uint32_t i = 0; i < count && i < 1024; ++i) {
    const uint32_t name = VCall(ctx, base, VCall(ctx, base, group, 36, i), 8);
    if (!name) return 1u;
    if (VCall(ctx, base, view, 28, name)) continue;
    const uint32_t entry = def && def != view ? VCall(ctx, base, def, 28, name) : 0;
    if (entry) {
      VCall(ctx, base, view, 20, entry, 0xFFFFFFFFu);
      ++*added;
    }
    if (!VCall(ctx, base, view, 28, name)) return name;
  }
  return 0;
}
}  // namespace venom_osdk_guard

// Setting group vf20: view by name, the group's settings copied into it (vtable 0x820DED70).
extern "C" void __imp__sub_828A3D28(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_828A3D28(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  const Args args(ctx);
  const uint32_t group = ctx.r3.u32, name = ctx.r4.u32;
  uint32_t view = VCall(ctx, base, group, 56, name);
  if (!view) {
    // ux-fix r18: a view the server did not send is made as CreateServerGroups (sub_828FC230)
    // makes every view: a copy of "DEF" (view vf8 -> sub_828E71C0), renamed (vf12), added to the
    // group (vf48 sub_828DAE00). One view on first use; UX16 showed that 25 extra copies at login
    // exhaust the OSDK allocator (sub_82895748).
    const uint32_t def = VCall(ctx, base, group, 72);
    const uint32_t copy = def ? VCall(ctx, base, def, 8, 0) : 0;
    if (copy) {
      VCall(ctx, base, copy, 12, name);
      VCall(ctx, base, group, 48, copy);
      view = VCall(ctx, base, group, 56, name);
    }
    Log(view ? "view-made-from-DEF" : "view-missing", Text(base, name), "");
  }
  int added = 0;
  const uint32_t missing = view ? RepairView(ctx, base, group, view, &added) : 1u;
  if (added) Log("view-entries-added-from-DEF", Text(base, name), std::to_string(added));
  if (view && !missing) {
    args.Restore(ctx);
    __imp__sub_828A3D28(ctx, base);
    return;
  }
  // Still incomplete: return the view without the sync and without vf100 (its listeners read
  // every entry of the view, UX17).
  if (view) Log("view-entry-missing(not synced)", Text(base, name), Text(base, missing));
  args.Restore(ctx);
  ctx.r3.u64 = view;
}

// Adaptor GetAll(out): every setting of the context group with its view entry.
extern "C" void __imp__sub_829A8060(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_829A8060(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  const Args args(ctx);
  const uint32_t self = ctx.r3.u32;
  const uint32_t group = Word(base, self + 24), view = Word(base, self + 28);
  if (group && view) {
    if (const uint32_t missing = MissingEntry(ctx, base, group, view)) {
      Log("getall-entry-missing", Text(base, missing), "");
      args.Restore(ctx);
      return;
    }
  }
  args.Restore(ctx);
  __imp__sub_829A8060(ctx, base);
}

// Adaptor GetSetting(name, out): group vf32(name) and its view entry.
extern "C" void __imp__sub_829A8148(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_829A8148(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  const Args args(ctx);
  const uint32_t self = ctx.r3.u32, name = ctx.r4.u32;
  const uint32_t group = Word(base, self + 24), view = Word(base, self + 28);
  if (group && view && name && !Text(base, name).empty()) {
    const uint32_t setting = VCall(ctx, base, group, 32, name);
    const char* why = nullptr;
    if (!setting) why = "getsetting-setting-missing";
    else if (!VCall(ctx, base, view, 28, VCall(ctx, base, setting, 8))) why = "getsetting-entry-missing";
    if (why) {
      Log(why, Text(base, name), "");
      args.Restore(ctx);
      return;
    }
  }
  args.Restore(ctx);
  __imp__sub_829A8148(ctx, base);
}

// Adaptor SetSetting(name, value): uses the context group and view without a check.
extern "C" void __imp__sub_829A8870(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_829A8870(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  const Args args(ctx);
  const uint32_t self = ctx.r3.u32, name = ctx.r4.u32;
  const uint32_t group = Word(base, self + 24), view = Word(base, self + 28);
  const char* why = nullptr;
  if (!group || !view) why = "setsetting-no-context";
  else if (!VCall(ctx, base, group, 32, name)) why = "setsetting-setting-missing";
  if (why) {
    Log(why, Text(base, name), "");
    args.Restore(ctx);
    return;
  }
  args.Restore(ctx);
  __imp__sub_829A8870(ctx, base);
}

// Adaptor Persist: uses the context group and view unless the +36 state check returns early.
extern "C" void __imp__sub_829A88C8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_829A88C8(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  const Args args(ctx);
  const uint32_t self = ctx.r3.u32;
  if (!Word(base, self + 24) || !Word(base, self + 28)) {
    const bool early = (CallAt(ctx, base, 0x8289FC50u, self + 36, 0) & 0xFFu) != 0;
    if (!early) {
      Log("persist-no-context", "", "");
      args.Restore(ctx);
      return;
    }
  }
  args.Restore(ctx);
  __imp__sub_829A88C8(ctx, base);
}
// ux-fix r18: listener helper (UX17 crash site): for a setting r6 of type != 0 whose vf80 equals r7
// it looks up r8 in r4 (vf32) and calls methods on the result without a check.
extern "C" void __imp__sub_828A4B88(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_828A4B88(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  const Args args(ctx);
  const uint32_t owner = ctx.r4.u32, setting = ctx.r6.u32, value = ctx.r7.u32, name = ctx.r8.u32;
  bool skip = false;
  if (setting && VCall(ctx, base, setting, 12) != 0 && VCall(ctx, base, setting, 80) == value &&
      !VCall(ctx, base, owner, 32, name)) {
    skip = true;
    Log("listener-entry-missing", Text(base, name), "");
  }
  args.Restore(ctx);
  if (!skip) __imp__sub_828A4B88(ctx, base);
}
// ux-fix r32 (also for mainline Venom; UX30 keyboard, UX31 sign-in and online hub, same object
// BF4B4580 every time): the title's audio voice (XAudio2-style source voice; created by the voice
// factory method sub_82C8B988 -> sub_82C9E240, which stores the creator's callback object at
// voice+264 through the setter sub_82CBBFA0) outlives its callback: the owner frees the callback
// while the voice keeps running, the heap reuses the block (its first word becomes a heap pointer to
// an object of class vtable 0x8216BA7C), and the next voice pass sub_82CBD5D0 calls through it twice
// (vf24 via sub_82CBC260, return 82CBD68C; vf28 directly, return 82CBD7CC). Every user of voice+264
// (sub_82CBC0F8, C178, C260, C748, C798, C8B0, C9F8, CAA0, D1B8, D2E8, D5D0) already skips the
// callback when voice+264 is 0, so the guard below drops a freed callback from its voice (writes 0)
// before any of them runs:
//  - the setter records, per voice, the callback, its vtable and the creator's return addresses
//    (guest back chain; logged once per creator as VENOM_VOICE_CB so the owner can be named);
//  - each user checks first: a callback whose vtable word is no longer the one recorded (or, for a
//    callback set before the record, is not a vtable in the image) is dropped and logged once per
//    voice as VENOM_STREAM_GUARD with the recorded creator.
// The runtime dispatcher still fails a call through a stale slot (E_FAIL) if the free lands between
// the check and the call.
namespace venom_voice_guard {
inline uint32_t L32(uint8_t* base, uint32_t a) {
  return __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + a + (a >= 0xE0000000u ? 0x1000u : 0u)));
}
inline uint32_t* Slot(uint8_t* base, uint32_t a) {
  return reinterpret_cast<uint32_t*>(base + a + (a >= 0xE0000000u ? 0x1000u : 0u));
}
inline bool ImageVtable(uint32_t v) { return v >= 0x82000000u && v < 0x83000000u; }
// Heap / stack range a guest address must fall in before it is dereferenced.
inline bool GuestData(uint32_t a) { return a >= 0x40000000u && a < 0xC0000000u && (a & 3) == 0; }
struct Record {
  uint32_t cb = 0, vt = 0;
  uint32_t frames[4] = {};
  bool reported = false;
};
std::mutex g_lock;
std::unordered_map<uint32_t, Record> g_voices;
std::vector<uint64_t> g_creators;  // (vtable, owner return) pairs already logged

void Frames(uint8_t* base, uint32_t sp, uint32_t* out, int n) {
  uint32_t f = sp;
  for (int i = 0; i < n; ++i) {
    if (f < 0x70000000u || f >= 0x80000000u || (f & 3)) break;
    const uint32_t next = L32(base, f);
    if (next <= f || next - f > 0x10000u || next >= 0x80000000u) break;
    out[i] = L32(base, next - 8);
    f = next;
  }
}

// r47: the callback proxies seen by the setter (XAudio2 proxy, vtable 0x821C4760, game callback at
// proxy+56), checked lock-free by the heap free hook below.
std::atomic<uint32_t> g_proxies[64];
void RememberProxy(uint32_t proxy) {
  if (!proxy) return;
  for (auto& e : g_proxies)
    if (e.load(std::memory_order_relaxed) == proxy) return;
  for (auto& e : g_proxies) {
    uint32_t expected = 0;
    if (e.compare_exchange_strong(expected, proxy)) return;
  }
}

void OnSet(uint8_t* base, uint32_t voice, uint32_t cb, uint32_t sp) {
  RememberProxy(cb);
  Record r;
  r.cb = cb;
  r.vt = cb && GuestData(cb) ? L32(base, cb) : 0;
  Frames(base, sp, r.frames, 4);
  bool log_creator = false;
  {
    std::lock_guard<std::mutex> lock(g_lock);
    const uint64_t key = (uint64_t(r.vt) << 32) | r.frames[1];
    if (cb && g_creators.size() < 64 && std::find(g_creators.begin(), g_creators.end(), key) == g_creators.end()) {
      g_creators.push_back(key);
      log_creator = true;
    }
    if (cb) g_voices[voice] = r;
    else g_voices.erase(voice);
  }
  if (log_creator)
    REXLOG_INFO("VENOM_VOICE_CB voice {:08x} callback {:08x} vtable {:08x} created from {:08x} < {:08x} < {:08x} < {:08x}",
                voice, cb, r.vt, r.frames[0], r.frames[1], r.frames[2], r.frames[3]);
}

void Check(uint8_t* base, uint32_t voice, uint32_t lr) {
  if (!GuestData(voice)) {
    static std::atomic_uint odd{0};
    if (voice && odd.fetch_add(1) < 8)
      REXLOG_INFO("VENOM_VOICE_CHECK voice {:08x} outside the checked range (lr {:08x})", voice, lr);  // r44
    return;
  }
  uint32_t* slot = Slot(base, voice + 264);
  auto* atom = reinterpret_cast<std::atomic<uint32_t>*>(slot);
  const uint32_t cb_be = atom->load(std::memory_order_acquire);
  const uint32_t cb = __builtin_bswap32(cb_be);
  if (!cb) return;
  const uint32_t vt = GuestData(cb) ? L32(base, cb) : 0;
  Record rec;
  bool known = false;
  {
    std::lock_guard<std::mutex> lock(g_lock);
    auto it = g_voices.find(voice);
    if (it != g_voices.end() && it->second.cb == cb) {
      known = true;
      rec = it->second;
    }
  }
  const bool stale = known ? vt != rec.vt : !ImageVtable(vt);
  if (!stale) return;
  // Drop the freed callback (only if nobody set a new one meanwhile).
  uint32_t expected = cb_be;
  if (!atom->compare_exchange_strong(expected, 0u)) return;
  bool report = true;
  {
    std::lock_guard<std::mutex> lock(g_lock);
    auto it = g_voices.find(voice);
    if (it != g_voices.end()) {
      report = !it->second.reported;
      it->second.reported = true;
      it->second.cb = 0;
    }
  }
  static std::atomic_uint logged{0};
  if (report && logged.fetch_add(1) < 32)
    REXLOG_WARN("VENOM_STREAM_GUARD voice {:08x}: callback {:08x} was freed by its owner (vtable now {:08x}, was {:08x}; "
                "created from {:08x} < {:08x} < {:08x} < {:08x}); dropped from the voice at {:08x}",
                voice, cb, vt, rec.vt, rec.frames[0], rec.frames[1], rec.frames[2], rec.frames[3], lr);
}
}  // namespace venom_voice_guard

extern "C" void __imp__sub_82CBBFA0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82CBBFA0(PPCContext& __restrict ctx, uint8_t* base) {
  venom_voice_guard::OnSet(base, ctx.r3.u32, ctx.r4.u32, ctx.r1.u32);
  __imp__sub_82CBBFA0(ctx, base);
}

#define VENOM_VOICE_CB_USER(addr)                                               \
  extern "C" void __imp__sub_##addr(PPCContext& __restrict ctx, uint8_t* base); \
  extern "C" void sub_##addr(PPCContext& __restrict ctx, uint8_t* base) {       \
    venom_voice_guard::Check(base, ctx.r3.u32, uint32_t(ctx.lr));               \
    __imp__sub_##addr(ctx, base);                                               \
  }
VENOM_VOICE_CB_USER(82CBC0F8)
VENOM_VOICE_CB_USER(82CBC178)
VENOM_VOICE_CB_USER(82CBC748)
VENOM_VOICE_CB_USER(82CBC798)
VENOM_VOICE_CB_USER(82CBC8B0)
VENOM_VOICE_CB_USER(82CBC9F8)
VENOM_VOICE_CB_USER(82CBCAA0)
VENOM_VOICE_CB_USER(82CBD1B8)
VENOM_VOICE_CB_USER(82CBD2E8)
VENOM_VOICE_CB_USER(82CBD5D0)
#undef VENOM_VOICE_CB_USER
// ux-fix r34 (UX33 gym page: Stats.getLeaderboardTreeAsync NAME "Club" refused -> "Could not load
// gym data"; UX20: with a tree answered, FIGHT NOW > LEADERBOARDS crashed reading guest 0 in the
// string copy sub_82790E18 <- sub_82895E00 <- sub_8295E5B0). sub_8295E5B0 is an ActionScript native
// of the leaderboard screen (native table 0x82265AA0): it asks the 'lead' service (vf32) for a
// leaderboard name and copies it (64 bytes) with sub_82895E00; the service gives no name when the
// screen asks for one the server's tree does not have. The copy now treats a null source as ""
// (logged as VENOM_NULL_STRCPY with the caller) and the native logs what was asked (VENOM_LEAD_NAME),
// so the names the screens want can be read from a test run.
extern "C" void __imp__sub_82895E00(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82895E00(PPCContext& __restrict ctx, uint8_t* base) {
  if (ctx.r4.u32 == 0) {
    const uint32_t dst = ctx.r3.u32;
    if (dst && ctx.r5.s32 > 0) *(base + dst + (dst >= 0xE0000000u ? 0x1000u : 0u)) = 0;
    static std::atomic_uint logged{0};
    if (logged.fetch_add(1) < 32)
      REXLOG_WARN("VENOM_NULL_STRCPY copy of a null string into {:08x} (n {}) from {:08x}; empty string instead",
                  dst, ctx.r5.s32, uint32_t(ctx.lr));
    ctx.r3.u64 = dst;
    return;
  }
  __imp__sub_82895E00(ctx, base);
}

extern "C" void __imp__sub_8295E5B0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_8295E5B0(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t a = ctx.r5.u32, b = ctx.r6.u32, c = ctx.r7.u32, out = ctx.r8.u32;
  __imp__sub_8295E5B0(ctx, base);
  static std::atomic_uint logged{0};
  if (logged.fetch_add(1) < 64) {
    auto show = [base](uint32_t v) {
      std::string t = (v >= 0x40000000u && v < 0xC0000000u) ? venom_osdk_guard::Text(base, v) : std::string();
      char hex[16];
      std::snprintf(hex, sizeof hex, "%08x", v);
      return t.empty() ? std::string(hex) : std::string(hex) + " \"" + t + "\"";
    };
    REXLOG_INFO("VENOM_LEAD_NAME lead.vf32({}, {}, {}) -> \"{}\"", show(a), show(b), show(c),
                out ? venom_osdk_guard::Text(base, out) : std::string());
  }
}
// ux-fix r43 (UX41/UX42 quick match: the guest crashed in sub_82DA9C78 reading the fighter
// sub_82DA2080 returned 0): the online fight setup sub_824B0238 serializes a fighter by id =
// (player index 0 ? 100 : 200) + the selected boxer for the game's weight class (attribute
// FNWeightClass). Each call is logged (id, player index, caller) so a run shows which fighter is asked.
extern "C" void __imp__sub_82DA9C78(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82DA9C78(PPCContext& __restrict ctx, uint8_t* base) {
  static std::atomic_uint logged{0};
  if (logged.fetch_add(1) < 32)
    REXLOG_INFO("VENOM_FIGHTER_LOOKUP id {} player index {} r6 {:08x} r7 {:08x} from {:08x}", ctx.r4.s32, ctx.r5.s32,
                ctx.r6.u32, ctx.r7.u32, uint32_t(ctx.lr));
  __imp__sub_82DA9C78(ctx, base);
}
// ux-fix r47/r48 (UX41-UX47 quick match guest crash): sub_824B0238 serializes the local boxer as fighter
// (index 0 ? 100 : 200) + table[w + 59], the table being an int array at [0x82FE1E34]+236 (G+152 is the
// World Championship (OWC) object S; S+84 = G+236 holds one registered OWC boxer per weight class
// (keys BoxerH / BoxerM / BoxerL), -10 = none (S constructor sub_824ABEE0), written only by the Util
// boxerInfoSave callback sub_824B1B18 and the boxerInfoLoadAll callback sub_824B6D20) and w = the game
// session's getInt("FNWeightClass", 0). The fight setup sub_824B2F58 calls it for game modes other than
// 1 and 7 (fight object +224 = game attribute OSDK_gameMode, read by sub_824B2678); modes 1 / 7 send
// packet 12 without a boxer (sub_824B0080). Each call logs the index, weight class and table.
// r48 guard (cvar venom_online_boxer_guard, OFF by default: diagnostic / emergency fallback only, since
// "no boxer" would move the failure to the fight start): when the entry for the weight class is negative (no
// registered OWC boxer: the fighter id would be 90 / 190, and 190 crashes the guest in sub_82DA9C78),
// the no-boxer path sub_824B0080 runs instead (the same choice on both sides, since both tables are
// empty), and VENOM_BOXER_GUARD is logged.
REXCVAR_DEFINE_BOOL(venom_online_boxer_guard, false, "Venom/Online",
                    "Online fight setup: send no boxer (packet 12) instead of an unregistered OWC boxer");
extern "C" void __imp__sub_824B0080(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_824B0238(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_824B0238(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  static std::atomic_uint logged{0};
  const Args args(ctx);
  const uint64_t sp = ctx.r1.u64;
  ctx.r1.u64 = sp - 256;  // a frame of our own for the guest calls
  const uint32_t self = uint32_t(args.r3);
  const uint32_t index = Word(base, self + 148);
  const uint32_t registry = Word(base, 0x830297C4u);
  const uint32_t svc = registry ? VCall(ctx, base, registry, 88) : 0;
  const uint32_t session = svc ? VCall(ctx, base, svc, 28) : 0;
  const uint32_t vt = session ? Word(base, session) : 0;
  const uint32_t getter = vt ? Word(base, vt + 44) : 0;
  const uint32_t wc = session ? VCall(ctx, base, session, 44, 0x8205DA3Cu, 0) : 0xFFFFFFFFu;
  const uint32_t table = Word(base, 0x82FE1E34u);
  std::string entries;
  for (int w = -3; w <= 8; ++w)
    entries += fmt::format(" [{}]={}", w, int32_t(table ? Word(base, table + 236 + 4 * w) : 0));
  const int32_t entry = (table && wc <= 8u) ? int32_t(Word(base, table + 236 + 4 * wc)) : -10;
  ctx.r1.u64 = sp;
  args.Restore(ctx);
  if (logged.fetch_add(1) < 16)
    REXLOG_INFO("VENOM_BOXER_SEND index {} FNWeightClass {} (session {:08x} getter {:08x}) table {:08x}:{} mode {} "
                "from {:08x}", index, int32_t(wc), session, getter, table, entries, int32_t(Word(base, self + 224)),
                uint32_t(args.lr));
  if (entry < 0) {
    const bool guard = REXCVAR_GET(venom_online_boxer_guard);
    REXLOG_WARN("VENOM_BOXER_GUARD index {} weight class {} has no registered boxer (entry {}, fighter id {}): {}",
                index, int32_t(wc), entry, (index == 0 ? 100 : 200) + entry,
                guard ? "sending packet 12 (no boxer, sub_824B0080) instead of packet 13"
                      : "sent as is (guard off; --venom_online_boxer_guard=true redirects)");
    if (guard) {
      __imp__sub_824B0080(ctx, base);
      return;
    }
  }
  __imp__sub_824B0238(ctx, base);
}
// r48: the no-boxer fight setup (packet 12), and the branch sub_824B2F58 takes.
extern "C" void sub_824B0080(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  static std::atomic_uint logged{0};
  if (logged.fetch_add(1) < 16)
    REXLOG_INFO("VENOM_BOXER_SEND12 index {} mode {} from {:08x}", int32_t(Word(base, ctx.r3.u32 + 148)),
                int32_t(Word(base, ctx.r3.u32 + 224)), uint32_t(ctx.lr));
  __imp__sub_824B0080(ctx, base);
}
extern "C" void __imp__sub_824B2F58(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_824B2F58(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  static std::atomic_uint logged{0};
  const uint32_t self = ctx.r3.u32;
  const uint32_t w220 = Word(base, self + 220), w248 = Word(base, self + 248);  // big-endian words
  const uint8_t sent = uint8_t(w220 >> 16);  // byte +221: the boxer was sent
  const int32_t mode = int32_t(Word(base, self + 224));
  const int32_t index = int32_t(Word(base, self + 148));
  const uint8_t f250 = uint8_t(w248 >> 8);
  if (!sent && logged.fetch_add(1) < 16) {
    const char* path = index == 2 ? "none (index 2)"
                       : ((mode == 1 || mode == 7) && !f250) ? "sub_824B0080 (packet 12, no boxer)"
                                                              : "sub_824B0238 (packet 13, registered OWC boxer)";
    REXLOG_INFO("VENOM_FIGHT_SETUP index {} OSDK_gameMode {} flag250 {} -> {} (from {:08x})", index, mode, f250, path,
                uint32_t(ctx.lr));
  }
  __imp__sub_824B2F58(ctx, base);
}
// r48: the writers of the OWC table S+84 (= [0x82FE1E34]+236): boxerInfoSave and boxerInfoLoadAll callbacks.
extern "C" void __imp__sub_824B1B18(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_824B1B18(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  const uint32_t S = ctx.r3.u32, err = ctx.r4.u32, lr = uint32_t(ctx.lr);
  const int32_t boxer = int32_t(Word(base, S + 152)), wc = int32_t(Word(base, S + 156));
  __imp__sub_824B1B18(ctx, base);
  REXLOG_INFO("VENOM_OWC_WRITE boxerInfoSave callback S {:08x} err {:08x} boxer {} weight class {} -> table {} {} {} "
              "(from {:08x})", S, err, boxer, wc, int32_t(Word(base, S + 84)), int32_t(Word(base, S + 88)),
              int32_t(Word(base, S + 92)), lr);
}
extern "C" void __imp__sub_824B6D20(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_824B6D20(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  const uint32_t S = ctx.r3.u32, err = ctx.r5.u32, lr = uint32_t(ctx.lr);
  __imp__sub_824B6D20(ctx, base);
  REXLOG_INFO("VENOM_OWC_WRITE boxerInfoLoadAll callback S {:08x} err {:08x} -> table {} {} {} (from {:08x})", S, err,
              int32_t(Word(base, S + 84)), int32_t(Word(base, S + 88)), int32_t(Word(base, S + 92)), lr);
}
// r48: which fighter sub_82DA2080 finds for an online id (100-299): 0 = none (the UX41-UX47 guest crash).
extern "C" void __imp__sub_82DA2080(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82DA2080(PPCContext& __restrict ctx, uint8_t* base) {
  const int32_t id = ctx.r3.s32;
  const uint32_t lr = uint32_t(ctx.lr);
  __imp__sub_82DA2080(ctx, base);
  if (id >= 100 && id <= 299) {
    static std::atomic_uint logged{0};
    if (logged.fetch_add(1) < 48)
      REXLOG_INFO("VENOM_FIGHTER_FIND id {} -> {:08x} ({}) from {:08x}", id, ctx.r3.u32,
                  ctx.r3.u32 ? "found" : "NONE", lr);
  }
  fnc_stat_block_sync(ctx, base, uint32_t(id));
}
// r48: the OWC weight-class table ([0x82FE1E34]+224..+268) once a second for 2 minutes after each
// startMatchmaking (the runtime sets VENOM_MM_STARTED), and whenever it changes (bounded).
namespace venom_owc_table {
void Start(uint8_t* base) {
  std::thread([base] {
    using venom_osdk_guard::Word;
    std::string last, mark;
    int window = 0, changes = 0;
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      char buf[32] = {};
      const DWORD n = GetEnvironmentVariableA("VENOM_MM_STARTED", buf, sizeof(buf));
      const std::string now(buf, n < sizeof(buf) ? n : 0);
      if (!now.empty() && now != mark) { mark = now; window = 120; }
      const uint32_t g = Word(base, 0x82FE1E34u);
      if (!g) continue;
      std::string t;
      for (uint32_t off = 224; off <= 268; off += 4) t += fmt::format(" {}", int32_t(Word(base, g + off)));
      const bool changed = t != last;
      if (window > 0 || (changed && changes < 64)) {
        REXLOG_INFO("VENOM_OWC_TABLE G {:08x} +224..+268:{}{}{}", g, t, window > 0 ? fmt::format(" (matchmaking +{} s)", 121 - window) : "",
                    changed ? " (changed)" : "");
        if (changed) ++changes;
      }
      if (window > 0) --window;
      last = t;
    }
  }).detach();
}
}  // namespace venom_owc_table
// ux-fix r47 (UX42-UX46: 5 of 8 runs crashed ~3.5 min in, entering the online menus: the game frees
// its XAudio2 voice callback (an object of its audio stream, e.g. BF4B4580) while the voice still holds
// it at proxy+56; the audio thread then calls into the freed block, and 24 ms after the free a game
// thread decrements a reference count through it (sub_825EBFB0 on 0x82AA91A0, an image address read
// from the reused block)). The title's heap free sub_82295A60 (operator delete sub_82290040 ends there)
// now checks the block against every voice callback proxy: a callback still attached to a voice is
// detached (proxy+56 = 0; the proxy's methods then skip it) and its block is kept (not freed), so
// neither the audio thread nor a late game reference ever sees the block reused. Each case is logged
// with the freeing call chain (VENOM_CALLBACK_FREE), so the owner that frees too early can be named.
extern "C" void __imp__sub_82295A60(PPCContext& __restrict ctx, uint8_t* base);
namespace venom_owc_table { void Start(uint8_t* base); }
extern "C" void sub_82295A60(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_voice_guard;
  static std::atomic_bool table_dump{false};  // r48: the weight-class table dump thread (once)
  if (!table_dump.load(std::memory_order_relaxed) && !table_dump.exchange(true)) venom_owc_table::Start(base);
  const uint32_t block = ctx.r3.u32;
  if (block) {
    for (auto& e : g_proxies) {
      const uint32_t proxy = e.load(std::memory_order_relaxed);
      if (!proxy) continue;
      if (proxy == block) {  // the proxy itself goes away: stop watching it
        uint32_t expected = proxy;
        e.compare_exchange_strong(expected, 0u);
        continue;
      }
      const uint32_t a = proxy + 56;
      auto* slot = reinterpret_cast<std::atomic<uint32_t>*>(base + a + (a >= 0xE0000000u ? 0x1000u : 0u));
      const uint32_t be = __builtin_bswap32(block);
      uint32_t expected = be;
      if (slot->load(std::memory_order_acquire) != be || !slot->compare_exchange_strong(expected, 0u)) continue;
      uint32_t frames[6] = {};
      Frames(base, ctx.r1.u32, frames, 6);
      static std::atomic_uint logged{0};
      if (logged.fetch_add(1) < 32)
        REXLOG_WARN("VENOM_CALLBACK_FREE block {:08x} (vtable {:08x}) freed while voice callback proxy {:08x} still "
                    "holds it: detached and kept; freed from {:08x} < {:08x} < {:08x} < {:08x} < {:08x} < {:08x} < {:08x}",
                    block, L32(base, block), proxy, uint32_t(ctx.lr), frames[0], frames[1], frames[2], frames[3],
                    frames[4], frames[5]);
      return;  // kept: the block is not handed back to the heap
    }
  }
  __imp__sub_82295A60(ctx, base);
}

// r47: sub_825EBFB0 releases an object (reference count at +20). UX42-UX46 crashed in it on
// 0x82AA91A0, an address in the image, read from a freed block. Such a release is logged with its call
// chain and skipped (a write into the image is never valid).
extern "C" void __imp__sub_825EBFB0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_825EBFB0(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t obj = ctx.r3.u32;
  if (obj >= 0x82000000u && obj < 0x83000000u) {
    uint32_t frames[6] = {};
    venom_voice_guard::Frames(base, ctx.r1.u32, frames, 6);
    static std::atomic_uint logged{0};
    if (logged.fetch_add(1) < 16)
      REXLOG_WARN("VENOM_BAD_RELEASE release of {:08x} (an image address, not an object) skipped; from {:08x} < {:08x} < "
                  "{:08x} < {:08x} < {:08x}", obj, uint32_t(ctx.lr), frames[0], frames[1], frames[2], frames[3]);
    ctx.r3.u64 = 1;  // the remaining count (still referenced): nothing is destroyed
    return;
  }
  __imp__sub_825EBFB0(ctx, base);
}
// ux-fix r55 (UX42-UX54 menu audio crash: VENOM_NULL_CALL lr 82CBD68C target 8216BA7C on BF4B4580,
// VENOM_BAD_RELEASE of 0x82AA91A0, InvalidFree, write of 0x8216BA7C). Root cause: the title's XAudio2 engine
// (sub_82A98E28; global [0x8302E5F4]) keeps deferred voice operations as records {function, ...} in one
// fixed buffer (engine+40, capacity engine+196, write offset engine+200). Every writer (sub_82AB0458 =
// voice vtable 0x8216BA7C vf1: {0x82AA91A0, voice, arg}; sub_82AB6D90; about 30 more) appends without a
// bound; only the processing pass sub_82A980E0 (audio worker, paced by the host device) runs the records
// (each returns its size) and resets the offset. A stalled pass lets the writers run past the buffer into
// the next heap blocks: the game's voice callback BF4B4580 gets a record's voice word BF8B4D10 as its
// vtable (so the call lands on 0x8216BA7C), the front-end sound manager [0x82FEC7CC] gets 0x82AA91A0 in
// its sound slots (+32..+96, released by sub_82341AF8) and a garbage object at +200 (freed by
// sub_82334C38 -> InvalidFree). No block is freed early (never a VENOM_CALLBACK_FREE in a crash run).
// Guard: at each engine unlock (sub_82A91C28, end of the writers' lock scope, lock still held) a queue
// within kMargin of its capacity is run now exactly as the pass runs it and reset (unrun records are
// moved to the front). VENOM_AUDIO_QUEUE logs new high-water marks (>= 1/4), each early run and an
// overflow found (the evidence for this diagnosis in the next run).
namespace venom_audio_queue {
thread_local bool g_in_flush = false;
std::atomic<uint32_t> g_high{0};
}  // namespace venom_audio_queue

extern "C" void __imp__sub_82A91C28(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82A91C28(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_audio_queue;
  using venom_voice_guard::GuestData;
  using venom_voice_guard::L32;
  const uint32_t e = ctx.r3.u32;
  if (!g_in_flush && GuestData(e)) {
    const uint32_t cap = L32(base, e + 196), off = L32(base, e + 200), buf = L32(base, e + 40);
    if (cap >= 0x1000u && cap <= 0x1000000u && GuestData(buf) && buf < 0xE0000000u) {
      const uint32_t lr = uint32_t(ctx.lr);
      uint32_t high = g_high.load(std::memory_order_relaxed);
      if (off >= cap / 4 && off / (cap / 8) > high / (cap / 8) && g_high.compare_exchange_strong(high, off)) {
        static std::atomic_uint logged{0};
        if (logged.fetch_add(1) < 32)
          REXLOG_WARN("VENOM_AUDIO_QUEUE engine {:08x} queue {:08x} high-water {} of {} bytes (unlock from {:08x})", e,
                      buf, off, cap, lr);
      }
      if (off > cap) {
        static std::atomic_uint logged{0};
        if (logged.fetch_add(1) < 8)
          REXLOG_CRITICAL("VENOM_AUDIO_QUEUE engine {:08x} queue {:08x} OVERFLOW: {} bytes queued, capacity {} "
                          "(unlock from {:08x}); the blocks after the queue are overwritten", e, buf, off, cap, lr);
      } else if (off + std::min<uint32_t>(cap / 4, 0x4000u) >= cap) {
        g_in_flush = true;
        const venom_osdk_guard::Args args(ctx);
        const uint64_t sp = ctx.r1.u64;
        ctx.r1.u64 = sp - 256;  // a frame of our own for the guest calls
        uint32_t p = buf, ran = 0;
        const uint32_t end = buf + off;
        bool bad = false;
        while (p < end) {
          const uint32_t fn = L32(base, p);
          auto* f = venom_osdk_guard::CodeAddress(fn) ? REX_LOOKUP_FUNC(base, fn) : nullptr;
          if (!f) { bad = true; break; }
          ctx.r3.u64 = p;
          ctx.ctr.u64 = fn;
          f(ctx, base);
          const uint32_t n = ctx.r3.u32;
          if (n < 4 || n > 0x400u || (n & 3u) || n > end - p) { bad = true; break; }
          p += n;
          ++ran;
        }
        const uint32_t left = end - p;
        if (left) std::memmove(base + buf, base + p, left);  // keep what was not run for the pass
        *venom_voice_guard::Slot(base, e + 200) = __builtin_bswap32(left);
        ctx.r1.u64 = sp;
        args.Restore(ctx);
        g_in_flush = false;
        static std::atomic_uint logged{0};
        if (logged.fetch_add(1) < 32)
          REXLOG_WARN("VENOM_AUDIO_QUEUE engine {:08x} queue {} of {} bytes run early ({} records{}; {} left; unlock "
                      "from {:08x}): the audio pass is not keeping up", e, off, cap, ran,
                      bad ? ", stopped at an invalid record" : "", left, lr);
      }
    }
  }
  __imp__sub_82A91C28(ctx, base);
}

// ux-fix r27 (also for mainline Venom; first seen offline, UX22 store, packaged ot3 first start):
// VENOM_NULL_CALL lr=82CBD68C ctr=8216BA7C, object=BF4B4580 vtable=BF869590 on a streaming worker
// thread. sub_82CBC260 (called from sub_82CBD5D0) computes a stream read position and size and
// tail-calls vf24 of the reader object stored at this+264. In the dumps the "reader" no longer is an
// object: its first word points at another live heap object (BF869590, whose own first word is the
// vtable 0x8216BA7C), i.e. the reader at +264 was freed and its first word reused (the heap's free
// link) while this stream still uses it: a use-after-free race between the stream thread and the
// owner tearing the stream down (screen/music change). The UX23 guard validated the target and then
// ran the original, which loads +264, the vtable and slot 24 a second time; the reader changed in
// between and the original called through the stale words. This port of sub_82CBC260 reads each
// word exactly once and calls the slot it validated with the reader it read: when the slot is not
// a registered function the read fails with E_FAIL (logged once per 8 as VENOM_STREAM_GUARD) instead
// of ending the game. Same arithmetic as the generated code (32-bit, mullw = low word).
extern "C" void __imp__sub_82CBC260(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82CBC260(PPCContext& __restrict ctx, uint8_t* base) {
  auto L32 = [base](uint32_t a) -> uint32_t {
    return __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + a + (a >= 0xE0000000u ? 0x1000u : 0u)));
  };
  auto L16 = [base](uint32_t a) -> uint32_t {
    return __builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(base + a + (a >= 0xE0000000u ? 0x1000u : 0u)));
  };
  auto mul = [](uint32_t a, uint32_t b) -> uint32_t { return uint32_t(int64_t(int32_t(a)) * int64_t(int32_t(b))); };
  venom_voice_guard::Check(base, ctx.r3.u32, uint32_t(ctx.lr));  // r32
  const uint32_t self = ctx.r3.u32, count = ctx.r4.u32;
  uint32_t pos = 0;
  bool unknown = false;
  const uint32_t cur = L32(self + 184);
  if (cur) {
    if (L32(cur + 28) == 255) {
      unknown = true;
    } else {
      pos = mul(L32(cur + 28), L32(self + 192)) - L32(self + 188) + L32(cur + 20) + L32(cur + 16) + L32(cur + 0);
    }
  }
  if (!unknown && !(cur && pos == 0xFFFFFFFFu)) {
    for (uint32_t node = L32(self + 168); node;) {
      const uint32_t next = L32(node + 4);
      const uint32_t item = L32(node + 0);
      const uint32_t k = L32(item + 32);
      if (k == 255) {
        unknown = true;
        break;
      }
      pos += mul(L32(item + 28), k) + L32(item + 20);
      node = next;
    }
  }
  if (unknown) pos = 0xFFFFFFFFu;
  const uint32_t want = mul(L16(L32(self + 120) + 12), count);
  const uint32_t size = want > pos ? want - pos : 0;
  const uint32_t reader = L32(self + 264);
  const uint32_t vtable = reader ? L32(reader) : 0;
  const uint32_t target = vtable ? L32(vtable + 24) : 0;
  auto* fn = venom_osdk_guard::CodeAddress(target) ? REX_LOOKUP_FUNC(base, target) : nullptr;
  if (!fn) {
    static std::atomic_uint logged{0};
    if (logged.fetch_add(1) % 8 == 0)
      REXLOG_WARN("VENOM_STREAM_GUARD stream read skipped (reader gone): this={:08x} reader={:08x} vtable={:08x} target={:08x} lr={:08x} count={}",
                  self, reader, vtable, target, uint32_t(ctx.lr), logged.load());
    ctx.r3.u64 = 0x80004005u;  // E_FAIL
    return;
  }
  ctx.r3.u64 = reader;
  ctx.r4.u64 = pos;
  ctx.r5.u64 = size;
  ctx.ctr.u64 = target;
  fn(ctx, base);
}
// ux-fix r24-r26: the online FIGHT NIGHT STORE (UX23: endless LOADING; UX24: a queued
// STORE_DIALOG_MESSAGE showed raw text and LOADING came back; UX25: the bytecode rewrite did not find
// the handler, dropped). The store movie (fe.big member dlcstore.big; AS read from the stock file,
// R\ux-fix\mm\dlcstore\listing.txt) enters with setWaitingForBackend(true), the 0-button
// LOADING_STORE_SCREEN popup and ION_DLC.NotifyStoreEntered (native sub_82DF5C58 -> DLCAdapter vf12
// sub_82DAC380 -> store backend sub_82D0C030), and then waits for a backend event that never comes
// under Venom Online. With Venom Online on, NotifyStoreEntered no longer starts the backend; it calls
// the backend's own "load complete" notifier sub_82DAC5B0 (queues _global STORE_LOAD_COMPLETE with no
// arguments). The store's handler _LoadStoreScreen then clears the waiting state, deletes the LOADING
// popup and plays the store screen; its catalog natives (GetStoreCategories / GetStoreItemsByCategory,
// DLCAdapter vf20 / vf24) return what the backend holds, and the script's own empty-catalog path
// (initRowControl: m_maxDataRows < 1 -> rows hidden, updateItemInfo(255) -> updateControlScheme with
// BACK = backoutScreen) leaves B working; backoutScreen returns to the main menu. NotifyStoreExited
// (sub_82DF5C90) skips the backend's exit for a store that was not started. Offline mode: unchanged.
namespace venom_store {
std::atomic<bool> g_blocked{false};
// Native return value as the original natives produce it (sub_82835CE0: an empty Apt string).
void NativeReturn(PPCContext& ctx, uint8_t* base) {
  if (auto* f = REX_LOOKUP_FUNC(base, 0x82835CE0u)) {
    ctx.ctr.u64 = 0x82835CE0u;
    f(ctx, base);
  }
}
}  // namespace venom_store

extern "C" void __imp__sub_82DF5C58(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82DF5C58(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_osdk_guard;
  auto* load_complete = REX_LOOKUP_FUNC(base, 0x82DAC5B0u);
  if (!venom_online_title::Active() || !load_complete) {
    __imp__sub_82DF5C58(ctx, base);
    return;
  }
  const Args args(ctx);
  const uint64_t sp = ctx.r1.u64;
  ctx.r1.u64 = sp - 128;  // a frame of our own for the guest calls
  ctx.ctr.u64 = 0x82DAC5B0u;
  load_complete(ctx, base);  // queues _global STORE_LOAD_COMPLETE (the backend's own notifier)
  ctx.r1.u64 = sp;
  args.Restore(ctx);
  venom_store::g_blocked.store(true);
  REXLOG_INFO("VENOM_STORE_BLOCK online store: backend not started, STORE_LOAD_COMPLETE queued (empty store, B leaves)");
  venom_store::NativeReturn(ctx, base);
  ctx.lr = args.lr;
}

extern "C" void __imp__sub_82DF5C90(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82DF5C90(PPCContext& __restrict ctx, uint8_t* base) {
  if (venom_store::g_blocked.exchange(false)) {
    const uint64_t lr = ctx.lr;
    REXLOG_INFO("VENOM_STORE_BLOCK store exited (backend was not started)");
    venom_store::NativeReturn(ctx, base);
    ctx.lr = lr;
    return;
  }
  __imp__sub_82DF5C90(ctx, base);
}
// ux-fix r30 (UX29: GYMS > CREATE GYM failed with "An unexpected error occurred while attempting the
// gym operation" before any Clubs request; the runtime logged XOnline task 0x5000c unanswered).
// sub_82CC9D98 is the title's XStringVerify (the XDK online library: flags r3, locale r4, string
// count r5, STRING_DATA* r6, cbResults r7, STRING_VERIFY_RESPONSE* r8, XOVERLAPPED* r9; service
// request 2049 over XMsgStartIORequest), used by the Blaze SDK (sub_826A0360) to check the gym name
// and abbreviation. With Venom Online on there is no Xbox LIVE string service: every string is
// reported as acceptable (packed STRING_VERIFY_RESPONSE { WORD wNumStrings; HRESULT* pStringResult }
// with S_OK per string, see r33 below), the overlapped request is completed (InternalLow 0, its event set through the
// title's NtSetEvent import) and ERROR_IO_PENDING is returned, as the asynchronous call does.
extern "C" void __imp__sub_82CC9D98(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82CC9D98(PPCContext& __restrict ctx, uint8_t* base) {
  if (!venom_online_title::Active()) {
    __imp__sub_82CC9D98(ctx, base);
    return;
  }
  // Byte copies: the packed response puts 32-bit fields at unaligned offsets (2, 6, ...).
  auto S32 = [base](uint32_t a, uint32_t v) {
    const uint32_t be = __builtin_bswap32(v);
    std::memcpy(base + a + (a >= 0xE0000000u ? 0x1000u : 0u), &be, 4);
  };
  auto S16 = [base](uint32_t a, uint16_t v) {
    const uint16_t be = __builtin_bswap16(v);
    std::memcpy(base + a + (a >= 0xE0000000u ? 0x1000u : 0u), &be, 2);
  };
  const uint32_t count = ctx.r5.u32, cb = ctx.r7.u32, results = ctx.r8.u32, overlapped = ctx.r9.u32;
  // ux-fix r33 (UX32: create still failed after "1 string(s) accepted"): the title's
  // STRING_VERIFY_RESPONSE is packed (#pragma pack(2)-style, as its STRING_DATA entries, 6 bytes
  // each): WORD wNumStrings @0, HRESULT* pStringResult @2, and the Blaze SDK puts the HRESULT array
  // right behind it @6 (buffer 6 + 4 * count, sub_826A0360). Its consumer sub_826A0E78 reads
  // lhz 0(resp) and lwz 2(resp) -> results[i] (S_OK = accepted; 0x80157101..+3 = rejected). The
  // poller sub_82685F50 completes the job through XGetOverlappedResult (sub_82297698), which returns
  // InternalLow as the error and InternalHigh as the result; sub_826A0E78 only processes the
  // response for error 0 AND a nonzero result (else it fails the job with 0x40010000, the "unexpected
  // error" seen in UX29-UX32), so InternalHigh carries the number of strings verified.
  if (!results || !overlapped || count == 0 || count > 64 || cb < 6 + 4 * count) {
    REXLOG_WARN("VENOM_STRING_VERIFY unexpected arguments (count={} cb={} results={:08x} overlapped={:08x}); original call",
                count, cb, results, overlapped);
    __imp__sub_82CC9D98(ctx, base);
    return;
  }
  S16(results + 0, uint16_t(count));
  S32(results + 2, results + 6);
  for (uint32_t i = 0; i < count; ++i) S32(results + 6 + 4 * i, 0);  // S_OK: accepted
  S32(overlapped + 0, 0);       // InternalLow: done, no error
  S32(overlapped + 4, count);   // InternalHigh: the result XGetOverlappedResult hands back (nonzero)
  S32(overlapped + 24, 0);      // dwExtendedError
  const uint32_t event = venom_osdk_guard::Word(base, overlapped + 12);
  const uint64_t lr = ctx.lr;
  if (event) {
    if (auto* set_event = REX_LOOKUP_FUNC(base, 0x82EE349Cu)) {  // NtSetEvent(handle, NULL)
      ctx.r3.u64 = event;
      ctx.r4.u64 = 0;
      ctx.ctr.u64 = 0x82EE349Cu;
      set_event(ctx, base);
    }
  }
  static std::atomic_uint logged{0};
  if (logged.fetch_add(1) < 16)
    REXLOG_INFO("VENOM_STRING_VERIFY {} string(s) accepted (Venom Online: no Xbox LIVE string service)", count);
  ctx.lr = lr;
  ctx.r3.u64 = 997;  // ERROR_IO_PENDING; the overlapped request is already complete
}
extern "C" void __imp__sub_82E68C08(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_824C64B8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_825BFCA8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82E68C08(PPCContext& __restrict ctx, uint8_t* base) {
  bool online_label = false;
  if (REXCVAR_GET(venom_online_menu_label)) {
    PPCContext probe = ctx;
    probe.r3.u64 = 0;
    sub_824C64B8(probe, base);  // argument 0 as a guest C string ("" when not a string)
    const uint32_t id = probe.r3.u32;
    online_label = id >= 0x80000000u && id < 0xF0000000u &&
                   std::memcmp(base + id, "TXT_XBOX_LIVE", 14) == 0;  // incl. the terminator
  }
  __imp__sub_82E68C08(ctx, base);
  if (!online_label || ctx.r3.u32 == 0) return;
  constexpr uint32_t kOnlineText = 0x8220ACB4u;  // "ONLINE" in the TU2 image's read-only data
  if (std::memcmp(base + kOnlineText, "ONLINE", 7) != 0) {
    static std::once_flag warned;
    std::call_once(warned, [] { REXLOG_WARN("VENOM_ONLINE_MENU_LABEL skipped: unexpected image text"); });
    return;
  }
  const uint64_t result = ctx.r3.u64;
  const uint64_t lr = ctx.lr;
  ctx.r4.u64 = kOnlineText;
  sub_825BFCA8(ctx, base);  // string.assign("ONLINE")
  ctx.r3.u64 = result;
  ctx.lr = lr;
  static std::atomic_uint logged{0};
  if (logged.fetch_add(1) < 4) REXLOG_INFO("VENOM_ONLINE_MENU_LABEL TXT_XBOX_LIVE -> ONLINE");
}

namespace {
struct DisplayControl {
  uint32_t category;
  uint32_t id;
  const char* flag;
  uint32_t default_value;
  uint32_t max_value;            // max_value 1 = bool flag ("true"/"false")
  const char* const* values;     // cvar value per row index; null = the index itself
};

// DEFAULT keeps the runtime's own anisotropic setting (-1); the game already renders with 4x MSAA.
constexpr const char* kAnisoValues[] = {"-1", "2", "4", "8", "16"};
constexpr const char* kTriggerStrengthValues[] = {"10", "20", "30", "40", "50",
                                                  "60", "70", "80", "90", "100"};
constexpr const char* kPadValues[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "capture"};

// Category/id pairs must match the settings overlay (Build-SbsSettingsOverlay.py TABS).
constexpr DisplayControl kDisplayControls[] = {
    {200, 201, "venom_sbs_output", 0, 1, nullptr},
    {200, 202, "venom_sbs_behind", 5, 10, nullptr},
    {200, 203, "venom_sbs_front", 5, 10, nullptr},
    {200, 204, "venom_display_frame_rate", 1, 3, nullptr},  // FRAME RATE 30/60/120/144 (live)
    {200, 205, "venom_display_resolution", 0, 2, nullptr},  // RESOLUTION 1x/2x/3x (next launch)
    {200, 206, "venom_display_restart", 0, 1, nullptr},     // RESTART TO APPLY NO/YES
    {200, 207, "venom_fps_counter", 0, 1, nullptr},         // v0.1.9 FPS COUNTER
    {200, 208, "venom_true_stereo", 0, 1, nullptr},         // v0.1.21 3D MODE DEPTH MAP/TRUE STEREO (next start)
    // v0.1.9: the graphics rows are part of the DISPLAY tab (category 200).
    {200, 211, "venom_graphics_preset", 0, 3, nullptr},     // CUSTOM/LOW/DEFAULT/MAX
    {200, 212, "venom_vsync", 0, 1, nullptr},               // default OFF (RESET TO DEFAULT)
    {200, 213, "venom_antialiasing", 0, 2, nullptr},        // OFF/FXAA/FXAA HIGH
    {200, 215, "venom_texture_filtering", 0, 4, kAnisoValues},
    {220, 221, "venom_camera_mode", 0, 2, nullptr},         // TV/FIRST PERSON/BEHIND BOXER
    {220, 222, "venom_camera_first_person", 1, 1, nullptr},
    {220, 223, "venom_camera_cycle_button", 1, 1, nullptr},
    {230, 231, "venom_vibration", 1, 1, nullptr},
    {230, 235, "venom_trigger_haptics", 1, 1, nullptr},     // v0.1.20 DualSense triggers OFF/ON
    {230, 236, "venom_trigger_strength", 9, 9, kTriggerStrengthValues},  // 10%..100%
    {230, 232, "venom_keyboard", 2, 2, nullptr},            // OFF/ON/AUTO
    {230, 233, "venom_button_prompts", 0, 2, nullptr},      // XBOX/PLAYSTATION/KEYBOARD (restart)
    // v0.1.9 INPUT rows: layout, controller bindings (game input <- physical button), keyboard keys.
    {230, 234, "venom_controller_layout", 0, 2, nullptr},   // XBOX/PLAYSTATION/CUSTOM
    {230, 293, "venom_bind_reset", 0, 1, nullptr},          // RESET TO DEFAULTS (press A)
    {230, 251, "venom_pad_a", 0, 10, kPadValues},  {230, 252, "venom_pad_b", 1, 10, kPadValues},
    {230, 253, "venom_pad_x", 2, 10, kPadValues},  {230, 254, "venom_pad_y", 3, 10, kPadValues},
    {230, 255, "venom_pad_lb", 4, 10, kPadValues}, {230, 256, "venom_pad_rb", 5, 10, kPadValues},
    {230, 257, "venom_pad_lt", 6, 10, kPadValues}, {230, 258, "venom_pad_rt", 7, 10, kPadValues},
    {230, 259, "venom_pad_l3", 8, 10, kPadValues}, {230, 260, "venom_pad_r3", 9, 10, kPadValues},
    {230, 261, "keyboard:a", 42, 60, nullptr},          {230, 262, "keyboard:b", 43, 60, nullptr},
    {230, 263, "keyboard:x", 18, 60, nullptr},          {230, 264, "keyboard:y", 6, 60, nullptr},
    {230, 265, "keyboard:lb", 17, 60, nullptr},         {230, 266, "keyboard:rb", 5, 60, nullptr},
    {230, 267, "keyboard:lt", 46, 60, nullptr},         {230, 268, "keyboard:rt", 41, 60, nullptr},
    {230, 269, "keyboard:start", 45, 60, nullptr},      {230, 270, "keyboard:back", 44, 60, nullptr},
    {230, 271, "keyboard:ls_press", 3, 60, nullptr},    {230, 272, "keyboard:rs_press", 22, 60, nullptr},
    {230, 273, "keyboard:dpad_up", 37, 60, nullptr},    {230, 274, "keyboard:dpad_down", 38, 60, nullptr},
    {230, 275, "keyboard:dpad_left", 39, 60, nullptr},  {230, 276, "keyboard:dpad_right", 40, 60, nullptr},
    {230, 277, "keyboard:ls_up", 23, 60, nullptr},      {230, 278, "keyboard:ls_down", 19, 60, nullptr},
    {230, 279, "keyboard:ls_left", 1, 60, nullptr},     {230, 280, "keyboard:ls_right", 4, 60, nullptr},
    {230, 281, "keyboard:ls_up_left", 0, 60, nullptr},  {230, 282, "keyboard:ls_up_right", 0, 60, nullptr},
    {230, 283, "keyboard:ls_down_left", 0, 60, nullptr}, {230, 284, "keyboard:ls_down_right", 0, 60, nullptr},
    {230, 285, "keyboard:rs_up", 9, 60, nullptr},       {230, 286, "keyboard:rs_down", 11, 60, nullptr},
    {230, 287, "keyboard:rs_left", 10, 60, nullptr},    {230, 288, "keyboard:rs_right", 12, 60, nullptr},
    {230, 289, "keyboard:rs_up_left", 21, 60, nullptr}, {230, 290, "keyboard:rs_up_right", 15, 60, nullptr},
    {230, 291, "keyboard:rs_down_left", 0, 60, nullptr}, {230, 292, "keyboard:rs_down_right", 0, 60, nullptr},
    {340, 341, "legacy:bareknuckle", 0, 1, nullptr},        // LEGACY > BAREKNUCKLE FIGHTS OFF/ON
    // Choices kept by fnc_dlc_unlock.cpp (kExtras): the camera adjustments and the EXTRAS tab.
    {220, 224, "extra:camera_distance", 2, 8, nullptr}, {220, 225, "extra:camera_height", 2, 7, nullptr},
    {220, 226, "extra:camera_side", 2, 5, nullptr},     {220, 227, "extra:camera_zoom", 2, 4, nullptr},
    {220, 228, "extra:camera_fp_zoom", 2, 4, nullptr},  {220, 229, "extra:camera_smooth", 2, 4, nullptr},
    {350, 351, "extra:skill_cap", 0, 4, nullptr},       {350, 352, "extra:dlc", 1, 1, nullptr},
    {350, 353, "extra:skip_movies", 1, 1, nullptr},          {350, 354, "extra:developer_menu", 0, 1, nullptr},
    {350, 355, "extra:stat_block", 0, 1, nullptr},       {350, 356, "extra:texture_memory", 0, 2, nullptr},
    {240, 241, "venom_update_request", 0, 7, nullptr},      // UPDATE GAME press row (label = state)
    // M4 ONLINE tab (300) and GYM tab (310): served by the runtime ("online:" rows).
    {300, 301, "online:online", 0, 1, nullptr},          {300, 302, "online:my_code", 0, 4, nullptr},
    {300, 303, "online:join", 0, 10, nullptr},           {300, 304, "online:status", 0, 6, nullptr},
    {300, 305, "online:backup_identity", 0, 5, nullptr}, {300, 306, "online:gym_tab", 0, 0, nullptr},
    {300, 307, "online:invite_1v1", 0, 5, nullptr},  // ux-fix: INVITE A FRIEND (1V1)
    {310, 311, "online:gym_status", 0, 6, nullptr},      {310, 312, "online:role", 0, 5, nullptr},
    {310, 313, "online:leave", 0, 3, nullptr},           {310, 314, "online:auto_accept", 0, 1, nullptr},
    {310, 315, "online:member_answering", 1, 1, nullptr}, {310, 316, "online:select", 0, 15, nullptr},
    {310, 317, "online:add_backup", 0, 2, nullptr},      {310, 318, "online:clear_backups", 0, 2, nullptr},
    {310, 319, "online:release", 0, 3, nullptr},         {310, 320, "online:new_code", 0, 4, nullptr},
    {310, 321, "online:revoke", 0, 2, nullptr},          {310, 322, "online:creator_transfer", 0, 2, nullptr},
    {310, 323, "online:renounce", 0, 3, nullptr},        {310, 324, "online:reclaim", 0, 2, nullptr},
    {310, 325, "online:dispute", 0, 15, nullptr},        {310, 326, "online:rule", 0, 5, nullptr},
    {310, 330, "online:skill_limit", 15, 15, nullptr},
    {310, 327, "online:readmit", 0, 2, nullptr},         {310, 328, "online:refound", 0, 2, nullptr},
};

inline bool IsKeyboardRow(const DisplayControl& c) { return std::strncmp(c.flag, "keyboard:", 9) == 0; }
inline bool IsVenomActionRow(const DisplayControl& c) { return c.id == venom_rows::kResetRow; }
inline bool IsLegacyRow(const DisplayControl& c) { return c.id == 341; }
inline bool IsExtraRow(const DisplayControl& c) { return fnc_extra_is(int(c.id)); }
inline bool IsOnlineRow(const DisplayControl& c) { return std::strncmp(c.flag, "online:", 7) == 0; }  // M4

// M4: rows whose label changed outside a row call (popups, gym events) are redrawn; when ONLINE
// (NEXT START) changes (the first-time notice accepted in its popup), venom-settings is saved.
void StartGymDirtyWatcher();

const DisplayControl* FindControlByIdAnyCategory(uint32_t id);
const DisplayControl* FindControlById(uint32_t category, uint32_t id) {
  for (const auto& c : kDisplayControls) {
    if (c.id == id && c.category == category) return &c;
  }
  return nullptr;
}

const DisplayControl* FindDisplayControl(PPCContext& ctx, uint8_t* base,
                                          uint32_t caller) {
  if (!REXCVAR_GET(venom_native_sbs_settings) || ctx.lr != caller ||
      !FindControlById(ctx.r4.u32, ctx.r5.u32)) {
    return nullptr;
  }
  venom_sbs_profile::EnsureLoaded();
  const auto category = ObserveSettingsArg(base, 0);
  const auto id = ObserveSettingsArg(base, 1);
  const auto manager_vtable = ReadSettingsWord(base, ctx.r3.u32);
  static std::atomic_uint rejected{0};
  if (category.type != 7 || category.word != ctx.r4.u32 || id.type != 7 ||
      id.word != ctx.r5.u32 || manager_vtable != 0x82209514u) {
    if (rejected.fetch_add(1, std::memory_order_relaxed) < 32) {
      REXLOG_INFO("VENOM_NATIVE_DISPLAY_REJECT reason=args id={} cat_type={} cat={} r4={} id_type={} id={} vtable={:08x}",
                  ctx.r5.u32, category.type, category.word, ctx.r4.u32, id.type, id.word,
                  manager_vtable.value_or(0));
    }
    return nullptr;
  }
  const auto& control = *FindControlById(category.word, id.word);
  if (IsOnlineRow(control)) StartGymDirtyWatcher();  // M4
  if (!IsKeyboardRow(control) && !IsVenomActionRow(control) && !IsOnlineRow(control) &&
      !IsLegacyRow(control) && !IsExtraRow(control) && !rex::cvar::GetFlagInfo(control.flag)) {
    // A row whose feature is not in this build: answer its default and ignore changes (never
    // hand a Venom id to the game's settings manager).
    if (rejected.fetch_add(1, std::memory_order_relaxed) < 32) {
      REXLOG_INFO("VENOM_NATIVE_DISPLAY unregistered flag={} (row inert)", control.flag);
    }
  }
  return &control;
}

std::optional<uint32_t> GetDisplayControl(const DisplayControl& control) {
  // v0.1.9 rows that are not plain cvars.
  if (venom_rows::Capturing(control.id)) {
    return venom_rows::IsPadRow(control.id) ? venom_rows::kPadCaptureLabel : venom_rows::kKeyCaptureLabel;
  }
  if (venom_rows::IsPadRow(control.id)) return uint32_t(venom_rows::PadGet(int(control.id - venom_rows::kPadFirstRow)));
  if (IsVenomActionRow(control)) return venom_rows::g_reset_done.exchange(false) ? 1u : 0u;
  if (IsKeyboardRow(control)) return venom_rows::KeyGet(control.id - venom_rows::kKeyFirstRow);
  if (control.id == 241) return uint32_t(venom_update::g_row_state.load());
  if (IsLegacyRow(control)) return fnc_legacy_bareknuckle_get() ? 1u : 0u;
  if (IsExtraRow(control)) return uint32_t(fnc_extra_get(int(control.id)));
  if (IsOnlineRow(control))  // M4: the runtime owns these rows
    return uint32_t(std::clamp(venom_online_title::GymRowValue(int(control.id)), 0, int(control.max_value)));
  if (control.id == 205) {  // ux-fix: RESOLUTION: label 3 = "1X (ONLINE LOCK)"
    venom_display_settings::EnsureLoaded();
    return venom_online_lock::Locked() ? 3u : uint32_t(venom_display_settings::g_player_scale_index.load());
  }
  if (!rex::cvar::GetFlagInfo(control.flag)) return control.default_value;
  const auto value = rex::cvar::GetFlagByName(control.flag);
  if (control.max_value == 1) {
    if (value == "true") return 1;
    if (value == "false") return 0;
    return std::nullopt;
  }
  if (control.values) {
    for (uint32_t i = 0; i <= control.max_value; ++i) {
      if (value == control.values[i]) return i;
    }
    return std::nullopt;
  }
  uint32_t index = 0;
  auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), index);
  if (ec != std::errc{} || ptr != value.data() + value.size() || index > control.max_value) {
    return std::nullopt;
  }
  return index;
}

const DisplayControl* FindControlByIdAnyCategory(uint32_t id) {
  for (const auto& c : kDisplayControls) {
    if (c.id == id) return &c;
  }
  return nullptr;
}

void StartGymDirtyWatcher() { venom_ui::Start(); }  // ux-fix: one watcher from the first pad poll

std::string DisplayControlValue(const DisplayControl& control, uint32_t index) {
  if (control.max_value == 1) return index ? "true" : "false";
  if (control.values) return control.values[index];
  return std::to_string(index);
}

bool ReturnDisplayInteger(PPCContext& ctx, uint8_t* base, uint32_t value,
                          uint32_t integer_caller) {
  constexpr uint32_t settings_result_holder = 0x82FB587Cu;
  if (ctx.r6.u32 != settings_result_holder) return false;
  const auto table = ReadSettingsWord(base, ctx.r6.u32);
  if (!table || *table < REX_IMAGE_BASE || *table - REX_IMAGE_BASE >= REX_IMAGE_SIZE - 16) {
    return false;
  }
  const auto slot = ReadSettingsWord(base, *table + 12);
  if (!slot || (*slot & 3u) || *slot < REX_CODE_BASE ||
      *slot - REX_CODE_BASE >= REX_CODE_SIZE) {
    return false;
  }
  auto* integer_method = REX_LOOKUP_FUNC(base, *slot);
  if (!integer_method) return false;

  const auto saved_lr = ctx.lr;
  ctx.r3.u64 = ctx.r6.u32;
  ctx.r4.u64 = value;
  ctx.ctr.u64 = *slot;
  ctx.lr = integer_caller;
  integer_method(ctx, base);
  ctx.lr = saved_lr;
  return true;
}
}  // namespace

extern "C" void sub_82DBA438(PPCContext& ctx, uint8_t* base) {
  const auto* control = FindDisplayControl(ctx, base, 0x82E6A674u);
  if (control && ReturnDisplayInteger(ctx, base, control->default_value, 0x82DBA5C4u)) {
    return;
  }
  __imp__sub_82DBA438(ctx, base);
}

extern "C" void sub_82DBA5E0(PPCContext& ctx, uint8_t* base) {
  // v0.1.9 markers from the wrapped key handler / row-refresh poll (never reach the game).
  if (REXCVAR_GET(venom_native_sbs_settings) && ctx.lr == 0x82E6A6FCu &&
      ctx.r4.u32 >= 4995u && ctx.r4.u32 <= venom_sbs_preview::kKeyMarker) {
    uint32_t answer = 0;
    if (ctx.r4.u32 == venom_sbs_preview::kKeyMarker) {
      // A (accept) while UPDATE GAME (240/241) is focused presses it; other keys are ignored.
      const uint32_t code = ctx.r5.u32;
      const uint32_t cat = venom_sbs_preview::g_focus_category.load();
      const uint32_t row = venom_sbs_preview::g_focus_setting.load();
      static std::atomic_uint logged{0};
      if (code < 1000 && logged.fetch_add(1) < 64) {
        REXLOG_INFO("VENOM_SETTINGS_KEY code={} focus_category={} focus_setting={}", code, cat, row);
      }
      if (cat == 240 && row == 241 && code == uint32_t(REXCVAR_GET(venom_settings_accept_code))) {
        venom_update::Request("accept");
      }
      if (venom_online_title::IsGymTab(cat) && venom_online_title::IsGymPressRow(row) &&
          code == uint32_t(REXCVAR_GET(venom_settings_accept_code))) {
        venom_online_title::GymRowSet(int(row), venom_online_title::kGymPress);  // M4
        venom_rows::MarkDirty(row);
      }
    } else if (ctx.r4.u32 == 4995u) {  // row index of the focused row in its tab (list refresh keeps it)
      answer = venom_rows::FocusedRowIndex();
    } else if (ctx.r4.u32 == venom_sbs_preview::kPollMarker) {
      answer = venom_rows::PopDirty();
    } else if (ctx.r4.u32 == venom_sbs_preview::kValueMarker &&
               (ctx.r5.u32 == venom_online_title::kVariantQueryBase + venom_online_title::kOnlineCategory ||
                ctx.r5.u32 == venom_online_title::kVariantQueryBase + venom_online_title::kGymCategory)) {
      answer = uint32_t(venom_online_title::GymVariant(int(ctx.r5.u32 - venom_online_title::kVariantQueryBase)));  // M4
    } else if (const auto* c = FindControlByIdAnyCategory(ctx.r5.u32)) {
      answer = GetDisplayControl(*c).value_or(c->default_value);
    }
    static std::atomic_uint marker_logs{0};
    if (marker_logs.fetch_add(1) < 40) {
      REXLOG_INFO("VENOM_ROWS_MARKER category={} setting={} answer={} r6={:08x}", ctx.r4.u32, ctx.r5.u32, answer, ctx.r6.u32);
      rex::FlushLogging();
    }
    ReturnDisplayInteger(ctx, base, answer, 0x82DBAD3Cu);
    return;
  }
  // sbs-preview-r1 focus/exit markers (category 4999..5999) from the wrapped Settings movie.
  if (REXCVAR_GET(venom_native_sbs_settings) && ctx.lr == 0x82E6A6FCu &&
      ctx.r4.u32 >= venom_sbs_preview::kExitMarker &&
      ctx.r4.u32 < venom_sbs_preview::kFocusMarkerBase + 1000) {
    const auto callback_type = ObserveSettingsArg(base, 2);
    venom_sbs_preview::OnMarker(ctx.r4.u32, ctx.r5.u32,
                                callback_type.type == 7 ? callback_type.word : UINT32_MAX);
    ReturnDisplayInteger(ctx, base, 0, 0x82DBAD3Cu);
    return;  // never reaches the game's settings manager
  }
  const auto* control = FindDisplayControl(ctx, base, 0x82E6A6FCu);
  if (control) {
    const auto value = GetDisplayControl(*control);
    if (value && ReturnDisplayInteger(ctx, base, *value, 0x82DBAD3Cu)) return;
  }
  __imp__sub_82DBA5E0(ctx, base);
}

extern "C" void sub_82DDDFC0(PPCContext& ctx, uint8_t* base) {
  const auto* control = FindDisplayControl(ctx, base, 0x82E6A790u);
  if (!control) {
    __imp__sub_82DDDFC0(ctx, base);
    return;
  }

  venom_ui_settings::SnapshotBoot();  // restart-only values as started, before the first change
  const auto input = ObserveSettingsArg(base, 2);
  if (input.type != 7 || input.word > (control->id == 205 ? 3u : control->max_value)) return;
  venom_sbs_preview::OnSetter(ctx.r5.u32);
  if (IsKeyboardRow(*control) || venom_rows::IsPadRow(control->id)) {
    // v0.1.9 press-to-bind: Left/Right (like A) starts a capture; the value list is never applied.
    if (venom_rows::g_capture.load() == venom_rows::kNone) venom_rows::StartCapture(control->id, "row");
    venom_rows::MarkDirty(control->id);
    return;
  }
  if (IsVenomActionRow(*control)) {
    venom_rows::ResetDefaults();
    return;
  }
  if (IsOnlineRow(*control)) {  // M4 ONLINE / GYM tabs: the runtime performs the change
    const int shown = venom_online_title::GymRowSet(int(control->id), int(input.word));
    REXLOG_INFO("VENOM_ONLINE_ROW id={} value={} shown={}", control->id, input.word, shown);
    venom_rows::MarkDirty(control->id);
    if (control->id == 301) {  // venom_online= for the next start; ux-fix: restart question, lock
      venom_ui::OnOnlineRowChanged("row");
      venom_rows::MarkDirty(205);
    }
    return;
  }
  if (IsLegacyRow(*control)) {  // applies to the next Legacy Mode fight
    fnc_legacy_bareknuckle_set(input.word != 0);
    REXLOG_INFO("VENOM_NATIVE_DISPLAY setting=venom_legacy_bareknuckle value={}", input.word);
    venom_ui_settings::Save();
    return;
  }
  if (IsExtraRow(*control)) {
    fnc_extra_set(int(control->id), int(input.word));
    REXLOG_INFO("VENOM_NATIVE_DISPLAY setting={} value={}", control->flag, input.word);
    venom_ui_settings::Save();
    return;
  }
  if (control->id == 241) {  // v0.1.9 UPDATE GAME: any change is a press
    REXLOG_INFO("VENOM_NATIVE_DISPLAY setting={} value={} (press)", control->flag, input.word);
    venom_update::Request("row");
    venom_rows::MarkDirty(241);
    return;
  }
  if (control->id == 234) {  // v0.1.9 CONTROLLER LAYOUT
    venom_rows::Layout(int(input.word));
    REXLOG_INFO("VENOM_NATIVE_DISPLAY setting=venom_controller_layout value={}", input.word);
    venom_ui_settings::Save();
    return;
  }
  if (control->id == 205) {  // ux-fix: RESOLUTION keeps the player's choice; locked to 1x online
    venom_display_settings::EnsureLoaded();
    if (venom_online_lock::Locked()) {
      REXLOG_INFO("VENOM_NATIVE_DISPLAY setting=venom_display_resolution value={} ignored (online lock: 1x)", input.word);
    } else if (input.word <= 2) {
      venom_display_settings::SetPlayerScaleIndex(int(input.word));
      venom_display_settings::Save();
      REXLOG_INFO("VENOM_NATIVE_DISPLAY setting=venom_display_resolution value={} saved=true", input.word);
    }
    venom_rows::MarkDirty(205);
    return;
  }
  if (std::strcmp(control->flag, "venom_display_restart") == 0) {
    REXLOG_INFO("VENOM_NATIVE_DISPLAY setting={} value={}", control->flag, input.word);
    // Any change of the row counts as a request: the toggle keeps showing what the player picked
    // (YES after a skipped request), so the next press may arrive as NO.
    venom_restart::Request();
    return;  // get always answers NO
  }
  if (!rex::cvar::GetFlagInfo(control->flag)) {
    REXLOG_INFO("VENOM_NATIVE_DISPLAY setting={} value={} ignored (not in this build)", control->flag,
                input.word);
    return;
  }
  const auto value = DisplayControlValue(*control, input.word);
  const bool saved = rex::cvar::SetFlagByName(control->flag, value);
  REXLOG_INFO("VENOM_NATIVE_DISPLAY setting={} value={} saved={}", control->flag, value, saved);
  if (saved && venom_ui_settings::IsSaved(control->flag)) venom_ui_settings::Save();
  if (saved && std::strcmp(control->flag, "venom_display_frame_rate") == 0) {
    venom_display_settings::ApplyFrameRate(ctx, base, venom_display_settings::kRates[input.word]);
    venom_display_settings::Save();
  } else if (saved && std::strcmp(control->flag, "venom_display_resolution") == 0) {
    venom_display_settings::Save();
  }
}

// ---------------------------------------------------------------------------
// Venom alt-enter-borderless-r1: Alt+Enter toggles borderless <-> windowed.
//
// The runtime already implements borderless desktop fullscreen: the
// `fullscreen` cvar (window.cpp, kHotReload) has a change callback registered
// in ReXApp::SetupPresentation (rex_app.cpp) that calls
// Window::SetFullscreen -> WindowSDL::ApplyNewFullscreen ->
// SDL_SetWindowFullscreen(window, bool) with a NULL display mode, which is
// SDL3 borderless desktop fullscreen (never exclusive). Nothing in the
// title or runtime binds Alt+Enter, and DXGI's own Alt+Enter is disabled by
// the D3D12 presenter (DXGI_MWA_NO_ALT_ENTER).
//
// This block subclasses the SDL main window (class "SDL_app", this process)
// from a small watcher thread, intercepts WM_SYSKEYDOWN VK_RETURN with the
// Alt context bit, flips the `fullscreen` cvar through
// rex::cvar::SetFlagByName (a kRuntime source, which outranks the
// launcher's --fullscreen command-line value), and swallows the Enter
// down/char/up messages so the keypress never reaches SDL, the MnK driver
// (keybind_start = "X,Return") or the guest. Start-up mode still comes from
// --fullscreen; Alt+Enter flips from whatever the cvar holds at that moment.
// ---------------------------------------------------------------------------
#include <cwchar>
#include <thread>

REXCVAR_DEFINE_BOOL(venom_alt_enter_borderless, true, "Venom/Display",
                    "Alt+Enter toggles borderless fullscreen and windowed mode");

namespace venom_window_mode {
namespace {

std::atomic<WNDPROC> g_prev_proc{nullptr};
std::atomic<HWND> g_hooked_hwnd{nullptr};
bool g_swallow_return_up = false;  // UI (window-owner) thread only.

bool FlagIsTrue(const std::string& value) {
  return value == "true" || value == "1" || value == "True" || value == "TRUE";
}

void ToggleBorderless() {
  const bool next = !FlagIsTrue(rex::cvar::GetFlagByName("fullscreen"));
  const bool applied = rex::cvar::SetFlagByName("fullscreen", next ? "true" : "false");
  if (applied) {
    REXLOG_INFO("VENOM_WINDOW_MODE borderless={} trigger=alt_enter", next);
  } else {
    REXLOG_WARN("VENOM_WINDOW_MODE borderless={} trigger=alt_enter rejected_by_cvar", next);
  }
}

LRESULT CALLBACK VenomWindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  constexpr LPARAM kAltContext = LPARAM(1) << 29;
  constexpr LPARAM kPreviousDown = LPARAM(1) << 30;
  if (REXCVAR_GET(venom_alt_enter_borderless)) {
    switch (msg) {
      case WM_KEYDOWN:
        if (wparam == VK_F11) {  // F11 does the same as Alt+Enter
          if (!(lparam & kPreviousDown)) ToggleBorderless();
          return 0;
        }
        break;
      case WM_SYSKEYDOWN:
        if (wparam == VK_RETURN && (lparam & kAltContext)) {
          if (!(lparam & kPreviousDown)) {  // ignore auto-repeat while held
            ToggleBorderless();
          }
          g_swallow_return_up = true;
          return 0;
        }
        break;
      case WM_SYSCHAR:
        if (wparam == '\r' && (lparam & kAltContext)) {
          return 0;  // no system-menu beep, no text input
        }
        break;
      case WM_KEYUP:
      case WM_SYSKEYUP:
        if (wparam == VK_F11) return 0;
        if (wparam == VK_RETURN && g_swallow_return_up) {
          g_swallow_return_up = false;
          return 0;
        }
        break;
      default:
        break;
    }
  }
  const WNDPROC prev = g_prev_proc.load(std::memory_order_acquire);
  return prev ? CallWindowProcW(prev, hwnd, msg, wparam, lparam)
              : DefWindowProcW(hwnd, msg, wparam, lparam);
}

BOOL CALLBACK FindSdlMainWindow(HWND hwnd, LPARAM out) {
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid != GetCurrentProcessId()) return TRUE;
  wchar_t cls[32] = {};
  if (!GetClassNameW(hwnd, cls, 32) || std::wcscmp(cls, L"SDL_app") != 0) return TRUE;
  if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
  *reinterpret_cast<HWND*>(out) = hwnd;
  return FALSE;
}

void InstallOn(HWND hwnd) {
  const auto current = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
  if (!current || current == &VenomWindowProc) return;
  g_prev_proc.store(current, std::memory_order_release);
  SetLastError(0);
  const auto replaced = reinterpret_cast<WNDPROC>(
      SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&VenomWindowProc)));
  if (!replaced && GetLastError() != 0) {
    REXLOG_WARN("VENOM_WINDOW_MODE alt_enter hook failed error={}", GetLastError());
    return;
  }
  if (replaced && replaced != current) {
    g_prev_proc.store(replaced, std::memory_order_release);
  }
  g_hooked_hwnd.store(hwnd, std::memory_order_release);
  REXLOG_INFO("VENOM_WINDOW_MODE alt_enter hook installed start_borderless={}",
              FlagIsTrue(rex::cvar::GetFlagByName("fullscreen")));
}

void WatchLoop() {
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    if (!REXCVAR_GET(venom_alt_enter_borderless)) continue;
    HWND hwnd = nullptr;
    EnumWindows(&FindSdlMainWindow, reinterpret_cast<LPARAM>(&hwnd));
    if (hwnd) InstallOn(hwnd);  // no-op once this HWND already uses our proc
  }
}

const bool g_watch_started = [] {
  std::thread(&WatchLoop).detach();
  return true;
}();

}  // namespace
}  // namespace venom_window_mode

// ===========================================================================
// >>> v019-camera BEGIN: in-fight camera switching (TV / first person / behind the boxer)
//
// How the game's fight camera works (TU2, addresses from the recompiled code's PPC listing):
//   *0x82FE9BCC                camera manager (vtable 0x8201C45C). Its per-frame Update is
//                              sub_8231D2B0(mgr, dt...): CameraWorld update (sub_8231BAF0), preset
//                              select + director update (sub_8231CCC0 -> sub_8231CAD8 -> sub_8231A540),
//                              then sub_82319F58 evaluates the logic blend into the Camera object.
//   mgr+4                      CameraPresetInternal: +4 CameraWorld, +8 Camera, +16/+20 directors.
//   mgr+13 (byte)              boxer sides swapped (sub_82317D48 maps boxer 0/1 through it).
//   mgr+36..+52                5 preset slots, -1 = empty; the first non-empty one is used
//                              (+56..+72 its blend type). Seen: slot 1 = replay presets (53),
//                              slot 2 = knock-down get-up view (23), slot 3 = intro/fight preset,
//                              slot 4 = base preset from game setting 9 (sub_82318BE0: setting
//                              1..6 -> preset 3,5,4,2,0,7, else 6). Live fight = preset 0..7.
//   Camera (96 bytes)          +4 fov (rad), +8 aspect, +12 near, +16 far, +32 forward (unit),
//                              +48 up, +64 position, +80 look distance. Units: feet, Y up.
//   CameraWorld+0/+4           CameraTargetBoxer per boxer (432 bytes): 11 tracked points at
//                              +16 + 32*i, each {rotation quat, position}; point 0 = head,
//                              2 = chest, 3 = pelvis, 10 = ground root.
//   Fight state machine       RoundState (vtable 0x82039600) enter = sub_823E3EF8 at the bell;
//                              AfterRoundState enter sub_823DCB28 / EndMatchState enter sub_823E2F08.
// The override runs after the game's own camera update (hook on sub_8231D2B0) and only while a
// round is running and the selected preset is a live-fight preset (0..7 in slot 3 or 4), so intros,
// replays, knock-down views, corner scenes, scorecards and menus keep the game's cameras. Mode 0 (TV)
// never writes anything; Back is only taken from the game while a round is live.
// ===========================================================================
REXCVAR_DEFINE_INT32(venom_camera_mode, 0, "Venom/Camera",
                     "In-fight camera: 0 TV (game camera), 1 first person, 2 behind the boxer. "
                     "Live; the launch value is the starting view.")
    .range(0, 2);
REXCVAR_DEFINE_BOOL(venom_camera_first_person, true, "Venom/Camera",
                    "Include the first-person view in the in-fight camera cycle");
REXCVAR_DEFINE_BOOL(venom_camera_cycle_button, true, "Venom/Camera",
                    "Back (and F2) cycles the camera during a fight: TV -> first person -> behind -> TV");
REXCVAR_DEFINE_DOUBLE(venom_camera_fp_fov, 1.10, "Venom/Camera",
                      "First-person vertical field of view in radians")
    .range(0.4, 1.8);
REXCVAR_DEFINE_DOUBLE(venom_camera_behind_fov, 0.90, "Venom/Camera",
                      "Behind-the-boxer vertical field of view in radians")
    .range(0.4, 1.8);
REXCVAR_DEFINE_DOUBLE(venom_camera_fp_forward, 0.45, "Venom/Camera",
                      "First-person eye offset in front of the head point, in feet")
    .range(0.0, 2.0);
REXCVAR_DEFINE_DOUBLE(venom_camera_behind_distance, 4.5, "Venom/Camera",
                      "Behind-the-boxer distance behind the head, in feet")
    .range(1.0, 20.0);
REXCVAR_DEFINE_DOUBLE(venom_camera_behind_height, 1.0, "Venom/Camera",
                      "Behind-the-boxer height above the head, in feet")
    .range(-2.0, 10.0);
REXCVAR_DEFINE_BOOL(venom_camera_log, false, "Venom/Camera", "Log the camera override once per second");
// v0.1.11: fight state for the GPU plugin's SBS depth-slider preview (read by name there).
REXCVAR_DEFINE_INT32(venom_sbs_fight_live, 0, "Venom/Display",
                     "Published by the title; not a user setting. 0 no live round, 1 live round running, "
                     "2 live round paused (fight frozen behind the pause / Settings menus)");

namespace venom_camera {
constexpr int kModes = 3;

inline uint32_t Phys(uint32_t a) { return a + (a >= 0xE0000000u ? 0x1000u : 0u); }
inline uint32_t U32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + Phys(a), 4);
  return __builtin_bswap32(v);
}
inline float F32(uint8_t* base, uint32_t a) {
  const uint32_t u = U32(base, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void PutF32(uint8_t* base, uint32_t a, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  u = __builtin_bswap32(u);
  std::memcpy(base + Phys(a), &u, 4);
}
inline bool Plausible(uint32_t p) { return p >= 0x40000000u && p < 0xF0000000u && !(p & 3u); }

struct V3 {
  float x = 0, y = 0, z = 0;
};
// Settings > CAMERA adjustments: the labels of rows 224..229 in Build-SbsSettingsOverlay.py. Index 2 is
// the default and keeps the cvar values.
inline float Pick(int id, const float* table, double own) {
  const int i = fnc_extra_get(id);
  return i == 2 ? float(own) : table[i];
}
constexpr float kDistance[] = {3, 4, 4.5f, 5, 6, 7, 8, 10, 12};
constexpr float kHeight[] = {0, 0.5f, 1, 1.5f, 1.8f, 2.5f, 3, 4};
constexpr float kSide[] = {-3, -1.5f, 0, 0.75f, 1.5f, 3};
constexpr float kZoom[] = {0.70f, 0.85f, 1, 1.15f, 1.3f};    // times the field of view
constexpr float kFollow[] = {1, 0.45f, 0.20f, 0.10f, 0.05f};  // share of the way per 60 Hz update
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
inline V3 ReadV3(uint8_t* base, uint32_t a) { return {F32(base, a), F32(base, a + 4), F32(base, a + 8)}; }
inline void WriteV4(uint8_t* base, uint32_t a, V3 v) {
  PutF32(base, a, v.x);
  PutF32(base, a + 4, v.y);
  PutF32(base, a + 8, v.z);
  PutF32(base, a + 12, 0.0f);
}
inline bool Finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

inline int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Live-fight state, published by the camera thread, read by the input poll.
std::atomic<int64_t> g_fight_ms{0};
// Fight state machine: RoundState entered (sub_823E3EF8) and not left yet.
std::atomic<bool> g_in_round{false};
// v0.1.10: camera manager seen by AfterUpdate, and the preset slots 0..2 at the last round_state_enter.
std::atomic<uint32_t> g_mgr{0};
std::atomic<int32_t> g_enter_slots[3] = {-1, -1, -1};
// v0.1.11: last camera Update of a live-fight preset during a round in which the boxers moved (any
// controller side). The fight simulation stops while paused, so a stale time = paused (venom_sbs_fight_live).
std::atomic<int64_t> g_live_camera_ms{0};

// Smoothed eye/target (camera thread only).
struct Smooth {
  bool valid = false;
  int mode = 0;
  V3 eye, target;
} g_smooth;

int NextMode(int mode) {
  for (int i = 1; i <= kModes; ++i) {
    const int next = (mode + i) % kModes;
    if (next == 1 && !venom_online_title::EffectiveBool("venom_camera_first_person",
                                                        REXCVAR_GET(venom_camera_first_person)))
      continue;
    return next;
  }
  return 0;
}

void Cycle(const char* trigger) {
  const int from = std::clamp(REXCVAR_GET(venom_camera_mode), 0, kModes - 1);
  const int to = NextMode(from);
  rex::cvar::SetFlagByName("venom_camera_mode", std::to_string(to));
  static const char* const kNames[] = {"tv", "first_person", "behind"};
  REXLOG_INFO("VENOM_CAMERA mode={} ({}) from={} trigger={}", to, kNames[to], from, trigger);
}

// v0.1.10: which boxer the local controller drives (see the GetControllerSide note above AfterUpdate).
struct LocalSide {
  int side = -1;  // 0 boxer 1, 1 boxer 2, -1 none
  int user = -1;
};
LocalSide FindLocalSide(uint8_t* base) {
  constexpr uint32_t kControllerSide = 0x83061F78u;  // int32[4], indexed by controller (pad user)
  LocalSide best;
  for (int u = 0; u < 4; ++u) {
    const int32_t s = int32_t(U32(base, kControllerSide + 4u * uint32_t(u)));
    if (s == 0 || s == 1) {
      best = {s, u};
      break;  // pad user 0 first, then the next controller on a side
    }
  }
  return best;
}

bool InFight() {
  return g_in_round.load(std::memory_order_relaxed) &&
         NowMs() - g_fight_ms.load(std::memory_order_relaxed) < 400;
}

// Called from fnc_inject_menu_state (sub_82801C40 mid-asm hook, after both XamInputGetState calls;
// r26 = user, r1+100 / r1+212 = the two big-endian button words the title ORs together).
void OnPadPoll(PPCContext& ctx, uint8_t* base) {
  if (ctx.r26.u32 != 0 ||
      !venom_online_title::EffectiveBool("venom_camera_cycle_button",
                                         REXCVAR_GET(venom_camera_cycle_button)))
    return;
  if (!InFight()) return;
  constexpr uint16_t kBack = 0x0020;
  uint8_t* w1 = base + ctx.r1.u32 + 100;
  uint8_t* w2 = base + ctx.r1.u32 + 212;
  const uint16_t b1 = uint16_t(w1[0] << 8 | w1[1]);
  const uint16_t b2 = uint16_t(w2[0] << 8 | w2[1]);
  const bool pad = ((b1 | b2) & kBack) != 0;
  if (pad) {  // the game never sees Back while it cycles the camera
    w1[1] = uint8_t(w1[1] & ~kBack);
    w2[1] = uint8_t(w2[1] & ~kBack);
  }
  bool key = false;
  if (HWND fg = GetForegroundWindow()) {
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    key = pid == GetCurrentProcessId() && (GetAsyncKeyState(VK_F2) & 0x8000) != 0;
  }
  static bool was_pad = false, was_key = false;
  if (pad && !was_pad) Cycle("back");
  else if (key && !was_key) Cycle("f2");
  was_pad = pad;
  was_key = key;
}

// After the game's camera update: replace the Camera with the selected view during a live fight.
void AfterUpdate(uint8_t* base, uint32_t mgr) {
  if (!Plausible(mgr)) return;
  int slot = -1, preset = -1;
  g_mgr.store(mgr, std::memory_order_relaxed);
  for (int i = 0; i < 5; ++i) {
    const int32_t v = int32_t(U32(base, mgr + 36 + 4 * i));
    if (v == -1) continue;
    // v0.1.10: a replay / get-up preset left in slot 0..2 since the round (re)started is stale.
    if (i <= 2 && g_in_round.load(std::memory_order_relaxed) &&
        v == g_enter_slots[i].load(std::memory_order_relaxed)) {
      static int32_t logged_stale[3] = {-9, -9, -9};
      if (logged_stale[i] != v) {
        logged_stale[i] = v;
        REXLOG_INFO("VENOM_CAMERA stale slot={} preset={} ignored (left over from before the round resumed)", i, v);
      }
      continue;
    }
    slot = i;
    preset = v;
    break;
  }
  if (g_in_round.load(std::memory_order_relaxed) && slot >= 3 && preset >= 0 && preset <= 7) {
    // v0.1.11: the camera keeps updating (same dt) behind the pause menu, but the fight simulation
    // stops: the boxers' tracked points (CameraWorld+0/+4 -> +16 + 32*i) stop moving. A round
    // counts as running while either boxer's head or pelvis moved in this update.
    static float last[12] = {};
    float now_pts[12] = {};
    const uint32_t pre = U32(base, mgr + 4);
    const uint32_t world = Plausible(pre) ? U32(base, pre + 4) : 0;
    for (int b = 0; b < 2 && Plausible(world); ++b) {
      const uint32_t boxer = U32(base, world + 4 * b);
      if (!Plausible(boxer)) continue;
      const V3 head = ReadV3(base, boxer + 16 + 32 * 0 + 16), pelvis = ReadV3(base, boxer + 16 + 32 * 3 + 16);
      const float v[6] = {head.x, head.y, head.z, pelvis.x, pelvis.y, pelvis.z};
      std::memcpy(now_pts + 6 * b, v, sizeof(v));
    }
    const bool moving = std::memcmp(now_pts, last, sizeof(last)) != 0;
    std::memcpy(last, now_pts, sizeof(last));
    if (moving) g_live_camera_ms.store(NowMs(), std::memory_order_relaxed);
  }
  const LocalSide local = FindLocalSide(base);
  {  // one line per round (and on change): which boxer the views follow
    static int logged_side = -9, logged_user = -9;
    static bool logged_round = false;
    const bool in_round_now = g_in_round.load(std::memory_order_relaxed);
    if (in_round_now && (!logged_round || local.side != logged_side || local.user != logged_user)) {
      if (local.side >= 0) {
        REXLOG_INFO("VENOM_CAMERA me=boxer{} (pad user {})", local.side + 1, local.user);
      } else {
        REXLOG_INFO("VENOM_CAMERA me=none (no local controller on a side: game camera, Back to the game)");
      }
      logged_side = local.side;
      logged_user = local.user;
    }
    logged_round = in_round_now;
  }
  const bool live = g_in_round.load(std::memory_order_relaxed) && slot >= 3 && preset >= 0 && preset <= 7 &&
                    local.side >= 0;
  {  // v0.1.10: one line whenever a preset slot or blend type changes (always on, cheap)
    int32_t s[5], b[5];
    for (int i = 0; i < 5; ++i) {
      s[i] = int32_t(U32(base, mgr + 36 + 4 * i));
      b[i] = int32_t(U32(base, mgr + 56 + 4 * i));
    }
    static int32_t last_s[5] = {-9, -9, -9, -9, -9}, last_b[5] = {-9, -9, -9, -9, -9};
    if (std::memcmp(s, last_s, sizeof(s)) != 0 || std::memcmp(b, last_b, sizeof(b)) != 0) {
      std::memcpy(last_s, s, sizeof(s));
      std::memcpy(last_b, b, sizeof(b));
      REXLOG_INFO("VENOM_CAMERA_SLOTS slots={},{},{},{},{} blend={},{},{},{},{} chosen_slot={} preset={} "
                  "in_round={} live={}",
                  s[0], s[1], s[2], s[3], s[4], b[0], b[1], b[2], b[3], b[4], slot, preset,
                  g_in_round.load(std::memory_order_relaxed), live);
    }
  }
  if (!live) {
    g_smooth.valid = false;
    return;
  }
  g_fight_ms.store(NowMs(), std::memory_order_relaxed);
  // Venom Online M1: during an online session the fight lockdown forces the game camera (v21:
  // the camera yaw feeds the pad input, sub_823187C0).
  int mode = std::clamp(venom_online_title::EffectiveI32("venom_camera_mode",
                                                         REXCVAR_GET(venom_camera_mode)),
                        0, kModes - 1);
  if (mode == 1 && !venom_online_title::EffectiveBool("venom_camera_first_person",
                                                      REXCVAR_GET(venom_camera_first_person)))
    mode = 2;
  if (mode == 0) {
    g_smooth.valid = false;
    return;
  }
  const uint32_t pre = U32(base, mgr + 4);
  if (!Plausible(pre)) return;
  const uint32_t world = U32(base, pre + 4), cam = U32(base, pre + 8);
  if (!Plausible(world) || !Plausible(cam)) return;
  // v0.1.10: CameraWorld+0 / +4 are boxer 1 / boxer 2; mgr+13 is never set by the game (only its
  // constructor writes it), so the views follow the controller side instead.
  const bool swapped = local.side == 1;
  const uint32_t me = U32(base, world + (swapped ? 4 : 0));
  const uint32_t them = U32(base, world + (swapped ? 0 : 4));
  if (!Plausible(me) || !Plausible(them)) return;
  const V3 my_head = ReadV3(base, me + 16 + 32 * 0 + 16);
  const V3 my_chest = ReadV3(base, me + 16 + 32 * 2 + 16);
  const V3 their_head = ReadV3(base, them + 16 + 32 * 0 + 16);
  const V3 their_chest = ReadV3(base, them + 16 + 32 * 2 + 16);
  if (!Finite(my_head) || !Finite(their_head) || !Finite(my_chest) || !Finite(their_chest)) return;
  // Horizontal direction from me to the opponent (the head points can lean; use chests).
  V3 dir = their_chest - my_chest;
  dir.y = 0;
  float d = Len(dir);
  if (d < 0.05f) return;
  dir = dir * (1.0f / d);
  V3 eye, target;
  float fov;
  if (mode == 1) {
    // Keep the eye in front of the own face but never inside the opponent (clinches).
    const V3 gap = their_head - my_head;
    const float along = gap.x * dir.x + gap.z * dir.z;
    const float forward = std::clamp(along - 1.4f, 0.0f, float(REXCVAR_GET(venom_camera_fp_forward)));
    eye = my_head + dir * forward;
    target = their_head * 0.7f + their_chest * 0.3f;
    fov = float(REXCVAR_GET(venom_camera_fp_fov)) * kZoom[fnc_extra_get(228)];
  } else {
    eye = my_head - dir * Pick(224, kDistance, REXCVAR_GET(venom_camera_behind_distance));
    eye.y += Pick(225, kHeight, REXCVAR_GET(venom_camera_behind_height));
    eye = eye + V3{-dir.z, 0, dir.x} * kSide[fnc_extra_get(226)];  // + = over the right shoulder
    target = their_head * 0.5f + their_chest * 0.5f;
    fov = float(REXCVAR_GET(venom_camera_behind_fov)) * kZoom[fnc_extra_get(227)];
  }
  // Light smoothing (frame-rate independent enough at 30-144 Hz): heads move fast on punches.
  if (!g_smooth.valid || g_smooth.mode != mode || Len(eye - g_smooth.eye) > 6.0f) {
    g_smooth = {true, mode, eye, target};
  } else {
    const int smooth = fnc_extra_get(229);
    const float ke = smooth == 2 && mode == 1 ? 0.25f : kFollow[smooth], kt = kFollow[smooth];
    g_smooth.eye = g_smooth.eye + (eye - g_smooth.eye) * ke;
    g_smooth.target = g_smooth.target + (target - g_smooth.target) * kt;
  }
  eye = g_smooth.eye;
  target = g_smooth.target;
  V3 look = target - eye;
  const float dist = Len(look);
  if (dist < 0.1f) return;
  const V3 fwd = look * (1.0f / dist);
  WriteV4(base, cam + 64, eye);
  WriteV4(base, cam + 32, fwd);
  WriteV4(base, cam + 48, V3{0, 1, 0});
  PutF32(base, cam + 80, dist);
  PutF32(base, cam + 4, fov);
  if (REXCVAR_GET(venom_camera_log)) {
    static int64_t last = 0;
    const int64_t now = NowMs();
    if (now - last >= 1000) {
      last = now;
      REXLOG_INFO("VENOM_CAMERA override mode={} preset={} slot={} swapped={} eye=({:.2f},{:.2f},{:.2f}) "
                  "fwd=({:.2f},{:.2f},{:.2f}) dist={:.2f} fov={:.2f}",
                  mode, preset, slot, swapped, eye.x, eye.y, eye.z, fwd.x, fwd.y, fwd.z, dist, fov);
    }
  }
}
}  // namespace venom_camera

extern "C" void __imp__sub_8231D2B0(PPCContext& __restrict ctx, uint8_t* base);
// Camera manager per-frame Update (vtable 0x8201C45C slot 3).
extern "C" void sub_8231D2B0(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t mgr = ctx.r3.u32;
  __imp__sub_8231D2B0(ctx, base);
  venom_camera::AfterUpdate(base, mgr);
}

// Fight state machine (state names registered by sub_823EA830): RoundState vtable 0x82039600,
// AfterRoundState 0x82039398, EndMatchState 0x82039478. Slot 11 (+44) runs when a state is entered.
extern "C" void __imp__sub_823E3EF8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_823E4130(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_823DCB28(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_823E2F08(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_823E32D0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_823DC3F0(PPCContext& __restrict ctx, uint8_t* base);
// venom-online-m5 (defined after the M3 section; no-ops unless the replay mode or a sidecar recording runs).
namespace venom_m5 {
bool Replay();                    // venom_replay_job is set (the runtime reports replay mode)
bool ReplayIsolate();             // replay: the recording ran with Venom's RNG isolation
void OnSimEnter(bool online);     // FSGameSimulation enter
void OnAbandoned();
bool OnAlign(uint8_t* base);      // alignment point (end of the first FightState-enter step); false = abort
void OnStepEntryPads(uint8_t* base, uint32_t sim, uint32_t frame);   // sub_822CAE70 (this+36)
void OnWorldUpdatePads(uint8_t* base, uint32_t pads, uint32_t frame); // sub_8236C300 r5
bool OnFrame(uint32_t frame, uint64_t hash);  // false = the replay asks to stop
void OnResult(int32_t winner, int32_t decision, uint32_t end_reason, uint32_t round, uint32_t kd0, uint32_t kd1);
void OnBoutSeed(uint32_t& seed);  // sub_826BE498 r3: recorded (record) / pinned (replay)
}  // namespace venom_m5
// venom-online-m3 (defined after the camera section; no-ops unless an online fight is running).
namespace venom_m3 {
void OnFightStateEnter(uint8_t* base, uint32_t fight_state);
void OnEndMatchEnter(uint8_t* base);
}  // namespace venom_m3
namespace venom_camera {
// v0.1.11: venom_sbs_fight_live = 0 outside a live round (intro, replays, knockdown count, between
// rounds, menus), 1 while the round runs (boxers moved in the last 250 ms), 2 while it is paused.
// The GPU preview stores gameplay frames only at 1 and shows the frozen one only at 1/2, so the
// pause / Settings menus' own backdrop scenes never replace the fighters the player paused on.
void PublishFightLive(const char* why) {
  static std::atomic<int> published{0};  // = the cvar default: nothing is set before the first round
  const bool in = g_in_round.load(std::memory_order_relaxed);
  const int64_t age = NowMs() - g_live_camera_ms.load(std::memory_order_relaxed);
  const int value = !in ? 0 : age < 250 ? 1 : 2;
  if (published.exchange(value) == value) return;
  rex::cvar::SetFlagByName("venom_sbs_fight_live", std::to_string(value));
  REXLOG_INFO("VENOM_SBS_FIGHT_LIVE value={} ({}) camera_age_ms={}", value, why, in ? age : -1);
}
const bool g_fight_live_started = [] {
  std::thread([] {
    for (;;) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      PublishFightLive("poll");
    }
  }).detach();
  return true;
}();
void SetRound(bool in, const char* why) {
  if (g_in_round.exchange(in) != in) REXLOG_INFO("VENOM_CAMERA round={} ({})", in, why);
  PublishFightLive(why);
}
// v0.1.10: remember what slots 0..2 hold when fighting (re)starts (see AfterUpdate).
void SnapshotEnterSlots(uint8_t* base, const char* why) {
  const uint32_t mgr = g_mgr.load(std::memory_order_relaxed);
  int32_t s[3] = {-1, -1, -1};
  if (Plausible(mgr)) {
    for (int i = 0; i < 3; ++i) s[i] = int32_t(U32(base, mgr + 36 + 4 * i));
  }
  for (int i = 0; i < 3; ++i) g_enter_slots[i].store(s[i], std::memory_order_relaxed);
  if (s[0] != -1 || s[1] != -1 || s[2] != -1) {
    REXLOG_INFO("VENOM_CAMERA {} slots0-2={},{},{} (treated as stale while they stay)", why, s[0], s[1], s[2]);
  }
}
constexpr uint32_t kAfterRoundStateVtable = 0x82039398u;
}  // namespace venom_camera
extern "C" void sub_823E3EF8(PPCContext& __restrict ctx, uint8_t* base) {  // RoundState enter
  __imp__sub_823E3EF8(ctx, base);
  venom_camera::SnapshotEnterSlots(base, "round_enter");
  venom_camera::SetRound(true, "round_state_enter");
}
extern "C" void sub_823E4130(PPCContext& __restrict ctx, uint8_t* base) {  // RoundState slot 12
  venom_camera::SetRound(false, "round_state_slot12");
  __imp__sub_823E4130(ctx, base);
}
extern "C" void sub_823DCB28(PPCContext& __restrict ctx, uint8_t* base) {  // AfterRoundState enter
  // v0.1.10: also GetupGameState's per-frame slot 7; only a real AfterRoundState clears the flag.
  if (venom_camera::Plausible(ctx.r3.u32) &&
      venom_camera::U32(base, ctx.r3.u32) == venom_camera::kAfterRoundStateVtable) {
    venom_camera::SetRound(false, "after_round_enter");
  }
  __imp__sub_823DCB28(ctx, base);
}
extern "C" void sub_823E2F08(PPCContext& __restrict ctx, uint8_t* base) {  // EndMatchState enter
  venom_camera::SetRound(false, "end_match_enter");
  __imp__sub_823E2F08(ctx, base);
  venom_m3::OnEndMatchEnter(base);  // venom-online-m3: result read from the simulation
}
// v0.1.10: FightState (vtable 0x820394B0) is the live fight. It is entered at the bell after RoundState and
// again when a knocked-down boxer gets up (GetupGameState -> FightState, no RoundState enter), and left at
// every knockdown (-> ReplayState / GetupGameState) and at the end of the round.
extern "C" void sub_823E32D0(PPCContext& __restrict ctx, uint8_t* base) {  // FightState enter (slot 11)
  const uint32_t fight_state = ctx.r3.u32;  // venom-online-m3
  __imp__sub_823E32D0(ctx, base);
  venom_m3::OnFightStateEnter(base, fight_state);  // venom-online-m3
  if (!venom_camera::g_in_round.load(std::memory_order_relaxed)) venom_camera::SnapshotEnterSlots(base, "fight_enter");
  venom_camera::SetRound(true, "fight_state_enter");
}
extern "C" void sub_823DC3F0(PPCContext& __restrict ctx, uint8_t* base) {  // FightState exit (slot 12)
  venom_camera::SetRound(false, "fight_state_exit");
  __imp__sub_823DC3F0(ctx, base);
}
// <<< v019-camera END

// ===========================================================================
// >>> venom-online-m3 BEGIN (Venom Online M3, online 1v1 fights; design v22 sections 4 and 6).
// Everything below is a no-op unless the runtime reports Online active AND a fight link to the
// matched opponent is up (VenomOnline_FightSimEnter() == 1). The runtime entry points are resolved
// with GetProcAddress, so this title still runs on an older runtime (then nothing happens here).
//
//  - Alignment (M0.5a section 6): frame 0 = the step after the first FightState enter of the bout.
//  - Per step: the game's own per-thread RNG isolation (sub_822CA698 0x822CA700..0x822CA718 and
//    0x822CAB08..0x822CAB0C) when the game's gate is closed and the lockdown forces
//    venom_online_rng_isolate; then the M0.5a state hash and running fight events go to the runtime
//    (signed chunk streams).
//  - Inputs: the game's own input packet (sub_82E051D0, buffer pointer at entry r1+132, length r3).
//  - Camera yaw (U13): the original online path quantizes the HOST's camera yaw into
//    *0x82FE1E34 + 108 (sub_822CA698 0x822CA8E0..0x822CA95C, host only: sync manager *0x82FE9BD0
//    ->+4->+6) and the online pad handler sub_8230D410 copies it into the sent pad's +28
//    (0x8230D50C..0x8230D520) before quantizing (sub_8230CB68); the packet builder quantizes the 7
//    analog floats +4..+28, so the yaw travels in the input stream. When that object is absent
//    during an online fight, the yaw in every consumed pad is locked to its default (the constant
//    the object is constructed with, *0x82004F98, sub_824B4EB0 0x824B4FA8).
//  - Bout seed (sub_826BE498 r3): reported for the cross-check; the game exchanges it itself
//    (host draws sub_824AFEE8, client copies sub_824ACBC8 / sub_824ACCD8).
//  - Desync (U8): sub_824B3188 tolerates up to 10 desyncs in a time window by re-seeding and
//    re-syncing (state 9, sub_824B04C8 / sub_824B2D48) when NetworkGame+336 is set, otherwise posts
//    event 7 (fatal) and a BugSentry report (sub_822ABEE8). Online, Venom clears +336 so the first
//    desync is fatal (design: a desync voids the fight) and the BugSentry upload is skipped and
//    logged locally (the allowlist blocks its host anyway).
// ===========================================================================
extern "C" void __imp__sub_822CBF38(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_822CA698(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_822CAE70(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8236C300(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82E051D0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_826BE498(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_824B3188(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_822ABEE8(PPCContext& __restrict ctx, uint8_t* base);
// Game functions called (not replaced) on the simulation thread.
extern "C" void sub_826BE338(PPCContext& __restrict ctx, uint8_t* base);  // -> r3 = rng+2568
extern "C" void sub_826BE3C8(PPCContext& __restrict ctx, uint8_t* base);  // per-thread mode on
extern "C" void sub_826BE350(PPCContext& __restrict ctx, uint8_t* base);  // seed this thread's stream
extern "C" void sub_826BE3B8(PPCContext& __restrict ctx, uint8_t* base);  // next seed -> rng+2568
extern "C" void sub_826BE3D8(PPCContext& __restrict ctx, uint8_t* base);  // per-thread mode off

namespace venom_m3 {
using venom_camera::Phys;
using venom_camera::Plausible;
using venom_camera::U32;

constexpr uint32_t kRngRoot = 0x82FE9BD8u;
constexpr uint32_t kNetGameMgr = 0x82FE1E34u;     // online game object; +108 host-quantized yaw
constexpr uint32_t kDefaultYaw = 0x82004F98u;     // its initial +108 value (sub_824B4EB0)
constexpr uint32_t kStatusManagerVtable = 0x820349A0u;
constexpr uint32_t kHealthVtable = 0x82034A68u;
constexpr uint32_t kStatsVtable = 0x82034550u;
constexpr uint32_t kScoringManagerVtable = 0x8203486Cu;
constexpr uint32_t kWorldUpdateReturn = 0x822CA9ECu;
constexpr uint32_t kPadOffset = 36;
constexpr size_t kPadBytes = 4 * 56;
constexpr int kStatCount = 116;
constexpr int kStatKnockdowns = 75;

struct Api {
  int (*sim_enter)();
  void (*frame)(uint32_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t);
  void (*input)(const uint8_t*, uint32_t);
  void (*seed)(uint32_t, uint32_t);
  void (*result)(int32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
  void (*abandoned)();
  int (*desync)(uint32_t);
  int (*bugsentry)(const char*, const char*);
  void (*yaw)(int, float);
};
template <typename F>
F Resolve(const char* name) {
  HMODULE m = venom_online_title::RuntimeModule();
  return m ? reinterpret_cast<F>(GetProcAddress(m, name)) : nullptr;
}
const Api& A() {
  static const Api a = {
      Resolve<int (*)()>("VenomOnline_FightSimEnter"),
      Resolve<void (*)(uint32_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t)>("VenomOnline_FightFrame"),
      Resolve<void (*)(const uint8_t*, uint32_t)>("VenomOnline_FightInput"),
      Resolve<void (*)(uint32_t, uint32_t)>("VenomOnline_FightSeed"),
      Resolve<void (*)(int32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)>(
          "VenomOnline_FightResult"),
      Resolve<void (*)()>("VenomOnline_FightAbandoned"),
      Resolve<int (*)(uint32_t)>("VenomOnline_GameDesync"),
      Resolve<int (*)(const char*, const char*)>("VenomOnline_BugSentryLocal"),
      Resolve<void (*)(int, float)>("VenomOnline_YawStatus"),
  };
  return a;
}

inline uint8_t* Ptr(uint8_t* base, uint32_t a) { return base + Phys(a); }
inline uint8_t U8(uint8_t* base, uint32_t a) { return *Ptr(base, a); }

struct Fnv {
  uint64_t h = 14695981039346656037ull;
  void Bytes(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
  }
  void Word(uint32_t v) {
    uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
    Bytes(b, 4);
  }
};

// Simulation thread only.
struct Bout {
  bool online = false;   // VenomOnline_FightSimEnter() said this simulation is an online fight
  bool pending = false;  // first FightState enter seen; align at the end of this step
  bool armed = false;
  uint32_t context_fight = 0, context_clock = 0, match = 0, sim = 0;
  uint32_t frame = 0;
  bool logged_isolation = false;
  // ux-fix r50: hash-input dumps (frames 0, 1, 600, 3000 and the first frames of each new round).
  uint32_t dump_round = 0, dump_round_left = 0, dump_rounds = 0;
} g;

uint32_t RngObject(uint8_t* base) {
  const uint32_t root = U32(base, kRngRoot);
  if (!Plausible(root)) return 0;
  const uint32_t rng = U32(base, root + 68);
  return Plausible(rng) ? rng : 0;
}

uint32_t StatusManager(uint8_t* base) {
  if (!Plausible(g.match)) return 0;
  const uint32_t sm = U32(base, g.match + 28);
  return Plausible(sm) && U32(base, sm) == kStatusManagerVtable ? sm : 0;
}

uint32_t StatEntry(uint8_t* base, uint32_t sm, uint32_t boxer, int stat) {
  const uint32_t stats = U32(base, U32(base, sm + 24) + 4 * boxer);
  if (!Plausible(stats) || U32(base, stats) != kStatsVtable) return 0;
  const uint32_t table = U32(base, stats + 16);
  if (!Plausible(table)) return 0;
  const uint32_t entry = U32(base, table + 4 * uint32_t(stat));
  return Plausible(entry) ? entry : 0;
}

struct Events {
  uint32_t round = 0, end_reason = 0, kd[2] = {0, 0};
  int32_t winner = -2, decision = 0;
  uint32_t judges[2] = {0, 0};
};

Events ReadEvents(uint8_t* base) {
  Events e;
  if (Plausible(g.context_fight)) {
    e.round = U32(base, g.context_fight + 28);
    e.end_reason = U32(base, g.context_fight + 44);
  }
  if (const uint32_t sm = StatusManager(base)) {
    const uint32_t n = std::min<uint32_t>(U32(base, sm + 16), 2);
    for (uint32_t i = 0; i < n; ++i)
      if (const uint32_t entry = StatEntry(base, sm, i, kStatKnockdowns)) e.kd[i] = U32(base, entry);
  }
  if (Plausible(g.match)) {
    const uint32_t sc = U32(base, g.match + 32);
    if (Plausible(sc) && U32(base, sc) == kScoringManagerVtable) {
      e.winner = int32_t(U32(base, sc + 4));
      e.decision = int32_t(U32(base, sc + 8));
      for (uint32_t b = 0; b < 2; ++b)
        for (uint32_t j = 0; j < 3; ++j) e.judges[b] += U32(base, sc + 200 + 192 * b + 4 * j);
    }
  }
  return e;
}

// ux-fix r50: Venom state hash v2 (v1 = the M0.5a definition: m05a/src/fnc_hooks.cpp StateHash).
// v1 hashed raw guest blocks that hold per-process values, so two processes in the same fight state
// never agreed (UX49 fight 2254ad3e7d64d4ea: DESYNC from frame 0 although both read the same outcome).
// Evidence: both sides' frame-0 alignment snapshots (M5 replay-own.vside) differ only in the health
// object's heap-pointer words below; the consumed pads agree except the camera yaw at a round break.
// v2 = v1 with: a version word first; those words hashed as kMaskedWord. Both copies must run v2.
// ux-fix desync-pads: v3 = v2 with the pad's local input-time words masked (see kPadStamp).
// v0.1.29: v4 = v3 without the pad block once the fight is decided (StateContextFight +44, the end reason,
// is set). The two sides stop exchanging presses there, but the simulation runs on through the walk-out
// and the scorecard, so each side then sees only its own buttons (fight e4ce7205: decided at frame 79817,
// 438 of 438 differing hashes after it are frames whose pads differ). Everything else, the end reason
// included, stays hashed to the last frame, so sides that disagree about the outcome still differ.
constexpr uint32_t kStateHashVersion = 0x56480004u;  // "VH" 4: the first hashed word
constexpr uint32_t kMaskedWord = 0x4D41534Bu;        // "MASK": hashed in place of a per-process word
// Health object (vtable 0x82034A68, 328 bytes) words that hold guest heap pointers (offsets from the
// object; the hash reads +12..+327).
constexpr uint32_t kHealthPointerSlots[] = {52, 56, 60, 64, 84, 88, 92, 96, 100, 104, 300, 308, 312, 316, 320, 324};
constexpr uint32_t kPadStride = 56, kPadYaw = 28;  // PadInput: +28 camera yaw (the M3 yaw lock's word)
// ux-fix desync-pads: PadInput +40 = press/auto-repeat time (KeTimeStampBundle tick count, ms) and +48 =
// the auto-repeat button mask. The game's per-step edge layer (sub_822CAE70 -> sub_822D1AC8 ->
// sub_826BD960 -> sub_826BD6D8, once per pad slot) writes them from the local clock (sub_82C674C8) for
// every slot, the remote one included, and the repeat fires when (now - last stamp) > mgr+5528; so the
// two copies differ on the frames a button goes down or repeats (fight c8bbd4b7: 932 of 932 differing
// hashes within the sidecar range). Held buttons (+0), press/release edges (+32/+36), the consumed mask
// (+44) and the analog words stay hashed.
constexpr uint32_t kPadStamp = 40, kPadRepeat = 48;
inline bool PadLocalWord(uint32_t off) {
  const uint32_t o = off % kPadStride;
  return o == kPadYaw || o == kPadStamp || o == kPadRepeat;
}

// The hashed byte stream, optionally written out as labelled hex (hash-input dumps).
struct HashFeed {
  Fnv f;
  std::string* dump = nullptr;
  size_t pos = 0, col = 0;
  std::string notes;
  void Section(const char* label, uint32_t guest) {
    if (!dump) return;
    char b[200];
    std::snprintf(b, sizeof b, "# %s guest=%08X stream+%zu\n", label, guest, pos);
    *dump += b;
    col = 0;
    notes.clear();
  }
  void End() {
    if (!dump) return;
    if (col) *dump += '\n';
    if (!notes.empty()) *dump += "# masked (offset=value):" + notes + "\n";
    col = 0;
    notes.clear();
  }
  void Out(const uint8_t* p, size_t n) {
    f.Bytes(p, n);
    pos += n;
    if (!dump) return;
    static const char* hx = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
      if (col == 32) { *dump += '\n'; col = 0; }
      *dump += hx[p[i] >> 4];
      *dump += hx[p[i] & 15];
      ++col;
    }
  }
  void Word(uint32_t v) {
    const uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
    Out(b, 4);
  }
  // A raw guest block, word by word (same bytes as hashing the block raw); a word for which
  // mask(offset in block, value) is true is hashed as kMaskedWord.
  template <typename M>
  void Block(uint8_t* base, uint32_t addr, uint32_t len, M mask) {
    for (uint32_t off = 0; off < len; off += 4) {
      const uint32_t v = U32(base, addr + off);
      if (!mask(off, v)) { Word(v); continue; }
      Word(kMaskedWord);
      if (dump) {
        char b[32];
        std::snprintf(b, sizeof b, " +%u=%08x", off, v);
        notes += b;
      }
    }
  }
};

inline bool HealthPointerSlot(uint32_t object_off) {
  for (uint32_t s : kHealthPointerSlots)
    if (s == object_off) return true;
  return false;
}

uint64_t StateHash(uint8_t* base, std::string* dump = nullptr) {
  HashFeed f;
  f.dump = dump;
  char label[96];
  f.Section("version", 0);
  f.Word(kStateHashVersion);
  f.End();
  f.Section("frame", 0);
  f.Word(g.frame);
  f.End();
  const bool decided = Plausible(g.context_fight) && U32(base, g.context_fight + 44) != 0;
  if (decided) {
    f.Section("pad not hashed: the fight is decided", 0);
    f.Word(kMaskedWord);
    f.End();
  } else if (Plausible(g.sim)) {
    f.Section("pad (PadInput[4] at sim+36; yaw +28, input time +40, repeat mask +48 of each pad masked)", g.sim + kPadOffset);
    f.Block(base, g.sim + kPadOffset, uint32_t(kPadBytes), [](uint32_t off, uint32_t) { return PadLocalWord(off); });
    f.End();
  }
  if (Plausible(g.context_fight)) {
    f.Section("context_fight +28 +32 +44 +48 +104", g.context_fight);
    for (uint32_t off : {28u, 32u, 44u, 48u, 104u}) f.Word(U32(base, g.context_fight + off));
    f.End();
  }
  if (Plausible(g.context_clock)) {
    const uint32_t clock = U32(base, g.context_clock + 8);
    if (Plausible(clock)) {
      f.Section("clock +12 +16 +20 +24", clock);
      for (uint32_t off : {12u, 16u, 20u, 24u}) f.Word(U32(base, clock + off));
      f.End();
    }
  }
  if (const uint32_t sm = StatusManager(base)) {
    const uint32_t n = std::min<uint32_t>(U32(base, sm + 16), 2);
    f.Section("boxer count", sm + 16);
    f.Word(n);
    f.End();
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t health = U32(base, U32(base, sm + 28) + 4 * i);
      std::snprintf(label, sizeof label, "boxer %u health +12..+327 (pointer slots masked)", i);
      f.Section(label, health + 12);
      if (Plausible(health) && U32(base, health) == kHealthVtable)
        f.Block(base, health + 12, 328 - 12, [](uint32_t off, uint32_t) { return HealthPointerSlot(off + 12); });
      else f.Word(0xFFFFFFFFu);
      f.End();
      for (int st = 0; st < kStatCount; ++st) {
        const uint32_t entry = StatEntry(base, sm, i, st);
        std::snprintf(label, sizeof label, "boxer %u stat %d (64 bytes, pointer-like words masked)", i, st);
        f.Section(label, entry);
        if (entry) f.Block(base, entry, 64, [](uint32_t, uint32_t v) { return Plausible(v); });
        else f.Word(0xFFFFFFFFu);
        f.End();
      }
    }
  }
  if (Plausible(g.match)) {
    const uint32_t sc = U32(base, g.match + 32);
    if (Plausible(sc) && U32(base, sc) == kScoringManagerVtable) {
      f.Section("scoring +4..+403 (pointer-like words masked), +412", sc + 4);
      f.Block(base, sc + 4, 400, [](uint32_t, uint32_t v) { return Plausible(v); });
      f.Word(U32(base, sc + 412));
      f.End();
    }
  }
  if (const uint32_t rng = RngObject(base)) {
    const uint32_t gen = rng + 2576;
    f.Section("rng +2568, MT 624 words, next offset, words left", rng + 2568);
    f.Word(U32(base, rng + 2568));
    f.Out(Ptr(base, gen), 624 * 4);
    f.Word(U32(base, gen + 2496) - gen);
    f.Word(U32(base, gen + 2500));
    f.End();
  }
  return f.f.h;
}

// ux-fix r50: hash-input dumps. Frames 0, 1, 600, 3000 and the first 3 frames of each new round
// (at most 4 rounds) of an online fight.
// ux-fix r52: extra dump frames from VENOM_HASH_DUMP_FRAMES ("a-b,c,d-e", inclusive, default "600-700",
// read once, at most 2000 extra frames, garbage ignored).
const std::vector<uint32_t>& ExtraDumpFrames() {
  static const std::vector<uint32_t> frames = [] {
    constexpr size_t kCap = 2000;
    std::vector<uint32_t> out;
    const char* env = std::getenv("VENOM_HASH_DUMP_FRAMES");
    const std::string spec = env ? env : "600-700";
    size_t i = 0;
    while (i <= spec.size() && out.size() < kCap) {
      size_t e = spec.find(',', i);
      if (e == std::string::npos) e = spec.size();
      const std::string tok = spec.substr(i, e - i);
      i = e + 1;
      const size_t dash = tok.find('-');
      const std::string as = dash == std::string::npos ? tok : tok.substr(0, dash);
      const std::string bs = dash == std::string::npos ? tok : tok.substr(dash + 1);
      auto num = [](const std::string& t, uint32_t& v) {
        if (t.empty() || t.size() > 9) return false;
        uint64_t x = 0;
        for (char c : t) {
          if (c < '0' || c > '9') return false;
          x = x * 10 + uint32_t(c - '0');
        }
        v = uint32_t(x);
        return true;
      };
      uint32_t a = 0, b = 0;
      if (!num(as, a) || !num(bs, b) || b < a) continue;
      for (uint64_t f = a; f <= b && out.size() < kCap; ++f) out.push_back(uint32_t(f));
    }
    REXLOG_INFO("[VENOM-ONLINE-M3] hash dump extra frames: {} (VENOM_HASH_DUMP_FRAMES)", out.size());
    return out;
  }();
  return frames;
}

bool HashDumpFrame(uint32_t frame, uint32_t round) {
  if (frame == 0) g.dump_round = round;
  bool dump = frame == 0 || frame == 1 || frame == 600 || frame == 3000;
  if (!dump) {
    const auto& extra = ExtraDumpFrames();
    dump = std::find(extra.begin(), extra.end(), frame) != extra.end();
  }
  if (round != g.dump_round) {
    g.dump_round = round;
    if (g.dump_rounds < 4) {
      ++g.dump_rounds;
      g.dump_round_left = 3;
    }
  }
  if (g.dump_round_left) {
    --g.dump_round_left;
    dump = true;
  }
  return dump;
}

void WriteHashInput(uint32_t frame, uint64_t hash, uint32_t round, const std::string& text) {
  using FightCurrentFn = int (*)(uint8_t*, int, int*, int*, int*, char*, int);
  static const auto fight_current = Resolve<FightCurrentFn>("VenomOnline_FightCurrent");
  char dir[1024] = {};
  int setup_len = 0, we_a = 0, slot_a = 0;
  const bool have = fight_current && fight_current(nullptr, 0, &setup_len, &we_a, &slot_a, dir, int(sizeof dir)) == 1;
  char head[256];
  std::snprintf(head, sizeof head,
                "VENOM_HASH_INPUT v2 frame %u round %u state_hash %016llx side %s boxer_of_a %d\n"
                "# hex = the exact bytes fed to FNV-1a 64; each section: label, guest address, stream offset\n",
                frame, round, static_cast<unsigned long long>(hash), have ? (we_a ? "a" : "b") : "?", slot_a);
  if (have && dir[0]) {
    const std::filesystem::path file = std::filesystem::path(dir) / ("hash-input-" + std::to_string(frame) + ".txt");
    std::ofstream o(file, std::ios::binary | std::ios::trunc);
    if (o) {
      o << head << text;
      o.close();
      if (!o.fail()) {
        REXLOG_INFO("[VENOM-ONLINE-M3] state hash v2 input of frame {} -> {}", frame, file.string());
        return;
      }
    }
  }
  // No fight folder: runtime.log, chunked, one line per chunk.
  std::string flat = std::string(head) + text;
  for (char& c : flat)
    if (c == '\n') c = '|';
  constexpr size_t kChunk = 1800;
  for (size_t i = 0, part = 0; i < flat.size(); i += kChunk, ++part)
    REXLOG_INFO("VENOM_HASH_INPUT frame={} part={}/{} {}", frame, part, (flat.size() + kChunk - 1) / kChunk,
                flat.substr(i, kChunk));
}

bool GameIsolates(uint8_t* base, uint32_t sim) {
  const uint32_t info = U32(base, sim + 28);
  if (!Plausible(info)) return false;
  const uint32_t obj = U32(base, info + 8);
  return Plausible(obj) && U8(base, obj + 8) == 0;
}

void CallGuest(PPCContext& ctx, uint8_t* base, PPCFunc* fn, uint32_t r3 = 0, bool set_r3 = false,
               uint32_t* out_r3 = nullptr) {
  const PPCContext saved = ctx;
  if (set_r3) ctx.r3.u64 = r3;
  fn(ctx, base);
  if (out_r3) *out_r3 = ctx.r3.u32;
  ctx = saved;
}

void Reset() {
  g.pending = g.armed = false;
  g.context_fight = g.context_clock = g.match = g.sim = 0;
  g.frame = 0;
  g.dump_round = g.dump_round_left = g.dump_rounds = 0;
}

void OnFightStateEnter(uint8_t* base, uint32_t fs) {
  if (!g.online || g.armed || g.pending || !Plausible(fs)) return;
  g.context_fight = U32(base, fs + 112);
  g.context_clock = U32(base, fs + 116);
  g.match = U32(base, fs + 124);
  g.pending = true;
}

void OnEndMatchEnter(uint8_t* base) {
  if (!g.armed) return;
  const Events e = ReadEvents(base);
  if (A().result)
    A().result(e.winner, e.decision, e.end_reason, e.round, e.kd[0], e.kd[1], e.judges[0], e.judges[1]);
  venom_m5::OnResult(e.winner, e.decision, e.end_reason, e.round, e.kd[0], e.kd[1]);  // venom-online-m5
  REXLOG_INFO("[VENOM-ONLINE-M3] end match frames={} winner={} decision={} end_reason={} kd={},{}", g.frame,
              e.winner, e.decision, e.end_reason, e.kd[0], e.kd[1]);
  Reset();
  g.online = false;
}
}  // namespace venom_m3

// FSGameSimulation enter (vtable 0x8200E78C slot 4): a new simulation.
extern "C" void sub_822CBF38(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m3;
  if (venom_online_title::Active()) {
    if ((g.armed || g.pending) && A().abandoned) A().abandoned();
    if (g.armed || g.pending) venom_m5::OnAbandoned();  // venom-online-m5
    Reset();
    g.online = A().sim_enter && A().sim_enter() == 1;
    if (g.online) REXLOG_INFO("[VENOM-ONLINE-M3] online fight simulation entered");
    venom_m5::OnSimEnter(g.online);  // venom-online-m5: sidecar recording of this online fight
  } else if (venom_m5::Replay()) {   // venom-online-m5: M5a replay mode (no Blaze, no GameManager)
    if (g.armed || g.pending) venom_m5::OnAbandoned();
    Reset();
    g.online = true;  // the M3 alignment, isolation and hash path, fed from the recording
    venom_m5::OnSimEnter(false);
    REXLOG_INFO("[VENOM-ONLINE-M5] replay mode: fight simulation entered");
  }
  __imp__sub_822CBF38(ctx, base);
}

// One simulation step (from sub_822CAE70).
extern "C" void sub_822CA698(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m3;
  const uint32_t sim = ctx.r3.u32;
  bool isolate = false;
  if (g.online && Plausible(sim) &&
      (venom_m5::Replay() ? venom_m5::ReplayIsolate()  // venom-online-m5: as recorded
                          : venom_online_title::EffectiveBool("venom_online_rng_isolate", false))) {
    const bool game = GameIsolates(base, sim);
    if (!g.logged_isolation) {
      g.logged_isolation = true;
      REXLOG_INFO("[VENOM-ONLINE-M3] rng isolation online: game path active={} (Venom mirrors it only "
                  "when false)", game);
    }
    if (!game) {
      uint32_t seed = 0;
      CallGuest(ctx, base, sub_826BE338, 0, false, &seed);
      CallGuest(ctx, base, sub_826BE3C8);
      CallGuest(ctx, base, sub_826BE350, seed, true);
      isolate = true;
    }
  }
  __imp__sub_822CA698(ctx, base);
  if (isolate) {
    CallGuest(ctx, base, sub_826BE3B8);
    CallGuest(ctx, base, sub_826BE3D8);
  }
  if (g.pending) {
    g.pending = false;
    g.armed = true;
    g.frame = 0;
    if (!venom_m5::OnAlign(base)) {  // venom-online-m5: setup image / alignment snapshot (record or replay)
      g.armed = false;
      g.online = false;
    }
    return;  // frame 0 is the next step
  }
  if (!g.armed) return;
  if (venom_m5::Replay()) {  // venom-online-m5: the replay's state-hash stream
    if (!venom_m5::OnFrame(g.frame, StateHash(base))) {
      g.armed = false;
      g.online = false;
      return;
    }
  } else if (A().frame) {
    const Events e = ReadEvents(base);
    if (g.frame == 0)
      REXLOG_INFO("[VENOM-ONLINE-M3] state hash v4 (ux-fix r50: per-process pointer words and pad yaw masked; desync-pads: pad input time/repeat masked; pads left out once the fight is decided)");
    const bool dump = HashDumpFrame(g.frame, e.round);  // ux-fix r50
    std::string hash_input;
    const uint64_t hash = StateHash(base, dump ? &hash_input : nullptr);
    if (dump) WriteHashInput(g.frame, hash, e.round, hash_input);
    A().frame(g.frame, hash, e.round, e.end_reason, e.kd[0], e.kd[1]);
  }
  ++g.frame;
}

extern "C" void sub_822CAE70(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m3;
  if (g.online && Plausible(ctx.r3.u32)) g.sim = ctx.r3.u32;
  if (g.armed && Plausible(ctx.r3.u32)) venom_m5::OnStepEntryPads(base, ctx.r3.u32, g.frame);  // venom-online-m5
  __imp__sub_822CAE70(ctx, base);
}

// World update: the simulation consumes PadInput[4] (r5), after sub_822CA698 set the yaw.
extern "C" void sub_8236C300(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m3;
  if (g.online && ctx.lr == kWorldUpdateReturn && Plausible(ctx.r5.u32)) {
    const bool synced = Plausible(U32(base, kNetGameMgr));
    uint32_t bits = U32(base, kDefaultYaw);
    float yaw;
    std::memcpy(&yaw, &bits, 4);
    if (!synced) {
      uint8_t* pads = Ptr(base, ctx.r5.u32);
      for (int k = 0; k < 4; ++k) {
        uint8_t* q = pads + 56 * k + 28;
        q[0] = uint8_t(bits >> 24); q[1] = uint8_t(bits >> 16); q[2] = uint8_t(bits >> 8); q[3] = uint8_t(bits);
      }
    }
    if (A().yaw && !venom_m5::Replay()) A().yaw(synced ? 1 : 0, yaw);
    if (g.armed) venom_m5::OnWorldUpdatePads(base, ctx.r5.u32, g.frame);  // venom-online-m5 (after the yaw lock)
  }
  __imp__sub_8236C300(ctx, base);
}

// The game's own input packet builder (frame, 7 quantized analog bytes incl. the yaw, flags, the
// 12-byte sync record when it changed). r3 = length on return.
extern "C" void sub_82E051D0(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m3;
  const uint32_t buf = g.online ? U32(base, ctx.r1.u32 + 132) : 0;
  __imp__sub_82E051D0(ctx, base);
  // ux-fix r111 (diagnostic): every pkg112c fight recorded input_word 0 and no 'P' lines, so this
  // hook never delivered a packet. Log the first few calls to show whether it runs at all.
  static std::atomic<uint32_t> calls{0};
  if (const uint32_t c = calls.fetch_add(1, std::memory_order_relaxed); c < 3)
    REXLOG_INFO("[VENOM-ONLINE-M3] input packet builder call {} online={} buf={:#x} len={} input_hook={}", c,
                g.online, buf, ctx.r3.u32, A().input != nullptr);
  if (g.online && Plausible(buf) && A().input) {
    const uint32_t len = std::min<uint32_t>(ctx.r3.u32, 40);
    A().input(Ptr(base, buf), len);
  }
}

// Gameplay RNG Seed through its vtable (sub_822CABB0 at bout start; sub_824B2D48 on a resync).
extern "C" void sub_826BE498(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m3;
  if (venom_online_title::Active() && A().seed) A().seed(ctx.r3.u32, uint32_t(ctx.lr));
  if (g.online) {  // venom-online-m5: record the bout seed / pin the recorded one in replay mode
    uint32_t seed = ctx.r3.u32;
    venom_m5::OnBoutSeed(seed);
    ctx.r3.u64 = seed;
  }
  __imp__sub_826BE498(ctx, base);
}

// NetworkGame desync handler.
extern "C" void sub_824B3188(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m3;
  const uint32_t ng = ctx.r3.u32;
  if (venom_online_title::Active() && A().desync && Plausible(ng) && A().desync(g.frame) == 1) {
    *Ptr(base, ng + 336) = 0;  // no resync tolerance: the first desync takes the fatal path
    REXLOG_INFO("[VENOM-ONLINE-M3] game desync detected at frame {}: fatal path (fight void)", g.frame);
  }
  __imp__sub_824B3188(ctx, base);
}

// BugSentry "Reporting Desync" upload: logged locally, never uploaded online.
extern "C" void sub_822ABEE8(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m3;
  if (venom_online_title::Active() && A().bugsentry) {
    auto str = [&](uint32_t a) -> std::string {
      if (!Plausible(a & ~3u) && a < 0x40000000u) return {};
      std::string r;
      for (uint32_t i = 0; i < 128; ++i) {
        const char c = char(U8(base, a + i));
        if (!c) break;
        r.push_back(c);
      }
      return r;
    };
    const std::string a = str(ctx.r3.u32), b = str(ctx.r4.u32);
    if (A().bugsentry(a.c_str(), b.c_str()) == 1) return;
  }
  __imp__sub_822ABEE8(ctx, base);
}
// <<< venom-online-m3 END

// ===========================================================================
// >>> venom-online-m5 BEGIN (Venom Online M5a / M5; design v22 6.5, 8 M5a)
//
// Two modes, both served by the runtime (venom_online_m5.cpp) and resolved with GetProcAddress, so this
// title still runs on an older runtime (then nothing below does anything):
//
//  1. Replay mode (M5a, `--venom_replay_job=<file>`; venom_online=false): the bounded menu route reaches
//     Play Now; when the game commits its fight setup (sub_82D3E4D8: the fight-launch save of
//     FightSetupInfo for modes 1..10, which runs before the bout loads [I]) the recorded FightSetupInfo
//     bytes (kM5FsiRanges) are written into *0x82FE1E30; the recorded bout seed is pinned at
//     sub_826BE498; at the M3 alignment point the setup is compared with the recording (mismatch aborts),
//     the gameplay RNG state (+2568, MT words, offset, count) is restored from the alignment snapshot and
//     the rest of the snapshot is compared; then the recorded PadInput[4] block is written at the step
//     entry (sub_822CAE70 this+36) and at the world update (sub_8236C300 r5, after the yaw) of every
//     frame. The M0.5a state hash of every frame and the EndMatchState outcome go to the runtime, which
//     writes the ReplayOutput and exits.
//  2. Sidecar recording (online fights, venom_online_replay_record): the same points copy the setup
//     image, the bout seed, the alignment snapshot and the consumed pads to the runtime, which seals the
//     signed sidecar next to M3's records.
//
// Static evidence (m5\M5_FINDINGS.md 2): GameSetup *0x82FE1E30 is the 756-byte "FightSetupInfo" object
// (sub_822CC5D8, ctor sub_823702D8, init sub_8236E9F8: +52 mode, +368 seed = -1, two 28-byte corner
// records); MatchReplayXmsManager (sub_82D3F928) restores a FightSetupInfo for its replays through
// sub_82D3E240 / sub_82D3E160 -> sub_82D3B650 (the FightSetupInfoSaveData load, vtable 0x821F2B48).
// ===========================================================================
extern "C" void __imp__sub_82D3E4D8(PPCContext& __restrict ctx, uint8_t* base);

namespace venom_m5 {
using venom_camera::Plausible;
using venom_camera::U32;
using venom_m3::Ptr;

constexpr uint32_t kGameSetupPtr = 0x82FE1E30u;     // FightSetupInfo (756 bytes)
constexpr uint32_t kGameSettingsPtr = 0x82FEA050u;  // GameSettings (148 bytes)
constexpr size_t kFsiBytes = 756, kSettingsBytes = 148, kPadBytes = 4 * 56;
struct Range {
  uint32_t off, len;
};
// = m5lib kFsiRanges: the vtable (+0), inner +8..+15 (pointer-like), the members built by sub_8236E7B8
// (+460..+491), +496 and the string at +500 stay the game's own.
constexpr Range kM5FsiRanges[] = {{4, 8}, {20, 440}, {492, 4}};

struct Api {
  int (*mode)();
  void (*sim_enter)(int);
  int (*setup_image)(uint8_t*, int);
  int (*setup_seen)(const uint8_t*, int, const uint8_t*, int);
  int (*align)(uint8_t*, int, int);
  int (*seed)(uint32_t*, int);
  int (*pads)(uint32_t, uint8_t*, int, int);
  int (*frame)(uint32_t, uint64_t);
  void (*result)(int32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t);
  void (*abandoned)();
};
const Api& A() {
  static const Api a = {
      venom_m3::Resolve<int (*)()>("VenomOnline_ReplayMode"),
      venom_m3::Resolve<void (*)(int)>("VenomOnline_ReplaySimEnter"),
      venom_m3::Resolve<int (*)(uint8_t*, int)>("VenomOnline_ReplaySetupImage"),
      venom_m3::Resolve<int (*)(const uint8_t*, int, const uint8_t*, int)>("VenomOnline_ReplaySetupSeen"),
      venom_m3::Resolve<int (*)(uint8_t*, int, int)>("VenomOnline_ReplayAlign"),
      venom_m3::Resolve<int (*)(uint32_t*, int)>("VenomOnline_ReplaySeed"),
      venom_m3::Resolve<int (*)(uint32_t, uint8_t*, int, int)>("VenomOnline_ReplayPads"),
      venom_m3::Resolve<int (*)(uint32_t, uint64_t)>("VenomOnline_ReplayFrame"),
      venom_m3::Resolve<void (*)(int32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t)>("VenomOnline_ReplayResult"),
      venom_m3::Resolve<void (*)()>("VenomOnline_ReplayAbandoned"),
  };
  return a;
}
int Mode() { return A().mode ? A().mode() : 0; }
bool Replay() {
  static const bool on = Mode() == 2;  // fixed for the process (launch cvar)
  return on;
}
// Online fights always run with Venom's RNG isolation (venom_online_rng_isolate is forced "true" by the lockdown).
bool ReplayIsolate() { return true; }

// Guest memory, big-endian words.
inline void W32(uint8_t* base, uint32_t a, uint32_t v) {
  uint8_t* p = Ptr(base, a);
  p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
}
inline void PutW(std::vector<uint8_t>& o, uint32_t v) {
  o.push_back(uint8_t(v >> 24)); o.push_back(uint8_t(v >> 16)); o.push_back(uint8_t(v >> 8)); o.push_back(uint8_t(v));
}
inline void PutB(std::vector<uint8_t>& o, const uint8_t* p, size_t n) { o.insert(o.end(), p, p + n); }

// Alignment snapshot: the bytes the M0.5a state hash reads, in a fixed logical order, so it can be
// compared (and its RNG part restored) in another process where heap addresses may differ.
//   "VA1" | n | ctx-fight words | clock words | per boxer: health +12..+327, 116 stat entries |
//   scoring +4..+403, +412 | RNG: +2568, 624 MT words, next-word offset, words left
// The RNG block is the last 4 + 2496 + 4 + 4 bytes.
constexpr size_t kRngBlock = 4 + 624 * 4 + 4 + 4;
bool Snapshot(uint8_t* base, std::vector<uint8_t>& o) {
  using namespace venom_m3;
  o.clear();
  o.push_back('V'); o.push_back('A'); o.push_back('1');
  const uint32_t sm = StatusManager(base);
  const uint32_t n = sm ? std::min<uint32_t>(U32(base, sm + 16), 2) : 0;
  o.push_back(uint8_t(n));
  if (!Plausible(g.context_fight)) return false;
  for (uint32_t off : {28u, 32u, 44u, 48u, 104u}) PutW(o, U32(base, g.context_fight + off));
  const uint32_t clock = Plausible(g.context_clock) ? U32(base, g.context_clock + 8) : 0;
  for (uint32_t off : {12u, 16u, 20u, 24u}) PutW(o, Plausible(clock) ? U32(base, clock + off) : 0u);
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t health = U32(base, U32(base, sm + 28) + 4 * i);
    if (Plausible(health) && U32(base, health) == kHealthVtable) PutB(o, Ptr(base, health + 12), 328 - 12);
    else o.insert(o.end(), 328 - 12, 0xFF);
    for (int st = 0; st < kStatCount; ++st) {
      const uint32_t entry = StatEntry(base, sm, i, st);
      if (entry) PutB(o, Ptr(base, entry), 64);
      else o.insert(o.end(), 64, 0xFF);
    }
  }
  const uint32_t sc = Plausible(g.match) ? U32(base, g.match + 32) : 0;
  if (Plausible(sc) && U32(base, sc) == kScoringManagerVtable) {
    PutB(o, Ptr(base, sc + 4), 400);
    PutW(o, U32(base, sc + 412));
  } else {
    o.insert(o.end(), 404, 0xFF);
  }
  const uint32_t rng = RngObject(base);
  if (!rng) return false;
  const uint32_t gen = rng + 2576;
  PutW(o, U32(base, rng + 2568));
  PutB(o, Ptr(base, gen), 624 * 4);
  PutW(o, U32(base, gen + 2496) - gen);
  PutW(o, U32(base, gen + 2500));
  return true;
}
// Replay: restore the RNG block, require the rest to be identical.
bool RestoreAlign(uint8_t* base, const std::vector<uint8_t>& rec, std::string& why) {
  std::vector<uint8_t> cur;
  if (!Snapshot(base, cur)) {
    why = "alignment objects not found";
    return false;
  }
  if (rec.size() != cur.size() || rec.size() < kRngBlock + 4) {
    why = "alignment snapshot layout differs";
    return false;
  }
  const size_t head = rec.size() - kRngBlock;
  if (std::memcmp(rec.data(), cur.data(), head) != 0) {
    why = "fight state at alignment differs from the recording (boxers / clock / scoring)";
    return false;
  }
  const uint32_t rng = venom_m3::RngObject(base);
  const uint32_t gen = rng + 2576;
  const uint8_t* p = rec.data() + head;
  auto rd = [&](size_t i) { return uint32_t(p[i]) << 24 | uint32_t(p[i + 1]) << 16 | uint32_t(p[i + 2]) << 8 | p[i + 3]; };
  const uint32_t offset = rd(4 + 624 * 4), left = rd(4 + 624 * 4 + 4);
  if (offset > 624 * 4 || left > 624) {
    why = "recorded RNG state out of range";
    return false;
  }
  W32(base, rng + 2568, rd(0));
  std::memcpy(Ptr(base, gen), p + 4, 624 * 4);
  W32(base, gen + 2496, gen + offset);
  W32(base, gen + 2500, left);
  return true;
}

bool g_recording = false;

void OnSimEnter(bool online) {
  if (A().sim_enter) A().sim_enter(online ? 1 : 0);
  g_recording = !Replay() && Mode() == 1;
}
void OnAbandoned() {
  if (A().abandoned) A().abandoned();
  g_recording = false;
}

bool OnAlign(uint8_t* base) {
  if (!Replay() && !g_recording) return true;
  const uint32_t fsi = U32(base, kGameSetupPtr), gs = U32(base, kGameSettingsPtr);
  if (!Plausible(fsi)) return !Replay();
  const uint8_t* settings = Plausible(gs) ? Ptr(base, gs) : nullptr;
  if (A().setup_seen && A().setup_seen(Ptr(base, fsi), int(kFsiBytes), settings, settings ? int(kSettingsBytes) : 0) != 1) {
    REXLOG_INFO("[VENOM-ONLINE-M5] replay aborted: the game's setup differs from the recording");
    return false;
  }
  std::vector<uint8_t> snap;
  if (Replay()) {
    std::vector<uint8_t> rec(64 * 1024);
    const int n = A().align ? A().align(rec.data(), int(rec.size()), 1) : 0;
    rec.resize(size_t(n > 0 ? n : 0));
    std::string why;
    if (rec.empty() || !RestoreAlign(base, rec, why)) {
      REXLOG_INFO("[VENOM-ONLINE-M5] replay aborted at alignment: {}", why.empty() ? "no snapshot" : why);
      if (A().abandoned) A().abandoned();
      return false;
    }
    REXLOG_INFO("[VENOM-ONLINE-M5] replay aligned: setup matches, RNG state restored, frame 0 is the next step");
    return true;
  }
  if (Snapshot(base, snap) && A().align) A().align(snap.data(), int(snap.size()), 0);
  return true;
}

void OnStepEntryPads(uint8_t* base, uint32_t sim, uint32_t frame) {
  if (!Replay() || !A().pads) return;
  uint8_t pads[kPadBytes];
  if (A().pads(frame, pads, int(kPadBytes), 1) == 1) std::memcpy(Ptr(base, sim + venom_m3::kPadOffset), pads, kPadBytes);
}
void OnWorldUpdatePads(uint8_t* base, uint32_t pads_addr, uint32_t frame) {
  if (!Plausible(pads_addr) || !A().pads) return;
  if (Replay()) {
    uint8_t pads[kPadBytes];
    if (A().pads(frame, pads, int(kPadBytes), 1) == 1) std::memcpy(Ptr(base, pads_addr), pads, kPadBytes);
  } else if (g_recording) {
    A().pads(frame, Ptr(base, pads_addr), int(kPadBytes), 0);
  }
}
bool OnFrame(uint32_t frame, uint64_t hash) { return A().frame ? A().frame(frame, hash) == 1 : true; }
void OnResult(int32_t winner, int32_t decision, uint32_t end_reason, uint32_t round, uint32_t kd0, uint32_t kd1) {
  if ((Replay() || g_recording) && A().result) A().result(winner, decision, end_reason, round, kd0, kd1);
  g_recording = false;
}
void OnBoutSeed(uint32_t& seed) {
  if (!A().seed) return;
  if (Replay()) {
    uint32_t s = 0;
    if (A().seed(&s, 0) == 1) seed = s;
  } else if (g_recording) {
    A().seed(&seed, 1);
  }
}
}  // namespace venom_m5

// The fight-launch save of FightSetupInfo (modes 1..10; allocates the 212-byte FightSetupInfoSaveData).
// Replay mode: the recorded setup goes into the game's FightSetupInfo first, so the bout loads it.
extern "C" void sub_82D3E4D8(PPCContext& __restrict ctx, uint8_t* base) {
  using namespace venom_m5;
  if (Replay() && A().setup_image) {
    const uint32_t fsi = U32(base, kGameSetupPtr);
    uint8_t img[kFsiBytes];
    if (Plausible(fsi) && A().setup_image(img, int(kFsiBytes)) == 1) {
      for (const Range& r : kM5FsiRanges) std::memcpy(Ptr(base, fsi + r.off), img + r.off, r.len);
      REXLOG_INFO("[VENOM-ONLINE-M5] replay: recorded FightSetupInfo written before the fight launch");
    }
  }
  __imp__sub_82D3E4D8(ctx, base);
}
// M5a replay turbo (venom_replay_turbo, replay mode only). sub_827C90F0 is the FrameTimer "due" check
// called by the timer's Run (sub_827C9570): unless the timer is paused (+69), it adds the wall time since the
// last check (timebase via sub_827C9678) to +104 and reports due when +112 + +104 >= +72 (the period). The
// LoopSimulation timer *0x82FE1D34 runs in mode 0, whose tick (sub_827C9178) advances by the fixed period
// regardless of wall time (M0.5a 5), so reporting it due early changes when steps run, not what they compute.
// Only that timer, only while the aligned replay is armed; menus, intros and the render timer stay paced.
extern "C" void __imp__sub_827C90F0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_827C90F0(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t timer = ctx.r3.u32;
  __imp__sub_827C90F0(ctx, base);
  if (!venom_m5::Replay() || !venom_m3::g.armed) return;
  static const auto turbo = venom_m3::Resolve<int (*)()>("VenomOnline_ReplayTurbo");
  static const bool on = turbo && turbo() == 1;
  if (on && timer == venom_camera::U32(base, 0x82FE1D34u) && venom_m3::U8(base, timer + 69) == 0) ctx.r3.u64 = 1;
}
// <<< venom-online-m5 END


// ===========================================================================
// v019-graphics BEGIN: graphics preset, persisted graphics settings, live frame-rate apply.
//
// venom_graphics_preset (int, live): 0 custom (changes nothing), 1 low ("potato"), 2 default,
// 3 max. Selecting 1-3 writes the other settings:
//   preset  frame rate              resolution  venom_antialiasing  venom_texture_filtering  venom_crowd
//   1 low   30                      1x          0 off               0 game default           false
//   2 def   60                      1x          0 off               -1 runtime default (4x)  true
//   3 max   144/120/60 (display Hz) 3x          2 FXAA high         16                       true
// Frame rate goes through venom_display_frame_rate + fnc_frame_rate and is applied live on the
// next title input poll (sub_82801C40, guest thread) with the same locked setter the DISPLAY menu
// uses; resolution goes through venom_display_resolution (next launch / RESTART TO APPLY). Both
// are saved to venom-display-settings like the DISPLAY rows.
//
// Persistence: <user_data_root>/venom-graphics-settings
//   "VENOM_GRAPHICS_1\n<preset>\n<antialiasing>\n<texture_filtering>\n<crowd 0|1>\n
//    <fps_counter 0|1>\n<fps_in_title 0|1>\n<vsync 0|1>\n"
// loaded once when the frame timer is built (values given on the command line win) and saved
// whenever one of those cvars changes (menu row, F1 hotkey, console). The cvars themselves live in
// the GPU plugin (venom_antialiasing, venom_texture_filtering, venom_crowd, venom_fps_counter,
// venom_fps_in_title) and the runtime (venom_vsync); a missing one is skipped.
// Outside this section: one declaration + one call in sub_827C9378 (startup) and one call in
// sub_82801C40 (live frame rate), each marked "v019-graphics".
// ===========================================================================
REXCVAR_DEFINE_INT32(venom_graphics_preset, 0, "Venom/Graphics",
                     "Graphics preset (live): 0 custom, 1 low, 2 default, 3 max")
    .range(0, 3);

namespace venom_graphics_preset {
std::atomic<int> g_pending_rate{0};
std::atomic<bool> g_loaded{false};

constexpr const char* kPersisted[] = {"venom_graphics_preset", "venom_antialiasing",
                                      "venom_texture_filtering", "venom_crowd",
                                      "venom_fps_counter", "venom_fps_in_title", "venom_vsync"};

inline std::filesystem::path Path() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->user_data_root() / "venom-graphics-settings" : std::filesystem::path{};
}

inline std::string BoolText(const std::string& value) {
  return (value == "true" || value == "1") ? "1" : "0";
}

void Save() {
  if (!g_loaded.load()) return;
  const auto path = Path();
  if (path.empty()) return;
  std::string text = "VENOM_GRAPHICS_1\n";
  for (const char* name : kPersisted) {
    std::string value = rex::cvar::GetFlagByName(name);
    const auto* info = rex::cvar::GetFlagInfo(name);
    if (info && info->type == rex::cvar::FlagType::Boolean) value = BoolText(value);
    if (!info || value.empty()) value = "-";
    text += value + "\n";
  }
  auto temp = path;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
    if (!out) return;
  }
  std::error_code ec;
  std::filesystem::rename(temp, path, ec);
  REXLOG_INFO("VENOM_GRAPHICS_SETTINGS saved={} path={}", !ec, path.string());
}

inline int MaxRateIndexForDisplay() {
  DEVMODEW mode{};
  mode.dmSize = sizeof(mode);
  int hz = 60;
  if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1) {
    hz = int(mode.dmDisplayFrequency);
  }
  return hz >= 143 ? 3 : hz >= 119 ? 2 : 1;  // 144 / 120 / 60 (venom_display_settings::kRates)
}

void Apply(int preset, const char* reason) {
  struct Values {
    int rate_index, scale_index, antialiasing, filtering;
    bool crowd;
  };
  Values v{};
  switch (preset) {
    case 1: v = {0, 0, 0, 0, false}; break;
    case 2: v = {1, 0, 0, -1, true}; break;
    case 3: v = {MaxRateIndexForDisplay(), 2, 2, 16, true}; break;
    default:
      REXLOG_INFO("VENOM_GRAPHICS_PRESET preset={} reason={} (custom: nothing changed)", preset, reason);
      return;
  }
  venom_display_settings::EnsureLoaded();
  rex::cvar::SetFlagByName("venom_antialiasing", std::to_string(v.antialiasing));
  rex::cvar::SetFlagByName("venom_texture_filtering", std::to_string(v.filtering));
  const bool crowd_ok = rex::cvar::SetFlagByName("venom_crowd", v.crowd ? "true" : "false");
  rex::cvar::SetFlagByName("venom_display_frame_rate", std::to_string(v.rate_index));
  venom_display_settings::SetPlayerScaleIndex(v.scale_index);  // ux-fix: the cvar stays 1x online
  const int rate = venom_display_settings::kRates[v.rate_index];
  const bool rate_changed = std::abs(REXCVAR_GET(fnc_frame_rate) - double(rate)) > 0.5;
  rex::cvar::SetFlagByName("fnc_frame_rate", std::to_string(rate));
  if (rate_changed && g_fnc_frame_timer.load(std::memory_order_acquire)) {
    g_pending_rate.store(rate);  // applied on the guest thread by Poll()
  }
  venom_display_settings::Save();
  REXLOG_INFO("VENOM_GRAPHICS_PRESET preset={} reason={} frame_rate={} pending={} scale={}x "
              "antialiasing={} filtering={} crowd={} crowd_registered={}",
              preset, reason, rate, g_pending_rate.load(), v.scale_index + 1, v.antialiasing,
              v.filtering, v.crowd, crowd_ok);
}

// Startup (frame timer construction, before fnc_frame_rate is read): load the saved settings,
// apply a non-custom preset (its frame rate then builds the timer directly), hook the callbacks.
void OnFrameTimer() {
  static std::once_flag once;
  std::call_once(once, [] {
    using rex::cvar::Source;
    const auto path = Path();
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    std::erase(text, '\r');
    std::vector<std::string> lines;
    size_t start = 0;
    for (size_t nl; (nl = text.find('\n', start)) != std::string::npos; start = nl + 1) {
      lines.push_back(text.substr(start, nl - start));
    }
    const bool valid = in && !lines.empty() && lines[0] == "VENOM_GRAPHICS_1";
    int restored = 0;
    for (size_t i = 0; valid && i < std::size(kPersisted) && i + 1 < lines.size(); ++i) {
      const char* name = kPersisted[i];
      std::string value = lines[i + 1];
      const auto* info = rex::cvar::GetFlagInfo(name);
      if (!info || value.empty() || value == "-" ||
          rex::cvar::GetFlagSource(name) >= Source::kCommandLine) {
        continue;
      }
      if (info->type == rex::cvar::FlagType::Boolean) value = value == "1" ? "true" : "false";
      if (rex::cvar::SetFlagByName(name, value)) ++restored;
    }
    g_loaded.store(true);
    REXLOG_INFO("VENOM_GRAPHICS_SETTINGS loaded={} restored={} path={}", valid, restored,
                path.string());
    const int preset = REXCVAR_GET(venom_graphics_preset);
    if (preset != 0) {
      Apply(preset, "startup");
      g_pending_rate.store(0);  // the timer is built with the preset's fnc_frame_rate
    }
    rex::cvar::RegisterChangeCallback("venom_graphics_preset", [](std::string_view, std::string_view value) {
      int preset = 0;
      std::from_chars(value.data(), value.data() + value.size(), preset);
      Apply(preset, "cvar");
      Save();
    });
    for (size_t i = 1; i < std::size(kPersisted); ++i) {
      if (!rex::cvar::GetFlagInfo(kPersisted[i])) continue;
      rex::cvar::RegisterChangeCallback(kPersisted[i], [](std::string_view, std::string_view) { Save(); });
    }
  });
}

// Guest thread (title input poll, before the original runs): apply a pending frame rate with
// the DISPLAY menu's locked setter; every register is restored so the poll sees its arguments.
void Poll(PPCContext& ctx, uint8_t* base) {
  if (!g_pending_rate.load(std::memory_order_relaxed)) return;
  const int rate = g_pending_rate.exchange(0);
  if (!rate) return;
  const PPCContext saved = ctx;
  venom_display_settings::ApplyFrameRate(ctx, base, rate);
  ctx = saved;
}
}  // namespace venom_graphics_preset

void VenomGraphicsPresetOnFrameTimer() { venom_graphics_preset::OnFrameTimer(); }
void VenomGraphicsPresetPoll(PPCContext& ctx, uint8_t* base) { venom_graphics_preset::Poll(ctx, base); }
// v019-graphics END

// --- Crash report and profiler ---
// From FNC Reborn TU2 (a fork of FNC Reborn by Whompay, Apache-2.0; see NOTICE).
// A crash writes venom-crash.txt in the user data folder: the error, the registers and the call stack with
// the game functions. The profiler runs only when a file named profile_on is in that folder; every 5 seconds
// it logs which game functions the simulation, render and job threads were in.
#include <csignal>
#include <psapi.h>
#include <tlhelp32.h>
#pragma comment(lib, "winmm.lib")
extern "C" __declspec(dllimport) UINT WINAPI timeBeginPeriod(UINT uPeriod);

namespace fnc_prof {

namespace {

struct Mapping {  // layout of PPCFuncMapping
  size_t guest;
  void* host;
};

struct HostFn {
  uintptr_t host;
  uint32_t guest;
};

std::vector<HostFn> g_fns;  // sorted by host address, exe-only
uintptr_t g_exe_lo = 0, g_exe_hi = 0;

uint32_t GuestOf(uintptr_t rip) {
  if (rip < g_exe_lo || rip >= g_exe_hi || g_fns.empty()) return 0;
  auto it = std::upper_bound(g_fns.begin(), g_fns.end(), rip,
                             [](uintptr_t v, const HostFn& f) { return v < f.host; });
  if (it == g_fns.begin()) return 0;
  // Past the last game function is our own host code (sampler, overlay...).
  if (it == g_fns.end() && rip - std::prev(it)->host > 0x4000) return 0;
  return std::prev(it)->guest;
}

std::string ModuleOfUncached(uintptr_t addr);
std::string ModuleOf(uintptr_t addr) {
  static std::unordered_map<uintptr_t, std::string> cache;
  auto it = cache.find(addr);
  if (it != cache.end()) return it->second;
  if (cache.size() > 200000) cache.clear();
  return cache[addr] = ModuleOfUncached(addr);
}
std::string ModuleOfUncached(uintptr_t addr) {
  HMODULE m = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(addr), &m) || !m) {
    return "?";
  }
  wchar_t buf[MAX_PATH];
  DWORD n = GetModuleFileNameW(m, buf, MAX_PATH);
  std::wstring w(buf, n);
  auto slash = w.find_last_of(L"\\/");
  if (slash != std::wstring::npos) w = w.substr(slash + 1);
  std::string s;
  for (wchar_t c : w) s.push_back(c < 128 ? char(c) : '?');
  // Nearest exported symbol at or below addr (names ntdll syscall stubs etc).
  auto base = reinterpret_cast<const uint8_t*>(m);
  uint32_t rva = uint32_t(addr - reinterpret_cast<uintptr_t>(m));
  auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
  const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
  const char* best_name = nullptr;
  uint32_t best_rva = 0;
  if (dir.VirtualAddress && dir.Size) {
    auto exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + dir.VirtualAddress);
    auto funcs = reinterpret_cast<const uint32_t*>(base + exp->AddressOfFunctions);
    auto names = reinterpret_cast<const uint32_t*>(base + exp->AddressOfNames);
    auto ords = reinterpret_cast<const uint16_t*>(base + exp->AddressOfNameOrdinals);
    for (uint32_t i = 0; i < exp->NumberOfNames; ++i) {
      uint32_t f = funcs[ords[i]];
      if (f <= rva && f > best_rva) {
        best_rva = f;
        best_name = reinterpret_cast<const char*>(base + names[i]);
      }
    }
  }
  char off[160];
  if (best_name) {
    std::snprintf(off, sizeof(off), "!%.100s+0x%X", best_name, rva - best_rva);
  } else {
    std::snprintf(off, sizeof(off), "+0x%X", rva);
  }
  return s + off;
}

typedef HRESULT(WINAPI* GetThreadDescriptionFn)(HANDLE, PWSTR*);

std::string ThreadName(HANDLE h) {
  static auto fn = reinterpret_cast<GetThreadDescriptionFn>(
      GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
  std::string out;
  PWSTR w = nullptr;
  if (fn && SUCCEEDED(fn(h, &w)) && w) {
    for (const wchar_t* p = w; *p; ++p) out.push_back(*p < 128 ? char(*p) : '?');
    LocalFree(w);
  }
  return out;
}

bool WantThread(const std::string& name) {
  return name.rfind("FGGameSim", 0) == 0 || name.rfind("FGGameRender", 0) == 0 ||
         name.rfind("Job Thread 0", 0) == 0;
}

struct Target {
  HANDLE h;
  std::string name;
  std::unordered_map<std::string, uint32_t> hist;
  std::unordered_map<uint32_t, uint32_t> incl;  // [FNC-PROFI] inclusive: any guest fn on the stack
  uint32_t samples = 0;
};

constexpr int kMaxFrames = 48;

// Walks the suspended thread's stack. No heap allocation in here.
int Unwind(CONTEXT ctx, uintptr_t* out) {
  int n = 0;
  for (int i = 0; i < kMaxFrames; ++i) {
    uintptr_t rip = ctx.Rip;
    if (!rip) break;
    out[n++] = rip;
    DWORD64 image_base = 0;
    PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(rip, &image_base, nullptr);
    if (!fe) {
      if (!ctx.Rsp) break;
      ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
      ctx.Rsp += 8;
    } else {
      PVOID handler_data = nullptr;
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, rip, fe, &ctx, &handler_data,
                       &establisher, nullptr);
    }
  }
  return n;
}

// Stack walk under an SEH guard: a thread caught mid-prologue (or with a
// half-built frame) can make RtlVirtualUnwind read garbage. That crashed the
// game once; now the sample is just dropped.
int SafeUnwind(const CONTEXT& ctx, uintptr_t* out) {
  __try {
    return Unwind(ctx, out);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return 0;
  }
}

std::string Describe(const uintptr_t* frames, int n) {
  // innermost guest function, the module we were in if not the exe, and the
  // guest caller of that function.
  int gi = -1;
  for (int i = 0; i < n; ++i) {
    if (GuestOf(frames[i])) { gi = i; break; }
  }
  char buf[160];
  if (gi < 0) {
    return n ? "[no game frame] " + ModuleOf(frames[0]) : "[empty]";
  }
  uint32_t g = GuestOf(frames[gi]);
  uint32_t caller = 0;
  for (int i = gi + 1; i < n; ++i) {
    uint32_t c = GuestOf(frames[i]);
    if (c && c != g) { caller = c; break; }
  }
  std::string where = gi == 0 ? "" : " in " + ModuleOf(frames[0]);
  std::snprintf(buf, sizeof(buf), "sub_%08X%s <- sub_%08X", g, where.c_str(), caller);
  return buf;
}

void BuildTable(const Mapping* maps) {
  // Build the host->guest table for functions in the game program.
  MODULEINFO mi{};
  GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(nullptr), &mi, sizeof(mi));
  g_exe_lo = reinterpret_cast<uintptr_t>(mi.lpBaseOfDll);
  g_exe_hi = g_exe_lo + mi.SizeOfImage;
  for (const Mapping* m = maps; m && m->host; ++m) {
    uintptr_t h = reinterpret_cast<uintptr_t>(m->host);
    if (h >= g_exe_lo && h < g_exe_hi) g_fns.push_back({h, uint32_t(m->guest)});
  }
  std::sort(g_fns.begin(), g_fns.end(),
            [](const HostFn& a, const HostFn& b) { return a.host < b.host; });
}

std::wstring g_crash_path;
std::string g_crash_version;

// Crash report: written straight to venom-crash.txt (no logger), then the normal
// crash handling continues.
LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep) {
  static std::atomic<bool> once{false};
  if (once.exchange(true)) return EXCEPTION_CONTINUE_SEARCH;
  FILE* f = _wfopen(g_crash_path.c_str(), L"w");
  if (!f) return EXCEPTION_CONTINUE_SEARCH;
  auto* er = ep->ExceptionRecord;
  uintptr_t pc = reinterpret_cast<uintptr_t>(er->ExceptionAddress);
  std::fprintf(f, "Fight Night Champion Venom crash report\n");
  SYSTEMTIME st;
  GetLocalTime(&st);
  std::fprintf(f, "%s, %04d-%02d-%02d %02d:%02d:%02d\n", g_crash_version.c_str(), st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond);
  std::fprintf(f, "exception 0x%08lX at %s", er->ExceptionCode, ModuleOf(pc).c_str());
  if (uint32_t g = GuestOf(pc)) std::fprintf(f, "  (game function sub_%08X)", g);
  std::fprintf(f, "\nthread %lu\n", GetCurrentThreadId());
  if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
    std::fprintf(f, "access violation: %s address 0x%llX\n",
                 er->ExceptionInformation[0] == 0   ? "read"
                 : er->ExceptionInformation[0] == 1 ? "write"
                                                    : "execute",
                 (unsigned long long)er->ExceptionInformation[1]);
  }
  auto* c = ep->ContextRecord;
  std::fprintf(f, "rax=%llX rbx=%llX rcx=%llX rdx=%llX rsi=%llX rdi=%llX\n", c->Rax, c->Rbx, c->Rcx,
               c->Rdx, c->Rsi, c->Rdi);
  std::fprintf(f, "r8=%llX r9=%llX r10=%llX r11=%llX rsp=%llX rbp=%llX\n", c->R8, c->R9, c->R10,
               c->R11, c->Rsp, c->Rbp);
  std::fprintf(f, "\ncall stack (innermost first):\n");
  uintptr_t frames[kMaxFrames];
  int n = SafeUnwind(*c, frames);
  for (int i = 0; i < n; ++i) {
    uint32_t g = GuestOf(frames[i]);
    if (g) {
      std::fprintf(f, "  %2d  sub_%08X\n", i, g);
    } else {
      std::fprintf(f, "  %2d  %s\n", i, ModuleOf(frames[i]).c_str());
    }
  }
  std::fclose(f);
  return EXCEPTION_CONTINUE_SEARCH;
}

// REX_FATAL (e.g. a call to an unregistered function) ends with abort(), which is not an
// exception: report it the same way, from the aborting thread's own stack.
void AbortHandler(int) {
  CONTEXT ctx{};
  RtlCaptureContext(&ctx);
  EXCEPTION_RECORD er{};
  er.ExceptionCode = 0xE0000ABE;  // marker: abort()
  er.ExceptionAddress = reinterpret_cast<void*>(ctx.Rip);
  EXCEPTION_POINTERS ep{&er, &ctx};
  CrashFilter(&ep);
}

void SamplerMain() {
  REXLOG_INFO("[FNC-PROF] sampler started, {} game functions indexed", g_fns.size());

  timeBeginPeriod(1);
  std::vector<Target> targets;
  const DWORD pid = GetCurrentProcessId();
  const DWORD self = GetCurrentThreadId();
  auto last_scan = std::chrono::steady_clock::time_point{};
  auto last_report = std::chrono::steady_clock::now();
  uintptr_t frames[kMaxFrames];

  for (;;) {
    auto now = std::chrono::steady_clock::now();
    if (now - last_scan > std::chrono::seconds(3)) {
      last_scan = now;
      HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
      if (snap != INVALID_HANDLE_VALUE) {
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);
        if (Thread32First(snap, &te)) {
          do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
            HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT |
                                      THREAD_QUERY_LIMITED_INFORMATION,
                                  FALSE, te.th32ThreadID);
            if (!h) continue;
            std::string name = ThreadName(h);
            bool known = false;
            for (auto& t : targets) {
              if (t.name == name) { known = true; break; }
            }
            if (!known && WantThread(name)) {
              targets.push_back({h, name, {}, {}, 0});
            } else {
              CloseHandle(h);
            }
          } while (Thread32Next(snap, &te));
        }
        CloseHandle(snap);
      }
    }

    for (auto& t : targets) {
      if (SuspendThread(t.h) == DWORD(-1)) continue;
      CONTEXT ctx{};
      ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
      int n = 0;
      if (GetThreadContext(t.h, &ctx)) n = SafeUnwind(ctx, frames);
      ResumeThread(t.h);
      if (n) {
        t.hist[Describe(frames, n)]++;
        t.samples++;
        uint32_t seen[kMaxFrames];
        int ns = 0;
        for (int i = 0; i < n; ++i) {
          uint32_t g = GuestOf(frames[i]);
          if (!g) continue;
          bool dup = false;
          for (int j = 0; j < ns; ++j) if (seen[j] == g) { dup = true; break; }
          if (dup) continue;
          seen[ns++] = g;
          t.incl[g]++;
        }
      }
    }

    if (now - last_report > std::chrono::seconds(5)) {
      last_report = now;
      for (auto& t : targets) {
        if (!t.samples) continue;
        std::vector<std::pair<std::string, uint32_t>> v(t.hist.begin(), t.hist.end());
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
        REXLOG_INFO("[FNC-PROF] thread {} ({} samples):", t.name, t.samples);
        for (size_t i = 0; i < v.size() && i < 15; ++i) {
          REXLOG_INFO("[FNC-PROF]   {:5.1f}%  {}", 100.0 * v[i].second / t.samples, v[i].first);
        }
        {
          std::vector<std::pair<uint32_t, uint32_t>> iv(t.incl.begin(), t.incl.end());
          std::sort(iv.begin(), iv.end());
          std::string line;
          for (auto& e : iv) {
            double pct = 100.0 * e.second / t.samples;
            if (pct >= 0.2) line += fmt::format(" {:08X}:{:.1f}", e.first, pct);
          }
          REXLOG_INFO("[FNC-PROFI] {} n={}{}", t.name, t.samples, line);
        }
        t.incl.clear();
        t.hist.clear();
        t.samples = 0;
      }
    }
    Sleep(1);
  }
}

}  // namespace

void Start(const void* func_mappings, const std::filesystem::path& folder, const std::string& version) {
  BuildTable(static_cast<const Mapping*>(func_mappings));
  g_crash_path = (folder / "venom-crash.txt").wstring();
  g_crash_version = version.empty() ? "unknown version" : version;
  SetUnhandledExceptionFilter(CrashFilter);
  std::signal(SIGABRT, AbortHandler);
  REXLOG_INFO("VENOM_CRASH reports go to venom-crash.txt ({} game functions indexed)", g_fns.size());
  std::error_code ec;
  if (std::filesystem::exists(folder / "profile_on", ec)) std::thread(SamplerMain).detach();
}

}  // namespace fnc_prof


// --- Start-up crash: the network client is asked to connect or disconnect before it has a session object ---
// The client (+20 = its session object) is created by one queued message; a later kind can be handled first on
// a busy PC, and the game then reads through a null pointer. Without the object these do what they already do
// while it is not ready: remember the request, which the game repeats when the session is (sub_82E44C58).
extern "C" void __imp__sub_82E44AB0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82E44BE8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82E44B68(PPCContext& __restrict ctx, uint8_t* base);
namespace venom_session_guard {
bool Missing(uint8_t* base, uint32_t client, const char* what) {
  if (*reinterpret_cast<volatile uint32_t*>(base + client + 20)) return false;
  REXLOG_WARN("VENOM_SESSION_GUARD {} asked before the session exists; kept for later", what);
  return true;
}
void Put(uint8_t* base, uint32_t address, uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(base + address) = __builtin_bswap32(value);
}
}  // namespace venom_session_guard
extern "C" void sub_82E44AB0(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t c = ctx.r3.u32;
  if (!venom_session_guard::Missing(base, c, "connect")) return __imp__sub_82E44AB0(ctx, base);
  venom_session_guard::Put(base, c + 36, ctx.r4.u32);
  venom_session_guard::Put(base, c + 40, ctx.r5.u32);
  base[c + 32] = 1;
}
extern "C" void sub_82E44BE8(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t c = ctx.r3.u32;
  if (!venom_session_guard::Missing(base, c, "disconnect")) return __imp__sub_82E44BE8(ctx, base);
  base[c + 24] = 1;
}
extern "C" void sub_82E44B68(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t c = ctx.r3.u32;
  if (!venom_session_guard::Missing(base, c, "request")) return __imp__sub_82E44B68(ctx, base);
  venom_session_guard::Put(base, c + 28, ctx.r4.u32);
  base[c + 25] = 1;
}
