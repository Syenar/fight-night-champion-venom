// Venom Online M5: scoped leaderboards and the Online World Championship (design v22, risk 6:
// "Global leaderboards / OWC: scoped to gyms and peers").
//
// Everything is a pure function of the signed records an instance holds: the official chains of
// the gyms it knows (its own gym, plus rival gyms' chains it was given), and two-signed 1v1 peer
// results. Instances that hold the same records compute the same boards and the same belt holder.
// The game shows them through its Stats leaderboard screens (Blaze Stats getLeaderboard /
// getCenteredLeaderboard, LeaderboardStatValues rows) and its OWC screens (ContentPush
// fetchAllOnlineOWCChampion, OWCChampionStatus).
#pragma once
#include <map>
#include <string>
#include <vector>

#include "gymlib/fold.h"
#include "gymlib/forkchoice.h"
#include "m5/replay.h"
#include "m5/weight.h"

namespace venom::m5 {

// One decided fight from any source, deduplicated by fight ID.
struct ResultRow {
  Hash32 fight;
  PubKey a, b;          // a < b
  uint8_t winner = 0;   // 0 a, 1 b, 2 draw
  uint8_t method = 0;   // 0 decision, 1 KO, 2 TKO
  uint64_t ts = 0;      // gym: inclusion timestamp of the entry; peer: the later signer's timestamp
  Hash32 gym;           // zero for a peer result
  uint8_t source = 0;   // 0 gym result, 1 rival result, 2 peer result
  uint8_t weight_class = kWcUnknown;  // the event's signed weight_class (G-M5-4)
};

struct GymLog {
  const gym::Evidence* ev = nullptr;
  std::vector<Hash32> path;  // official path
  const gym::FoldState* st = nullptr;
};

// Collects two-signed Result and RivalResult events of a gym's official path.
void collect_gym_results(const ICrypto& c, const GymLog& g, std::map<Hash32, ResultRow>& out);
// Adds a two-signed 1v1 peer result (an M3 Result member event with both signatures; gym zero).
bool add_peer_result(const ICrypto& c, const gym::MemberEvent& e, std::map<Hash32, ResultRow>& out);
// Canonical order: (ts, fight).
std::vector<ResultRow> ordered(const std::map<Hash32, ResultRow>& m);

enum class Scope : uint8_t { Gym = 0, KnownGyms = 1, Peers = 2 };
enum class Board : uint8_t { Rating = 0, Wins = 1, Knockouts = 2, Points = 3 };

struct BoardRow {
  uint32_t rank = 0;
  PubKey id;
  int64_t value = 0;
  uint32_t wins = 0, losses = 0, draws = 0, kos = 0;
};

struct BoardInput {
  std::vector<GymLog> gyms;                // gyms[0] = this instance's gym (may have st == nullptr)
  std::vector<gym::MemberEvent> peer;      // two-signed 1v1 results held
};
// `wc`: kWcAny for every class, else only results of that class (the weight-class leagues).
std::vector<BoardRow> compute_board(const ICrypto& c, const BoardInput& in, Scope s, Board b, uint8_t wc = kWcAny);
Hash32 board_hash(const ICrypto& c, const std::vector<BoardRow>& rows);

// The game's Stats screens ask by leaderboard name / id; Venom answers from a scoped board.
struct BoardSelect {
  Scope scope = Scope::Gym;
  Board board = Board::Points;
  bool owc = false;
  uint8_t weight_class = kWcAny;  // a name with Light / Middle / Heavy selects that league
};
BoardSelect board_for_request(const std::string& name, int32_t lbid);
// LeaderboardStatValuesRow fields (RANK, ENID, ENAM, STAT list<string>); ENID = local persona.
struct StatsRow {
  int32_t rank = 0;
  PubKey id;
  std::vector<std::string> stat;  // value, wins, losses, draws, kos
};
std::vector<StatsRow> to_stats_rows(const std::vector<BoardRow>& rows, uint32_t start, uint32_t count);

// ---------------------------------------------------------------- OWC
struct BeltChange {
  Hash32 fight;
  PubKey from, to;  // from zero = vacant
  uint64_t ts = 0;
};
struct Belt {
  Scope scope = Scope::Gym;
  uint8_t weight_class = kWcAny;  // the class this belt is for (OWC BeltData BCTP)
  PubKey holder;  // zero = vacant
  uint32_t defenses = 0;
  uint64_t since = 0;
  std::vector<BeltChange> history;
};
// Vacant until the first decided (non-draw) fight; the holder keeps the belt on a win or a draw
// and loses it to whoever beats them. Results in canonical order.
Belt owc_belt(const std::vector<ResultRow>& results, Scope s, uint8_t wc = kWcAny);
std::vector<ResultRow> results_for_scope(const ICrypto& c, const BoardInput& in, Scope s, uint8_t wc = kWcAny);
Hash32 belt_hash(const ICrypto& c, const Belt& b);

}  // namespace venom::m5
