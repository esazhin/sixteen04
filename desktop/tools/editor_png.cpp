// editor_png.cpp - renders the desktop editor to a PNG (no window, no host): editor_png <preset index> <out.png> [ms of playing]
#define SIXTEEN04_DESKTOP 1
#include "Sixteen04.cpp"
#include "editor.h"
int main(int argc, char** argv)
{
    Sixteen04 eng; eng.prepare(44100.0, 256);
    const int prog = argc > 1 ? std::atoi(argv[1]) : 0; eng.setProgram(prog);
    sixteen04ui::EditorHost h; h.eng = &eng; int cur = prog;
    h.set = [&](int id, double v) { const mpc::Param& q = eng.param(id); if (q.kind == mpc::Param::Kind::Float) eng.setNormalised(id, (float)v); else eng.set(id, (float)v); };
    h.setProgram = [&](int p) { cur = p; eng.setProgram(p); }; h.program = [&] { return cur; };
    sixteen04ui::Editor ed(h);
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ed.W, ed.H);
    cairo_t* cr = cairo_create(s); ed.draw(cr);
    // exercise input: drag a fader, click a cell, wheel - then draw again (no crash, values move)
    ed.mouseDown(200, 100, false); ed.mouseDrag(200, 80); ed.mouseUp(); ed.wheel(300, 175, 1); ed.draw(cr);
    cairo_surface_write_to_png(s, argc > 2 ? argv[2] : "editor.png");
    cairo_destroy(cr); cairo_surface_destroy(s);
    std::printf("rendered %s\n", argc > 2 ? argv[2] : "editor.png");
}
