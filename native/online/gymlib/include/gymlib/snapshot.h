// Fold-state snapshots for newcomer bootstrap (5.2 State: "New members
// download the chain from the latest checkpoint entry and recheck the hash
// from the previous one").
//
// A snapshot is the complete, lossless encoding of the FoldState *before* a
// checkpoint entry. It is trusted only if state_hash(snapshot) equals the
// state hash the host signed into that checkpoint entry; the newcomer then
// folds onward from it, and the next checkpoint's hash is rechecked by the
// fold itself (checkpoint_mismatches must stay unchanged).
#pragma once
#include "gymlib/fold.h"

namespace venom::gym {

Bytes encode_state(const FoldState& st);
bool decode_state(const Bytes& b, FoldState& st);

// Base for a resolution that starts at a checkpoint entry instead of genesis.
struct ChainBase {
  Hash32 entry;          // the checkpoint entry
  FoldState state;       // fold state before that entry (verified)
};

// Verifies `snapshot` against the checkpoint decision in `checkpoint` (its
// state hash, and that the snapshot's tip is the checkpoint entry's parent).
bool verify_snapshot(const ICrypto& c, const Entry& checkpoint, const Hash32& checkpoint_hash,
                     const FoldState& snapshot);

}  // namespace venom::gym
