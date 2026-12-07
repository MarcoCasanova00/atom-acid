// Minimal RFB 3.8 server: serves the instrument's own canvas over VNC.
// Raw encoding only, no X11, no desktop, no window manager. Enough to click
// around the real screen from any VNC client before installing on the Atom.
#pragma once

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "ui.hpp"

namespace acid {

class VncCanvas : public Canvas {
public:
    VncCanvas(int width, int height, std::atomic<int>* selected = nullptr,
              std::atomic<bool>* play = nullptr, std::atomic<int>* inc = nullptr,
              std::atomic<int>* dec = nullptr, std::atomic<int>* page = nullptr,
              std::atomic<int>* sel_pad = nullptr, std::atomic<int>* pat_set = nullptr,
              std::atomic<int>* pat_delta = nullptr, std::atomic<bool>* acc = nullptr,
              std::atomic<bool>* sli = nullptr, std::atomic<bool>* rst = nullptr,
              std::atomic<bool>* gen_roll = nullptr, std::atomic<bool>* gen_song = nullptr)
        : selected_(selected), play_(play), inc_(inc), dec_(dec), page_(page),
          sel_pad_(sel_pad), pat_set_(pat_set), pat_delta_(pat_delta),
          acc_(acc), sli_(sli), rst_(rst), gen_roll_(gen_roll),
          gen_song_(gen_song) {
        w = width;
        h = height;
        // Canonical RGB888; converted to the client's pixel format on send.
        pixels_.assign(static_cast<std::size_t>(w) * h * 3, 0);
    }

    void clear(int shade) override { rect(0, 0, w, h, shade); }

    void rect(int x, int y, int rw, int rh, int shade) override {
        static const std::uint8_t pal[4][3] = {
            {10, 8, 6}, {90, 52, 8}, {200, 128, 16}, {255, 176, 0}
        };
        const auto& c = pal[shade & 3];
        std::lock_guard<std::mutex> lock(mu_);
        const int x0 = std::max(0, x), y0 = std::max(0, y);
        const int x1 = std::min(w, x + rw), y1 = std::min(h, y + rh);
        for (int j = y0; j < y1; ++j) {
            std::uint8_t* row = &pixels_[(static_cast<std::size_t>(j) * w + x0) * 3];
            for (int i = x0; i < x1; ++i) {
                row[0] = c[0];
                row[1] = c[1];
                row[2] = c[2];
                row += 3;
            }
        }
    }

    void flush() override {}

    bool save_ppm(const char* path) const {
        std::lock_guard<std::mutex> lock(mu_);
        std::FILE* f = std::fopen(path, "wb");
        if (!f) return false;
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        std::fwrite(pixels_.data(), 1, pixels_.size(), f);
        std::fclose(f);
        return true;
    }

    // Listen on IPv4 and IPv6 separately. Viewers that resolve "localhost"
    // to ::1 must not get a refusal just because only IPv4 was bound.
    int listen_on(int family, int port) {
        const int fd = ::socket(family, SOCK_STREAM, 0);
        if (fd < 0) return -1;
        int one = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (family == AF_INET6) {
            ::setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof(one));
            sockaddr_in6 addr{};
            addr.sin6_family = AF_INET6;
            addr.sin6_addr = in6addr_any;
            addr.sin6_port = htons(static_cast<std::uint16_t>(port));
            if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0 ||
                ::listen(fd, 4) < 0) {
                ::close(fd);
                return -1;
            }
        } else {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_ANY);
            addr.sin_port = htons(static_cast<std::uint16_t>(port));
            if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0 ||
                ::listen(fd, 4) < 0) {
                ::close(fd);
                return -1;
            }
        }
        return fd;
    }

    static void log_peer(int fd) {
        sockaddr_storage ss{};
        socklen_t len = sizeof(ss);
        if (::getpeername(fd, reinterpret_cast<sockaddr*>(&ss), &len) != 0) return;
        char host[INET6_ADDRSTRLEN] = "?";
        void* src = nullptr;
        if (ss.ss_family == AF_INET)
            src = &reinterpret_cast<sockaddr_in*>(&ss)->sin_addr;
        else if (ss.ss_family == AF_INET6)
            src = &reinterpret_cast<sockaddr_in6*>(&ss)->sin6_addr;
        if (src) ::inet_ntop(ss.ss_family, src, host, sizeof(host));
        std::fprintf(stderr, "atom-acid: VNC client %s connected\n", host);
    }

    // Poll the listeners so the server exits cleanly on quit.
    void serve(int port, std::atomic<bool>& quit) {
        int fds[2] = {listen_on(AF_INET, port), listen_on(AF_INET6, port)};
        if (fds[0] < 0 && fds[1] < 0) {
            std::fprintf(stderr, "atom-acid: cannot listen on port %d\n", port);
            return;
        }
        std::fprintf(stderr, "atom-acid: VNC listening on port %d (%s, screen %dx%d)\n",
                     port, fds[0] >= 0 ? (fds[1] >= 0 ? "IPv4+IPv6" : "IPv4") : "IPv6",
                     w, h);
        while (!quit.load()) {
            pollfd pfds[2];
            int n = 0;
            for (int i = 0; i < 2; ++i)
                if (fds[i] >= 0) pfds[n++] = pollfd{fds[i], POLLIN, 0};
            if (::poll(pfds, static_cast<nfds_t>(n), 250) <= 0) continue;
            for (int i = 0; i < n; ++i) {
                if (!(pfds[i].revents & POLLIN)) continue;
                const int fd = ::accept(pfds[i].fd, nullptr, nullptr);
                if (fd < 0) continue;
                log_peer(fd);
                handle_client(fd, quit);
                ::close(fd);
            }
        }
        for (int i = 0; i < 2; ++i)
            if (fds[i] >= 0) ::close(fds[i]);
    }

private:
    struct PixelFormat {
        int bpp = 32, depth = 24;
        bool big_endian = false;
        bool true_colour = true;
        int rmax = 255, gmax = 255, bmax = 255;
        int rshift = 16, gshift = 8, bshift = 0;
    };

    static bool read_exact(int fd, void* buf, std::size_t n) {
        auto* p = static_cast<std::uint8_t*>(buf);
        while (n) {
            const ssize_t k = ::recv(fd, p, n, 0);
            if (k <= 0) return false;
            p += k;
            n -= static_cast<std::size_t>(k);
        }
        return true;
    }
    static bool send_all(int fd, const void* buf, std::size_t n) {
        const auto* p = static_cast<const std::uint8_t*>(buf);
        while (n) {
            const ssize_t k = ::send(fd, p, n, MSG_NOSIGNAL);
            if (k <= 0) return false;
            p += k;
            n -= static_cast<std::size_t>(k);
        }
        return true;
    }
    static void put16(std::vector<std::uint8_t>& v, int x) {
        v.push_back(static_cast<std::uint8_t>(x >> 8));
        v.push_back(static_cast<std::uint8_t>(x & 0xff));
    }
    static void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
        put16(v, static_cast<int>(x >> 16));
        put16(v, static_cast<int>(x & 0xffff));
    }
    static std::uint32_t be32(const std::uint8_t* b) {
        return (static_cast<std::uint32_t>(b[0]) << 24) |
               (static_cast<std::uint32_t>(b[1]) << 16) |
               (static_cast<std::uint32_t>(b[2]) << 8) | b[3];
    }
    static std::uint16_t be16(const std::uint8_t* b) {
        return static_cast<std::uint16_t>((b[0] << 8) | b[1]);
    }

    // RFB 3.8 handshake. Message framing is strict: one byte off desyncs a client.
    bool handshake(int fd) {
        if (!send_all(fd, "RFB 003.008\n", 12)) return false;
        char ver[12];
        if (!read_exact(fd, ver, 12)) return false;

        // Old viewers (including TightVNC's vncsnapshot) speak 3.3: the server
        // sends a single 4-byte security type and no SecurityResult.
        int minor = 8;
        if (ver[0] == 'R' && ver[1] == 'F' && ver[2] == 'B' && ver[3] == ' ') {
            minor = std::atoi(std::string(ver + 8, 3).c_str());
        }
        if (minor <= 3) {
            const std::uint8_t sec[4] = {0, 0, 0, 1}; // None, big-endian uint32
            if (!send_all(fd, sec, 4)) return false;
        } else {
            const std::uint8_t count = 1, none = 1; // security types: None
            if (!send_all(fd, &count, 1) || !send_all(fd, &none, 1)) return false;
            std::uint8_t chosen = 0;
            if (!read_exact(fd, &chosen, 1) || chosen != 1) return false;

            // SecurityResult (required in 3.7/3.8 even for None).
            const std::uint8_t ok[4] = {0, 0, 0, 0};
            if (!send_all(fd, ok, 4)) return false;
        }

        std::uint8_t shared = 0;
        if (!read_exact(fd, &shared, 1)) return false;

        std::vector<std::uint8_t> init;
        put16(init, w);
        put16(init, h);
        init.push_back(32); // bits per pixel
        init.push_back(24); // depth
        init.push_back(0);  // little endian
        init.push_back(1);  // true colour
        put16(init, 255); put16(init, 255); put16(init, 255);
        init.push_back(16); init.push_back(8); init.push_back(0);
        init.push_back(0); init.push_back(0); init.push_back(0);
        const std::string name = "ATOM ACID";
        put32(init, static_cast<std::uint32_t>(name.size()));
        init.insert(init.end(), name.begin(), name.end());
        return send_all(fd, init.data(), init.size());
    }

    bool send_frame(int fd, int rx, int ry, int rw, int rh, const PixelFormat& pf) {
        rx = std::clamp(rx, 0, w);
        ry = std::clamp(ry, 0, h);
        rw = std::clamp(rw, 0, w - rx);
        rh = std::clamp(rh, 0, h - ry);

        std::vector<std::uint8_t> msg;
        msg.push_back(0); // FramebufferUpdate
        msg.push_back(0); // padding
        put16(msg, rw > 0 && rh > 0 ? 1 : 0);
        if (rw <= 0 || rh <= 0) return send_all(fd, msg.data(), msg.size());
        put16(msg, rx); put16(msg, ry);
        put16(msg, rw); put16(msg, rh);
        put32(msg, 0); // Raw encoding
        if (!send_all(fd, msg.data(), msg.size())) return false;

        // Snapshot the region, then encode outside the lock.
        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(rw) * rh * 3);
        {
            std::lock_guard<std::mutex> lock(mu_);
            for (int j = 0; j < rh; ++j) {
                const std::uint8_t* src = &pixels_[(static_cast<std::size_t>(ry + j) * w + rx) * 3];
                std::memcpy(&rgb[static_cast<std::size_t>(j) * rw * 3], src,
                            static_cast<std::size_t>(rw) * 3);
            }
        }

        const int bytes = std::max(1, pf.bpp / 8);
        std::vector<std::uint8_t> out(static_cast<std::size_t>(rw) * rh * bytes);
        std::size_t k = 0;
        for (std::size_t p = 0; p < rgb.size(); p += 3) {
            const int r = rgb[p] * pf.rmax / 255;
            const int g = rgb[p + 1] * pf.gmax / 255;
            const int b = rgb[p + 2] * pf.bmax / 255;
            const std::uint32_t value = pf.true_colour
                ? (static_cast<std::uint32_t>(r) << pf.rshift) |
                  (static_cast<std::uint32_t>(g) << pf.gshift) |
                  (static_cast<std::uint32_t>(b) << pf.bshift)
                : static_cast<std::uint32_t>((rgb[p] | rgb[p + 1] | rgb[p + 2]) >= 128 ? 1 : 0);
            if (pf.big_endian) {
                for (int i = bytes - 1; i >= 0; --i)
                    out[k++] = static_cast<std::uint8_t>(value >> (i * 8));
            } else {
                for (int i = 0; i < bytes; ++i)
                    out[k++] = static_cast<std::uint8_t>(value >> (i * 8));
            }
        }
        return send_all(fd, out.data(), out.size());
    }

    int param_at(int y) const {
        // Mirrors draw_screen's parameter list: 5 rows, 20 px apart.
        const int pad_h = (h * 47 / 100 - 20) / 2;
        const int list_y = 40 + 2 * pad_h + 14;
        for (int i = 0; i < 5; ++i) {
            const int top = list_y + i * 20 - 2;
            if (y >= top && y < top + 18) return i;
        }
        return -1;
    }

    void key_event(std::uint32_t sym, bool down) {
        if (!down) return;
        const unsigned p = page_ ? page_->load() : 0u;

        // Page shortcuts (softkeys): F1-F4 or S/P/C/Y.
        if (sym == 0xffbe || sym == 's') { if (page_) page_->store(1); return; } // STEP
        if (sym == 0xffbf || sym == 'p') { if (page_) page_->store(0); return; } // PARAM
        if (sym == 0xffc0 || sym == 'c') { if (page_) page_->store(2); return; } // CLOCK
        if (sym == 0xffc1 || sym == 'y') { if (page_) page_->store(3); return; } // SYS

        if (play_ && sym == ' ') { play_->store(!play_->load()); return; }

        // Pattern browsing works on every page: PgUp/PgDn or [ / ].
        if (sym == 0xff55 || sym == '[') { if (pat_delta_) pat_delta_->fetch_add(-1); return; }
        if (sym == 0xff56 || sym == ']') { if (pat_delta_) pat_delta_->fetch_add(+1); return; }

        // Generative engine: G = roll current pattern, H = generate the arc.
        if (sym == 'g' || sym == 'G') { if (gen_roll_) gen_roll_->store(true); return; }
        if (sym == 'h' || sym == 'H') { if (gen_song_) gen_song_->store(true); return; }

        if (p == 0) { // PARAM
            if (selected_ && sym >= '1' && sym <= '5') {
                selected_->store(static_cast<int>(sym - '1'));
            } else if (selected_ && (sym == 0xff51 || sym == 0xff53)) { // Left / Right
                selected_->store((selected_->load() + 1) % 5);
            } else if (sym == 0xff52 || sym == '+' || sym == '=') { // Up
                if (inc_) inc_->fetch_add(1);
            } else if (sym == 0xff54 || sym == '-' || sym == '_') { // Down
                if (dec_) dec_->fetch_add(1);
            }
        } else if (p == 1) { // STEP
            if (sym >= '1' && sym <= '8') { // select pattern 1..8 directly
                if (pat_set_) pat_set_->store(static_cast<int>(sym - '1'));
            } else if (sym == 0xff51) { // Left: previous pad
                if (sel_pad_ && sel_pad_->load() > 0) sel_pad_->fetch_add(-1);
            } else if (sym == 0xff53) { // Right: next pad
                if (sel_pad_ && sel_pad_->load() < 15) sel_pad_->fetch_add(1);
            } else if (sym == 0xff52) { // Up: upper row
                if (sel_pad_ && sel_pad_->load() >= 8) sel_pad_->fetch_add(-8);
            } else if (sym == 0xff54) { // Down: lower row
                if (sel_pad_ && sel_pad_->load() < 8) sel_pad_->fetch_add(8);
            } else if (sym == '+' || sym == '=') {
                if (inc_) inc_->fetch_add(1);
            } else if (sym == '-' || sym == '_') {
                if (dec_) dec_->fetch_add(1);
            } else if (sym == 'a' || sym == 'A') {
                if (acc_) acc_->store(true);
            } else if (sym == 'l' || sym == 'L') {
                if (sli_) sli_->store(true);
            } else if (sym == 'r' || sym == 'R') {
                if (rst_) rst_->store(true);
            }
        } else if (p == 2) { // CLOCK
            if (selected_ && (sym == 0xff51 || sym == 0xff53 ||
                              sym == 0xff52 || sym == 0xff54)) {
                selected_->store((selected_->load() + 1) % 3);
            } else if (sym == '+' || sym == '=') {
                if (inc_) inc_->fetch_add(1);
            } else if (sym == '-' || sym == '_') {
                if (dec_) dec_->fetch_add(1);
            }
        }
    }

    // Drag vertically over the parameter list to turn the encoder (PARAM page).
    void pointer_event(std::uint8_t mask, int x, int y) {
        (void)x;
        if (page_ && page_->load() != 0) return;
        if (mask != 0) {
            if (!dragging_) {
                dragging_ = true;
                drag_accum_ = 0;
                const int p = param_at(y);
                if (p >= 0 && selected_) selected_->store(p);
                drag_last_y_ = y;
            } else {
                drag_accum_ += drag_last_y_ - y; // up = positive
                drag_last_y_ = y;
                while (drag_accum_ >= 4) {
                    if (inc_) inc_->fetch_add(1);
                    drag_accum_ -= 4;
                }
                while (drag_accum_ <= -4) {
                    if (dec_) dec_->fetch_add(1);
                    drag_accum_ += 4;
                }
            }
        } else {
            dragging_ = false;
            drag_accum_ = 0;
        }
    }

    void handle_client(int fd, std::atomic<bool>& quit) {
        timeval tv{15, 0};
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        if (!handshake(fd)) return;
        PixelFormat pf;
        bool continuous = false;
        auto next_push = std::chrono::steady_clock::now();

        while (!quit.load()) {
            // Poll first so a quiet client (and a pending shutdown) never blocks
            // the server for the length of the socket timeout.
            pollfd pfd{fd, POLLIN, 0};
            const int ready = ::poll(&pfd, 1, 50);
            if (ready == 0) {
                if (continuous && std::chrono::steady_clock::now() >= next_push) {
                    if (!send_frame(fd, 0, 0, w, h, pf)) return;
                    next_push = std::chrono::steady_clock::now() +
                                std::chrono::milliseconds(150);
                }
                continue;
            }
            if (ready < 0) {
                if (errno == EINTR) continue;
                return;
            }
            if (pfd.revents & (POLLHUP | POLLERR)) return;

            std::uint8_t type = 0;
            if (!read_exact(fd, &type, 1)) return;
            switch (type) {
            case 0: { // SetPixelFormat: 3 pad + 16 format = 19
                std::uint8_t b[19];
                if (!read_exact(fd, b, 19)) return;
                const std::uint8_t* f = b + 3;
                pf.bpp = f[0];
                pf.depth = f[1];
                pf.big_endian = f[2] != 0;
                pf.true_colour = f[3] != 0;
                pf.rmax = be16(f + 4);
                pf.gmax = be16(f + 6);
                pf.bmax = be16(f + 8);
                pf.rshift = f[10];
                pf.gshift = f[11];
                pf.bshift = f[12];
                if (pf.bpp != 8 && pf.bpp != 16 && pf.bpp != 32) pf.bpp = 32;
                break;
            }
            case 2: { // SetEncodings: 1 pad + 2 count = 3, then 4*count
                std::uint8_t b[3];
                if (!read_exact(fd, b, 3)) return;
                const int count = be16(b + 1);
                std::vector<std::uint8_t> enc(static_cast<std::size_t>(count) * 4);
                if (count && !read_exact(fd, enc.data(), enc.size())) return;
                break;
            }
            case 3: { // FramebufferUpdateRequest: 9 bytes after type
                std::uint8_t b[9];
                if (!read_exact(fd, b, 9)) return;
                if (!send_frame(fd, be16(b + 1), be16(b + 3), be16(b + 5), be16(b + 7), pf))
                    return;
                break;
            }
            case 4: { // KeyEvent: 7 bytes after type (down, 2 pad, 4 key)
                std::uint8_t b[7];
                if (!read_exact(fd, b, 7)) return;
                key_event(be32(b + 3), b[0] != 0);
                break;
            }
            case 5: { // PointerEvent: 5 bytes after type
                std::uint8_t b[5];
                if (!read_exact(fd, b, 5)) return;
                pointer_event(b[0], be16(b + 1), be16(b + 3));
                break;
            }
            case 6: { // ClientCutText: 3 pad + 4 length = 7, then text
                std::uint8_t b[7];
                if (!read_exact(fd, b, 7)) return;
                const std::uint32_t n = be32(b + 3);
                std::vector<std::uint8_t> text(n);
                if (n && !read_exact(fd, text.data(), text.size())) return;
                break;
            }
            case 150: { // EnableContinuousUpdates (9 bytes after type)
                std::uint8_t b[9];
                if (!read_exact(fd, b, 9)) return;
                continuous = b[0] != 0;
                next_push = std::chrono::steady_clock::now();
                break;
            }
            default:
                return; // Unknown message: framing is lost, drop the client cleanly.
            }
        }
    }

    std::atomic<int>* selected_;
    std::atomic<bool>* play_;
    std::atomic<int>* inc_;
    std::atomic<int>* dec_;
    std::atomic<int>* page_;
    std::atomic<int>* sel_pad_;
    std::atomic<int>* pat_set_;
    std::atomic<int>* pat_delta_;
    std::atomic<bool>* acc_;
    std::atomic<bool>* sli_;
    std::atomic<bool>* rst_;
    std::atomic<bool>* gen_roll_;
    std::atomic<bool>* gen_song_;
    mutable std::mutex mu_;
    std::vector<std::uint8_t> pixels_;
    bool dragging_ = false;
    int drag_last_y_ = 0;
    int drag_accum_ = 0;
};

} // namespace acid
