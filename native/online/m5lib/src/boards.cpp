// Venom Online M5: scoped leaderboards and OWC belts (see boards.h).
#include "m5/boards.h"

#include <algorithm>

#include "gymlib/validate.h"

namespace venom::m5 {

namespace {
void put(std::map<Hash32, ResultRow>& out, const ResultRow& r) {
  auto it = out.find(r.fight);
  // A rival fight appears in both gyms' chains: keep the earliest copy (same outcome by construction).
  if (it == out.end() || r.ts < it->second.ts || (r.ts == it->second.ts && r.gym < it->second.gym)) out[r.fight] = r;
}
}  // namespace

void collect_gym_results(const ICrypto& c, const GymLog& g, std::map<Hash32, ResultRow>& out) {
  if (!g.ev) return;
  for (const Hash32& h : g.path) {
    const gym::Entry* e = g.ev->entry(h);
    if (!e) continue;
    const Hash32 gymid = e->kind == gym::EntryKind::Genesis ? h : e->gym;
    for (const gym::MemberEvent& m : e->events) {
      if (!m.has_cosig) continue;
      if (m.type == gym::EvType::Result) {
        gym::ResultP p;
        if (!gym::decode(m.payload, p) || p.winner > 2) continue;
        ResultRow r;
        r.fight = p.fight;
        gym::order_pair(p.a, p.b, r.a, r.b);
        r.winner = p.winner == 2 ? 2 : ((p.winner == 0) == (p.a == r.a) ? 0 : 1);
        r.method = p.method;
        r.ts = e->ts;
        r.gym = gymid;
        r.source = 0;
        r.weight_class = event_weight_class(m);
        put(out, r);
      } else if (m.type == gym::EvType::RivalResult) {
        gym::RivalResultP p;
        if (!gym::decode(m.payload, p) || p.winner > 2) continue;
        if (p.ours != m.cert.identity || p.theirs != m.co_cert.identity) continue;
        ResultRow r;
        r.fight = p.fight;
        gym::order_pair(p.ours, p.theirs, r.a, r.b);
        r.winner = p.winner == 2 ? 2 : ((p.winner == 0) == (p.ours == r.a) ? 0 : 1);
        r.ts = e->ts;
        r.gym = gymid;
        r.source = 1;
        r.weight_class = event_weight_class(m);
        put(out, r);
      }
    }
  }
  (void)c;
}

bool add_peer_result(const ICrypto& c, const gym::MemberEvent& e, std::map<Hash32, ResultRow>& out) {
  if (e.type != gym::EvType::Result || !e.has_cosig) return false;
  if (gym::validate_event(c, e.gym, e) != gym::VErr::Ok) return false;
  gym::ResultP p;
  if (!gym::decode(e.payload, p) || p.winner > 2) return false;
  const bool parties = (e.cert.identity == p.a && e.co_cert.identity == p.b) ||
                       (e.cert.identity == p.b && e.co_cert.identity == p.a);
  if (!parties) return false;
  ResultRow r;
  r.fight = p.fight;
  gym::order_pair(p.a, p.b, r.a, r.b);
  r.winner = p.winner == 2 ? 2 : ((p.winner == 0) == (p.a == r.a) ? 0 : 1);
  r.method = p.method;
  r.ts = std::max(e.ts, e.co_ts);
  r.source = 2;
  r.weight_class = event_weight_class(e);
  put(out, r);
  return true;
}

std::vector<ResultRow> ordered(const std::map<Hash32, ResultRow>& m) {
  std::vector<ResultRow> v;
  for (auto& kv : m) v.push_back(kv.second);
  std::sort(v.begin(), v.end(), [](const ResultRow& x, const ResultRow& y) {
    return x.ts != y.ts ? x.ts < y.ts : x.fight < y.fight;
  });
  return v;
}

std::vector<ResultRow> results_for_scope(const ICrypto& c, const BoardInput& in, Scope s, uint8_t wc) {
  std::map<Hash32, ResultRow> m;
  if (s == Scope::Gym) {
    if (!in.gyms.empty()) collect_gym_results(c, in.gyms[0], m);
    // Gym scope: fights between members of this gym only.
    if (!in.gyms.empty() && in.gyms[0].st) {
      for (auto it = m.begin(); it != m.end();) {
        const auto& mem = in.gyms[0].st->members;
        if (it->second.source != 0 || !mem.count(it->second.a) || !mem.count(it->second.b)) it = m.erase(it);
        else ++it;
      }
    }
  } else if (s == Scope::KnownGyms) {
    for (auto& g : in.gyms) collect_gym_results(c, g, m);
  } else {
    for (auto& e : in.peer) add_peer_result(c, e, m);
  }
  if (wc != kWcAny)
    for (auto it = m.begin(); it != m.end();) it = it->second.weight_class == wc ? std::next(it) : m.erase(it);
  return ordered(m);
}

std::vector<BoardRow> compute_board(const ICrypto& c, const BoardInput& in, Scope s, Board b, uint8_t wc) {
  std::map<PubKey, BoardRow> rows;
  for (const ResultRow& r : results_for_scope(c, in, s, wc)) {
    BoardRow& ra = rows[r.a];
    BoardRow& rb = rows[r.b];
    ra.id = r.a;
    rb.id = r.b;
    if (r.winner == 2) {
      ra.draws++;
      rb.draws++;
    } else {
      BoardRow& w = r.winner == 0 ? ra : rb;
      BoardRow& l = r.winner == 0 ? rb : ra;
      w.wins++;
      l.losses++;
      if (r.method == 1 || r.method == 2) w.kos++;
    }
  }
  if (b == Board::Rating && s == Scope::Gym && wc == kWcAny && !in.gyms.empty() && in.gyms[0].st)
    for (auto& kv : in.gyms[0].st->members) {
      if (kv.second.banned || kv.second.left) continue;
      rows[kv.first].id = kv.first;
    }
  std::vector<BoardRow> v;
  for (auto& kv : rows) {
    BoardRow r = kv.second;
    switch (b) {
      case Board::Rating: {
        int64_t rating = gym::kInitialRating;
        if (s == Scope::Gym && !in.gyms.empty() && in.gyms[0].st) {
          auto it = in.gyms[0].st->members.find(r.id);
          if (it != in.gyms[0].st->members.end()) rating = it->second.rating;
        } else {
          rating = gym::kInitialRating + 16 * (int64_t(r.wins) - int64_t(r.losses));  // integer, scope-local
        }
        r.value = rating;
        break;
      }
      case Board::Wins: r.value = r.wins; break;
      case Board::Knockouts: r.value = r.kos; break;
      case Board::Points: r.value = 3 * int64_t(r.wins) + int64_t(r.draws); break;
    }
    v.push_back(r);
  }
  std::sort(v.begin(), v.end(), [](const BoardRow& x, const BoardRow& y) {
    return x.value != y.value ? x.value > y.value : x.id < y.id;
  });
  for (size_t i = 0; i < v.size(); ++i) {
    // Standard competition ranking (1, 2, 2, 4).
    v[i].rank = (i > 0 && v[i].value == v[i - 1].value) ? v[i - 1].rank : uint32_t(i + 1);
  }
  return v;
}

Hash32 board_hash(const ICrypto& c, const std::vector<BoardRow>& rows) {
  Writer w;
  w.u32(uint32_t(rows.size()));
  for (auto& r : rows) {
    w.u32(r.rank);
    w.h(r.id);
    w.i64(r.value);
    w.u32(r.wins);
    w.u32(r.losses);
    w.u32(r.draws);
    w.u32(r.kos);
  }
  return gym::hash_tagged(c, "venom.m5.board.v1", w.data());
}

BoardSelect board_for_request(const std::string& name, int32_t lbid) {
  BoardSelect s;
  auto has = [&](const char* k) { return name.find(k) != std::string::npos; };
  if (has("Heavy") || has("heavy")) s.weight_class = kWcHeavy;
  else if (has("Middle") || has("middle")) s.weight_class = kWcMiddle;
  else if (has("Light") || has("light")) s.weight_class = kWcLight;
  if (has("OWC") || has("owc")) {
    s.owc = true;
    s.scope = Scope::KnownGyms;
    s.board = Board::Wins;
  } else if (has("Club") || has("club") || has("Gym") || has("gym")) {
    s.scope = has("Rank") || has("rank") ? Scope::KnownGyms : Scope::Gym;
    s.board = has("Rank") || has("rank") ? Board::Points : Board::Rating;
  } else if (has("KO") || has("Knock")) {
    s.scope = Scope::Peers;
    s.board = Board::Knockouts;
  } else {
    s.scope = Scope::Peers;
    s.board = (lbid & 1) ? Board::Wins : Board::Points;
  }
  return s;
}

std::vector<StatsRow> to_stats_rows(const std::vector<BoardRow>& rows, uint32_t start, uint32_t count) {
  std::vector<StatsRow> out;
  for (uint32_t i = start; i < rows.size() && out.size() < count; ++i) {
    const BoardRow& r = rows[i];
    StatsRow s;
    s.rank = int32_t(r.rank);
    s.id = r.id;
    s.stat = {std::to_string(r.value), std::to_string(r.wins), std::to_string(r.losses), std::to_string(r.draws),
              std::to_string(r.kos)};
    out.push_back(s);
  }
  return out;
}

Belt owc_belt(const std::vector<ResultRow>& results, Scope s, uint8_t wc) {
  Belt b;
  b.scope = s;
  b.weight_class = wc;
  for (const ResultRow& r : results) {
    if (wc != kWcAny && r.weight_class != wc) continue;
    if (r.winner == 2) {
      if (!b.holder.is_zero() && (r.a == b.holder || r.b == b.holder)) b.defenses++;
      continue;
    }
    const PubKey& w = r.winner == 0 ? r.a : r.b;
    const PubKey& l = r.winner == 0 ? r.b : r.a;
    if (b.holder.is_zero()) {
      b.holder = w;
      b.since = r.ts;
      b.defenses = 0;
      b.history.push_back({r.fight, PubKey{}, w, r.ts});
    } else if (l == b.holder) {
      b.history.push_back({r.fight, b.holder, w, r.ts});
      b.holder = w;
      b.since = r.ts;
      b.defenses = 0;
    } else if (w == b.holder) {
      b.defenses++;
    }
  }
  return b;
}

Hash32 belt_hash(const ICrypto& c, const Belt& b) {
  Writer w;
  w.u8(uint8_t(b.scope));
  w.u8(b.weight_class);
  w.h(b.holder);
  w.u32(b.defenses);
  w.u64(b.since);
  w.u32(uint32_t(b.history.size()));
  for (auto& h : b.history) {
    w.h(h.fight);
    w.h(h.from);
    w.h(h.to);
    w.u64(h.ts);
  }
  return gym::hash_tagged(c, "venom.m5.owc.belt.v1", w.data());
}

}  // namespace venom::m5
