// Venom Online M5: GYM_RIV fights between two gyms (design v22, 5 and 8 M5; game mode GYM_RIV,
// string 0x82007A58 in the game-mode table 0x82EFFE4C..0x82EFFE68).
//
// A rival fight is a 1v1 fight (M3) between members of two gyms. Its cross-gym signed result
// record is gym-independent: both fighters' device keys sign the same RivalRecord (the challenge
// with both gym IDs, plus the M3 ResultP). From it each gym gets one RivalResult member event:
// author = its own member, cosigned by the rival member, winner from the author's side. Both folds
// then show mirrored rival stats (W/L/D for gym A against B = L/W/D for gym B against A); the game
// shows them through the Clubs rivals screens (listRivals / getRivalStats / listRivalryFights).
#pragma once
#include <map>
#include <vector>

#include "gymlib/fold.h"
#include "gymlib/forkchoice.h"
#include "m5/replay.h"

namespace venom::m5 {

struct RivalChallenge {
  Hash32 gym_a, gym_b;  // gym of fighter a, of fighter b (a < b by identity)
  PubKey a, b;
  uint32_t counter = 0;  // n-th challenge between these two members
  uint8_t weight_class = 0xFF;  // m5/weight.h (0 light, 1 middle, 2 heavy, 0xFF unknown)
};
Hash32 rival_fight_id(const ICrypto& c, const RivalChallenge& ch);

struct RivalRecord {
  RivalChallenge ch;
  gym::ResultP result;  // fight = rival_fight_id, a/b as in the challenge; winner 0 a, 1 b, 2 draw
  gym::DeviceCert cert_a, cert_b;
  Sig sig_a, sig_b;
};
Hash32 rival_record_hash(const ICrypto& c, const RivalRecord& r);
void sign_rival_side(const ICrypto& c, const KeyPair& device, RivalRecord& r, bool side_a);
bool verify_rival_record(const ICrypto& c, const RivalRecord& r);
Bytes encode_rival_record(const RivalRecord& r);
bool decode_rival_record(const Bytes& b, RivalRecord& r);

// This gym's RivalResult event, signed by our member's device (author). Fails unless the record
// verifies and `our_gym` is one of its two gyms and `our_cert` is that gym's fighter.
bool prepare_rival_event(const ICrypto& c, const RivalRecord& r, const Hash32& our_gym, const KeyPair& our_device,
                         const gym::DeviceCert& our_cert, uint64_t ts, gym::MemberEvent& out);
// The rival member countersigns only an event that matches the record it signed.
bool cosign_rival_event(const ICrypto& c, const RivalRecord& r, const KeyPair& their_device,
                        const gym::DeviceCert& their_cert, uint64_t ts, gym::MemberEvent& e);

// Mirror check between the two folds.
bool rival_mirror_ok(const gym::FoldState& x, const gym::FoldState& y);

// Per-member rival rows and the fight list, from the official chain (the fold keeps per-gym
// aggregates only).
struct RivalFightRow {
  Hash32 fight, rival_gym;
  PubKey ours, theirs;
  uint8_t winner = 0;  // 0 ours, 1 theirs, 2 draw
  uint64_t ts = 0;
  uint8_t weight_class = 0xFF;
};
struct RivalMemberRow {
  PubKey member;
  Hash32 rival_gym;  // per (member, rival gym); weight classes summed
  uint32_t wins = 0, losses = 0, draws = 0;
};
struct RivalLedger {
  std::vector<RivalFightRow> fights;  // chain order, one per (fight, author)
  std::map<std::pair<PubKey, Hash32>, RivalMemberRow> members;
};
RivalLedger rival_ledger(const ICrypto& c, const gym::Evidence& ev, const std::vector<Hash32>& path,
                         const gym::FoldState& st);

}  // namespace venom::m5
