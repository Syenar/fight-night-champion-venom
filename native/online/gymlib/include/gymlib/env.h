// Injected environment interfaces: clock, storage, transport, DHT.
// The library holds no global state; the runtime (or the simulator) provides
// these.
#pragma once
#include <string>
#include <vector>

#include "gymlib/bytes.h"

namespace venom::gym {

class IClock {
 public:
  virtual ~IClock() = default;
  virtual uint64_t now_ms() const noexcept = 0;  // wall clock (may be skewed)
};

// Test-clock injection point (driven by a test-only runtime cvar). Wraps the
// real clock: by default it passes the base clock through (plus an optional
// offset); set()/advance() freeze it at a chosen time; release() returns to
// the base clock. An instance object: no global state.
class TestClock final : public IClock {
 public:
  explicit TestClock(const IClock* base = nullptr) : base_(base) {}
  void set(uint64_t ms) noexcept {
    fixed_ = true;
    now_ = ms;
  }
  void advance(uint64_t ms) noexcept {
    if (!fixed_) set(now_ms());
    now_ += ms;
  }
  void set_offset(int64_t ms) noexcept { offset_ = ms; }
  void release() noexcept { fixed_ = false; }
  bool frozen() const noexcept { return fixed_; }
  uint64_t now_ms() const noexcept override {
    if (fixed_) return now_;
    uint64_t b = base_ ? base_->now_ms() : 0;
    return uint64_t(int64_t(b) + offset_);
  }

 private:
  const IClock* base_;
  bool fixed_ = false;
  uint64_t now_ = 0;
  int64_t offset_ = 0;
};

// Key-value storage. Two namespaces are used by the node:
//  "ud/..."   the Venom user-data folder (can be restored from a backup)
//  "hidx/..." the separate DPAPI-protected host-index copy outside user data
//             (%LOCALAPPDATA%\Venom\host-index\<gym>-<install>-<term>)
class IStorage {
 public:
  virtual ~IStorage() = default;
  virtual bool get(const std::string& key, Bytes& out) const noexcept = 0;
  virtual bool put(const std::string& key, const Bytes& value) noexcept = 0;
  virtual bool erase(const std::string& key) noexcept = 0;
  virtual std::vector<std::string> list(const std::string& prefix) const noexcept = 0;
  virtual bool fsync() noexcept = 0;
};

struct InstallCert;

// Request/response transport between authenticated gym peers (the tunnel's
// gym channel). Peers are addressed by installation key; the tunnel handshake
// authenticates the peer's installation certificate (identity-signed).
class ITransport {
 public:
  virtual ~ITransport() = default;
  virtual std::vector<PubKey> reachable_peers() noexcept = 0;  // installation keys
  virtual bool request(const PubKey& peer_install, const Bytes& req, Bytes& resp) noexcept = 0;
};

// BEP 44 mutable item (signed by `key`, salted). The DHT checks the signature
// and seq monotonicity; items expire about 2 h after the last put.
struct DhtItem {
  PubKey key;
  Hash32 salt;
  uint64_t seq = 0;
  Bytes value;
  Sig sig;
};
class IDht {
 public:
  virtual ~IDht() = default;
  virtual bool put(const DhtItem& item) noexcept = 0;
  virtual bool get(const PubKey& key, const Hash32& salt, DhtItem& out) noexcept = 0;
};

}  // namespace venom::gym
