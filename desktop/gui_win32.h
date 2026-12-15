// gui_win32.h - hosts the MPC-skin editor (skin/tui.h) in a Win32 child HWND for CLAP / VST3 on Windows.
// Runs on the host GUI thread (never a background thread, avoiding Win32 cross-thread HWND deadlocks),
// driven by WM_TIMER (~60 fps) with a zero-flicker 32-bit top-down DIBSection + Cairo RGB24 surface.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include "skin/tui.h"

namespace s04tui {

class Win32Window
{
public:
    explicit Win32Window(EditorHost h) : ui_(std::move(h)) {}
    ~Win32Window() { close(); }
    static constexpr int W = Ui::W, H = Ui::H;

    bool open(void* parent)
    {
        close();
        parent_ = static_cast<HWND>(parent);
        if (!parent_ || !IsWindow(parent_)) return false;
        HINSTANCE hinst = moduleHandle();
        ensureClass(hinst);
        RECT rc{};
        if (GetClientRect(parent_, &rc) && (rc.right - rc.left) >= 320 && (rc.bottom - rc.top) >= 200)
        {
            w_ = rc.right - rc.left;
            h_ = rc.bottom - rc.top;
        }
        hwnd_ = CreateWindowExW(0, kClassName, L"Sixteen04",
            WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | (visible_ ? WS_VISIBLE : 0),
            0, 0, w_, h_, parent_, nullptr, hinst, this);
        if (!hwnd_) return false;
        allocBackbuffer(w_, h_);
        dirty_ = true;
        shown_ = 0;
        redrawNow();
        timer_ = SetTimer(hwnd_, 1, 16, nullptr);
        return true;
    }

    void close()
    {
        if (hwnd_)
        {
            if (IsWindow(hwnd_))
            {
                if (timer_) { KillTimer(hwnd_, timer_); timer_ = 0; }
                SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
                DestroyWindow(hwnd_);
            }
            hwnd_ = nullptr;
        }
        timer_ = 0;
        freeBackbuffer();
        down_ = false;
        tracking_ = false;
    }

    void setVisible(bool v)
    {
        visible_ = v;
        if (hwnd_ && IsWindow(hwnd_))
        {
            ShowWindow(hwnd_, v ? SW_SHOW : SW_HIDE);
            if (v) { dirty_ = true; InvalidateRect(hwnd_, nullptr, FALSE); }
        }
    }

    void setSize(int w, int h)
    {
        w_ = std::max(320, w);
        h_ = std::max(200, h);
        sized_ = true;
        if (hwnd_ && IsWindow(hwnd_))
        {
            SetWindowPos(hwnd_, nullptr, 0, 0, w_, h_, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
            allocBackbuffer(w_, h_);
            dirty_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

    void setScale(double sc)
    {
        if (sc <= 0.1 || sc > 4.0) return;
        scale_ = sc;
        if (!sized_)
        {
            w_ = (int)std::lround(Ui::W * scale_);
            h_ = (int)std::lround(Ui::H * scale_);
        }
    }

    double scale() const { return scale_; }
    int width() const { return w_; }
    int height() const { return h_; }
    Ui& ui() { return ui_; }

private:
    static constexpr const wchar_t* kClassName = L"Sixteen04EditorWin32";

    static HINSTANCE moduleHandle()
    {
        HMODULE mod = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&Win32Window::wndProc), &mod);
        return mod;
    }

    static void ensureClass(HINSTANCE hinst)
    {
        WNDCLASSEXW wc{};
        if (GetClassInfoExW(hinst, kClassName, &wc)) return;
        wc.cbSize = sizeof(wc);
        wc.style = CS_OWNDC | CS_DBLCLKS;
        wc.lpfnWndProc = &Win32Window::wndProc;
        wc.hInstance = hinst;
        wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);
    }

    void allocBackbuffer(int w, int h)
    {
        if (w <= 0 || h <= 0) return;
        if (w == cw_ && h == ch_ && surf_ && memDc_) return;
        freeBackbuffer();
        HDC screen = GetDC(hwnd_);
        memDc_ = CreateCompatibleDC(screen);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;   // top-down matches Cairo's row order
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        dib_ = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, &bits_, nullptr, 0);
        if (screen) ReleaseDC(hwnd_, screen);
        if (!dib_ || !bits_) { freeBackbuffer(); return; }
        oldBmp_ = SelectObject(memDc_, dib_);
        surf_ = cairo_image_surface_create_for_data(static_cast<unsigned char*>(bits_), CAIRO_FORMAT_RGB24, w, h, w * 4);
        cw_ = w;
        ch_ = h;
    }

    void freeBackbuffer()
    {
        if (surf_) { cairo_surface_destroy(surf_); surf_ = nullptr; }
        if (memDc_ && oldBmp_) { SelectObject(memDc_, oldBmp_); oldBmp_ = nullptr; }
        if (dib_) { DeleteObject(dib_); dib_ = nullptr; }
        if (memDc_) { DeleteDC(memDc_); memDc_ = nullptr; }
        bits_ = nullptr;
        cw_ = ch_ = 0;
    }

    double sx(int x) const { return cw_ > 0 ? (double)x * Ui::W / (double)cw_ : 0.0; }
    double sy(int y) const { return ch_ > 0 ? (double)y * Ui::H / (double)ch_ : 0.0; }

    void redrawNow()
    {
        if (!surf_ || cw_ <= 0 || ch_ <= 0) return;
        cairo_t* cr = cairo_create(surf_);
        cairo_scale(cr, (double)cw_ / (double)Ui::W, (double)ch_ / (double)Ui::H);
        ui_.draw(cr);
        cairo_destroy(cr);
        cairo_surface_flush(surf_);
        shown_ = ui_.stateHash();
        dirty_ = false;
        lastPaint_ = std::chrono::steady_clock::now();
    }

    LRESULT handleMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
            case WM_ERASEBKGND:
                return 1;
            case WM_SIZE:
            {
                const int nw = LOWORD(lp), nh = HIWORD(lp);
                if (nw > 0 && nh > 0)
                {
                    w_ = nw; h_ = nh;
                    allocBackbuffer(nw, nh);
                    dirty_ = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_PAINT:
            {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hwnd, &ps);
                if (dirty_) redrawNow();
                if (memDc_ && cw_ > 0 && ch_ > 0) BitBlt(dc, 0, 0, cw_, ch_, memDc_, 0, 0, SRCCOPY);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_TIMER:
            {
                if (!visible_) return 0;
                const uint64_t hsh = ui_.stateHash();
                if (hsh != shown_) dirty_ = true;
                const auto now = std::chrono::steady_clock::now();
                if (dirty_ && now - lastPaint_ >= std::chrono::milliseconds(15))
                {
                    redrawNow();
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONDBLCLK:
            {
                const bool right = (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK);
                const bool shift = (wp & MK_SHIFT) != 0;
                SetFocus(hwnd);
                SetCapture(hwnd);
                ui_.mouseDown(sx(GET_X_LPARAM(lp)), sy(GET_Y_LPARAM(lp)), right ? 3 : 1, shift);
                down_ = true;
                dirty_ = true;
                redrawNow();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_MOUSEMOVE:
            {
                if (!tracking_)
                {
                    TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
                    TrackMouseEvent(&tme);
                    tracking_ = true;
                }
                if (down_)
                {
                    ui_.mouseDrag(sx(GET_X_LPARAM(lp)), sy(GET_Y_LPARAM(lp)));
                    dirty_ = true;
                    // Coalesce high-Hz mouse drags to ~60 fps so GUI thread never backs up behind WM_MOUSEMOVE
                    if (std::chrono::steady_clock::now() - lastPaint_ >= std::chrono::milliseconds(16))
                    {
                        redrawNow();
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
                return 0;
            }
            case WM_MOUSELEAVE:
                tracking_ = false;
                return 0;
            case WM_LBUTTONUP:
            case WM_RBUTTONUP:
                if (down_)
                {
                    down_ = false;
                    if (GetCapture() == hwnd) ReleaseCapture();
                    ui_.mouseUp();
                    dirty_ = true;
                    redrawNow();
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_CAPTURECHANGED:
                if (down_) { down_ = false; ui_.mouseUp(); dirty_ = true; }
                return 0;
            case WM_MOUSEWHEEL:
            {
                POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                ScreenToClient(hwnd, &pt);
                const int dir = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1;
                const bool shift = (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) != 0;
                ui_.wheel(sx(pt.x), sy(pt.y), dir, shift);
                dirty_ = true;
                redrawNow();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_KEYDOWN:
                if (wp >= VK_F1 && wp <= VK_F6)
                {
                    ui_.key((int)(wp - VK_F1) + 1, false);
                    dirty_ = true; redrawNow(); InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (wp == VK_ESCAPE)
                {
                    ui_.key(0, true);
                    dirty_ = true; redrawNow(); InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                break;
            case WM_NCDESTROY:
                if (timer_) { KillTimer(hwnd, timer_); timer_ = 0; }
                hwnd_ = nullptr;
                break;
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        Win32Window* self = nullptr;
        if (msg == WM_NCCREATE)
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<Win32Window*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        else
        {
            self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        return self ? self->handleMsg(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
    }

    Ui ui_;
    HWND parent_ = nullptr, hwnd_ = nullptr;
    UINT_PTR timer_ = 0;
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    void* bits_ = nullptr;
    cairo_surface_t* surf_ = nullptr;
    int w_ = Ui::W, h_ = Ui::H, cw_ = 0, ch_ = 0;
    double scale_ = 1.0;
    bool visible_ = true, down_ = false, tracking_ = false, dirty_ = true, sized_ = false;
    uint64_t shown_ = 0;
    std::chrono::steady_clock::time_point lastPaint_{};
};

} // namespace s04tui
