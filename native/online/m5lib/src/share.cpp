// Venom Online M5: opt-in sharing (see share.h).
#include "m5/share.h"

#include "gymlib/validate.h"

namespace venom::m5 {

namespace {
const char* const kBoxerParts[] = {"fn_boxer_data", "fn_boxer_portrait", "photoface_side", "photoface_front",
                                   "photothumb_side", "photothumb_front", "photomarker_front", "photomarker_side"};
const char* const kReplayParts[] = {"venom_recording"};

bool starts(const std::string& s, const char* p) { return s.compare(0, std::char_traits<char>::length(p), p) == 0; }

void enc_core(Writer& w, const ShareEnvelope& s) {
  w.u8(uint8_t(s.kind));
  w.h(s.owner);
  w.str(s.title);
  w.u8(s.weight_class);
  w.u8(s.photo_face);
  w.u64(s.created);
  w.u32(uint32_t(s.parts.size()));
  for (auto& p : s.parts) {
    w.str(p.name);
    w.bytes(p.data);
  }
  gym::enc(w, s.cert);
}
Hash32 share_hash(const ICrypto& c, const ShareEnvelope& s) {
  Writer w;
  enc_core(w, s);
  return gym::hash_tagged(c, "venom.m5.share.v1", w.data());
}
}  // namespace

bool is_photo_part(const std::string& n) {
  return starts(n, "photoface") || starts(n, "photothumb") || starts(n, "photomarker");
}
bool known_part(ShareKind k, const std::string& n) {
  if (k == ShareKind::CreatedBoxer) {
    for (auto* p : kBoxerParts)
      if (n == p) return true;
  } else if (k == ShareKind::Replay) {
    for (auto* p : kReplayParts)
      if (n == p) return true;
  }
  return false;
}

const char* share_err_name(ShareErr e) {
  static const char* n[] = {"ok", "kind", "title", "weight class", "parts", "part name", "part size", "size",
                            "game blob", "photo flag", "signature", "certificate"};
  return n[size_t(e) < sizeof(n) / sizeof(n[0]) ? size_t(e) : 0];
}

ShareErr check_share_schema(const ShareEnvelope& s, const BlobValidator& v) {
  if (s.kind != ShareKind::CreatedBoxer && s.kind != ShareKind::Replay) return ShareErr::Kind;
  if (s.title.empty() || s.title.size() > 32) return ShareErr::Title;
  for (char ch : s.title)
    if (uint8_t(ch) < 0x20 || uint8_t(ch) > 0x7E) return ShareErr::Title;
  if (s.weight_class > 16) return ShareErr::WeightClass;
  if (s.parts.empty() || s.parts.size() > kMaxShareParts) return ShareErr::Parts;
  size_t total = 0;
  bool photo = false, data = false;
  for (size_t i = 0; i < s.parts.size(); ++i) {
    const SharePart& p = s.parts[i];
    if (!known_part(s.kind, p.name)) return ShareErr::PartName;
    for (size_t j = 0; j < i; ++j)
      if (s.parts[j].name == p.name) return ShareErr::PartName;
    if (p.data.empty() || p.data.size() > kMaxSharePart) return ShareErr::PartSize;
    total += p.data.size();
    photo |= is_photo_part(p.name);
    data |= p.name == "fn_boxer_data" || p.name == "venom_recording";
    if (v && !v(p.name, p.data)) return ShareErr::Blob;
  }
  if (!data) return ShareErr::Parts;
  if (total > kMaxShareBytes) return ShareErr::Size;
  if (photo != (s.photo_face != 0)) return ShareErr::PhotoFlag;
  return ShareErr::Ok;
}

bool build_share(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert, ShareEnvelope in,
                 const ShareOptions& opt, const BlobValidator& v, ShareEnvelope& out, ShareErr* err) {
  const bool photos_ok = opt.global_photo_opt_in && opt.share_photo_opt_in;
  std::vector<SharePart> kept;
  bool photo = false;
  for (auto& p : in.parts) {
    if (is_photo_part(p.name) && !photos_ok) continue;  // never leaves the PC
    photo |= is_photo_part(p.name);
    kept.push_back(std::move(p));
  }
  in.parts = std::move(kept);
  in.photo_face = photo ? 1 : 0;
  in.cert = cert;
  in.owner = cert.identity;
  const ShareErr e = check_share_schema(in, v);
  if (err) *err = e;
  if (e != ShareErr::Ok) return false;
  c.sign(device.sk, share_hash(c, in), in.sig);
  out = std::move(in);
  return true;
}

Bytes encode_share(const ShareEnvelope& s) {
  Writer w;
  w.str("VENOM-M5-SHARE1");
  enc_core(w, s);
  w.sig(s.sig);
  return w.take();
}
bool decode_share(const Bytes& b, ShareEnvelope& s) {
  if (b.size() > kMaxShareBytes + 4096) return false;
  Reader r(b);
  if (r.str(32) != "VENOM-M5-SHARE1") return false;
  s.kind = ShareKind(r.u8());
  s.owner = r.h();
  s.title = r.str(64);
  s.weight_class = r.u8();
  s.photo_face = r.u8();
  s.created = r.u64();
  const uint32_t n = r.count(uint32_t(kMaxShareParts));
  s.parts.assign(n, SharePart{});
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    s.parts[i].name = r.str(32);
    s.parts[i].data = r.bytes(uint32_t(kMaxSharePart));
  }
  if (!gym::dec(r, s.cert)) return false;
  s.sig = r.sig();
  return r.finish();
}

ShareErr accept_share(const ICrypto& c, const Bytes& b, const BlobValidator& v, ShareEnvelope& out) {
  ShareEnvelope s;
  if (!decode_share(b, s)) return ShareErr::Size;
  if (!gym::verify_device_cert(c, s.cert) || s.cert.identity != s.owner) return ShareErr::Cert;
  if (!c.verify(s.cert.device, share_hash(c, s), s.sig)) return ShareErr::Sig;
  const ShareErr e = check_share_schema(s, v);
  if (e != ShareErr::Ok) return e;
  out = std::move(s);
  return ShareErr::Ok;
}

bool make_replay_share(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert, const Recording& r,
                       const std::string& title, uint64_t now, ShareEnvelope& out) {
  ShareEnvelope s;
  s.kind = ShareKind::Replay;
  s.title = title;
  s.created = now;
  s.parts.push_back({"venom_recording", encode_recording(r)});
  ShareOptions opt;
  return build_share(c, device, cert, std::move(s), opt, nullptr, out);
}

}  // namespace venom::m5
