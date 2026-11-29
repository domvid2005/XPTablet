// "XPTablet Media": XPTablet's media controls on macOS (src/media_mac_ipc.h says why it is an app of its own). Each moment it asks
// the player that is running (Spotify, or Apple Music) what it plays, and passes on the plugin's play / pause / skip / seek and
// volumes, all by AppleScript. A player that is not running is never asked (asking would start it). It quits when told to, or when
// X-Plane is gone. Started by the plugin: open -g -j -n -a "XPTablet Media.app" --args --xptm-parent=<X-Plane's process>
#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>

#include "media_mac_ipc.h"

namespace {

xptm::Shared* g_shm = nullptr;

struct Player {
    const char* bundleId;
    const char* name;
    bool spotify;
    NSAppleScript* poll = nil;   // compiled the first time it is running
};
Player g_players[2] = {{"com.spotify.client", "Spotify", true}, {"com.apple.Music", "Music", false}};
int g_last = -1;   // the player last seen playing (both running: it is the one shown while neither plays)

bool running(const Player& p) {
    return [[NSRunningApplication runningApplicationsWithBundleIdentifier:[NSString stringWithUTF8String:p.bundleId]] count] > 0;
}

// a script run; nil when it failed (notAllowed: macOS refused it the right to control the app)
NSAppleEventDescriptor* runScript(NSAppleScript* s, bool& notAllowed) {
    NSDictionary* err = nil;
    NSAppleEventDescriptor* r = [s executeAndReturnError:&err];
    if (!r && err) {
        const long code = [err[NSAppleScriptErrorNumber] longValue];
        if (code == -1743 || code == -1744) notAllowed = true;   // errAEEventNotPermitted, errAEEventWouldRequireUserConsent
    }
    return r;
}
NSAppleEventDescriptor* runText(const std::string& src, bool& notAllowed) {
    NSAppleScript* s = [[NSAppleScript alloc] initWithSource:[NSString stringWithUTF8String:src.c_str()]];
    return runScript(s, notAllowed);
}
std::string tellPrefix(const Player& p) { return std::string("tell application id \"") + p.bundleId + "\" to "; }

std::string str(NSAppleEventDescriptor* d, int i) {
    NSAppleEventDescriptor* e = [d descriptorAtIndex:i];
    NSString* s = e ? [e stringValue] : nil;
    return s ? std::string([s UTF8String]) : std::string();
}
double num(NSAppleEventDescriptor* d, int i) {
    NSAppleEventDescriptor* e = [d descriptorAtIndex:i];
    if (!e) return -1;
    NSAppleEventDescriptor* c = [e coerceToDescriptorType:typeIEEE64BitFloatingPoint];
    if (!c) { NSString* s = [e stringValue]; return s ? [s doubleValue] : -1; }
    double v = -1;
    [[c data] getBytes:&v length:sizeof v];
    return v;
}
void copyTo(char* dst, size_t n, const std::string& v) { std::snprintf(dst, n, "%s", v.c_str()); }

struct Read {
    bool active = false, playing = false, notAllowed = false;
    std::string app, title, artist, album, artUrl, trackKey;
    double pos = -1, len = -1;
    float vol = -1;
};

Read askPlayer(Player& p) {
    Read r;
    r.app = p.name;
    r.active = true;
    if (!p.poll) {
        const char* src = p.spotify ?
            "tell application id \"com.spotify.client\"\n"
            "  set s to player state as string\n"
            "  if s is \"stopped\" then return {s}\n"
            "  set t to current track\n"
            "  return {s, name of t, artist of t, album of t, artwork url of t, (duration of t) / 1000, player position, sound volume, id of t}\n"
            "end tell" :
            "tell application id \"com.apple.Music\"\n"
            "  set s to player state as string\n"
            "  if s is \"stopped\" then return {s}\n"
            "  set t to current track\n"
            "  return {s, name of t, artist of t, album of t, \"\", duration of t, player position, sound volume, persistent ID of t}\n"
            "end tell";
        p.poll = [[NSAppleScript alloc] initWithSource:[NSString stringWithUTF8String:src]];
    }
    NSAppleEventDescriptor* d = runScript(p.poll, r.notAllowed);
    if (!d) return r;
    const std::string state = str(d, 1);
    r.playing = state == "playing";
    if ([d numberOfItems] >= 9) {
        r.title = str(d, 2); r.artist = str(d, 3); r.album = str(d, 4); r.artUrl = str(d, 5);
        r.len = num(d, 6); r.pos = num(d, 7);
        const double v = num(d, 8);
        r.vol = v >= 0 ? (float)(v / 100.0) : -1.0f;
        r.trackKey = str(d, 9);
    }
    return r;
}

void publish(const Read& r, float masterVol, int masterMuted) {
    xptm::Shared& s = *g_shm;
    s.seq.fetch_add(1);   // (odd: being written)
    s.active = r.active ? 1 : 0;
    copyTo(s.app, sizeof s.app, r.app); copyTo(s.title, sizeof s.title, r.title); copyTo(s.artist, sizeof s.artist, r.artist);
    copyTo(s.album, sizeof s.album, r.album); copyTo(s.artUrl, sizeof s.artUrl, r.artUrl);
    s.playing = r.playing ? 1 : 0;
    s.canSeek = r.len > 0 ? 1 : 0;
    s.posSec = r.pos; s.lenSec = r.len;
    s.playerVol = r.vol;
    s.masterVol = masterVol; s.masterMuted = masterMuted;
    s.notAllowed = r.notAllowed ? 1 : 0;
    s.seq.fetch_add(1);
}

// Music's cover (Spotify's is an address, fetched by the plugin): the picture's bytes, when the track changed
void musicArt(const Player& p, const std::string& key) {
    static std::string had;
    if (key == had) return;
    had = key;
    bool na = false;
    NSAppleEventDescriptor* d = runText(tellPrefix(p) + "get raw data of artwork 1 of current track", na);
    NSData* data = d ? [d data] : nil;
    xptm::Shared& s = *g_shm;
    s.seq.fetch_add(1);
    if (data && [data length] > 16 && [data length] <= (NSUInteger)xptm::kArtMax) { std::memcpy(s.art, [data bytes], [data length]); s.artLen = (int32_t)[data length]; }
    else s.artLen = 0;
    ++s.artSeq;
    s.seq.fetch_add(1);
}

void command(const xptm::Cmd& c, int which) {
    bool na = false;
    if (c.type == xptm::CMD_MASTER_VOL) { runText("set volume output volume " + std::to_string((int)(c.f * 100 + 0.5f)), na); return; }
    if (c.type == xptm::CMD_MASTER_MUTE) { runText(std::string("set volume output muted ") + (c.a ? "true" : "false"), na); return; }
    if (which < 0) return;
    const Player& p = g_players[which];
    std::string what;
    switch (c.type) {
    case xptm::CMD_MEDIA: what = c.a == 1 ? "playpause" : c.a == 2 ? "previous track" : c.a == 3 ? "next track" : c.a == 4 ? "play" : "pause"; break;
    case xptm::CMD_SEEK: { char b[64]; std::snprintf(b, sizeof b, "set player position to %.2f", c.f); what = b; break; }
    case xptm::CMD_PLAYER_VOL: what = "set sound volume to " + std::to_string((int)(c.f * 100 + 0.5f)); break;
    default: return;
    }
    runText(tellPrefix(p) + what, na);
}

std::string argValue(int argc, char** argv, const char* key) {
    const size_t n = std::strlen(key);
    for (int i = 1; i < argc; ++i) if (!std::strncmp(argv[i], key, n) && argv[i][n] == '=') return argv[i] + n + 1;
    return std::string();
}

} // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        const std::string parent = argValue(argc, argv, "--xptm-parent");
        if (parent.empty()) { std::fprintf(stderr, "XPTablet Media is started by XPTablet\n"); return 2; }
        const pid_t ppid = (pid_t)std::atol(parent.c_str());
        const std::string name = std::string("/") + xptm::shmName() + "_" + parent;
        const int fd = shm_open(name.c_str(), O_RDWR, 0600);
        if (fd < 0) return 3;
        void* mem = mmap(nullptr, sizeof(xptm::Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        if (mem == MAP_FAILED) return 4;
        g_shm = (xptm::Shared*)mem;
        if (g_shm->magic != xptm::kMagic || g_shm->version != xptm::kVersion) return 5;

        auto lastPoll = std::chrono::steady_clock::now() - std::chrono::seconds(5);
        auto lastMaster = lastPoll;
        float masterVol = -1; int masterMuted = -1;
        int which = -1;   // the player shown
        for (bool quit = false; !quit;) {
            @autoreleasepool {
                for (uint32_t r = g_shm->cmdRead.load(); r != g_shm->cmdWrite.load(std::memory_order_acquire); ++r) {
                    const xptm::Cmd c = g_shm->cmds[r % xptm::kCmds];
                    g_shm->cmdRead.store(r + 1, std::memory_order_release);
                    if (c.type == xptm::CMD_QUIT) quit = true;
                    else { command(c, which); lastPoll = std::chrono::steady_clock::now() - std::chrono::seconds(5); }   // (shown again at once)
                    if (c.type == xptm::CMD_MASTER_VOL || c.type == xptm::CMD_MASTER_MUTE) lastMaster = lastPoll;
                }
                const auto now = std::chrono::steady_clock::now();
                if (now - lastMaster > std::chrono::seconds(2)) {   // the computer's volume (no permission needed for it)
                    lastMaster = now;
                    bool na = false;
                    NSAppleEventDescriptor* d = runText("set v to get volume settings\nreturn {output volume of v, output muted of v}", na);
                    if (d && [d numberOfItems] >= 2) {
                        const double v = num(d, 1);
                        masterVol = v >= 0 ? (float)(v / 100.0) : -1.0f;
                        masterMuted = str(d, 2) == "true" ? 1 : 0;
                    }
                }
                if (now - lastPoll > std::chrono::milliseconds(700)) {
                    lastPoll = now;
                    Read best;
                    int bestIdx = -1;
                    for (int i = 0; i < 2; ++i) {
                        if (!running(g_players[i])) continue;
                        Read r = askPlayer(g_players[i]);
                        // the one playing; else the one last playing; else the first running
                        const bool better = bestIdx < 0 || (r.playing && !best.playing) || (!best.playing && !r.playing && i == g_last);
                        if (better) { best = r; bestIdx = i; }
                    }
                    if (bestIdx >= 0 && best.playing) g_last = bestIdx;
                    which = bestIdx;
                    if (bestIdx < 0) best = Read();
                    publish(best, masterVol, masterMuted);
                    if (bestIdx >= 0 && !g_players[bestIdx].spotify && !best.trackKey.empty() && !best.notAllowed) musicArt(g_players[bestIdx], best.trackKey);
                }
                g_shm->helperBeat.fetch_add(1);
                if (kill(ppid, 0) != 0) quit = true;   // X-Plane is gone
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
        }
        munmap(mem, sizeof(xptm::Shared));
    }
    return 0;
}
