// gui_test.cpp - opens Sixteen04.clap's editor through the CLAP gui extension in a real X11 window, plays the
// transport for a few seconds, clicks a cell, and saves a screenshot of the window: gui_test plugin.clap preset out.png
#include <clap/clap.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <cairo/cairo.h>
#include <dlfcn.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
static std::atomic<bool> g_cb{ false }, g_flush{ false };
static int g_outParams = 0;
static const void* hostExt(const clap_host_t*, const char* id)
{
    static const clap_host_params_t params = { [](const clap_host_t*, clap_param_rescan_flags) {}, [](const clap_host_t*, clap_id, clap_param_clear_flags) {},
                                               [](const clap_host_t*) { g_flush = true; } };
    return !std::strcmp(id, CLAP_EXT_PARAMS) ? &params : nullptr;
}
static clap_host_t g_host = { CLAP_VERSION_INIT, nullptr, "gui_test", "sixteen04", "", "0.1", hostExt,
                              [](const clap_host_t*) {}, [](const clap_host_t*) {}, [](const clap_host_t*) { g_cb = true; } };
static uint32_t evN(const clap_input_events_t*) { return 0; }
static const clap_event_header_t* evG(const clap_input_events_t*, uint32_t) { return nullptr; }
static bool outPush(const clap_output_events_t*, const clap_event_header_t* h) { if (h->type == CLAP_EVENT_PARAM_VALUE) ++g_outParams; return true; }
int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    void* lib = dlopen(argv[1], RTLD_NOW); if (!lib) { std::puts(dlerror()); return 1; }
    auto* entry = (const clap_plugin_entry_t*)dlsym(lib, "clap_entry"); entry->init(argv[1]);
    auto* fac = (const clap_plugin_factory_t*)entry->get_factory(CLAP_PLUGIN_FACTORY_ID);
    const clap_plugin_t* p = fac->create_plugin(fac, &g_host, fac->get_plugin_descriptor(fac, 0)->id); p->init(p);
    auto* params = (const clap_plugin_params_t*)p->get_extension(p, CLAP_EXT_PARAMS);
    auto* gui = (const clap_plugin_gui_t*)p->get_extension(p, CLAP_EXT_GUI);
    if (!gui) { std::puts("no gui extension"); return 1; }
    // preset by name through the PRESET parameter (last id)
    const uint32_t np = params->count(p); clap_param_info_t inf; params->get_info(p, np - 1, &inf);
    double pv; params->text_to_value(p, inf.id, argv[2], &pv);
    struct { clap_event_param_value_t e; } ev{}; ev.e.header.size = sizeof ev.e; ev.e.header.type = CLAP_EVENT_PARAM_VALUE; ev.e.param_id = inf.id; ev.e.value = pv;
    struct L { const clap_event_header_t* h; } one{ &ev.e.header };
    clap_input_events_t in1 = { &one, [](const clap_input_events_t*) -> uint32_t { return 1; }, [](const clap_input_events_t* l, uint32_t) { return ((L*)l->ctx)->h; } };
    clap_output_events_t out = { nullptr, outPush };
    params->flush(p, &in1, &out); if (g_cb.exchange(false)) p->on_main_thread(p);
    const char* api; bool fl; gui->get_preferred_api(p, &api, &fl);
    uint32_t w, h; if (!gui->create(p, api, false) || !gui->get_size(p, &w, &h)) { std::puts("gui create failed"); return 1; }
    Display* d = XOpenDisplay(nullptr); if (!d) { std::puts("no X display"); return 1; }
    Window top = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, w, h, 0, 0, 0);
    XStoreName(d, top, "Sixteen04 gui_test"); XMapWindow(d, top); XSync(d, False);
    clap_window_t win{}; win.api = CLAP_WINDOW_API_X11; win.x11 = top;
    if (!gui->set_parent(p, &win)) { std::puts("set_parent failed"); return 1; }
    gui->show(p);
    std::printf("editor %ux%u open\n", w, h);
    // play for 3 s in real time (so the playheads move); click the PLAY cell of step 2 after 1 s
    const int block = 512; const double sr = 48000;
    p->activate(p, sr, 1, block); p->start_processing(p);
    std::vector<float> buf(24 * block); std::vector<float*> ptr(24); for (int i = 0; i < 24; ++i) ptr[i] = &buf[(size_t)i * block];
    std::vector<clap_audio_buffer_t> ob(12); for (int k = 0; k < 12; ++k) { ob[k] = {}; ob[k].data32 = &ptr[2 * k]; ob[k].channel_count = 2; }
    clap_input_events_t in0 = { nullptr, evN, evG };
    const auto t0 = std::chrono::steady_clock::now(); bool clicked = false;
    for (long bl = 0; ; ++bl)
    {
        const double secs = bl * block / sr; if (secs > 3.0) break;
        clap_event_transport_t t{}; t.header.size = sizeof t; t.header.type = CLAP_EVENT_TRANSPORT;
        t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_IS_PLAYING; t.tempo = 126;
        t.song_pos_beats = (clap_beattime)std::llround(secs * 126 / 60 * CLAP_BEATTIME_FACTOR);
        clap_process_t pr{}; pr.frames_count = block; pr.transport = &t; pr.audio_outputs = ob.data(); pr.audio_outputs_count = 12; pr.in_events = &in0; pr.out_events = &out;
        p->process(p, &pr);
        if (!clicked && secs > 1.0)
        {   // a real click, through the X server: the PLAY cell under step 2 (x ~232, y ~187)
            Window child; int cx, cy; unsigned int nc; Window* kids; Window r, par;
            XQueryTree(d, top, &r, &par, &kids, &nc); child = nc ? kids[0] : top; if (kids) XFree(kids);
            XEvent e{}; e.xbutton.type = ButtonPress; e.xbutton.display = d; e.xbutton.window = child; e.xbutton.x = 232; e.xbutton.y = 187; e.xbutton.button = 1;
            XSendEvent(d, child, True, ButtonPressMask, &e); e.xbutton.type = ButtonRelease; XSendEvent(d, child, True, ButtonReleaseMask, &e); XFlush(d);
            clicked = true; (void)cx; (void)cy;
        }
        if (g_cb.exchange(false)) p->on_main_thread(p);
        std::this_thread::sleep_until(t0 + std::chrono::microseconds((long)((bl + 1) * block / sr * 1e6)));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    XImage* img = XGetImage(d, top, 0, 0, w, h, AllPlanes, ZPixmap);
    if (img)
    {
        cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)w, (int)h);
        unsigned char* data = cairo_image_surface_get_data(s); const int stride = cairo_image_surface_get_stride(s);
        for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) *(uint32_t*)(data + y * stride + x * 4) = (uint32_t)XGetPixel(img, (int)x, (int)y);
        cairo_surface_mark_dirty(s); cairo_surface_write_to_png(s, argv[3]); cairo_surface_destroy(s); XDestroyImage(img);
    }
    std::printf("host got %d parameter events from the editor; flush requested: %s\n", g_outParams, g_flush.load() ? "yes" : "no");
    gui->hide(p); gui->destroy(p);
    p->stop_processing(p); p->deactivate(p); p->destroy(p);
    XDestroyWindow(d, top); XCloseDisplay(d); entry->deinit();
    std::printf("closed cleanly, screenshot %s\n", argv[3]);
}
