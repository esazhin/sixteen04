// editor.h - Sixteen04's desktop editor (first stab): everything on one screen - the four pages x 16 steps at once
// (Eugene 2026-12-06: "seeing all 4 pages at once might be cool"), each step's fader with its note, and its BUS /
// PLAY / CONTROL cells right under it; the play settings on top; the eight voices along the bottom.
// Drawn with cairo, independent of the window system (the CLAP wrapper hosts it in an X11 window; tools/editor_png
// renders it to a PNG). Talks to the engine only through EditorHost.
#pragma once
#include <cairo/cairo.h>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace sixteen04ui {

struct EditorHost
{
    Sixteen04* eng = nullptr;
    std::function<void(int id, double hostValue)> set;   // a parameter, in the host's units (floats 0..1, others plain)
    std::function<void(int prog)> setProgram;
    std::function<int()> program;
    std::function<void(int id, bool on)> gesture;          // begin / end of a drag
};

class Editor
{
public:
    static constexpr int W = 1280, H = 935;
    explicit Editor(EditorHost h) : h_(std::move(h)) {}

    // ---------------------------------------------------------------------------------------------------- drawing
    void draw(cairo_t* cr)
    {
        Sixteen04& e = *h_.eng;
        hits_.clear();
        rect(cr, 0, 0, W, H, 0x121112);
        // title + play settings
        text(cr, 18, 34, "Sixteen04", 26, kOrange, true, "serif");
        presetBox(cr, 200, 12, 250, 34);
        int x = 470;
        x = choiceBox(cr, x, 12, 92, "STEP", Sixteen04::kDiv);
        x = sliderBox(cr, x, 12, 130, "GATE", Sixteen04::kGate);
        x = choiceBox(cr, x, 12, 92, "QUANT", Sixteen04::kQuant);
        x = choiceBox(cr, x, 12, 92, "FOLLOW", Sixteen04::kFollow);
        x = choiceBox(cr, x, 12, 92, "ORDER", Sixteen04::kOrder);
        x = sliderBox(cr, x, 12, 120, "HUMANIZE", Sixteen04::kHumanize);
        x = sliderBox(cr, x, 12, 120, "VOLUME", Sixteen04::kVolume);
        // the four pages
        for (int pg = 0; pg < 4; ++pg) pageRow(cr, pg, kTop + pg * kRowH);
        // the voices
        for (int b = 0; b < 8; ++b) busStrip(cr, b, 8 + b * 158, kBusY);
        text(cr, W - 12, H - 8, "drag faders / sliders  -  click a cell to step through its choices  -  right-click a slider: its default", 10, 0x8a8680, false, "sans", 1);
    }

    // ---------------------------------------------------------------------------------------------------- input
    void mouseDown(double x, double y, bool right)
    {
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
            if (x >= it->x && x < it->x + it->w && y >= it->y && y < it->y + it->h)
            {
                drag_ = *it;
                if (right && (drag_.kind == Hit::Slider || drag_.kind == Hit::Fader)) { resetDefault(drag_.id); drag_.kind = Hit::Off; return; }
                switch (drag_.kind)
                {
                    case Hit::Fader: case Hit::Slider: if (h_.gesture) h_.gesture(drag_.id, true); mouseDrag(x, y); break;
                    case Hit::Cycle: cycle(drag_.id, drag_.step, right ? -1 : 1); drag_.kind = Hit::Off; break;
                    case Hit::Toggle: { const bool v = h_.eng->getBool(drag_.id); h_.set(drag_.id, v ? 0.0 : 1.0); drag_.kind = Hit::Off; break; }
                    case Hit::Preset: { const int n = h_.eng->numPrograms(), p = h_.program(); h_.setProgram((p + drag_.step + n) % n); drag_.kind = Hit::Off; break; }
                    case Hit::BaseNote: baseY_ = y; baseStart_ = h_.eng->get(drag_.id); break;
                    default: break;
                }
                return;
            }
        drag_.kind = Hit::Off;
    }
    void mouseDrag(double x, double y)
    {
        const Sixteen04& e = *h_.eng;
        switch (drag_.kind)
        {
            case Hit::Fader: { const double v = 1.0 - (y - drag_.y - 4) / (drag_.h - 8); setFloat(drag_.id, clamp01(v)); break; }
            case Hit::Slider: { const double v = (x - drag_.x - 2) / (drag_.w - 4); setFloat(drag_.id, clamp01(v)); break; }
            case Hit::BaseNote:
            {
                const mpc::Param& q = e.param(drag_.id);
                const double v = std::round(baseStart_ + (baseY_ - y) / 6.0);
                h_.set(drag_.id, std::fmin(q.max, std::fmax(q.min, v)));
                break;
            }
            default: break;
        }
    }
    void mouseUp() { if ((drag_.kind == Hit::Fader || drag_.kind == Hit::Slider) && h_.gesture) h_.gesture(drag_.id, false); drag_.kind = Hit::Off; }
    void wheel(double x, double y, int dir)
    {
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
            if (x >= it->x && x < it->x + it->w && y >= it->y && y < it->y + it->h)
            {
                if (it->kind == Hit::Cycle) cycle(it->id, it->step, dir);
                else if (it->kind == Hit::Fader || it->kind == Hit::Slider)
                {
                    const mpc::Param& q = h_.eng->param(it->id);
                    const double step = it->kind == Hit::Fader ? stepFor(it->id) : 0.01;
                    if (q.kind == mpc::Param::Kind::Float) setFloat(it->id, clamp01(h_.eng->getNormalised(it->id) + dir * step));
                }
                else if (it->kind == Hit::BaseNote) { const mpc::Param& q = h_.eng->param(it->id); h_.set(it->id, std::fmin(q.max, std::fmax(q.min, h_.eng->get(it->id) + dir))); }
                return;
            }
    }

private:
    static constexpr unsigned kOrange = 0xf05a1e, kAmber = 0xffb020, kSky = 0x5ab4ff, kWhite = 0xf0ece4, kGrey = 0x8a8680;
    static constexpr int kTop = 60, kRowH = 158, kPageW = 118, kColW = 70, kBusY = kTop + 4 * kRowH + 6;
    struct Hit { enum Kind { Off, Fader, Slider, Cycle, Toggle, Preset, BaseNote } kind = Off; int id = 0, step = 0; double x = 0, y = 0, w = 0, h = 0; };

    double stepFor(int id) const
    {   // a fader's wheel step: one semitone when quantized, else 1 %
        const int q = h_.eng->getInt(Sixteen04::kQuant);
        (void)id; return q == 1 ? 1.0 / 12.0 : q == 2 ? 1.0 / 24.0 : 0.01;
    }
    static double clamp01(double v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
    void setFloat(int id, double norm) { h_.set(id, norm); }
    void resetDefault(int id) { const mpc::Param& q = h_.eng->param(id); h_.set(id, q.kind == mpc::Param::Kind::Float ? q.toNormalised(q.def) : q.def); }
    void cycle(int id, int /*unused*/, int dir)
    {
        const mpc::Param& q = h_.eng->param(id);
        const int lo = (int)q.min, hi = q.kind == mpc::Param::Kind::Choice ? (int)q.choices.size() - 1 : (int)q.max;
        int v = h_.eng->getInt(id) + dir;
        if (v > hi) v = lo; if (v < lo) v = hi;
        h_.set(id, v);
    }
    std::string txt(int id) const
    {
        std::string s; const float plain = h_.eng->get(id);
        if (!h_.eng->formatValue(id, plain, s)) { s = h_.eng->param(id).display(plain); if (!h_.eng->param(id).unit.empty()) s += " " + h_.eng->param(id).unit; }
        return s;
    }

    // ---- primitives ----
    static void rgb(cairo_t* cr, unsigned c, double a = 1.0) { cairo_set_source_rgba(cr, ((c >> 16) & 255) / 255.0, ((c >> 8) & 255) / 255.0, (c & 255) / 255.0, a); }
    static void rect(cairo_t* cr, double x, double y, double w, double h, unsigned c, double a = 1.0) { rgb(cr, c, a); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr); }
    static void rrect(cairo_t* cr, double x, double y, double w, double h, double r)
    {
        cairo_new_sub_path(cr);
        cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0); cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
        cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI); cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2); cairo_close_path(cr);
    }
    static void box(cairo_t* cr, double x, double y, double w, double h, unsigned fill, unsigned line, double r = 4)
    { rrect(cr, x + 0.5, y + 0.5, w - 1, h - 1, r); rgb(cr, fill); cairo_fill_preserve(cr); rgb(cr, line); cairo_set_line_width(cr, 1); cairo_stroke(cr); }
    // align: -1 left, 0 centre, 1 right
    static void text(cairo_t* cr, double x, double y, const std::string& s, double size, unsigned c, bool bold = true, const char* face = "sans", int align = -1)
    {
        cairo_select_font_face(cr, face, CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, size);
        cairo_text_extents_t ex; cairo_text_extents(cr, s.c_str(), &ex);
        const double dx = align < 0 ? 0 : (align == 0 ? -ex.x_advance / 2 : -ex.x_advance);
        rgb(cr, c); cairo_move_to(cr, x + dx, y); cairo_show_text(cr, s.c_str());
    }
    void hit(Hit::Kind k, int id, double x, double y, double w, double h, int step = 0) { Hit t; t.kind = k; t.id = id; t.x = x; t.y = y; t.w = w; t.h = h; t.step = step; hits_.push_back(t); }

    // ---- widgets ----
    void presetBox(cairo_t* cr, double x, double y, double w, double h)
    {
        box(cr, x, y, w, h, 0x000000, kOrange);
        text(cr, x + w / 2, y + 23, h_.eng->programName(h_.program()), 15, kWhite, true, "sans", 0);
        text(cr, x + 10, y + 23, "<", 16, kOrange); text(cr, x + w - 18, y + 23, ">", 16, kOrange);
        hit(Hit::Preset, 0, x, y, 40, h, -1); hit(Hit::Preset, 0, x + w - 40, y, 40, h, 1);
    }
    int choiceBox(cairo_t* cr, int x, int y, int w, const char* label, int id)
    {
        text(cr, x + 2, y + 8, label, 9, kOrange);
        box(cr, x, y + 12, w - 8, 24, 0x000000, 0x5a5650);
        text(cr, x + (w - 8) / 2, y + 29, txt(id), 12, kWhite, true, "sans", 0);
        hit(Hit::Cycle, id, x, y, w - 8, 36);
        return x + w;
    }
    int sliderBox(cairo_t* cr, int x, int y, int w, const char* label, int id)
    {
        text(cr, x + 2, y + 8, label, 9, kOrange);
        text(cr, x + w - 10, y + 8, txt(id), 9, kWhite, false, "sans", 1);
        slider(cr, x, y + 14, w - 8, 20, id, kOrange);
        return x + w;
    }
    void slider(cairo_t* cr, double x, double y, double w, double h, int id, unsigned col)
    {
        box(cr, x, y, w, h, 0x000000, 0x5a5650, 3);
        const double v = h_.eng->getNormalised(id);
        rrect(cr, x + 2, y + 2, std::fmax(2.0, (w - 4) * v), h - 4, 2); rgb(cr, col, 0.85); cairo_fill(cr);
        hit(Hit::Slider, id, x, y, w, h);
    }
    void pageRow(cairo_t* cr, int pg, int y)
    {
        Sixteen04& e = *h_.eng;
        const bool lane = e.getBool(Sixteen04::kPageLane0 + pg), use = e.getBool(Sixteen04::kPageUse0 + pg);
        const bool sounding = e.getInt(Sixteen04::kPlayhead0 + 2 * pg) > 0 || e.getInt(Sixteen04::kPlayhead0 + 2 * pg + 1) > 0;
        const bool live = lane || use || sounding;       // (a page can also play through the patchbay)
        box(cr, 8, y, W - 16, kRowH - 6, 0x1a191b, 0x3a3836, 6);
        // the page's own box
        text(cr, 18, y + 22, "PAGE " + std::to_string(pg + 1), 15, live ? kWhite : kGrey);
        toggle(cr, 18, y + 32, 46, 22, Sixteen04::kPageUse0 + pg, "IN USE", 0x2fa84f);
        toggle(cr, 68, y + 32, 46, 22, Sixteen04::kPageLane0 + pg, "LANE", kSky);
        text(cr, 18, y + 70, "BASE", 9, kOrange);
        box(cr, 18, y + 74, 96, 22, 0x000000, 0x5a5650);
        text(cr, 66, y + 90, txt(Sixteen04::kPageBase0 + pg), 12, kWhite, true, "sans", 0);
        hit(Hit::BaseNote, Sixteen04::kPageBase0 + pg, 18, y + 74, 96, 22);
        if (lane)
        {
            text(cr, 18, y + 114, "LANE LENGTH", 9, kOrange);
            choice(cr, 18, y + 118, 96, 20, Sixteen04::kPageDiv0 + pg);
        }
        // its 16 steps
        for (int i = 0; i < 16; ++i)
        {
            const int g = 16 * pg + i, x = kPageW + 12 + i * kColW + (i >= 8 ? 6 : 0), stage = g / 8;
            const bool playing = e.getInt(Sixteen04::kPlayhead0 + stage) == i % 8 + 1;
            const bool rest = e.getBool(Sixteen04::kCtlOn0 + g);
            if (i == 8) { rgb(cr, 0x3a3836); cairo_rectangle(cr, x - 5, y + 6, 1, kRowH - 18); cairo_fill(cr); }
            // fader
            const double fx = x + 8, fy = y + 6, fw = kColW - 22, fh = 78;
            box(cr, fx + fw / 2 - 3, fy, 6, fh, 0x0a0a0a, 0x2a2826, 3);
            const double v = e.get(Sixteen04::kPitchShown0 + g);
            const double cy = fy + 4 + (1.0 - v) * (fh - 8);
            box(cr, fx, cy - 7, fw, 14, playing ? 0x46a0ff : (rest ? 0x4a4642 : 0xdedad4), playing ? 0xb4d8ff : 0x6e6e6e, 3);
            hit(Hit::Fader, Sixteen04::kPitch0 + g, fx - 4, fy, fw + 8, fh);
            text(cr, fx + fw / 2, y + 98, rest ? "-" : txt(Sixteen04::kPitch0 + g), 11, playing ? 0x8cc8ff : 0xcfcac0, true, "sans", 0);
            // BUS / PLAY / CONTROL cells
            static const char* busTxt[3] = { "STG", "B2", "B1" };
            static const unsigned busCol[3] = { 0x9b59d0, kSky, kAmber };
            const int bv = e.getInt(Sixteen04::kBus0 + g);
            cell(cr, x + 4, y + 104, kColW - 14, 15, busTxt[bv < 0 ? 0 : bv % 3], busCol[bv < 0 ? 0 : bv % 3], Sixteen04::kBus0 + g);
            static const char* playTxt[3] = { "TIE", "ACC", "PLAY" };
            static const unsigned playCol[3] = { 0x2fa84f, kOrange, 0x6e6a64 };
            const int pv = e.getInt(Sixteen04::kPlay0 + g);
            cell(cr, x + 4, y + 120, kColW - 14, 15, playTxt[pv < 0 ? 0 : pv % 3], playCol[pv < 0 ? 0 : pv % 3], Sixteen04::kPlay0 + g);
            static const char* ctlTxt[3] = { "RESET", "SKIP", "REST" };
            const bool on = e.getBool(Sixteen04::kCtlOn0 + g);
            const int cv = e.getInt(Sixteen04::kCtl0 + g);
            // control: click = on/off; right-click / wheel = which (RESET / SKIP / REST)
            box(cr, x + 4, y + 136, kColW - 14, 15, on ? 0x3a1410 : 0x000000, on ? 0xe1281e : 0x3a3836, 3);
            text(cr, x + 4 + (kColW - 14) / 2.0, y + 147, ctlTxt[cv < 0 ? 0 : cv % 3], 9, on ? 0xff8070 : 0x5a5650, true, "sans", 0);
            hit(Hit::Toggle, Sixteen04::kCtlOn0 + g, x + 4, y + 136, kColW - 14, 15);
            hit(Hit::Cycle, Sixteen04::kCtl0 + g, x + 4 + (kColW - 14) * 0.75, y + 136, (kColW - 14) * 0.25, 15);
        }
        if (!live) { rect(cr, kPageW + 8, y + 2, W - kPageW - 26, kRowH - 12, 0x121112, 0.45); }
    }
    void cell(cairo_t* cr, double x, double y, double w, double h, const char* t, unsigned col, int id)
    {
        box(cr, x, y, w, h, 0x000000, col, 3);
        text(cr, x + w / 2, y + 11, t, 9, col, true, "sans", 0);
        hit(Hit::Cycle, id, x, y, w, h);
    }
    void toggle(cairo_t* cr, double x, double y, double w, double h, int id, const char* t, unsigned col)
    {
        const bool on = h_.eng->getBool(id);
        box(cr, x, y, w, h, on ? col : 0x000000, on ? col : 0x5a5650, 3);
        text(cr, x + w / 2, y + h / 2 + 4, t, 9, on ? 0xffffff : kGrey, true, "sans", 0);
        hit(Hit::Toggle, id, x, y, w, h);
    }
    void choice(cairo_t* cr, double x, double y, double w, double h, int id)
    {
        box(cr, x, y, w, h, 0x000000, 0x5a5650, 3);
        text(cr, x + w / 2, y + h / 2 + 4, txt(id), 11, kWhite, true, "sans", 0);
        hit(Hit::Cycle, id, x, y, w, h);
    }
    void busStrip(cairo_t* cr, int b, double x, double y)
    {
        static const unsigned cols[8] = { kAmber, kSky, 0x2fa84f, 0xe14bd2, 0xf05a1e, 0x22d2e6, 0xf0e632, 0xa04bdc };
        const int V = Sixteen04::kBusVoice0 + b * kVP;
        box(cr, x, y, 150, H - y - 22, 0x1a191b, cols[b], 6);
        text(cr, x + 10, y + 20, "BUS " + std::to_string(b + 1), 14, cols[b]);
        toggle(cr, x + 100, y + 6, 42, 18, V + kIdxBusVoice, "ON", 0x2fa84f);
        choice(cr, x + 8, y + 28, 64, 20, V + kIdxWave);
        choice(cr, x + 76, y + 28, 66, 20, Sixteen04::kFModel0 + b);
        struct { const char* n; int id; } rows[] = { { "CUTOFF", V + kIdxCutoff }, { "RESO", V + kIdxRes }, { "ENV", V + kIdxEnvAmt },
                                                    { "DECAY", V + kIdxDecay }, { "RELEASE", V + kIdxRelease }, { "MODE", V + kIdxMode }, { "LEVEL", V + kIdxLevel } };
        double yy = y + 54;
        for (auto& r : rows)
        {
            text(cr, x + 8, yy + 10, r.n, 8, kGrey);
            text(cr, x + 142, yy + 10, txt(r.id), 8, kWhite, false, "sans", 1);
            slider(cr, x + 8, yy + 13, 134, 9, r.id, cols[b]);
            yy += 24;
        }
    }

    EditorHost h_;
    std::vector<Hit> hits_;
    Hit drag_;
    double baseY_ = 0, baseStart_ = 0;
};

} // namespace sixteen04ui
