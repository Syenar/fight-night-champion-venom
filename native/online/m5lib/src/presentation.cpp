// Venom Online M5 / U9: presentation-only use of the game's gym simulation (see presentation.h).
#include "m5/presentation.h"

namespace venom::m5 {

void PresentationStore::record(const PresentationResult& r) {
  if (m_.size() > 4096 && !m_.count(r.fight)) m_.erase(m_.begin());
  m_[r.fight] = r;
}

PresentationStore::Shown PresentationStore::shown(const gym::FoldState& st, const gym::Hash32& fight) const {
  Shown s;
  auto f = st.season.fights.find(fight);
  if (f != st.season.fights.end() && (f->second.status == gym::kReal || f->second.status == gym::kSimulated ||
                                      f->second.status == gym::kForfeit)) {
    s.from_fold = true;
    s.winner = f->second.winner;
    s.score_a = f->second.score_a;
    s.score_b = f->second.score_b;
    return s;
  }
  auto p = m_.find(fight);
  if (p != m_.end()) {
    s.preview = true;
    s.winner = p->second.winner;
    s.score_a = p->second.score_a;
    s.score_b = p->second.score_b;
  }
  return s;
}

}  // namespace venom::m5
