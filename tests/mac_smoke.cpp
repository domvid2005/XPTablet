// macOS, on GitHub's Mac (build.yml): the two helper apps really started and working, without X-Plane.
//   mac_smoke media                                     XPTablet Media.app (beside this program) started through Launch Services,
//                                                       answering in the shared memory
//   mac_smoke browser <xptbrowser> <framework> <profile> xptbrowser.app with a Chromium Embedded Framework (the same CEF version as
//                                                       X-Plane's): a page drawn, its picture received
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "browser.h"
#include "media_mac_ipc.h"
#include "media_platform.h"

namespace {
double since(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }

int media() {
    if (!xpt::media::platform::init()) { std::printf("FAIL: media: not started (XPTablet Media.app beside this program?)\n"); return 1; }
    const std::string name = std::string("/") + xptm::shmName() + "_" + std::to_string((long)getpid());
    const int fd = shm_open(name.c_str(), O_RDWR, 0600);
    if (fd < 0) { std::printf("FAIL: media: no shared memory\n"); return 1; }
    auto* s = (xptm::Shared*)mmap(nullptr, sizeof(xptm::Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    const auto t0 = std::chrono::steady_clock::now();
    int rc = 1;
    while (since(t0) < 30) {
        xpt::media::platform::Info info; std::string art;
        xpt::media::platform::poll(info, art);
        if (s->helperBeat.load() > 5 && s->seq.load() >= 2) {
            float v = -1;
            const bool mv = xpt::media::platform::masterVol(v);
            std::printf("ok: media: the helper answers (beat %u; a player: %s; the computer's volume: %s %.2f)\n", s->helperBeat.load(),
                        s->active ? s->app : "none", mv ? "read" : "not read", v);
            rc = 0;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (rc) std::printf("FAIL: media: the helper did not answer in 30 s (beat %u)\n", s->helperBeat.load());
    munmap(s, sizeof(xptm::Shared));
    xpt::media::platform::shutdown();
    return rc;
}

int browser(const char* helper, const char* fw, const char* profile) {
    std::string err;
    if (!xpt::browser::start(helper, fw, profile, err)) { std::printf("FAIL: browser: %s\n", err.c_str()); return 1; }
    const auto t0 = std::chrono::steady_clock::now();
    bool asked = false;
    int rc = 1, frames = 0;
    while (since(t0) < 90) {
        xpt::browser::heartbeat();
        const int st = xpt::browser::state();
        if (st == -1) { std::printf("FAIL: browser: %s\n", xpt::browser::error().c_str()); break; }
        if (st == 1 && !asked) {
            asked = true;
            std::printf("ok: browser: Chromium running after %.1f s\n", since(t0));
            xpt::browser::push(xptb::CMD_RESIZE, 640, 400, 0, 0, 1.0f);
            xpt::browser::push(xptb::CMD_NAVIGATE, 0, 0, 0, 0, 0, "data:text/html,<body style='margin:0;background:%23ff0000'></body>");
        }
        const uint8_t* px; int w, h;
        if (xpt::browser::frame(px, w, h)) {
            ++frames;
            const uint8_t* c = px + ((size_t)(h / 2) * w + w / 2) * 4;   // BGRA
            const bool red = c[2] > 200 && c[1] < 50 && c[0] < 50;
            xpt::browser::done();
            if (red) { std::printf("ok: browser: the page drawn (%dx%d, picture %d, %.1f s)\n", w, h, frames, since(t0)); rc = 0; break; }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    if (rc && xpt::browser::state() != -1) std::printf("FAIL: browser: no red page in 90 s (state %d, %d pictures)\n", xpt::browser::state(), frames);
    xpt::browser::stop();
    return rc;
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc >= 2 && !std::strcmp(argv[1], "media")) return media();
    if (argc >= 5 && !std::strcmp(argv[1], "browser")) return browser(argv[2], argv[3], argv[4]);
    std::printf("mac_smoke media | browser <xptbrowser> <framework folder> <profile folder>\n");
    return 2;
}
