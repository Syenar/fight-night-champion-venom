#include "gymlib/guard.h"

namespace venom::gym {

const char* guard_action_name(GuardAction a) {
  switch (a) {
    case GuardAction::Confirmed: return "confirmed";
    case GuardAction::RestoreDetected: return "restore-detected";
    case GuardAction::PushToMember: return "push-to-member";
    case GuardAction::Wait: return "wait";
  }
  return "?";
}

GuardDecision decide_write_guard(const GuardInputs& in) {
  GuardDecision d;
  // Local restore detection: user data older than the separate index copy.
  if (in.has_copy && in.local_index < in.copy_index) {
    d.action = GuardAction::RestoreDetected;
    d.reason = "local-copy-higher";
    return d;
  }
  // 1. Own contact-slot item (read before republishing).
  if (in.slot_found && !in.slot_expired) {
    if (in.slot_index == in.local_index && in.slot_hash == in.local_hash) {
      d.action = GuardAction::Confirmed;
      d.reason = "slot-item-equal";
      return d;
    }
    if (in.slot_index > in.local_index || (in.slot_index == in.local_index && in.slot_hash != in.local_hash)) {
      d.action = GuardAction::RestoreDetected;
      d.reason = "slot-item-higher";
      return d;
    }
  }
  // 2. Member sync / member contact items: equal index and equal hash only.
  const MemberReport* older = nullptr;
  for (const MemberReport& r : in.reports) {
    if (r.index > in.local_index || (r.index == in.local_index && r.hash != in.local_hash)) {
      d.action = GuardAction::RestoreDetected;
      d.member = r.member;
      d.reason = "member-higher";
      return d;
    }
  }
  for (const MemberReport& r : in.reports) {
    if (r.index == in.local_index && r.hash == in.local_hash) {
      d.action = GuardAction::Confirmed;
      d.member = r.member;
      d.reason = "member-equal";
      return d;
    }
    if (r.index < in.local_index && !older) older = &r;
  }
  if (older) {
    d.action = GuardAction::PushToMember;
    d.member = older->member;
    d.reason = "member-older";
    return d;
  }
  d.action = GuardAction::Wait;
  d.reason = "no-confirmation";
  return d;
}

AfterCatchUp after_catch_up(bool install_is_terms, bool identity_is_host) {
  if (install_is_terms) return AfterCatchUp::Continue;
  if (identity_is_host) return AfterCatchUp::SelfClaim;
  return AfterCatchUp::NotHost;
}

}  // namespace venom::gym
