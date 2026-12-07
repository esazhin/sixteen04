// skin_png.cpp - renders the desktop editor (the MPC skin interpreter) to PNGs without a window or host:
//   skin_png <preset> <out-prefix> [script...]   script items: t<fn> (function key), c<x>,<y> (click), d<x>,<y> (drag to),
//   u (mouse up), r<x>,<y> (right click), w<x>,<y>,<dir> (wheel), p (render), s<ms> (wait: the worker updates jacks / labels)
#define SIXTEEN04_DESKTOP 1
#include "Sixteen04.cpp"
#include "skin/tui.h"
#include <thread>
int main(int argc, char** argv)
{
    Sixteen04 eng; eng.prepare(48000.0, 256);
    int prog = 0; const std::string want = argc > 1 ? argv[1] : "Init";
    for (int i = 0; i < eng.numPrograms(); ++i) if (want == eng.programName(i)) prog = i;
    eng.setProgram(prog);
    s04tui::EditorHost h; h.eng = &eng;
    h.setNorm = [&](int id, float v) { eng.setNormalised(id, v); };
    h.setProgram = [&](int p) { prog = p; eng.setProgram(p); }; h.program = [&] { return prog; };
    s04tui::Ui ui(h);
    if (!ui.ok()) { std::puts("skin did not load"); return 1; }
    const std::string pre = argc > 2 ? argv[2] : "skin";
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ui.W, ui.H);
    int shot = 0;
    auto render = [&] {
        cairo_t* cr = cairo_create(s);
        const auto t0 = std::chrono::steady_clock::now(); ui.draw(cr);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        cairo_destroy(cr);
        const std::string f = pre + "_" + std::to_string(shot++) + ".png"; cairo_surface_write_to_png(s, f.c_str());
        std::printf("%s (tab %d, drawn in %.1f ms)\n", f.c_str(), ui.tab(), ms);
    };
    for (int a = 3; a < argc; ++a)
    {
        const std::string c = argv[a]; double x = 0, y = 0; int d = 0;
        if (c.size() > 1) std::sscanf(c.c_str() + 1, "%lf,%lf,%d", &x, &y, &d);
        switch (c[0])
        {
            case 't': ui.key((int)x, false); break;
            case 'c': ui.mouseDown(x, y, 1, false); break;
            case 'r': ui.mouseDown(x, y, 3, false); break;
            case 'd': ui.mouseDrag(x, y); break;
            case 'u': ui.mouseUp(); break;
            case 'w': ui.wheel(x, y, d, false); break;
            case 'p': render(); break;
            case 's': std::this_thread::sleep_for(std::chrono::milliseconds((int)x)); break;   // s<ms>: let the engine's worker catch up
            case 'v': std::printf("param %d = %.3f (%s)\n", (int)x, eng.get((int)x), eng.displayText((int)x).c_str()); break;   // v<id>: print a value
            default: break;
        }
    }
    if (argc <= 3) render();
    cairo_surface_destroy(s);
}
