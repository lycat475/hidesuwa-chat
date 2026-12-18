#pragma once
// Minimal JSON parser (UTF-8) used for pi RPC events and the app config.
#include <string>
#include <vector>
#include <utility>
#include <cstdlib>
#include <cstdio>

namespace jx {

struct Value {
  enum Type { NUL, BOOL, NUM, STR, ARR, OBJ } type = NUL;
  bool b = false;
  double num = 0;
  std::string str;
  std::vector<Value> arr;
  std::vector<std::pair<std::string, Value>> obj;

  const Value* find(const char* key) const {
    if (type != OBJ) return nullptr;
    for (const auto& kv : obj) {
      if (kv.first == key) return &kv.second;
    }
    return nullptr;
  }
  std::string strVal(const char* key, const std::string& def = "") const {
    const Value* v = find(key);
    return (v && v->type == STR) ? v->str : def;
  }
  bool boolVal(const char* key, bool def) const {
    const Value* v = find(key);
    return (v && v->type == BOOL) ? v->b : def;
  }
  double numVal(const char* key, double def) const {
    const Value* v = find(key);
    return (v && v->type == NUM) ? v->num : def;
  }
};

class Parser {
 public:
  explicit Parser(const std::string& s) : s_(s) {}
  bool parse(Value& out) {
    p_ = 0;
    if (!value(out)) return false;
    skip();
    return p_ == s_.size();
  }

 private:
  const std::string& s_;
  size_t p_ = 0;
  int depth_ = 0;

  void skip() {
    while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\r' || s_[p_] == '\n')) p_++;
  }

  bool value(Value& out) {
    skip();
    if (p_ >= s_.size()) return false;
    if (depth_ > 80) return false;
    const char c = s_[p_];
    if (c == '{') return object(out);
    if (c == '[') return array(out);
    if (c == '"') {
      out.type = Value::STR;
      return string(out.str);
    }
    if (c == 't') {
      if (s_.compare(p_, 4, "true") == 0) { p_ += 4; out.type = Value::BOOL; out.b = true; return true; }
      return false;
    }
    if (c == 'f') {
      if (s_.compare(p_, 5, "false") == 0) { p_ += 5; out.type = Value::BOOL; out.b = false; return true; }
      return false;
    }
    if (c == 'n') {
      if (s_.compare(p_, 4, "null") == 0) { p_ += 4; out.type = Value::NUL; return true; }
      return false;
    }
    return number(out);
  }

  bool number(Value& out) {
    const size_t start = p_;
    if (p_ < s_.size() && (s_[p_] == '-' || s_[p_] == '+')) p_++;
    bool any = false;
    while (p_ < s_.size()) {
      const char c = s_[p_];
      if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
        p_++;
        any = true;
      } else {
        break;
      }
    }
    if (!any) return false;
    const std::string tmp = s_.substr(start, p_ - start);
    char* end = nullptr;
    out.type = Value::NUM;
    out.num = std::strtod(tmp.c_str(), &end);
    return end && *end == '\0';
  }

  static void appendUtf8(std::string& o, unsigned cp) {
    if (cp <= 0x7F) {
      o.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
      o.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
      o.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      o.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      o.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      o.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      o.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  bool hex4(unsigned& v) {
    if (p_ + 4 > s_.size()) return false;
    v = 0;
    for (int i = 0; i < 4; i++) {
      const char c = s_[p_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
      else return false;
    }
    return true;
  }

  bool string(std::string& out) {
    if (p_ >= s_.size() || s_[p_] != '"') return false;
    p_++;
    out.clear();
    while (p_ < s_.size()) {
      const unsigned char c = static_cast<unsigned char>(s_[p_++]);
      if (c == '"') return true;
      if (c != '\\') {
        out.push_back(static_cast<char>(c));
        continue;
      }
      if (p_ >= s_.size()) return false;
      const char e = s_[p_++];
      switch (e) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
          unsigned cp = 0;
          if (!hex4(cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (p_ + 6 <= s_.size() && s_[p_] == '\\' && s_[p_ + 1] == 'u') {
              p_ += 2;
              unsigned lo = 0;
              if (!hex4(lo)) return false;
              if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                appendUtf8(out, cp);
              } else {
                appendUtf8(out, cp);
                appendUtf8(out, lo);
              }
            } else {
              appendUtf8(out, cp);
            }
          } else {
            appendUtf8(out, cp);
          }
          break;
        }
        default:
          return false;
      }
    }
    return false;
  }

  bool object(Value& out) {
    out.type = Value::OBJ;
    p_++;
    depth_++;
    skip();
    if (p_ < s_.size() && s_[p_] == '}') {
      p_++;
      depth_--;
      return true;
    }
    for (;;) {
      skip();
      std::string key;
      if (!string(key)) return false;
      skip();
      if (p_ >= s_.size() || s_[p_] != ':') return false;
      p_++;
      Value v;
      if (!value(v)) return false;
      out.obj.emplace_back(std::move(key), std::move(v));
      skip();
      if (p_ >= s_.size()) return false;
      if (s_[p_] == ',') { p_++; continue; }
      if (s_[p_] == '}') { p_++; depth_--; return true; }
      return false;
    }
  }

  bool array(Value& out) {
    out.type = Value::ARR;
    p_++;
    depth_++;
    skip();
    if (p_ < s_.size() && s_[p_] == ']') {
      p_++;
      depth_--;
      return true;
    }
    for (;;) {
      Value v;
      if (!value(v)) return false;
      out.arr.push_back(std::move(v));
      skip();
      if (p_ >= s_.size()) return false;
      if (s_[p_] == ',') { p_++; continue; }
      if (s_[p_] == ']') { p_++; depth_--; return true; }
      return false;
    }
  }
};

inline bool parse(const std::string& s, Value& out) {
  Parser p(s);
  return p.parse(out);
}

inline void appendEscaped(std::string& o, const std::string& s) {
  o.push_back('"');
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\b': o += "\\b"; break;
      case '\f': o += "\\f"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          o += buf;
        } else {
          o.push_back(static_cast<char>(c));
        }
    }
  }
  o.push_back('"');
}

inline void dumpTo(std::string& o, const Value& v) {
  switch (v.type) {
    case Value::NUL: o += "null"; break;
    case Value::BOOL: o += v.b ? "true" : "false"; break;
    case Value::NUM: {
      char buf[48];
      std::snprintf(buf, sizeof(buf), "%.15g", v.num);
      o += buf;
      break;
    }
    case Value::STR: appendEscaped(o, v.str); break;
    case Value::ARR: {
      o.push_back('[');
      for (size_t i = 0; i < v.arr.size(); i++) {
        if (i) o.push_back(',');
        dumpTo(o, v.arr[i]);
      }
      o.push_back(']');
      break;
    }
    case Value::OBJ: {
      o.push_back('{');
      for (size_t i = 0; i < v.obj.size(); i++) {
        if (i) o.push_back(',');
        appendEscaped(o, v.obj[i].first);
        o.push_back(':');
        dumpTo(o, v.obj[i].second);
      }
      o.push_back('}');
      break;
    }
  }
}

inline std::string dump(const Value& v) {
  std::string o;
  dumpTo(o, v);
  return o;
}

}  // namespace jx
