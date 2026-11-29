// macOS media controls: Spotify and Apple Music, through "XPTablet Media.app" beside the plugin (src/media_mac_ipc.h says why an
// app of its own). This side starts it, shares a block of memory with it, reads what it says and passes on the commands.
#include "media_platform.h"

#include "media_mac_ipc.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

extern char** environ;

namespace xpt {
namespace media {
namespace platform {
namespace {

xptm::Shared* g_shm = nullptr;
std::string g_shmName, g_app;
uint32_t g_seenBeat = 0;
std::chrono::steady_clock::time_point g_beatAt, g_launchedAt;
uint32_t g_artSeq = 0;
float g_base = -1;   // the player's volume before the radio lowered it (setVolume)
Info g_last;
bool g_haveLast = false;

// the folder this plugin is in (mac_x64), from where its code was loaded
std::string myFolder() {
    Dl_info di;
    if (!dladdr((const void*)&myFolder, &di) || !di.dli_fname) return std::string();
    std::string p = di.dli_fname;
    const size_t cut = p.find_last_of('/');
    return cut == std::string::npos ? std::string() : p.substr(0, cut);
}
// the app runnable: permission to run kept by no zip, and the mark a downloading browser leaves (macOS would refuse the app)
void makeRunnable(const std::string& path, bool program) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return;
    if (program && (st.st_mode & 0111) != 0111) chmod(path.c_str(), (st.st_mode | 0755) & 07777);
    removexattr(path.c_str(), "com.apple.quarantine", XATTR_NOFOLLOW);
    if (!S_ISDIR(st.st_mode)) return;
    if (DIR* d = opendir(path.c_str())) {
        const bool exeDir = path.size() >= 6 && path.compare(path.size() - 6, 6, "/MacOS") == 0;
        while (const dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n != "." && n != "..") makeRunnable(path + "/" + n, exeDir);
        }
        closedir(d);
    }
}
// started by Launch Services ("open"), not as X-Plane's child: macOS then asks about controlling the players for this app itself
bool launch() {
    g_launchedAt = std::chrono::steady_clock::now();
    makeRunnable(g_app, false);
    const std::string arg = "--xptm-parent=" + std::to_string((long)getpid());
    const char* argv[] = {"/usr/bin/open", "-g", "-j", "-n", "-a", g_app.c_str(), "--args", arg.c_str(), nullptr};
    pid_t pid = 0;
    if (posix_spawn(&pid, "/usr/bin/open", nullptr, nullptr, const_cast<char* const*>(argv), environ) != 0) return false;
    int status = 0;
    waitpid(pid, &status, 0);   // (open returns once the app is started)
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
void pushCmd(int type, int a = 0, float f = 0) {
    if (!g_shm) return;
    const uint32_t w = g_shm->cmdWrite.load();
    if (w - g_shm->cmdRead.load() >= (uint32_t)xptm::kCmds) return;   // (full: the helper is not running)
    xptm::Cmd& c = g_shm->cmds[w % xptm::kCmds];
    c.type = type; c.a = a; c.f = f;
    g_shm->cmdWrite.store(w + 1, std::memory_order_release);
}
// a consistent copy of what the helper says (it may be writing); false when it is mid-write twice running
bool snapshot(Info& info, int& notAllowed, float& pv, float& mv, int& mm, bool& active) {
    for (int tries = 0; tries < 3; ++tries) {
        const uint32_t s1 = g_shm->seq.load(std::memory_order_acquire);
        if (s1 & 1) continue;
        info = Info();
        active = g_shm->active != 0;
        info.app = g_shm->app; info.title = g_shm->title; info.artist = g_shm->artist; info.album = g_shm->album; info.artUrl = g_shm->artUrl;
        info.playing = g_shm->playing != 0; info.canSeek = g_shm->canSeek != 0;
        info.posSec = g_shm->posSec; info.lenSec = g_shm->lenSec;
        notAllowed = g_shm->notAllowed; pv = g_shm->playerVol; mv = g_shm->masterVol; mm = g_shm->masterMuted;
        if (g_shm->seq.load(std::memory_order_acquire) == s1) return true;
    }
    return false;
}

} // namespace

bool init() {
    if (g_shm) return true;
    const std::string folder = myFolder();
    g_app = folder + "/XPTablet Media.app";
    struct stat st;
    if (folder.empty() || stat(g_app.c_str(), &st) != 0) return false;   // (not installed: no media controls)
    g_shmName = std::string("/") + xptm::shmName() + "_" + std::to_string((long)getpid());
    shm_unlink(g_shmName.c_str());
    const int fd = shm_open(g_shmName.c_str(), O_RDWR | O_CREAT, 0600);
    if (fd < 0) return false;
    if (ftruncate(fd, sizeof(xptm::Shared)) != 0) { close(fd); shm_unlink(g_shmName.c_str()); return false; }
    void* mem = mmap(nullptr, sizeof(xptm::Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (mem == MAP_FAILED) { shm_unlink(g_shmName.c_str()); return false; }
    g_shm = new (mem) xptm::Shared();
    g_shm->magic = xptm::kMagic; g_shm->version = xptm::kVersion;
    g_shm->playerVol = g_shm->masterVol = -1; g_shm->masterMuted = -1; g_shm->posSec = g_shm->lenSec = -1;
    g_beatAt = std::chrono::steady_clock::now();
    launch();
    return true;
}
void shutdown() {
    if (!g_shm) return;
    if (g_base >= 0) { pushCmd(xptm::CMD_PLAYER_VOL, 0, g_base); g_base = -1; }
    pushCmd(xptm::CMD_QUIT);
    const auto t0 = std::chrono::steady_clock::now();
    while (g_shm->cmdRead.load() != g_shm->cmdWrite.load() && std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(800))
        usleep(20000);
    munmap(g_shm, sizeof(xptm::Shared));
    g_shm = nullptr;
    shm_unlink(g_shmName.c_str());
}
bool poll(Info& info, std::string& artBytes) {
    if (!g_shm) return false;
    g_shm->parentBeat.fetch_add(1);
    const auto now = std::chrono::steady_clock::now();
    const uint32_t beat = g_shm->helperBeat.load();
    if (beat != g_seenBeat) { g_seenBeat = beat; g_beatAt = now; }
    else if (now - g_beatAt > std::chrono::seconds(10) && now - g_launchedAt > std::chrono::seconds(30)) launch();   // (it stopped: again)
    int notAllowed = 0, mm = -1; float pv = -1, mv = -1; bool active = false;
    Info got;
    if (snapshot(got, notAllowed, pv, mv, mm, active)) { g_last = got; g_haveLast = active; }
    if (!g_haveLast) return false;
    info = g_last;
    if (notAllowed) {   // (macOS said no: where to say yes)
        info.title = "Allow XPTablet Media to control " + info.app;
        info.artist = "System Settings, Privacy & Security, Automation";
        info.album.clear(); info.artUrl.clear(); info.playing = false; info.posSec = info.lenSec = -1; info.canSeek = false;
    }
    if (g_shm->artSeq != g_artSeq) {   // Music's cover, given as the picture itself
        const uint32_t s1 = g_shm->seq.load(std::memory_order_acquire);
        if (!(s1 & 1)) {
            const int n = g_shm->artLen;
            std::string bytes;
            if (n > 0 && n <= xptm::kArtMax) bytes.assign((const char*)g_shm->art, (size_t)n);
            if (g_shm->seq.load(std::memory_order_acquire) == s1) { g_artSeq = g_shm->artSeq; artBytes = bytes; }
        }
    }
    return true;
}
void send(int what) { pushCmd(xptm::CMD_MEDIA, what); }
void seek(double sec) { pushCmd(xptm::CMD_SEEK, 0, (float)sec); }
bool setVolume(float factor) {   // the radio's lowering: a share of the player's own volume, and back
    float v;
    if (!playerVol(v)) return false;
    if (factor >= 0.999f) { if (g_base >= 0) { pushCmd(xptm::CMD_PLAYER_VOL, 0, g_base); g_base = -1; } return true; }
    if (g_base < 0) g_base = v;
    pushCmd(xptm::CMD_PLAYER_VOL, 0, g_base * factor);
    return true;
}
bool radioApps(std::string&) { return false; }
bool playerVol(float& v) {
    if (g_base >= 0) { v = g_base; return true; }   // (as the user set it, also while lowered)
    if (!g_shm || g_shm->playerVol < 0) return false;
    v = g_shm->playerVol;
    return true;
}
bool setPlayerVol(float v) { if (!g_shm) return false; if (g_base >= 0) g_base = v; else pushCmd(xptm::CMD_PLAYER_VOL, 0, v); return true; }
bool masterVol(float& v) { if (!g_shm || g_shm->masterVol < 0) return false; v = g_shm->masterVol; return true; }
bool setMasterVol(float v) { if (!g_shm) return false; pushCmd(xptm::CMD_MASTER_VOL, 0, v); return true; }
bool playerMute(bool&) { return false; }
bool setPlayerMute(bool) { return false; }
bool masterMute(bool& m) { if (!g_shm || g_shm->masterMuted < 0) return false; m = g_shm->masterMuted != 0; return true; }
bool setMasterMute(bool m) { if (!g_shm) return false; pushCmd(xptm::CMD_MASTER_MUTE, m ? 1 : 0); return true; }
bool outputs(std::vector<Output>&) { return false; }
void setOutput(const std::string&) {}

} // namespace platform
} // namespace media
} // namespace xpt
