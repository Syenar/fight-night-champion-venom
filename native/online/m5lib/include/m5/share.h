// Venom Online M5: opt-in sharing (design v22, 6.7 "photo faces are stripped unless the player opts
// in", 7 first-time notice, 9 privacy).
//
// The game's own Fileshare is the Blaze Locker component (createContent ... getTopN; screens
// fileshare\filesharemain/details). Its content types come from the table at 0x82EFFE30:
// VIDEO, PHOTOFACE, FN_BOXER, FN_LEGACY, FN_SETTING, FN_DETREPLAY, FN_CB_PORTRAIT, with the
// sub-content names at 0x82F2A0E0 (fn_boxer_data, fn_boxer_portrait, photoface_side/front,
// photothumb_*, photomarker_*, fn_detreplay_data, ...). Content bytes travel over HTTP URLs
// (Locker ContentInfo UURL / GURL, SubContentInfo), never inside Blaze.
//
// Venom shares between gym members / known peers only, over the tunnel. A share is an envelope
// with the declared metadata and the game blobs as named parts. Before anything leaves the PC:
//  - the envelope is schema-checked (sizes, part names from the game's table, printable names,
//    weight class range, the game-blob structural validator);
//  - every photo-face part (photoface_*, photothumb_*, photomarker_*) is dropped unless the
//    player opted in globally AND for this share.
// The receiver re-checks the same schema before it hands anything to the game.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "m5/replay.h"

namespace venom::m5 {

enum class ShareKind : uint8_t { CreatedBoxer = 1, Replay = 2 };

struct SharePart {
  std::string name;  // sub-content name from the game's table
  Bytes data;
};

struct ShareEnvelope {
  ShareKind kind = ShareKind::CreatedBoxer;
  PubKey owner;
  std::string title;            // boxer name / replay title (<= 32 printable)
  uint8_t weight_class = 0;     // 0..16 (TXT_WEIGHT_CLASS_%d)
  uint8_t photo_face = 0;       // set by the sender when photo parts are included (opted in)
  uint64_t created = 0;
  std::vector<SharePart> parts;
  gym::DeviceCert cert;
  Sig sig;
};

constexpr size_t kMaxShareParts = 8;
constexpr size_t kMaxSharePart = 512 * 1024;
constexpr size_t kMaxShareBytes = 2 * 1024 * 1024;

bool is_photo_part(const std::string& name);
bool known_part(ShareKind k, const std::string& name);

// Structural validator for the game's own blobs (fn_boxer_data, ...). The default accepts any
// blob within the size limit; the runtime installs a stricter one once the layout is known.
using BlobValidator = std::function<bool(const std::string& part, const Bytes& data)>;

enum class ShareErr : uint8_t { Ok = 0, Kind, Title, WeightClass, Parts, PartName, PartSize, Size, Blob, PhotoFlag, Sig, Cert };
const char* share_err_name(ShareErr e);
ShareErr check_share_schema(const ShareEnvelope& s, const BlobValidator& v);

struct ShareOptions {
  bool global_photo_opt_in = false;  // first-time notice / ONLINE tab
  bool share_photo_opt_in = false;   // per share
};
// Builds the outgoing envelope: drops photo parts unless both opt-ins hold, checks the schema,
// signs it. Returns false (and nothing to send) if the result fails the schema.
bool build_share(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert, ShareEnvelope in,
                 const ShareOptions& opt, const BlobValidator& v, ShareEnvelope& out, ShareErr* err = nullptr);
Bytes encode_share(const ShareEnvelope& s);
bool decode_share(const Bytes& b, ShareEnvelope& s);
// Receiver: decode, verify the signature, re-check the schema.
ShareErr accept_share(const ICrypto& c, const Bytes& b, const BlobValidator& v, ShareEnvelope& out);

// Replay sharing: Venom's own signed recording (m5 replay format) as a share part
// "venom_recording"; viewed through the replay harness mode, not through the game's FN_DETREPLAY
// path (its blob format has no structural validator yet).
bool make_replay_share(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert, const Recording& r,
                       const std::string& title, uint64_t now, ShareEnvelope& out);

}  // namespace venom::m5
