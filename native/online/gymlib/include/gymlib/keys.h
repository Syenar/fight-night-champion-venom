// Key, certificate and signing helpers.
#pragma once
#include "gymlib/crypto.h"
#include "gymlib/model.h"

namespace venom::gym {

struct KeyPair {
  SecretKey sk;
  PubKey pk;
};

KeyPair make_keypair(ICrypto& c, const Hash32& seed);
Hash32 derive(const ICrypto& c, const char* label, const Hash32& base, uint64_t n = 0);

InstallCert make_install_cert(const ICrypto& c, const KeyPair& identity, const PubKey& install, uint8_t slot,
                              uint64_t now);
DeviceCert make_device_cert(const ICrypto& c, const KeyPair& identity, const PubKey& device, const PubKey& install,
                            uint64_t counter, uint8_t slot);

// Computes personal-blob hashes and signs the event core with the device key.
void finalize_event(const ICrypto& c, const KeyPair& device, MemberEvent& e);
// Adds a countersignature (two-signed results, countersigned availability).
void cosign_event(const ICrypto& c, const KeyPair& co_device, const DeviceCert& co_cert, uint64_t co_ts,
                  MemberEvent& e);
// Redacts one party's personal blob (keeps the header and signatures).
void redact_personal(MemberEvent& e, int party);

void sign_entry(const ICrypto& c, const KeyPair& install, Entry& e);
Witness make_witness(const ICrypto& c, const KeyPair& device, const DeviceCert& cert, const Hash32& entry,
                     uint64_t wts);
void sign_chunk(const ICrypto& c, const KeyPair& device, Chunk& k);
void sign_setup_side(const ICrypto& c, const KeyPair& device, Setup& s, bool side_a);
Invite make_invite(const ICrypto& c, const KeyPair& device, const DeviceCert& cert, const Hash32& gym,
                   const Hash32& handle_commit, uint64_t created, uint64_t life_ms, bool is_public);

}  // namespace venom::gym
