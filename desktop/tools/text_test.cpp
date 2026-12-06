// text_test.cpp - the label fitter must always finish: long texts (ASCII and multi-byte) into ever narrower boxes.
// (A loop that re-trimmed only its own ellipsis once hung the editor thread for good.)
#define SIXTEEN04_DESKTOP 1
#include "Sixteen04.cpp"
#define private public
#include "skin/tui.h"
#undef private
int main()
{
    Sixteen04 eng; eng.prepare(48000.0, 256);
    s04tui::EditorHost h; h.eng = &eng; h.setNorm = [](int, float) {}; h.setProgram = [](int) {}; h.program = [] { return 0; };
    s04tui::Ui ui(h);
    if (!ui.ok()) { std::puts("skin did not load"); return 1; }
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 50);
    cairo_t* cr = cairo_create(s);
    const char* texts[] = { "MOUNTAIN KING ANALOG LONG NAME", "Ünïcödé–ŁÖNG—ŃÄMÈ ★★★★", "AB", "x", "\xe2\x80\xa6\xe2\x80\xa6\xe2\x80\xa6" };
    int n = 0;
    for (const char* t : texts)
        for (double w = 300; w >= 0; w -= 0.5)
            for (double size : { 10.0, 20.0, 40.0 }) { ui.text(cr, t, 0, 0, w, 40, size, 0xffffffff, "Regular", 0, 0); ++n; }
    cairo_destroy(cr); cairo_surface_destroy(s);
    std::printf("text_test OK (%d fits)\n", n);
    return 0;
}
