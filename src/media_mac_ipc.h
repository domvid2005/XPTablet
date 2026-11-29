// macOS media controls: a small app of XPTablet's own ("XPTablet Media.app", src/media_helper_mac.mm) asks Spotify and Apple Music
// what they play and tells them to play, pause or skip (AppleScript, their public scripting). It is an app of its own so that
// macOS asks the user once whether *it* may control them (X-Plane itself is not allowed to send Apple events), started through
// Launch Services ("open") so that it answers for itself. It shares this block of memory with the plugin (src/media_mac.cpp).
#pragma once

#include <atomic>
#include <cstdint>

namespace xptm {

constexpr uint32_t kMagic = 0x5850544D;   // "XPTM"
constexpr uint32_t kVersion = 1;
constexpr int kCmds = 32;
constexpr int kArtMax = 4 << 20;          // the cover, as the player gives it (PNG / JPEG)

enum CmdType : int32_t {
    CMD_NONE,
    CMD_MEDIA,        // a: 1 play / pause, 2 previous, 3 next, 4 play, 5 pause
    CMD_SEEK,         // f: seconds
    CMD_PLAYER_VOL,   // f: 0..1
    CMD_MASTER_VOL,   // f: 0..1
    CMD_MASTER_MUTE,  // a: 1 muted
    CMD_QUIT
};
struct Cmd { int32_t type, a; float f; };

struct Shared {
    uint32_t magic, version;
    // ---- plugin -> helper
    std::atomic<uint32_t> cmdWrite, cmdRead;
    Cmd cmds[kCmds];
    std::atomic<uint32_t> parentBeat;   // counted up by the plugin while it runs
    // ---- helper -> plugin (written between seq odd and seq even: read again when it changed meanwhile)
    std::atomic<uint32_t> seq;
    std::atomic<uint32_t> helperBeat;   // counted up by the helper each round
    int32_t active;                     // a player is running
    char app[64], title[256], artist[256], album[256], artUrl[1024];
    int32_t playing, canSeek;
    double posSec, lenSec;              // -1 not known
    float playerVol, masterVol;         // 0..1; -1 not known
    int32_t masterMuted;                // -1 not known
    int32_t notAllowed;                 // 1: macOS did not let it control the player (Privacy & Security, Automation)
    uint32_t artSeq;                    // the cover changed
    int32_t artLen;
    uint8_t art[kArtMax];
};

inline const char* shmName() { return "XPTabletMedia"; }

} // namespace xptm
