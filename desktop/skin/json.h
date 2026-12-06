// json.h - a small JSON reader for the MPC skin files. Objects keep their keys in order and allow duplicates (the
// MPC format has duplicate "version" keys in overlay widgets); get() returns the first match, as the MPC does when
// the key is not next in order.
#pragma once
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace s04tui {

struct JV
{
    enum T { Null, Boolean, Num, Str, Arr, Obj } t = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JV> a;
    std::vector<std::pair<std::string, JV>> o;

    const JV* get(const char* k) const
    {
        for (auto& kv : o) if (kv.first == k) return &kv.second;
        return nullptr;
    }
    std::string str(const char* k, const std::string& def = "") const { const JV* v = get(k); return v && v->t == Str ? v->s : def; }
    double num(const char* k, double def = 0) const { const JV* v = get(k); return v && v->t == Num ? v->n : def; }
    bool flag(const char* k, bool def = false) const { const JV* v = get(k); return v && v->t == Boolean ? v->b : def; }
    const std::vector<JV>& arr(const char* k) const { static const std::vector<JV> none; const JV* v = get(k); return v && v->t == Arr ? v->a : none; }
};

class JsonReader
{
public:
    JsonReader(const char* p, size_t n) : p_(p), e_(p + n) {}
    bool parse(JV& out) { ws(); return value(out); }
private:
    const char* p_; const char* e_;
    void ws() { while (p_ < e_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t')) ++p_; }
    bool lit(const char* s) { size_t n = std::strlen(s); if ((size_t)(e_ - p_) < n || std::strncmp(p_, s, n)) return false; p_ += n; return true; }
    static void utf8(std::string& o, unsigned c)
    {
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
        else { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    }
    bool string(std::string& o)
    {
        if (p_ >= e_ || *p_ != '"') return false;
        ++p_;
        while (p_ < e_ && *p_ != '"')
        {
            if (*p_ == '\\' && p_ + 1 < e_)
            {
                ++p_;
                switch (*p_)
                {
                    case 'n': o += '\n'; break; case 't': o += '\t'; break; case 'r': o += '\r'; break;
                    case 'b': o += '\b'; break; case 'f': o += '\f'; break;
                    case 'u': { if (e_ - p_ < 5) return false; unsigned c = (unsigned)std::strtoul(std::string(p_ + 1, 4).c_str(), nullptr, 16); utf8(o, c); p_ += 4; break; }
                    default: o += *p_;
                }
                ++p_;
            }
            else o += *p_++;
        }
        if (p_ >= e_) return false;
        ++p_;
        return true;
    }
    bool value(JV& v)
    {
        ws();
        if (p_ >= e_) return false;
        const char c = *p_;
        if (c == '{')
        {
            v.t = JV::Obj; ++p_; ws();
            if (p_ < e_ && *p_ == '}') { ++p_; return true; }
            for (;;)
            {
                ws(); std::string k; if (!string(k)) return false;
                ws(); if (p_ >= e_ || *p_ != ':') return false; ++p_;
                v.o.emplace_back(std::move(k), JV()); if (!value(v.o.back().second)) return false;
                ws(); if (p_ < e_ && *p_ == ',') { ++p_; continue; }
                if (p_ < e_ && *p_ == '}') { ++p_; return true; }
                return false;
            }
        }
        if (c == '[')
        {
            v.t = JV::Arr; ++p_; ws();
            if (p_ < e_ && *p_ == ']') { ++p_; return true; }
            for (;;)
            {
                v.a.emplace_back(); if (!value(v.a.back())) return false;
                ws(); if (p_ < e_ && *p_ == ',') { ++p_; continue; }
                if (p_ < e_ && *p_ == ']') { ++p_; return true; }
                return false;
            }
        }
        if (c == '"') { v.t = JV::Str; return string(v.s); }
        if (lit("true")) { v.t = JV::Boolean; v.b = true; return true; }
        if (lit("false")) { v.t = JV::Boolean; v.b = false; return true; }
        if (lit("null")) { v.t = JV::Null; return true; }
        char* end = nullptr; std::string num;
        while (p_ < e_ && (std::strchr("+-.eE", *p_) || (*p_ >= '0' && *p_ <= '9'))) num += *p_++;
        if (num.empty()) return false;
        v.t = JV::Num; v.n = std::strtod(num.c_str(), &end);
        return true;
    }
};

} // namespace s04tui
