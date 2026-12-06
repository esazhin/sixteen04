// gui_x11.h - hosts the cairo Editor (editor.h) in an X11 child window for CLAP's gui extension (Linux).
// The window runs on its own thread with its own X connection (redraw ~30 fps, so playheads move); nothing else
// touches that Display. Edits go to the engine's atomic parameters directly (as the MPC skin does) and through
// EditorHost's callbacks, which the CLAP wrapper turns into host parameter events.
#pragma once
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <cairo/cairo-xlib.h>
#include <atomic>
#include <chrono>
#include <thread>
#include "editor.h"

namespace sixteen04ui {

class X11Window
{
public:
    explicit X11Window(EditorHost h) : editor_(std::move(h)) {}
    ~X11Window() { close(); }
    static constexpr int W = Editor::W, H = Editor::H;

    // parent = the host's X11 window id; returns false if no X display is available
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
    void close()
    {
        running_ = false;
        if (thread_.joinable()) thread_.join();
    }
    void setVisible(bool v) { visible_ = v; }

private:
    void loop()
    {
        Display* d = XOpenDisplay(nullptr);
        if (!d) { ok_ = 0; return; }
        const int scr = DefaultScreen(d);
        XSetWindowAttributes a{}; a.background_pixel = BlackPixel(d, scr); a.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | StructureNotifyMask;
        Window w = XCreateWindow(d, (Window)parent_, 0, 0, W, H, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &a);
        if (!w) { XCloseDisplay(d); ok_ = 0; return; }
        XMapWindow(d, w); XFlush(d);
        cairo_surface_t* surf = cairo_xlib_surface_create(d, w, DefaultVisual(d, scr), W, H);
        ok_ = 1;
        bool mapped = true, down = false;
        auto last = std::chrono::steady_clock::now() - std::chrono::seconds(1);
        while (running_)
        {
            bool dirty = false;
            while (XPending(d))
            {
                XEvent e; XNextEvent(d, &e);
                switch (e.type)
                {
                    case Expose: dirty = true; break;
                    case ButtonPress:
                        if (e.xbutton.button == 4 || e.xbutton.button == 5) editor_.wheel(e.xbutton.x, e.xbutton.y, e.xbutton.button == 4 ? 1 : -1);
                        else if (e.xbutton.button == 1 || e.xbutton.button == 3) { editor_.mouseDown(e.xbutton.x, e.xbutton.y, e.xbutton.button == 3); down = true; }
                        dirty = true; break;
                    case MotionNotify: if (down) { editor_.mouseDrag(e.xmotion.x, e.xmotion.y); dirty = true; } break;
                    case ButtonRelease: if (e.xbutton.button == 1 || e.xbutton.button == 3) { editor_.mouseUp(); down = false; } dirty = true; break;
                    default: break;
                }
            }
            if (visible_ != mapped) { mapped = visible_; if (mapped) XMapWindow(d, w); else XUnmapWindow(d, w); }
            const auto now = std::chrono::steady_clock::now();
            if (mapped && (dirty || now - last > std::chrono::milliseconds(33)))
            {
                last = now;
                cairo_t* cr = cairo_create(surf);
                cairo_push_group(cr); editor_.draw(cr); cairo_pop_group_to_source(cr); cairo_paint(cr);
                cairo_destroy(cr); cairo_surface_flush(surf); XFlush(d);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
        cairo_surface_destroy(surf);
        XDestroyWindow(d, w); XCloseDisplay(d);
    }

    Editor editor_;
    unsigned long parent_ = 0;
    std::thread thread_;
    std::atomic<bool> running_{ false }, visible_{ true };
    std::atomic<int> ok_{ -1 };
};

} // namespace sixteen04ui
