// tui.h - Sixteen04's desktop editor: an interpreter for the MPC "scripted UI" (Plugin Skins/TUI.json + Q-Links.json
// + PNGs, the very files the MPC uses), drawn with cairo, plus the MPC screen chrome around it: the header (preset),
// the function-key tab bar (press a key again for its next sub-tab), the knob pop-up and the list pop-up.
// Eugene 2026-12-06: "keep the UI look and feel and all of the functionality as in the MPC version ... including the
// menu pages". Geometry is the MPC's: 1280 x 800, a tab's area is 1280 x 628 starting 110 px down.
// The skin and fonts are linked into the plugin (tools/pack_skin.py -> s04_skin_blob).
#pragma once
#include <cairo/cairo.h>
#include <cairo/cairo-ft.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "json.h"

extern "C" const unsigned char s04_skin_blob[];
extern "C" const unsigned char s04_skin_blob_end[];

namespace s04tui {

// ---- the plugin side -------------------------------------------------------------------------------------------
struct EditorHost
{
    Sixteen04* eng = nullptr;
    std::function<void(int id, float norm)> setNorm;       // a parameter, normalised 0..1 (as the MPC's VST2 host sets it)
    std::function<void(int id, bool on)> gesture;          // begin / end of a touch on it
    std::function<void(int prog)> setProgram;
    std::function<int()> program;
    std::function<void(int tab, int sub)> tabChanged;      // (for the DAW's remote-control pages: this tab's Q-Links)
};

// ---- handles -------------------------------------------------------------------------------------------------------
struct Cond { int lo = 0, hi = 0, n = 0; bool nonzero = false; };
struct Handle
{
    std::string full;
    int param = -1;                      // Parameter N
    bool local = false; std::string lid; int lrange = 2;
    std::vector<Cond> conds;
    std::string prefix, suffix, name;
    bool resetOnEnd = false, invert = false;
    const std::vector<std::string>* repl = nullptr;
};

struct Ctx
{
    Sixteen04* eng = nullptr;
    std::map<std::string, int> locals;
    EditorHost* host = nullptr;
};

inline bool hValidBase(const Handle* h, const Ctx& c) { return h && (h->local || (h->param >= 0 && h->param < c.eng->numParams())); }
inline float hNorm(const Handle* h, const Ctx& c)
{
    if (!hValidBase(h, c)) return 0.0f;
    float v;
    if (h->local) { auto it = c.locals.find(h->lid); v = it == c.locals.end() ? 0.0f : (float)it->second / (float)std::max(1, h->lrange - 1); }
    else v = c.eng->getNormalised(h->param);
    return h->invert ? 1.0f - v : v;
}
inline bool hValid(const Handle* h, const Ctx& c)
{
    if (!hValidBase(h, c)) return false;
    const float v = hNorm(h, c);
    for (auto& k : h->conds)
    {
        if (k.nonzero) { if (std::fabs(v) < 1e-6f) return false; continue; }
        const int st = k.n > 1 ? (int)std::lround(v * (float)(k.n - 1)) : 0;
        if (st < k.lo || st > k.hi) return false;
    }
    return true;
}
inline int hSteps(const Handle* h) { return !h ? 0 : (h->repl ? (int)h->repl->size() : (h->local ? h->lrange : 0)); }
inline int hStep(const Handle* h, const Ctx& c, int steps = -1)
{
    if (steps < 0) steps = hSteps(h);
    return steps > 1 ? (int)std::lround(hNorm(h, c) * (float)(steps - 1)) : 0;
}
inline std::string hText(const Handle* h, const Ctx& c)
{
    if (!hValidBase(h, c)) return "";
    const int n = hSteps(h);
    if (h->repl && n > 0) return h->prefix + (*h->repl)[(size_t)std::min(n - 1, hStep(h, c))] + h->suffix;
    if (h->local) return std::to_string(hStep(h, c));
    return h->prefix + c.eng->displayText(h->param) + h->suffix;
}
inline std::string hUnit(const Handle* h, const Ctx& c) { return hValidBase(h, c) && !h->local && !h->repl ? c.eng->param(h->param).unit : ""; }
inline std::string hName(const Handle* h, const Ctx& c)
{
    if (!h) return "";
    if (!h->name.empty()) return h->name;
    if (h->local) return h->lid;
    return hValidBase(h, c) ? c.eng->param(h->param).name : "";
}
inline void hSet(const Handle* h, Ctx& c, float v)
{
    if (!hValidBase(h, c)) return;
    v = std::clamp(v, 0.0f, 1.0f);
    const int n = hSteps(h);
    if (n > 1) v = std::round(v * (float)(n - 1)) / (float)(n - 1);
    if (h->invert) v = 1.0f - v;
    if (h->local) { c.locals[h->lid] = (int)std::lround(v * (float)std::max(1, h->lrange - 1)); return; }
    if (c.host && c.host->setNorm) c.host->setNorm(h->param, v);
}
inline void hGesture(const Handle* h, Ctx& c, bool on) { if (hValidBase(h, c) && !h->local && c.host && c.host->gesture) c.host->gesture(h->param, on); }
inline float hDefault(const Handle* h, const Ctx& c)
{
    if (!hValidBase(h, c) || h->local) return 0.0f;
    const mpc::Param& q = c.eng->param(h->param);
    return q.toNormalised(q.def);
}

// ---- the component tree -------------------------------------------------------------------------------------------
struct Action { std::string on, handler, extra; const Handle* h = nullptr; };
enum class WK { Custom, Image, Label, Button, Knob, SliderTT, SliderGeneric, Focus, Other };
struct Node
{
    WK kind = WK::Other;
    std::string type, name;
    const JV* data = nullptr;
    double x = 0, y = 0, w = 0, h = 0;          // absolute, in tab coordinates
    int focusMode = 0;                          // 0 No, 1 Children, 2 Yes
    int showInvalid = 0;                        // 0 Show, 1 Hide, 2 HideOnInvalidName
    int whenVisible = 0;                        // 0 Always, 1 WhenFocussed, 2 WhenNotFocussed
    const Handle* hd = nullptr;                 // the widget's handle (custom component: its Data)
    std::vector<const Handle*> invalidating;
    std::vector<Action> actions;
    bool ignoreMouse = false;
    uint32_t bgF = 0, bgU = 0; std::string bgImgF, bgImgU;
    Node* parent = nullptr;
    std::vector<std::unique_ptr<Node>> kids;
    bool consumes() const { return kind == WK::Button || kind == WK::Knob || kind == WK::SliderTT || kind == WK::SliderGeneric; }
};

struct Tab
{
    std::string name; int fn = 0, sub = 0;
    std::unique_ptr<Node> root;
    std::vector<std::array<double, 4>> qlb;     // Q-Link group rectangles
    std::map<int, int> qlinkOf;                 // parameter -> Q-Link 1..16
    std::vector<int> qlinks;                    // Q-Link 1..16 -> parameter (-1 = none)
    std::string bank = "Column";
};

inline uint32_t colour(const std::string& s) { if (s.empty() || s == "0") return 0; return (uint32_t)std::strtoul(s.c_str(), nullptr, 16); }
inline std::array<double, 4> rect(const std::string& s)
{
    std::array<double, 4> r{ 0, 0, 0, 0 }; std::string t = s; for (char& ch : t) if (ch == ',' || ch == ';' || ch == '\t' || ch == '\n') ch = ' ';
    const char* p = t.c_str(); for (int i = 0; i < 4; ++i) { char* e; r[(size_t)i] = std::strtod(p, &e); if (e == p) break; p = e; }
    return r;
}

// ---- the skin (parsed once per process, shared by every open editor) ---------------------------------------------
class Skin
{
public:
    static Skin& get() { static Skin s; return s; }
    bool ok = false;
    std::vector<Tab> tabs;
    std::map<std::string, const JV*> defs;

    cairo_surface_t* image(const std::string& name)
    {
        std::lock_guard<std::mutex> l(imgMx_);
        auto it = images_.find(name);
        if (it != images_.end()) return it->second;
        cairo_surface_t* s = nullptr;
        auto f = files_.find(name);
        if (f != files_.end())
        {
            struct R { const unsigned char* p; size_t n, pos; } r{ f->second.first, f->second.second, 0 };
            s = cairo_image_surface_create_from_png_stream([](void* c, unsigned char* d, unsigned int n) -> cairo_status_t {
                R* rr = (R*)c; if (rr->pos + n > rr->n) return CAIRO_STATUS_READ_ERROR;
                std::memcpy(d, rr->p + rr->pos, n); rr->pos += n; return CAIRO_STATUS_SUCCESS; }, &r);
            if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(s); s = nullptr; }
        }
        images_[name] = s;
        return s;
    }
    cairo_font_face_t* font(const std::string& style)
    {
        // the MPC's own font, Titillium Web (SIL OFL); it has no Light here, so Light / Thin use Fira Sans Light
        const std::string f = (style == "SemiBold" || style == "SemiBoldItalic") ? "fonts/TitilliumWeb-SemiBold.ttf"
                            : (style == "Bold" || style == "Black" || style == "BoldItalic") ? "fonts/TitilliumWeb-Bold.ttf"
                            : (style == "Light" || style == "Thin" || style == "LightItalic" || style == "ThinItalic") ? "fonts/FiraSans-Light.ttf"
                            : "fonts/TitilliumWeb-Regular.ttf";
        std::lock_guard<std::mutex> l(imgMx_);
        auto it = fonts_.find(f);
        if (it != fonts_.end()) return it->second;
        cairo_font_face_t* face = nullptr;
        auto fl = files_.find(f);
        if (ft_ && fl != files_.end())
        {
            FT_Face ff = nullptr;
            if (!FT_New_Memory_Face(ft_, fl->second.first, (FT_Long)fl->second.second, 0, &ff))
                face = cairo_ft_font_face_create_for_ft_face(ff, 0);
        }
        if (!face) face = cairo_toy_font_face_create("sans-serif", CAIRO_FONT_SLANT_NORMAL, f.find("Bold") != std::string::npos ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        fonts_[f] = face;
        return face;
    }
    const Handle* handle(const std::string& s)
    {
        auto it = handles_.find(s);
        if (it != handles_.end()) return it->second.get();
        auto h = std::make_unique<Handle>(); h->full = s;
        std::string t = s;
        auto num = [&](size_t& p) { int v = std::atoi(t.c_str() + p); while (p < t.size() && t[p] != '/') ++p; ++p; return v; };
        for (;;)
        {
            auto starts = [&](const char* k) { return t.compare(0, std::strlen(k), k) == 0; };
            auto bracket = [&](size_t open, std::string& out) { size_t e = t.find("]/", open); if (e == std::string::npos) return false; out = t.substr(open, e - open); t = t.substr(e + 2); return true; };
            if (starts("IndexedEnabling/")) { size_t p = 16; Cond c; c.lo = c.hi = num(p); c.n = num(p); h->conds.push_back(c); t = t.substr(std::min(p, t.size())); }
            else if (starts("RangedEnabling/")) { size_t p = 15; Cond c; c.lo = num(p); c.hi = num(p); c.n = num(p); h->conds.push_back(c); t = t.substr(std::min(p, t.size())); }
            else if (starts("NonZero/")) { Cond c; c.nonzero = true; h->conds.push_back(c); t = t.substr(8); }
            else if (starts("WithPrefix[")) { if (!bracket(11, h->prefix)) break; }
            else if (starts("WithSuffix[")) { if (!bracket(11, h->suffix)) break; }
            else if (starts("WithName[")) { if (!bracket(9, h->name)) break; }
            else if (starts("ResetOnGestureEnd/")) { h->resetOnEnd = true; t = t.substr(18); }
            else if (starts("Invert/")) { h->invert = true; t = t.substr(7); }
            else if (starts("FromGesture/")) t = t.substr(12);
            else if (starts("DisableCoarseIncrement/")) t = t.substr(23);
            else if (starts("FilterEmptyStrings/")) t = t.substr(19);
            else if (starts("Hold/")) t = t.substr(5);
            else break;
        }
        if (t.compare(0, 10, "Parameter ") == 0) h->param = std::atoi(t.c_str() + 10);
        else if (t.compare(0, 6, "Local/") == 0) { size_t p = 6; h->lrange = std::max(1, num(p)); h->local = true; h->lid = t.substr(std::min(p, t.size())); }
        auto r = repl_.find(s);
        if (r != repl_.end()) h->repl = &r->second;
        Handle* raw = h.get(); handles_[s] = std::move(h);
        return raw;
    }
    std::pair<const unsigned char*, size_t> file(const std::string& n) const { auto f = files_.find(n); return f == files_.end() ? std::make_pair((const unsigned char*)nullptr, (size_t)0) : f->second; }

private:
    Skin() { load(); }
    std::map<std::string, std::pair<const unsigned char*, size_t>> files_;
    std::map<std::string, cairo_surface_t*> images_;
    std::map<std::string, cairo_font_face_t*> fonts_;
    std::map<std::string, std::unique_ptr<Handle>> handles_;
    std::map<std::string, std::vector<std::string>> repl_;
    std::mutex imgMx_;
    FT_Library ft_ = nullptr;
    JV tui_, ql_;

    void load()
    {
        const unsigned char* p = s04_skin_blob; const unsigned char* e = s04_skin_blob_end;
        if (e - p < 12 || std::memcmp(p, "S04SKIN1", 8)) return;
        uint32_t n; std::memcpy(&n, p + 8, 4); p += 12;
        for (uint32_t i = 0; i < n && p < e; ++i)
        {
            uint16_t ln; std::memcpy(&ln, p, 2); p += 2; std::string name((const char*)p, ln); p += ln;
            uint32_t sz; std::memcpy(&sz, p, 4); p += 4; files_[name] = { p, sz }; p += sz;
        }
        FT_Init_FreeType(&ft_);
        auto t = files_.find("TUI.json"); auto q = files_.find("Q-Links.json");
        if (t == files_.end()) return;
        if (!JsonReader((const char*)t->second.first, t->second.second).parse(tui_)) return;
        if (q != files_.end()) JsonReader((const char*)q->second.first, q->second.second).parse(ql_);
        const JV* pd = tui_.get("pageData"); if (!pd) return;
        for (auto& r : pd->arr("replacementStrings"))
        {
            std::vector<std::string> v; for (auto& s : r.arr("value")) v.push_back(s.s);
            repl_[r.str("key")] = std::move(v);
        }
        if (const JV* cd = pd->get("componentDefinitions"))
            for (auto& d : cd->arr("localComponentDefinitions")) if (const JV* v = d.get("value")) defs[d.str("key")] = v;
        for (auto& tj : pd->arr("tabs"))
        {
            Tab tab; tab.name = tj.str("tabName"); tab.fn = (int)tj.num("fnKeyIndex"); tab.sub = (int)tj.num("fnKeySubIndex");
            for (auto& r : tj.arr("qlinkBoundsData")) tab.qlb.push_back(rect(r.s));
            const JV* root = tj.get("componentDefinition");
            if (!root) { auto it = defs.find(tj.str("componentName")); if (it != defs.end()) root = it->second; }
            if (!root) continue;
            tab.root = std::make_unique<Node>(); tab.root->kind = WK::Custom; tab.root->w = 1280; tab.root->h = 628;
            std::vector<const JV*> maps;
            fillCustom(*tab.root, *root, maps);
            tab.qlinks.assign(17, -1);
            if (const JV* sm = ql_.get("Screen Mode Q-Links"))
                for (auto& m : sm->arr("map"))
                    if ((int)m.num("Tab") == tab.fn + 1 && (int)m.num("SubTab") == tab.sub + 1)
                    {
                        tab.bank = m.str("Bank Direction", "Column");
                        if (const JV* qq = m.get("Q-Links"))
                            for (auto& kv : qq->o) { const int k = std::atoi(kv.first.c_str() + 7), pr = (int)kv.second.n;
                                                     if (k >= 1 && k <= 16) { tab.qlinks[(size_t)k] = pr; if (pr >= 0) tab.qlinkOf[pr] = k; } }
                    }
            tabs.push_back(std::move(tab));
        }
        ok = !tabs.empty();
    }
    // a handle as seen inside a component, mapped out through the entries that placed it (innermost first)
    static bool splitMod(const std::string& h, std::string& mod, std::string& rest)
    {
        static const char* simple[] = { "ResetOnGestureEnd/", "Invert/", "FromGesture/", "DisableCoarseIncrement/", "FilterEmptyStrings/", "Hold/", "NonZero/", "AsDB/", "AsDBFromGain/" };
        for (const char* s : simple) if (h.compare(0, std::strlen(s), s) == 0) { mod = s; rest = h.substr(mod.size()); return true; }
        if (h.compare(0, 16, "IndexedEnabling/") == 0 || h.compare(0, 15, "RangedEnabling/") == 0)
        {
            const int segs = h[0] == 'I' ? 3 : 4; size_t p = 0;
            for (int i = 0; i < segs; ++i) { p = h.find('/', p); if (p == std::string::npos) return false; ++p; }
            mod = h.substr(0, p); rest = h.substr(p); return true;
        }
        const size_t b = h.find('['), e = h.find("]/");
        if (b != std::string::npos && e != std::string::npos && b < e && h.find('/') > b) { mod = h.substr(0, e + 2); rest = h.substr(e + 2); return true; }
        return false;
    }
    static std::string mapOnce(const JV* map, const std::string& h)
    {
        if (!map) return h;
        for (auto& kv : map->a) { if (kv.str("key") == h) return kv.str("value"); }
        for (auto& kv : map->a)
        {
            const std::string k = kv.str("key");
            if (!k.empty() && k.back() == '*' && h.compare(0, k.size() - 1, k, 0, k.size() - 1) == 0)
            {
                std::string v = kv.str("value"); const size_t star = v.find('*');
                const std::string restS = h.substr(k.size() - 1);
                return star == std::string::npos ? v : v.substr(0, star) + restS + v.substr(star + 1);
            }
        }
        std::string mod, rest;
        if (splitMod(h, mod, rest)) return mod + mapOnce(map, rest);
        return h;
    }
    static std::string resolve(std::string h, const std::vector<const JV*>& maps) { for (auto it = maps.rbegin(); it != maps.rend(); ++it) h = mapOnce(*it, h); return h; }

    void fillCustom(Node& n, const JV& def, std::vector<const JV*>& maps)
    {
        n.kind = WK::Custom; n.data = &def;
        n.ignoreMouse = def.flag("ignoreMousePresses");
        if (const JV* bg = def.get("backgroundData"))
        {
            if (const JV* f = bg->get("focussed")) { n.bgF = colour(f->str("colour")); n.bgImgF = f->str("image"); }
            if (const JV* u = bg->get("unfocussed")) { n.bgU = colour(u->str("colour")); n.bgImgU = u->str("image"); }
        }
        for (auto& a : def.arr("actions"))
        {
            Action ac; ac.on = a.str("onAction"); ac.handler = a.str("handler"); ac.extra = a.str("additionalData");
            ac.h = handle(resolve(a.str("handleName"), maps));
            n.actions.push_back(ac);
        }
        for (auto& ej : def.arr("componentsData"))
        {
            const JV* cd = ej.get("componentData"); const JV* bj = ej.get("bounds");
            if (!cd || !bj) continue;
            auto c = std::make_unique<Node>(); c->parent = &n;
            c->type = cd->str("type"); c->name = cd->str("name"); c->data = cd->get("data");
            const JV* remap = nullptr;
            if (const JV* hr = ej.get("handle remapping")) remap = hr->get("map");
            else remap = ej.get("map");                                            // legacy v1 entry
            maps.push_back(remap);
            const std::string bt = bj->str("boundsType", "Absolute");
            std::array<double, 4> r = rect(bj->str("bounds"));
            if (bt == "Proportional") { r[0] *= n.w; r[1] *= n.h; r[2] *= n.w; r[3] *= n.h; }
            c->x = n.x + r[0]; c->y = n.y + r[1]; c->w = r[2]; c->h = r[3];
            const std::string fm = bj->str("acceptsHWFocus", "Yes"); c->focusMode = fm == "No" ? 0 : (fm == "Children" ? 1 : 2);
            const std::string si = bj->str("showWhenDataModelInvalid", "Show"); c->showInvalid = si == "Hide" ? 1 : (si == "HideOnInvalidName" ? 2 : 0);
            const std::string wv = bj->str("whenVisible", "Always"); c->whenVisible = wv == "WhenFocussed" ? 1 : (wv == "WhenNotFocussed" ? 2 : 0);
            for (auto& ih : bj->arr("additionalInvalidatingHandles")) c->invalidating.push_back(handle(resolve(ih.s, maps)));
            auto d = defs.find(c->type);
            if (d != defs.end())
            {
                c->hd = handle(resolve("Data", maps));
                if (c->hd->param < 0 && !c->hd->local) c->hd = nullptr;
                fillCustom(*c, *d->second, maps);
            }
            else
            {
                const JV* dj = c->data;
                const std::string ty = c->type;
                if (ty == "Image") c->kind = WK::Image;
                else if (ty == "Label") c->kind = WK::Label;
                else if (ty == "Button") c->kind = WK::Button;
                else if (ty == "Knob") c->kind = WK::Knob;
                else if (ty == "Focus") c->kind = WK::Focus;
                else if (ty == "Slider") c->kind = dj && dj->str("sliderType", "GenericLegacy") == "TrackAndThumb" ? WK::SliderTT : WK::SliderGeneric;
                if (dj && dj->get("handleName") && !(c->kind == WK::Label && dj->str("type") == "Text"))
                {
                    const Handle* hh = handle(resolve(dj->str("handleName"), maps));
                    if (hh->param >= 0 || hh->local) c->hd = hh;
                }
            }
            maps.pop_back();
            n.kids.push_back(std::move(c));
        }
    }
};

// ---- the editor ------------------------------------------------------------------------------------------------------
class Ui
{
public:
    static constexpr int W = 1280, H = 800, TOP = 110, TAB_H = 628, FOOT = TOP + TAB_H;

    explicit Ui(EditorHost h) : host_(std::move(h)), skin_(Skin::get())
    {
        ctx_.eng = host_.eng; ctx_.host = &host_;
        for (int k = 0; k < 6; ++k) subOf_[k] = 0;
        select(0);
    }
    bool ok() const { return skin_.ok; }
    // a fingerprint of everything drawn: every parameter (the engine's display parameters too: playheads, caps,
    // patch texts), the preset and the editor's own state. The window repaints only when it changes.
    uint64_t stateHash() const
    {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
        const int n = ctx_.eng->numParams();
        for (int i = 0; i < n; ++i) { float f = ctx_.eng->getNormalised(i); uint32_t b; std::memcpy(&b, &f, 4); mix(b); }
        mix((uint64_t)(host_.program ? host_.program() : 0)); mix((uint64_t)cur_); mix((uint64_t)(uintptr_t)focused_); mix((uint64_t)(qGroup_ + 1));
        mix((uint64_t)ov_.kind); mix((uint64_t)ov_.scroll); mix((uint64_t)(uintptr_t)ov_.h);
        for (auto& kv : ctx_.locals) mix((uint64_t)kv.second);
        return h;
    }
    int tab() const { return cur_; }

    // ---------------------------------------------------------------------------------------------------------- draw
    void draw(cairo_t* cr)
    {
        cairo_save(cr);
        rectFill(cr, 0, 0, W, H, 0xff000000);
        if (!skin_.ok) { text(cr, "skin not found", 0, 0, W, H, 30, 0xffffffff, "SemiBold", 0, 0); cairo_restore(cr); return; }
        drawHeader(cr);
        cairo_save(cr);
        cairo_rectangle(cr, 0, TOP, W, TAB_H); cairo_clip(cr);
        cairo_translate(cr, 0, TOP);
        Tab& t = skin_.tabs[(size_t)cur_];
        drawNode(cr, *t.root);
        if (qGroup_ >= 0 && qGroup_ < (int)t.qlb.size())
        {
            const auto& r = t.qlb[(size_t)qGroup_];
            roundRect(cr, r[0] + 1, r[1] + 1, r[2] - 2, r[3] - 2, 6); argb(cr, 0xb0ffffff); cairo_set_line_width(cr, 2); cairo_stroke(cr);
        }
        cairo_restore(cr);
        drawFooter(cr);
        if (ov_.kind) drawOverlay(cr);
        cairo_restore(cr);
    }

    // --------------------------------------------------------------------------------------------------------- input
    // button: 1 left, 3 right. Right click = the MPC's double tap (opens a control's pop-up).
    void mouseDown(double x, double y, int button, bool shift)
    {
        shift_ = shift;
        if (ov_.kind) { overlayDown(x, y); return; }
        if (y < TOP) { headerDown(x, y); return; }
        if (y >= FOOT) { footerDown(x); return; }
        const double tx = x, ty = y - TOP;
        std::vector<Node*> path;
        Node* target = hit(*skin_.tabs[(size_t)cur_].root, tx, ty, path);
        if (!target) return;
        const auto now = std::chrono::steady_clock::now();
        const bool dbl = button == 3 || (target == lastNode_ && now - lastClick_ < std::chrono::milliseconds(350));
        lastNode_ = target; lastClick_ = now;
        for (auto it = path.rbegin(); it != path.rend(); ++it) if ((*it)->focusMode == 2) { focused_ = *it; break; }
        if (button == 3 && !target->consumes()) { fire(path, "Double Click"); return; }
        fire(path, "Mouse Down");
        if (dbl) { fire(path, "Double Click"); if (ov_.kind) return; }
        if (ov_.kind) { ov_.dragging = true; ov_.y0 = y; ov_.v0 = hNorm(ov_.h, ctx_); ov_.moved = false; return; }
        if (button == 3) return;
        startGesture(target, tx, ty);
    }
    void mouseDrag(double x, double y)
    {
        if (ov_.kind) { if (ov_.dragging) overlayDrag(y); return; }
        if (!drag_.node) return;
        Node& n = *drag_.node; const Handle* h = n.hd;
        const double ty = y - TOP;
        switch (n.kind)
        {
            case WK::SliderTT: setFromThumb(n, x, ty); break;
            case WK::Knob:
            {   // as a JUCE rotary-vertical-drag slider (the MPC's widgets are JUCE): 250 px = the full range,
                // relative to where the drag started; stepped values snap
                const std::string o = n.data->str("dragOrientation", "Vertical");
                const double d = o == "Horizontal" ? x - drag_.x0 : drag_.y0 - ty;
                hSet(h, ctx_, (float)(drag_.v0 + d / 250.0 * (shift_ ? 0.1 : 1.0)));
                break;
            }
            case WK::SliderGeneric: setFromBar(n, x); break;
            default: break;
        }
    }
    void mouseUp()
    {
        endDrag();                                   // also when a pop-up opened during the drag
        if (ov_.kind)
        {
            if (ov_.dragging && ov_.closeOnUp && !ov_.moved) ov_ = Overlay();
            ov_.dragging = false; ov_.closeOnUp = false;
        }
    }
    // the mouse wheel = the MPC's data wheel, on the control under the pointer (shift: fine)
    void wheel(double x, double y, int dir, bool shift)
    {
        if (ov_.kind == 1) { nudge(ov_.h, dir, shift); return; }
        if (ov_.kind == 2) { ov_.scroll = std::max(0, ov_.scroll - dir); return; }
        if (y < TOP || y >= FOOT)
        {
            if (y < TOP && x > 330 && x < 950 && host_.setProgram) { const int n = ctx_.eng->numPrograms(); host_.setProgram((host_.program() - dir + n) % n); }
            return;
        }
        std::vector<Node*> path;
        Node* t = hit(*skin_.tabs[(size_t)cur_].root, x, y - TOP, path);
        if (!t) return;
        for (auto it = path.rbegin(); it != path.rend(); ++it)
            if ((*it)->hd && (*it)->kind != WK::Label && (*it)->kind != WK::Image)
            {
                Node& n = **it;
                if (n.kind == WK::Button)
                {
                    const int g = (int)n.data->num("numButtonsInGroup", 1), steps = std::max(g, 2);
                    hSet(n.hd, ctx_, (float)std::clamp(hStep(n.hd, ctx_, steps) + dir, 0, steps - 1) / (float)(steps - 1));
                }
                else nudge(n.hd, dir, shift);
                return;
            }
    }
    // F1..F6 = the function keys; Escape closes a pop-up
    void key(int fkey, bool escape)
    {
        if (escape) { ov_ = Overlay(); return; }
        if (fkey >= 1 && fkey <= 6) pressFn(fkey - 1);
    }

private:
    struct Drag { Node* node = nullptr; double x0 = 0, y0 = 0, v0 = 0; };
    struct Overlay { int kind = 0; const Handle* h = nullptr; bool presets = false, dragging = false, moved = false, closeOnUp = false; double y0 = 0, v0 = 0; int scroll = 0; };
    EditorHost host_;
    Skin& skin_;
    Ctx ctx_;
    int cur_ = 0, subOf_[6]; int qGroup_ = -1;
    Node* focused_ = nullptr;
    Node* lastNode_ = nullptr;
    std::chrono::steady_clock::time_point lastClick_{};
    Drag drag_;
    Overlay ov_;
    bool shift_ = false;

    // ---- tabs ----
    void select(int idx)
    {
        if (idx < 0 || idx >= (int)skin_.tabs.size()) return;
        endDrag();                                   // a tab change mid-drag: the host still hears the gesture end
        cur_ = idx; focused_ = nullptr; qGroup_ = -1;
        subOf_[skin_.tabs[(size_t)idx].fn] = skin_.tabs[(size_t)idx].sub;
        if (host_.tabChanged) host_.tabChanged(skin_.tabs[(size_t)idx].fn, skin_.tabs[(size_t)idx].sub);
    }
    int find(int fn, int sub) const { for (size_t i = 0; i < skin_.tabs.size(); ++i) if (skin_.tabs[i].fn == fn && skin_.tabs[i].sub == sub) return (int)i; return -1; }
    int subs(int fn) const { int n = 0; for (auto& t : skin_.tabs) if (t.fn == fn) n = std::max(n, t.sub + 1); return n; }
    void pressFn(int fn)
    {
        if (subs(fn) == 0) return;
        const Tab& t = skin_.tabs[(size_t)cur_];
        int sub = t.fn == fn ? (t.sub + 1) % subs(fn) : subOf_[fn];        // the same key again = its next sub-tab
        const int i = find(fn, sub);
        select(i >= 0 ? i : find(fn, 0));
    }

    // ---- visibility / hit testing ----
    bool visible(const Node& n) const
    {
        if (n.whenVisible == 1 && focused_ != n.parent) return false;
        if (n.whenVisible == 2 && focused_ == n.parent) return false;
        if (n.showInvalid && n.hd && !hValid(n.hd, ctx_)) return false;
        if (n.showInvalid == 2 && n.hd && hName(n.hd, ctx_).empty()) return false;
        for (const Handle* h : n.invalidating) if (!hValid(h, ctx_)) return false;
        return true;
    }
    // the topmost control under (x, y): a touch control, or a component with actions; path = root .. target
    Node* hit(Node& n, double x, double y, std::vector<Node*>& path)
    {
        if (!visible(n) || (n.parent && n.ignoreMouse)) return nullptr;
        if (n.parent && (x < n.x || y < n.y || x >= n.x + n.w || y >= n.y + n.h)) return nullptr;
        path.push_back(&n);
        for (auto it = n.kids.rbegin(); it != n.kids.rend(); ++it)
        {
            Node* r = hit(**it, x, y, path);
            if (r) return r;
        }
        if (n.consumes() || (n.kind == WK::Custom && n.parent && !n.actions.empty())) return &n;
        path.pop_back();
        return nullptr;
    }
    void fire(const std::vector<Node*>& path, const char* on)
    {
        for (auto it = path.rbegin(); it != path.rend(); ++it)
            for (auto& a : (*it)->actions)
                if (a.on == on)
                {
                    if (a.handler == "Q-Link") qlink(a.h);
                    else if (a.handler == "Show Overlay") showOverlay(a.extra, a.h);
                    else if (a.handler == "Toggle Switch" && a.h) hSet(a.h, ctx_, hNorm(a.h, ctx_) > 0.5f ? 0.0f : 1.0f);
                }
    }
    void qlink(const Handle* h)
    {
        if (!h || h->param < 0) return;
        const Tab& t = skin_.tabs[(size_t)cur_];
        auto it = t.qlinkOf.find(h->param);
        if (it == t.qlinkOf.end()) return;
        const int q = it->second;
        qGroup_ = (t.bank == "Row" || t.bank == "RowTopDown") ? 3 - (q - 1) / 4 : (q - 1) % 4;
    }
    void showOverlay(const std::string& comp, const Handle* h)
    {
        if (!h) return;
        auto d = skin_.defs.find(comp);
        std::string kind = "KnobOverlay";
        if (d != skin_.defs.end())
            for (auto& e : d->second->arr("componentsData")) if (const JV* cd = e.get("componentData")) kind = cd->str("type", kind);
        ov_ = Overlay(); ov_.h = h;
        ov_.kind = (kind == "MenuOverlay" && hSteps(h) > 1) ? 2 : 1;
        if (ov_.kind == 2) ov_.scroll = scrollFor(hStep(h, ctx_), hSteps(h));
    }

    // ---- gestures ----
    // The one place a drag ends: a momentary control goes back to its default, then the host hears GESTURE_END
    // (review 2026-12-14: a tab change, a second button or a pop-up used to drop drag_ without either).
    void endDrag()
    {
        if (drag_.node)
        {
            const Handle* h = drag_.node->hd;
            if (h && h->resetOnEnd) hSet(h, ctx_, hDefault(h, ctx_));
            hGesture(h, ctx_, false);
        }
        drag_ = Drag();
    }
    void startGesture(Node* t, double x, double y)
    {
        const Handle* h = t->hd;
        if (!h) return;
        endDrag(); drag_.node = t; drag_.x0 = x; drag_.y0 = y; drag_.v0 = hNorm(h, ctx_);
        hGesture(h, ctx_, true);
        switch (t->kind)
        {
            case WK::Button:
            {
                const int g = (int)t->data->num("numButtonsInGroup", 1), id = (int)t->data->num("buttonId", 1), steps = std::max(g, 2);
                if (g <= 1 && !h->resetOnEnd) hSet(h, ctx_, hStep(h, ctx_, steps) == 1 ? 0.0f : 1.0f);   // a toggle
                else hSet(h, ctx_, (float)id / (float)(steps - 1));                                     // a radio member / momentary
                break;
            }
            case WK::SliderTT: setFromThumb(*t, x, y); break;
            case WK::SliderGeneric: setFromBar(*t, x); break;
            default: break;
        }
    }
    // the generic bar: like a JUCE linear bar, a touch puts the value where the finger is
    void setFromBar(Node& n, double x) { hSet(n.hd, ctx_, (float)std::clamp((x - n.x - 4) / std::max(1.0, n.w - 8), 0.0, 1.0)); }
    void setFromThumb(Node& n, double x, double y)
    {
        cairo_surface_t* th = skin_.image(n.data->str("thumbImage"));
        const double tw = th ? cairo_image_surface_get_width(th) : 20, tht = th ? cairo_image_surface_get_height(th) : 20;
        double v;
        if (n.data->str("direction") == "Horizontal") v = (x - n.x - tw / 2) / std::max(1.0, n.w - tw);
        else v = 1.0 - (y - n.y - tht / 2) / std::max(1.0, n.h - tht);
        hSet(n.hd, ctx_, (float)std::clamp(v, 0.0, 1.0));
    }
    void nudge(const Handle* h, int dir, bool fine)
    {
        if (!h) return;
        const int n = hSteps(h);
        float d;
        if (n > 1) d = 1.0f / (float)(n - 1);
        else if (!h->local && h->param >= 0 && ctx_.eng->param(h->param).kind != mpc::Param::Kind::Float)
        { const mpc::Param& q = ctx_.eng->param(h->param); const float range = q.kind == mpc::Param::Kind::Choice ? (float)q.choices.size() - 1 : q.max - q.min; d = range > 0 ? 1.0f / range : 1.0f; }
        else d = fine ? 0.001f : 0.01f;
        hGesture(h, ctx_, true); hSet(h, ctx_, hNorm(h, ctx_) + (float)dir * d); hGesture(h, ctx_, false);
    }

    // ---- header / footer (the MPC's own chrome) ----
    static constexpr double PRE_X = 330, PRE_W = 620;
    void drawHeader(cairo_t* cr)
    {
        rectFill(cr, 0, 0, W, 46, 0xff0b0b0c);
        rectFill(cr, 0, 46, W, TOP - 46, 0xff1e1d1e);
        rectFill(cr, 0, TOP - 1, W, 1, 0xff3a3a3a);
        text(cr, "PLUGIN", 18, 0, 200, 46, 24, 0xff8a8a8c, "SemiBold", -1, 0);
        text(cr, "Sixteen04", 18, 46, 300, TOP - 46, 44, 0xfff05a1e, "SemiBold", -1, 0);
        const Tab& t = skin_.tabs[(size_t)cur_];
        text(cr, t.name, W - 318, 0, 300, 46, 24, 0xffd8d4cc, "SemiBold", 1, 0);
        // the preset: < name >  (tap the name = the list)
        roundRect(cr, PRE_X, 56, PRE_W, 44, 6); argb(cr, 0xff121112); cairo_fill_preserve(cr); argb(cr, 0xff4a4846); cairo_set_line_width(cr, 1); cairo_stroke(cr);
        for (int k = 0; k < 2; ++k)                                         // < and > (drawn: the font has no arrows)
        {
            const double ax = k ? PRE_X + PRE_W - 25 : PRE_X + 25, d = k ? 1 : -1;
            cairo_move_to(cr, ax + 7 * d, 78); cairo_line_to(cr, ax - 5 * d, 70); cairo_line_to(cr, ax - 5 * d, 86); cairo_close_path(cr);
            argb(cr, 0xfff05a1e); cairo_fill(cr);
        }
        const int prog = host_.program ? host_.program() : 0;
        text(cr, ctx_.eng->programName(prog), PRE_X + 50, 56, PRE_W - 100, 44, 34, 0xffffffff, "SemiBold", 0, 0);
        text(cr, "PRESET", PRE_X - 110, 56, 100, 44, 20, 0xff8a8a8c, "SemiBold", 1, 0);
    }
    void headerDown(double x, double y)
    {
        if (y < 56 || y > 100 || !host_.setProgram) return;
        const int n = ctx_.eng->numPrograms(), p = host_.program();
        if (x >= PRE_X && x < PRE_X + 50) host_.setProgram((p + n - 1) % n);
        else if (x >= PRE_X + PRE_W - 50 && x < PRE_X + PRE_W) host_.setProgram((p + 1) % n);
        else if (x >= PRE_X && x < PRE_X + PRE_W) { ov_ = Overlay(); ov_.kind = 2; ov_.presets = true; ov_.scroll = scrollFor(p, n); }
    }
    static constexpr double FN_W = W / 6.0;
    void drawFooter(cairo_t* cr)
    {
        rectFill(cr, 0, FOOT, W, H - FOOT, 0xff0b0b0c);
        const Tab& t = skin_.tabs[(size_t)cur_];
        for (int k = 0; k < 6; ++k)
        {
            const int ns = subs(k); const double x = k * FN_W;
            if (k) rectFill(cr, x, FOOT + 12, 1, H - FOOT - 24, 0xff2e2d2e);
            if (!ns) continue;
            const bool on = t.fn == k;
            const int si = on ? t.sub : subOf_[k], ti = find(k, si);
            const std::string nm = ti >= 0 ? skin_.tabs[(size_t)ti].name : "";
            if (on) { roundRect(cr, x + 8, FOOT + 8, FN_W - 16, H - FOOT - 16, 5); argb(cr, 0xffe6e2da); cairo_fill(cr); }
            text(cr, nm, x, FOOT, FN_W, H - FOOT - (ns > 1 ? 10 : 0), 28, on ? 0xff121112 : 0xffd8d4cc, "SemiBold", 0, 0);
            if (ns > 1)                                                         // sub-tab dots: pressing again moves on
                for (int s = 0; s < ns; ++s)
                {
                    const double cx = x + FN_W / 2 + (s - (ns - 1) / 2.0) * 11, cy = H - 15;
                    cairo_arc(cr, cx, cy, s == si ? 3.4 : 2.4, 0, 2 * M_PI);
                    argb(cr, on ? (s == si ? 0xfff05a1e : 0xff7a7672) : (s == si ? 0xffd8d4cc : 0xff4a4846)); cairo_fill(cr);
                }
        }
    }
    void footerDown(double x) { pressFn(std::clamp((int)(x / FN_W), 0, 5)); }

    // ---- pop-ups ----
    static constexpr double KO_W = 560, KO_H = 440, KO_X = (W - KO_W) / 2, KO_Y = (H - KO_H) / 2;
    static constexpr int ROWS = 12;
    int choices() const { return ov_.presets ? ctx_.eng->numPrograms() : hSteps(ov_.h); }
    std::string choice(int i) const { return ov_.presets ? std::string(ctx_.eng->programName(i)) : (*ov_.h->repl)[(size_t)i]; }
    int current() const { return ov_.presets ? host_.program() : hStep(ov_.h, ctx_); }
    static int scrollFor(int cur, int n) { const int cols = 4, page = ROWS * cols; (void)n; return cur >= page ? (cur / ROWS - cols + 1) : 0; }
    void menuGeom(int n, double& x0, double& y0, double& cw, double& rh, int& cols) const
    {
        cols = std::min(4, (n + ROWS - 1) / ROWS); if (cols < 1) cols = 1;
        cw = 290; rh = 44;
        const int rows = std::min(ROWS, n);
        x0 = (W - cols * cw) / 2; y0 = std::max(70.0, (H - rows * rh) / 2 + 20);
    }
    void drawOverlay(cairo_t* cr)
    {
        rectFill(cr, 0, 0, W, H, 0xb4000000);
        if (ov_.kind == 1)
        {
            roundRect(cr, KO_X, KO_Y, KO_W, KO_H, 10); argb(cr, 0xff1e1d1e); cairo_fill_preserve(cr); argb(cr, 0xff4a4846); cairo_set_line_width(cr, 1); cairo_stroke(cr);
            cairo_save(cr); roundRect(cr, KO_X, KO_Y, KO_W, 64, 10); cairo_clip(cr); rectFill(cr, KO_X, KO_Y, KO_W, 64, 0xff2c2b2c); cairo_restore(cr);
            std::string nm = hName(ov_.h, ctx_); for (char& c : nm) c = (char)std::toupper((unsigned char)c);
            text(cr, nm, KO_X + 24, KO_Y, KO_W - 48, 64, 38, 0xffffffff, "SemiBold", 0, 0);
            const double cx = W / 2.0, cy = KO_Y + 64 + 170, r = 120, a0 = M_PI * 0.75, a1 = M_PI * 2.25;
            const float v = hNorm(ov_.h, ctx_);
            cairo_new_path(cr);
            cairo_set_line_width(cr, 16); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_arc(cr, cx, cy, r, a0, a1); argb(cr, 0xff3a3938); cairo_stroke(cr);
            if (v > 0.001f) { cairo_arc(cr, cx, cy, r, a0, a0 + (a1 - a0) * v); argb(cr, 0xffe81f40); cairo_stroke(cr); }
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
            const double pa = a0 + (a1 - a0) * v;
            cairo_set_line_width(cr, 4); cairo_move_to(cr, cx + std::cos(pa) * (r - 40), cy + std::sin(pa) * (r - 40)); cairo_line_to(cr, cx + std::cos(pa) * (r - 16), cy + std::sin(pa) * (r - 16));
            argb(cr, 0xffffffff); cairo_stroke(cr);
            std::string val = hText(ov_.h, ctx_); const std::string u = hUnit(ov_.h, ctx_);
            if (!u.empty() && val.find(u) == std::string::npos) val += " " + u;
            text(cr, val, cx - r + 20, cy - 40, 2 * r - 40, 80, 56, 0xffffffff, "SemiBold", 0, 0);
            text(cr, "drag up / down or scroll  \xc2\xb7  shift = fine  \xc2\xb7  tap outside to close", KO_X, KO_Y + KO_H - 46, KO_W, 30, 20, 0xff8a8a8c, "Regular", 0, 0);
            return;
        }
        const int n = choices(), cur = current();
        double x0, y0, cw, rh; int cols; menuGeom(n, x0, y0, cw, rh, cols);
        std::string title = ov_.presets ? "PRESET" : hName(ov_.h, ctx_); for (char& c : title) c = (char)std::toupper((unsigned char)c);
        text(cr, title, 0, y0 - 60, W, 44, 36, 0xffffffff, "SemiBold", 0, 0);
        for (int i = ov_.scroll * ROWS, k = 0; i < n && k < ROWS * cols; ++i, ++k)
        {
            const double x = x0 + (k / ROWS) * cw, y = y0 + (k % ROWS) * rh;
            const bool on = i == cur;
            roundRect(cr, x + 4, y + 3, cw - 8, rh - 6, 5); argb(cr, on ? 0xffe81f40 : 0xff1e1d1e); cairo_fill(cr);
            text(cr, choice(i), x + 18, y, cw - 30, rh, 27, 0xffffffff, on ? "SemiBold" : "Regular", -1, 0);
        }
        if (n > ROWS * cols) text(cr, "scroll for more", 0, H - 40, W, 30, 20, 0xff8a8a8c, "Regular", 0, 0);
    }
    void overlayDown(double x, double y)
    {
        if (ov_.kind == 1)
        {
            if (x < KO_X || x > KO_X + KO_W || y < KO_Y || y > KO_Y + KO_H) { ov_ = Overlay(); return; }    // Focus Lost
            ov_.dragging = true; ov_.y0 = y; ov_.v0 = hNorm(ov_.h, ctx_); ov_.moved = false;
            hGesture(ov_.h, ctx_, true);
            return;
        }
        const int n = choices();
        double x0, y0, cw, rh; int cols; menuGeom(n, x0, y0, cw, rh, cols);
        const int c = (int)std::floor((x - x0) / cw), r = (int)std::floor((y - y0) / rh);
        if (c >= 0 && c < cols && r >= 0 && r < ROWS)
        {
            const int i = ov_.scroll * ROWS + c * ROWS + r;
            if (i < n)
            {
                if (ov_.presets) host_.setProgram(i);
                else { hGesture(ov_.h, ctx_, true); hSet(ov_.h, ctx_, (float)i / (float)std::max(1, n - 1)); hGesture(ov_.h, ctx_, false); }
            }
        }
        ov_ = Overlay();
    }
    void overlayDrag(double y)
    {
        const double d = ov_.y0 - y;
        if (std::fabs(d) > 2) ov_.moved = true;
        const int st = hSteps(ov_.h);
        double v;
        if (st > 1) { const double px = std::clamp(240.0 / (st - 1), 5.0, 28.0); v = ov_.v0 + std::round(d / px) / (st - 1); }
        else v = ov_.v0 + d / 300.0 * (shift_ ? 0.1 : 1.0);
        hSet(ov_.h, ctx_, (float)v);
    }

    // ---- drawing the tree ----
    void drawNode(cairo_t* cr, Node& n)
    {
        if (!visible(n)) return;
        switch (n.kind)
        {
            case WK::Custom:
            {
                const bool f = focused_ == &n;
                const uint32_t c = f ? n.bgF : n.bgU; const std::string& im = f ? n.bgImgF : n.bgImgU;
                if (c >> 24) rectFill(cr, n.x, n.y, n.w, n.h, c);
                if (!im.empty()) imageScaled(cr, skin_.image(im), 0, -1, n.x, n.y, n.w, n.h);
                for (auto& k : n.kids) drawNode(cr, *k);
                break;
            }
            case WK::Image:
            {
                const uint32_t c = colour(n.data->str("colour")); if (c >> 24) rectFill(cr, n.x, n.y, n.w, n.h, c);
                cairo_surface_t* s = skin_.image(n.data->str("image"));
                if (!s) break;
                if (n.data->str("imageType") == "FilmStrip")
                {
                    const int fr = std::max(1, (int)n.data->num("numFrames", 1));
                    const double fh = (double)cairo_image_surface_get_height(s) / fr;
                    const int f = n.hd ? std::clamp((int)std::lround(hNorm(n.hd, ctx_) * (fr - 1)), 0, fr - 1) : 0;
                    imageScaled(cr, s, f * fh, fh, n.x, n.y, n.w, n.h);
                }
                else imageScaled(cr, s, 0, -1, n.x, n.y, n.w, n.h);
                break;
            }
            case WK::Knob:
            {
                cairo_surface_t* s = skin_.image(n.data->str("filmStrip"));
                if (!s) break;
                const int fr = std::max(1, (int)n.data->num("numFrames", 1));
                const double fh = (double)cairo_image_surface_get_height(s) / fr;
                float v = hNorm(n.hd, ctx_); if (n.data->flag("invert")) v = 1 - v;
                imageScaled(cr, s, std::clamp((int)std::lround(v * (fr - 1)), 0, fr - 1) * fh, fh, n.x, n.y, n.w, n.h);
                break;
            }
            case WK::Button:
            {
                const int g = (int)n.data->num("numButtonsInGroup", 1), id = (int)n.data->num("buttonId", 1);
                const bool lit = hStep(n.hd, ctx_, std::max(g, 2)) == id;
                imageCentred(cr, skin_.image(n.data->str(lit ? "onImage" : "offImage")), n.x, n.y, n.w, n.h);
                break;
            }
            case WK::SliderTT:
            {
                cairo_surface_t* th = skin_.image(n.data->str("thumbImage"));
                if (!th) break;
                const double tw = cairo_image_surface_get_width(th), tht = cairo_image_surface_get_height(th);
                const float v = hNorm(n.hd, ctx_);
                if (n.data->str("direction") == "Horizontal") imageAt(cr, th, n.x + v * (n.w - tw), n.y + (n.h - tht) / 2);
                else imageAt(cr, th, n.x + (n.w - tw) / 2, n.y + (1.0 - v) * (n.h - tht));
                break;
            }
            case WK::SliderGeneric:
            {
                std::string nm = hName(n.hd, ctx_); for (char& c : nm) c = (char)std::toupper((unsigned char)c);
                text(cr, nm, n.x + 4, n.y, n.w * 0.55, 34, 28, 0xff8a8a8c, "SemiBold", -1, 0);
                std::string val = hText(n.hd, ctx_);
                text(cr, val, n.x + n.w * 0.4, n.y, n.w * 0.6 - 4, 34, 34, 0xffffffff, "SemiBold", 1, 0);
                const double by = n.y + n.h - 26;
                roundRect(cr, n.x + 4, by, n.w - 8, 16, 3); argb(cr, 0xff2c2b2c); cairo_fill(cr);
                const float v = hNorm(n.hd, ctx_);
                if (v > 0.002f) { roundRect(cr, n.x + 4, by, (n.w - 8) * v, 16, 3); argb(cr, 0xffe81f40); cairo_fill(cr); }
                break;
            }
            case WK::Label:
            {
                const JV* ts = n.data->get("textStyle"); if (!ts) break;
                const std::string ty = n.data->str("type");
                std::string s = ty == "Text" ? n.data->str("text") : (ty == "Name" ? hName(n.hd, ctx_) : hText(n.hd, ctx_));
                styled(cr, s, *ts, n.x, n.y, n.w, n.h);
                break;
            }
            case WK::Focus:
            {
                const double in = n.data->num("backgroundInset", 0), th = n.data->num("outlineThickness", 1);
                rectFill(cr, n.x + in, n.y + in, n.w - 2 * in, n.h - 2 * in, colour(n.data->str("backgroundColour", "19ffffff")));
                argb(cr, colour(n.data->str("outlineColour", "ffe81f40")));
                cairo_set_line_width(cr, th); cairo_rectangle(cr, n.x + th / 2, n.y + th / 2, n.w - th, n.h - th); cairo_stroke(cr);
                break;
            }
            default: break;
        }
    }

    // ---- primitives ----
    static void argb(cairo_t* cr, uint32_t c) { cairo_set_source_rgba(cr, ((c >> 16) & 255) / 255.0, ((c >> 8) & 255) / 255.0, (c & 255) / 255.0, ((c >> 24) & 255) / 255.0); }
    static void rectFill(cairo_t* cr, double x, double y, double w, double h, uint32_t c) { argb(cr, c); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr); }
    static void roundRect(cairo_t* cr, double x, double y, double w, double h, double r)
    {
        cairo_new_sub_path(cr);
        cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0); cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
        cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI); cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2); cairo_close_path(cr);
    }
    // part of an image (rows sy .. sy + sh; sh < 0 = all), scaled into a rectangle
    static void imageScaled(cairo_t* cr, cairo_surface_t* s, double sy, double sh, double x, double y, double w, double h)
    {
        if (!s || w <= 0 || h <= 0) return;
        const double iw = cairo_image_surface_get_width(s); if (sh < 0) sh = cairo_image_surface_get_height(s);
        cairo_save(cr);
        cairo_rectangle(cr, x, y, w, h); cairo_clip(cr);
        cairo_translate(cr, x, y); cairo_scale(cr, w / iw, h / sh);
        cairo_set_source_surface(cr, s, 0, -sy);
        cairo_pattern_set_filter(cairo_get_source(cr), (std::fabs(w - iw) < 0.5 && std::fabs(h - sh) < 0.5) ? CAIRO_FILTER_FAST : CAIRO_FILTER_BILINEAR);
        cairo_paint(cr);
        cairo_restore(cr);
    }
    static void imageAt(cairo_t* cr, cairo_surface_t* s, double x, double y)
    {
        if (!s) return;
        cairo_set_source_surface(cr, s, std::round(x), std::round(y));
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
        cairo_paint(cr);
    }
    static void imageCentred(cairo_t* cr, cairo_surface_t* s, double x, double y, double w, double h)
    {
        if (!s) return;
        imageAt(cr, s, x + (w - cairo_image_surface_get_width(s)) / 2, y + (h - cairo_image_surface_get_height(s)) / 2);
    }
    // text in a box; hj -1 left, 0 centre, 1 right; vj -1 top, 0 centre, 1 bottom. Squeezed (to 70 %) then cut with
    // an ellipsis if it does not fit, like the MPC's labels. size = the MPC font height (ascent + descent).
    void text(cairo_t* cr, const std::string& s, double x, double y, double w, double h, double size, uint32_t col, const char* style, int hj, int vj)
    {
        if (s.empty()) return;
        cairo_save(cr);
        cairo_set_font_face(cr, skin_.font(style));
        static cairo_font_options_t* fo = [] { cairo_font_options_t* o = cairo_font_options_create();
            cairo_font_options_set_hint_metrics(o, CAIRO_HINT_METRICS_OFF); cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_SLIGHT);
            cairo_font_options_set_antialias(o, CAIRO_ANTIALIAS_GRAY); return o; }();
        cairo_set_font_options(cr, fo);
        cairo_font_extents_t fe; cairo_set_font_size(cr, 100.0); cairo_font_extents(cr, &fe);
        const double em = 100.0 * size / std::max(1.0, fe.ascent + fe.descent);
        cairo_set_font_size(cr, em); cairo_font_extents(cr, &fe);
        std::string t = s;
        cairo_text_extents_t te; cairo_text_extents(cr, t.c_str(), &te);
        double sx = 1.0;
        if (te.x_advance > w && w > 0)
        {
            sx = std::max(0.7, w / te.x_advance);
            static const std::string ell = "\xe2\x80\xa6";
            while (te.x_advance * sx > w && t.size() > ell.size())
            {
                // drop the ellipsis added last time, then one whole UTF-8 character, then add the ellipsis again
                // (the text must get shorter every pass, or this never ends)
                if (t.size() >= ell.size() && t.compare(t.size() - ell.size(), ell.size(), ell) == 0) t.resize(t.size() - ell.size());
                if (t.empty()) break;
                while (t.size() > 1 && ((unsigned char)t.back() & 0xC0) == 0x80) t.pop_back();
                t.pop_back();
                t += ell; cairo_text_extents(cr, t.c_str(), &te);
            }
        }
        const double tw = te.x_advance * sx;
        const double tx = hj < 0 ? x : (hj == 0 ? x + (w - tw) / 2 : x + w - tw);
        const double ty = vj < 0 ? y + fe.ascent : (vj == 0 ? y + (h - (fe.ascent + fe.descent)) / 2 + fe.ascent : y + h - fe.descent);
        argb(cr, col);
        cairo_translate(cr, tx, ty); cairo_scale(cr, sx, 1.0);
        cairo_move_to(cr, 0, 0); cairo_show_text(cr, t.c_str());
        cairo_new_path(cr);
        cairo_restore(cr);
    }
    void styled(cairo_t* cr, std::string s, const JV& ts, double x, double y, double w, double h)
    {
        const JV* f = ts.get("font");
        const std::string just = ts.str("justification"), cs = ts.str("case");
        if (cs == "Upper Case") for (char& c : s) c = (char)std::toupper((unsigned char)c);
        else if (cs == "Lower Case") for (char& c : s) c = (char)std::tolower((unsigned char)c);
        const int hj = just.find("horizontallyCentred") != std::string::npos ? 0 : (just.find("right") != std::string::npos ? 1 : -1);
        const int vj = just.find("verticallyCentred") != std::string::npos ? 0 : (just.find("bottom") != std::string::npos ? 1 : (just.find("top") != std::string::npos ? -1 : 0));
        const std::string style = f ? f->str("style", "Regular") : "Regular";
        text(cr, s, x, y, w, h, f ? f->num("height", 15) : 15, colour(ts.str("colour", "ffffffff")), style.c_str(), hj, vj);
    }
};

} // namespace s04tui
