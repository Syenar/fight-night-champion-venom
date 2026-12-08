#include "netlib/upnp.h"

#include <cstdio>

namespace venom::net {

static std::string lower(std::string s) {
  for (char& c : s)
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  return s;
}
static std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
  return s.substr(a, b - a);
}

bool http_parse_response(const std::string& raw, HttpResponse& out, bool allow_no_length) {
  out = HttpResponse();
  if (raw.size() > 65536) return false;
  size_t hdr_end = raw.find("\r\n\r\n");
  if (hdr_end == std::string::npos) return false;
  size_t line_end = raw.find("\r\n");
  std::string status = raw.substr(0, line_end);
  if (status.compare(0, 7, "HTTP/1.") != 0 || status.size() < 12 || status[8] != ' ') return false;
  if (status[7] != '0' && status[7] != '1') return false;
  int code = 0;
  for (int i = 9; i < 12; ++i) {
    if (status[i] < '0' || status[i] > '9') return false;
    code = code * 10 + (status[i] - '0');
  }
  if (status.size() > 12 && status[12] != ' ') return false;
  out.status = code;
  size_t pos = line_end + 2;
  int count = 0;
  while (pos < hdr_end) {
    size_t e = raw.find("\r\n", pos);
    if (e == std::string::npos || e > hdr_end) e = hdr_end;
    std::string line = raw.substr(pos, e - pos);
    size_t c = line.find(':');
    if (c == std::string::npos || c == 0) return false;
    std::string name = lower(trim(line.substr(0, c)));
    for (char ch : name)
      if (ch <= ' ' || ch >= 127) return false;
    if (++count > 64) return false;
    if (out.headers.count(name)) {
      if (name == "content-length" || name == "location") return false;  // conflicting duplicates
    }
    out.headers[name] = trim(line.substr(c + 1));
    pos = e + 2;
  }
  auto te = out.headers.find("transfer-encoding");
  if (te != out.headers.end() && lower(te->second) != "identity") return false;
  std::string body = raw.substr(hdr_end + 4);
  auto cl = out.headers.find("content-length");
  if (cl != out.headers.end()) {
    const std::string& v = cl->second;
    if (v.empty() || v.size() > 6) return false;
    size_t len = 0;
    for (char ch : v) {
      if (ch < '0' || ch > '9') return false;
      len = len * 10 + size_t(ch - '0');
    }
    if (len > body.size()) return false;
    body.resize(len);
  } else if (!allow_no_length && !body.empty()) {
    return false;
  }
  out.body = body;
  return true;
}

bool ssdp_parse(const uint8_t* p, size_t n, SsdpReply& out) {
  out = SsdpReply();
  if (n > 2048) return false;
  HttpResponse r;
  if (!http_parse_response(std::string(reinterpret_cast<const char*>(p), n), r)) return false;
  if (r.status != 200) return false;
  auto loc = r.headers.find("location");
  auto st = r.headers.find("st");
  if (loc == r.headers.end() || st == r.headers.end()) return false;
  out.location = loc->second;
  out.st = st->second;
  auto usn = r.headers.find("usn");
  if (usn != r.headers.end()) out.usn = usn->second;
  return out.location.size() <= 256;
}

std::string ssdp_msearch() {
  return "M-SEARCH * HTTP/1.1\r\n"
         "HOST: 239.255.255.250:1900\r\n"
         "MAN: \"ssdp:discover\"\r\n"
         "MX: 2\r\n"
         "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
}

bool parse_http_url(const std::string& url, Addr& host, std::string& path) {
  if (url.compare(0, 7, "http://") != 0 || url.size() > 256) return false;
  size_t start = 7;
  size_t slash = url.find('/', start);
  std::string hp = url.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
  path = slash == std::string::npos ? "/" : url.substr(slash);
  for (char c : path)
    if (c <= ' ' || c >= 127) return false;
  if (!parse_v4(hp, host)) return false;
  if (host.port == 0) host.port = 80;
  return true;
}

// Finds <tag> or <ns:tag> starting at `from`; returns position after '>' and
// sets `open_at` to the '<' position.
static size_t find_open(const std::string& xml, const std::string& tag, size_t from, size_t& open_at) {
  size_t pos = from;
  while (true) {
    size_t lt = xml.find('<', pos);
    if (lt == std::string::npos) return std::string::npos;
    size_t gt = xml.find('>', lt);
    if (gt == std::string::npos) return std::string::npos;
    std::string name = xml.substr(lt + 1, gt - lt - 1);
    size_t sp = name.find_first_of(" \t\r\n/");
    if (sp != std::string::npos) name = name.substr(0, sp);
    size_t colon = name.find(':');
    if (colon != std::string::npos) name = name.substr(colon + 1);
    if (!name.empty() && name[0] != '/' && name == tag && xml[gt - 1] != '/') {
      open_at = lt;
      return gt + 1;
    }
    pos = lt + 1;
  }
}
static size_t find_close(const std::string& xml, const std::string& tag, size_t from, size_t& close_end) {
  size_t pos = from;
  while (true) {
    size_t lt = xml.find("</", pos);
    if (lt == std::string::npos) return std::string::npos;
    size_t gt = xml.find('>', lt);
    if (gt == std::string::npos) return std::string::npos;
    std::string name = xml.substr(lt + 2, gt - lt - 2);
    size_t colon = name.find(':');
    if (colon != std::string::npos) name = name.substr(colon + 1);
    if (trim(name) == tag) {
      close_end = gt + 1;
      return lt;
    }
    pos = lt + 2;
  }
}

bool xml_text(const std::string& xml, const std::string& tag, std::string& out) {
  size_t o;
  size_t s = find_open(xml, tag, 0, o);
  if (s == std::string::npos) return false;
  size_t ce;
  size_t e = find_close(xml, tag, s, ce);
  if (e == std::string::npos || e - s > 1024) return false;
  out = trim(xml.substr(s, e - s));
  return true;
}

bool upnp_find_control(const std::string& xml, std::string& service_type, std::string& control_url) {
  if (xml.size() > 65536) return false;
  static const char* prefs[] = {"urn:schemas-upnp-org:service:WANIPConnection:2",
                                "urn:schemas-upnp-org:service:WANIPConnection:1",
                                "urn:schemas-upnp-org:service:WANPPPConnection:1"};
  int best = 99;
  size_t pos = 0;
  int guard = 0;
  while (guard++ < 256) {
    size_t o;
    size_t s = find_open(xml, "service", pos, o);
    if (s == std::string::npos) break;
    size_t ce;
    size_t e = find_close(xml, "service", s, ce);
    if (e == std::string::npos) break;
    std::string block = xml.substr(s, e - s);
    std::string st, cu;
    if (xml_text(block, "serviceType", st) && xml_text(block, "controlURL", cu)) {
      for (int i = 0; i < 3; ++i)
        if (st == prefs[i] && i < best) {
          best = i;
          service_type = st;
          control_url = cu;
        }
    }
    pos = ce;
  }
  return best < 99 && !control_url.empty();
}

std::string soap_request(const Addr& host, const std::string& path, const std::string& service,
                         const std::string& action, const std::string& args_xml) {
  std::string body =
      "<?xml version=\"1.0\"?>\r\n"
      "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
      "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
      "<s:Body><u:" + action + " xmlns:u=\"" + service + "\">" + args_xml + "</u:" + action +
      "></s:Body></s:Envelope>\r\n";
  char hdr[512];
  std::string hp = host.str();
  std::snprintf(hdr, sizeof(hdr),
                "POST %s HTTP/1.1\r\nHOST: %s\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\n"
                "CONTENT-LENGTH: %zu\r\nSOAPACTION: \"%s#%s\"\r\nCONNECTION: close\r\n\r\n",
                path.c_str(), hp.c_str(), body.size(), service.c_str(), action.c_str());
  return std::string(hdr) + body;
}

bool soap_parse_response(const std::string& raw, SoapResult& out) {
  out = SoapResult();
  HttpResponse r;
  if (!http_parse_response(raw, r)) return false;
  if (r.status == 200) {
    out.ok = true;
    std::string ip;
    if (xml_text(r.body, "NewExternalIPAddress", ip)) out.external_ip = ip;
    return true;
  }
  std::string code;
  if (xml_text(r.body, "errorCode", code) && !code.empty() && code.size() <= 4) {
    int v = 0;
    for (char c : code) {
      if (c < '0' || c > '9') return true;
      v = v * 10 + (c - '0');
    }
    out.upnp_error = v;
  }
  return true;
}

bool UpnpClient::start(uint32_t lease_s) {
  lease_ = lease_s;
  state_ = State::Searching;
  uint64_t now = mux_.clock().now_ms();
  deadline_ = now + 3000;
  resend_ = now + 1000;
  Addr group = Addr::v4(239, 255, 255, 250, 1900);
  return mux_.send(SendKind::Ssdp, group, ssdp_msearch());
}

bool UpnpClient::http(const Addr& to, const std::string& req, std::string& resp) {
  if (!mux_.allow().allow_send(SendKind::Http, to, mux_.clock().now_ms())) return false;
  return http_.request(to, req, resp);
}

bool UpnpClient::on_datagram(const Datagram& d) {
  SsdpReply r;
  if (!ssdp_parse(d.data.data(), d.data.size(), r)) return false;
  if (state_ != State::Searching) return true;
  if (!is_lan(d.from)) return true;  // only LAN responders
  configure(d.from, r.location);
  return true;
}

void UpnpClient::configure(const Addr& responder, const std::string& location) {
  Addr host;
  std::string path;
  if (!parse_http_url(location, host, path)) return fail("bad LOCATION");
  // The control host must be the LAN responder itself.
  if (!host.same_ip(responder) || !is_lan(host)) return fail("LOCATION not on the responder");
  if (!mux_.allow().set_router(host)) return fail("router not LAN");
  std::string resp;
  std::string get = "GET " + path + " HTTP/1.1\r\nHOST: " + host.str() + "\r\nCONNECTION: close\r\n\r\n";
  if (!http(host, get, resp)) return fail("description fetch failed");
  HttpResponse hr;
  if (!http_parse_response(resp, hr) || hr.status != 200) return fail("bad description response");
  std::string service, control;
  if (!upnp_find_control(hr.body, service, control)) return fail("no WAN connection service");
  Addr chost = host;
  std::string cpath = control;
  if (control.compare(0, 7, "http://") == 0) {
    if (!parse_http_url(control, chost, cpath)) return fail("bad controlURL");
    if (!chost.same_ip(host)) return fail("controlURL off the router");
  } else if (control.empty() || control[0] != '/') {
    cpath = "/" + control;
  }
  // External address.
  SoapResult sr;
  if (!http(chost, soap_request(chost, cpath, service, "GetExternalIPAddress", ""), resp) ||
      !soap_parse_response(resp, sr) || !sr.ok || !parse_v4(sr.external_ip, external_))
    return fail("GetExternalIPAddress failed");
  // Our LAN address on the router's subnet.
  Addr lan;
  for (const Addr& a : mux_.allow().netinfo().interfaces)
    if (a.family == 4 && is_lan(a) && a.ip[0] == host.ip[0] && a.ip[1] == host.ip[1]) lan = a;
  if (!lan.valid()) return fail("no LAN interface");
  uint16_t want = mux_.local_port();
  for (int attempt = 0; attempt < 4; ++attempt) {
    char args[640];
    std::string lanip = lan.str();
    lanip = lanip.substr(0, lanip.find(':'));
    std::snprintf(args, sizeof(args),
                  "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort>"
                  "<NewProtocol>UDP</NewProtocol><NewInternalPort>%u</NewInternalPort>"
                  "<NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled>"
                  "<NewPortMappingDescription>Venom</NewPortMappingDescription>"
                  "<NewLeaseDuration>%u</NewLeaseDuration>",
                  want, mux_.local_port(), lanip.c_str(), lease_);
    if (!http(chost, soap_request(chost, cpath, service, "AddPortMapping", args), resp)) return fail("SOAP failed");
    if (!soap_parse_response(resp, sr)) return fail("bad SOAP response");
    if (sr.ok) {
      ext_port_ = want;
      state_ = State::Done;
      renew_at_ = mux_.clock().now_ms() + uint64_t(lease_) * 500;
      return;
    }
    if (sr.upnp_error != 718) return fail("AddPortMapping refused");
    want = uint16_t(20000 + rng_.below(40000));  // ConflictInMappingEntry: try another port
  }
  fail("no free external port");
}

void UpnpClient::tick() {
  uint64_t now = mux_.clock().now_ms();
  if (state_ == State::Searching) {
    if (now >= deadline_) return fail("no SSDP reply");
    if (now >= resend_) {
      resend_ = now + 1000;
      mux_.send(SendKind::Ssdp, Addr::v4(239, 255, 255, 250, 1900), ssdp_msearch());
    }
  } else if (state_ == State::Done && renew_at_ && now >= renew_at_) {
    start(lease_);
  }
}

}  // namespace venom::net
