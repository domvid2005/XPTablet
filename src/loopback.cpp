#include "loopback.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
static const sock_t kBad = INVALID_SOCKET;
static void closeSock(sock_t s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
static const sock_t kBad = -1;
static void closeSock(sock_t s) { close(s); }
#endif

namespace xpt {
namespace loopback {

namespace {
std::thread g_th;
std::atomic<bool> g_stop{false}, g_on{false};
std::mutex g_mx;
std::string g_got;     // (under g_mx) the request's target, until polled
bool g_have = false;

// wait up to ms for the socket to be readable
bool readable(sock_t s, int ms) {
    fd_set rs; FD_ZERO(&rs); FD_SET(s, &rs);
    timeval tv; tv.tv_sec = ms / 1000; tv.tv_usec = (ms % 1000) * 1000;
    return select((int)s + 1, &rs, nullptr, nullptr, &tv) > 0;
}
void sendAll(sock_t s, const std::string& d) {
    size_t off = 0;
    while (off < d.size()) { const int n = (int)send(s, d.data() + off, (int)(d.size() - off), 0); if (n <= 0) return; off += (size_t)n; }
}
}   // namespace

bool listening() { return g_on; }

bool start(int port, const std::string& pathPrefix, const std::string& page, std::string& error) {
    stop();
#if defined(_WIN32)
    WSADATA wd; if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) { error = "the network could not be started"; return false; }
#endif
    const sock_t ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == kBad) { error = "no socket"; return false; }
#if defined(_WIN32)
    BOOL ex = TRUE; setsockopt(ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&ex, sizeof ex);   // (no other program on the same port)
#else
    int one = 1; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one);   // (again soon after the last sign-in)
#endif
    sockaddr_in a; std::memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // (this computer only)
    if (bind(ls, (sockaddr*)&a, sizeof a) != 0 || listen(ls, 4) != 0) {
        closeSock(ls);
        error = "port " + std::to_string(port) + " is in use by another program";
        return false;
    }
    { std::lock_guard<std::mutex> lk(g_mx); g_have = false; g_got.clear(); }
    g_stop = false; g_on = true;
    g_th = std::thread([ls, pathPrefix, page] {
        const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(10);
        while (!g_stop && std::chrono::steady_clock::now() < until) {
            if (!readable(ls, 300)) continue;
            const sock_t c = accept(ls, nullptr, nullptr);
            if (c == kBad) continue;
            std::string req;   // the request's head, at most 16 KB, within 5 s
            const auto t0 = std::chrono::steady_clock::now();
            while (req.find("\r\n\r\n") == std::string::npos && req.size() < 16384 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5)) {
                if (!readable(c, 200)) continue;
                char buf[2048]; const int n = (int)recv(c, buf, sizeof buf, 0);
                if (n <= 0) break;
                req.append(buf, (size_t)n);
            }
            std::string target;   // "GET <target> HTTP/1.1"
            if (req.compare(0, 4, "GET ") == 0) { const size_t e = req.find(' ', 4); if (e != std::string::npos) target = req.substr(4, e - 4); }
            const bool ours = !target.empty() && target.compare(0, pathPrefix.size(), pathPrefix) == 0;
            const std::string body = ours ? page : std::string("Not found");
            sendAll(c, std::string(ours ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 404 Not Found\r\n") + "Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
                       "Connection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body);
            closeSock(c);
            if (ours) { std::lock_guard<std::mutex> lk(g_mx); g_got = target; g_have = true; break; }   // (the one it was for: done)
        }
        closeSock(ls);
        g_on = false;
    });
    return true;
}

bool poll(std::string& target) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_have) return false;
    target = g_got; g_have = false; g_got.clear();
    return true;
}

void stop() {
    g_stop = true;
    if (g_th.joinable()) g_th.join();
    g_on = false;
}

std::string queryValue(const std::string& target, const std::string& key) {
    const size_t q = target.find('?');
    if (q == std::string::npos) return "";
    size_t i = q + 1;
    while (i <= target.size()) {
        size_t e = target.find('&', i); if (e == std::string::npos) e = target.size();
        const std::string part = target.substr(i, e - i);
        const size_t eq = part.find('=');
        if (part.substr(0, eq) == key) {
            const std::string v = eq == std::string::npos ? std::string() : part.substr(eq + 1);
            std::string out;
            for (size_t k = 0; k < v.size(); ++k) {
                if (v[k] == '+') out += ' ';
                else if (v[k] == '%' && k + 2 < v.size() && std::isxdigit((unsigned char)v[k + 1]) && std::isxdigit((unsigned char)v[k + 2])) {
                    out += (char)std::stoi(v.substr(k + 1, 2), nullptr, 16); k += 2;
                } else out += v[k];
            }
            return out;
        }
        i = e + 1;
    }
    return "";
}

}   // namespace loopback
}   // namespace xpt
