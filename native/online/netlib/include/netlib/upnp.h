// UPnP-IGD client: SSDP M-SEARCH (multicast on the LAN), device description
// fetch, SOAP GetExternalIPAddress and AddPortMapping (UDP) on the router's
// control URL. LAN only: the description and control URLs must be IPv4
// literals equal to the SSDP responder's LAN address.
#pragma once
#include <map>
#include <string>

#include "netlib/mux.h"

namespace venom::net {

struct HttpResponse {
  int status = 0;
  std::map<std::string, std::string> headers;  // lower-cased names
  std::string body;
};
// Strict HTTP/1.x response parser (status line, headers, Content-Length or
// end-of-message body; chunked encoding is refused). Bounded to 64 KiB.
bool http_parse_response(const std::string& raw, HttpResponse& out, bool allow_no_length = true);
// SSDP search reply: an HTTP 200 with LOCATION and ST headers.
struct SsdpReply {
  std::string location, st, usn;
};
bool ssdp_parse(const uint8_t* p, size_t n, SsdpReply& out);
std::string ssdp_msearch();
// "http://a.b.c.d:port/path" (IPv4 literal hosts only).
bool parse_http_url(const std::string& url, Addr& host, std::string& path);
// Finds the WANIPConnection:2 / :1 or WANPPPConnection:1 control URL in a
// device description; resolves a relative URL against `base`.
bool upnp_find_control(const std::string& xml, std::string& service_type, std::string& control_url);
// Text content of the first <tag>...</tag> (namespace prefixes tolerated).
bool xml_text(const std::string& xml, const std::string& tag, std::string& out);
std::string soap_request(const Addr& host, const std::string& path, const std::string& service,
                         const std::string& action, const std::string& args_xml);
struct SoapResult {
  bool ok = false;
  int upnp_error = 0;
  std::string external_ip;
};
bool soap_parse_response(const std::string& raw, SoapResult& out);

class UpnpClient {
 public:
  UpnpClient(Mux& m, IHttp& http, IRandom& rng) : mux_(m), http_(http), rng_(rng) {}
  // Sends M-SEARCH; waits up to 3 s for a reply from a LAN address.
  bool start(uint32_t lease_s = 3600);
  bool on_datagram(const Datagram& d);
  void tick();
  bool done() const { return state_ == State::Done || state_ == State::Failed; }
  bool ok() const { return state_ == State::Done; }
  Addr mapped() const { return external_.with_port(ext_port_); }
  // Router's external address (may be private / CGNAT: then the mapping is
  // not a useful public candidate).
  const Addr& external() const { return external_; }
  const char* fail_reason() const { return fail_; }

 private:
  enum class State { Idle, Searching, Done, Failed };
  void configure(const Addr& router, const std::string& location);
  bool http(const Addr& to, const std::string& req, std::string& resp);
  void fail(const char* why) {
    state_ = State::Failed;
    fail_ = why;
  }
  Mux& mux_;
  IHttp& http_;
  IRandom& rng_;
  State state_ = State::Idle;
  uint32_t lease_ = 3600;
  uint64_t deadline_ = 0, renew_at_ = 0, resend_ = 0;
  Addr external_;
  uint16_t ext_port_ = 0;
  const char* fail_ = "";
};

}  // namespace venom::net
