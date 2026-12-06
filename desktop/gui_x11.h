// gui_x11.h - hosts the MPC-skin editor (skin/tui.h) in an X11 child window for CLAP's gui extension (Linux).
// The window runs on its own thread with its own X connection (redraw ~30 fps, so playheads and caps move);
// nothing else touches that Display. The MPC screen is 1280 x 800; the window can be any size with that aspect
// (the drawing is scaled). Edits go to the engine through EditorHost (the CLAP wrapper reports them to the host).
#pragma once
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <cairo/cairo-xlib.h>
#include <atomic>
#include <chrono>
#include <thread>
#include "skin/tui.h"

namespace s04tui {

class X11Window
{
public:
    explicit X11Window(EditorHost h) : ui_(std::move(h)) {}
    ~X11Window() { close(); }
    static constexpr int W = Ui::W, H = Ui::H;

    bool open(unsigned long parent)
    {
        close();
        parent_ = parent;
        running_ = true; ok_ = -1;
        thread_ = std::thread([this] { loop(); });
        while (ok_.load() < 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (!ok_.load()) { close(); return false; }
        return true;
    }
    void close() { running_ = false; if (thread_.joinable()) thread_.join(); }
    void setVisible(bool v) { visible_ = v; }
    void setSize(int w, int h) { w_ = w; h_ = h; }
    int width() const { return w_; }
    int height() const { return h_; }

private:
    void loop()
    {
        Display* d = XOpenDisplay(nullptr);
        if (!d) { ok_ = 0; return; }
        const int scr = DefaultScreen(d);
        XSetWindowAttributes a{}; a.background_pixel = BlackPixel(d, scr);
        a.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | StructureNotifyMask | KeyPressMask | EnterWindowMask;
        int cw = w_, ch = h_;
        Window w = XCreateWindow(d, (Window)parent_, 0, 0, (unsigned)cw, (unsigned)ch, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &a);
        if (!w) { XCloseDisplay(d); ok_ = 0; return; }
        XMapWindow(d, w); XFlush(d);
        cairo_surface_t* surf = cairo_xlib_surface_create(d, w, DefaultVisual(d, scr), cw, ch);
        ok_ = 1;
        bool mapped = true, down = false, dirty = true;
        auto last = std::chrono::steady_clock::now() - std::chrono::seconds(1);
        auto sx = [&](double x) { return x * W / (double)cw; };
        auto sy = [&](double y) { return y * H / (double)ch; };
        while (running_)
        {
            if (w_ != cw || h_ != ch)
            {
                cw = w_; ch = h_;
                XResizeWindow(d, w, (unsigned)cw, (unsigned)ch);
                cairo_xlib_surface_set_size(surf, cw, ch);
                dirty = true;
            }
            while (XPending(d))
            {
                XEvent e; XNextEvent(d, &e);
                switch (e.type)
                {
                    case Expose: dirty = true; break;
                    case ButtonPress:
                    {
                        const bool shift = (e.xbutton.state & ShiftMask) != 0;
                        if (e.xbutton.button == 4 || e.xbutton.button == 5) ui_.wheel(sx(e.xbutton.x), sy(e.xbutton.y), e.xbutton.button == 4 ? 1 : -1, shift);
                        else if (e.xbutton.button == 1 || e.xbutton.button == 3)
                        { XSetInputFocus(d, w, RevertToParent, CurrentTime); ui_.mouseDown(sx(e.xbutton.x), sy(e.xbutton.y), (int)e.xbutton.button, shift); down = true; }
                        dirty = true; break;
                    }
                    case MotionNotify:
                        if (down) { while (XCheckTypedWindowEvent(d, w, MotionNotify, &e)) {} ui_.mouseDrag(sx(e.xmotion.x), sy(e.xmotion.y)); dirty = true; }
                        break;
                    case ButtonRelease: if (e.xbutton.button == 1 || e.xbutton.button == 3) { ui_.mouseUp(); down = false; } dirty = true; break;
                    case KeyPress:
                    {
                        const KeySym k = XLookupKeysym(&e.xkey, 0);
                        if (k >= XK_F1 && k <= XK_F6) ui_.key((int)(k - XK_F1) + 1, false);
                        else if (k == XK_Escape) ui_.key(0, true);
                        dirty = true; break;
                    }
                    default: break;
                }
            }
            if (visible_ != mapped) { mapped = visible_; if (mapped) XMapWindow(d, w); else XUnmapWindow(d, w); }
            const auto now = std::chrono::steady_clock::now();
            const uint64_t hash = ui_.stateHash();                 // repaint only when something shown changed
            if (hash != shown_) dirty = true;
            if (mapped && dirty && now - last > std::chrono::milliseconds(15))
            {
                last = now; shown_ = hash; dirty = false;
                cairo_t* cr = cairo_create(surf);
                cairo_push_group(cr);
                cairo_scale(cr, cw / (double)W, ch / (double)H);
                ui_.draw(cr);
                cairo_pop_group_to_source(cr); cairo_paint(cr);
                cairo_destroy(cr); cairo_surface_flush(surf); XFlush(d);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
        cairo_surface_destroy(surf);
        XDestroyWindow(d, w); XCloseDisplay(d);
    }

    Ui ui_;
    unsigned long parent_ = 0;
    std::thread thread_;
    std::atomic<bool> running_{ false }, visible_{ true };
    std::atomic<int> ok_{ -1 }, w_{ W }, h_{ H };
    uint64_t shown_ = 0;
};

} // namespace s04tui
