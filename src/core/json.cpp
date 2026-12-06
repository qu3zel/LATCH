#include "json.h"
#include <cstdlib>
#include <cstring>

namespace lch {

Json& Json::operator[](const std::string& key) {
    if (type_ != Type::Object) *this = Object();
    for (auto& kv : obj_) if (kv.first == key) return kv.second;
    obj_.emplace_back(key, Json());
    return obj_.back().second;
}

const Json& Json::Get(const std::string& key) const {
    if (type_ == Type::Object)
        for (const auto& kv : obj_) if (kv.first == key) return kv.second;
    return Null();
}

bool Json::Has(const std::string& key) const {
    if (type_ != Type::Object) return false;
    for (const auto& kv : obj_) if (kv.first == key) return true;
    return false;
}

static void EscapeString(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); out += b; }
                else out.push_back((char)c);
        }
    }
    out.push_back('"');
}

void Json::DumpTo(std::string& out, bool pretty, int indent) const {
    auto nl = [&](int ind) { if (pretty) { out.push_back('\n'); out.append((size_t)ind * 2, ' '); } };
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += b_ ? "true" : "false"; break;
        case Type::Number: {
            if (!std::isfinite(n_)) { out += "0"; break; }
            char b[64];
            if (std::fabs(n_) < 9007199254740992.0 && n_ == std::floor(n_)) snprintf(b, sizeof b, "%lld", (long long)n_);
            else snprintf(b, sizeof b, "%.9g", n_);
            out += b; break;
        }
        case Type::String: EscapeString(s_, out); break;
        case Type::Array:
            out.push_back('[');
            for (size_t i = 0; i < arr_.size(); ++i) {
                if (i) out.push_back(',');
                nl(indent + 1);
                arr_[i].DumpTo(out, pretty, indent + 1);
            }
            if (!arr_.empty()) nl(indent);
            out.push_back(']');
            break;
        case Type::Object:
            out.push_back('{');
            for (size_t i = 0; i < obj_.size(); ++i) {
                if (i) out.push_back(',');
                nl(indent + 1);
                EscapeString(obj_[i].first, out);
                out += pretty ? ": " : ":";
                obj_[i].second.DumpTo(out, pretty, indent + 1);
            }
            if (!obj_.empty()) nl(indent);
            out.push_back('}');
            break;
    }
}

std::string Json::Dump(bool pretty) const {
    std::string s;
    DumpTo(s, pretty, 0);
    return s;
}

namespace {
struct Parser {
    const char* p = nullptr;
    const char* end = nullptr;
    std::string err;
    int depth = 0;

    void Ws() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p; }
    bool Fail(const char* m) { if (err.empty()) err = m; return false; }

    static void AppendUtf8(std::string& o, uint32_t cp) {
        if (cp < 0x80) o.push_back((char)cp);
        else if (cp < 0x800) { o.push_back((char)(0xC0 | (cp >> 6))); o.push_back((char)(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) { o.push_back((char)(0xE0 | (cp >> 12))); o.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); o.push_back((char)(0x80 | (cp & 0x3F))); }
        else { o.push_back((char)(0xF0 | (cp >> 18))); o.push_back((char)(0x80 | ((cp >> 12) & 0x3F))); o.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); o.push_back((char)(0x80 | (cp & 0x3F))); }
    }
    bool Hex4(uint32_t& v) {
        if (end - p < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *p++; v <<= 4;
            if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool Str(std::string& o) {
        if (p >= end || *p != '"') return Fail("expected string");
        ++p;
        while (p < end && *p != '"') {
            char c = *p++;
            if (c == '\\') {
                if (p >= end) return Fail("bad escape");
                char e = *p++;
                switch (e) {
                    case '"': o.push_back('"'); break;
                    case '\\': o.push_back('\\'); break;
                    case '/': o.push_back('/'); break;
                    case 'b': o.push_back('\b'); break;
                    case 'f': o.push_back('\f'); break;
                    case 'n': o.push_back('\n'); break;
                    case 'r': o.push_back('\r'); break;
                    case 't': o.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!Hex4(cp)) return Fail("bad \\u escape");
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (end - p < 6 || p[0] != '\\' || p[1] != 'u') return Fail("unpaired surrogate");
                            p += 2; uint32_t lo = 0;
                            if (!Hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return Fail("bad surrogate");
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            return Fail("unpaired surrogate");
                        }
                        AppendUtf8(o, cp);
                        break;
                    }
                    default: return Fail("bad escape");
                }
            } else {
                o.push_back(c);
            }
        }
        if (p >= end) return Fail("unterminated string");
        ++p;
        return true;
    }
    bool Value(Json& out) {
        if (++depth > 256) return Fail("nesting too deep");
        Ws();
        if (p >= end) return Fail("unexpected end");
        bool ok = true;
        if (*p == '{') {
            ++p; out = Json::Object(); Ws();
            if (p < end && *p == '}') { ++p; }
            else for (;;) {
                Ws(); std::string k;
                if (!Str(k)) { ok = false; break; }
                Ws();
                if (p >= end || *p != ':') { ok = Fail("expected ':'"); break; }
                ++p;
                Json v;
                if (!Value(v)) { ok = false; break; }
                out[k] = v;
                Ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; break; }
                ok = Fail("expected ',' or '}'"); break;
            }
        } else if (*p == '[') {
            ++p; out = Json::Array(); Ws();
            if (p < end && *p == ']') { ++p; }
            else for (;;) {
                Json v;
                if (!Value(v)) { ok = false; break; }
                out.Push(v);
                Ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; break; }
                ok = Fail("expected ',' or ']'"); break;
            }
        } else if (*p == '"') {
            std::string s;
            ok = Str(s);
            out = Json(s);
        } else if (end - p >= 4 && !strncmp(p, "true", 4)) { p += 4; out = Json(true); }
        else if (end - p >= 5 && !strncmp(p, "false", 5)) { p += 5; out = Json(false); }
        else if (end - p >= 4 && !strncmp(p, "null", 4)) { p += 4; out = Json(); }
        else if (*p == '-' || (*p >= '0' && *p <= '9')) {
            std::string num;
            while (p < end && (*p == '+' || *p == '-' || *p == '.' || *p == 'e' || *p == 'E' || (*p >= '0' && *p <= '9')))
                num.push_back(*p++);
            char* e = nullptr;
            double d = strtod(num.c_str(), &e);
            if (!e || *e || e == num.c_str() || !std::isfinite(d)) ok = Fail("bad number");
            out = Json(d);
        } else {
            ok = Fail("unexpected character");
        }
        --depth;
        return ok;
    }
};
} // namespace

bool Json::Parse(const std::string& text, Json& out, std::string* error) {
    Parser ps{text.data(), text.data() + text.size()};
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ps.p += 3;
    bool ok = ps.Value(out);
    if (ok) { ps.Ws(); if (ps.p != ps.end) ok = ps.Fail("trailing data"); }
    if (!ok && error) *error = ps.err;
    return ok;
}

} // namespace lch
