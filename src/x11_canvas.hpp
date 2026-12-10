// Dev-only X11 canvas: runs the real UI on a desktop/VNC X display instead of
// /dev/fb0. It is NOT part of the target build (make USE_ALSA=1); only
// `make preview` defines DEV_X11, so the instrument binary stays framebuffer +
// ALSA as before.
//
// No X11 development headers are needed: the handful of Xlib entry points and
// structs used here are declared with their stable ABI layout, and the build
// links the runtime library directly (-l:libX11.so.6).
#pragma once

#include "ui.hpp"
#include "input.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

extern "C" {
typedef struct _XDisplay Display;
typedef unsigned long XID;
typedef XID Window;
typedef XID Drawable;
typedef XID Atom;
typedef XID KeySym;
typedef struct _XGC* GC;
typedef struct _XVisual Visual;
typedef int Bool;

typedef struct {
    int type;
    unsigned long serial;
    Bool send_event;
    Display* display;
    Window window;
    Window root;
    Window subwindow;
    unsigned long time;
    int x, y;
    int x_root, y_root;
    unsigned int state;
    unsigned int keycode;
    Bool same_screen;
} XKeyEvent;

typedef struct {
    int type;
    unsigned long serial;
    Bool send_event;
    Display* display;
    Window window;
    Atom message_type;
    int format;
    union {
        char b[20];
        short s[10];
        long l[5];
    } data;
} XClientMessageEvent;

typedef union {
    int type;
    XKeyEvent xkey;
    XClientMessageEvent xclient;
    long pad[24];
} XEvent;

// XImage layout is part of the Xlib ABI. Only the pixel fields matter to us.
typedef struct _XImage {
    int width, height;
    int xoffset;
    int format;
    char* data;
    int byte_order;
    int bitmap_unit;
    int bitmap_bit_order;
    int bitmap_pad;
    int depth;
    int bytes_per_line;
    int bits_per_pixel;
    unsigned long red_mask, green_mask, blue_mask;
    void* obdata;
    struct {
        void* create_image;
        void* destroy_image;
        void* get_pixel;
        void* put_pixel;
        void* sub_image;
        void* add_pixel;
    } f;
} XImage;

Display* XOpenDisplay(const char*);
int XCloseDisplay(Display*);
Window XDefaultRootWindow(Display*);
int XDefaultScreen(Display*);
int XDefaultDepth(Display*, int);
Visual* XDefaultVisual(Display*, int);
int XDisplayWidth(Display*, int);
int XDisplayHeight(Display*, int);
const char* XDisplayName(const char*);
Window XCreateSimpleWindow(Display*, Window, int, int, unsigned int, unsigned int,
                           unsigned int, unsigned long, unsigned long);
void XSelectInput(Display*, Window, long);
void XStoreName(Display*, Window, const char*);
void XMapWindow(Display*, Window);
void XSetInputFocus(Display*, Window, int, unsigned long);
void XFlush(Display*);
void XSync(Display*, int);
int XPending(Display*);
int XNextEvent(Display*, XEvent*);
Atom XInternAtom(Display*, const char*, int);
int XSetWMProtocols(Display*, Window, Atom*, int);
GC XCreateGC(Display*, Drawable, unsigned long, void*);
XImage* XCreateImage(Display*, Visual*, unsigned int, int, int, char*,
                     unsigned int, unsigned int, int, int);
int XPutImage(Display*, Drawable, GC, XImage*, int, int, int, int,
              unsigned int, unsigned int);
KeySym XLookupKeysym(XKeyEvent*, int);
int XkbSetDetectableAutoRepeat(Display*, int, int*);
int XAutoRepeatOff(Display*);
int XAutoRepeatOn(Display*);
}

namespace acid {

// X11 KeySym values we translate to Linux evdev codes, so the preview shares
// exactly the same controller path as the physical keypad (input.hpp).
inline int keysym_to_evdev(KeySym ks) {
    static constexpr int kp[10] = {
        KEY_KP0, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4,
        KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9
    };
    if (ks >= 0xffb0 && ks <= 0xffb9) return kp[ks - 0xffb0];
    switch (ks) {
    // NumLock-off numpad positions (the X server reports these when NumLock
    // is disabled), so the keypad works in either NumLock state.
    case 0xff9e: return KEY_KP0;      // KP_Insert
    case 0xff9c: return KEY_KP1;      // KP_End
    case 0xff99: return KEY_KP2;      // KP_Down
    case 0xff9b: return KEY_KP3;      // KP_Next
    case 0xff96: return KEY_KP4;      // KP_Left
    case 0xff9d: return KEY_KP5;      // KP_Begin
    case 0xff98: return KEY_KP6;      // KP_Right
    case 0xff95: return KEY_KP7;      // KP_Home
    case 0xff97: return KEY_KP8;      // KP_Up
    case 0xff9a: return KEY_KP9;      // KP_Prior
    case 0xff9f: return KEY_KPDOT;    // KP_Delete
    case 0xff8d: return KEY_KPENTER;
    case 0xffaa: return KEY_KPASTERISK;
    case 0xffab: return KEY_KPPLUS;
    case 0xffad: return KEY_KPMINUS;
    case 0xffae: return KEY_KPDOT;
    case 0xffaf: return KEY_KPSLASH;
    case 0xff7f: return KEY_NUMLOCK;
    case 0xff08: return KEY_BACKSPACE;
    case 0xff09: return KEY_TAB;
    case 0xff0d: return KEY_ENTER;
    case 0xff1b: return -1; // Escape: quit the preview
    case 0xff51: return KEY_LEFT;
    case 0xff52: return KEY_UP;
    case 0xff53: return KEY_RIGHT;
    case 0xff54: return KEY_DOWN;
    case 0xffe3: case 0xffe4: return KEY_LEFTCTRL;
    case 0xffbe: return KEY_F1;
    case 0xffbf: return KEY_F2;
    case 0xffc0: return KEY_F3;
    case 0xffc1: return KEY_F4;
    case 0x20: return KEY_SPACE;
    case '=': return KEY_EQUAL;
    case '-': return KEY_MINUS;
    case '[': case '{': return KEY_LEFTBRACE;
    case ']': case '}': return KEY_RIGHTBRACE;
    case '/': case '?': return KEY_KPSLASH;
    case '*': return KEY_KPASTERISK;
    default: break;
    }
    if (ks >= 'a' && ks <= 'z') return KEY_A + static_cast<int>(ks - 'a');
    if (ks >= 'A' && ks <= 'Z') return KEY_A + static_cast<int>(ks - 'A');
    if (ks >= '0' && ks <= '9')
        return ks == '0' ? KEY_0 : KEY_1 + static_cast<int>(ks - '1');
    return 0;
}

class X11Canvas : public Canvas {
public:
    X11Canvas() { w = 800; h = 480; }

    bool open(const char* title = "atom-acid preview") {
        dpy_ = XOpenDisplay(nullptr);
        if (!dpy_) {
            std::fprintf(stderr, "atom-acid preview: cannot open X display '%s'\n",
                         XDisplayName(nullptr));
            return false;
        }
        screen_ = XDefaultScreen(dpy_);
        if (const char* e = std::getenv("ATOM_X11_SCALE")) {
            scale_ = std::clamp(std::atoi(e), 1, 4);
        }
        win_w_ = w * scale_;
        win_h_ = h * scale_;
        const int sw = XDisplayWidth(dpy_, screen_);
        const int sh = XDisplayHeight(dpy_, screen_);
        const int wx = std::max(0, (sw - win_w_) / 2);
        const int wy = std::max(0, (sh - win_h_) / 2);
        win_ = XCreateSimpleWindow(dpy_, XDefaultRootWindow(dpy_), wx, wy,
                                   static_cast<unsigned>(win_w_),
                                   static_cast<unsigned>(win_h_), 0, 0, 0);
        XStoreName(dpy_, win_, title);
        // KeyPress/KeyRelease, Exposure, StructureNotify.
        XSelectInput(dpy_, win_, (1L << 0) | (1L << 1) | (1L << 15) | (1L << 17));
        wm_delete_ = XInternAtom(dpy_, "WM_DELETE_WINDOW", 0);
        XSetWMProtocols(dpy_, win_, &wm_delete_, 1);
        XMapWindow(dpy_, win_);
        // Wait for the server to actually map the window: setting input focus
        // on an unmapped window is a BadMatch, and Xlib's default handler
        // exits the process. MapNotify is queued before this returns.
        for (;;) {
            XEvent ev;
            XNextEvent(dpy_, &ev);
            if (ev.type == 19 /* MapNotify */) break;
        }
        XSetInputFocus(dpy_, win_, 2 /* RevertToParent */, 0 /* CurrentTime */);
        int xkb_ok = 0;
        XkbSetDetectableAutoRepeat(dpy_, 1, &xkb_ok);
        if (!xkb_ok) {
            // No detectable autorepeat: turn the server's repeat off and let
            // the hold timer below produce value 2, like a real keypad.
            XAutoRepeatOff(dpy_);
            repeat_disabled_ = true;
        }
        XSync(dpy_, 0);

        visual_ = XDefaultVisual(dpy_, screen_);
        depth_ = XDefaultDepth(dpy_, screen_);
        img_data_ = static_cast<char*>(std::calloc(
            static_cast<std::size_t>(win_w_) * static_cast<std::size_t>(win_h_), 4));
        if (!img_data_) return false;
        img_ = XCreateImage(dpy_, visual_, static_cast<unsigned>(depth_), 2 /* ZPixmap */,
                            0, img_data_, static_cast<unsigned>(win_w_),
                            static_cast<unsigned>(win_h_), 32, 0);
        if (!img_) return false;
        gc_ = XCreateGC(dpy_, win_, 0, nullptr);
        pixels_.assign(static_cast<std::size_t>(w) * h, 0xff000000u);
        dirty_ = true;
        std::fprintf(stderr,
                     "atom-acid preview: window 0x%lx %dx%d on '%s' "
                     "(Esc/close quits, Tab/F1-F4 pages, keys as on the keypad)\n",
                     static_cast<unsigned long>(win_), win_w_, win_h_,
                     XDisplayName(nullptr));
        return true;
    }

    ~X11Canvas() override {
        // XCloseDisplay is enough; the process is exiting and the image data
        // is calloc'd (do not call XDestroyImage, whose real form is a macro).
        if (dpy_) {
            if (repeat_disabled_) XAutoRepeatOn(dpy_);
            XCloseDisplay(dpy_);
        }
    }

    void clear(int shade) override { rect(0, 0, w, h, shade); }

    void rect(int x, int y, int rw, int rh, int shade) override {
        const int x0 = std::max(0, x), y0 = std::max(0, y);
        const int x1 = std::min(w, x + rw), y1 = std::min(h, y + rh);
        if (x1 <= x0 || y1 <= y0) return;
        if (bit1 >= 0) {
            // 1-bit PlayLoop-style rendering (same as the other canvases).
            const Gb1Bit& pal = kBit1Palettes[std::clamp(bit1, 0,
                kBit1PaletteCount - 1)];
            const std::uint32_t bg = 0xff000000u | pal.bg;
            const std::uint32_t fg = 0xff000000u | pal.fg;
            const int dens = bit1_density(shade);
            auto dot = [&](int i, int j) {
                switch (dens) {
                case 1: return ((i ^ j) & 3) == 0;
                case 2: return ((i ^ j) & 1) != 0;
                case 3: return ((i ^ j) & 3) != 0;
                case 4: return true;
                default: return false;
                }
            };
            for (int j = y0; j < y1; ++j) {
                std::uint32_t* row =
                    &pixels_[static_cast<std::size_t>(j) * w + x0];
                for (int i = x0; i < x1; ++i)
                    row[i - x0] = dot(i, j) ? fg : bg;
            }
            dirty_ = true;
            return;
        }
        static const std::uint32_t palette[8] = {
            0x0B0805u, 0x191510u, 0x6E4E20u, 0xFFB000u, 0xFFE9C0u,
            0x33291Au, 0x9A7C3Au, 0x45371Fu
        };
        const std::uint32_t color = palette[shade & 7];
        for (int j = y0; j < y1; ++j)
            std::fill(pixels_.begin() + static_cast<std::size_t>(j) * w + x0,
                      pixels_.begin() + static_cast<std::size_t>(j) * w + x1, color);
        dirty_ = true;
    }

    void flush() override {
        if (!dirty_ || !dpy_ || !img_) return;
        dirty_ = false;
        std::uint32_t* dst = reinterpret_cast<std::uint32_t*>(img_data_);
        for (int dy = 0; dy < win_h_; ++dy) {
            const std::uint32_t* src =
                &pixels_[static_cast<std::size_t>(dy / scale_) * w];
            std::uint32_t* row = dst + static_cast<std::size_t>(dy) * win_w_;
            for (int dx = 0; dx < win_w_; ++dx)
                row[dx] = src[dx / scale_] & 0x00ffffffu; // X server wants BGRX
        }
        XPutImage(dpy_, win_, gc_, img_, 0, 0, 0, 0,
                  static_cast<unsigned>(win_w_), static_cast<unsigned>(win_h_));
        XFlush(dpy_);
    }

    // Drain X events and feed the exact same keypad handler as the hardware.
    // Returns false when the window was closed (quit is set as well).
    bool pump(KeypadTarget& t, std::atomic<bool>& quit) {
        if (!dpy_) return false;
        while (XPending(dpy_)) {
            XEvent ev;
            XNextEvent(dpy_, &ev);
            if (ev.type == 2 /* KeyPress */) {
                const KeySym ks = XLookupKeysym(&ev.xkey, 0);
                const int code = keysym_to_evdev(ks);
                if (code < 0) { quit.store(true); continue; } // Escape
                if (code == 0) continue;
                auto it = down_.find(ev.xkey.keycode);
                if (it != down_.end()) {
                    it->second.code = code; // server autorepeat: the hold
                    continue;               // timer below sends value 2
                }
                Held h;
                h.code = code;
                h.since = std::chrono::steady_clock::now();
                h.repeat = h.since;
                down_.emplace(ev.xkey.keycode, h);
                keypad_key(t, static_cast<std::uint16_t>(code), 1);
            } else if (ev.type == 3 /* KeyRelease */) {
                auto it = down_.find(ev.xkey.keycode);
                if (it != down_.end()) {
                    keypad_key(t, static_cast<std::uint16_t>(it->second.code), 0);
                    down_.erase(it);
                }
            } else if (ev.type == 33 /* ClientMessage */) {
                if (ev.xclient.message_type == wm_delete_) quit.store(true);
            } else if (ev.type == 17 /* DestroyNotify */) {
                quit.store(true);
            }
        }
        // Emit autorepeat ourselves (value 2) after a hold. This is what makes
        // `*` (roll), hold-0 (reverb) and +/- acceleration behave like evdev.
        const auto now = std::chrono::steady_clock::now();
        for (auto& kv : down_) {
            Held& h = kv.second;
            if (now - h.since < std::chrono::milliseconds(600)) continue;
            if (now - h.repeat < std::chrono::milliseconds(140)) continue;
            h.repeat = now;
            keypad_key(t, static_cast<std::uint16_t>(h.code), 2);
        }
        return !quit.load();
    }

private:
    struct Held {
        int code = 0;
        std::chrono::steady_clock::time_point since{};
        std::chrono::steady_clock::time_point repeat{};
    };
    Display* dpy_ = nullptr;
    Window win_ = 0;
    Atom wm_delete_ = 0;
    GC gc_ = nullptr;
    Visual* visual_ = nullptr;
    int screen_ = 0, depth_ = 24;
    int scale_ = 2;
    int win_w_ = 0, win_h_ = 0;
    char* img_data_ = nullptr;
    XImage* img_ = nullptr;
    std::vector<std::uint32_t> pixels_;
    std::map<unsigned int, Held> down_;
    bool repeat_disabled_ = false;
    bool dirty_ = true;
};

} // namespace acid
