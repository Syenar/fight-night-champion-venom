#include "netlib/bencode.h"

namespace venom::net {

bool krpc_parse(const uint8_t* p, size_t n, KrpcMsg& out) {
  out = KrpcMsg();
  if (n == 0 || n > 1500) return false;
  BValue root;
  if (!bdecode(p, n, root)) return false;
  if (root.t != BValue::Dict) return false;
  const std::string* t = root.get_str("t");
  const std::string* y = root.get_str("y");
  if (!t || t->empty() || t->size() > 16) return false;
  if (!y || y->size() != 1) return false;
  out.t = *t;
  out.y = (*y)[0];
  if (const std::string* ip = root.get_str("ip")) {
    if (ip->size() == 6 || ip->size() == 18) out.ip = *ip;
  }
  if (out.y == 'q') {
    const std::string* q = root.get_str("q");
    const BValue* a = root.get("a");
    if (!q || q->empty() || q->size() > 32 || !a || a->t != BValue::Dict) return false;
    const std::string* id = a->get_str("id");
    if (!id || id->size() != 20) return false;
    int64_t ro = 0;
    if (root.get_int("ro", ro)) out.ro = ro == 1;
    out.q = *q;
    out.body = *a;
    return true;
  }
  if (out.y == 'r') {
    const BValue* r = root.get("r");
    if (!r || r->t != BValue::Dict) return false;
    const std::string* id = r->get_str("id");
    if (!id || id->size() != 20) return false;
    out.body = *r;
    return true;
  }
  if (out.y == 'e') {
    const BValue* e = root.get("e");
    if (!e || e->t != BValue::List || e->list.size() < 2) return false;
    if (e->list[0].t != BValue::Int || e->list[1].t != BValue::Str) return false;
    out.err_code = e->list[0].i;
    out.err_msg = e->list[1].s.substr(0, 256);
    return true;
  }
  return false;
}

std::string krpc_query(const std::string& t, const std::string& method, BValue args, bool read_only) {
  BValue m = BValue::mkdict();
  m.set("t", BValue::str(t));
  m.set("y", BValue::str("q"));
  m.set("q", BValue::str(method));
  m.set("a", std::move(args));
  if (read_only) m.set("ro", BValue::integer(1));
  return bencode(m);
}

std::string krpc_response(const std::string& t, BValue r) {
  BValue m = BValue::mkdict();
  m.set("t", BValue::str(t));
  m.set("y", BValue::str("r"));
  m.set("r", std::move(r));
  return bencode(m);
}

std::string krpc_error(const std::string& t, int64_t code, const std::string& msg) {
  BValue m = BValue::mkdict();
  m.set("t", BValue::str(t));
  m.set("y", BValue::str("e"));
  BValue e = BValue::mklist();
  e.list.push_back(BValue::integer(code));
  e.list.push_back(BValue::str(msg));
  m.set("e", std::move(e));
  return bencode(m);
}

}  // namespace venom::net
