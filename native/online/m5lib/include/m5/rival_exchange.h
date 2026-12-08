// Venom Online M5: the rival record exchange over the fight link (GYM_RIV).
//
// After an online fight's M3 result is two-signed, both fighters run a RivalExchange. Messages ride
// the fight link's control channel (peer message type 'V'):
//   1 GYM      {gym, identity}                  both sides; a fight between two different gyms is a rival fight
//   2 REC_A    {record signed by a}              fighter a builds the RivalRecord from the M3 result
//   3 REC_FULL {record signed by both, event_b}  fighter b checks it against its own result, signs, prepares
//                                                its gym's RivalResult event
//   4 EVENTS   {event_b countersigned, event_a}  fighter a countersigns b's event and prepares its own
//   5 COSIGNED {event_a countersigned}           fighter b submits its event and countersigns a's; a submits
// Every step re-verifies what the other side sent; any mismatch ends the exchange (nothing submitted
// for a record the side didn't sign).
#pragma once
#include <vector>

#include "m5/rivals.h"

namespace venom::m5 {

class IRivalSide {
 public:
  virtual ~IRivalSide() = default;
  virtual Hash32 gym() = 0;          // zero when not in a gym
  virtual PubKey identity() = 0;
  virtual bool sign_record(RivalRecord& r, bool side_a) = 0;            // this side's cert + signature
  virtual bool prepare(const RivalRecord& r, gym::MemberEvent& e) = 0;  // this gym's event, author-signed
  virtual bool cosign(const RivalRecord& r, gym::MemberEvent& e) = 0;   // countersign the rival's event
  virtual bool submit(const gym::MemberEvent& e) = 0;                   // into this side's gym
};

class RivalExchange {
 public:
  enum class State : uint8_t { Idle, Running, Done, NotRival, Failed };
  RivalExchange(const ICrypto& c, IRivalSide& side) : c_(c), s_(side) {}
  // `result` = the two-signed M3 result (fight = M3 fight ID); `we_a` = this side is fighter a.
  // `weight_class`: the fight's class as this side knows it (m5/weight.h); both sides must agree.
  std::vector<Bytes> start(const gym::ResultP& result, bool we_a, uint8_t weight_class = 0xFF);
  std::vector<Bytes> on_message(const Bytes& m);
  State state() const { return st_; }
  const char* why() const { return why_; }
  bool submitted() const { return submitted_; }

 private:
  std::vector<Bytes> fail(const char* w) {
    st_ = State::Failed;
    why_ = w;
    return {};
  }
  std::vector<Bytes> on_gym(const Hash32& g, const PubKey& id);
  bool same_outcome(const gym::ResultP& x) const;
  const ICrypto& c_;
  IRivalSide& s_;
  State st_ = State::Idle;
  const char* why_ = "";
  bool we_a_ = false, have_peer_gym_ = false, submitted_ = false;
  uint8_t wc_ = 0xFF;
  gym::ResultP result_;
  Hash32 peer_gym_;
  PubKey peer_id_;
  RivalRecord rec_;
  std::vector<Bytes> early_;  // messages that arrived before start()
};

}  // namespace venom::m5
