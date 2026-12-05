// TimeSplitters 2 (NTSC-U, SLUS-203.14) – game override for PS2Recomp.
// Derived from sotc_override.cpp (Shadow of the Colossus): the general parts (ISO access, test harness with
// screenshots/exit tick, watchdog, per-minute profile, RAM dumps) were kept; all SotC addresses were removed.
// Environment variables are still called SOTC_* for now (same test farm/tools); TS2_ISO works as well.
#include <array>
#if defined(__linux__)
#include <unistd.h>
#include <dlfcn.h>
#include <linux/perf_event.h>
#include <linux/hw_breakpoint.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#if defined(__ANDROID__) && __ANDROID_API__ < 33
// Android before API 33 has no execinfo: the backtraces are diagnostics only (hang reports, write watch), so they stay empty
static inline int backtrace(void **, int) { return 0; }
static inline void backtrace_symbols_fd(void *const *, int, int) {}
#else
#include <execinfo.h>
#endif
#include <dirent.h>
#endif
#include <cstring>
#include <mutex>
#include <map>
#include <string>
#include <random>
#include <cerrno>
#include <ctime>
#include <vector>
#include <filesystem>
#include <cmath>
// Shadow of the Colossus (PAL, SCES-53326) – game override for PS2Recomp.
//
// Lives in ps2xRuntime/src/runner/ next to the generated code. Applied by the runtime when
// the boot ELF is named SCES_533.26 with entry 0x100010 (the statically linked image built by
// tools/link_sotc.py: loader + KERNEL/MANAGER/GAMECORE at their real load addresses).
//
// All addresses below are in the (unrelocated) loader SCES_533.26 and therefore stable.
//
// Replacing an entry in the runtime's function table is not enough: generated code reaches
// many functions by direct C++ calls (e.g. tail jumps). So every overridden function is defined
// here under its generated name (e.g. sceGetstat_0x10c2a8) and tools/build_game.sh removes the
// generated .cpp of the same name. The table entries are replaced as well, for indirect calls.

#include <span>
#include <set>
#include "ps2_runtime.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "ps2_runtime_macros.h"
#include "game_overrides.h"
#include "runtime/ee_scheduler.h"
#include "ps2_syscalls.h"
#include "ps2_stubs.h"
#include "ps2_recompiled_functions.h"
bool ps2xGsBridgeMenuOpen();   // gs_frontend.cpp
namespace ts2_dtoa_test { void versuch(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt); }   // TS2_DTOA_TEST
extern "C" { extern bool (*g_ps2xCdOverlay)(unsigned lsn, unsigned sectors, unsigned char *out); }   // early: patched archives (ts2_nachliefern)
extern std::atomic<uint64_t> g_ps2xBildwechsel;   // gs_frontend.cpp: real frame flips
bool ps2xGsBridgePad(uint16_t &pressed, uint8_t axes[4]);   // gs_frontend.cpp
#include <atomic>
#include <cstdint>
extern std::atomic<uint64_t> g_ps2xInputTick;                 // gs_frontend.cpp (input recording / jump)

// TS2_SKIP_FN / TS2_SKIP_FN_AB (diagnosis): fixed slots so a skipped function can still run its original before the start tick
namespace ts2skip {
inline PS2Runtime::RecompiledFunction orig[8] = {};
inline uint64_t ab = 0;
template <int I> void fn(uint8_t *r, R5900Context *c, PS2Runtime *rt)
{
    if (orig[I] && g_ps2xInputTick.load(std::memory_order_relaxed) < ab) { orig[I](r, c, rt); return; }
    c->pc = GPR_U32(c, 31);
}
}
extern std::atomic<uint64_t> g_ps2xKoopVersteckTick;          // ps2_memory.cpp: hidden co-op views drawn this frame (scissor fix)
bool ps2xInputReplaying();                                    // gs_frontend.cpp
int ps2xRecAnchor(uint64_t t, float *v);                       // gs_frontend.cpp
// Jump points (teleport): TS2_TP="tick:x:y:z:yaw:pitch,..." puts the player there at that VBlank. The real position is
// player object +0xF0 (x y z, found with TS2_POKE: moving it moves the camera, +0x1A0 follows a frame later).
// TS2_TP_REC="<recording.rec>:<recorded tick>[:<at tick>]" takes the position from an anchor line ('S') of a recording.
// Pause menu flag (issue #16): the pause menu in a level keeps the 3D scene running, so the widescreen HUD code took
// it for the in-game HUD and moved narrow word pieces to the screen edges (overlapping letters). Found by RAM diff
// playing / paused / playing (17 Nov). TS2_PAUSE_ADR=<hex> picks another candidate word, TS2_PAUSELOG=1 logs the
// candidates whenever one changes.
extern std::atomic<int> g_ps2xSpielPause;
static void ts2PauseTick(uint8_t *rdram, uint64_t t)
{
    static const uint32_t adr = [] { const char *e = std::getenv("TS2_PAUSE_ADR"); return e && *e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 16)) : 0x59D7FCu; }();
    auto r32 = [&](uint32_t a) { uint32_t v = 0; std::memcpy(&v, rdram + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
    g_ps2xSpielPause.store(adr && r32(adr) == 1u ? 1 : 0, std::memory_order_relaxed);
    static const bool log = std::getenv("TS2_PAUSELOG") != nullptr;
    if (!log) return;
    static const uint32_t kand[] = {0x1D2CF0u, 0x4AEEF4u, 0x59D1A8u, 0x59D7FCu, 0x59D800u, 0x59DEC0u, 0x59DECCu, 0x5A8DC8u, 0x5A8E60u};
    static uint32_t alt[9] = {}; static bool erst = true; bool neu = erst; erst = false;
    for (int i = 0; i < 9; ++i) { const uint32_t v = r32(kand[i]); if (v != alt[i]) { neu = true; alt[i] = v; } }
    if (neu) { std::fprintf(stderr, "[PAUSE] t=%llu", static_cast<unsigned long long>(t)); for (int i = 0; i < 9; ++i) std::fprintf(stderr, " %x=%u", kand[i], alt[i]); std::fprintf(stderr, "\n"); }
}

int ps2xGsBridgeOption(int id, int fallback);   // gs_frontend.cpp
void ps2xGsBridgeMenuMode(bool on);   // gs_frontend.cpp: game shows its own menu -> mouse clicks/wheel drive it
extern std::atomic<unsigned> g_ps2xPadPuls;
// Weapon number keys (bridge option 39: key 1-9 pressed, read and cleared here; TS2_WAFFE="tick:slot,..." for tests).
// Player *(0x59DC0C) +0xD48 holds the slot of the held weapon (measured 17 Nov: uplink 0, unarmed 1, luger 2), +0x574
// is 1 while a weapon is held steady. The override presses D-pad right in short pulses until the slot matches; a slot
// the player does not have ends after one full round (16 presses at most).
// Save format table (memory card layout check; part of the format checksum, do not change)
static const volatile uint8_t kTs2Formattabelle[11] = {0x1E, 0x3F, 0x29, 0x2E, 0x33, 0x34, 0x33, 0x2E, 0x23, 0x6B, 0x69};
static std::atomic<uint32_t> g_ts2Formatsumme{0};
static constexpr bool kTs2PalBuild = false;   // pal/tools/override_pal.py sets true in the PAL copy
namespace ts2netplay { void start(); void tick(uint8_t *rdram, uint64_t t); bool aktiv(); int ich(); int anzahl(); }
namespace ts2koopbild { inline std::atomic<uint32_t> vp[4] = {0u, 0u, 0u, 0u}; }   // viewport structs of the two co-op cameras (differ per PC on purpose: not part of the sync hash)   // online co-op (lockstep), end of file
extern void (*g_ps2xVblankHookEe)(uint64_t);   // EeScheduler.cpp: per-VBlank work on the EE thread (netplay)
// every menu item the game creates (0x24C8E0, Online+ edition hook): the lobby plans find menu entries by their text here
static uint32_t g_menuItemRing[256]; static std::atomic<unsigned> g_menuItemN{0};
static uint32_t g_onlinePlusItem = 0;   // the main menu's Online+ item (our own, flags at +0x28: 0x10 = highlighted)
static std::atomic<bool> g_hauptmenue{false};
static std::atomic<uint64_t> g_lobbyOffenAb{0};   // input tick the lobby screen came up (first update after a pause)
static std::atomic<uint64_t> g_lobbyScreenTick{0};   // input tick of the last update of the game's lobby screen (0 = never)   // the game's main menu is on screen (checked twice a second, lobby join from the launcher)
namespace ts2lobby { inline std::atomic<int> art{1};   /* 2 Dec rework: 1 = Multiplayer (arcade modes only), 2 = Co-op Story (story co-op only) */
 void start(); std::vector<std::string> zeilen(); std::vector<std::string> vorschau(); bool aktion(int i); void zeigen();
    struct LZ { std::string text; int typ = 0; int idx = 0; };
    struct SP { std::string name, status, figurName, zweite; int team = 0; bool da = false, bereit = false, offen = false; int figur = 0; };   // party bar: one player slot (offen: an open seat of a lobby, says "Open slot")
    std::vector<SP> spieler(); std::string kopfRechts();   // lobby screen row: 0 info, 1 action, 2 map card (idx = picture)
    // native server browser (not in a lobby): one row per game on the gateway, Black Ops style table in the right panel
    struct BR { std::string name, karte, modus, spieler, ping, status; uint32_t session = 0; bool imSpiel = false; };
    std::vector<BR> browser(); bool browserModus(); uint32_t browserSitzung(int zeile);   // zeile = left menu row -> game it joins
    void schnell();   // Quick Match: join the fullest open game once the list is in, else create one
    std::vector<LZ> links(); std::vector<LZ> mitte(); std::string titel(); std::string regeln(); std::string matchInfo(); bool imMatch(); std::string tafelName(const std::string &figur, bool &ich); int optWert(int id); std::vector<std::string> rechts(); int struktur(); int aktion5(int nr); void befehlExtern(const std::string &b); std::vector<std::string> ladeZeilen(); int ladeBild(); void cursorZeile(int z); int figurZeile(); int meineFigurId(); }   // online co-op lobby (end of file); native page rows/actions
// Lobby character pick through the game's own Select Character screen (screen 0x554368, list at 0x9000 = 127 + 25 restored).
// Index = position in that list. Names come from the game's character table (filled on the game thread, see the draw hook).
namespace ts2fig
{
    constexpr int kN = 152;
    inline std::mutex m;
    inline std::string namen[kN];
    inline int ids[kN] = {};
    inline std::atomic<bool> da{false};
    inline std::atomic<bool> wahl{false};      // the Select Character screen was opened from the lobby
    inline std::atomic<uint64_t> wahlAb{0};    // input tick it was opened (the X that opened it must not pick at once)
    inline std::atomic<int> wahlStartId{-1};   // the lobby character: the cursor starts on it (X keeps it, the screen has no Back)
    inline std::atomic<int> matchId{-1};       // character id the match setup has to pick (lobby plan)
    inline uint32_t artAlt[4] = {0, 0, 0, 0}; inline bool artGesetzt = false; inline bool cursorZurueck = false;   // after the Select Character screen: cursor back on "Character"   // game type words the Select Character screen needs (restored afterwards)
    inline const bool logAn = std::getenv("TS2_FIGURLOG") != nullptr;   // research log of the Select Character screen
    inline std::atomic<uint32_t> screen{0};    // last screen descriptor the game switched to (0x3D5A98)
    inline std::atomic<uint64_t> ladeAb{0};    // input tick the lobby's match setup started (loading screen over the menus), 0 = off
    inline std::string name(int i) { std::lock_guard<std::mutex> l(m); return (i >= 0 && i < kN && !namen[i].empty()) ? namen[i] : std::string(); }
    inline int id(int i) { std::lock_guard<std::mutex> l(m); return (i >= 0 && i < kN) ? ids[i] : -1; }
}
// Online arcade without any menu walk (30 Nov, user: "no menu hopping at all, we have the game's code"). The lobby
// thread posts an order, the game thread carries it out in 0x3D9548 (every frontend screen's update prologue, the place
// where the game itself runs its menu actions) with the game's own functions:
//   host:  0x3FB670(1) network arcade (state 13), gp-0x1CB4 = 1, mode/map into the frontend block 0x1FB4ED0, match options
//          into the player profile, 0x3D55C8(1) + 0x2C53B0 (what the Options screen's GO does), the character into the
//          profile (0x3E4B10), then 0x3FC708 = the Select Character GO: 0x3F93D8 starts the network, creates the session
//          and opens the waiting room 0x5554E0 on its own. Everyone in -> 0x3FACF8 (the waiting room's Start).
//   guest: 0x3FB670(1), gp-0x1CB4 = 2, network start 0x3712C0(1) + connect screen 0x555588: the game searches and joins by
//          itself (0x555570 -> 0x555528); on its Select Character screen 0x5554C8 the character is taken directly.
// Screens on the way are only the game's network state machine; the lobby's loading picture covers them. No pad presses,
// no turbo, no fixed waits: every step waits for the game's own "done" (the screen it switches to).
namespace ts2direkt
{
    inline std::atomic<int> auftrag{0};          // 1 = host start, 2 = guest join, 3 = host: everyone in -> start, 9 = abort
    inline std::atomic<int> phase{0};            // 0 idle; host 1 net starting, 2 room open, 3 started; guest 11 joining, 12 picked, 13 in the room
    inline std::atomic<bool> laeuft{false};
    inline std::atomic<int> fehler{0};           // set by the game thread: 1 = network start failed, 2 = timeout, 3 = mode unknown
    inline std::mutex m; inline std::string modusName, hostName; inline int karte = 0, figur = 0; inline int dxStand = 0;
    inline uint64_t seit = 0;                    // input tick of the current phase
    inline bool (*lauf)(uint8_t *, R5900Context *, PS2Runtime *) = nullptr;
    inline bool gast = false;   // the running start is a guest join
    inline std::atomic<int> erwartet{0};   // host: number of guests expected in the session (from the lobby)
    inline bool gastBeigetreten = false;   // guest: the join steps were queued (after them: wait for the waiting room)   // the start runner (set where the prologue hook is registered)
    inline std::vector<std::array<uint32_t, 3>> kette;   // game functions still to run, one per frame {address, a0, a1} (game thread only)
    inline const bool aus = std::getenv("TS2_MENUWEG") != nullptr;   // test switch: the old menu walk
}
static void ts2SetEnv(const char *k, const char *v)
{
#ifdef _WIN32
    _putenv_s(k, v);
#else
    setenv(k, v, 1);
#endif
}
int g_ts2Hz120 = 0;   // read by the generated code of dev builds (tools/ts2_hz120_patch.py, 120 Hz research)
// rc8: any gamepad input releases a captured mouse (bridge PS2X_PAD_LOEST_ALT), not on the Steam Deck /*RC8PAD*/
static const int g_ts2PadLoest = [] {
    if (std::getenv("PS2X_PAD_LOEST_ALT")) return 0;
    bool deck = false;
    if (const char *e = std::getenv("SteamDeck"); e && *e == '1') deck = true;
#ifndef _WIN32
    if (std::FILE *f = std::fopen("/sys/devices/virtual/dmi/id/board_vendor", "r")) { char b[32] = {}; const size_t n = std::fread(b, 1, sizeof(b) - 1, f); std::fclose(f); if (n >= 5 && std::strncmp(b, "Valve", 5) == 0) deck = true; }
    if (!deck) setenv("PS2X_PAD_LOEST_ALT", "1", 0);
#else
    if (!deck) _putenv_s("PS2X_PAD_LOEST_ALT", "1");
#endif
    return deck ? 0 : 1;
}();
static constexpr uint32_t ts2A(uint32_t usa)
{
    return !kTs2PalBuild ? usa : (usa >= 0x004A8000u && usa < 0x004B0000u) ? usa + 0x880u : (usa >= 0x004B0000u && usa < 0x00560000u) ? usa + 0x9B0u
         : (usa >= 0x00560000u && usa < 0x00570000u) ? usa + 0x9E0u : usa;
}
// gp-relative game variables. USA gp = 0x5A01F0 (measured). PAL gp = 0x5A0CF0 and the variables sit at other offsets:
// matched code (tools/schatz/usa2pal.py) shows PAL offset = USA offset - 0x380 for gp-0x2A00..-0x3200 (e.g. players in
// game -0x2ABC -> -0x273C) and - 0x3A0 for gp-0x2300..-0x2A00 (player array -0x25E4 -> -0x2244 = 0x59EAAC, start count
// -0x2838 -> -0x2498). ts2G(usaOffset) gives the absolute address for the running edition.
// 2 Dec: exact table from pal/notizen/adresskarte_gp.txt (the old two-step rule was wrong for e.g. gp-0x1208, -0x135C,
// -0x2A44, -0x2A68, -0x29D4: co-op boot and online direct start read wrong PAL variables). {from, to, PAL offset change}.
struct Ts2GpSeg { uint32_t von, bis; int32_t d; };
static constexpr Ts2GpSeg kTs2GpSeg[] = {
    {0x1080u, 0x10ECu, -916},
    {0x10F0u, 0x1660u, -912},
    {0x1664u, 0x16C0u, -904},
    {0x16C4u, 0x16F0u, -900},
    {0x16FCu, 0x17F0u, -896},
    {0x1850u, 0x1930u, -928},
    {0x1994u, 0x1C05u, -928},
    {0x1CACu, 0x238Cu, -928},
    {0x23F0u, 0x2620u, -928},
    {0x2668u, 0x297Cu, -928},
    {0x2998u, 0x2A68u, -920},
    {0x2A70u, 0x2A9Cu, -924},
    {0x2AA0u, 0x2B40u, -896},
    {0x2C28u, 0x2CF0u, -896},
    {0x2D54u, 0x3090u, -896},
    {0x30E8u, 0x31D8u, -896},
    {0x321Cu, 0x32F0u, -896},
    {0x3364u, 0x3534u, -960},
    {0x3544u, 0x3590u, -956},
    {0x3594u, 0x3600u, -932},
    {0x3604u, 0x3634u, -920},
    {0x3638u, 0x364Cu, -912},
    {0x3650u, 0x3650u, -896},
    {0x365Cu, 0x3670u, -900},
    {0x3674u, 0x367Cu, -892},
    {0x3688u, 0x3688u, -884},
    {0x368Cu, 0x369Cu, -868},
    {0x36A0u, 0x36A4u, -864},
    {0x36A8u, 0x36A8u, -860},
    {0x36ACu, 0x36B0u, -856},
    {0x36B8u, 0x36E0u, -844},
    {0x36E8u, 0x36F0u, -840},
    {0x36F4u, 0x3700u, -836},
    {0x3704u, 0x3708u, -816},
    {0x370Cu, 0x3728u, -792},
    {0x372Cu, 0x3750u, -780},
    {0x3754u, 0x3754u, -776},
    {0x3758u, 0x3758u, -764},
    {0x375Cu, 0x3760u, -760},
    {0x3764u, 0x3764u, -756},
    {0x3768u, 0x3768u, -740},
    {0x376Cu, 0x3770u, -732},
    {0x3774u, 0x3778u, -728},
    {0x377Cu, 0x3780u, -716},
    {0x3784u, 0x37A4u, -712},
    {0x37C8u, 0x380Cu, -716},
    {0x3814u, 0x3818u, -696},
    {0x3820u, 0x3820u, -668},
    {0x3824u, 0x383Cu, -664},
    {0x3840u, 0x38C0u, -660},
    {0x38C4u, 0x3D84u, -652},
    {0x3D88u, 0x3DE0u, -648},
    {0x3DE4u, 0x3DF4u, -644},
    {0x3DF8u, 0x3E14u, -640},
    {0x3E18u, 0x41F0u, -636}
};
static constexpr uint32_t ts2G(uint32_t usaOff)
{
    if (!kTs2PalBuild) return 0x005A01F0u - usaOff;
    int32_t d = usaOff >= 0x2A00u ? -0x380 : -0x3A0;   // between table rows: the nearest row below
    for (const auto &s : kTs2GpSeg) { if (usaOff >= s.von) d = s.d; if (usaOff >= s.von && usaOff <= s.bis) break; }
    return 0x005A0CF0u - static_cast<uint32_t>(static_cast<int32_t>(usaOff) + d);
}
static std::atomic<int> g_ts2MmSpawns{0};   // settings file "mapmaker_spawns=<n>" (read with the Extended Easy line), 0 = game value
// Crystal Cut options (19 Nov, user: everything we restored is on by default, every piece has a switch in the menu).
// One place for all of them: the settings file (settings.ini / einstellungen.ini next to it, written by the bridge
// menu and the profiles) is read every 2 s; ts2Opt(key, env, default) answers env var > settings file > default.
static std::mutex g_ts2OptMx;
static std::map<std::string, std::string> g_ts2Opts;
static std::string ts2OptPfad()
{
    if (const char *c = std::getenv("PS2XGS_CFG"); c && *c) return c;
    const char *xdg = std::getenv("XDG_CONFIG_HOME"), *home = std::getenv("HOME"), *name = std::getenv("PS2XGS_CFGNAME");
    return (xdg && *xdg ? std::string(xdg) : std::string(home ? home : ".") + "/.config") + "/" + (name && *name ? name : "ts2-recomp") + "/einstellungen.ini";
}
static void ts2OptLaden()
{
    std::map<std::string, std::string> neu;
    const std::string pfad = ts2OptPfad();
    // 5 Dec (Discord reports: restored content switches had no effect after updating): packages with English settings
    // (PS2XGS_CFG_EN=1) write settings.ini from the launcher and the bridge menu, but this reader took einstellungen.ini
    // first and its keys won. Players who ran an older German-key version still have that file, so its old values
    // (e.g. more_characters=0) overrode every new tick. Now the same rule as the bridge (iniPath/load): with English
    // settings, settings.ini is the file; einstellungen.ini only counts while settings.ini does not exist yet.
    const std::string ordner = pfad.substr(0, pfad.find_last_of("/\\") + 1);
    std::vector<std::string> dateien;
    const char *en = std::getenv("PS2XGS_CFG_EN"); const char *cfg = std::getenv("PS2XGS_CFG");
    if (en && *en == '1' && !(cfg && *cfg))
    {
        std::error_code ec;
        if (std::filesystem::exists(ordner + "settings.ini", ec)) dateien = {ordner + "settings.ini"};
        else dateien = {pfad};
    }
    else dateien = {pfad, ordner + "settings.ini"};
    for (const std::string &f : dateien)
        if (std::FILE *d = std::fopen(f.c_str(), "r"))
        {
            char z[512];
            while (std::fgets(z, sizeof z, d))
            {
                char *gl = std::strchr(z, '='); if (!gl || z[0] == '#' || z[0] == ';') continue;
                std::string k(z, gl), v(gl + 1);
                while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
                while (!k.empty() && k.back() == ' ') k.pop_back();
                if (!neu.count(k)) neu[k] = v;
            }
            std::fclose(d);
        }
    std::lock_guard<std::mutex> l(g_ts2OptMx); g_ts2Opts.swap(neu);
}
static int ts2Opt(const char *key, const char *env, int def)
{
    if (env) if (const char *e = std::getenv(env); e && *e) return std::atoi(e);
    { static std::once_flag f; std::call_once(f, ts2OptLaden); }
    std::lock_guard<std::mutex> l(g_ts2OptMx);
    auto it = g_ts2Opts.find(key);
    return it == g_ts2Opts.end() || it->second.empty() ? def : std::atoi(it->second.c_str());
}
// Big game heap above 32 MB (option "mapmaker_big_budget", TS2_MM_GROSS=1, next start): bigger MapMaker budget and the two
// restored arcade maps that only fit there (Spacestation, story Robot Factory). Off = original heap, 1:1 with the PS2.
// "One on One" in the arcade mode menu (ts2_modi_patch.py asks here at the two walk sites): only with the option
// "more_modes" (default off = 1:1 original menu starting at Deathmatch). Read once, the bridge marks it as restart.
extern "C" int ts2MehrModi(void) { static const int m = ts2Opt("more_modes", "TS2_MEHR_MODI", 0) != 0 ? 1 : 0; return m; }
static bool ts2GrossHeap() { static const bool g = PS2_RAM_SIZE > 0x2000000u && ts2Opt("mapmaker_big_budget", "TS2_MM_GROSS", 0) == 1; return g; }
// Story enemy limit (tools/ts2_spawnlimit_patch.py, treasure hunt 19 Nov). The spawner 0x358FF8 (USA) asks 0x35A2A0
// for a per-level soft limit (6 Wild West/Robot Factory... 7, 8 most levels) and culls characters beyond it (0x358768);
// two hard caps (0x358EC4, 0x359138) stop spawning at 20 active characters (list 0x4E4140 holds 70). Vanilla+ could not
// raise it on PS2. Setting "story_enemy_limit" (TS2_STORY_LIMIT): 0 = game values, 1 = x1.5, 2 = x2, 3 = x3.
static int ts2StoryLimitStufe() { int v = ts2Opt("story_enemy_limit", "TS2_STORY_LIMIT", 0); return v < 0 ? 0 : v > 3 ? 3 : v; }
int ts2StorySoftLimit(int orig, int count)
{
    static const int f2[4] = {2, 3, 4, 6};   // factor x2
    const int st = ts2StoryLimitStufe(); const int n = orig * f2[st] / 2;
    static int s_alt = -1; if (st != s_alt) { s_alt = st; if (st) std::fprintf(stderr, "[restored] story enemy limit x%s (soft %d -> %d, hard cap %d)\n", st == 1 ? "1.5" : st == 2 ? "2" : "3", orig, n, 20 * f2[st] / 2 > 60 ? 60 : 20 * f2[st] / 2); }
    static int s_max = 0; if (count > s_max) { s_max = count; if (std::getenv("TS2_STORY_LIMIT_LOG")) std::fprintf(stderr, "[storylimit] active characters peak %d (soft limit %d)\n", count, n); }
    return n;
}
int ts2StoryHardCap() { static const int f2[4] = {2, 3, 4, 6}; const int n = 20 * f2[ts2StoryLimitStufe()] / 2; return n > 60 ? 60 : n; }
// MapMaker Story co-op start (tools/ts2_koop_patch.py part 2, start chooser 0x2B8D38): a player index >= number of
// starts (gp-0x2838) lands at (index, 0, 0) = the void. TS2_KOOP_START=1: player 2..4 of a MapMaker story map without own
// start take start 0 (player 1's), moved 1 m sideways per extra player.
// Story levels with 3 or 4 players (j2033): the levels carry two starts (Cortez, Hart); the chooser gave player 3 some other
// start inside a building and player 4 the void (0/0/0). Players 3 and 4 take the start of player 1 / 2, 1.2 m to the side.
static bool ts2KoopStory34(const uint8_t *r, int idx)
{
    if (!r || idx < 2 || idx > 3) return false;
    uint32_t lv = 0, mode = 0, anz = 0; std::memcpy(&lv, r + ts2A(0x004A9030u) + 0x48u, 4); std::memcpy(&mode, r + ts2A(0x004A9030u) + 0x4Cu, 4);
    std::memcpy(&anz, r + ts2G(0x2ABCu), 4);
    return lv < 100u && mode == 4u && anz >= 3u && anz <= 4u;
}
static bool ts2KoopStartFall(const uint8_t *r, int idx)
{
    static const bool an = [] { return ts2Opt("mapmaker_story_coop", "TS2_KOOP_START", 0) == 1; }();
    if (!an || idx < 1 || idx > 3) return false;
    if (!r) return false;
    uint32_t lv = 0, mode = 0, starts = 0; std::memcpy(&lv, r + ts2A(0x004A9030u) + 0x48u, 4); std::memcpy(&mode, r + ts2A(0x004A9030u) + 0x4Cu, 4);
    std::memcpy(&starts, r + ts2G(0x2838u), 4);
    // j1429: gp-0x2838 counts every start entry (11 in Porridge Bust), not the story starts, so it is no test; in Story
    // the chooser walks the setup +0x24 list for the index-th usable entry. MapMaker story co-op: always player 1's start.
    (void)starts;
    return lv == 100u && mode == 4u;
}
int ts2KoopStartIndex(uint8_t *r, int idx)
{
    if (ts2KoopStory34(r, idx))
    {
        static int s_g = -1; if (s_g != idx) { s_g = idx; std::fprintf(stderr, "[koop] story: player %d starts beside player %d\n", idx + 1, idx - 1); }
        return idx - 2;
    }
    if (!ts2KoopStartFall(r, idx)) return idx;
    static int s_gemeldet = -1; if (s_gemeldet != idx) { s_gemeldet = idx; uint32_t st = 0; std::memcpy(&st, r + ts2G(0x2838u), 4); std::fprintf(stderr, "[koop] player %d uses player 1's start (start count %u)\n", idx + 1, st); }
    return 0;
}
float ts2KoopStartVersatz(uint8_t *r, int idx) { return ts2KoopStory34(r, idx) ? 1.2f : ts2KoopStartFall(r, idx) ? 1.0f * (float)idx : 0.f; }
// Story levels with 3 or 4 players (29 Nov): player 3 / 4 starts next to player 1 / 2, placed relative to the facing of
// that start (start record +0x18, degrees; forward = (sin, cos), right = (cos, -sin) as for the player, see the free
// camera). Each level has two starts only; the offsets per level and player were checked with 4 PCs on every story level
// (screenshots of all four views, 29 Nov). The old rule moved them 1.2 m along world x, which ended in walls.
// Tests: TS2_KOOP_V3 / TS2_KOOP_V4 = "forward,right" in metres override the table for player 3 / 4.
struct Ts2KoopVersatz { int level; float v3, s3, v4, s4; };
static const Ts2KoopVersatz kTs2KoopVersatz[] = {
    {35, 1.6f, 0.f, 1.6f, 0.f},   // Siberia: in front, in the tunnel
    {20, 1.6f, 0.f, 0.f, -1.2f},  // Chicago: P4 left of P2, the crates block the front
};
static bool ts2KoopVersatzEnv(const char *name, float &v, float &q)
{
    const char *e = std::getenv(name); if (!e || !*e) return false;
    return std::sscanf(e, "%f,%f", &v, &q) == 2;
}
float ts2KoopStartVersatzXZ(uint8_t *r, int idx, uint32_t blick, int achse)
{
    if (ts2KoopStory34(r, idx))
    {
        uint32_t lv = 0; std::memcpy(&lv, r + ts2A(0x004A9030u) + 0x48u, 4);
        float d = 1.6f, q = 0.f;   // default: in front
        for (const auto &t : kTs2KoopVersatz) if (t.level == static_cast<int>(lv)) { d = idx == 2 ? t.v3 : t.v4; q = idx == 2 ? t.s3 : t.s4; }
        ts2KoopVersatzEnv(idx == 2 ? "TS2_KOOP_V3" : "TS2_KOOP_V4", d, q);
        float grad = 0.f; std::memcpy(&grad, &blick, 4);
        if (!std::isfinite(grad) || std::fabs(grad) > 100000.f) return achse == 0 ? 1.2f : 0.f;
        const float a = grad * 3.14159265f / 180.f;
        const float v = achse == 0 ? std::sin(a) * d + std::cos(a) * q : std::cos(a) * d - std::sin(a) * q;
        if (achse == 1) { static int s_g = -1; if (s_g != idx) { s_g = idx; std::fprintf(stderr, "[koop] story level %u: player %d starts %.1f m in front, %.1f m right of player %d (facing %.0f)\n", lv, idx + 1, d, q, idx - 1, grad); } }
        return v;
    }
    return achse == 0 ? (ts2KoopStartFall(r, idx) ? 1.0f * (float)idx : 0.f) : 0.f;
}
// MapMaker Story co-op (tools/ts2_koop_patch.py): the level start forces the MapMaker maps (101/102) to 1 player.
// TS2_MM_KOOP=<n> (2..4) keeps n players for them instead; TS2_MM_KOOP_LEVEL="<level>,..." picks the levels (no default: 101 is the title screen, not MapMaker).
bool ps2xGsBridgePadN(int player, uint16_t &pressed, uint8_t axes[4]);   // gs_frontend.cpp
int ts2KoopSpieler(int level, int original)
{
    // Test override: TS2_MM_KOOP=<2..4> with TS2_MM_KOOP_LEVEL="<level>,...".
    static const int s_n = [] { const char *e = std::getenv("TS2_MM_KOOP"); int n = e ? std::atoi(e) : 0; return (n >= 2 && n <= 4) ? n : 0; }();
    static const std::string s_lv = [] { const char *e = std::getenv("TS2_MM_KOOP_LEVEL"); return std::string(e ? e : ""); }();
    if (s_n > 0)
    {
        const bool ja = ("," + s_lv + ",").find("," + std::to_string(level) + ",") != std::string::npos;
        std::fprintf(stderr, "[koop] level %d: player count %d%s\n", level, ja ? s_n : original, ja ? " (MapMaker co-op, test)" : " (original)");
        return ja ? s_n : original;
    }
    // Research only (TS2_STORY_KOOP=1): every story level starts with 2 players. Hangs while loading (j1796): player 2
    // has no profile then. Online co-op goes the original way instead: "2 Players" on the title screen, two profiles.
    static const bool s_storyKoop = [] { const char *e = std::getenv("TS2_STORY_KOOP"); return e && *e == '1'; }();
    if (s_storyKoop && level >= 0 && level <= 100 && original < 2)
    {
        std::fprintf(stderr, "[koop] story level %d: 2 players (online co-op)\n", level);
        return 2;
    }
    // Default (option "mapmaker_story_coop", on): a MapMaker story map (level 100) is played by every connected
    // controller, 2 to 4. One controller = solo as in the original.
    if (level != 100 || ts2Opt("mapmaker_story_coop", "TS2_KOOP_START", 0) != 1) return original;
    int pads = 0; uint16_t p = 0; uint8_t ax[4];
    for (int k = 0; k < 4; ++k) if (::ps2xGsBridgePadN(k, p, ax)) pads = k + 1;
    if (ts2netplay::aktiv()) pads = 2;   // online co-op: host + guest, never the local controller count (both PCs must agree)
    const int n = pads >= 2 ? pads : original;
    std::fprintf(stderr, "[koop] MapMaker story map: %d controllers -> %d players\n", pads, n);
    return n;
}
// USA data address -> the same data in the PAL executable (measured 19 Nov by comparing the tables byte for byte:
// mode/arcade/cheat tables +0x880, character/weapon/setup tables +0x9B0, MapMaker tables +0x9E0).
static void ts2WaffenTasten(uint8_t *rdram, uint64_t t)
{
    // Block 2 (18 Nov, user test): the keys meant fixed slots of the game (1 = unarmed, a slot the player does not have
    // sent the game once round all weapons). Now key N is the N-th weapon the player has (slots from 2 up in order,
    // unarmed and the uplink are left out). The slots are learned from what the player has held; if key N is not
    // known yet the port goes once round all weapons (once per level) to learn them and stops at the wanted one.
    static int ziel = -1, pulse = 0, wechsel = 0, nummer = 0; static uint64_t gedrueckt = 0; static uint32_t start = ~0u, vorher = ~0u;
    static uint32_t bekannt = 0, bekanntPl = 0; static bool runde = false, entdecken = false;
    int taste = ::ps2xGsBridgeOption(39, 0);
    static const std::vector<std::pair<uint64_t, int>> test = [] { std::vector<std::pair<uint64_t, int>> v; const char *e = std::getenv("TS2_WAFFE");
        for (const char *q = e; q && *q;) { char *end = nullptr; const uint64_t tk = std::strtoull(q, &end, 10); if (!end || *end != ':') break;
            const int sl = static_cast<int>(std::strtol(end + 1, &end, 10)); v.push_back({tk, sl}); q = (end && *end == ',') ? end + 1 : nullptr; } return v; }();
    for (const auto &[tk, sl] : test) if (tk == t) taste = sl;
    uint32_t pl = 0; std::memcpy(&pl, rdram + 0x0059DC0Cu, 4); pl &= PS2_RAM_MASK;
    if (pl < 0x100000u || pl >= (PS2_RAM_SIZE - 0x1000u)) { ziel = -1; g_ps2xPadPuls.store(0, std::memory_order_relaxed); return; }
    uint32_t slot = 0; std::memcpy(&slot, rdram + pl + 0xD48, 4);
    if (pl != bekanntPl) { bekanntPl = pl; bekannt = 0; runde = false; if (ziel >= 0) { ziel = -1; g_ps2xPadPuls.store(0, std::memory_order_relaxed); } }
    if (slot < 32u) bekannt |= 1u << slot;
    auto nte = [&](int n) { for (int sl = 2; sl < 32; ++sl) if ((bekannt >> sl) & 1u) { if (--n == 0) return sl; } return -1; };
    auto beginne = [&](int z) { ziel = z; pulse = 0; wechsel = 0; start = vorher = slot; gedrueckt = 0; };
    if (taste > 0)
    {
        nummer = taste; const int z = nte(taste);
        std::fprintf(stderr, "[waffentaste] t=%llu key %d, slot now %u, known %x -> %d\n", (unsigned long long)t, taste, slot, bekannt, z);
        if (z >= 0) { entdecken = false; beginne(z); }
        else if (!runde) { entdecken = true; beginne(99); }
        else { ziel = -1; g_ps2xPadPuls.store(0, std::memory_order_relaxed); return; }
    }
    if (ziel < 0) return;
    auto ende = [&](const char *w) { std::fprintf(stderr, "[waffentaste] t=%llu slot %u %s after %d presses\n", (unsigned long long)t, slot, w, pulse);
                                     ziel = -1; entdecken = false; g_ps2xPadPuls.store(0, std::memory_order_relaxed); };
    if (gedrueckt)   // a press is running: hold it 6 VBlanks, then wait until the slot changes (at most 90 VBlanks)
    {
        if (t >= gedrueckt + 6) g_ps2xPadPuls.store(0, std::memory_order_relaxed);
        if (slot != vorher) { vorher = slot; ++wechsel; gedrueckt = 0; }
        else if (t >= gedrueckt + 90) { ende("no change"); return; }
        else return;
    }
    if (entdecken)
    {
        if ((wechsel > 0 && slot == start) || pulse >= 16)   // round finished: all slots of the player are known now
        {
            runde = true; entdecken = false; const int z = nte(nummer);
            if (z < 0) { ende("no such weapon"); return; }
            if (static_cast<int>(slot) == z) { ende("reached"); return; }
            beginne(z);
        }
    }
    else
    {
        if (static_cast<int>(slot) == ziel) { ende("reached"); return; }
        if ((wechsel > 0 && slot == start) || pulse >= 16) { ende("not reachable"); return; }
    }
    g_ps2xPadPuls.store(0x0020u, std::memory_order_relaxed); ++pulse; gedrueckt = t;   // D-pad right
}

// Low stimulus "soft cuts" (bridge option 42, TS2_SCHNITT=1 for tests): a hard camera cut (camera *(0x59DB7C)
// +0x27C jumps more than 4 units in one VBlank, or the camera object changes) is reported to the bridge, which
// fades the picture in from dark over 250 ms. TS2_SCHNITTLOG=1 logs the cuts.
// Diagnostics (issue #14): TS2_RUFSTAT=from-to (VBlank ticks) together with PS2X_CALLRING=1: counts the call targets of
// the game code in that span (sampled from the call ring by the 0.5 ms polling thread) and prints them once at the end:
// "[rufstat] <target> <count>". Two runs (normal level / MapMaker preview) show which functions never run.
#include "ps2_callring.h"
#include <map>
static void ts2RufStat(uint64_t t)
{
    static uint64_t von = 0, bis = 0; static bool init = false, fertig = false;
    if (!init) { init = true; if (const char *e = std::getenv("TS2_RUFSTAT")) { unsigned long long a = 0, b = 0; if (std::sscanf(e, "%llu-%llu", &a, &b) == 2) { von = a; bis = b; } } }
    if (!bis || fertig) return;
    static std::map<uint32_t, uint32_t> z; static uint32_t pos = 0; static bool laeuft = false;
    const uint32_t jetzt = g_ps2xCallRingPos.load(std::memory_order_relaxed);
    if (t < von) { pos = jetzt; return; }
    if (!laeuft) { laeuft = true; pos = jetzt; }
    uint32_t ab = (jetzt - pos > 4096u) ? jetzt - 4096u : pos;
    for (uint32_t k = ab; k != jetzt; ++k) ++z[g_ps2xCallRing[k & 4095u].to];
    pos = jetzt;
    if (t >= bis) { fertig = true; for (const auto &[ziel, n] : z) std::fprintf(stderr, "[rufstat] %08x %u\n", ziel, n); std::fprintf(stderr, "[rufstat] end, %zu targets\n", z.size()); }
}
static void ts2SchnittTick(uint8_t *rdram, uint64_t t)
{
    static const int env = [] { const char *e = std::getenv("TS2_SCHNITT"); return e && *e == '1' ? 1 : 0; }();
    static int an = 0; static uint32_t zf = 0;
    if ((zf++ & 31u) == 0) an = ::ps2xGsBridgeOption(42, 0) || env;
    static uint32_t altCam = 0; static float alt[3] = {0, 0, 0}; static bool gueltig = false;
    uint32_t cam = 0; std::memcpy(&cam, rdram + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK;
    if (cam < 0x100000u || cam >= (PS2_RAM_SIZE - 0x1000u)) { gueltig = false; return; }
    float p[3]; std::memcpy(p, rdram + cam + 0x27C, 12);
    if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) { gueltig = false; return; }
    const float dx = p[0] - alt[0], dy = p[1] - alt[1], dz = p[2] - alt[2];
    const bool schnitt = gueltig && (cam != altCam || dx * dx + dy * dy + dz * dz > 16.f);
    altCam = cam; std::memcpy(alt, p, 12); gueltig = true;
    if (!schnitt) return;
    // at most one fade per second: several camera changes in a row (loading, cutscene start) must not pulse the
    // picture dark again and again, which would be a flicker of its own
    static uint64_t letzt = 0;
    if (letzt && t - letzt < 60) return;
    letzt = t;
    static const bool lg = std::getenv("TS2_SCHNITTLOG") != nullptr;
    if (lg) std::fprintf(stderr, "[schnitt] t=%llu jump %.1f\n", static_cast<unsigned long long>(t), std::sqrt(dx * dx + dy * dy + dz * dz));
    if (an) ::ps2xGsBridgeOption(42, 1);
}

namespace { extern uint64_t g_ts2Anker; }   // TS2_ANKER (defined further down in the same unnamed namespace): TS2_TP entries "+N:..." count from it
static void ts2Teleport(uint8_t *rdram, uint64_t t)
{
    struct T { uint64_t t; float v[5]; };
    static std::vector<T> v = [] {
        std::vector<T> r;
        if (const char *e = std::getenv("TS2_TP"); e && *e)
        { std::string q(e); size_t p = 0;
          while (p < q.size()) { T x{}; unsigned long long tt;
              const bool rel = q[p] == '+';
              if (std::sscanf(q.c_str() + p + (rel ? 1 : 0), "%llu:%f:%f:%f:%f:%f", &tt, &x.v[0], &x.v[1], &x.v[2], &x.v[3], &x.v[4]) == 6) { x.t = rel ? (1ull << 62) + tt : tt; r.push_back(x); }
              p = q.find(',', p); if (p == std::string::npos) break; ++p; } }
        if (const char *e = std::getenv("TS2_TP_REC"); e && *e)
        { std::string q(e); const size_t c = q.rfind(".rec:");
          if (c != std::string::npos) { const std::string f = q.substr(0, c + 4); unsigned long long want = 0, at = 0;
              const int n = std::sscanf(q.c_str() + c + 5, "%llu:%llu", &want, &at);
              if (std::FILE *fp = std::fopen(f.c_str(), "r")) { char line[256];
                  while (std::fgets(line, sizeof line, fp)) { unsigned long long tt; T x{};
                      if (line[0] == 'S' && std::sscanf(line + 1, "%llu %f %f %f %f %f", &tt, &x.v[0], &x.v[1], &x.v[2], &x.v[3], &x.v[4]) == 6 && tt >= want)
                      { x.t = n >= 2 ? at : 0; r.push_back(x); break; } }
                  std::fclose(fp); } } }
        return r; }();
    if (v.empty()) return;
    uint32_t pl; std::memcpy(&pl, rdram + 0x59DC0Cu, 4); pl &= PS2_RAM_MASK;
    if (!pl || pl > (PS2_RAM_SIZE - 0x1000u)) return;
    for (T &x : v)
    {
        if (x.t == 0) { float yaw; std::memcpy(&yaw, rdram + pl + 0x148, 4); if (yaw >= 0.f && yaw < 360.f) x.t = t + 120; else continue; }   // "as soon as the player exists" + 2 s
        if (x.t >= (1ull << 62)) { if (g_ts2Anker == ~0ull || g_ts2Anker + (x.t - (1ull << 62)) != t) continue; }
        else if (x.t != t) continue;
        std::memcpy(rdram + pl + 0xF0, x.v, 12); std::memcpy(rdram + pl + 0x1A0, x.v, 12); std::memcpy(rdram + pl + 0x148, &x.v[3], 8);
        { uint32_t prop = 0; std::memcpy(&prop, rdram + pl + 0x1BC, 4); prop &= PS2_RAM_MASK;   // prop position too (kb/48)
          if (prop >= 0x100000u && prop + 0x70u < PS2_RAM_SIZE) std::memcpy(rdram + prop + 0x58, x.v, 12); }
        // TS2_TP_RAUM=<room>, TS2_TP_RAUMOFF="p8a0,p8a4,c294,c298" (research, 1 Dec): the world is drawn room by room; a jump
        // into another room also needs the room index (pad word 2 >> 16) in the player (p) / camera (c) fields named here.
        if (const char *rm = std::getenv("TS2_TP_RAUM"); rm && *rm)
        {
            const uint16_t raum = static_cast<uint16_t>(std::strtoul(rm, nullptr, 0));
            uint32_t cam = 0; std::memcpy(&cam, rdram + 0x59DB7Cu, 4); cam &= PS2_RAM_MASK;
            const char *lst = std::getenv("TS2_TP_RAUMOFF"); std::string q = lst && *lst ? lst : "p8a0,p8a4,c294,c298";
            size_t p = 0;
            while (p < q.size()) { const char b = q[p]; const uint32_t o = static_cast<uint32_t>(std::strtoul(q.c_str() + p + 1, nullptr, 16));
                uint32_t prop = 0; if (pl + 0x1C0u < PS2_RAM_SIZE) { std::memcpy(&prop, rdram + pl + 0x1BC, 4); prop &= PS2_RAM_MASK; }
                const uint32_t basis = b == 'c' ? cam : b == 'o' ? prop : pl;   // o = the player's prop (info +0x1BC), kb/48
                if (basis && basis + o + 2u < PS2_RAM_SIZE) std::memcpy(rdram + basis + o, &raum, 2);
                p = q.find(',', p); if (p == std::string::npos) break; ++p; }
            std::fprintf(stderr, "[jump] room %u written (%s)\n", raum, q.c_str());
        }
        std::fprintf(stderr, "[jump] teleport t=%llu to %.2f %.2f %.2f yaw %.1f pitch %.1f\n", (unsigned long long)t, x.v[0], x.v[1], x.v[2], x.v[3], x.v[4]);
    }
}
// TS2_POKE="tick:offset:dx:dy:dz,..." (research): adds dx/dy/dz once to the three floats at player object + offset,
// then logs the camera position for 20 VBlanks (finds the position the game really uses)
// TS2_SCHREIB32="ADDR=VAL,..." (tests and analysis, 1 Dec): keeps 32-bit words in guest RAM at these values, every VBlank.
// Used to move the story player start onto another pad (start list entry +0x18 = pad id), so the game itself puts the
// player there with the right room (a raw teleport leaves the room behind and the world is not drawn).
// TS2_RUFZAEHL="ADDR,ADDR,..." (tests, 1 Dec): counts the calls of up to 12 game functions and logs a call when its
// caller (ra) changes or the count reaches a power of two. Used to see which fire path runs (mounted gun vs fists).
namespace ts2rufz {
constexpr int N = 12;
PS2Runtime::RecompiledFunction orig[N] = {};
uint32_t adr[N] = {}, cnt[N] = {}, altRa[N] = {};
template <int I> void w(uint8_t *r, R5900Context *c, PS2Runtime *rt)
{
    const uint32_t ra = GPR_U32(c, 31); ++cnt[I];
    static const bool alle = [] { const char *e = std::getenv("TS2_RUFZAEHL_ALLE"); return e && *e == '1'; }();
    if (alle || ra != altRa[I] || (cnt[I] & (cnt[I] - 1u)) == 0u)
    { altRa[I] = ra; std::fprintf(stderr, "[ruf] t=%llu %08X #%u ra=%08X a0=%08X a1=%08X\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed), adr[I], cnt[I], ra, GPR_U32(c, 4), GPR_U32(c, 5)); }
    orig[I](r, c, rt);
}
template <int I> void reg(PS2Runtime &runtime, uint32_t a)
{ adr[I] = a; orig[I] = runtime.lookupFunction(a); if (orig[I]) runtime.registerFunction(a, &w<I>); }
inline void alle(PS2Runtime &runtime)
{
    const char *e = std::getenv("TS2_RUFZAEHL"); if (!e || !*e) return;
    using F = void (*)(PS2Runtime &, uint32_t);
    static const F t[N] = {reg<0>, reg<1>, reg<2>, reg<3>, reg<4>, reg<5>, reg<6>, reg<7>, reg<8>, reg<9>, reg<10>, reg<11>};
    int k = 0; for (const char *q = e; *q && k < N;) { char *end; const unsigned long v = std::strtoul(q, &end, 16); if (end == q) break; t[k++](runtime, (uint32_t)v); q = *end == ',' ? end + 1 : end; }
    std::fprintf(stderr, "[ruf] %d functions counted\n", k);
}
}

static void ts2Schreib32(uint8_t *rdram)
{
    struct S { uint32_t a, v; };
    static const std::vector<S> v = [] { std::vector<S> r; const char *e = std::getenv("TS2_SCHREIB32"); if (!e || !*e) return r;
        std::string q(e); size_t p = 0;
        while (p < q.size()) { unsigned a = 0, val = 0; if (std::sscanf(q.c_str() + p, "%x=%x", &a, &val) == 2) r.push_back({a, val});
            p = q.find(',', p); if (p == std::string::npos) break; ++p; }
        return r; }();
    for (const S &x : v) if (x.a + 4u <= PS2_RAM_SIZE) std::memcpy(rdram + x.a, &x.v, 4);
}
static void ts2Poke(uint8_t *rdram, uint64_t t)
{
    static const char *e = std::getenv("TS2_POKE");
    if (!e || !*e) return;
    struct P { uint64_t t; uint32_t o; float d[3]; };
    static std::vector<P> v = [] { std::vector<P> r; std::string q(e); size_t p = 0;
        while (p < q.size()) { P x{}; unsigned long long tt; unsigned o;
            if (std::sscanf(q.c_str() + p, "%llu:%x:%f:%f:%f", &tt, &o, &x.d[0], &x.d[1], &x.d[2]) == 5) { x.t = tt; x.o = o; r.push_back(x); }
            p = q.find(',', p); if (p == std::string::npos) break; ++p; } return r; }();
    static uint64_t logBis = 0;
    uint32_t pl; std::memcpy(&pl, rdram + 0x59DC0Cu, 4); pl &= PS2_RAM_MASK;
    uint32_t cam; std::memcpy(&cam, rdram + 0x59DB7Cu, 4); cam &= PS2_RAM_MASK;
    for (const P &x : v) if (x.t == t && pl && pl < (PS2_RAM_SIZE - 0x1000u))
    {
        float f[3]; std::memcpy(f, rdram + pl + x.o, 12);
        for (int i = 0; i < 3; ++i) f[i] += x.d[i];
        std::memcpy(rdram + pl + x.o, f, 12);
        std::fprintf(stderr, "[poke] t=%llu +0x%x by %.1f %.1f %.1f\n", (unsigned long long)t, x.o, x.d[0], x.d[1], x.d[2]);
        logBis = t + 20;
    }
    if (t <= logBis && cam && cam < (PS2_RAM_SIZE - 0x10u) && pl)
    {
        float c[3], q[3]; std::memcpy(c, rdram + cam + 0x27C, 12); std::memcpy(q, rdram + pl + 0x1A0, 12);
        std::fprintf(stderr, "[poke] t=%llu cam %.3f %.3f %.3f  1a0 %.3f %.3f %.3f\n", (unsigned long long)t, c[0], c[1], c[2], q[0], q[1], q[2]);
    }
}
// Drift anchors for the jump tool: player position (object +0x1A0, x y z) and view (yaw +0x148, pitch +0x14C)
static void ts2Anchor(uint8_t *rdram, uint64_t t)
{
    if (t % 60u) return;
    uint32_t pl; std::memcpy(&pl, rdram + 0x59DC0Cu, 4); pl &= PS2_RAM_MASK;
    if (!pl || pl > (PS2_RAM_SIZE - 0x1000u)) return;
    float cur[5];
    std::memcpy(&cur[0], rdram + pl + 0xF0, 12); std::memcpy(&cur[3], rdram + pl + 0x148, 8);
    for (float f : cur) if (!std::isfinite(f)) return;
    float rec[5]; std::memcpy(rec, cur, sizeof rec);
    if (ps2xRecAnchor(t, rec) != 2) return;
    const float dx = rec[0] - cur[0], dy = rec[1] - cur[1], dz = rec[2] - cur[2];
    float dyaw = rec[3] - cur[3]; if (dyaw > 180.f) dyaw -= 360.f; if (dyaw < -180.f) dyaw += 360.f;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    static const bool snap = !std::getenv("TS2_JUMP_NOSNAP");
    const bool klein = dist < 1.5f && std::fabs(dyaw) < 20.f && std::fabs(rec[4] - cur[4]) < 20.f;
    std::fprintf(stderr, "[jump] anchor t=%llu drift %.3f m, yaw %.2f, pitch %.2f%s\n", (unsigned long long)t, dist, dyaw, rec[4] - cur[4], snap && klein ? " -> corrected" : klein ? "" : " (too far, left alone)");
    if (snap && klein) { std::memcpy(rdram + pl + 0xF0, &rec[0], 12); std::memcpy(rdram + pl + 0x1A0, &rec[0], 12); std::memcpy(rdram + pl + 0x148, &rec[3], 8); }
}
// TS2_POSLOG=1: camera position every 30 VBlanks (checks that a replayed run ends up exactly where the recording did)
// TS2_SIMLOG=1 (PALUS research, 3 Dec): every VBlank the simulated state the co-op check uses (player info record
// *(0x59DC0C): position +0x194..+0x1A8, character health) and the game's random seed candidates, for USA/PAL comparisons
static void ts2SimLog(uint8_t *rdram, uint64_t t)
{
    static const bool an = std::getenv("TS2_SIMLOG") != nullptr;
    if (!an || t % 5u) return;
    uint32_t pb = 0; std::memcpy(&pb, rdram + 0x0059DC0Cu, 4); const uint32_t roh = pb; pb &= PS2_RAM_MASK;
    float v[5] = {0, 0, 0, 0, 0}; float hp = 0.f;
    if (pb >= 0x100000u && pb + 0x200u < PS2_RAM_SIZE)
    {
        std::memcpy(&v[0], rdram + pb + 0x1A0u, 12); std::memcpy(&v[3], rdram + pb + 0x148u, 8);
        uint32_t hs = 0; std::memcpy(&hs, rdram + pb + 0x1BCu, 4); hs &= PS2_RAM_MASK;
        if (hs >= 0x100000u && hs < PS2_RAM_SIZE - 0x200u) std::memcpy(&hp, rdram + hs + 0x19Cu, 4);
    }
    std::fprintf(stderr, "[sim] t=%llu pb %08x p %.4f %.4f %.4f yaw %.4f pitch %.4f hp %.2f\n", (unsigned long long)t, roh, v[0], v[1], v[2], v[3], v[4], hp);
}
static void ts2PosLog(uint8_t *rdram, uint64_t t)
{
    static const bool an = std::getenv("TS2_POSLOG") != nullptr;
    if (!an || t % 30u) return;
    uint32_t cam; std::memcpy(&cam, rdram + 0x59DB7Cu, 4); cam &= PS2_RAM_MASK;
    float x = 0, y = 0, z = 0;
    if (cam && cam < (PS2_RAM_SIZE - 0x10u)) { std::memcpy(&x, rdram + cam + 0x27C, 4); std::memcpy(&y, rdram + cam + 0x280, 4); std::memcpy(&z, rdram + cam + 0x284, 4); }
    std::fprintf(stderr, "[pos] t=%llu %.3f %.3f %.3f%s\n", (unsigned long long)t, x, y, z, ps2xInputReplaying() ? " (replay)" : "");
}
int ps2xGsBridgeMouse(int &dx, int &dy);                     // gs_frontend.cpp (mouse aiming)
int ps2xGsBridgeOption(int id, int fallback);               // gs_frontend.cpp
void ps2xGsBridgeText(int id, const char *text);          // gs_frontend.cpp
int ps2xGsBridgeTextGet(int id, char *buf, int len);      // gs_frontend.cpp
// Online+ in-game server browser: chosen server (overrides online_server from the settings at the next network init)
std::mutex g_opServerM; std::string g_opServerWahl;
void ps2xGsBridgeCaptureEnd();                              // gs_frontend.cpp: finish the video recording
// view offset the Online+ impact effects applied since the last mouse tick (the mouse keeps it instead of undoing it)
static float g_ts2PunchDP = 0.f, g_ts2PunchDY = 0.f;
extern std::atomic<unsigned> g_ps2xPadZusatz;
extern std::atomic<unsigned> g_ps2xPadPuls;
extern std::atomic<unsigned> g_ps2xPadMaske;
extern std::atomic<unsigned> g_ps2xPadRoh;
extern std::atomic<unsigned> g_ps2xPadRStickAus;
extern std::atomic<unsigned> g_ps2xPadRStickSetzen;
extern std::atomic<void (*)(uint8_t *)> g_ps2xPadLeseHaken;   // Pad.cpp: called at the game's pad read (pad 1)
extern std::atomic<unsigned> g_ps2xPadAchsenRoh;
extern std::atomic<bool> g_ps2xUplink;                       // ps2_memory.cpp: Temporal Uplink held (widescreen HUD squeeze skips its dot)
extern std::atomic<long long> g_ps2xScopeMs;                // ps2_memory.cpp: sniper scope feedback last seen (ms)               // gs_frontend.cpp: additional PS2 buttons for player 1

#include <chrono>
#include <thread>
#ifdef _WIN32
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int); // winmm, without windows.h (near/far macros ...)
#endif

#include <algorithm>
#include <array>
#include <utility>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <atomic>
#include <map>
#include <unordered_map>
#include <mutex>
#include <string>
#include <string>
#include <cstdlib>

void ps2xSetPadOverridePort2(uint16_t buttons, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry);
void ps2xSetPadOverridePlayer(int player, uint16_t buttons, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry);
bool ps2xMultitapActive();
// Online+ hits/kills not yet reported to the online server (ts2netz sends them every 5 s)
std::atomic<uint32_t> g_opTrefferOffen{0}, g_opKillsOffen{0};
// Own kills seen by the hit detection (health of a figure dropping to 0 right after the player fired): total count and the
// ticks of the last 8. The Online+ scoreboard uses them when the game's own kill counter of the player's record does not
// move (user report 14 Nov: own kills missing on the scoreboard, only the deaths counted).
std::atomic<uint32_t> g_ts2EigenKills{0};
std::atomic<uint64_t> g_ts2EigenKillTick[8];
// ticks of the player's last 8 hits: a figure killed by one hit often vanishes before its health reads 0 (test
// botmatch883: the player's kill showed as a suicide of the victim right after a hit), so a hit counts too
std::atomic<uint64_t> g_ts2EigenTrefferTick[8]; std::atomic<uint32_t> g_ts2EigenTreffer{0};
namespace ts2melde {
    // Online+ texts shown through the game's OWN on-screen message system (same font, place and animation as
    // "First kill: X!" / "Killed by X"): 0x32A9B0(screen a0, delay f12, type a1 1..6, text a2) - per screen a queue
    // of 16 messages at 0x4D9D60 + screen * 0x1254. Called from the game thread (hook in applyTs2), never from VBlank.
    std::mutex m; std::deque<std::pair<std::string, int>> q;
    void push(const std::string &t, int typ) { std::lock_guard<std::mutex> lk(m); if (q.size() < 16) q.emplace_back(t, typ); }
    bool pop(std::string &t, int &typ) { std::lock_guard<std::mutex> lk(m); if (q.empty()) return false; t = q.front().first; typ = q.front().second; q.pop_front(); return true; }
}
static int g_ts2Serie = 0;   // own kills since the last death (Online+ streak messages)
namespace ts2impact {
    // Online+ impact effects (bridge options: 15 = on/off, 16 = damage kick 0..100; events 13 = hit counter, 14 = kill counter).
    // Characters (player and enemies) share one struct: health float at +0x19C, max at +0x1A0 (as the game's
    // "infinite health" code shows). Player: *(*(0x59DC0C) + 0x1BC). Enemies are found by a periodic scan for the struct
    // signature (zero words that props do not have, plausible health/max); a drop of their health is a hit, 0 a kill.
    // TS2_IMPACT=1 switches it on without the menu (test runs).
    constexpr uint32_t kSpielerZeiger = 0x0059DC0Cu;
    inline float rf(const uint8_t *r, uint32_t a) { float v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; }
    inline uint32_t ru(const uint8_t *r, uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; }
    inline void wf(uint8_t *r, uint32_t a, float v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); }
    bool istFigur(const uint8_t *r, uint32_t b)
    {
        // zero in every character (player and enemies), not in props; 36 words keep random data out
        static const uint32_t nullen[] = {0x28, 0x34, 0x38, 0x44, 0x48, 0x4C, 0x50, 0x54, 0x88, 0x90, 0x94, 0xB0, 0xB8, 0xC0, 0xC4,
                                          0xDC, 0xE0, 0xE4, 0xEC, 0xFC, 0x104, 0x114, 0x120, 0x12C, 0x134, 0x13C, 0x140, 0x144, 0x148,
                                          0x150, 0x154, 0x158, 0x15C, 0x160, 0x164, 0x168};
        if (b < 0x100000u || b + 0x2A0u > PS2_RAM_SIZE) return false;
        const float h = rf(r, b + 0x19C), m = rf(r, b + 0x1A0);
        if (!(m >= 2.0f && m <= 500.0f) || !(h >= -1.0f && h <= m + 0.01f)) return false;
        for (uint32_t o : nullen) if (ru(r, b + o) != 0u) return false;
        return true;
    }
    void tick(uint8_t *r, uint64_t t, bool feuer)
    {
        if (!r) return;
        static uint64_t letzterSchuss = 0; if (feuer) letzterSchuss = t;
        static const int envAn = [] { const char *e = std::getenv("TS2_IMPACT"); return (e && *e == '1') ? 1 : 0; }();
        static int an = 0, stoss = 50; static uint64_t naechsteOpt = 0;
        // 3 Dec (user decision after the online test): the Online+ feedback extras (hit markers, hit sound, damage kick, recoil,
        // announcer, red edge) are taken out. The menu switch (bridge option 15) is no longer read; TS2_IMPACT=1 keeps them for tests.
        if (t >= naechsteOpt) { an = envAn; stoss = ::ps2xGsBridgeOption(16, 50); naechsteOpt = t + 30; }
        struct Fig { uint32_t b; float h, m; uint64_t seit; };   // last health, max, tick of the last change
        static std::vector<Fig> figuren; static uint64_t naechsterScan = 0;
        static int treffer = 0, kills = 0; static float spielerLetzt = -1.0f; static uint32_t spielerLetztAdr = 0;
        static float kickPitch = 0.0f, kickYaw = 0.0f;
        {
            static const bool plog = std::getenv("TS2_IMPACT_LOG") != nullptr;
            const uint32_t so = ru(r, kSpielerZeiger) & PS2_RAM_MASK;
            if (plog && so && so < (PS2_RAM_SIZE - 0x1000u) && t % 60u == 0u) std::fprintf(stderr, "[impact] tick %llu pitch %.2f obj %08x\n", (unsigned long long)t, rf(r, so + 0x14C), so);
        }
        static const bool bposEnv = std::getenv("TS2_BOTPOS") != nullptr;   // research: the scan also runs without the effects
        if (!an && !bposEnv) { figuren.clear(); spielerLetzt = -1.0f; return; }
        if (bposEnv && (t == 6700u || t == 7000u || t == 7300u))
        {
            // loose search: every 16-byte aligned object whose +0x1BC points at a plausible health struct (max 2..500,
            // 0 <= health <= max) and that has a finite position at +0x1A0..+0x1A8
            const uint32_t so = ru(r, kSpielerZeiger) & PS2_RAM_MASK;
            std::fprintf(stderr, "[botpos] tick %llu player obj %08X pos %.1f %.1f %.1f, characters found by the impact scan: %zu\n", (unsigned long long)t, so,
                         so ? rf(r, so + 0x1A0) : 0.f, so ? rf(r, so + 0x1A4) : 0.f, so ? rf(r, so + 0x1A8) : 0.f, figuren.size());
            int n = 0;
            const uint32_t typ0 = so ? ru(r, so) : 0u;   // first word of the player object (type/vtable); bots should share it
            std::fprintf(stderr, "[botpos]   player obj first words %08X %08X %08X %08X\n", typ0, so ? ru(r, so + 4) : 0u, so ? ru(r, so + 8) : 0u, so ? ru(r, so + 12) : 0u);
            for (uint32_t o = 0x500000u; o < 0x1C00000u && n < 40; o += 16u)
            {
                if (so == 0u || o == so || ru(r, o + 8u) != ru(r, so + 8u) || ru(r, o + 12u) != ru(r, so + 12u)) continue;   // same type words (+8, +12) as the player object
                const uint32_t p = ru(r, o + 0x1BCu) & PS2_RAM_MASK;
                const float m = rf(r, p + 0x1A0), h = rf(r, p + 0x19C);
                (void)m; (void)h; (void)istFigur;
                const float x = rf(r, o + 0x1A0), y = rf(r, o + 0x1A4), z = rf(r, o + 0x1A8);
                if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || std::fabs(x) > 5000.f || std::fabs(z) > 5000.f || (x == 0.f && z == 0.f)) continue;
                std::fprintf(stderr, "[botpos]   obj %08X health %08X %.0f/%.0f pos %.1f %.1f %.1f\n", o, p, h, m, x, y, z); ++n;
            }
        }
        const uint32_t spObj = ru(r, kSpielerZeiger) & PS2_RAM_MASK;
        const uint32_t sp = (spObj && spObj < (PS2_RAM_SIZE - 0x1000u)) ? (ru(r, spObj + 0x1BC) & PS2_RAM_MASK) : 0u;
        // Rescan about twice a second (new enemies spawn); keep the last health of known ones. The scan walks 23 MB in
        // 16-byte steps; done in one tick it cost several milliseconds every 30 ticks - a short hitch twice a second in
        // Online+ matches (user report: frame rate going down and up). Now the range is split into 30 slices, one per
        // tick; the list is swapped in when a full pass is done. TS2_IMPACT_SCAN=1 = old one-tick scan.
        {
            static const bool einmal = [] { const char *e = std::getenv("TS2_IMPACT_SCAN"); return e && *e == '1'; }();
            constexpr uint32_t kVon = 0x500000u, kBis = 0x1C00000u, kTeile = 30u, kSchritt = ((kBis - kVon) / kTeile + 15u) & ~15u;
            static std::vector<Fig> neu; static uint32_t teil = 0;
            static double maxMs = 0.0;
            auto scanne = [&](uint32_t von, uint32_t bis) {
                const auto t0 = std::chrono::steady_clock::now();
                struct Mess { std::chrono::steady_clock::time_point t0; ~Mess() { const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); if (ms > maxMs) maxMs = ms; } } mess{t0};
                for (uint32_t b = von; b < bis && neu.size() < 256; b += 16u)
                    if (b != sp && istFigur(r, b))
                    {
                        Fig n{b, rf(r, b + 0x19C), rf(r, b + 0x1A0), t};
                        for (const auto &f : figuren) if (f.b == b) { n = f; break; }
                        neu.push_back(n);
                    }
            };
            if (einmal) { if (t >= naechsterScan) { naechsterScan = t + 30; neu.clear(); scanne(kVon, kBis); figuren.swap(neu); neu.clear(); } }
            else
            {
                const uint32_t von = kVon + teil * kSchritt, bis = std::min(kBis, von + kSchritt);
                if (teil == 0) neu.clear();
                scanne(von, bis);
                if (++teil >= kTeile)
                {
                    teil = 0;
                    // entries of known figures take the current state (they were copied up to 30 ticks ago); a figure
                    // missing in this pass is gone
                    for (auto &n : neu) for (const auto &f : figuren) if (f.b == n.b) { n = f; break; }
                    figuren.swap(neu);
                    // Research (list #12, TS2_BOTPOS=1): where does every character stand right after the level start?
                    // Each character object holds a pointer to its health struct at +0x1BC (player: *(0x59DC0C)), its
                    // position is at +0x1A0..+0x1A8. For the first three full passes in a level every object pointing at
                    // a found health struct is looked up (one slow pass, research only) and its position is logged.
                    static const bool bpos = std::getenv("TS2_BOTPOS") != nullptr;
                    static int bposN = 0;
                    if (bpos && bposN < 3 && figuren.size() >= 2u)
                    {
                        ++bposN;
                        std::fprintf(stderr, "[botpos] tick %llu pass %d: %zu characters\n", (unsigned long long)t, bposN, figuren.size());
                        for (const auto &fg : figuren)
                            for (uint32_t a = 0x500000u + 0x1BCu; a < 0x1C00000u; a += 4u)
                                if (ru(r, a) == fg.b)
                                {
                                    const uint32_t o = a - 0x1BCu;
                                    const float x = rf(r, o + 0x1A0), y = rf(r, o + 0x1A4), z = rf(r, o + 0x1A8);
                                    if (std::isfinite(x) && std::isfinite(z) && std::fabs(x) < 5000.f && std::fabs(z) < 5000.f && (x != 0.f || z != 0.f))
                                        std::fprintf(stderr, "[botpos]   health %08X obj %08X pos %.1f %.1f %.1f\n", fg.b, o, x, y, z);
                                }
                    }
                }
            }
            static const bool slog = std::getenv("TS2_IMPACT_LOG") != nullptr;
            if (slog && t % 600u == 0u)
            {
                size_t voll = 0; for (uint32_t b = kVon; b < kBis; b += 16u) if (b != sp && istFigur(r, b)) ++voll;   // reference: one-shot count now
                std::fprintf(stderr, "[impact] tick %llu scan max %.2f ms per tick (last 10 s), list %zu, one-shot now %zu\n", (unsigned long long)t, maxMs, figuren.size(), voll); maxMs = 0.0;
            }
        }
        if (!an) return;   // TS2_BOTPOS without the effects: scan only
        // only in a level (player character valid); damage is a step: the value was stable before, max stays the same,
        // the drop is at least 2 % of max
        // ... and only shortly after the player fired (other damage - enemies among themselves, scenery - gives no marker)
        const bool imLevel = sp && istFigur(r, sp) && letzterSchuss && t - letzterSchuss <= 60;
        bool hatTreffer = false, hatKill = false;
        for (auto &f : figuren)
        {
            if (!istFigur(r, f.b)) { f.h = -2.0f; f.seit = t; continue; }
            const float h = rf(r, f.b + 0x19C), m = rf(r, f.b + 0x1A0);
            if (m != f.m) { f.m = m; f.h = h; f.seit = t; continue; }
            if (h != f.h)
            {
                if (imLevel && f.h > 0.0f && h < f.h && f.h - h >= 0.02f * m && t - f.seit >= 3) { hatTreffer = true; if (h <= 0.0f) hatKill = true; }
                f.h = h; f.seit = t;
            }
        }
        if (hatTreffer) { ::ps2xGsBridgeOption(13, ++treffer); ++g_opTrefferOffen; g_ts2EigenTrefferTick[g_ts2EigenTreffer.fetch_add(1) & 7u].store(t); }
        if (hatKill)
        {
            ::ps2xGsBridgeOption(14, ++kills); ++g_opKillsOffen;
            g_ts2EigenKillTick[g_ts2EigenKills.fetch_add(1) & 7u].store(t);
            // multi-kill (kills within 4 s) and streak (kills without dying) -> the game's own big on-screen messages
            static uint64_t letzterKill = 0; static int kette = 0;
            kette = (letzterKill && t - letzterKill <= 240) ? kette + 1 : 1; letzterKill = t; ++g_ts2Serie;
            static const char *kKette[] = {"", "", "DOUBLE KILL", "TRIPLE KILL", "MULTI KILL", "MEGA KILL", "MONSTER KILL"};
            static const char *kSerie[] = {"KILLING SPREE", "RAMPAGE", "UNSTOPPABLE", "GODLIKE"};
            uint32_t katA = 0; std::memcpy(&katA, r + ts2A(0x004A9030u) + 0x4Cu, 4);   // announcer only in Arcade (category 3), not in Story (issue #49)
            if (katA == 3u && ::ps2xGsBridgeOption(23, 1))
            {
                if (g_ts2Serie >= 5 && g_ts2Serie % 5 == 0) ts2melde::push(kSerie[std::min(g_ts2Serie / 5 - 1, 3)], 3);
                else if (kette >= 2) ts2melde::push(kKette[std::min(kette, 6)], 4);
            }
        }
        static const bool log = std::getenv("TS2_IMPACT_LOG") != nullptr;
        if (log && (hatTreffer || hatKill)) std::fprintf(stderr, "[impact] tick %llu hit %d kill %d (figures %zu)\n", (unsigned long long)t, treffer, kills, figuren.size());
        if (log && t % 600u == 0u) std::fprintf(stderr, "[impact] tick %llu figures %zu player %08x\n", (unsigned long long)t, figuren.size(), sp);
        // Arcade punch (Online+): camera offsets that spring back, so the aim is not moved for good.
        // Damage taken -> kick up + sideways (option 16), own shots -> small recoil punch (option 21, not while zoomed).
        // Damage / death are reported to the bridge (19 = damage strength 1..100, 20 = death counter) for the red edge
        // flash and the kill streaks.
        static float punchP = 0.0f, punchY = 0.0f, angewP = 0.0f, angewY = 0.0f;
        static int rueckstoss = 40, tode = 0; static uint64_t naechsteOpt2 = 0, letzterPunch = 0; static bool feuerVor = false;
        static const int envRs = [] { const char *e = std::getenv("TS2_RUECKSTOSS"); return e ? std::atoi(e) : -1; }();
        if (t >= naechsteOpt2) { rueckstoss = envRs >= 0 ? envRs : ::ps2xGsBridgeOption(21, 40); naechsteOpt2 = t + 30; }

        const bool spielerOk = sp && istFigur(r, sp);
        // Test only (TS2_TEST_GOTT=1, never set by the launcher): keep the player's health full, so long load tests
        // (e.g. many zombies in Behead the Undead, issue #36) do not end in Game Over after a few seconds.
        static const bool testGott = [] { const char *e = std::getenv("TS2_TEST_GOTT"); return e && *e == '1'; }();
        if (testGott && spielerOk) wf(r, sp + 0x19C, rf(r, sp + 0x1A0));
        if (spielerOk)
        {
            const float h = rf(r, sp + 0x19C), m = rf(r, sp + 0x1A0);
            if (sp == spielerLetztAdr && spielerLetzt > 0.0f && h < spielerLetzt - 0.001f)
            {
                const float anteil = std::min(1.0f, (spielerLetzt - h) / std::max(1.0f, m * 0.15f));
                if (stoss > 0)
                {
                    const float staerke = (0.8f + 2.6f * anteil) * (static_cast<float>(stoss) / 50.0f);   // degrees
                    punchP += staerke; punchY += ((t * 2654435761u) & 1u ? 1.0f : -1.0f) * staerke * 0.6f;
                }
                ::ps2xGsBridgeOption(19, 1 + static_cast<int>(anteil * 99.0f));
                if (h <= 0.0f) { ::ps2xGsBridgeOption(20, ++tode); g_ts2Serie = 0; }
            }
            spielerLetzt = h; spielerLetztAdr = sp;
            if (rueckstoss > 0 && feuer && (!feuerVor || t - letzterPunch >= 7) && ::ps2xGsBridgeOption(10, 0) == 0)
            {
                punchP += 0.55f * static_cast<float>(rueckstoss) / 40.0f; letzterPunch = t;
            }
        }
        feuerVor = feuer;
        // target offset = punch (decays fast); the difference to what is already applied goes into the view angles
        punchP *= 0.72f; punchY *= 0.72f;
        if (std::fabs(punchP) < 0.005f) punchP = 0.0f;
        if (std::fabs(punchY) < 0.005f) punchY = 0.0f;
        // the applied offset belongs to one player object: a new object (respawn, level) starts from zero. A short
        // signature miss during a hit must NOT reset it (that left the offset in the view for good -> view sank down)
        static uint32_t punchObj = 0;
        if (spObj != punchObj) { punchObj = spObj; angewP = angewY = punchP = punchY = 0.0f; }
        if (spObj && (punchP != angewP || punchY != angewY))
        {
            const float yaw = rf(r, spObj + 0x148), pitch = rf(r, spObj + 0x14C);
            if (std::isfinite(yaw) && std::isfinite(pitch))
            {
                wf(r, spObj + 0x14C, pitch + (punchP - angewP)); wf(r, spObj + 0x148, yaw + (punchY - angewY));   // positive pitch = looking up
                g_ts2PunchDP += punchP - angewP; g_ts2PunchDY += punchY - angewY;
                angewP = punchP; angewY = punchY;
            }
        }
        (void)kickPitch; (void)kickYaw;
    }
}
namespace {
    // TS2_PROBE="59D6B4,4D47A0,..;file": writes the 32-bit values at these addresses (hex) every VSync, like the PINE probe of the PCSX2 reference run
    void ts2Probe(const uint8_t *rdram, uint64_t tickNow)
    {
        // TS2_SPIELERDUMP=file (research for Online+): every 10 VBlanks the player object (pointer 0x59DC0C, 0x1000 bytes)
        // as binary records: u64 tick, u32 pointer, then the bytes (pointer 0 -> zeros)
        {
            static std::FILE *df = [] { const char *e = std::getenv("TS2_SPIELERDUMP"); return (e && *e) ? std::fopen(e, "wb") : nullptr; }();
            if (df && tickNow % 10u == 0u)
            {
                uint32_t ptr = 0; std::memcpy(&ptr, rdram + 0x59DC0Cu, 4); ptr &= PS2_RAM_MASK;
                static uint8_t buf[0x1000]; std::memset(buf, 0, sizeof(buf));
                if (ptr && ptr + sizeof(buf) <= PS2_RAM_SIZE) std::memcpy(buf, rdram + ptr, sizeof(buf));
                const uint64_t t = tickNow; std::fwrite(&t, 8, 1, df); std::fwrite(&ptr, 4, 1, df); std::fwrite(buf, 1, sizeof(buf), df); std::fflush(df);
            }
        }
        static std::vector<uint32_t> adr; static std::FILE *pf = nullptr; static bool init = false;
        if (!init) { init = true; if (const char *e = std::getenv("TS2_PROBE")) { std::string q(e); const size_t sc = q.find(';');
            if (sc != std::string::npos) { pf = std::fopen(q.c_str() + sc + 1, "w"); size_t p = 0;
                while (p < sc) { adr.push_back(static_cast<uint32_t>(std::strtoul(q.c_str() + p, nullptr, 16)) & (PS2_RAM_SIZE - 4u)); p = q.find(',', p); if (p == std::string::npos || p > sc) break; ++p; } } } }
        if (!pf) return;
        std::fprintf(pf, "%llu", (unsigned long long)tickNow);
        for (uint32_t a2 : adr) { uint32_t v = 0; std::memcpy(&v, rdram + a2, 4); std::fprintf(pf, " %08X", v); }
        std::fputc('\n', pf); std::fflush(pf);
    }
}
namespace { void sotcRamDumpCheck(const uint8_t *r, uint64_t vs); void sotcRamDump(const uint8_t *r, uint64_t vs, const char *tag); }

namespace {
inline const char *sotcDbgDir()
{
    static const char *d = [] { const char *e = std::getenv("SOTC_DEBUG_DIR"); return (e && *e) ? e : "/tmp"; }();
    return d;
}
inline std::string sotcDbgFile(const char *name) { return std::string(sotcDbgDir()) + "/" + name; }
}

extern std::atomic<bool> g_ps2xSkipDraws;
extern std::atomic<uint64_t> g_ps2xPrimCount[8];
extern std::atomic<uint64_t> g_ps2xPrimTex;
extern std::atomic<bool> g_ps2xStateHist;
extern std::mutex g_ps2xStateHistMutex;
extern std::map<std::string, uint64_t> g_ps2xStateHistMap;
extern std::vector<std::string> g_ps2xStateHistOrder;
extern std::atomic<uint64_t> g_ps2xFogHist[256];
extern std::atomic<uint32_t> g_ps2xFogColor;
extern std::atomic<uint64_t> g_ps2xZMin, g_ps2xZMax;
extern std::mutex g_ps2xVtxSampleMutex;
extern std::vector<std::string> g_ps2xVtxSamples;
extern std::atomic<int> g_ps2xVu1DumpArm;
extern std::mutex g_ps2xVu1ProgMutex;
extern std::map<uint32_t, uint64_t> g_ps2xVu1ProgCount;
extern std::mutex g_ps2xCallHistMutex;
extern std::unordered_map<uint32_t, uint64_t> g_ps2xCallHist;

// VU0 random register R: exactly one hardware register on the PS2, not saved per thread (PCSX2: VU0.VI[REG_R]).
// The generated VRNEXT/VRINIT/VRXOR sites (patch_026) read/write this global register.
uint32_t g_ps2xVu0R = 0x3F800000u;

// SOTC_PROFILE=<us>: built-in sampling profiler (SIGPROF on the CPU time of all threads). Stores the interrupted
// instruction address (RIP) as an offset from the load address + thread ID. At exit -> $SOTC_DEBUG_DIR/profil_roh.txt,
// resolved offline with nm (tools/profil_aufloesen.py). Replaces perf, which is not installed on the PC.
#if defined(__linux__)
#include <ucontext.h>
#include <sys/time.h>
#include <link.h>
#endif

// GS bridge hooks (lib/gs/gs_frontend.cpp)
void ps2xGsBridgeRumble(int smallOn, int large);
int ps2xGsBridgeWideMode();
int ps2xGsBridgeAspectMilli();
void ps2xGlowPunkte(const float *xy, uint32_t n);
void ps2xGlowPunktDazu(float x, float y);
extern std::atomic<uint32_t> g_ps2xVblankUs;      // EeScheduler.cpp: VBlank period override in us (0 = default)
extern std::atomic<float> g_ps2xHudFaktor;        // ps2_memory.cpp: width factor of the 2D squeeze (0.75 = 16:9)
extern std::atomic<uint64_t> g_ps2xImLevelTick;
extern std::atomic<int> g_ps2xBildOben;   // ps2_memory.cpp: top of the picture (PAL -32)
extern std::atomic<int> g_ps2xSpielArt;            // ps2_memory.cpp: game category (3 Arcade, 4 Story) for the HUD rules    // ps2_memory.cpp: a level/match ran at this input tick
extern std::atomic<uint64_t> g_ps2xMinispielTick;   // ps2_memory.cpp: uplink minigame frame seen at this input tick (#43)
extern std::atomic<uint64_t> g_ps2xMapEditorTick;   // ps2_memory.cpp: MapMaker editor seen at this input tick
extern std::atomic<bool> g_ps2xZoomZiel;   // ps2_memory.cpp: scope view (issue #21)
void ps2xKreuzPunkt(float x, float y);   // ps2_memory.cpp: crosshair centre (issues #20/#21)   // ps2_memory.cpp: glow centres that the HUD squeeze leaves alone
void ps2xGsBridgeGameWide(int wide);
#ifdef SOTC_PGO_GEN
extern "C" void __gcov_dump(void); // only in the PGO measuring build (libgcov)
#endif
#if defined(__linux__)
namespace sotc_prof
{
    constexpr size_t kMax = 1u << 22;
    static uint64_t *g_rip = nullptr; static uint32_t *g_tid = nullptr;
    static std::atomic<size_t> g_n{0}; static uintptr_t g_base = 0; static bool g_on = false;
    static void handler(int, siginfo_t *, void *uc)
    {
        const size_t i = g_n.fetch_add(1, std::memory_order_relaxed);
        if (i >= kMax) return;
#if defined(__aarch64__)   // profiler sample: program counter (Android / ARM64)
        g_rip[i] = static_cast<uint64_t>(static_cast<ucontext_t *>(uc)->uc_mcontext.pc);
#else
        g_rip[i] = static_cast<uint64_t>(static_cast<ucontext_t *>(uc)->uc_mcontext.gregs[REG_RIP]);
#endif
        g_tid[i] = static_cast<uint32_t>(syscall(SYS_gettid));
    }
    static int phdrCb(struct dl_phdr_info *info, size_t, void *) { if (!g_base) g_base = info->dlpi_addr; return 1; }
    inline void dump(bool stop, const char *name);
    inline void start()
    {
        const char *e = std::getenv("SOTC_PROFILE"); if (!e || !*e) return;
        const long us = std::max(200L, std::strtol(e, nullptr, 10));
        g_rip = static_cast<uint64_t *>(std::calloc(kMax, 8)); g_tid = static_cast<uint32_t *>(std::calloc(kMax, 4));
        dl_iterate_phdr(phdrCb, nullptr);
        struct sigaction sa{}; sa.sa_sigaction = handler; sa.sa_flags = SA_SIGINFO | SA_RESTART; sigemptyset(&sa.sa_mask);
        sigaction(SIGPROF, &sa, nullptr);
        itimerval tv{}; tv.it_interval.tv_usec = us; tv.it_value.tv_usec = us; setitimer(ITIMER_PROF, &tv, nullptr);
        g_on = true; std::fprintf(stderr, "[profile] on, every %ld us CPU time, base 0x%lx\n", us, (unsigned long)g_base);
        // SOTC_PROFILE_MINUTEN=1 (while playing): a cumulative snapshot profil_mNNN.txt every minute; the difference
        // between two snapshots is that minute's profile (run tools/profil_aufloesen.py on the difference)
        if (const char *m = std::getenv("SOTC_PROFILE_MINUTEN"); m && *m == '1')
            std::thread([] { for (unsigned k = 1;; ++k) { std::this_thread::sleep_for(std::chrono::seconds(60)); char nm[32]; std::snprintf(nm, sizeof(nm), "profil_m%03u.txt", k); dump(false, nm); } }).detach();
    }
    // stop=false: snapshot (profiler keeps running), name = file name in the output directory
    inline void dump(bool stop = true, const char *name = "profil_roh.txt");
    inline void dump(bool stop, const char *name)
    {
        if (!g_on) return;
        if (stop) { itimerval tv{}; setitimer(ITIMER_PROF, &tv, nullptr); }
        const size_t n = std::min(g_n.load(), kMax);
        const char *dd = std::getenv("SOTC_PROFILE_DIR"); if (!dd || !*dd) dd = std::getenv("SOTC_DEBUG_DIR");
        std::string path = std::string(dd ? dd : ".") + "/" + name;
        if (FILE *f = std::fopen(path.c_str(), "w"))
        {
            std::fprintf(f, "# base 0x%lx samples %zu\n", (unsigned long)g_base, n);
            // Executable mappings (libraries), so that samples outside the binary can be attributed
            if (FILE *m = std::fopen("/proc/self/maps", "r"))
            {
                char line[1024];
                while (std::fgets(line, sizeof(line), m))
                {
                    unsigned long lo = 0, hi = 0, off = 0; char perm[8] = {0}; char pathbuf[700] = {0};
                    if (std::sscanf(line, "%lx-%lx %7s %lx %*s %*s %699[^\n]", &lo, &hi, perm, &off, pathbuf) >= 4 && perm[2] == 'x')
                        std::fprintf(f, "# map %lx %lx %lx %s\n", lo - (unsigned long)g_base, hi - (unsigned long)g_base, off, pathbuf[0] ? pathbuf : "[anon]");
                }
                std::fclose(m);
            }
            std::unordered_map<uint64_t, uint32_t> h; h.reserve(1 << 16);
            for (size_t i = 0; i < n; ++i) ++h[((g_rip[i] - g_base) << 20) ^ (g_tid[i] & 0xFFFFFu)];
            for (const auto &[k, c] : h) std::fprintf(f, "%lx %u %u\n", (unsigned long)(k >> 20), (unsigned)(k & 0xFFFFFu), c);
            std::fclose(f);
            std::fprintf(stderr, "[profile] %zu samples -> %s\n", n, path.c_str());
        }
    }
}
#else
namespace sotc_prof { inline void start() {} inline void dump(bool = true, const char * = nullptr) {} } // Windows: no SIGPROF
#endif
bool ps2xGsBridgeScreenshot(const char *path);   // gs_frontend.cpp (PCSX2 GS bridge)
namespace sotc_vif_trace { void dump(); }

namespace
{
    constexpr uint32_t kRamMask = PS2_RAM_MASK;   // was 0x01FFFFFF: with the RAM64 test builds file loads into the moved heap (above 32 MB) landed 32 MB too low, the picture stayed black (19 Nov)

    inline uint32_t arg(R5900Context *ctx, int reg) { return GPR_U32(ctx, reg); }
    inline void ret(R5900Context *ctx, int32_t v) { SET_GPR_S32(ctx, 2, v); }

    // Return to the caller like a leaf function: the generated dispatcher expects pc = $ra.
    inline void leave(R5900Context *ctx) { ctx->pc = GPR_U32(ctx, 31); }

    // --- Debug console (DECI2 / TTY) -----------------------------------------------------
    // The SDK routes printf through sceTtyWrite -> DECI2, which waits forever for a dev-kit
    // host. On a retail-like system we just print to stdout.
    void sotc_sceTtyWrite(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t buf = arg(ctx, 5), len = arg(ctx, 6);
        std::string s;
        s.reserve(len);
        for (uint32_t i = 0; i < len && i < 4096; ++i)
            s.push_back(static_cast<char>(rdram[(buf + i) & kRamMask]));
        std::fwrite("[TS2] ", 1, 7, stdout);
        std::fwrite(s.data(), 1, s.size(), stdout);
        if (s.empty() || s.back() != '\n') std::fputc('\n', stdout);
        std::fflush(stdout);
        ret(ctx, static_cast<int32_t>(len));
        leave(ctx);
    }
    void sotc_ret0(uint8_t *, R5900Context *ctx, PS2Runtime *) { ret(ctx, 0); leave(ctx); }
    void sotc_ret1(uint8_t *, R5900Context *ctx, PS2Runtime *) { ret(ctx, 1); leave(ctx); }
    void sotc_retm1(uint8_t *, R5900Context *ctx, PS2Runtime *) { ret(ctx, -1); leave(ctx); }

    // --- CD file table ---------------------------------------------------------------------
    // The PAL data archive spans NICO.DAT + XAB..XAE, which sit back to back on the disc; the
    // game computes sector numbers across all five. The runtime's own sceCdSearchFile hands
    // out pseudo LSNs per file, so we answer with the real LSNs of the disc and let sceCdRead
    // read them from the ISO (PS2Runtime IoPaths::cdImage).
    struct CdEntry { const char *name; uint32_t lsn; uint32_t size; };
    constexpr CdEntry kCdFiles[] = {
        {"SYSTEM.CNF", 293, 56},           {"SCES_533.26", 294, 229888},
        {"IOPRP300.IMG", 407, 275345},     {"MODULES\\SIO2MAN.IRX", 542, 6641},
        {"MODULES\\DBCMAN.IRX", 546, 15653}, {"MODULES\\SIO2D.IRX", 554, 11289},
        {"MODULES\\DS1O_D.IRX", 560, 10469}, {"STARTUP.XFF", 566, 26},
        {"KERNEL.XFF", 567, 419668},       {"MODULES\\LIBSD.IRX", 772, 30085},
        {"SG2IOPM1.IRX", 787, 27717},      {"MODULES\\MC2_D.IRX", 801, 20269},
        {"MANAGER.XFF", 811, 1732264},     {"GAMECORE.XFF", 1657, 2157144},
        {"MODULES2\\MCMAN.IRX", 2711, 96181}, {"MODULES2\\MCSERV.IRX", 2758, 7385},
        {"NICO.DAT", 2762, 1073741824u},   {"XAB", 527050, 1073741824u},
        {"XAC", 1051338, 1073741824u},     {"XAD", 1575626, 1073741824u},
        {"XAE", 2099914, 314316264u},
    };

    std::string normCdName(std::string n)
    {
        for (auto &c : n) c = (c == '/') ? '\\' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const auto colon = n.find(':');
        if (colon != std::string::npos) n = n.substr(colon + 1);
        while (!n.empty() && n.front() == '\\') n.erase(0, 1);
        const auto semi = n.find(';');
        if (semi != std::string::npos) n.resize(semi);
        while (!n.empty() && n.back() == '.') n.pop_back();
        return n;
    }

    // int sceCdSearchFile(sceCdlFILE *fp, const char *name);  sceCdlFILE = {u32 lsn, u32 size, char name[16], u8 date[8]}
    void sotc_sceCdSearchFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t fp = arg(ctx, 4), namePtr = arg(ctx, 5);
        std::string name;
        for (uint32_t i = 0; i < 255; ++i)
        {
            const char c = static_cast<char>(rdram[(namePtr + i) & kRamMask]);
            if (!c) break;
            name.push_back(c);
        }
        const std::string key = normCdName(name);
        for (const auto &e : kCdFiles)
        {
            if (key == e.name)
            {
                uint8_t *out = rdram + (fp & kRamMask);
                std::memset(out, 0, 32);
                std::memcpy(out + 0, &e.lsn, 4);
                std::memcpy(out + 4, &e.size, 4);
                const std::string leaf = key.substr(key.rfind('\\') == std::string::npos ? 0 : key.rfind('\\') + 1);
                std::strncpy(reinterpret_cast<char *>(out + 8), leaf.c_str(), 15);
                std::fprintf(stderr, "[TS2] sceCdSearchFile %s -> lsn %u size %u\n", name.c_str(), e.lsn, e.size);
                ret(ctx, 1);
                leave(ctx);
                return;
            }
        }
        std::fprintf(stderr, "[TS2] sceCdSearchFile %s -> not found\n", name.c_str());
        ret(ctx, 0);
        leave(ctx);
    }

    // Use the original disc image for sector reads: $SOTC_ISO, else the first *.iso next to the
    // boot ELF or one directory above it.
    // File access to the disc image (up to 4.7 GB): on Windows long is 32 bits -> 64-bit seek and Unicode path
    std::FILE *ts2Oeffnen(const std::filesystem::path &p)
    {
#ifdef _WIN32
        return ::_wfopen(p.c_str(), L"rb");
#else
        return std::fopen(p.c_str(), "rb");
#endif
    }
    bool ts2Seek(std::FILE *f, uint64_t off)
    {
#ifdef _WIN32
        return ::_fseeki64(f, static_cast<__int64>(off), SEEK_SET) == 0;
#else
        return fseeko(f, static_cast<off_t>(off), SEEK_SET) == 0;
#endif
    }
    void configureIso()
    {
        PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
        std::filesystem::path iso;
        if (const char *env = std::getenv("TS2_ISO"); env && *env) iso = env;
        else if (const char *env2 = std::getenv("SOTC_ISO"); env2 && *env2) iso = env2;
        for (const auto &dir : {paths.elfDirectory, paths.elfDirectory.parent_path()})
        {
            if (!iso.empty() || dir.empty()) break;
            std::error_code ec;
            for (const auto &de : std::filesystem::directory_iterator(dir, ec))
            {
                auto ext = de.path().extension().string();
                for (auto &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (ext == ".iso") { iso = de.path(); break; }
            }
        }
        if (iso.empty())
        {
            std::fprintf(stderr, "[TS2 override] WARNING: no ISO found (set TS2_ISO); sector reads will fail\n");
            return;
        }
        paths.cdImage = iso;
        PS2Runtime::setIoPaths(paths);
        std::fprintf(stderr, "[TS2 override] CD image: %s\n", iso.string().c_str());
    }

    extern std::atomic<uint32_t> g_wakeups, g_iwakeups;
    std::atomic<uint32_t> g_vblankHits{0}, g_gsIrqHits{0};
    // --- lock-delta tracing (SOTC_LOCKDELTA=0xFUNC,0xFUNC,...): net change of the KERNEL
    //     object-system lock count (0x1DC9D0) across each call of the listed functions.
    struct DeltaSlot { uint32_t addr = 0; PS2Runtime::RecompiledFunction orig = nullptr; std::atomic<int64_t> delta{0}; std::atomic<uint32_t> calls{0}; };
    DeltaSlot g_deltaSlots[32];
    inline int32_t lockCount(uint8_t *r) { int32_t v; std::memcpy(&v, r + 0x1DC9D0u, 4); return v; }
    template <int I>
    void deltaWrapper(uint8_t *r, R5900Context *c, PS2Runtime *rt)
    {
        const int32_t before = lockCount(r);
        g_deltaSlots[I].orig(r, c, rt);
        g_deltaSlots[I].delta += lockCount(r) - before;
        ++g_deltaSlots[I].calls;
    }
    template <int... Is>
    constexpr std::array<PS2Runtime::RecompiledFunction, sizeof...(Is)> makeDeltaWrappers(std::integer_sequence<int, Is...>)
    { return {deltaWrapper<Is>...}; }

    // --- module placement report: after KERNEL's isysLaunchModule relocated a module, print
    //     where its sections ended up (compare with docs/placement.json). Always on.
    PS2Runtime::RecompiledFunction g_origLaunchModule = nullptr;
    void reportModule(uint8_t *r, uint32_t hdr)
    {
        auto rd = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & kRamMask), 4); return v; };
        hdr &= kRamMask;
        const uint32_t nsec = rd(hdr + 64), sectab = rd(hdr + 48) & kRamMask, names = rd(hdr + 68) & kRamMask, shstr = rd(hdr + 72) & kRamMask;
        const uint32_t nsym = rd(hdr + 36), symtab = rd(hdr + 40) & kRamMask;
        std::fprintf(stderr, "[TS2 placement] module header 0x%08X sections:", hdr);
        int bssIdx = -1;
        for (uint32_t i = 0; i < nsec && i < 64; ++i)
        {
            const char *nm = reinterpret_cast<const char *>(r + ((shstr + rd(names + 4 * i)) & kRamMask));
            const uint32_t ptr = rd(sectab + 0x20 * i + 4) & kRamMask, size = rd(sectab + 0x20 * i + 8);
            if (std::strcmp(nm, ".bss") == 0) bssIdx = static_cast<int>(i);
            if (size && (std::strcmp(nm, ".text") == 0 || std::strcmp(nm, ".data") == 0 || std::strcmp(nm, ".rodata") == 0 ||
                         std::strcmp(nm, ".vutext") == 0))
                std::fprintf(stderr, " %s=0x%08X(0x%X)", nm, ptr, size);
        }
        // .bss is not in the section table: report relocated values of the first bss symbols
        int shown = 0;
        for (uint32_t i = 0; i < nsym && shown < 2; ++i)
        {
            const uint32_t value = rd(symtab + 16 * i + 4);
            uint16_t shndx; std::memcpy(&shndx, r + ((symtab + 16 * i + 14) & kRamMask), 2);
            if (bssIdx >= 0 && shndx == static_cast<uint16_t>(bssIdx))
            { std::fprintf(stderr, " bsssym#%u=0x%08X", i, value & kRamMask); ++shown; }
        }
        std::fprintf(stderr, "\n");
    }

    // lock-balance tracing for the KERNEL object system (SOTC_TRACE_OBJLOCK=1)
    std::mutex g_objLockMutex;
    std::map<uint32_t, uint32_t> g_objWaitByRa, g_objSigByRa;
    // --- Debug watchdog (SOTC_WATCHDOG=<seconds>): periodically dump guest thread states ---
#if defined(__linux__)
    // ---- SOTC_HWWATCH: in-process hardware write watchpoint (perf_event breakpoint) on one guest word ----
    int g_hwWatchFd = -1;
    volatile uint32_t *g_hwWatchHost = nullptr;
    volatile uint32_t g_hwWatchGuest = 0;
    volatile int g_hwWatchHits = 0;
    volatile uint32_t *g_hwFixedHost[4] = {};
    uint32_t g_hwFixedGuest[4] = {};
    uint32_t g_hwFixedLast[4] = {};
    void hwWatchSignal(int sig, siginfo_t *info, void *uctx)
    {
        // fixed watches: report every change (with value) regardless of filter
        for (int k = 0; k < 4; ++k)
        {
            if (!g_hwFixedHost[k]) continue;
            const uint32_t v = *g_hwFixedHost[k];
            if (v == g_hwFixedLast[k]) continue;
            g_hwFixedLast[k] = v;
            if (g_hwWatchHits >= 4000) return;
            ++g_hwWatchHits;
            char head[128];
            const int n = std::snprintf(head, sizeof(head), "[TS2 HWFIX] guest 0x%08X <- 0x%08X bt:", g_hwFixedGuest[k], v);
            (void)!write(2, head, static_cast<size_t>(n));
            void *frames[8];
            const int depth = backtrace(frames, 8);
            char line[256];
            int len = 0;
            for (int f = 2; f < depth; ++f)
            {
                Dl_info dinfo{};
                const uintptr_t base = (dladdr(frames[f], &dinfo) && dinfo.dli_fbase) ? reinterpret_cast<uintptr_t>(dinfo.dli_fbase) : 0u;
                len += std::snprintf(line + len, sizeof(line) - static_cast<size_t>(len), " +0x%lx", static_cast<unsigned long>(reinterpret_cast<uintptr_t>(frames[f]) - base));
            }
            line[len++] = '\n';
            (void)!write(2, line, static_cast<size_t>(len));
        }
        (void)sig; (void)info; (void)uctx;
        if (!g_hwWatchHost || g_hwWatchHits >= 2000)
            return;
        const uint32_t v = *g_hwWatchHost;
        // only interesting: values that are neither 0 nor a plausible code address
        if (v == 0u || (v >= 0x00100000u && v < 0x01600000u && (v & 3u) == 0u))
            return;
        ++g_hwWatchHits;
        char head[128];
        const int n = std::snprintf(head, sizeof(head), "[TS2 HWWATCH] guest 0x%08X <- 0x%08X bt:", g_hwWatchGuest, v);
        (void)!write(2, head, static_cast<size_t>(n));
        void *frames[8];
        const int depth = backtrace(frames, 8);
        char line[256];
        int len = 0;
        for (int k = 2; k < depth; ++k)
        {
            Dl_info info{};
            const uintptr_t base = (dladdr(frames[k], &info) && info.dli_fbase) ? reinterpret_cast<uintptr_t>(info.dli_fbase) : 0u;
            len += std::snprintf(line + len, sizeof(line) - static_cast<size_t>(len), " +0x%lx", static_cast<unsigned long>(reinterpret_cast<uintptr_t>(frames[k]) - base));
        }
        line[len++] = '\n';
        (void)!write(2, line, static_cast<size_t>(len));
    }
    void hwWatchArmFixed(uint8_t *rdram, const char *list)
    {
        struct sigaction sa{};
        sa.sa_sigaction = hwWatchSignal;
        sa.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGIO, &sa, nullptr);
        int k = 0;
        for (const char *p = list; *p && k < 4;)
        {
            char *end = nullptr;
            const uint32_t guest = static_cast<uint32_t>(std::strtoul(p, &end, 0));
            p = (*end == ',') ? end + 1 : end;
            struct perf_event_attr attr{};
            attr.type = PERF_TYPE_BREAKPOINT;
            attr.size = sizeof(attr);
            attr.bp_type = HW_BREAKPOINT_W;
            attr.bp_addr = reinterpret_cast<uint64_t>(rdram + (guest & kRamMask));
            attr.bp_len = HW_BREAKPOINT_LEN_4;
            attr.sample_period = 1;
            attr.wakeup_events = 1;
            attr.exclude_kernel = 1;
            attr.exclude_hv = 1;
            const int fd = static_cast<int>(syscall(__NR_perf_event_open, &attr, 0, -1, -1, 0));
            if (fd < 0) { std::fprintf(stderr, "[TS2 HWFIX] perf_event_open failed: %s\n", std::strerror(errno)); return; }
            fcntl(fd, F_SETFL, O_ASYNC);
            struct f_owner_ex owner{F_OWNER_TID, static_cast<pid_t>(syscall(SYS_gettid))};
            fcntl(fd, F_SETOWN_EX, &owner);
            fcntl(fd, F_SETSIG, SIGIO);
            g_hwFixedHost[k] = reinterpret_cast<volatile uint32_t *>(rdram + (guest & kRamMask));
            g_hwFixedGuest[k] = guest;
            g_hwFixedLast[k] = *g_hwFixedHost[k];
            ioctl(fd, PERF_EVENT_IOC_RESET, 0);
            ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
            std::fprintf(stderr, "[TS2 HWFIX] armed 0x%08X\n", guest);
            ++k;
            if (end == p && *p) break;
        }
    }

    void hwWatchArm(uint8_t *rdram, uint32_t guest)
    {
        static bool init = false;
        if (!init)
        {
            init = true;
            struct sigaction sa{};
            sa.sa_sigaction = hwWatchSignal;
            sa.sa_flags = SA_SIGINFO | SA_RESTART;
            sigemptyset(&sa.sa_mask);
            sigaction(SIGIO, &sa, nullptr);
        }
        if (g_hwWatchFd >= 0) { close(g_hwWatchFd); g_hwWatchFd = -1; }
        struct perf_event_attr attr{};
        attr.type = PERF_TYPE_BREAKPOINT;
        attr.size = sizeof(attr);
        attr.bp_type = HW_BREAKPOINT_W;
        attr.bp_addr = reinterpret_cast<uint64_t>(rdram + (guest & kRamMask));
        attr.bp_len = HW_BREAKPOINT_LEN_4;
        attr.sample_period = 1;
        attr.wakeup_events = 1;
        attr.exclude_kernel = 1;
        attr.exclude_hv = 1;
        const int fd = static_cast<int>(syscall(__NR_perf_event_open, &attr, 0, -1, -1, 0));
        if (fd < 0)
        {
            static bool warned = false;
            if (!warned) { warned = true; std::fprintf(stderr, "[TS2 HWWATCH] perf_event_open failed: %s\n", std::strerror(errno)); }
            return;
        }
        fcntl(fd, F_SETFL, O_ASYNC);
        struct f_owner_ex owner{F_OWNER_TID, static_cast<pid_t>(syscall(SYS_gettid))};
        fcntl(fd, F_SETOWN_EX, &owner);
        fcntl(fd, F_SETSIG, SIGIO);
        {
            static uint32_t lastArm = 0; static int armLogs = 0;
            if (guest != lastArm && armLogs < 60) { ++armLogs; lastArm = guest; std::fprintf(stderr, "[TS2 HWWATCH] arm 0x%08X\n", guest); }
        }
        g_hwWatchHost = reinterpret_cast<volatile uint32_t *>(rdram + (guest & kRamMask));
        g_hwWatchGuest = guest;
        g_hwWatchFd = fd;
        ioctl(fd, PERF_EVENT_IOC_RESET, 0);
        ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
    }

#endif // __linux__ (HWWATCH)

    // SOTC_MEMWATCH=0xADDR[,0xADDR]: poll guest words every ~200us and report changes with the running thread.
    void startMemWatch(PS2Runtime &runtime)
    {
        const char *mw = std::getenv("SOTC_MEMWATCH");
        if (!mw || !*mw)
            return;
        std::vector<uint32_t> addrs;
        for (const char *p = mw; *p;)
        {
            char *end = nullptr;
            addrs.push_back(static_cast<uint32_t>(std::strtoul(p, &end, 0)));
            p = (*end == ',') ? end + 1 : end;
            if (end == p && *p != 0) break;
        }
        PS2Runtime *rt = &runtime;
        std::thread([rt, addrs]() {
            const uint8_t *ram = nullptr;
            while (!(ram = rt->memory().getRDRAM()))
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            std::vector<uint32_t> last(addrs.size(), 0u);
            for (size_t i = 0; i < addrs.size(); ++i) std::memcpy(&last[i], ram + (addrs[i] & kRamMask), 4);
            int reports = 0;
            while (reports < 200)
            {
                for (size_t i = 0; i < addrs.size(); ++i)
                {
                    uint32_t v; std::memcpy(&v, ram + (addrs[i] & kRamMask), 4);
                    if (v != last[i])
                    {
                        const EeKernelSnapshot snap = rt->eeScheduler().snapshot();
                        int pc = 0;
                        for (const auto &t : snap.threads) if (t.id == snap.runningThreadId) pc = (int)t.pc;
                        std::fprintf(stderr, "[TS2 memwatch] 0x%08X: %08X -> %08X (running thread %d, last pc 0x%08X, vsync %llu)\n",
                                     addrs[i], last[i], v, snap.runningThreadId, pc, (unsigned long long)rt->memory().gs().vsyncTick.load());
                        last[i] = v; ++reports;
                    }
                }
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        }).detach();
    }

#if defined(__linux__)
    // SOTC_WPROT=0xADDR: write-protect the host page holding this guest address and print a host
    // backtrace on the first write into [addr, addr+0x40). Used to find stray DMA/HLE writes.
    uintptr_t g_wprotPage = 0, g_wprotLo = 0, g_wprotHi = 0;
    std::atomic<int> g_wprotHits{0};
    void wprotHandler(int, siginfo_t *si, void *)
    {
        const uintptr_t a = reinterpret_cast<uintptr_t>(si->si_addr);
        const long ps = sysconf(_SC_PAGESIZE);
        if (a < g_wprotPage || a >= g_wprotPage + ps)
        {
            signal(SIGSEGV, SIG_DFL);
            return;
        }
        mprotect(reinterpret_cast<void *>(g_wprotPage), ps, PROT_READ | PROT_WRITE);
        if (a >= g_wprotLo && a < g_wprotHi && g_wprotHits.fetch_add(1) < 40)
        {
            static const char msg[] = "[TS2 wprot] write into watched range, backtrace:\n";
            write(2, msg, sizeof(msg) - 1);
            void *bt[48];
            const int n = backtrace(bt, 48);
            backtrace_symbols_fd(bt, n, 2);
        }
    }
    void startWriteProtect(PS2Runtime &runtime)
    {
        const char *w = std::getenv("SOTC_WPROT");
        if (!w || !*w)
            return;
        const uint32_t guest = static_cast<uint32_t>(std::strtoul(w, nullptr, 0));
        PS2Runtime *rt = &runtime;
        std::thread([rt, guest]() {
            uint8_t *ram = nullptr;
            while (!(ram = rt->memory().getRDRAM()))
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            std::this_thread::sleep_for(std::chrono::seconds(std::getenv("SOTC_WPROT_DELAY") ? std::atoi(std::getenv("SOTC_WPROT_DELAY")) : 20));
            const long ps = sysconf(_SC_PAGESIZE);
            g_wprotLo = reinterpret_cast<uintptr_t>(ram + guest);
            g_wprotHi = g_wprotLo + 0x10;
            g_wprotPage = g_wprotLo & ~static_cast<uintptr_t>(ps - 1);
            struct sigaction sa {};
            sa.sa_sigaction = wprotHandler;
            sa.sa_flags = SA_SIGINFO;
            sigaction(SIGSEGV, &sa, nullptr);
            std::fprintf(stderr, "[TS2 wprot] watching guest 0x%08X (host %p), exe maps:\n", guest, (void *)g_wprotLo);
            if (FILE *m = std::fopen("/proc/self/maps", "r"))
            {
                char line[512];
                while (std::fgets(line, sizeof(line), m))
                    if (std::strstr(line, "ps2EntryRunner") && std::strstr(line, "r-xp")) std::fputs(line, stderr);
                std::fclose(m);
            }
            while (g_wprotHits.load() < 40)
            {
                mprotect(reinterpret_cast<void *>(g_wprotPage), ps, PROT_READ);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }).detach();
    }

#else
    void startWriteProtect(PS2Runtime &) {} // Windows: no mprotect/SIGSEGV
#endif // __linux__ (WPROT)

    // ---- Test harness ----
    // SOTC_SHOT_TICKS=330,480,...  dump the render target (fbp 232, 512x416) at these vsync ticks
    // SOTC_SHOT_DIR=/path          where to put shot_<tick>.ppm (default /tmp)
    // SOTC_EXIT_TICK=N             print a summary line and exit at this vsync tick
    std::atomic<uint32_t> g_abortCount{0}, g_assertCount{0};
    void dumpFramePpm(PS2Runtime *rt, const std::string &path, unsigned fbp, unsigned fbw, unsigned psm, unsigned w, unsigned h)
    {
        // PCSX2 GS bridge active: save the picture the way PCSX2 outputs it (PNG next to the .ppm name)
        if (ps2xGsBridgeScreenshot((path.substr(0, path.size() - 4) + ".png").c_str()))
            return;
        if (FILE *f = std::fopen(path.c_str(), "wb"))
        {
            std::fprintf(f, "P6\n%u %u\n255\n", w, h);
            std::vector<unsigned char> row(w * 3u);
            // Consistent image: copy the whole VRAM at once (waits for the rasterizer with MTGS), then read from the
            // copy. Reading VRAM pixel by pixel would catch a half-redrawn frame with MTGS.
            rt->gs().refreshDisplaySnapshot();
            uint32_t snapSize = 0;
            uint8_t *snap = const_cast<uint8_t *>(rt->gs().lockDisplaySnapshot(snapSize));
            const bool useSnap = snap && psm == 0u && snapSize >= 4u * 1024u * 1024u;
            for (unsigned y = 0; y < h; ++y)
            {
                for (unsigned x = 0; x < w; ++x)
                {
                    const uint32_t c = useSnap ? GSMem::ReadCT32(snap, fbp * 32u, fbw, x, y) : rt->gs().ReadVram(psm, fbp * 32u, fbw, x, y);
                    row[x * 3u] = (unsigned char)c;
                    row[x * 3u + 1u] = (unsigned char)(c >> 8);
                    row[x * 3u + 2u] = (unsigned char)(c >> 16);
                }
                std::fwrite(row.data(), 1, row.size(), f);
            }
            rt->gs().unlockDisplaySnapshot();
            std::fclose(f);
        }
    }
    std::vector<uint64_t> g_shotTicks;
    size_t g_shotNext = 0;
    std::string g_shotDir = "/tmp";
    std::atomic<uint64_t> g_clipCalls[2], g_clipOut[2], g_clipNan[2], g_clipNanOut[2];
    int g_clipSamples = 0;
    std::mutex g_clipHistMutex;
    uint64_t g_clipHist[2][4] = {};
    std::mutex g_texTraceMutex;
    uint64_t g_texTraceCount = 0;
    int g_texTraceSamples = 0;
    uint64_t g_texTraceBytes = 0;
    std::map<uint32_t, uint64_t> g_texTraceByRa;
    uint64_t g_skipDrawUntil = 0;
    void (*g_subThreadReport)(uint64_t) = nullptr; // SOTC_TRACE_SUBTHREAD: report every 500 frames
    void (*g_oomReportNow)(uint64_t) = nullptr;    // SOTC_TRACE_OOM: report on a crash
    // Own walk through the partitions, modelled on iosDebugPartitionDump (0x1AB358 -> 0x1AA720), read-only:
    // Partition: +0x08 first block (words). Block header 0x20 bytes: +0x00 size (words), +0x08 next block,
    // +0x0C bit 24 used / bit 25 sub-partition (header at block+0x24), +0x18 caller PC (words).
    void sotcDumpPartition(const uint8_t *r, uint32_t part, int depth, const char *why)
    {
        if (depth > 6 || part >= PS2_RAM_SIZE) return;
        struct Agg { uint64_t bytes = 0; uint32_t n = 0; };
        std::unordered_map<uint32_t, Agg> perPc;
        uint64_t used = 0, freeB = 0, largestFree = 0;
        uint32_t nUsed = 0, nFree = 0, nSub = 0;
        std::vector<uint32_t> subs;
        uint32_t b = (Ps2FastRead32(r, part + 0x8u) & 0xFFFFFFu) << 2;
        for (int guard = 0; b != 0u && b < PS2_RAM_SIZE && guard < 400000; ++guard)
        {
            const uint32_t w0 = Ps2FastRead32(r, b), wC = Ps2FastRead32(r, b + 0xCu);
            const uint32_t size = (w0 & 0xFFFFFFu) << 2;
            if ((wC >> 24) & 1u)
            {
                used += size; ++nUsed;
                const uint32_t pc = (Ps2FastRead32(r, b + 0x18u) & 0xFFFFFFu) << 2;
                auto &a = perPc[pc]; a.bytes += size; ++a.n;
                if ((wC >> 25) & 1u) { ++nSub; subs.push_back(b + 0x24u); }
            }
            else { freeB += size; ++nFree; largestFree = std::max<uint64_t>(largestFree, size); }
            const uint32_t next = (Ps2FastRead32(r, b + 0x8u) & 0xFFFFFFu) << 2;
            if (next <= b) break;
            b = next;
        }
        std::vector<std::pair<uint32_t, Agg>> v(perPc.begin(), perPc.end());
        std::sort(v.begin(), v.end(), [](auto &x, auto &y) { return x.second.bytes > y.second.bytes; });
        std::fprintf(stderr, "[TS2 ptn] %s %*sPartition 0x%08X: belegt %.2f MB/%u, frei %.2f MB/%u (groesster %u B), Unterpartitionen %u; Halter:",
                     why, depth * 2, "", part, used / 1048576.0, nUsed, freeB / 1048576.0, nFree, (unsigned)largestFree, nSub);
        for (size_t i = 0; i < v.size() && i < 8; ++i)
            std::fprintf(stderr, " pc=0x%08X:%.2fMB/%u", v[i].first, v[i].second.bytes / 1048576.0, v[i].second.n);
        std::fprintf(stderr, "\n");
        for (uint32_t sp : subs)
        {
            // print sub-partitions individually only from 256 KB up
            const uint32_t blk = sp - 0x24u;
            if (((Ps2FastRead32(r, blk) & 0xFFFFFFu) << 2) >= 0x40000u) sotcDumpPartition(r, sp, depth + 1, why);
        }
    }
    // SOTC_COUNT_FUNCS=addr,addr,... : count calls of arbitrary guest functions (load vs. unload).
    constexpr int kCountSlots = 32;
    PS2Runtime::RecompiledFunction g_countOrig[kCountSlots] = {};
    uint32_t g_countAddr[kCountSlots] = {};
    std::atomic<uint64_t> g_countHits[kCountSlots] = {};
    int g_countN = 0;
    // SOTC_CALLERS=1 in addition: a histogram of return addresses ($ra) per counted function -> who calls how often?
    bool g_countCallers = false;
    std::mutex g_callerMutex;
    std::unordered_map<uint32_t, uint64_t> g_callerHist[kCountSlots];
    template <int N>
    void countTrampoline(uint8_t *r, R5900Context *c, PS2Runtime *rt)
    {
        const uint64_t h = g_countHits[N].fetch_add(1, std::memory_order_relaxed) + 1;
        // direct print (also while the game thread is stuck and no VBlank report comes): 1st, 10th, 100th ... call
        // and every 100000th, with the caller
        if (h == 1 || h == 10 || h == 100 || h == 1000 || h == 10000 || h % 100000 == 0)
            std::fprintf(stderr, "[zaehler] 0x%X call %llu from ra=%08X a0=%08X\n", g_countAddr[N], (unsigned long long)h, GPR_U32(c, 31), GPR_U32(c, 4));
        if (g_countCallers)
        {
            std::lock_guard<std::mutex> lk(g_callerMutex);
            ++g_callerHist[N][GPR_U32(c, 31)];
        }
        g_countOrig[N](r, c, rt);
    }
    template <int... I>
    constexpr std::array<PS2Runtime::RecompiledFunction, sizeof...(I)> makeCountTramps(std::integer_sequence<int, I...>)
    { return {&countTrampoline<I>...}; }
    const auto g_countTramps = makeCountTramps(std::make_integer_sequence<int, kCountSlots>{});
    uint64_t g_drawWindow = 0;
    void harnessOnVBlank(PS2Runtime *rt)
    {
        const uint64_t tick = rt->memory().gs().vsyncTick.load();
        if (g_subThreadReport && tick % 500u == 0u)
            g_subThreadReport(tick);
        if (g_countN > 0 && tick % 500u == 0u)
        {
            std::fprintf(stderr, "[TS2 zaehler] vsync=%llu", (unsigned long long)tick);
            for (int i = 0; i < g_countN; ++i)
                std::fprintf(stderr, " 0x%X=%llu", g_countAddr[i], (unsigned long long)g_countHits[i].load());
            std::fprintf(stderr, "\n");
            if (g_countCallers)
            {
                std::lock_guard<std::mutex> lk(g_callerMutex);
                for (int i = 0; i < g_countN; ++i)
                {
                    if (g_callerHist[i].empty()) continue;
                    std::vector<std::pair<uint32_t, uint64_t>> v(g_callerHist[i].begin(), g_callerHist[i].end());
                    std::sort(v.begin(), v.end(), [](auto &a, auto &b) { return a.second > b.second; });
                    std::fprintf(stderr, "[TS2 aufrufer] 0x%X:", g_countAddr[i]);
                    for (size_t k = 0; k < v.size() && k < 8; ++k) std::fprintf(stderr, " ra=0x%08X:%llu", v[k].first, (unsigned long long)v[k].second);
                    std::fprintf(stderr, "\n");
                }
            }
        }
        if (g_skipDrawUntil != 0u)
        {
            // Also open a draw window during the lead-in before each screenshot (otherwise all lead-in frames are black).
            const uint64_t win = g_drawWindow ? g_drawWindow : 20u;
            const bool nearShot = g_shotNext < g_shotTicks.size() && tick + win >= g_shotTicks[g_shotNext];
            const bool skip = tick < g_skipDrawUntil && !nearShot;
            if (nearShot && tick < g_skipDrawUntil)
                g_ps2xSkipDraws.store(false, std::memory_order_relaxed);
            else if (g_ps2xSkipDraws.load(std::memory_order_relaxed) != skip)
            {
                g_ps2xSkipDraws.store(skip, std::memory_order_relaxed);
                std::fprintf(stderr, "[TS2 test] skip draws %s at tick=%llu\n", skip ? "on" : "off", (unsigned long long)tick);
            }
            if (tick >= g_skipDrawUntil)
                g_skipDrawUntil = 0;
        }
        // SOTC_DRAW_WINDOW=N: after the lead-in, draw only in the N frames before each screenshot.
        else if (g_drawWindow != 0u)
        {
            const bool near = g_shotNext < g_shotTicks.size() && tick + g_drawWindow >= g_shotTicks[g_shotNext];
            const bool skip = !near;
            if (g_ps2xSkipDraws.load(std::memory_order_relaxed) != skip)
                g_ps2xSkipDraws.store(skip, std::memory_order_relaxed);
        }
        // SOTC_STATE_HIST=<tick>: histogram of GS draw states for exactly one frame (tick .. tick+1), in draw order.
        static const uint64_t histTick = [] { const char *e = std::getenv("SOTC_STATE_HIST"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
        if (histTick)
        {
            if (tick == histTick)
            {
                g_ps2xStateHist.store(true);
                if (const char *vd = std::getenv("SOTC_VU1_DUMP"); vd && *vd)
                    g_ps2xVu1DumpArm.store(std::atoi(vd));
            }
            // SOTC_STATE_HIST_SPAN=<n> (analysis, 1 Dec): count calls over n frames instead of one (default 1)
            else if (tick == histTick + [] { const char *e = std::getenv("SOTC_STATE_HIST_SPAN"); const unsigned long long n = e ? std::strtoull(e, nullptr, 10) : 1ull; return n ? n : 1ull; }() && g_ps2xStateHist.load())
            {
                g_ps2xStateHist.store(false);
                std::lock_guard<std::mutex> hl(g_ps2xStateHistMutex);
                std::fprintf(stderr, "[TS2 STATES] frame tick=%llu distinct=%zu\n", (unsigned long long)histTick, g_ps2xStateHistOrder.size());
                if (std::getenv("SOTC_DUMP_LAYOUT"))
                    if (FILE *f = std::fopen(sotcDbgFile("sotc_ram.bin").c_str(), "wb")) { std::fwrite(rt->memory().getRDRAM(), 1, PS2_RAM_SIZE, f); std::fclose(f); }
                for (const auto &k : g_ps2xStateHistOrder)
                    std::fprintf(stderr, "[TS2 STATES] %6llu x %s\n", (unsigned long long)g_ps2xStateHistMap[k], k.c_str());
                {
                    std::lock_guard<std::mutex> cl(g_ps2xCallHistMutex);
                    if (FILE *f = std::fopen(sotcDbgFile("sotc_callhist.txt").c_str(), "w"))
                    {
                        for (const auto &[pc, n] : g_ps2xCallHist) std::fprintf(f, "%08x %llu\n", pc, (unsigned long long)n);
                        std::fclose(f);
                    }
                    std::fprintf(stderr, "[TS2 STATES] call histogram: %zu distinct targets -> /tmp/sotc_callhist.txt\n", g_ps2xCallHist.size());
                }
                {
                    std::lock_guard<std::mutex> pl(g_ps2xVu1ProgMutex);
                    std::fprintf(stderr, "[TS2 STATES] VU1 programs (start pc: runs):");
                    for (const auto &[pc, n] : g_ps2xVu1ProgCount) std::fprintf(stderr, " 0x%X:%llu", pc, (unsigned long long)n);
                    std::fprintf(stderr, "\n");
                }
                std::fprintf(stderr, "[TS2 STATES] fogged tri vertices: fogcol=%06X z=[%llu..%llu] fog histogram (value:count):",
                             g_ps2xFogColor.load(), (unsigned long long)g_ps2xZMin.load(), (unsigned long long)g_ps2xZMax.load());
                for (int f = 0; f < 256; ++f)
                    if (const uint64_t n = g_ps2xFogHist[f].load()) std::fprintf(stderr, " %d:%llu", f, (unsigned long long)n);
                std::fprintf(stderr, "\n");
                {
                    std::lock_guard<std::mutex> sl(g_ps2xVtxSampleMutex);
                    for (const auto &line : g_ps2xVtxSamples)
                        std::fprintf(stderr, "[TS2 STATES] tri %s\n", line.c_str());
                }
            }
        }
        static const bool kEnv_SOTC_TRACE_MODELCLIP = std::getenv("SOTC_TRACE_MODELCLIP") != nullptr;
        if (kEnv_SOTC_TRACE_MODELCLIP && tick % 50u == 0u)
        {
            std::lock_guard<std::mutex> lock(g_clipHistMutex);
            std::fprintf(stderr, "[TS2 MODELCLIP] tick=%llu skin: <=-2:%llu (-2,0):%llu 0:%llu >0:%llu | solid: <=-2:%llu (-2,0):%llu 0:%llu >0:%llu\n",
                         (unsigned long long)tick,
                         (unsigned long long)g_clipHist[0][0], (unsigned long long)g_clipHist[0][1], (unsigned long long)g_clipHist[0][2], (unsigned long long)g_clipHist[0][3],
                         (unsigned long long)g_clipHist[1][0], (unsigned long long)g_clipHist[1][1], (unsigned long long)g_clipHist[1][2], (unsigned long long)g_clipHist[1][3]);
            std::memset(g_clipHist, 0, sizeof(g_clipHist));
        }
        static const bool tracePrims = std::getenv("SOTC_TRACE_PRIMS") != nullptr;
        if (tracePrims && tick % 25u == 0u)
        {
            uint64_t c[8];
            for (int k = 0; k < 8; ++k) c[k] = g_ps2xPrimCount[k].exchange(0);
            std::fprintf(stderr, "[TS2 PRIMS] tick=%llu (25 frames) point=%llu line=%llu strip=%llu tri=%llu tristrip=%llu trifan=%llu sprite=%llu textured=%llu\n",
                         (unsigned long long)tick, (unsigned long long)c[0], (unsigned long long)(c[1] + c[2]), (unsigned long long)c[2],
                         (unsigned long long)c[3], (unsigned long long)c[4], (unsigned long long)c[5], (unsigned long long)c[6],
                         (unsigned long long)g_ps2xPrimTex.exchange(0));
        }
        if (g_shotNext >= g_shotTicks.size())
            return;
        while (g_shotNext < g_shotTicks.size() && tick >= g_shotTicks[g_shotNext])
        {
            char name[64];
            std::snprintf(name, sizeof(name), "/shot_%05llu.ppm", (unsigned long long)g_shotTicks[g_shotNext]);
            dumpFramePpm(rt, g_shotDir + name, 232, 8, 0, 512, 416);
            std::fprintf(stderr, "[TS2 test] shot tick=%llu\n", (unsigned long long)g_shotTicks[g_shotNext]);
            ++g_shotNext;
        }
    }
    void startTestHarness(PS2Runtime &runtime)
    {
        if (const char *sk = std::getenv("SOTC_SKIP_DRAW_UNTIL"); sk && *sk)
        {
            g_skipDrawUntil = std::strtoull(sk, nullptr, 10);
            g_ps2xSkipDraws.store(g_skipDrawUntil != 0u);
        }
        if (const char *dw = std::getenv("SOTC_DRAW_WINDOW"); dw && *dw)
            g_drawWindow = std::strtoull(dw, nullptr, 10);
        const char *shots = std::getenv("SOTC_SHOT_TICKS");
        const char *exitTick = std::getenv("SOTC_EXIT_TICK");
        if ((!shots || !*shots) && (!exitTick || !*exitTick))
            return;
        std::vector<uint64_t> ticks;
        if (shots)
            for (const char *p = shots; *p;)
            {
                char *end = nullptr;
                const bool rel = *p == '+';   // "+N" = N VBlanks after TS2_ANKER fired (turned absolute at the anchor)
                ticks.push_back((rel ? (1ull << 62) : 0ull) + std::strtoull(p + (rel ? 1 : 0), &end, 10));
                p = (*end == ',') ? end + 1 : end;
                if (end == p && *p) break;
            }
        std::sort(ticks.begin(), ticks.end());
        const uint64_t stopAt = exitTick ? (*exitTick == '+' ? (1ull << 62) + std::strtoull(exitTick + 1, nullptr, 10) : std::strtoull(exitTick, nullptr, 10)) : 0u;
        const std::string dir = std::getenv("SOTC_SHOT_DIR") ? std::getenv("SOTC_SHOT_DIR") : "/tmp";
        g_shotTicks = ticks;
        g_shotDir = dir;
        PS2Runtime *rt = &runtime;
        std::thread([rt, stopAt]() {
            const auto t0 = std::chrono::steady_clock::now();
            for (;;)
            {
                const uint64_t tick = rt->memory().gs().vsyncTick.load();
                const uint64_t stopEff = stopAt >= (1ull << 62) ? (g_ts2Anker == ~0ull ? ~0ull : g_ts2Anker + (stopAt - (1ull << 62))) : stopAt;
                if (stopAt && tick >= stopEff)
                {
                    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    std::fprintf(stderr, "[TS2 test] done tick=%llu seconds=%.1f fps=%.2f aborts=%u asserts=%u\n",
                                 (unsigned long long)tick, secs, secs > 0 ? tick / secs : 0.0, g_abortCount.load(), g_assertCount.load());
                    sotc_prof::dump();
                    ::ps2xGsBridgeCaptureEnd();
                    std::fflush(stderr);
                    std::fflush(stdout);
                    #ifdef SOTC_PGO_GEN
                    __gcov_dump(); // PGO run: write the profile
#endif
                    std::_Exit(0);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }).detach();
    }

#if defined(__linux__)
    // Hang report (always on, without gdb, also on the Steam Deck): if the displayed frame buffer (DISPFB) does not change
    // for a while (8 s, loading pauses are shorter) although VBlanks keep coming and the port menu is closed, the EE threads (status/wait/PC),
    // semaphores and the host stacks of all threads (resolved through the program's symbol table) are written to the log
    // once. After that only again after the next frame flip. TS2_HAENGERBERICHT=0 turns it off.
    namespace haenger
    {
        constexpr int kMaxTiefe = 40;
        struct Abzug { std::atomic<int> tid{0}; int n = 0; void *adr[kMaxTiefe]; std::atomic<bool> fertig{false}; };
        Abzug g_abzug[96];
        std::atomic<int> g_slot{-1};
        void sigHandler(int)
        {
            const int i = g_slot.load();
            if (i < 0 || i >= 96) return;
            g_abzug[i].n = backtrace(g_abzug[i].adr, kMaxTiefe);
            g_abzug[i].fertig.store(true);
        }
        struct Sym { uintptr_t a; uintptr_t g; std::string n; };
        std::vector<Sym> g_syms; uintptr_t g_basis = 0, g_symBasis = 0;
        void ladeSymbole()
        {
            Dl_info di{};
            if (dladdr(reinterpret_cast<void *>(&ladeSymbole), &di)) g_basis = reinterpret_cast<uintptr_t>(di.dli_fbase);
            std::FILE *f = std::fopen("/proc/self/exe", "rb");
            if (!f) return;
            std::vector<uint8_t> d; uint8_t buf[1 << 16]; size_t k;
            while ((k = std::fread(buf, 1, sizeof(buf), f)) > 0) d.insert(d.end(), buf, buf + k);
            std::fclose(f);
            if (d.size() < 64 || std::memcmp(d.data(), "\x7f" "ELF", 4) != 0 || d[4] != 2) return;
            // ET_EXEC (Zig package): symbol values are absolute addresses; ET_DYN (PIE): relative to the load address
            g_symBasis = (d[0x10] == 2) ? 0u : g_basis;
            auto u16 = [&](size_t o) { uint16_t v; std::memcpy(&v, d.data() + o, 2); return v; };
            auto u32 = [&](size_t o) { uint32_t v; std::memcpy(&v, d.data() + o, 4); return v; };
            auto u64 = [&](size_t o) { uint64_t v; std::memcpy(&v, d.data() + o, 8); return v; };
            const uint64_t shoff = u64(0x28); const uint16_t shentsize = u16(0x3A), shnum = u16(0x3C);
            for (uint16_t i = 0; i < shnum; ++i)
            {
                const size_t sh = shoff + size_t(i) * shentsize;
                if (sh + 64 > d.size() || u32(sh + 4) != 2) continue;   // SHT_SYMTAB
                const uint64_t off = u64(sh + 0x18), size = u64(sh + 0x20), ent = u64(sh + 0x38); const uint32_t link = u32(sh + 0x28);
                const size_t strsh = shoff + size_t(link) * shentsize; const uint64_t stroff = u64(strsh + 0x18);
                for (uint64_t o = off; ent && o + ent <= off + size && o + 24 <= d.size(); o += ent)
                {
                    if ((d[o + 4] & 0xF) != 2) continue;   // STT_FUNC
                    const uint64_t val = u64(o + 8), sz = u64(o + 16);
                    if (!val) continue;
                    const char *name = reinterpret_cast<const char *>(d.data() + stroff + u32(o));
                    g_syms.push_back({uintptr_t(val), uintptr_t(sz ? sz : 1), name});
                }
            }
            std::sort(g_syms.begin(), g_syms.end(), [](const Sym &a, const Sym &b) { return a.a < b.a; });
        }
        std::string aufloesen(void *p)
        {
            const uintptr_t a = reinterpret_cast<uintptr_t>(p) - g_symBasis;
            auto it = std::upper_bound(g_syms.begin(), g_syms.end(), a, [](uintptr_t v, const Sym &s) { return v < s.a; });
            char t[64];
            if (it != g_syms.begin()) { --it; if (a - it->a < (it->g > 1 ? it->g : uintptr_t(0x1000))) { std::snprintf(t, sizeof t, "+0x%lx", (unsigned long)(a - it->a)); return it->n + t; } }
            Dl_info di{};
            if (dladdr(p, &di) && di.dli_sname) { std::snprintf(t, sizeof t, "+0x%lx", (unsigned long)(reinterpret_cast<uintptr_t>(p) - reinterpret_cast<uintptr_t>(di.dli_saddr))); return std::string(di.dli_sname) + t; }
            if (g_basis && reinterpret_cast<uintptr_t>(p) >= g_basis && reinterpret_cast<uintptr_t>(p) - g_basis < (uintptr_t(1) << 31))
                std::snprintf(t, sizeof t, "exe+0x%lx", (unsigned long)(reinterpret_cast<uintptr_t>(p) - g_basis));
            else std::snprintf(t, sizeof t, "%p", p);
            return t;
        }
        void bericht(PS2Runtime *rt, uint64_t seitTick)
        {
            std::fprintf(stderr, "===== TS2 HANG REPORT: no new frame since VBlank %llu (now %llu) =====\n",
                         (unsigned long long)seitTick, (unsigned long long)rt->memory().gs().vsyncTick.load());
            const EeKernelSnapshot snap = rt->eeScheduler().snapshot();
            std::fprintf(stderr, "EE: running=%d cycle=%llu\n", snap.runningThreadId, (unsigned long long)snap.eeCycle);
            for (const auto &t : snap.threads)
                std::fprintf(stderr, "  EE-Thread %d status=%d warten=%d/%d prio=%d pc=0x%08X ra=0x%08X entry=0x%08X\n", t.id, int(t.status),
                             int(t.waitReason), t.waitId, t.currentPriority, t.pc, t.ra, t.entry);
            for (const auto &se : snap.semaphores)
                if (se.waiters) std::fprintf(stderr, "  Sema %d count=%d/%d wartende=%u\n", se.id, se.count, se.maxCount, se.waiters);
            if (g_syms.empty()) ladeSymbole();
            std::fprintf(stderr, "symbols: %zu (program base %p)\n", g_syms.size(), reinterpret_cast<void *>(g_basis));
            std::vector<int> tids;
            if (DIR *dir = opendir("/proc/self/task")) { while (dirent *e = readdir(dir)) if (e->d_name[0] != '.') tids.push_back(std::atoi(e->d_name)); closedir(dir); }
            const int self = int(syscall(SYS_gettid));
            int slot = 0;
            for (int tid : tids)
            {
                if (tid == self || slot >= 96) continue;
                char name[64] = "?"; { char pfad[64]; std::snprintf(pfad, sizeof pfad, "/proc/self/task/%d/comm", tid);
                  if (std::FILE *cf = std::fopen(pfad, "r")) { if (std::fgets(name, sizeof name, cf)) name[std::strcspn(name, "\n")] = 0; std::fclose(cf); } }
                Abzug &z = g_abzug[slot]; z.fertig = false; z.n = 0; g_slot.store(slot);
                if (syscall(SYS_tgkill, getpid(), tid, SIGRTMIN + 3) != 0) continue;
                for (int w = 0; w < 60 && !z.fertig.load(); ++w) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                g_slot.store(-1);
                std::fprintf(stderr, "-- Host-Thread %d (%s)%s\n", tid, name, z.fertig.load() ? "" : " (no answer)");
                for (int i = 2; i < z.n; ++i) std::fprintf(stderr, "     #%d %s\n", i - 2, aufloesen(z.adr[i]).c_str());
                ++slot;
            }
            std::fprintf(stderr, "===== end of hang report (game keeps running) =====\n");
            std::fflush(stderr);
        }
        void start(PS2Runtime &runtime)
        {
            if (const char *e = std::getenv("TS2_HAENGERBERICHT"); e && *e == '0') return;
            { void *tmp[4]; backtrace(tmp, 4); }   // preload libgcc (backtrace inside the signal handler)
            struct sigaction sa{}; sa.sa_handler = sigHandler; sa.sa_flags = SA_RESTART; sigemptyset(&sa.sa_mask);
            sigaction(SIGRTMIN + 3, &sa, nullptr);
            PS2Runtime *rt = &runtime;
            std::thread([rt]() {
                uint64_t letzterFb = ~0ull, seitTick = 0; auto seit = std::chrono::steady_clock::now(); bool gemeldet = false;
                // TS2_HAENGER_TEST=<VBlank>: force the report once (tests the report itself)
                uint64_t testTick = 0; if (const char *e = std::getenv("TS2_HAENGER_TEST")) testTick = std::strtoull(e, nullptr, 10);
                for (;;)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    GSRegisters &g = rt->memory().gs();
                    const uint64_t fb = ::g_ps2xBildwechsel.load(std::memory_order_relaxed), tick = g.vsyncTick.load();
                    const auto jetzt = std::chrono::steady_clock::now();
                    if (testTick && tick >= testTick) { testTick = 0; bericht(rt, tick); }
                    if (fb != letzterFb || ::ps2xGsBridgeMenuOpen() || tick < 1200) { letzterFb = fb; seit = jetzt; seitTick = tick; gemeldet = false; continue; }
                    if (!gemeldet && jetzt - seit > std::chrono::seconds(8) && tick > seitTick + 400) { gemeldet = true; bericht(rt, seitTick); }
                }
            }).detach();
        }
    }
#endif

    void startWatchdog(PS2Runtime &runtime)
    {
        const char *env = std::getenv("SOTC_WATCHDOG");
        if (!env || !*env) return;
        const int period = std::max(1, std::atoi(env));
        PS2Runtime *rt = &runtime;
        std::thread([rt, period]() {
            for (int tick = 1;; ++tick)
            {
                std::this_thread::sleep_for(std::chrono::seconds(period));
                const EeKernelSnapshot snap = rt->eeScheduler().snapshot();
                std::fprintf(stderr, "[TS2 watchdog t=%ds] running=%d cycle=%llu threads=%zu wakeups=%u iwakeups=%u vblankIrq=%u gsIrq=%u vsyncTick=%llu\n", tick * period,
                             snap.runningThreadId, static_cast<unsigned long long>(snap.eeCycle), snap.threads.size(),
                             g_wakeups.load(), g_iwakeups.load(), g_vblankHits.load(), g_gsIrqHits.load(),
                             (unsigned long long)rt->memory().gs().vsyncTick.load());
                for (const auto &t : snap.threads)
                    std::fprintf(stderr, "  thread %d status=%d wait=%d/%d prio=%d pc=0x%08X ra=0x%08X entry=0x%08X sp=0x%08X stack=[0x%08X..0x%08X)\n",
                                 t.id, static_cast<int>(t.status), static_cast<int>(t.waitReason), t.waitId,
                                 t.currentPriority, t.pc, t.ra, t.entry, t.sp, t.stack, t.stack + t.stackSize);
                if (std::getenv("SOTC_TRACE_VIF"))
                    sotc_vif_trace::dump();
                // SOTC_DUMP_CLUT=cbp : 16 CT32 entries in 8x2 layout
                if (const char *cl = std::getenv("SOTC_DUMP_CLUT"); cl && *cl)
                {
                    const unsigned cbp = (unsigned)std::strtoul(cl, nullptr, 0);
                    std::fprintf(stderr, "  clut %u:", cbp);
                    for (unsigned i = 0; i < 16; ++i)
                        std::fprintf(stderr, " %08x", rt->gs().ReadVram(0, cbp, 1, i & 7u, i >> 3));
                    if (FILE *tf = std::fopen(sotcDbgFile("sotc_tex4.pgm").c_str(), "wb"))
                    {
                        std::fprintf(tf, "P5\n128 128\n255\n");
                        for (unsigned ty = 0; ty < 128; ++ty)
                            for (unsigned tx = 0; tx < 128; ++tx)
                            {
                                unsigned char idx = (unsigned char)(rt->gs().ReadVram(20, 10752, 2, tx, ty) * 17u);
                                std::fwrite(&idx, 1, 1, tf);
                            }
                        std::fclose(tf);
                    }
                    if (FILE *tf = std::fopen(sotcDbgFile("sotc_tex4_ct32.ppm").c_str(), "wb"))
                    {
                        std::fprintf(tf, "P6\n64 32\n255\n");
                        for (unsigned ty = 0; ty < 32; ++ty)
                            for (unsigned tx = 0; tx < 64; ++tx)
                            {
                                uint32_t c = rt->gs().ReadVram(0, 10752, 1, tx, ty);
                                unsigned char rgb[3] = {(unsigned char)c, (unsigned char)(c >> 8), (unsigned char)(c >> 16)};
                                std::fwrite(rgb, 1, 3, tf);
                            }
                        std::fclose(tf);
                    }
                    std::fprintf(stderr, "\n  tex4 tbp=10752 row109:");
                    for (unsigned u = 96; u < 120; ++u)
                        std::fprintf(stderr, " %x", rt->gs().ReadVram(20, 10752, 2, u, 109));
                    std::fprintf(stderr, "\n");
                }
                // SOTC_DUMP_FB=fbp:fbw:psm:w:h,... -> /tmp/sotc_fb_<fbp>_<t>.ppm (fbp in 2048-word pages)
                if (const char *fbs = std::getenv("SOTC_DUMP_FB"); fbs && *fbs)
                {
                    std::string list(fbs);
                    size_t at = 0;
                    while (at < list.size())
                    {
                        size_t comma = list.find(',', at);
                        std::string item = list.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
                        at = (comma == std::string::npos) ? list.size() : comma + 1;
                        unsigned fbp = 0, fbw = 8, psm = 0, w = 512, h = 448;
                        if (std::sscanf(item.c_str(), "%u:%u:%u:%u:%u", &fbp, &fbw, &psm, &w, &h) < 1)
                            continue;
                        char path[512];
                        std::snprintf(path, sizeof(path), "%s/sotc_fb_%u_%d.ppm", sotcDbgDir(), fbp, tick * period);
                        if (FILE *f = std::fopen(path, "wb"))
                        {
                            std::fprintf(f, "P6\n%u %u\n255\n", w, h);
                            for (unsigned y = 0; y < h; ++y)
                                for (unsigned x = 0; x < w; ++x)
                                {
                                    uint32_t c = rt->gs().ReadVram(psm, fbp * 32u, fbw, x, y);
                                    unsigned char rgb[3];
                                    if (psm == 2 || psm == 10)
                                    {
                                        rgb[0] = (unsigned char)((c & 31u) << 3);
                                        rgb[1] = (unsigned char)(((c >> 5) & 31u) << 3);
                                        rgb[2] = (unsigned char)(((c >> 10) & 31u) << 3);
                                    }
                                    else
                                    {
                                        rgb[0] = (unsigned char)c; rgb[1] = (unsigned char)(c >> 8); rgb[2] = (unsigned char)(c >> 16);
                                    }
                                    std::fwrite(rgb, 1, 3, f);
                                }
                            std::fclose(f);
                            std::fprintf(stderr, "  dumped %s\n", path);
                        }
                    }
                }
                if (std::getenv("SOTC_GSREGS"))
                {
                    auto &g = rt->memory().gs();
                    std::fprintf(stderr, "  gs: pmode=%llx smode2=%llx dispfb1=%llx display1=%llx dispfb2=%llx display2=%llx bgcolor=%llx csr=%llx imr=%llx\n",
                                 (unsigned long long)g.pmode, (unsigned long long)g.smode2, (unsigned long long)g.dispfb1,
                                 (unsigned long long)g.display1, (unsigned long long)g.dispfb2, (unsigned long long)g.display2,
                                 (unsigned long long)g.bgcolor, (unsigned long long)g.csr.load(), (unsigned long long)g.imr);
                }
                // SOTC_FIND_PAL: search guest RAM for the suspicious 4-bit palette bytes
                if (std::getenv("SOTC_FIND_PAL"))
                {
                    static const uint8_t needle[8] = {0x07, 0x0c, 0x05, 0x76, 0x0b, 0x2d, 0x05, 0x58};
                    const uint8_t *ram = rt->memory().getRDRAM();
                    int found = 0;
                    for (uint32_t a = 0; a + 64 < PS2_RAM_SIZE && found < 4; ++a)
                        if (std::memcmp(ram + a, needle, 8) == 0)
                        {
                            ++found;
                            std::fprintf(stderr, "  pal@%08x:", a);
                            for (int k = -48; k < 80; ++k)
                                std::fprintf(stderr, "%s%02x", (k % 16 == 0) ? " | " : " ", ram[a + k]);
                            std::fprintf(stderr, "\n");
                        }
                    if (!found)
                        std::fprintf(stderr, "  pal not found in RAM\n");
                }
                // SOTC_FIND_WORD=0xVALUE : list RAM addresses holding this word (with neighbours)
                if (const char *fw = std::getenv("SOTC_FIND_WORD"); fw && *fw)
                {
                    const uint32_t needle = static_cast<uint32_t>(std::strtoul(fw, nullptr, 0));
                    const uint8_t *ram = rt->memory().getRDRAM();
                    int found = 0;
                    for (uint32_t a = 0; a < PS2_RAM_SIZE && found < 24; a += 4)
                    {
                        uint32_t v; std::memcpy(&v, ram + a, 4);
                        if (v != needle) continue;
                        ++found;
                        std::fprintf(stderr, "  word@%08x:", a);
                        for (int k = -8; k < 8; ++k)
                        {
                            uint32_t w = 0;
                            const int64_t aa = static_cast<int64_t>(a) + k * 4;
                            if (aa >= 0 && aa < 0x2000000) std::memcpy(&w, ram + aa, 4);
                            std::fprintf(stderr, "%s%08x", k == 0 ? " >" : " ", w);
                        }
                        std::fprintf(stderr, "\n");
                    }
                    std::fprintf(stderr, "  find-word 0x%08X: %d hit(s)\n", needle, found);
                }
                // SOTC_PEEK=0xADDR,0xADDR,... : dump guest words
                if (const char *peek = std::getenv("SOTC_PEEK"); peek && *peek)
                {
                    const uint8_t *ram = rt->memory().getRDRAM();
                    std::string list(peek);
                    size_t pos = 0;
                    std::fprintf(stderr, "  peek:");
                    while (pos < list.size())
                    {
                        const size_t comma = list.find(',', pos);
                        const uint32_t addr = static_cast<uint32_t>(std::strtoul(list.substr(pos, comma - pos).c_str(), nullptr, 0));
                        uint32_t v = 0;
                        std::memcpy(&v, ram + (addr & kRamMask), 4);
                        std::fprintf(stderr, " [0x%08X]=0x%08X", addr, v);
                        if (comma == std::string::npos) break;
                        pos = comma + 1;
                    }
                    std::fprintf(stderr, "\n");
                }
                for (auto &slot : g_deltaSlots)
                    if (slot.addr && slot.calls)
                        std::fprintf(stderr, "  lockdelta 0x%08X calls=%u net=%lld\n", slot.addr, slot.calls.load(),
                                     static_cast<long long>(slot.delta.load()));
                if (std::getenv("SOTC_TRACE_OBJLOCK"))
                {
                    std::lock_guard<std::mutex> lock(g_objLockMutex);
                    std::fprintf(stderr, "  objlock wait:");
                    for (auto &[ra, n] : g_objWaitByRa) std::fprintf(stderr, " ra=0x%X x%u", ra, n);
                    std::fprintf(stderr, "\n  objlock signal:");
                    for (auto &[ra, n] : g_objSigByRa) std::fprintf(stderr, " ra=0x%X x%u", ra, n);
                    std::fprintf(stderr, "\n");
                }
                for (const auto &sm : snap.semaphores)
                    if (sm.waiters) std::fprintf(stderr, "  sema %d count=%d max=%d waiters=%u\n", sm.id, sm.count, sm.maxCount, sm.waiters);
            }
        }).detach();
    }

    void sotc_sceGetstat(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2_syscalls::fioGetstat(rdram, ctx, runtime);
        leave(ctx);
    }
    // --- SIF tracing (SOTC_TRACE_SIF=1): log module upload to the IOP -----------------------
    bool traceSif() { static const bool on = std::getenv("SOTC_TRACE_SIF") != nullptr; return on; }

    void sotc_sceSifAllocSysMemory(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t type = arg(ctx, 4), size = arg(ctx, 5), addr = arg(ctx, 6);
        ps2_stubs::sceSifAllocSysMemory(rdram, ctx, runtime);
        if (traceSif()) std::fprintf(stderr, "[TS2 SIF] AllocSysMemory(type=%u size=0x%x addr=0x%x) -> 0x%x\n", type, size, addr, GPR_U32(ctx, 2));
        leave(ctx);
    }
    // IOP destination -> EE source of recent SIF DMA uploads. The SDK's sceSifLoadModuleBuffer
    // takes an IOP address, while PS2Recomp's handler reads that address from EE RAM; we hand
    // it the EE source buffer the module was uploaded from (still intact at that point).
    std::mutex g_dmaMutex;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> g_dmaIopToEe;

    void sotc_sceSifSetDma(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t list = arg(ctx, 4), count = arg(ctx, 5);
        {
            std::lock_guard<std::mutex> lock(g_dmaMutex);
            for (uint32_t i = 0; i < count && i < 32; ++i)
            {
                uint32_t d[4];
                std::memcpy(d, rdram + ((list + 16 * i) & kRamMask), 16);
                if (d[2] > 0 && d[2] < 0x200000) g_dmaIopToEe[d[1] & 0x1FFFFF] = {d[0], d[2]};
            }
        }
        if (traceSif())
            for (uint32_t i = 0; i < count && i < 4; ++i)
            {
                uint32_t d[4];
                std::memcpy(d, rdram + ((list + 16 * i) & kRamMask), 16);
                std::fprintf(stderr, "[TS2 SIF] SetDma[%u] src=0x%x dst=0x%x size=0x%x attr=0x%x\n", i, d[0], d[1], d[2], d[3]);
            }
        ps2_stubs::sceSifSetDma(rdram, ctx, runtime);
        if (traceSif()) std::fprintf(stderr, "[TS2 SIF] SetDma -> %d\n", static_cast<int32_t>(GPR_U32(ctx, 2)));
        leave(ctx);
    }
    void sotc_sceSifLoadModuleBuffer(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t buf = arg(ctx, 4);
        uint8_t head[8] = {};
        const bool readable = runtime->readIopMemory(buf, head, sizeof(head));
        uint32_t eeSrc = 0;
        {
            std::lock_guard<std::mutex> lock(g_dmaMutex);
            auto it = g_dmaIopToEe.find(buf & 0x1FFFFF);
            if (it != g_dmaIopToEe.end()) eeSrc = it->second.first;
        }
        if (eeSrc && std::memcmp(rdram + (eeSrc & kRamMask), head, 4) == 0)
            SET_GPR_U32(ctx, 4, eeSrc);                    // module bytes as uploaded, in EE RAM
        ps2_stubs::sceSifLoadModuleBuffer(rdram, ctx, runtime);
        if (traceSif())
            std::fprintf(stderr, "[TS2 SIF] LoadModuleBuffer(iop=0x%x ee=0x%x %s head=%02x %02x %02x %02x) -> %d\n", buf, eeSrc,
                         readable ? "ok" : "UNREADABLE", head[0], head[1], head[2], head[3], static_cast<int32_t>(GPR_U32(ctx, 2)));
        leave(ctx);
    }
    // --- Interrupt tracing (SOTC_TRACE_INTC=1) ------------------------------------------------
    bool traceIntc() { static const bool on = std::getenv("SOTC_TRACE_INTC") != nullptr; return on; }
    std::atomic<uint32_t> g_wakeups{0}, g_iwakeups{0};

    void sotc_AddIntcHandler(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t cause = arg(ctx, 4), handler = arg(ctx, 5), next = arg(ctx, 6), harg = arg(ctx, 7);
        ps2_syscalls::AddIntcHandler(rdram, ctx, runtime);
        if (traceIntc()) std::fprintf(stderr, "[TS2 INTC] AddIntcHandler(cause=%u handler=0x%x next=%u arg=0x%x) -> %d\n",
                                      cause, handler, next, harg, static_cast<int32_t>(GPR_U32(ctx, 2)));
        leave(ctx);
    }
    void sotc_EnableIntc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t cause = arg(ctx, 4);
        ps2_syscalls::EnableIntc(rdram, ctx, runtime);
        if (traceIntc()) std::fprintf(stderr, "[TS2 INTC] _EnableIntc(cause=%u) -> %d\n", cause, static_cast<int32_t>(GPR_U32(ctx, 2)));
        leave(ctx);
    }
    void sotc_iWakeupThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ++g_iwakeups;
        ps2_syscalls::iWakeupThread(rdram, ctx, runtime);
        leave(ctx);
    }
    void sotc_WakeupThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ++g_wakeups;
        ps2_syscalls::WakeupThread(rdram, ctx, runtime);
        leave(ctx);
    }
    // ---- libpad2 (scePad2*) HLE ----
    // The game talks to the controller through libpad2/DBC RPCs to the IOP, which the runtime
    // does not emulate. padSysTickProc only needs: GetState()==1 (stable), a 4-byte button
    // profile, and Read() data = [btn0, btn1 (active low), rx, ry, lx, ly, pressures...].
    std::atomic<int> g_pad2Sockets{0};

    void sotc_scePad2Init(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        g_pad2Sockets = 0;
        SET_GPR_S32(ctx, 2, 1);
        leave(ctx);
    }
    void sotc_scePad2End(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        SET_GPR_S32(ctx, 2, 1);
        leave(ctx);
    }
    void sotc_scePad2CreateSocket(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        SET_GPR_S32(ctx, 2, g_pad2Sockets.fetch_add(1));
        leave(ctx);
    }
    void sotc_scePad2GetState(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        // Only the first socket (port 1) has a controller attached.
        SET_GPR_S32(ctx, 2, arg(ctx, 4) == 0u ? 1 : 0);
        leave(ctx);
    }
    void sotc_scePad2GetButtonProfile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t buf = arg(ctx, 5);
        // DualShock 2: all 16 digital buttons, both sticks and pressure buttons.
        rdram[(buf + 0) & kRamMask] = 0xFF;
        rdram[(buf + 1) & kRamMask] = 0xFF;
        rdram[(buf + 2) & kRamMask] = 0xFF;
        rdram[(buf + 3) & kRamMask] = 0xFF;
        SET_GPR_S32(ctx, 2, 4);
        leave(ctx);
    }
    void sotc_scePad2Read(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t sock = arg(ctx, 4), buf = arg(ctx, 5);
        uint8_t raw[32] = {};
        if (sock != 0u || !runtime->padBackend().readState(0, 0, raw, sizeof(raw)))
        {
            SET_GPR_S32(ctx, 2, -1);
            leave(ctx);
            return;
        }
        // Input recording/playback per VSync (reproduce a bug from real play exactly in a test run)
        {
            const uint64_t tickNow = runtime->memory().gs().vsyncTick.load();
            if (std::getenv("SOTC_RAMDUMP")) sotcRamDumpCheck(rdram, tickNow); // Memory dumps at fixed points in the game
            // Game counter (iosGetISchedulerExecCnt, 0x1DC9EC): common time base with PCSX2 (readable through PINE)
            uint32_t gameCnt = 0; std::memcpy(&gameCnt, rdram + 0x1DC9ECu, 4);
            {
                static const char *mapPath = std::getenv("SOTC_TICKMAP"); // "vsyncTick gamecounter" per pad query
                static std::FILE *mf = (mapPath && *mapPath) ? std::fopen(mapPath, "w") : nullptr;
                static uint64_t lastT = ~0ull;
                if (mf && tickNow != lastT)
                {
                    lastT = tickNow;
                    // Player object like GAMEUTIL_get_player_obj / isysGroupForFirst(0x1477360) + position (diagnosis/comparison)
                    auto r32 = [&](uint32_t a) { uint32_t v = 0; std::memcpy(&v, rdram + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                    auto r16 = [&](uint32_t a) { uint16_t v = 0; std::memcpy(&v, rdram + (a & (PS2_RAM_SIZE - 2u)), 2); return v; };
                    uint32_t player = 0;
                    uint32_t id = r16(0x1477360u);
                    for (int guard = 0; id && guard < 4096; ++guard)
                    {
                        const uint32_t node = 0x216B00u + id * 24u;
                        if (rdram[node + 0xC]) { id = r16(node + 0xE); continue; }
                        const uint32_t obj = r32(node);
                        if (r16(obj + 0xA) & 1u) { id = r16(node + 0xE); continue; }
                        player = obj;
                        break;
                    }
                    std::fprintf(mf, "%llu %u %08x\n", static_cast<unsigned long long>(tickNow), gameCnt, player);
                }
            }
            {
                // SOTC_RAMDUMP_GC="1000,2000": memory dump as soon as the game counter reaches the value (comparison with PCSX2 savestates)
                static std::vector<uint32_t> todo = [] { std::vector<uint32_t> v; if (const char *e = std::getenv("SOTC_RAMDUMP_GC"))
                    { std::string q(e); size_t p = 0; while (p < q.size()) { v.push_back(static_cast<uint32_t>(std::strtoul(q.c_str() + p, nullptr, 10)));
                      p = q.find(',', p); if (p == std::string::npos) break; ++p; } std::sort(v.rbegin(), v.rend()); } return v; }();
                if (!todo.empty() && gameCnt >= todo.back()) { const uint32_t w = todo.back(); todo.pop_back(); sotcRamDump(rdram, w, "gc"); }
            }
            static const char *recPath = std::getenv("SOTC_INPUT_RECORD");
            static const char *repPath = std::getenv("SOTC_INPUT_REPLAY");
            if (repPath && *repPath)
            {
                static std::vector<std::pair<uint64_t, std::array<uint8_t, 6>>> rep;
                static bool loaded = false;
                if (!loaded)
                {
                    loaded = true;
                    if (std::FILE *f = std::fopen(repPath, "r"))
                    {
                        unsigned long long t; unsigned v[6];
                        while (std::fscanf(f, "%llu %x %x %x %x %x %x", &t, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 7)
                            rep.push_back({t, {uint8_t(v[0]), uint8_t(v[1]), uint8_t(v[2]), uint8_t(v[3]), uint8_t(v[4]), uint8_t(v[5])}});
                        std::fclose(f);
                    }
                    std::fprintf(stderr, "[input] playback: %zu entries from %s\n", rep.size(), repPath);
                }
                std::array<uint8_t, 6> cur = {0xFF, 0xFF, 0x80, 0x80, 0x80, 0x80};
                for (const auto &e : rep) { if (e.first > tickNow) break; cur = e.second; }
                for (int i = 0; i < 6; ++i) raw[2 + i] = cur[i];
            }
            else if (recPath && *recPath)
            {
                static std::FILE *rf = std::fopen(recPath, "w");
                static uint8_t last[6] = {0, 0, 0, 0, 0, 0};
                static bool first = true;
                if (rf && (first || std::memcmp(last, raw + 2, 6) != 0))
                {
                    first = false;
                    std::memcpy(last, raw + 2, 6);
                    std::fprintf(rf, "%llu %02x %02x %02x %02x %02x %02x\n", static_cast<unsigned long long>(tickNow),
                                 raw[2], raw[3], raw[4], raw[5], raw[6], raw[7]);
                    std::fflush(rf);
                }
            }
        }
        // SOTC_INPUT="tick:key,tick:key,..." scripted presses (held 8 vsyncs), keys: x o s t start select up down left right
        if (const char *script = std::getenv("SOTC_INPUT"); script && *script)
        {
            // Test run: only the scripted input, no real gamepad/keyboard in between
            raw[2] = raw[3] = 0xFF;
            raw[4] = raw[5] = raw[6] = raw[7] = 0x80;
            static std::vector<std::pair<uint64_t, std::string>> events;
            static bool parsed = false;
            if (!parsed)
            {
                parsed = true;
                std::string all(script);
                size_t at = 0;
                while (at < all.size())
                {
                    size_t comma = all.find(',', at);
                    std::string item = all.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
                    at = comma == std::string::npos ? all.size() : comma + 1;
                    const size_t colon = item.find(':');
                    if (colon != std::string::npos)
                        events.emplace_back(std::strtoull(item.c_str(), nullptr, 10), item.substr(colon + 1));
                }
            }
            const uint64_t tick = runtime->memory().gs().vsyncTick.load();
            for (const auto &[t, keySpec] : events)
            {
                // "key" holds 8 vsyncs, "key*N" holds N vsyncs. Analog: lup/ldown/lleft/lright, rup/rdown/rleft/rright.
                std::string key = keySpec;
                uint64_t hold = 8u;
                if (const size_t star = key.find('*'); star != std::string::npos)
                {
                    hold = std::strtoull(key.c_str() + star + 1, nullptr, 10);
                    key = key.substr(0, star);
                }
                if (tick < t || tick >= t + hold)
                    continue;
                if (key == "lup") raw[7] = 0x00;
                else if (key == "ldown") raw[7] = 0xFF;
                else if (key == "lleft") raw[6] = 0x00;
                else if (key == "lright") raw[6] = 0xFF;
                else if (key == "rup") raw[5] = 0x00;
                else if (key == "rdown") raw[5] = 0xFF;
                else if (key == "rleft") raw[4] = 0x00;
                else if (key == "rright") raw[4] = 0xFF;
                static const struct { const char *name; int byte; int bit; } kKeys[] = {
                    {"select", 2, 0}, {"start", 2, 3}, {"up", 2, 4}, {"right", 2, 5}, {"down", 2, 6}, {"left", 2, 7},
                    {"l2", 3, 0}, {"r2", 3, 1}, {"l1", 3, 2}, {"r1", 3, 3}, {"t", 3, 4}, {"o", 3, 5}, {"x", 3, 6}, {"s", 3, 7}};
                for (const auto &k : kKeys)
                    if (key == k.name)
                        raw[k.byte] = static_cast<uint8_t>(raw[k.byte] & ~(1u << k.bit));
            }
        }
        // raw = classic libpad layout: [status, 0x73, btn0, btn1, rx, ry, lx, ly]
        uint8_t out[18];
        std::memset(out, 0, sizeof(out));
        out[0] = raw[2];
        out[1] = raw[3];
        out[2] = raw[4];
        out[3] = raw[5];
        out[4] = raw[6];
        out[5] = raw[7];
        // Pressure bytes: full pressure for pressed buttons (right, left, up, down, tri, circle, cross, square, L1, R1, L2, R2)
        static const struct { int byte; int bit; } kPressure[12] = {
            {0, 5}, {0, 7}, {0, 4}, {0, 6}, {1, 4}, {1, 5}, {1, 6}, {1, 7}, {1, 2}, {1, 3}, {1, 0}, {1, 1}};
        for (int i = 0; i < 12; ++i)
            out[6 + i] = (out[kPressure[i].byte] & (1u << kPressure[i].bit)) ? 0x00 : 0xFF;
        for (size_t i = 0; i < sizeof(out); ++i)
            rdram[(buf + i) & kRamMask] = out[i];
        static const bool kEnv_SOTC_TRACE_PAD = std::getenv("SOTC_TRACE_PAD") != nullptr;
        if (kEnv_SOTC_TRACE_PAD && (out[0] != 0xFF || out[1] != 0xFF))
            std::fprintf(stderr, "[TS2 pad] buttons %02x %02x\n", out[0], out[1]);
        SET_GPR_S32(ctx, 2, static_cast<int32_t>(sizeof(out)));
        leave(ctx);
    }
    // ---- sceCdReadIOPm: read disc sectors into IOP RAM ----
    // The runtime forwards this to sceCdRead, which writes into EE RAM at the IOP address. Sound
    // streaming (ADPCM) uses it, and that overwrote the loader at 0x1064C0 (relocation jump table).
    void sotc_sceCdReadIOPm(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t lbn = arg(ctx, 4), sectors = arg(ctx, 5), iopBuf = arg(ctx, 6);
        const std::filesystem::path iso = PS2Runtime::getIoPaths().cdImage;
        uint8_t *iop = runtime->memory().getIOPRAM();
        constexpr uint32_t kIopMask = 0x1FFFFFu;
        bool ok = false;
        if (iop && !iso.empty())
        {
            if (std::FILE *f = ts2Oeffnen(iso))
            {
                std::vector<uint8_t> tmp(static_cast<size_t>(sectors) * 2048u);
                if ((g_ps2xCdOverlay && g_ps2xCdOverlay(lbn, sectors, tmp.data())) ||   // patched archive (ts2_nachliefern)
                    (ts2Seek(f, static_cast<uint64_t>(lbn) * 2048u) &&
                    std::fread(tmp.data(), 1, tmp.size(), f) == tmp.size()))
                {
                    // The IOP runs in the ps2xIOP emulator with its own RAM: write there (otherwise the
                    // music stream buffers stay empty = silence). The old runtime IOP RAM as well, for legacy paths.
                    static const bool oldPath = std::getenv("PS2X_CDREAD_OLD") != nullptr; // Diagnosis: music fix off
                    if (!oldPath && runtime->isIopMemoryRange(iopBuf & kIopMask, static_cast<uint32_t>(tmp.size())))
                        runtime->writeIopMemory(iopBuf & kIopMask, tmp.data(), tmp.size());
                    for (size_t i = 0; i < tmp.size(); ++i)
                        iop[(iopBuf + i) & kIopMask] = tmp[i];
                    ok = true;
                }
                std::fclose(f);
            }
        }
        static const bool kEnv_SOTC_TRACE_CDREAD = std::getenv("SOTC_TRACE_CDREAD") != nullptr;
        if (kEnv_SOTC_TRACE_CDREAD)
            std::fprintf(stderr, "[TS2 cd] ReadIOPm lbn=%u sectors=%u iop=0x%X ok=%d\n", lbn, sectors, iopBuf, ok);
        (void)rdram;
        SET_GPR_S32(ctx, 2, ok ? 1 : 0);
        leave(ctx);
    }

    // ---- Memory card (libmc2 low level) ----
    // libmc2 keeps the whole PS2 card file system on the EE and only asks the IOP for raw pages
    // through _sceMcCore*. We answer those calls from a standard 8 MB card image in PCSX2 format
    // (16384 pages x (512 data + 16 spare/ECC)), so saves are interchangeable with PCSX2.
    constexpr uint32_t kMcPageSize = 512, kMcSpare = 16, kMcRaw = kMcPageSize + kMcSpare;
    constexpr uint32_t kMcPagesPerBlock = 16, kMcPages = 16384;
    constexpr uint32_t kMcSocketTable = 0x001609C8u; // 2 x 0x24 bytes: used, dbc socket, pagesize, blocksize, cardsize, ...

    std::mutex g_mcMutex;
    std::FILE *g_mcFile = nullptr;
    bool g_mcNewCard[2] = {true, true};
    std::string g_mcPath;

    uint8_t mcParity(uint8_t b) { return static_cast<uint8_t>(__builtin_popcount(b) & 1); }

    void mcEcc128(const uint8_t *d, uint8_t out[3])
    {
        static const uint8_t cpmasks[7] = {0x55, 0x33, 0x0F, 0x00, 0xAA, 0xCC, 0xF0};
        uint8_t col = 0x77, line0 = 0x7F, line1 = 0x7F;
        for (int i = 0; i < 128; ++i)
        {
            uint8_t mask = 0;
            for (int k = 0; k < 7; ++k)
                mask |= static_cast<uint8_t>(mcParity(d[i] & cpmasks[k]) << k);
            col ^= mask;
            if (mcParity(d[i]))
            {
                line0 ^= static_cast<uint8_t>(~i);
                line1 ^= static_cast<uint8_t>(i);
            }
        }
        out[0] = col;
        out[1] = line0 & 0x7F;
        out[2] = line1;
    }

    bool mcOpen()
    {
        if (g_mcFile)
            return true;
        if (g_mcPath.empty())
        {
            const char *env = std::getenv("SOTC_MEMCARD");
            g_mcPath = env && *env ? env : "Mcd001.ps2";
        }
        g_mcFile = std::fopen(g_mcPath.c_str(), "r+b");
        if (!g_mcFile)
        {
            g_mcFile = std::fopen(g_mcPath.c_str(), "w+b");
            if (!g_mcFile)
            {
                std::fprintf(stderr, "[TS2 mc] cannot open %s\n", g_mcPath.c_str());
                return false;
            }
            std::vector<uint8_t> blank(kMcRaw * kMcPagesPerBlock, 0xFF);
            for (uint32_t b = 0; b < kMcPages / kMcPagesPerBlock; ++b)
                std::fwrite(blank.data(), 1, blank.size(), g_mcFile);
            std::fflush(g_mcFile);
            std::fprintf(stderr, "[TS2 mc] created blank card %s\n", g_mcPath.c_str());
        }
        else
            std::fprintf(stderr, "[TS2 mc] using card %s\n", g_mcPath.c_str());
        return true;
    }

    bool mcCardPresent(uint32_t sock) { return sock == 0u && mcOpen(); }

    void mcSet(R5900Context *ctx, int32_t v)
    {
        SET_GPR_S32(ctx, 2, v);
        leave(ctx);
    }

    void sotc_mcCreateSocket(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        uint32_t port;
        std::memcpy(&port, rdram + ((arg(ctx, 4) + 4u) & kRamMask), 4);
        const uint32_t idx = (port >= 2u) ? port - 2u : 0u;
        if (idx > 1u) { mcSet(ctx, -1); return; }
        const uint32_t e = kMcSocketTable + idx * 0x24u;
        const uint32_t vals[5] = {1u, 0x4D430000u + idx, kMcPageSize, kMcPagesPerBlock, kMcPages};
        for (int k = 0; k < 5; ++k) std::memcpy(rdram + ((e + 4u * k) & kRamMask), &vals[k], 4);
        const uint32_t zero = 0;
        for (uint32_t off : {0x14u, 0x18u, 0x1Cu, 0x20u}) std::memcpy(rdram + ((e + off) & kRamMask), &zero, 4);
        g_mcNewCard[idx] = true;
        mcSet(ctx, static_cast<int32_t>(idx));
    }
    void sotc_mcDeleteSocket(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t idx = arg(ctx, 4);
        if (idx > 1u) { mcSet(ctx, 0); return; }
        const uint32_t zero = 0;
        std::memcpy(rdram + ((kMcSocketTable + idx * 0x24u) & kRamMask), &zero, 4);
        mcSet(ctx, 1);
    }
    void sotc_mcGetConnection(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        std::lock_guard<std::mutex> lock(g_mcMutex);
        mcSet(ctx, mcCardPresent(arg(ctx, 4)) ? 1 : 0);
    }
    void sotc_mcGetCardSpec(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        std::lock_guard<std::mutex> lock(g_mcMutex);
        const uint32_t sock = arg(ctx, 4), out = arg(ctx, 5);
        if (!mcCardPresent(sock)) { mcSet(ctx, 0); return; }
        const uint32_t e = kMcSocketTable + sock * 0x24u;
        const uint32_t vals[4] = {kMcPageSize, kMcPagesPerBlock, kMcPages, 1u};
        for (int k = 0; k < 4; ++k)
        {
            std::memcpy(rdram + ((e + 8u + 4u * k) & kRamMask), &vals[k], 4);
            if (out) std::memcpy(rdram + ((out + 4u * k) & kRamMask), &vals[k], 4);
        }
        mcSet(ctx, 1);
    }
    void sotc_mcCheckNewCard(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        std::lock_guard<std::mutex> lock(g_mcMutex);
        const uint32_t sock = arg(ctx, 4);
        if (!mcCardPresent(sock)) { mcSet(ctx, 0); return; }
        mcSet(ctx, g_mcNewCard[sock & 1u] ? 2 : 1);
    }
    void sotc_mcClearNewCardFlag(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        std::lock_guard<std::mutex> lock(g_mcMutex);
        const uint32_t sock = arg(ctx, 4);
        if (sock < 2u) g_mcNewCard[sock] = false;
        mcSet(ctx, mcCardPresent(sock) ? 1 : 0);
    }
    void sotc_mcPresentOk(uint8_t *, R5900Context *ctx, PS2Runtime *) // Authentication, WriteBack
    {
        std::lock_guard<std::mutex> lock(g_mcMutex);
        mcSet(ctx, mcCardPresent(arg(ctx, 4)) ? 1 : 0);
    }
    void sotc_mcReadClock(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t out = arg(ctx, 5);
        auto bcd = [](int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); };
        const std::time_t now = std::time(nullptr);
        std::tm tmv{};
#if defined(_WIN32)
        localtime_s(&tmv, &now);
#else
        localtime_r(&now, &tmv);
#endif
        const uint8_t clk[8] = {0, bcd(tmv.tm_sec), bcd(tmv.tm_min), bcd(tmv.tm_hour), 0,
                                bcd(tmv.tm_mday), bcd(tmv.tm_mon + 1), bcd(tmv.tm_year % 100)};
        for (int k = 0; k < 8; ++k) rdram[(out + k) & kRamMask] = clk[k];
        mcSet(ctx, 1);
    }
    void sotc_mcReadPage2(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        std::lock_guard<std::mutex> lock(g_mcMutex);
        const uint32_t sock = arg(ctx, 4), buf = arg(ctx, 5), page = arg(ctx, 6), count = arg(ctx, 7), ecc = arg(ctx, 8);
        if (!mcCardPresent(sock) || page + count > kMcPages) { mcSet(ctx, 0); return; }
        uint8_t raw[kMcRaw];
        for (uint32_t i = 0; i < count; ++i)
        {
            std::fseek(g_mcFile, static_cast<long>((page + i) * kMcRaw), SEEK_SET);
            if (std::fread(raw, 1, kMcRaw, g_mcFile) != kMcRaw) std::memset(raw, 0xFF, kMcRaw);
            for (uint32_t b = 0; b < kMcPageSize; ++b) rdram[(buf + i * kMcPageSize + b) & kRamMask] = raw[b];
            if (ecc)
                for (uint32_t b = 0; b < kMcSpare; ++b) rdram[(ecc + i * kMcSpare + b) & kRamMask] = raw[kMcPageSize + b];
        }
        mcSet(ctx, static_cast<int32_t>(count));
    }
    void sotc_mcReadPage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        SET_GPR_U32(ctx, 8, 0u);
        sotc_mcReadPage2(rdram, ctx, rt);
    }
    void sotc_mcWritePage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        std::lock_guard<std::mutex> lock(g_mcMutex);
        const uint32_t sock = arg(ctx, 4), buf = arg(ctx, 5), page = arg(ctx, 6), count = arg(ctx, 7);
        if (!mcCardPresent(sock) || page + count > kMcPages) { mcSet(ctx, 0); return; }
        uint8_t raw[kMcRaw];
        for (uint32_t i = 0; i < count; ++i)
        {
            for (uint32_t b = 0; b < kMcPageSize; ++b) raw[b] = rdram[(buf + i * kMcPageSize + b) & kRamMask];
            std::memset(raw + kMcPageSize, 0, kMcSpare);
            for (int c = 0; c < 4; ++c) mcEcc128(raw + c * 128, raw + kMcPageSize + c * 3);
            std::fseek(g_mcFile, static_cast<long>((page + i) * kMcRaw), SEEK_SET);
            std::fwrite(raw, 1, kMcRaw, g_mcFile);
        }
        std::fflush(g_mcFile);
        mcSet(ctx, static_cast<int32_t>(count));
    }
    void sotc_mcBlockErase(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        std::lock_guard<std::mutex> lock(g_mcMutex);
        const uint32_t sock = arg(ctx, 4), block = arg(ctx, 5);
        if (!mcCardPresent(sock) || block >= kMcPages / kMcPagesPerBlock) { mcSet(ctx, 0); return; }
        std::vector<uint8_t> ff(kMcRaw * kMcPagesPerBlock, 0xFF);
        std::fseek(g_mcFile, static_cast<long>(block * kMcPagesPerBlock * kMcRaw), SEEK_SET);
        std::fwrite(ff.data(), 1, ff.size(), g_mcFile);
        std::fflush(g_mcFile);
        mcSet(ctx, 1);
    }
    void sotc_mcWriteSameData(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        std::fprintf(stderr, "[TS2 mc] WriteSameData(%u, 0x%X, %u) not implemented\n", arg(ctx, 4), arg(ctx, 5), arg(ctx, 6));
        mcSet(ctx, static_cast<int32_t>(arg(ctx, 6)));
    }
} // namespace

namespace
{
    // SOTC_RAMDUMP="5000,7000,8500": writes the 32 MB EE RAM when each vsync value is reached to
    // $SOTC_RAMDUMP_DIR/sotc_ram_<vsync>.bin (same evaluator as for PCSX2 savestates). Also on abort.
    void sotcRamDump(const uint8_t *r, uint64_t vs, const char *tag)
    {
        const char *dir = std::getenv("SOTC_RAMDUMP_DIR");
        if (!dir) dir = std::getenv("SOTC_DEBUG_DIR");   // Test farm: result directory of the run
        char path[512];
        std::snprintf(path, sizeof(path), "%s/sotc_ram_%s%05llu.bin", dir ? dir : ".", tag, (unsigned long long)vs);
        if (FILE *f = std::fopen(path, "wb")) { std::fwrite(r, 1, PS2_RAM_SIZE, f); std::fclose(f);
            std::fprintf(stderr, "[TS2 ramdump] %s\n", path); }
    }
    void sotcRamDumpCheck(const uint8_t *r, uint64_t vs)
    {
        static std::vector<uint64_t> todo = [] { std::vector<uint64_t> v; if (const char *e = std::getenv("SOTC_RAMDUMP"))
            { std::string s(e); size_t p = 0; while (p < s.size()) { const bool rel = s[p] == '+';   // "+N" = after TS2_ANKER
                v.push_back((rel ? (1ull << 62) : 0ull) + std::strtoull(s.c_str() + p + (rel ? 1 : 0), nullptr, 10));
              p = s.find(',', p); if (p == std::string::npos) break; ++p; } std::sort(v.rbegin(), v.rend()); } return v; }();
        static std::mutex m; if (todo.empty()) return;
        std::lock_guard<std::mutex> lk(m);
        const uint64_t t0 = todo.back() >= (1ull << 62) ? (g_ts2Anker == ~0ull ? ~0ull : g_ts2Anker + (todo.back() - (1ull << 62))) : todo.back();
        if (!todo.empty() && vs >= t0) { todo.pop_back(); sotcRamDump(r, vs, ""); }
    }
}

// ---- ISO9660: real LSNs straight from the disc image (general, replaces SotC's fixed file table) ----
namespace ts2_iso
{
    std::mutex g_m;
    std::FILE *g_f = nullptr;
    bool open()
    {
        if (g_f) return true;
        const auto p = PS2Runtime::getIoPaths().cdImage;
        if (p.empty()) return false;
        g_f = ts2Oeffnen(p);
        if (!g_f)
        {
            static bool gemeldet = false;
            if (!gemeldet) std::fprintf(stderr, "[TS2] ERROR: disc image not readable (moved or renamed?): %s\n", p.string().c_str());
            gemeldet = true;
        }
        return g_f != nullptr;
    }
    bool sector(uint32_t lsn, uint8_t *buf)
    {
        return ts2Seek(g_f, static_cast<uint64_t>(lsn) * 2048u) && std::fread(buf, 1, 2048, g_f) == 2048;
    }
    // Path like "\PAK\CHR.PAK;1" or "cdrom0:\MUSIC\LEVEL1\3.VAG;1" -> lsn/size; case-insensitive
    bool lookup(const std::string &path, uint32_t &lsn, uint32_t &size)
    {
        std::lock_guard<std::mutex> lk(g_m);
        if (!open()) return false;
        uint8_t b[2048];
        if (!sector(16, b) || b[0] != 1 || std::memcmp(b + 1, "CD001", 5) != 0) return false;
        uint32_t dLsn, dSize; std::memcpy(&dLsn, b + 156 + 2, 4); std::memcpy(&dSize, b + 156 + 10, 4);
        std::string rest = normCdName(path);
        while (!rest.empty())
        {
            const auto cut = rest.find('\\');
            const std::string part = rest.substr(0, cut);
            rest = cut == std::string::npos ? std::string() : rest.substr(cut + 1);
            bool found = false;
            for (uint32_t off = 0; off < dSize && !found; off += 2048)
            {
                if (!sector(dLsn + off / 2048, b)) return false;
                for (uint32_t i = 0; i < 2048 && b[i];)
                {
                    const uint8_t len = b[i];
                    std::string n(reinterpret_cast<char *>(b + i + 33), b[i + 32]);
                    if (const auto sc = n.find(';'); sc != std::string::npos) n.resize(sc);
                    while (!n.empty() && n.back() == '.') n.pop_back();
                    for (auto &c : n) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    if (n == part)
                    {
                        std::memcpy(&dLsn, b + i + 2, 4); std::memcpy(&dSize, b + i + 10, 4);
                        found = true; break;
                    }
                    i += len;
                }
            }
            if (!found) return false;
        }
        lsn = dLsn; size = dSize;
        return true;
    }
}
// Missing level files (fix for the white Desert Eagle): the weapon models live in GUN.PAK, but each level archive
// carries its own copy of the textures it needs. Six arcade levels (21, 29, 43, 45, 48, 55) lack texture 1467, which
// the restored Desert Eagle (placeholder model "defaultgun") uses, so the game falls back to a blank white texture.
// When the game asks for a level archive, the port builds a copy with the missing files from GUN.PAK appended, and
// serves it at a virtual sector number past the disc end (g_ps2xCdOverlay in the IOP CD driver). The game searches
// archive directories linearly, so appended entries are found. TS2_NACHLIEFERN=0 = off;
// TS2_NACHLIEFERN_TEX=1467,1234 = list of texture numbers (default 1467).
extern "C" { extern bool (*g_ps2xCdOverlay)(unsigned lsn, unsigned sectors, unsigned char *out); }
namespace ts2_nachliefern
{
    struct Virt { uint32_t lsn; std::vector<uint8_t> data; };
    std::mutex g_m;
    std::vector<Virt> g_virt;
    std::map<std::string, size_t> g_cache;
    constexpr uint32_t kBasis = 0x00300000u, kSlot = 0x00004000u;   // sectors: 6 GB, 32 MB per archive

    bool overlay(unsigned lsn, unsigned sectors, unsigned char *out)
    {
        std::lock_guard<std::mutex> lk(g_m);
        for (const Virt &v : g_virt)
        {
            const uint32_t n = static_cast<uint32_t>((v.data.size() + 2047u) / 2048u);
            if (lsn < v.lsn || lsn >= v.lsn + kSlot) continue;
            for (unsigned i = 0; i < sectors; ++i)
            {
                const uint64_t off = static_cast<uint64_t>(lsn - v.lsn + i) * 2048u;
                std::memset(out + static_cast<size_t>(i) * 2048u, 0, 2048);
                if (lsn - v.lsn + i < n)
                    std::memcpy(out + static_cast<size_t>(i) * 2048u, v.data.data() + off, std::min<uint64_t>(2048u, v.data.size() - off));
            }
            return true;
        }
        return false;
    }
    bool lesen(uint32_t lsn, uint32_t size, std::vector<uint8_t> &out)
    {
        out.assign((static_cast<size_t>(size) + 2047u) & ~size_t(2047u), 0);
        std::lock_guard<std::mutex> lk(ts2_iso::g_m);
        if (!ts2_iso::open()) return false;
        for (size_t i = 0; i < out.size() / 2048u; ++i)
            if (!ts2_iso::sector(lsn + static_cast<uint32_t>(i), out.data() + i * 2048u)) return false;
        out.resize(size);
        return true;
    }
    struct Eintrag { std::string name; uint32_t off, size; };
    bool verzeichnis(const std::vector<uint8_t> &d, std::vector<Eintrag> &e, uint32_t &dirOff, uint32_t &dirSize)
    {
        if (d.size() < 12 || std::memcmp(d.data(), "P4CK", 4) != 0) return false;
        std::memcpy(&dirOff, d.data() + 4, 4); std::memcpy(&dirSize, d.data() + 8, 4);
        if (static_cast<uint64_t>(dirOff) + dirSize > d.size()) return false;
        for (uint32_t i = 0; i + 60 <= dirSize; i += 60)
        {
            const uint8_t *p = d.data() + dirOff + i; Eintrag x;
            x.name.assign(reinterpret_cast<const char *>(p), strnlen(reinterpret_cast<const char *>(p), 48));
            std::memcpy(&x.off, p + 48, 4); std::memcpy(&x.size, p + 52, 4); e.push_back(x);
        }
        return true;
    }
    // name = the archive the game asked for; lsn/size are replaced when a patched copy is served
    void pruefen(const std::string &name, uint32_t &lsn, uint32_t &size)
    {
        static const bool an = [] { return ts2Opt("deagle_texture", "TS2_NACHLIEFERN", 0) != 0; }();
        if (!an || name.find("\\L_") == std::string::npos || (name.find("_AR.PAK") == std::string::npos && name.find("_ST.PAK") == std::string::npos)) return;
        {
            std::lock_guard<std::mutex> lk(g_m);
            const auto it = g_cache.find(name);
            if (it != g_cache.end()) { if (it->second != SIZE_MAX) { lsn = g_virt[it->second].lsn; size = static_cast<uint32_t>(g_virt[it->second].data.size()); } return; }
        }
        static std::vector<std::string> wunsch = [] {
            std::vector<std::string> w; const char *e = std::getenv("TS2_NACHLIEFERN_TEX"); std::string s = e && *e ? e : "1467";
            size_t a = 0; while (a < s.size()) { size_t b = s.find(',', a); if (b == std::string::npos) b = s.size();
                const int n = std::atoi(s.substr(a, b - a).c_str()); char buf[40]; std::snprintf(buf, sizeof buf, "textures/%04d.raw", n); w.push_back(buf); a = b + 1; }
            return w; }();
        size_t ergebnis = SIZE_MAX;
        std::vector<uint8_t> lvl; std::vector<Eintrag> le; uint32_t ldo = 0, lds = 0;
        if (lesen(lsn, size, lvl) && verzeichnis(lvl, le, ldo, lds))
        {
            std::vector<std::string> fehlt;
            for (const std::string &w : wunsch)
                if (std::none_of(le.begin(), le.end(), [&](const Eintrag &x) { return x.name == w; })) fehlt.push_back(w);
            uint32_t glsn = 0, gsize = 0; std::vector<uint8_t> gun; std::vector<Eintrag> ge; uint32_t gdo = 0, gds = 0;
            if (!fehlt.empty() && ts2_iso::lookup("\\PAK\\GUN.PAK;1", glsn, gsize) && lesen(glsn, gsize, gun) && verzeichnis(gun, ge, gdo, gds))
            {
                std::vector<uint8_t> neu(lvl.begin(), lvl.begin() + ldo);       // files as they are, old directory dropped
                std::vector<uint8_t> dir(lvl.begin() + ldo, lvl.begin() + ldo + lds);
                int dazu = 0;
                for (const std::string &w : fehlt)
                    for (const Eintrag &g : ge)
                        if (g.name == w && static_cast<uint64_t>(g.off) + g.size <= gun.size())
                        {
                            neu.resize((neu.size() + 2047u) & ~size_t(2047u), 0);
                            const uint32_t off = static_cast<uint32_t>(neu.size());
                            neu.insert(neu.end(), gun.begin() + g.off, gun.begin() + g.off + g.size);
                            uint8_t e[60] = {}; std::memcpy(e, g.name.data(), std::min<size_t>(47, g.name.size()));
                            std::memcpy(e + 48, &off, 4); std::memcpy(e + 52, &g.size, 4);
                            std::memcpy(e + 56, gun.data() + gdo + (&g - ge.data()) * 60 + 56, 4);
                            dir.insert(dir.end(), e, e + 60); ++dazu;
                            std::fprintf(stderr, "[restored] %s: %s added from GUN.PAK\n", name.c_str(), w.c_str());
                        }
                if (dazu)
                {
                    neu.resize((neu.size() + 2047u) & ~size_t(2047u), 0);
                    const uint32_t nDo = static_cast<uint32_t>(neu.size()), nDs = static_cast<uint32_t>(dir.size());
                    neu.insert(neu.end(), dir.begin(), dir.end());
                    std::memcpy(neu.data() + 4, &nDo, 4); std::memcpy(neu.data() + 8, &nDs, 4);
                    std::lock_guard<std::mutex> lk(g_m);
                    if (neu.size() < static_cast<size_t>(kSlot) * 2048u)
                    {
                        Virt v; v.lsn = kBasis + static_cast<uint32_t>(g_virt.size()) * kSlot; v.data.swap(neu);
                        g_virt.push_back(std::move(v)); ergebnis = g_virt.size() - 1;
                        g_ps2xCdOverlay = &overlay;
                    }
                }
            }
        }
        std::lock_guard<std::mutex> lk(g_m);
        g_cache[name] = ergebnis;
        if (ergebnis != SIZE_MAX) { lsn = g_virt[ergebnis].lsn; size = static_cast<uint32_t>(g_virt[ergebnis].data.size()); }
    }
}

namespace
{
    // int sceCdSearchFile(sceCdlFILE *fp, const char *name) / sceCdLayerSearchFile(fp, name, layer)
    // sceCdlFILE = {u32 lsn, u32 size, char name[16], u8 date[8]}
    void ts2_sceCdSearchFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rtp)
    {
        ts2_dtoa_test::versuch(rdram, ctx, rtp);
        const uint32_t fp = arg(ctx, 4), namePtr = arg(ctx, 5);
        std::string name;
        for (uint32_t i = 0; i < 255; ++i) { const char c = static_cast<char>(rdram[(namePtr + i) & kRamMask]); if (!c) break; name.push_back(c); }
        {   // test route shortcut TS2_LEVEL_UMLEITEN="35:NN" (level start hook): load the redirected level's intro cutscene too
            static const std::string um = [] { const char *e = std::getenv("TS2_LEVEL_UMLEITEN"); return std::string(e ? e : ""); }();
            const size_t k = name.find("CS_L_35.");
            if (k != std::string::npos && um.size() == 5 && um.compare(0, 3, "35:") == 0) { name[k + 5] = um[3]; name[k + 6] = um[4]; std::fprintf(stderr, "[levelstart] intro cutscene redirected: %s\n", name.c_str()); }
        }
        uint32_t lsn = 0, size = 0;
        bool da = ts2_iso::lookup(name, lsn, size);
        // Story levels as arcade maps (hidden content): the game asks for \PAK\ARCADE\L_<n>_AR.PAK; the disc has that
        // file only for the regular arcade maps. For a level without one, the story archive of the same level is used.
        if (!da)
        {
            const std::string k = normCdName(name); const auto a = k.find("ARCADE\\L_"); const auto e = k.find("_AR.PAK");
            if (a != std::string::npos && e != std::string::npos && e > a + 9)
            {
                const std::string ers = k.substr(0, a) + "STORY\\L_" + k.substr(a + 9, e - (a + 9)) + "_ST.PAK";
                da = ts2_iso::lookup(ers, lsn, size);
                if (da) std::fprintf(stderr, "[TS2] arcade archive %s missing, using %s\n", name.c_str(), ers.c_str());
            }
        }
        if (da) ts2_nachliefern::pruefen(normCdName(name), lsn, size);
        if (da)
        {
            uint8_t *out = rdram + (fp & kRamMask);
            std::memset(out, 0, 32);
            std::memcpy(out + 0, &lsn, 4); std::memcpy(out + 4, &size, 4);
            const std::string key = normCdName(name);
            const std::string leaf = key.substr(key.rfind('\\') == std::string::npos ? 0 : key.rfind('\\') + 1);
            std::strncpy(reinterpret_cast<char *>(out + 8), leaf.c_str(), 15);
            static int n = 0;
            if (n++ < 200) std::fprintf(stderr, "[TS2] sceCdSearchFile %s -> lsn %u size %u\n", name.c_str(), lsn, size);
            ret(ctx, 1);
        }
        else
        {
            std::fprintf(stderr, "[TS2] sceCdSearchFile %s -> not found\n", name.c_str());
            ret(ctx, 0);
        }
        leave(ctx);
    }
}
// Definitions under the generated names (tools/ts2_bauen.sh empties the generated files of the same name)
#define TS2_DEFINE(GEN_NAME, IMPL) \
    void GEN_NAME(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) { IMPL(rdram, ctx, runtime); }
TS2_DEFINE(sceCdLayerSearchFile_0x488dc0, ts2_sceCdSearchFile)

// libmtap (multitap): the original asks MTAPMAN.IRX, which queries the hardware over SIO2 (not reproduced in the port).
// Pad input is HLE anyway (Pad.cpp), so here: multitap on port 1 when a third gamepad is plugged in.
namespace
{
    void ts2_sceMtapPortOpen(uint8_t *, R5900Context *ctx, PS2Runtime *) { ret(ctx, 1); leave(ctx); }
    void ts2_sceMtapPortClose(uint8_t *, R5900Context *ctx, PS2Runtime *) { ret(ctx, 1); leave(ctx); }
    void ts2_sceMtapGetConnection(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t port = arg(ctx, 4);
        const int r = (port == 0u && ::ps2xMultitapActive()) ? 1 : 0;
        static int n = 0;
        if (n++ < 20) std::fprintf(stderr, "[MTAP] GetConnection port=%u -> %d\n", port, r);
        ret(ctx, r);
        leave(ctx);
    }
}
TS2_DEFINE(sceMtapPortOpen_0x44e248, ts2_sceMtapPortOpen)
TS2_DEFINE(sceMtapPortClose_0x44e2b8, ts2_sceMtapPortClose)
TS2_DEFINE(sceMtapGetConnection_0x44e328, ts2_sceMtapGetConnection)

// TS2_STUBCOUNT=1 (only with instrumented code, tools/ts2_stub_zaehlen.py): how often is each HLE replacement function
// called? Output at exit and every minute to stderr ("[STUBS] name=count ...").
#include <unordered_map>
extern uint32_t g_ps2xGameGParamAddr;   // Runtime GS.cpp: the game's sceGsGParam (sceGsGetGParam 0x4416E0 -> 0x56A250)
void ts2StubCount(const char *name)
{
    static std::mutex m; static std::unordered_map<const char *, uint64_t> cnt; static auto last = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> l(m);
    ++cnt[name];
    const auto now = std::chrono::steady_clock::now();
    if (now - last > std::chrono::seconds(20))
    {
        last = now;
        std::vector<std::pair<std::string, uint64_t>> v(cnt.begin(), cnt.end());
        std::sort(v.begin(), v.end());
        std::fprintf(stderr, "[STUBS]");
        for (const auto &[n, c] : v) std::fprintf(stderr, " %s=%llu", n.c_str(), (unsigned long long)c);
        std::fprintf(stderr, "\n");
    }
}

// TS2_DTOA_TEST=1 (test runs only): call the game's ORIGINAL functions malloc (0x48EE78) and sprintf (0x490180)
// once while the game is running, as at the gun turret (printf("%f") -> _dtoa_r -> _Balloc -> malloc).
// Runs in the EE context (on the first sceCdSearchFile); registers are restored afterwards.
namespace ts2_dtoa_test
{
    bool rufe(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, uint32_t fn, uint32_t magic)
    {
        ctx->r[31] = _mm_set_epi64x(0, static_cast<int64_t>(magic));
        ctx->pc = fn;
        for (int i = 0; i < 2000000 && ctx->pc != magic; ++i)
        {
            auto f = rt->lookupFunction(ctx->pc);
            if (!f) { std::fprintf(stderr, "[DTOA-TEST] no function for pc=0x%08X\n", ctx->pc); return false; }
            f(rdram, ctx, rt);
        }
        return ctx->pc == magic;
    }
    void versuch(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        static const bool aktiv = [] { const char *e = std::getenv("TS2_DTOA_TEST"); return e && *e == '1'; }();
        static bool fertig = false;
        if (aktiv && !fertig)
        {
            fertig = true;
            const R5900Context sicher = *ctx;
            const uint32_t sp = (GPR_U32(ctx, 29) - 0x800u) & ~0xFu, buf = sp + 0x100u, fmt = sp + 0x300u, magic = 0x00200000u;
            ctx->r[29] = _mm_set_epi64x(0, static_cast<int64_t>(sp));
            std::memset(rdram + buf, 0, 0x100);
            const char *f = "%f|%.3f|%d";
            std::memcpy(rdram + fmt, f, std::strlen(f) + 1);
            ctx->r[4] = _mm_set_epi64x(0, 64);
            const bool ok1 = rufe(rdram, ctx, rt, 0x0048EE78u, magic);
            const uint32_t m = GPR_U32(ctx, 2);
            std::fprintf(stderr, "[DTOA-TEST] malloc(64) -> 0x%08X (%s)\n", m, ok1 ? "zurueck" : "NICHT zurueck");
            // Soft-float routines (libgcc fp-bit) one by one against the host: dpadd/dpsub/dpmul/dpdiv (a0,a1 -> v0)
            {
                struct R { const char *n; uint32_t ad; int op; };
                const R rs[] = {{"dpadd", 0x0048C9F8u, 0}, {"dpsub", 0x0048CA50u, 1}, {"dpmul", 0x0048CAB8u, 2}, {"dpdiv", 0x0048CD68u, 3}};
                const double paare[][2] = {{1.5, 2.25}, {1234.5678, 10.0}, {0.5, 3.0}, {3.14159, 2.71828}, {1e10, 1e-5}, {-2.25, 0.1}, {7.0, 0.0001}};
                int fehler = 0;
                for (const R &r : rs)
                    for (const auto &pq : paare)
                    {
                        int64_t a, b; std::memcpy(&a, &pq[0], 8); std::memcpy(&b, &pq[1], 8);
                        ctx->r[29] = _mm_set_epi64x(0, static_cast<int64_t>(sp));
                        ctx->r[4] = _mm_set_epi64x(0, a); ctx->r[5] = _mm_set_epi64x(0, b);
                        rufe(rdram, ctx, rt, r.ad, magic);
                        const uint64_t v = static_cast<uint64_t>(_mm_cvtsi128_si64(ctx->r[2])); double g; std::memcpy(&g, &v, 8);
                        const double h = r.op == 0 ? pq[0] + pq[1] : r.op == 1 ? pq[0] - pq[1] : r.op == 2 ? pq[0] * pq[1] : pq[0] / pq[1];
                        uint64_t hb; std::memcpy(&hb, &h, 8);
                        if (hb != v) { ++fehler; std::fprintf(stderr, "[DTOA-TEST] %s(%.17g, %.17g) = %.17g, Host %.17g FALSCH (%016llx vs %016llx)\n", r.n, pq[0], pq[1], g, h,
                                                              (unsigned long long)v, (unsigned long long)hb); }
                    }
                std::fprintf(stderr, "[DTOA-TEST] Softfloat: %d Abweichungen\n", fehler);
            }
            // several values one by one: "%f" with exactly one double (in $a2), plus a "%d" check
            const double werte[] = {1.5, 0.5, 100.0, 1234.5678, 3.14159, -2.25, 0.001, 1e10, 123456789.0};
            const char *f1 = "%f";
            std::memcpy(rdram + fmt, f1, 3);
            for (double w : werte)
            {
                int64_t bits; std::memcpy(&bits, &w, 8);
                std::memset(rdram + buf, 0, 0x100);
                ctx->r[29] = _mm_set_epi64x(0, static_cast<int64_t>(sp));
                ctx->r[4] = _mm_set_epi64x(0, buf); ctx->r[5] = _mm_set_epi64x(0, fmt); ctx->r[6] = _mm_set_epi64x(0, bits);
                const bool ok2 = rufe(rdram, ctx, rt, 0x00490180u, magic);
                char host[64]; std::snprintf(host, sizeof host, "%f", w);
                const char *g = reinterpret_cast<const char *>(rdram + buf);
                std::fprintf(stderr, "[DTOA-TEST] %%f %-14s -> %-22.40s %s%s\n", host, g, std::strcmp(host, g) == 0 ? "OK" : "FALSCH", ok2 ? "" : " (NICHT zurueck)");
            }
            *ctx = sicher;
        }
    }
}

namespace ps2_stubs { void setPadOverrideState(uint16_t buttons, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry); void clearPadOverrideState(); }
namespace
{
    // SOTC_INPUT="tick:key,tick:key*N,..." (same format as SotC): "key" holds 8 VSyncs, "key*N" N VSyncs.
    // Keys: x o s t start select up down left right l1 l2 r1 r2, analog lup/ldown/lleft/lright, rup/rdown/rleft/rright.
    // Through the runtime's setPadOverrideState (libpad HLE), port 0. Without SOTC_INPUT the real gamepad stays active.
    // TS2_WIDESCREEN=1: true 16:9 - aspect ratio constants as in the PCSX2 patch SLUS-20314_12532F1C.pnach
    // ("Widescreen 16:9", author No.47, patch=1 = every frame): 0x3f955555 (1.1667) -> 0x3fc71c71 (1.5556).
    // Data only, no code -> no retranslation needed. The renderer is set to 16:9 as well (PS2X_PCSX2_WIDESCREEN=1).
    // ---- Mouse aiming (PC): set the camera rotation directly in the player object ----
    // Method and object layout as in the Mouse Injector (GameCube version of TS2, GPL-2.0+, Carnivorous/garungorp):
    // yaw +0x148 and pitch +0x14C (degrees), crosshair sway +0x8B8/+0x8BC (-1..1). The PS2 addresses were found by
    // comparing RAM (right stick turns/tilts): player pointer 0x59DC0C, pitch limit 0x59DC1C (40 degrees).
    // Last pad state from SOTC_INPUT (test runs): the free camera reads it instead of the real pad
    static uint16_t g_skriptPad = 0; static uint8_t g_skriptAx[4] = {0x80, 0x80, 0x80, 0x80}; static bool g_skriptPadDa = false; static uint16_t g_skriptPadRoh = 0; static uint8_t g_skriptRStickRoh[2] = {0x80, 0x80};
    bool g_ts2MiniAktiv = false;   // an uplink minigame draws right now (mouse layer, same thread)
    std::atomic<bool> g_ts2EigenesZiel{false};   // mouse aim mode active: the game's aim HUD is hidden, the port draws its crosshair
static std::atomic<bool> g_ts2EgoAktiv{false};   // first-person view in a running level (mouse layer, issue #28 flame words)
static int g_ts2UseRuhe = 0;   // VBlanks after a use (X) press in which the mouse / modern aiming leaves the view to the game
static std::atomic<bool> g_ts2KameraGeschuetz{false}; static std::atomic<bool> g_ts2KameraTerminal{false};   // security camera terminal in use (player +0x158 == 8)   // camera sits close to the player for a while: mounted gun
static std::atomic<bool> g_ts2RuhigZiel{false};         // steady crosshair active (option 45, issue #35): aim sway held at 0
static std::atomic<bool> g_ts2ZoomAktiv{false};   // mouse layer: the player zooms (zoom key, scope latch, L2)
static std::atomic<int> g_ts2FovWunsch{60};   // field of view chosen in the menu (bridge option 38), 60 = original
    std::atomic<bool> g_ts2MausZielt{false};     // mouse captured in first-person view: no game auto-aim
    static uint64_t g_ts2WechselTick = ~0ull >> 1;   // VBlank of the last weapon change (input or held model)
    std::atomic<bool> g_ts2Geschuetz{false};     // player on a turret / mounted gun (see maus::tick)
    // #32: mouse / modern pad aiming runs on the game thread at the pad read (see maus::tick); VBlank thread only as fallback
    std::atomic<uint64_t> g_ts2PadLeseTick{0};
    static unsigned g_ts2MausKorrektur = 0;
    // #53: pitch the mouse layer wrote in this frame, held through the game's view control (see 0x3CD7D0 below)
    static bool g_ts2NickHalten = false; static float g_ts2NickSoll = 0.f; static uint64_t g_ts2NickTick = 0; static unsigned g_ts2NickGehalten = 0;
    std::mutex g_ts2MausMx;
    // 3 Dec (user + Lukas online test, j2940): in an online arcade match the game reads pad 1 only every 6 to 7 VBlanks, so
    // the mouse turned at about 9 Hz and lost movement (steps were capped at 4 VBlanks): "hangs and stutters". When the pad
    // read is more than 2 VBlanks late, the VBlank thread turns in between (as before 1.4.4); offline the read comes every
    // frame and nothing changes. TS2_MAUS_LUECKE=<VBlanks> (tests; 10 = old behaviour).
    inline uint64_t ts2MausLuecke() { static const uint64_t v = [] { const char *e = std::getenv("TS2_MAUS_LUECKE"); return e && *e ? std::max<uint64_t>(1u, std::strtoull(e, nullptr, 10)) : uint64_t(2); }(); return v; }
    inline bool ts2MausAmPad() { static const bool alt = [] { const char *e = std::getenv("TS2_MAUS_VBLANK"); return e && *e == '1'; }(); return !alt; }
    namespace maus
    {
        constexpr uint32_t kSpielerZeiger = 0x0059DC0Cu;
        constexpr uint32_t kNickGrenze = 0x0059DC1Cu;
        inline float rf(const uint8_t *r, uint32_t a) { float v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; }
        inline void wf(uint8_t *r, uint32_t a, float v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); }
        // TS2_MAUS_TEST="tick:dx:dy*N,..." (test runs without a real mouse): dx/dy counts per VBlank for N VBlanks
        bool testDelta(uint64_t tick, int &dx, int &dy)
        {
            static const char *e = std::getenv("TS2_MAUS_TEST");
            if (!e || !*e) return false;
            struct T { uint64_t t, n; int dx, dy; };
            static std::vector<T> v = [] { std::vector<T> r; std::string s(e); size_t p = 0;
                while (p < s.size()) { T x{0, 1, 0, 0}; unsigned long long t = 0, n = 1; int a = 0, b = 0;
                    const size_t c = s.find(',', p); const std::string it = s.substr(p, c == std::string::npos ? std::string::npos : c - p);
                    const bool rel = !it.empty() && it[0] == '+';   // "+N:..." = N VBlanks after TS2_ANKER
                    if (std::sscanf(it.c_str() + (rel ? 1 : 0), "%llu:%d:%d*%llu", &t, &a, &b, &n) >= 3) { x.t = (rel ? (1ull << 62) : 0ull) + t; x.dx = a; x.dy = b; x.n = n; r.push_back(x); }
                    if (c == std::string::npos) break; p = c + 1; }
                return r; }();
            dx = dy = 0;
            for (const auto &x : v)
            {
                const uint64_t t0 = x.t >= (1ull << 62) ? (g_ts2Anker == ~0ull ? ~0ull - x.n : g_ts2Anker + (x.t - (1ull << 62))) : x.t;
                if (tick >= t0 && tick < t0 + x.n) { dx += x.dx; dy += x.dy; }
            }
            return true;
        }
        // Issue #32 (mouse / modern pad stutter as soon as the game runs below 60 frames, e.g. the elevator building in
        // Siberia): the view used to be written from the VBlank thread while the game thread was in the middle of its frame,
        // so a frame could read the old and the new angle at different points (or overwrite our write). Now tick() runs on
        // the game thread at the moment the game reads pad 1 (scePadRead, like the original takes its stick input) and turns
        // by the VBlanks that passed since the last call. TS2_MAUS_VBLANK=1 = old behaviour (VBlank thread, one step each).
        // 3 Dec (j2952): the camera pointer *(0x59DB7C) switches between the players' cameras while the game works through a
        // frame. At the pad read it is the own camera; the VBlank thread (online matches, pad read late) read it at random
        // moments and saw the other player's camera 43 m away -> "cutscene" about 1000 times. The VBlank thread now uses the
        // camera seen at the last pad read (if that read is recent).
        static bool s_ausPad = false; static uint32_t s_padKamera = 0; static uint64_t s_padKameraTick = 0;
        inline uint32_t kamera(const uint8_t *r)
        {
            uint32_t c = 0; std::memcpy(&c, r + 0x0059DB7Cu, 4);
            if (s_ausPad) { s_padKamera = c; s_padKameraTick = g_ps2xInputTick.load(std::memory_order_relaxed); }
            else if (s_padKamera != 0u && g_ps2xInputTick.load(std::memory_order_relaxed) <= s_padKameraTick + 10u) c = s_padKamera;
            return c;
        }
        static uint64_t s_letzterTick = 0; static int s_schritte = 1;
        void tick(uint8_t *r, uint64_t tick)
        {
            // 3 Dec: cap 8 (was 4, lost movement when the game read the pad late). A second call in the same VBlank (pad read and
            // VBlank thread, or two pad reads in one frame) turns by 0 VBlanks: before, it counted 1 and the stick / test mouse turned twice.
            s_schritte = s_letzterTick == 0 ? 1 : tick <= s_letzterTick ? 0 : static_cast<int>(std::min<uint64_t>(tick - s_letzterTick, 8u));
            // 5 Dec (Discord: "slight stuttering when looking around with the right stick, the mouse is smooth"): the game reads
            // pad 1 once per frame at a steady 60 (TS2_LESELOG: 250 reads / 250 VBlanks), but the read lands sometimes just
            // before and sometimes just after a VBlank, so the VBlank count between reads went 1,1,0,2,1 (35-43 of 250). The
            // read in the same VBlank returned without turning and the next one turned double: the view stood still for a frame,
            // then jumped (PCSX2 j3213: the same spot turns by an equal step every frame). While the reads come about one per
            // VBlank, every read is one frame now (one step), the difference is carried over and paid back one VBlank at a time.
            // Two reads per frame (ratio below 0.75, mounted guns) keep the old rule. TS2_PAD_GLATT=0 = old behaviour.
            {
                static const bool glatt = [] { const char *e = std::getenv("TS2_PAD_GLATT"); return !(e && *e == '0'); }();
                static uint64_t ring[16] = {}; static unsigned ri = 0, rn = 0; static int schuld = 0;
                const uint64_t alt = ring[ri]; ring[ri] = tick; ri = (ri + 1) & 15u; if (rn < 16) ++rn;
                const float takt = rn >= 16 ? static_cast<float>(tick - alt) / 16.0f : 1.0f;   // VBlanks per read over the last 16 reads
                const uint64_t roh = s_letzterTick == 0 ? 1u : (tick <= s_letzterTick ? 0u : tick - s_letzterTick);
                // only for modern gamepad aiming with the right stick out of its centre, not while zooming and not with the scripted
                // test mouse: a second pass in the same VBlank let go of the tap zoom (regression scopetap, pc893)
                static const int envMod = [] { const char *e = std::getenv("TS2_PAD_MODERN"); return (e && *e == '1') ? 1 : 0; }();
                static const bool testMaus = [] { const char *e = std::getenv("TS2_MAUS_TEST"); return e && *e; }();
                static int modC = 0; static unsigned modN = 0; if ((modN++ & 31u) == 0u) modC = ::ps2xGsBridgeOption(32, envMod);
                const unsigned ach = g_ps2xPadAchsenRoh.load(std::memory_order_relaxed);
                const int sx = static_cast<int>((ach >> 16) & 0xFFu) - 128, sy = static_cast<int>((ach >> 24) & 0xFFu) - 128;
                const bool stickAn = modC != 0 && !g_skriptPadDa ? (sx * sx + sy * sy > 30 * 30) : (modC != 0 && g_skriptPadDa);
                if (glatt && stickAn && !testMaus && !g_ts2ZoomAktiv.load(std::memory_order_relaxed) &&
                    s_ausPad && s_letzterTick != 0 && roh <= 2u && takt >= 0.75f && takt <= 1.25f)
                {
                    schuld += static_cast<int>(roh) - 1; s_schritte = 1;
                    if (schuld >= 2) { ++s_schritte; --schuld; }
                    if (schuld < -2) schuld = -2;
                }
                else schuld = 0;
            }
            // A second call in the same VBlank (the game read pad 1 twice in one frame) changes nothing: the first call already
            // set view, stick and state. Running it again with no new movement released the mounted gun (j2984, pc859: roof MG
            // "mounted gun left", view jumped) and, with the scripted mouse, let go of the zoom (scopetap, j2970).
            if (s_schritte == 0) return;
            int dx = 0, dy = 0;
            bool test = false;
            {   // scripted test mouse: every VBlank since the last call counts
                const uint64_t von = s_letzterTick == 0 ? tick : s_letzterTick + 1;   // same VBlank again: nothing new
                for (uint64_t t2 = von; t2 <= tick; ++t2) { int a = 0, b = 0; if (testDelta(t2, a, b)) { test = true; dx += a; dy += b; } }
            }
            s_letzterTick = tick;
            bool gefangen = test || ::ps2xGsBridgeMouse(dx, dy) != 0;
            // Modern gamepad aiming (settings menu, Controls; TS2_PAD_MODERN=1 for test runs; off by default, the original
            // controls stay as they are): the right stick turns the view directly, like the mouse does - crosshair fixed in
            // the screen centre, shots land on it, no auto-aim pulling the view. L2 is the zoom/scope button.
            static const int envModern = [] { const char *e = std::getenv("TS2_PAD_MODERN"); return (e && *e == '1') ? 1 : 0; }();
            static int modern = 0; if ((tick & 31u) == 0u) modern = ::ps2xGsBridgeOption(32, envModern);
            // Issue #41 (1.4.4, modern aiming fell back to the original aiming with an Xbox pad on Windows): the bridge
            // releases a captured mouse only when the pad was used AFTER the mouse, and a mouse lying on the desk can keep
            // reporting tiny sensor movements. Then the mouse stayed "captured", modern aiming stayed off and the right stick
            // went to the game. Now the right stick wins while the mouse only jitters (less than 3 counts per VBlank, no
            // real move for 0.5 s): modern aiming takes over at once, a real mouse move takes back control. TS2_PAD_VORRANG=0 = old rule.
            {
                static const bool vorrangAn = [] { const char *e = std::getenv("TS2_PAD_VORRANG"); return !(e && *e == '0'); }();
                static uint64_t mausEcht = 0, padStick = 0;
                // 1.4.5 (reports "juddery aiming", "camera is jumpy"): slow precise aiming sends 1-2 counts per VBlank, the
                // same size as sensor jitter (Steam Deck trackpad/gyro, #41). Jitter goes back and forth and cancels out, a real
                // move keeps its direction: the counts of the last 16 VBlanks summed up decide. The pad only takes over while
                // its right stick is moving right now.
                {
                    static int sx16[16] = {}, sy16[16] = {}; static int sumX = 0, sumY = 0; const int i16 = int(tick & 15u);
                    sumX += dx - sx16[i16]; sumY += dy - sy16[i16]; sx16[i16] = dx; sy16[i16] = dy;
                    if (std::abs(dx) + std::abs(dy) >= 3 || std::abs(sumX) + std::abs(sumY) >= 3) mausEcht = tick;
                }
                if (modern != 0 && !g_skriptPadDa)
                {
                    const unsigned a = g_ps2xPadAchsenRoh.load(std::memory_order_relaxed);
                    const int sx = static_cast<int>((a >> 16) & 0xFFu) - 128, sy = static_cast<int>((a >> 24) & 0xFFu) - 128;
                    if (sx * sx + sy * sy > 40 * 40) padStick = tick;   // well past stick drift
                }
                // #32/#50 (2 Dec, code reading): the pad only won while its stick was past 40 (of 127) RIGHT NOW (tick - padStick < 3).
                // Fine aiming with a small deflection, or a short stop, gave the stick back to the game = classic aiming while
                // the mouse stayed captured (always with "mouse and gamepad together", which never releases the mouse). Now
                // the pad keeps aiming after it took over until the mouse really moves again. TS2_PAD_HALTEN=0 = old rule.
                static const bool haltenAn = [] { const char *e = std::getenv("TS2_PAD_HALTEN"); return !(e && *e == '0'); }();
                if (vorrangAn && modern != 0 && gefangen && padStick > mausEcht && (haltenAn || tick - padStick < 3u) && tick - mausEcht > 30u)
                {
                    static uint64_t logAb = 0; if (tick >= logAb) { logAb = tick + 600u; std::fprintf(stderr, "[maus] modern pad: right stick in use, mouse only jitters - pad aims\n"); }
                    gefangen = false; dx = dy = 0;
                }
            }
            const bool padZiel = modern != 0 && !gefangen;
            float padX = 0.f, padY = 0.f;
            if (padZiel)
            {
                uint8_t rx = 0x80, ry = 0x80;
                if (g_skriptPadDa) { rx = g_skriptRStickRoh[0]; ry = g_skriptRStickRoh[1]; }
                else { const unsigned a = g_ps2xPadAchsenRoh.load(std::memory_order_relaxed); rx = static_cast<uint8_t>(a >> 16); ry = static_cast<uint8_t>(a >> 24); }
                float x = (static_cast<float>(rx) - 128.f) / 127.f, y = (static_cast<float>(ry) - 128.f) / 127.f;
                const float m = std::sqrt(x * x + y * y);
                constexpr float tot = 0.16f;   // radial dead zone, then a soft curve: fine aiming near the centre, fast turns at the edge
                if (m > tot) { const float n = std::min((m - tot) / (1.f - tot), 1.f); const float f = (0.35f * n + 0.65f * n * n) / m; padX = x * f; padY = y * f; }
                gefangen = true;
            }
            // First-person view? (player object present, yaw/pitch in the valid range) - otherwise touch nothing
            uint32_t pb = 0; std::memcpy(&pb, r + kSpielerZeiger, 4);
            bool ego = pb >= 0x100000u && pb < (PS2_RAM_SIZE - 0x10000u);
            // Co-op research: per player info record (array *(0x59DC0C) = gp-0x25E4, 0xD60 each; 0x59DC10 = gp-0x25E0 is
            // only the CURRENT player). Position at +0x194..+0x1A8 (two vectors, set together at 0x2B96F4), the
            // character object at +0x1BC. TS2_KOOP_LOG=1 prints them every 2 s. TS2_KOOP_START=1: when player 2 sits at
            // the origin, far away or exactly on player 1 (MapMaker story maps have only one start point), it is moved
            // 1 m beside player 1 once per level.
            {
                static const bool klog = [] { const char *e = std::getenv("TS2_KOOP_LOG"); return e && *e == '1'; }();
                static const bool kstart = [] { const char *e = std::getenv("TS2_KOOP_START"); return e && *e == '2'; }();   // old mover, research only
                uint32_t anz = 0, feld = 0; std::memcpy(&anz, r + ts2G(0x2ABCu), 4); std::memcpy(&feld, r + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK;
                if ((klog || kstart) && anz >= 2u && anz <= 4u && feld >= 0x100000u && feld + 4u * 0xD60u < PS2_RAM_SIZE)
                {
                    auto pos = [&](int k, float *v) { std::memcpy(v, r + feld + k * 0xD60u + 0x194u, 24); };
                    if (klog && tick % 120u == 0u)
                    {
                        std::fprintf(stderr, "[koop] t=%llu n=%u", (unsigned long long)tick, anz);
                        for (uint32_t k = 0; k < anz; ++k) { float v[6]; pos(k, v); uint32_t ch = 0; std::memcpy(&ch, r + feld + k * 0xD60u + 0x1BCu, 4);
                            std::fprintf(stderr, " p%u chr=%08X a=(%.1f %.1f %.1f) b=(%.1f %.1f %.1f)", k, ch, v[0], v[1], v[2], v[3], v[4], v[5]); }
                        // cameras: array gp-0x267C (0xF90 each), count gp-0x2678; drawn when (+0x218 64 bit & 0x300000000) == 0x100000000
                        uint32_t kfeld = 0, kanz = 0; std::memcpy(&kfeld, r + ts2G(0x267Cu), 4); std::memcpy(&kanz, r + ts2G(0x2678u), 4); kfeld &= PS2_RAM_MASK;
                        std::fprintf(stderr, " | cams %u at %08X", kanz, kfeld);
                        for (uint32_t k = 0; k < kanz && k < 5u && kfeld >= 0x100000u; ++k)
                        { uint32_t f[2]; float pp[3]; std::memcpy(f, r + kfeld + k * 0xF90u + 0x218u, 8); std::memcpy(pp, r + kfeld + k * 0xF90u + 0x27Cu, 12);
                          uint32_t ik = 0; std::memcpy(&ik, r + feld + k * 0xD60u + 8u, 4);
                          std::fprintf(stderr, " c%u=%08X(info %08X) fl=%08X%08X pos=(%.1f %.1f %.1f)", k, kfeld + k * 0xF90u, ik, f[1], f[0], pp[0], pp[1], pp[2]); }
                        std::fprintf(stderr, "\n");
                    }
                    static uint32_t s_gesetzt = 0;
                    uint32_t ch1 = 0; std::memcpy(&ch1, r + feld + 0xD60u + 0x1BCu, 4);
                    if (kstart && ch1 != 0u && s_gesetzt != ch1)
                    {
                        float a[6], b[6]; pos(0, a); pos(1, b);
                        auto ok = [](const float *v) { return std::isfinite(v[3]) && std::isfinite(v[4]) && std::isfinite(v[5]) && std::fabs(v[3]) < 1e5f && std::fabs(v[4]) < 1e5f && std::fabs(v[5]) < 1e5f; };
                        const bool aOk = ok(a) && (a[3] != 0.f || a[5] != 0.f);
                        // j1414: without a start point of its own player 2 starts at x = z = 0 and falls forever
                        const bool bSchlecht = !ok(b) || (std::fabs(b[3]) < 0.01f && std::fabs(b[5]) < 0.01f) || b[4] < a[4] - 30.f ||
                                               (std::fabs(b[3] - a[3]) < 0.05f && std::fabs(b[5] - a[5]) < 0.05f);
                        if (aOk && bSchlecht)
                        {
                            float nb[6] = {a[0] + 1.f, a[1], a[2], a[3] + 1.f, a[4], a[5]};
                            std::memcpy(r + feld + 0xD60u + 0x194u, nb, 24);
                            // j1415: the info record only mirrors the character; move the character itself. Every place in
                            // player 1's character object (and its +0x124 sub object) holding player 1's x/z gets the
                            // same value (x + 1 m) at the same place in player 2's objects.
                            uint32_t c0 = 0; std::memcpy(&c0, r + feld + 0x1BCu, 4); c0 &= PS2_RAM_MASK;
                            const uint32_t c1m = ch1 & PS2_RAM_MASK;
                            // j1424: the scan must stay inside the object (character 0x2A0, actor 0x1590, camera 0xF90);
                            // 0x1800 ran into the neighbouring characters and the third camera.
                            auto verschiebe = [&](uint32_t q0, uint32_t q1, const char *was, uint32_t gr) {
                                if (q0 < 0x100000u || q1 < 0x100000u || q0 + gr > PS2_RAM_SIZE || q1 + gr > PS2_RAM_SIZE) return;
                                for (uint32_t o = 0; o + 12u <= gr; o += 4u)
                                {
                                    float v[3]; std::memcpy(v, r + q0 + o, 12);
                                    if (std::fabs(v[0] - a[3]) < 0.05f && std::fabs(v[2] - a[5]) < 0.05f && std::fabs(v[1] - a[4]) < 3.f)
                                    { float w3[3] = {v[0] + 1.f, v[1], v[2]}; std::memcpy(r + q1 + o, w3, 12); std::fprintf(stderr, "[koop] %s +0x%X set\n", was, o); o += 8u; }
                                }
                                // j1419: also every place in player 2's own objects that holds player 2's current (wrong) position
                                for (uint32_t o = 0; o + 12u <= gr; o += 4u)
                                {
                                    float v[3]; std::memcpy(v, r + q1 + o, 12);
                                    if (std::fabs(v[0] - b[3]) < 0.05f && std::fabs(v[2] - b[5]) < 0.05f && std::fabs(v[1] - b[4]) < 3.f && (std::fabs(v[1]) > 1.f || std::fabs(b[4]) <= 1.f))
                                    { float w3[3] = {a[3] + 1.f, a[4] + (v[1] - b[4]), a[5]}; std::memcpy(r + q1 + o, w3, 12); std::fprintf(stderr, "[koop] %s own +0x%X set\n", was, o); o += 8u; }
                                }
                            };
                            verschiebe(c0, c1m, "character", 0x2A0u);
                            // j1422: player 2 stands, but his view stays black: the camera (info +8, gp-0x2674 while a
                            // player is drawn, 0xF90 each) still sits at the old start. Same treatment for the camera.
                            { uint32_t k0 = 0, k1 = 0; std::memcpy(&k0, r + feld + 8u, 4); std::memcpy(&k1, r + feld + 0xD60u + 8u, 4); verschiebe(k0 & PS2_RAM_MASK, k1 & PS2_RAM_MASK, "camera", 0xF90u); }
                            if (c0 >= 0x100000u && c1m >= 0x100000u)
                            { uint32_t s0 = 0, s1 = 0; std::memcpy(&s0, r + c0 + 0x124u, 4); std::memcpy(&s1, r + c1m + 0x124u, 4); verschiebe(s0 & PS2_RAM_MASK, s1 & PS2_RAM_MASK, "character +0x124", 0x1590u); }
                            static int s_mal = 0;
                            std::fprintf(stderr, "[koop] player 2 placed beside player 1 (%.1f %.1f %.1f) #%d\n", nb[3], nb[4], nb[5], ++s_mal);
                            if (s_mal >= 120) s_gesetzt = ch1;
                        }
                    }
                }
            }
            // Zwischensequenz (Issue #8: Maus-Fadenkreuz in Sequenzen sichtbar): im Spiel steht die Kamera *(0x59DB7C)
            // +0x27C/+0x280/+0x284 genau auf der Position der Figur +0x1A0/+0x1A4/+0x1A8, in Sequenzen woanders
            // (Messung cut913). Dann gilt das wie keine Ego-Sicht: kein Fadenkreuz, kein Zielmodus, keine Blickwinkel.
            if (ego)
            {
                static const bool seqAn = [] { const char *e = std::getenv("TS2_SEQUENZ"); return !(e && *e == '0'); }();
                uint32_t cam = kamera(r) & PS2_RAM_MASK;
                if (seqAn && cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u) && (pb & PS2_RAM_MASK) + 0x1B0u < PS2_RAM_SIZE)
                {
                    const uint32_t q = pb & PS2_RAM_MASK;
                    bool seq = std::fabs(rf(r, cam + 0x27C) - rf(r, q + 0x1A0)) > 0.5f || std::fabs(rf(r, cam + 0x280) - rf(r, q + 0x1A4)) > 0.5f ||
                               std::fabs(rf(r, cam + 0x284) - rf(r, q + 0x1A8)) > 0.5f;
                    // Issue #38 (1.4.3, mouse aiming choppy on the Siberia dam stairs, fine with a controller): on stairs the
                    // camera trails the player in HEIGHT only (up to ~0.7 m, see issue #31). That is still the player's own
                    // view, not a cutscene: with less than 0.3 m to the side and less than 1.2 m in height the camera
                    // counts as on the player. Before, every step flipped the state (log line, 4 KB RAM probe per VBlank).
                    // TS2_TREPPE=0 = old rule.
                    {
                        static const bool treppeAn = [] { const char *e = std::getenv("TS2_TREPPE"); return !(e && *e == '0'); }();
                        const float tx = rf(r, cam + 0x27C) - rf(r, q + 0x1A0), ty = rf(r, cam + 0x280) - rf(r, q + 0x1A4), tz = rf(r, cam + 0x284) - rf(r, q + 0x1A8);
                        if (treppeAn && seq && std::sqrt(tx * tx + tz * tz) < 0.3f && std::fabs(ty) < 1.2f) seq = false;
                    }
                    // 3 Dec (online test, j2945 logs): in an online arcade match the camera of a GUEST trails the player object by up to
                    // a few metres (the player position comes from the network a moment earlier or later than the camera), so the
                    // rule above saw a cutscene about 1000 times in 2.5 minutes and paused the mouse / modern aiming each time
                    // ("hangs all the time"). The match intro camera is far away; in an online match only more than 3 m counts.
                    // TS2_ONLINE_SEQ=0 = old rule.
                    {
                        static const bool onlAn = [] { const char *e = std::getenv("TS2_ONLINE_SEQ"); return !(e && *e == '0'); }();
                        if (onlAn && seq && ts2lobby::imMatch())
                        {
                            const float ox = rf(r, cam + 0x27C) - rf(r, q + 0x1A0), oy = rf(r, cam + 0x280) - rf(r, q + 0x1A4), oz = rf(r, cam + 0x284) - rf(r, q + 0x1A8);
                            if (ox * ox + oy * oy + oz * oz < 9.f) seq = false;
                        }
                    }
                    // Mounted gun seen by the camera: on a turret the game moves the camera onto the gun, about 1 m away from
                    // the player (user session 17 Nov: 0.7 to 1.3 m), while the held gun object does not change at all, so
                    // the weapon check below never saw the turret, the camera offset counted as a cutscene and the mouse
                    // layer switched off again and again ("turret only works now and then", issues #11/#18). A real cutscene
                    // camera is far away. Up to 2.5 m the mouse layer stays on; after 20 VBlanks in a row it counts as a
                    // mounted gun (no permanent aim mode there). TS2_KAMERA_NAH=0 = old behaviour.
                    static const bool nahAn = [] { const char *e = std::getenv("TS2_KAMERA_NAH"); return !(e && *e == '0'); }();
                    const float kdx = rf(r, cam + 0x27C) - rf(r, q + 0x1A0), kdy = rf(r, cam + 0x280) - rf(r, q + 0x1A4), kdz = rf(r, cam + 0x284) - rf(r, q + 0x1A8);
                    const float kDist = std::sqrt(kdx * kdx + kdy * kdy + kdz * kdz);
                    const bool nah = nahAn && seq && kDist < 2.5f;
                    // Issue #31 (Siberia dam stairwell, weapon jumping without input, modern aiming): on stairs and while crouching or
                    // landing the game lets the camera trail the player in HEIGHT by up to ~0.7 m (logs regen_20: 0.00 0.72 0.00),
                    // and camera shake moves it for a few frames. Both counted as "mounted gun" after 20 VBlanks and switched the
                    // permanent aim mode off and on again. A mounted gun moves the camera SIDEWAYS (0.7 to 1.3 m) and keeps it
                    // there: only a sideways offset of at least 0.6 m that stays put (moves less than 5 cm per VBlank) counts now.
                    // TS2_GESCHUETZ_STRENG=0 = old rule.
                    static const bool strengAn = [] { const char *e = std::getenv("TS2_GESCHUETZ_STRENG"); return !(e && *e == '0'); }();
                    static float altKdx = 0.f, altKdz = 0.f;
                    const float kHor = std::sqrt(kdx * kdx + kdz * kdz);
                    const bool ruhig = std::fabs(kdx - altKdx) < 0.05f && std::fabs(kdz - altKdz) < 0.05f;
                    altKdx = kdx; altKdz = kdz;
                    // to ENTER the mounted-gun state the offset must stand still for 20 VBlanks; once in, turning the gun (offset
                    // moves with it) keeps the state as long as the camera stays at least 0.6 m to the side (issue #24 turrets)
                    static int nahSeit = 0;
                    const bool drin = nahSeit >= 20;
                    const bool geschuetzLage = strengAn ? (nah && kHor >= 0.6f && (ruhig || drin)) : nah;
                    nahSeit = geschuetzLage ? std::min(nahSeit + 1, 100000) : 0;
                    g_ts2KameraGeschuetz.store(nahSeit >= 20, std::memory_order_relaxed);
                    static bool altSeq = false, altNah = false;
                    if (seq != altSeq || nah != altNah) { altSeq = seq; altNah = nah; static int nLog = 0; if (++nLog <= 40 || !seq) std::fprintf(stderr, "[maus] %s (camera %.2f m from the player, online match %d)\n", !seq ? "cutscene over" : nah ? "camera near the player (mounted gun or camera shake): mouse layer stays on" : "cutscene camera: mouse layer paused", kDist, ts2lobby::imMatch() ? 1 : 0); }
                    // Turret research (Siberia dam twin gun: the game moves the camera onto the gun, the mouse layer took that
                    // for a cutscene): camera distance from the player and the small integer words of the player object
                    // that change during the first 40 VBlanks after the camera leaves the player
                    static const bool probeAn = [] { const char *e = std::getenv("TS2_KAMERA_PROBE"); return e && *e == '1'; }();   // research only (1.4.3)
                    if (probeAn)
                    {
                        static uint64_t probeBis = 0; static std::vector<uint32_t> alt;
                        if (seq && probeBis == 0) { probeBis = tick + 40; alt.clear();
                            const float dx = rf(r, cam + 0x27C) - rf(r, q + 0x1A0), dy = rf(r, cam + 0x280) - rf(r, q + 0x1A4), dz = rf(r, cam + 0x284) - rf(r, q + 0x1A8);
                            // only with valid positions: while a level loads there is no player yet and the values are garbage
                            // (a RecompLauncher log read "dist inf" as floats running over)
                            if (std::isfinite(dx) && std::isfinite(dy) && std::isfinite(dz) && std::fabs(dx) < 1e6f && std::fabs(dy) < 1e6f && std::fabs(dz) < 1e6f)
                            std::fprintf(stderr, "[kamera] t=%llu off player by %.2f %.2f %.2f (dist %.2f) gun %x state %u\n", (unsigned long long)tick, dx, dy, dz, std::sqrt(dx * dx + dy * dy + dz * dz), ts2impact::ru(r, q + 0x584), ts2impact::ru(r, q + 0x574)); }
                        if (!seq) probeBis = 0;
                        if (probeBis && tick <= probeBis + 0)
                        {
                            std::vector<uint32_t> neu(0x1000 / 4); for (size_t i = 0; i < neu.size(); ++i) neu[i] = ts2impact::ru(r, q + static_cast<uint32_t>(i * 4));
                            if (!alt.empty()) { std::string z; int n = 0; for (size_t i = 0; i < neu.size() && n < 30; ++i) if (neu[i] != alt[i] && neu[i] < 0x10000u && alt[i] < 0x10000u) { char b2[40]; std::snprintf(b2, sizeof b2, " +%03zx:%x>%x", i * 4, alt[i], neu[i]); z += b2; ++n; }
                                if (!z.empty()) std::fprintf(stderr, "[kamera] t=%llu%s\n", (unsigned long long)tick, z.c_str()); }
                            alt = std::move(neu);
                        }
                    }
                    // Security camera terminals (3 Dec, Atom Smasher "Cam X.01", j2861-j2863): the view sits on the remote camera,
                    // so the camera rule took it for a cutscene and the mouse did nothing; the game pans the camera with the
                    // right stick. Player +0x158 = 8 while a camera terminal is in use (0 on foot, 6/7 on the roof MG). There the
                    // mouse is turned into right stick deflection like on a turret. TS2_KAMERA_TERMINAL=0 = off.
                    { static const bool ktAn = [] { const char *e = std::getenv("TS2_KAMERA_TERMINAL"); return !(e && *e == '0'); }();
                      const bool kt = ktAn && ts2impact::ru(r, q + 0x158u) == 8u;
                      static bool altKt = false; if (kt != altKt) { altKt = kt; std::fprintf(stderr, "[maus] %s\n", kt ? "camera terminal: mouse pans the camera (right stick)" : "camera terminal left"); }
                      g_ts2KameraTerminal.store(kt, std::memory_order_relaxed); }
                    if (seq && !nah && !g_ts2Geschuetz.load(std::memory_order_relaxed) && !g_ts2KameraTerminal.load(std::memory_order_relaxed)) ego = false;   // a turret may move the camera
                }
            }
            float gier = 0.f, nick = 0.f, grenze = 0.f;
            if (ego)
            {
                gier = rf(r, pb + 0x148); nick = rf(r, pb + 0x14C); grenze = rf(r, kNickGrenze);
                // Own pitch limit for the mouse (original 40 degrees): TS2_NICK_MAX or bridge option 11, at most 89
                static const float envMax = [] { const char *e = std::getenv("TS2_NICK_MAX"); return e ? static_cast<float>(std::atof(e)) : 0.f; }();
                const float wunsch = envMax > 0.f ? envMax : static_cast<float>(::ps2xGsBridgeOption(11, 0));
                const float spielGrenze = grenze;
                // The game clamps the pitch to its own limit every frame (test ts2_522) -> raise the game's limit
                // while the mouse is captured; otherwise restore the original value.
                static float s_origGrenze = 0.f;
                if (s_origGrenze == 0.f && grenze > 1.f && grenze <= 90.f) s_origGrenze = grenze;
                if (s_origGrenze > 0.f)
                {
                    const float soll = (gefangen && wunsch > s_origGrenze) ? std::min(wunsch, 89.f) : s_origGrenze;
                    if (grenze != soll && grenze > 1.f && grenze <= 90.f) { wf(r, kNickGrenze, soll); grenze = soll; }
                }
                ego = gier >= 0.f && gier < 360.f && spielGrenze > 1.f && spielGrenze <= 90.f && nick >= -grenze - 1.f && nick <= grenze + 1.f;
                // Only inside a level: the player's health struct must be alive (in the menus at game start the pointer
                // already looks plausible - the crosshair showed up in the main menu)
                {
                    const uint32_t hs = ts2impact::ru(r, pb + 0x1BC) & PS2_RAM_MASK;
                    const bool lebt = hs >= 0x100000u && hs < (PS2_RAM_SIZE - 0x1000u) && rf(r, hs + 0x1A0) >= 0.2f && rf(r, hs + 0x1A0) <= 500.f &&
                                      rf(r, hs + 0x19C) > 0.f && rf(r, hs + 0x19C) <= 1000.f;
                    // (Gesundheit ueber dem Maximum ist erlaubt: in Neo Tokyo heilt ein NPC ueber das Maximum hinaus, danach galt
                    // die Figur nicht mehr als lebendig und die Maus blieb aus - Issue #8, zweite Meldung)
                    if (!lebt) ego = false;
                }
            }
            // Aim mode (L2) slows walking by ~16 % (test ts2_300). So it is only held while zooming (the bridge holds L2 itself,
            // option 10) or when "always hold aim mode" is selected (option 5). Otherwise full walking speed and the
            // bridge's own crosshair (option 9 reports: first-person view with the mouse captured).
            // Mouse aiming: the game's aim mode (L2) is held all the time - only it shoots exactly where the crosshair is
            // (without it the game adds a random spread around its free-aim point). Its own wobbling aim HUD is hidden
            // (hook 0x2E18E8 below), the port's centre crosshair is the only one. TS2_MAUS_ZIELMODUS=0 = old behaviour.
            // 5 Dec (Discord: modern aiming crosshair stays on screen in the Anaconda minigame): while an uplink minigame
            // draws (g_ps2xMinispielTick, #43) the bridge gets no crosshair (options 9 and 61). The rest stays as it is (first try
            // with ego = false lost the X presses in the minigame menu, j3208/j3209). TS2_MINI_EGO=0 = old behaviour.
            {
                static const bool miniAus = [] { const char *e = std::getenv("TS2_MINI_EGO"); return !(e && *e == '0'); }();
                const uint64_t mt = g_ps2xMinispielTick.load(std::memory_order_relaxed);
                g_ts2MiniAktiv = miniAus && mt && tick >= mt && tick - mt < 20u;
            }
            static const bool immerZiel = [] { const char *e = std::getenv("TS2_MAUS_ZIELMODUS"); return !(e && *e == '0'); }();
            bool dauer = gefangen && ego && (immerZiel || ::ps2xGsBridgeOption(5, 0) != 0);
            const bool dauerBasis = dauer;   // permanent aim mode wanted (before scope locks / weapon change pauses)
            // Issue #35 (1.4.3): 'steady crosshair'. The permanent aim mode brings the game's aim sway (+0x8B8/+0x8BC, -1..1):
            // the crosshair drifts and the shots follow it. Option 45 (off = original) keeps both at 0 while the mouse or the
            // modern gamepad aims; the crosshair hooks below do the same right before the game reads them. TS2_RUHIG=1 forces it on.
            {
                static const int envRuhig = [] { const char *e = std::getenv("TS2_RUHIG"); return (e && *e == '1') ? 1 : 0; }();
                static int ruhig = 0; if ((tick & 31u) == 0u) ruhig = ::ps2xGsBridgeOption(45, envRuhig);
                const bool an = ruhig != 0 && ego;   // 1.4.5 (#46): also with the classic controller
                {   // TS2_PBDUMP=from-to (research, weapon idle bob): player struct 0x1000 + camera struct 0x800 every 2 VBlanks into /tmp/ts2_pbdump.bin
                    static const std::pair<uint64_t, uint64_t> pd = [] { const char *e = std::getenv("TS2_PBDUMP"); unsigned long long x = 0, y = 0; if (e) std::sscanf(e, "%llu-%llu", &x, &y); return std::make_pair(uint64_t(x), uint64_t(y)); }();
                    if (pd.second && tick >= pd.first && tick <= pd.second && (tick & 1u) == 0u)
                    {
                        static FILE *fd = std::fopen("/tmp/ts2_pbdump.bin", "wb");
                        const uint32_t q0 = pb & PS2_RAM_MASK; uint32_t cm = kamera(r) & PS2_RAM_MASK;
                        if (fd && q0 >= 0x100000u && q0 + 0x1000u < PS2_RAM_SIZE && cm >= 0x100000u && cm + 0x800u < PS2_RAM_SIZE)
                        { const uint32_t hdr[4] = {uint32_t(tick), q0, cm, 0u}; std::fwrite(hdr, 4, 4, fd); std::fwrite(r + q0, 1, 0x1000, fd); std::fwrite(r + cm, 1, 0x800, fd); std::fflush(fd); }
                    }
                }
                g_ts2RuhigZiel.store(an, std::memory_order_relaxed);
                const uint32_t q = pb & PS2_RAM_MASK;
                if (an && q >= 0x100000u && q + 0x8C0u < PS2_RAM_SIZE) { const float null = 0.f; std::memcpy(const_cast<uint8_t *>(r) + q + 0x8B8u, &null, 4); std::memcpy(const_cast<uint8_t *>(r) + q + 0x8BCu, &null, 4); }
            }
            // TS2_ZIEL_PAUSE=a-b (tests): no permanent aim mode between these ticks (like a short menu / focus loss)
            { static const std::pair<uint64_t, uint64_t> pz = [] { const char *e = std::getenv("TS2_ZIEL_PAUSE"); uint64_t a = 0, b = 0; if (e) std::sscanf(e, "%llu-%llu", reinterpret_cast<unsigned long long *>(&a), reinterpret_cast<unsigned long long *>(&b)); return std::make_pair(a, b); }();
              if (pz.second && tick >= pz.first && tick < pz.second) dauer = false; }
            // Option 7 (zoom key held) counts too: older bridges do not know option 10 and do not hold L2 themselves.
            const bool padL2 = padZiel && ((g_skriptPadDa ? g_skriptPadRoh : static_cast<uint16_t>(g_ps2xPadRoh.load(std::memory_order_relaxed))) & 0x0100u) != 0;
            // TS2_ZOOM_TEST="tick*N,..." (test runs): the mouse zoom key is down for N VBlanks from that tick
            const bool zoomTest = [&] { static const std::vector<std::pair<uint64_t, uint64_t>> v = [] { std::vector<std::pair<uint64_t, uint64_t>> r2; if (const char *e = std::getenv("TS2_ZOOM_TEST")) { std::string q(e); size_t p2 = 0;
                    while (p2 < q.size()) { unsigned long long a = 0, n = 1; if (std::sscanf(q.c_str() + p2, "%llu*%llu", &a, &n) >= 1) r2.push_back({a, n}); p2 = q.find(',', p2); if (p2 == std::string::npos) break; ++p2; } } return r2; }();
                for (const auto &x : v) if (tick >= x.first && tick < x.first + x.second) return true; return false; }();
            // TS2_GIB_KOMBI="tick:combo" (test tool, crossbow #21): gives the player a gun combo the way a pickup does.
            // Gun state = *(player +0x124) (a0 of gunPickedUpAmmo 0x2DAF50, caller 0x2AD738): +0x998 + 4*(combo-1) = owned flag,
            // +0xA3C + 4*ammo type = reserve ammo, +0xC8 = current combo. Combo table 0x4C9F98 (36 bytes): combo 37 = crossbow
            // (gun 36, Aztec kit), 36 = uplink. All ammo types get 50 so the gun can be used.
            { static const std::pair<uint64_t, uint32_t> gk = [] { std::pair<uint64_t, uint32_t> v{0, 0}; if (const char *e = std::getenv("TS2_GIB_KOMBI")) { unsigned long long a2 = 0; unsigned b2 = 0; if (std::sscanf(e, "%llu:%u", &a2, &b2) == 2) v = {a2, b2}; } return v; }();
              static bool gkFertig = false;   // once, at the first frame at or after the tick (the hook does not run on every tick)
              if (gk.first && !gkFertig && tick >= gk.first && pb && gk.second > 0u && gk.second < 42u && (gkFertig = true))
              {
                  uint32_t gs = ts2impact::ru(r, (pb & PS2_RAM_MASK) + 0x124u) & PS2_RAM_MASK;
                  // j2790: *(player +0x124) was not the gun state (cycling never reached the combo). Search the gun state by
                  // its content instead: current combo +0xC8 in 1..41 and owned flags (+0x998) for that combo and the uplink 36
                  {
                      int n = 0; uint32_t erst = 0;
                      for (uint32_t x = 0x600000u; x + 0xB00u < PS2_RAM_SIZE; x += 4u)   // heap only: j2792 found look-alike tables at 0x4B11A0..
                      {
                          const uint32_t cur = ts2impact::ru(r, x + 0xC8u);
                          if (cur == 0u || cur > 41u) continue;
                          if (ts2impact::ru(r, x + 0x994u + 4u * cur) != 1u || ts2impact::ru(r, x + 0x994u + 4u * 36u) != 1u) continue;   // flag of combo k at +0x998 + 4*(k-1)
                          if (ts2impact::ru(r, x + 0x994u) > 1u) continue;
                          if (const char *ck = std::getenv("TS2_GIB_AKTUELL"); ck && cur != static_cast<uint32_t>(std::atoi(ck))) continue;   // e.g. 5 = luger in hand
                          if (n++ < 6) std::fprintf(stderr, "[gibkombi] candidate gun state %07X (current combo %u)\n", x, cur);
                          if (!erst) erst = x;
                      }
                      if (erst) gs = erst;
                  }
                  if (gs >= 0x100000u && gs + 0xB00u < PS2_RAM_SIZE)
                  {
                      uint8_t *w = const_cast<uint8_t *>(r);
                      const uint32_t eins = 1u, fuenfzig = 50u, k = gk.second;
                      std::memcpy(w + gs + 0x994u + 4u * k, &eins, 4);   // +0x998 + 4*(k-1): the loop in 0x2DAF50 starts at combo 1
                      for (uint32_t m = 1; m < 28u; ++m) std::memcpy(w + gs + 0xA3Cu + 4u * m, &fuenfzig, 4);
                      const uint32_t alt = ts2impact::ru(r, gs + 0xC8u); std::memcpy(w + gs + 0xC8u, &k, 4);
                      std::fprintf(stderr, "[gibkombi] t=%llu gun state %06X: combo %u owned, current %u -> %u\n", (unsigned long long)tick, gs, k, alt, k);
                  }
              } }
            // TS2_WAFFE_TEST="tick:value,..." (research): writes the weapon index (player +0xD48) at that tick
            { static std::vector<std::pair<uint64_t, uint32_t>> wt = [] { std::vector<std::pair<uint64_t, uint32_t>> r2; if (const char *e = std::getenv("TS2_WAFFE_TEST")) { std::string q(e); size_t p2 = 0;
                    while (p2 < q.size()) { unsigned long long a2 = 0; unsigned v2 = 0; if (std::sscanf(q.c_str() + p2, "%llu:%u", &a2, &v2) == 2) r2.push_back({a2, v2}); p2 = q.find(',', p2); if (p2 == std::string::npos) break; ++p2; } } return r2; }();
              for (const auto &x : wt) if (x.first == tick && pb) { const uint32_t ad = (pb & PS2_RAM_MASK) + 0xD48u; if (ad + 4 <= PS2_RAM_SIZE) { std::memcpy(const_cast<uint8_t *>(r) + ad, &x.second, 4); std::fprintf(stderr, "[waffentest] t=%llu index %u written\n", (unsigned long long)tick, x.second); } } }
            const bool zoomTaste = ::ps2xGsBridgeOption(10, 0) != 0 || ::ps2xGsBridgeOption(7, 0) != 0 || zoomTest;
            bool zoomt = gefangen && ego && (zoomTaste || padL2);   // scope weapons: replaced by the tap latch below
            bool scopeOffen = false;   // scope weapon zoomed (also by the tap latch, zoom key already released)
            g_ps2xPadRStickAus.store((padZiel && ego && !g_ts2Geschuetz.load(std::memory_order_relaxed)) ? 1u : 0u, std::memory_order_relaxed);
            // Sniper rifle: its aim mode IS the scope. If the scope comes up although no zoom key is held, the permanent
            // aim mode is switched off until the weapon changes (D-pad left/right = mouse wheel) or the player respawns.
            // The zoom key still brings the scope up and takes it down again.
            {
                static bool sperre = false; static uint32_t sperrePb = 0, sperreModell = 0;
                const long long jetztMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                const bool scope = jetztMs - g_ps2xScopeMs.load(std::memory_order_relaxed) < 250;
                uint16_t pt = 0; uint8_t ax[4] = {0x80, 0x80, 0x80, 0x80};
                const bool dreieck = g_skriptPadDa ? (g_skriptPad & 0x00A0u) != 0 : (::ps2xGsBridgePad(pt, ax) && (pt & 0x00A0u) != 0);   // weapon change: D-pad right/left (mouse wheel)
                if (sperre && (pb != sperrePb || dreieck)) sperre = false;
                if (dreieck) g_ts2WechselTick = tick;   // weapon change pressed: the aim mode pauses (see below)
                // Remember the weapon slot (player +0xD48, test waffe862) of a weapon whose scope came up by itself: the next
                // time the player switches to that slot the permanent aim mode stays off from the first tick - before, the
                // scope flashed up once on every switch back to the sniper rifle and the accurate aim had to be re-armed.
                // The memory is per player object (a respawn gives a new inventory). If the zoom key is held on a
                // remembered slot and no scope shows within 40 ticks, the slot holds another weapon now and is forgotten.
                // TS2_SCOPE_SLOT=0 = old behaviour.
                static const bool slotAn = [] { const char *e = std::getenv("TS2_SCOPE_SLOT"); return e && *e == '1'; }();   // off: +0xD48 is the weapon class, shared by several weapons (the AK stayed zoomed after the sniper rifle, user report 15 Nov)
                static uint64_t scopeSlots = 0; static uint32_t slotsPb = 0; static uint64_t zoomSeit = 0;
                if (pb != slotsPb) { scopeSlots = 0; slotsPb = pb; }
                const uint32_t slot = (ego && pb) ? ts2impact::ru(r, pb + 0xD48) : 64u;
                const bool slotOk = slotAn && slot < 64u;
                if (!sperre && dauer && !zoomt && scope)
                {
                    sperre = true; sperrePb = pb; sperreModell = 0;
                    if (slotOk) scopeSlots |= (1ull << slot);
                    std::fprintf(stderr, "[maus] scope weapon (slot %u): permanent aim mode off until weapon change\n", slot);
                }
                if (slotOk && (scopeSlots >> slot) & 1ull)
                {
                    static uint32_t altSlot = 64u;
                    if (altSlot != slot) std::fprintf(stderr, "[maus] slot %u is a scope weapon: no permanent aim mode\n", slot);
                    altSlot = slot;
                    if (zoomt && !scope) { if (!zoomSeit) zoomSeit = tick; else if (tick - zoomSeit > 40) { scopeSlots &= ~(1ull << slot); zoomSeit = 0; std::fprintf(stderr, "[maus] slot %u: no scope with the zoom key - forgotten\n", slot); } }
                    else zoomSeit = 0;
                    if ((scopeSlots >> slot) & 1ull) dauer = false;
                }
                else zoomSeit = 0;
                if (sperre) dauer = false;
                // The held weapon straight from the game: player +0x584 -> gun object, its +8 = index into the game's model
                // table (0x5410C0, stride 0x24; the "<name>_ph.raw" entries, found in the ELF and by RAM dumps per weapon
                // slot, test waffe876). Weapons with a telescopic sight - sniperrifle (Sniper Rifle) and sniperbolt (Vintage
                // Rifle, which has its own scope graphics the scope detection above does not see: the player stayed in the
                // scope, user report 15 Nov) - never get the permanent aim mode: their aim mode IS the scope, it opens and
                // closes with the zoom key only. TS2_WAFFENTAB=0 = old behaviour (scope detection only).
                {
                    static const bool tabAn = [] { const char *e = std::getenv("TS2_WAFFENTAB"); return !(e && *e == '0'); }();
                    struct W { uint16_t modell; const char *name; bool scope; };
                    static const W kWaffen[] = {
                        {978, "defaultgun", false}, {981, "assaultshotgun", false}, {984, "silencedpistol", false}, {987, "electrogun", false},
                        {990, "flamethrower", false}, {993, "sniperrifle", true}, {996, "sniperbolt", true}, {999, "ak47", false},
                        {1002, "fireext", false}, {1007, "laser", false}, {1010, "plasmamachinegun", false}, {1013, "rocketlauncher", false},
                        {1016, "homingrocketlauncher", false}, {1019, "grenadelauncher", false}, {1022, "remotemine", false}, {1025, "timedmine", false},
                        {1028, "proxmine", false}, {1034, "tnt", false}, {1037, "tommygun", false}, {1040, "doublebarrelshotgun", false},
                        {1043, "magnum", false}, {1046, "scifihandgun", false}, {1049, "uzi", false}, {1052, "silencedluger", false},
                        {1055, "luger", false}, {1058, "mapboy", false}, {1061, "crossbow", false}, {1064, "minigun", false},
                        {1067, "powderkeg", false}, {1070, "brick", false}};
                    uint32_t modell = 0;
                    bool sonder = false;   // mounted gun / turret: weapon entry without a hand model (model -1)
                    if (ego && pb) { const uint32_t g = ts2impact::ru(r, pb + 0x584) & PS2_RAM_MASK; if (g >= 0x100000u && g < (PS2_RAM_SIZE - 0x100u)) { modell = ts2impact::ru(r, g + 8);
                        const uint32_t ix = ts2impact::ru(r, g + 0x30); sonder = modell == 0xFFFFFFFFu || (ix < 38u && ts2impact::ru(r, 0x004C3818u + 0x240u * ix) == 0xFFFFFFFFu); } }
                    // the scope lock ends with any weapon change, also one the pad check above did not see (mouse wheel)
                    if (sperre && ego && modell != 0u) { if (!sperreModell) sperreModell = modell; else if (modell != sperreModell) { sperre = false; std::fprintf(stderr, "[maus] weapon changed: scope lock released\n"); } }
                    const W *w = nullptr;
                    for (const W &k : kWaffen) if (k.modell == modell) { w = &k; break; }
                    static uint32_t altModell = ~0u;
                    // Turret research (Siberia dam: the mouse turned the player instead of the turret): every change of
                    // the held gun object is logged with its model, table index and the switch state.
                    { static uint32_t altG = 0; uint32_t gg = 0; if (ego && pb) gg = ts2impact::ru(r, pb + 0x584) & PS2_RAM_MASK;
                      if (ego && gg != altG) { altG = gg; uint32_t ix = 0, tab = 0; if (gg >= 0x100000u && gg < (PS2_RAM_SIZE - 0x100u)) { ix = ts2impact::ru(r, gg + 0x30); if (ix < 38u) tab = ts2impact::ru(r, 0x004C3818u + 0x240u * ix); }
                        std::fprintf(stderr, "[waffe] t=%llu gun %x model %u ix %u tab %x state %u\n", (unsigned long long)tick, gg, modell, ix, tab, ts2impact::ru(r, pb + 0x574)); } }
                    if (modell != altModell && ego) { altModell = modell; std::fprintf(stderr, "[maus] weapon model %u (%s)%s\n", modell, w ? w->name : "none/unknown", (w && w->scope) ? ": scope weapon, no permanent aim mode" : ""); }
                    // Geschuetz / fest montierte Waffe (Issue #6): kein Dauer-Zielmodus und damit kein gehaltenes L2 und keine
                    // Druckflanke - mit Maus-Zielen stieg die Figur sonst sofort wieder ab. TS2_GESCHUETZ=0 = altes Verhalten.
                    { static const bool gAn = [] { const char *e = std::getenv("TS2_GESCHUETZ"); return !(e && *e == '0'); }();
                      static bool altSonder = false;
                      if (g_ts2KameraGeschuetz.load(std::memory_order_relaxed)) sonder = true;   // turret recognised by the camera sitting on the gun
                      // Turrets where the player holds no gun object at all (user test 18 Nov, Siberia: after "use" the held gun
                      // pointer +0x584 is 0 for the whole ride, the camera sits on the player again after one VBlank, so neither
                      // check above saw it; the permanent aim mode kept L2 held and the game dropped the player off after about
                      // 1.5 s: "works now and then" = only when the aim mode happened to be off). A weapon change clears the
                      // pointer for one VBlank only, so 3 VBlanks in a row without a gun object count as a mounted gun.
                      { static int ohne = 0; const uint32_t g0 = (ego && pb) ? (ts2impact::ru(r, pb + 0x584) & PS2_RAM_MASK) : 1u;
                        ohne = (ego && pb && g0 == 0u) ? std::min(ohne + 1, 100000) : 0;
                        if (ohne >= 3) sonder = true; }
                      if (g_ts2KameraTerminal.load(std::memory_order_relaxed)) sonder = true;   // camera terminal: mouse -> right stick like a turret
                      // Issue #48 (2 Dec, j2800/j2801, Siberia roof MG): on this gun the camera leaves the player for one VBlank
                      // only and the held gun object (+0x584) does not change, so none of the checks above fired: the mouse
                      // turned the player instead of the gun. RAM dumps before / on / after the gun: player +0x8E4 holds a
                      // pointer (0x779430 there) exactly while the player is on the gun, 0 on foot. TS2_GESCHUETZ_8E4=0 = off.
                      { static const bool p8An = [] { const char *e = std::getenv("TS2_GESCHUETZ_8E4"); return !(e && *e == '0'); }();
                        // 3 Dec (j2846/j2847): on foot +0x8E4 also points at things in front of the player (Siberia start: object type 3
                        // near the crates, set/cleared every few frames) -> the mounted state flickered ~150 times and the
                        // permanent aim mode with it. Only together with player +0xE0 != 0 (0 on foot, 0.225 on the gun) it counts.
                        if (p8An && ego && pb) { const uint32_t m = ts2impact::ru(r, pb + 0x8E4) & PS2_RAM_MASK; float e0 = 0.f; { const uint32_t w = ts2impact::ru(r, pb + 0xE0); std::memcpy(&e0, &w, 4); }
                          if (m >= 0x100000u && m < (PS2_RAM_SIZE - 0x100u) && std::fabs(e0) > 0.05f && std::fabs(e0) < 10.f) sonder = true; } }
                      if (sonder != altSonder && ego) { altSonder = sonder; std::fprintf(stderr, "[maus] %s\n", sonder ? "mounted gun: no permanent aim mode" : "mounted gun left"); }
                      if (gAn && sonder) dauer = false;
                      g_ts2Geschuetz.store(gAn && sonder, std::memory_order_relaxed); }
                    // The game's own weapon table (0x4C3818, 0x240 bytes per weapon, 38 entries; found through the reload code
                    // at 0x2DBBD0): +0x00 model index, +0x08 flags (0x20 = telescopic sight: set for the two sniper rifles
                    // only), +0x54 field of view while the aim mode is held (degrees; 60 = no zoom, S47 40, Sniper 17,
                    // Vintage Rifle 10). The scope flag comes from there (the list above is the fallback).
                    // Permanent aim mode without zoom: while only the port holds the aim mode (no zoom key) the weapon's aim
                    // field of view is set to 60, the zoom key puts the original value back. Before, the view-scale hold
                    // below worked on the zoom transition value only and weapons like the S47 stayed zoomed in after a
                    // pickup (issue #5). TS2_ZIEL_FOV=0 = off.
                    {
                        // 46 entries: 0..37 are the regular weapons, entry 45 (0x4C9D58) is the restored Desert Eagle (model 978,
                        // made usable by the restored data). With 38 its aim view never got the fix and it stayed zoomed in
                        // like the AK before (user report 19 Nov). Entries 38..44 have no model (-1) and are never matched.
                        constexpr uint32_t kTab = 0x004C3818u, kGross = 0x240u; constexpr int kAnz = 46;
                        static const bool fovAn = [] { const char *e = std::getenv("TS2_ZIEL_FOV"); return !(e && *e == '0'); }();
                        static float orig[kAnz]; static bool origDa = false;
                        if (!origDa) { for (int i = 0; i < kAnz; ++i) orig[i] = ts2impact::rf(r, kTab + kGross * i + 0x54); origDa = true; }
                        int e = -1;
                        if (modell >= 200 && modell < 2000) for (int i = 0; i < kAnz; ++i) if (ts2impact::ru(r, kTab + kGross * i) == modell) { e = i; break; }
                        bool tabScope = w && w->scope;
                        if (e >= 0) tabScope = (ts2impact::ru(r, kTab + kGross * e + 8) & 0x20u) != 0;
                        if (tabAn && tabScope) dauer = false;
                        // Weapon change (user report 16 Nov: from the pistol to the Sniper Rifle the scope came up at once):
                        // the permanent aim mode of the old weapon was still held while the game already switched, and with
                        // a scope weapon a held aim mode IS the scope. While a change is pressed or the held model changes,
                        // the aim mode pauses for 45 VBlanks; a scope weapon then never gets it, any other weapon gets it
                        // back with a fresh press edge. TS2_WECHSEL_PAUSE=0 = old behaviour.
                        {
                            static const bool wpAn = [] { const char *e = std::getenv("TS2_WECHSEL_PAUSE"); return !(e && *e == '0'); }();
                            static uint32_t wpModell = 0;
                            if (modell != wpModell) { if (wpModell != 0) g_ts2WechselTick = tick; wpModell = modell; }
                            // Player +0x574 = weapon switch state (measured, test wort1009): 1 = weapon held, 2 lowering,
                            // 3 lowered, 0 empty hands, 5/6 raising. It leaves 1 about 20 VBlanks before the held model
                            // changes - also when the game switches by itself after a pickup (AK and Sniper Rifle went into
                            // their aim view on the first pickup, user report 16 Nov). Firing and reloading leave it at 1.
                            if (pb && ts2impact::ru(r, pb + 0x574) != 1u) g_ts2WechselTick = tick;
                            if (wpAn && tick - g_ts2WechselTick < 45u) dauer = false;
                        }
                        static int altE = -1;
                        if (fovAn)
                        {
                            if (altE >= 0 && altE != e) ts2impact::wf(r, kTab + kGross * altE + 0x54, orig[altE]);   // weapon changed: put it back
                            // With a field of view other than 60 chosen in the menu, the permanent aim mode must lead to
                            // that value as well (and for weapons whose aim view is 60 too): the game pulled the view back to
                            // 60 as long as the mouse layer held the aim mode, the slider only showed for a moment after a
                            // weapon change and the view swung between 60 and the chosen value (user test 17 Nov).
                            const float fovWunsch = static_cast<float>(g_ts2FovWunsch.load(std::memory_order_relaxed));
                            if (e >= 0 && orig[e] > 1.f && orig[e] <= 60.01f && !tabScope)
                            {
                                // dauerBasis, not dauer: during the short pause of a weapon change the table went back to
                                // the original aim view (AK 40 degrees) and the game took it as the target when the aim
                                // mode came back - the AK stayed zoomed in (user report 16 Nov, PC and Steam Deck).
                                const float soll = (dauerBasis && !zoomt) ? fovWunsch : orig[e];
                                if (ts2impact::rf(r, kTab + kGross * e + 0x54) != soll)
                                {
                                    ts2impact::wf(r, kTab + kGross * e + 0x54, soll);
                                    static int lg = 12; if (lg > 0) { --lg; std::fprintf(stderr, "[maus] aim field of view of weapon %u: %.1f (original %.1f)\n", modell, soll, orig[e]); }
                                }
                            }
                            altE = e;
                        }
                    }
                    // TS2_WAFFENLOG=1 (weapon matrix tests): every 10 ticks model, view scale (+0x914), ammo words (+0x8A0/+0x8A8),
                    // permanent aim mode / zoom key / scope picture - to compare each weapon's behaviour under the mouse layer
                    { static const bool wlog = std::getenv("TS2_WAFFENLOG") != nullptr;
                      if (wlog && ego && pb && tick % 10u == 0u)
                      { const long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                        std::fprintf(stderr, "[wlog] t=%llu m=%u %s fov=%.3f a0=%u a8=%u dauer=%d zoom=%d scope=%d\n", (unsigned long long)tick, modell, w ? w->name : "?",
                                     ts2impact::rf(r, pb + 0x914), ts2impact::ru(r, pb + 0x8A0), ts2impact::ru(r, pb + 0x8A8), dauer ? 1 : 0, zoomt ? 1 : 0,
                                     (nowMs - g_ps2xScopeMs.load(std::memory_order_relaxed) < 250) ? 1 : 0); } }
                    // Scope weapons with the mouse: the zoom key toggles the scope (tap = open, tap again = close; user request
                    // 15 Nov - the original needs the key held, a tap only flashed the scope up for half a second). Holding
                    // still works: a press longer than 20 ticks closes the scope on release. The latch drops on a weapon
                    // change, a new player object and when the mouse is released. TS2_SCOPE_TIPP=0 = hold only (original).
                    {
                        static const bool tippAn = [] { const char *e = std::getenv("TS2_SCOPE_TIPP"); return !(e && *e == '0'); }();
                        static bool latch = false, altTaste = false; static uint64_t gedruecktSeit = 0; static uint32_t latchPb = 0, latchModell = 0;
                        const bool taste = gefangen && ego && zoomTaste;
                        if (tippAn && tabAn && w && w->scope && gefangen && ego && pb == latchPb && modell == latchModell)
                        {
                            if (taste && !altTaste) { latch = !latch; gedruecktSeit = tick; }
                            if (!taste && altTaste && latch && tick - gedruecktSeit > 20) latch = false;   // it was a hold
                            zoomt = latch || taste || padL2;
                            scopeOffen = zoomt;
                        }
                        else latch = false;
                        latchPb = pb; latchModell = modell; altTaste = taste;
                    }
                }
            }
            const bool zielmodus = dauer || zoomt;
            // A held aim mode (L2) never gives the game a new press: with the sniper rifle the scope only opens on an
            // L2 press edge, so the zoom key / aim key did nothing (test sn713). When the player
            // presses the zoom key or the aim key himself while L2 is already held, L2 is released for 3 VBlanks.
            {
                static bool altZoom = false, altL2 = false, altGehalten = false; static int loslassen = 0;
                const bool roh = ((g_skriptPadDa ? g_skriptPadRoh : static_cast<uint16_t>(g_ps2xPadRoh.load(std::memory_order_relaxed))) & 0x0100u) != 0;
                if (altGehalten && ((zoomt && !altZoom) || (roh && !altL2))) loslassen = 3;
                // The permanent aim mode needs a press edge too: L2 held from the first tick of a life was not taken by the
                // game - the accurate aim only worked after the player had pressed the zoom key once (user report 14 Nov).
                // So when the permanent aim mode starts (level start, respawn = new player object, mouse captured again)
                // L2 is released for 3 VBlanks, and once more 1.5 s later in case the game was not ready for input yet.
                {
                    static bool altDauer = false; static uint32_t altDauerPb = 0; static uint64_t nochmal = 0;
                    if (dauer && (!altDauer || pb != altDauerPb)) { loslassen = 3; nochmal = tick + 90; }
                    else if (dauer && nochmal && tick >= nochmal) { if (!zoomt) loslassen = 3; nochmal = 0; }
                    if (!dauer) nochmal = 0;
                    altDauer = dauer; altDauerPb = pb;
                }
                altZoom = zoomt; altL2 = roh; altGehalten = zielmodus || roh;
                // D-pad up/down zoom the view in steps while the aim mode is held (the game's own control). With the
                // permanent aim mode they zoomed in whenever the D-pad was touched while switching weapons (Steam Deck
                // video 16 Nov: AK zoomed in after cycling with the D-pad). They only pass while the zoom key is held.
                // TS2_DPAD_ZOOM=1 = old behaviour.
                static const bool dpadAlt = [] { const char *e = std::getenv("TS2_DPAD_ZOOM"); return e && *e == '1'; }();
                // issue #34 (1.4.3): never in the pause menu of a level (its menus are walked with up/down)
                const bool pausiertJetzt = g_ps2xSpielPause.load(std::memory_order_relaxed) != 0;
                const uint32_t dpadMaske = (!dpadAlt && dauer && !zoomt && !pausiertJetzt) ? 0x0050u : 0u;   // PS2 pad: 0x10 up, 0x40 down
                g_ps2xPadMaske.store((loslassen > 0 ? 0x0100u : 0u) | dpadMaske, std::memory_order_relaxed);
                if (loslassen > 0) --loslassen;
            }
            // The bridge hides its own crosshair only while the zoom key is held. With the tap latch the scope stays open
            // after the key is released and the crosshair lay over the scope picture (report 17 Nov, sniper rifle only).
            ::ps2xGsBridgeOption(9, (gefangen && ego && !padL2 && !scopeOffen && !g_ts2MiniAktiv) ? 1 : 0);   // while zooming with the gamepad the game shows its own aim HUD / scope
            // Issue #54 (3 Dec, "always-on sight for classic controls"): first-person view WITHOUT the mouse layer, not in the
            // game's own aim mode (player +0x0C bit 2: then the game draws its moving crosshair), not zooming, not on a turret or
            // camera terminal. The bridge draws its crosshair there only when the player turned on "crosshair always" (default
            // off = exactly as on the PS2). Older bridges ignore message 61.
            {
                uint32_t st = 0; const uint32_t pq = pb & PS2_RAM_MASK;
                if (pq >= 0x100000u && pq < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&st, r + pq + 0x0Cu, 4);
                const bool klassisch = !gefangen && ego && !padL2 && !scopeOffen && (st & 0x2u) == 0 &&
                                       !g_ts2Geschuetz.load(std::memory_order_relaxed) && !g_ts2KameraTerminal.load(std::memory_order_relaxed);
                ::ps2xGsBridgeOption(61, (klassisch && !g_ts2MiniAktiv) ? 1 : 0);
            }
            // Use button (X) with the permanent aim mode (modern gamepad aiming, mouse aiming), 1 Dec: the game ignores X
            // while L2 (aim) is held, so the player could not mount a turret, take a control stick or press a switch; R1
            // then punched ("fists instead of firing", Siberia roof MG test mx_modern). On an X press the aim mode is let
            // go: 3 VBlanks with L2 and X up, then X is given to the game for 7 VBlanks while L2 stays up. TS2_USE_FREI=0 = old.
            {
                static const bool aus = [] { const char *e = std::getenv("TS2_USE_FREI"); return e && *e == '0'; }();
                static bool altX = false; static int phase = 0;
                const bool rohX = ((g_skriptPadDa ? g_skriptPadRoh : static_cast<uint16_t>(g_ps2xPadRoh.load(std::memory_order_relaxed))) & 0x4000u) != 0;
                if (!aus && zielmodus && rohX && !altX && phase == 0) { phase = 10; std::fprintf(stderr, "[maus] use button: aim mode let go for the press\n"); }
                if (!aus && rohX && !altX) g_ts2UseRuhe = 90;   // mounting a gun / taking a stick turns the player: let the game do it
                altX = rohX;
                if (phase > 0)
                {
                    const unsigned m = g_ps2xPadMaske.load(std::memory_order_relaxed) | 0x0100u | (phase > 7 ? 0x4000u : 0u);
                    g_ps2xPadMaske.store(m, std::memory_order_relaxed);
                    g_ps2xPadZusatz.store(phase <= 7 ? 0x4000u : 0u, std::memory_order_relaxed);
                    --phase;
                }
                else g_ps2xPadZusatz.store(zielmodus ? 0x0100u : 0u, std::memory_order_relaxed);
            }
            g_ts2EigenesZiel.store(dauer && !zoomt, std::memory_order_relaxed);
            g_ts2ZoomAktiv.store(zoomt, std::memory_order_relaxed);
            g_ts2MausZielt.store(gefangen && ego, std::memory_order_relaxed);
            g_ts2EgoAktiv.store(ego, std::memory_order_relaxed);
            // Mouse in the game's menus: outside the first-person view the bridge leaves the pointer free and turns
            // left click / right click / wheel into Cross / Triangle / D-pad (new bridges only, older ones ignore it)
            { static const bool menueMaus = [] { const char *e = std::getenv("TS2_MENUE_MAUS"); return e && *e == '1'; }(); /*RC8MM*/
              // 5 Dec: the menu state is always sent now (keyboard back key Esc/Backspace in the game's menus); the bridge still
              // turns on the mouse in menus only with PS2X_MENUE_MAUS=1, so nothing else changes.
              static int alt = -1; (void)menueMaus; const int menu = !ego ? 1 : 0; if (menu != alt || (tick & 63u) == 0u) { alt = menu; ::ps2xGsBridgeMenuMode(menu != 0); } }
            // diagnosis in play.log (every ~10 s): mouse state for crosshair / aim mode problems
            if (tick % 600u == 0u)
                std::fprintf(stderr, "[maus] gefangen=%d ego=%d dauer=%d zoom=%d (opt10=%d opt7=%d) hudAus=%d korr=%u halt=%u\n", gefangen ? 1 : 0, ego ? 1 : 0, dauer ? 1 : 0, zoomt ? 1 : 0,
                             ::ps2xGsBridgeOption(10, 0), ::ps2xGsBridgeOption(7, 0), (dauer && !zoomt) ? 1 : 0, g_ts2MausKorrektur, g_ts2NickGehalten);
            // TS2_POSLOG=1 (tests): player position every 10 ticks (walking speed in aim mode)
            static const bool poslog = std::getenv("TS2_POSLOG") != nullptr;
            if (poslog && ego && pb && tick % 10u == 0u)
                std::fprintf(stderr, "[pos] t=%llu x=%.3f z=%.3f yaw=%.1f l2=%d mask=%x zus=%x\n", (unsigned long long)tick, rf(r, pb + 0x1A0), rf(r, pb + 0x1A8), rf(r, pb + 0x148), (dauer || zoomt) ? 1 : 0, g_ps2xPadMaske.load(std::memory_order_relaxed), g_ps2xPadZusatz.load(std::memory_order_relaxed));
            // Permanent aim mode (mouse aiming) must not zoom: some weapons (Soviet S47 and others) zoom the view a little
            // as soon as the aim mode is held - with the mouse it is held all the time, so the view stayed zoomed in.
            // The view scale is the player float +0x914 (test fov856: writing 0.5 zooms the picture). Its normal value is
            // taken whenever the aim mode is not held (and at the first tick of a new player object); while the aim mode
            // is only held by the port (no zoom key) the scale is put back to that value. The zoom key zooms as before.
            // TS2_ZIEL_ZOOM=1 = old behaviour.
            {
                static const bool alt = [] { const char *e = std::getenv("TS2_ZIEL_ZOOM"); return e && *e == '1'; }();
                static float normal = 0.f; static uint32_t normalPb = 0; static bool altEgo = false;
                if (ego && pb)
                {
                    const float v = rf(r, pb + 0x914);
                    const bool plausibel = v > 0.3f && v < 3.0f;
                    if (pb != normalPb || !altEgo || !zielmodus) { if (plausibel) { normal = v; normalPb = pb; } }
                    else if (!alt && dauer && !zoomt && normal > 0.f && plausibel && v < normal - 0.001f)
                    {
                        static long lg = [] { const char *e = std::getenv("TS2_ZIEL_ZOOM_LOG"); return e ? std::atol(e) : 0L; }();
                        if (lg > 0) { --lg; std::fprintf(stderr, "[aimzoom] t=%llu view scale %.3f -> %.3f\n", (unsigned long long)tick, v, normal); }
                        wf(r, pb + 0x914, normal);
                    }
                }
                altEgo = ego && pb;
            }
            // TS2_FOV_TEST=value (tests): write the player float +0x914 (candidate: view/zoom scale, 0.93 -> 0.2 while zooming)
            if (const char *fe = std::getenv("TS2_FOV_TEST"); fe && *fe && ego && pb)
                wf(r, pb + 0x914, static_cast<float>(std::atof(fe)));
            // TS2_FOVPROBE=1 (tests): float words of the player object (+0..0x1000) in 5..170 that change (search for the
            // view angle: the sniper zoom changes it)
            // TS2_WORTPROBE=a-b (research): every word of the player object (+0..0x1000) and of the held gun object
            // (+0..0x100) that changes from one VBlank to the next between a and b (search for a weapon pickup signal)
            {
                static const std::pair<uint64_t, uint64_t> wp = [] { unsigned long long a = 0, b = 0; if (const char *e = std::getenv("TS2_WORTPROBE")) std::sscanf(e, "%llu-%llu", &a, &b); return std::make_pair((uint64_t)a, (uint64_t)b); }();
                static std::vector<uint32_t> alt; static uint32_t altG = 0;
                if (wp.second && pb && tick >= wp.first && tick <= wp.second)
                {
                    std::vector<uint32_t> neu(0x1000 / 4); for (size_t i = 0; i < neu.size(); ++i) neu[i] = ts2impact::ru(r, pb + static_cast<uint32_t>(i * 4));
                    const uint32_t g = ts2impact::ru(r, pb + 0x584) & PS2_RAM_MASK;
                    if (alt.size() == neu.size())
                    {
                        std::string z; int n = 0;
                        for (size_t i = 0; i < neu.size() && n < 40; ++i) if (neu[i] != alt[i]) { char b2[40]; std::snprintf(b2, sizeof b2, " +%03zx:%x>%x", i * 4, alt[i], neu[i]); z += b2; ++n; }
                        if (g != altG) { char b2[48]; std::snprintf(b2, sizeof b2, " GUN %x>%x", altG, g); z += b2; }
                        if (!z.empty()) std::fprintf(stderr, "[wort] t=%llu%s\n", (unsigned long long)tick, z.c_str());
                    }
                    alt = std::move(neu); altG = g;
                }
            }
            static const bool fovprobe = std::getenv("TS2_FOVPROBE") != nullptr;
            static const std::pair<float, float> fovBereich = [] { float a = 5.f, b = 170.f; if (const char *e = std::getenv("TS2_FOVPROBE")) std::sscanf(e, "%f:%f", &a, &b); return std::make_pair(a, b); }();
            if (fovprobe && ego && pb && tick % 20u == 0u)
            {
                static std::vector<float> altF; static uint32_t altFPb = 0;
                std::vector<float> neuF(0x1000 / 4);
                for (size_t i = 0; i < neuF.size(); ++i) neuF[i] = rf(r, pb + static_cast<uint32_t>(i * 4));
                if (altFPb == pb && altF.size() == neuF.size())
                {
                    std::string z;
                    for (size_t i = 0; i < neuF.size(); ++i)
                        if (neuF[i] != altF[i] && std::fabs(neuF[i]) >= fovBereich.first && std::fabs(neuF[i]) <= fovBereich.second && std::fabs(altF[i]) >= fovBereich.first && std::fabs(altF[i]) <= fovBereich.second)
                        { char b2[48]; std::snprintf(b2, sizeof b2, " +%03zx:%.2f>%.2f", i * 4, altF[i], neuF[i]); z += b2; }
                    if (!z.empty()) std::fprintf(stderr, "[fov] t=%llu%s\n", (unsigned long long)tick, z.c_str());
                }
                altF = std::move(neuF); altFPb = pb;
            }
            // TS2_WAFFENPROBE=1 (tests): words of the player object that change, small values only (weapon slot search)
            static const bool probe = std::getenv("TS2_WAFFENPROBE") != nullptr;
            if (probe && ego && pb && tick % 30u == 0u)
            {
                static std::vector<uint32_t> alt; static uint32_t altPb = 0;
                std::vector<uint32_t> neu(0x1000 / 4);
                for (size_t i = 0; i < neu.size(); ++i) neu[i] = ts2impact::ru(r, pb + static_cast<uint32_t>(i * 4));
                if (altPb == pb && alt.size() == neu.size())
                {
                    std::string z;
                    for (size_t i = 0; i < neu.size(); ++i)
                        if (neu[i] != alt[i] && neu[i] < 64u && alt[i] < 64u) { char b2[40]; std::snprintf(b2, sizeof b2, " +%03zx:%u>%u", i * 4, alt[i], neu[i]); z += b2; }
                    if (!z.empty()) std::fprintf(stderr, "[waffe] t=%llu%s\n", (unsigned long long)tick, z.c_str());
                }
                alt = std::move(neu); altPb = pb;
            }
            static bool s_aktiv = false; static float s_gier = 0.f, s_nick = 0.f;
            if (!gefangen || !ego) { s_aktiv = false; g_ts2PunchDP = g_ts2PunchDY = 0.f; g_ps2xPadRStickSetzen.store(0u, std::memory_order_relaxed); return; }
            // 1 Dec (Siberia roof MG, modern gamepad aiming): pressing X at a mounted gun turns the player towards it in small
            // steps; the "undo what the game turns by itself" rule below reverted every step, so the player never got on the
            // gun and R1 punched. For 1.5 s after a use press, and the whole time on a mounted gun with modern aiming (the
            // game turns the gun with the real right stick there), the view is left to the game.
            // (The player's own turning keeps working in that time: only the undo rule is paused - test sp_modern_35_buttonup,
            // pc745 froze the view for 1.5 s after every X.)
            if (padZiel && g_ts2Geschuetz.load(std::memory_order_relaxed))
            { s_aktiv = false; g_ps2xPadRStickSetzen.store(0u, std::memory_order_relaxed); return; }
            const bool useRuhe = g_ts2UseRuhe > 0; if (useRuhe) g_ts2UseRuhe = std::max(0, g_ts2UseRuhe - s_schritte);   // VBlanks (#32: one call per game frame)
            // Aim point fixed at the screen centre (no springing back), the mouse turns the camera. Also without aim mode:
            // otherwise the game's free-aim offset moves the real aim point away from the port's centre crosshair
            // (it looked precise, but the shots went elsewhere).
            // Auf einem Geschuetz dreht das Spiel ueber den rechten Stick, nicht ueber die Blickwinkel der Figur (Issue #8):
            // die Maus wird dort in Stick-Ausschlag umgesetzt, Blickwinkel und Zielpunkt bleiben beim Spiel.
            {
                static float stX = 0.f, stY = 0.f;
                if (g_ts2Geschuetz.load(std::memory_order_relaxed) && gefangen && !padZiel)
                {
                    const float sens = static_cast<float>(::ps2xGsBridgeOption(3, 30)) / 10.f;
                    const bool invert = ::ps2xGsBridgeOption(4, 0) != 0;
                    // per VBlank (#32: one call per game frame now): counts per VBlank as stick deflection, the decay per VBlank
                    const float nV = static_cast<float>(s_schritte), abkl = std::pow(0.55f, nV);
                    stX = std::clamp(stX * abkl + static_cast<float>(dx) / nV * sens * 1.2f, -127.f, 127.f);
                    stY = std::clamp(stY * abkl + static_cast<float>(invert ? -dy : dy) / nV * sens * 1.2f, -127.f, 127.f);
                    const unsigned rx = static_cast<unsigned>(128.f + stX) & 0xFFu, ry = static_cast<unsigned>(128.f + stY) & 0xFFu;
                    // 3 Dec (j2875, NeoTokyo camera terminal): with a captured mouse that does not move, this forced the right
                    // stick to the centre every frame, so the REAL right stick of the pad was dead on turrets / camera terminals
                    // (always with "mouse and gamepad together"). Only override while the mouse actually turns (deflection left).
                    // TS2_STICK_FREI=0 = old behaviour.
                    static const bool freiAn = [] { const char *e = std::getenv("TS2_STICK_FREI"); return !(e && *e == '0'); }();
                    if (freiAn && std::fabs(stX) < 1.f && std::fabs(stY) < 1.f) g_ps2xPadRStickSetzen.store(0u, std::memory_order_relaxed);
                    else g_ps2xPadRStickSetzen.store(0x10000u | rx | (ry << 8), std::memory_order_relaxed);
                    s_aktiv = false;
                    return;
                }
                stX = stY = 0.f; g_ps2xPadRStickSetzen.store(0u, std::memory_order_relaxed);
            }
            wf(r, pb + 0x8B8, 0.f);
            wf(r, pb + 0x8BC, 0.f);
            // The camera belongs to the mouse: small changes by the game (auto look-ahead pulls the view towards the
            // horizon while walking) are undone, large ones (recoil, script, death) are accepted.
            if (s_aktiv && !useRuhe)
            {
                // Everything the game turns by itself is undone: auto look-ahead (pull towards the horizon) and above all the
                // auto-aim while firing, which dragged the view towards enemies ("magnetic" mouse). Only big jumps
                // (respawn, scripted camera, death) are accepted. The port's own impact kick is kept.
                s_nick += g_ts2PunchDP; s_gier += g_ts2PunchDY; g_ts2PunchDP = g_ts2PunchDY = 0.f;
                const float dn = nick - s_nick;
                float dg = gier - s_gier; while (dg > 180.f) dg -= 360.f; while (dg < -180.f) dg += 360.f;
                if (std::fabs(dn) < 20.f && std::fabs(dg) < 30.f)
                {
                    if (std::fabs(dg) > 0.0005f || std::fabs(dn) > 0.0005f) ++g_ts2MausKorrektur;   // the game moved the view between two of our calls (#32 diagnosis)
                    nick = std::clamp(s_nick, -grenze, grenze); gier = s_gier; while (gier < 0.f) gier += 360.f; while (gier >= 360.f) gier -= 360.f;
                }
            }
            s_aktiv = true;
            if (dx != 0 || dy != 0)
            {
                // Sensitivity in tenths (menu: 0.1-10.0, default 3.0) -> degrees per mouse count as in PC shooters;
                // while zooming (right mouse button) additionally the zoom sensitivity in %
                const float sens = static_cast<float>(::ps2xGsBridgeOption(3, 30)) / 10.f;
                const bool invert = ::ps2xGsBridgeOption(4, 0) != 0;
                float zoom = ::ps2xGsBridgeOption(7, 0) ? static_cast<float>(::ps2xGsBridgeOption(6, 50)) / 100.f : 1.f;
                // Zoom scaled sensitivity (GitHub issue #13): while the view is zoomed in (aim mode, scope, sniper zoom
                // steps) the turn per mouse count follows the real field of view, tan(fov/2) / tan(base/2), so the
                // picture moves the same distance per count at every zoom level. Camera = *(0x59DB7C), +0x324 current
                // field of view in degrees. The zoom sensitivity from the menu (default 50 %) stays a factor on top.
                {
                    uint32_t cam = kamera(r) & PS2_RAM_MASK;
                    if (cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u))
                    {
                        float fov = 0.f; std::memcpy(&fov, r + cam + 0x324, 4);
                        const float basis = 60.f;
                        if (fov > 1.f && fov < basis - 0.5f)
                            zoom = std::tan(fov * 0.008726646f) / std::tan(basis * 0.008726646f) * (static_cast<float>(::ps2xGsBridgeOption(6, 50)) / 50.f);
                    }
                }
                const float k = 0.022f * sens * zoom;
                gier -= static_cast<float>(dx) * k;
                nick += static_cast<float>(invert ? dy : -dy) * k;
                while (gier < 0.f) gier += 360.f;
                while (gier >= 360.f) gier -= 360.f;
                nick = std::clamp(nick, -grenze, grenze);
            }
            if (padX != 0.f || padY != 0.f)
            {
                // full deflection: 200 degrees/s sideways, 130 up/down (TS2_PAD_SENS in percent); slower while zooming
                static const float envSens = [] { const char *e = std::getenv("TS2_PAD_SENS"); return e ? static_cast<float>(std::atof(e)) : 100.f; }();
                const float padSens = std::clamp(static_cast<float>(::ps2xGsBridgeOption(33, static_cast<int>(envSens))), 20.f, 400.f) / 100.f;
                // zoomed (aim mode, scopes): turn speed follows the real field of view like the mouse (issue #13: the
                // sniper scope was far too twitchy with a controller); otherwise the old aim-mode factor
                float zf = padL2 ? static_cast<float>(::ps2xGsBridgeOption(6, 50)) / 100.f : 1.f;
                {
                    uint32_t cam = kamera(r) & PS2_RAM_MASK;
                    float fov = 0.f; if (cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&fov, r + cam + 0x324, 4);
                    // Every zoomed view, not only while L2 is held: a scope that stays zoomed by itself (sniper zoom
                    // steps, scope latch) kept the full turn speed and was far too twitchy on a controller (issue #13
                    // remainder, #30). Same rule as the mouse above.
                    if (fov > 1.f && fov < 59.5f) zf = std::tan(fov * 0.008726646f) / std::tan(60.f * 0.008726646f) * (static_cast<float>(::ps2xGsBridgeOption(6, 50)) / 50.f);
                    static const bool zlog = std::getenv("TS2_PADZOOM_LOG") != nullptr;
                    if (zlog && (tick % 30u) == 0u) std::fprintf(stderr, "[padzoom] t=%llu fov %.1f L2 %d zf %.3f\n", (unsigned long long)tick, fov, padL2 ? 1 : 0, zf);
                }
                const bool invert = ::ps2xGsBridgeOption(4, 0) != 0;
                gier -= padX * (200.f / 60.f) * padSens * zf * static_cast<float>(s_schritte);   // per VBlank since the last call (#32)
                nick += (invert ? padY : -padY) * (130.f / 60.f) * padSens * zf * static_cast<float>(s_schritte);
                while (gier < 0.f) gier += 360.f;
                while (gier >= 360.f) gier -= 360.f;
                nick = std::clamp(nick, -grenze, grenze);
            }
            wf(r, pb + 0x148, gier);
            wf(r, pb + 0x14C, nick);
            g_ts2NickHalten = !useRuhe; g_ts2NickSoll = nick; g_ts2NickTick = tick;   // #53
            {   // TS2_MAUS_TAKTLOG=1 (#32): every call: tick, VBlanks since the last call, yaw, corrections so far
                static const bool tl = std::getenv("TS2_MAUS_TAKTLOG") != nullptr;
                if (tl) { float d = gier - s_gier; while (d > 180.f) d -= 360.f; while (d < -180.f) d += 360.f;
                    std::fprintf(stderr, "[mtakt] t=%llu n=%d gier=%.3f d=%.3f korr=%u\n", (unsigned long long)tick, s_schritte, gier, d, g_ts2MausKorrektur); }
            }
            s_gier = gier; s_nick = nick;
        }

        // ---- Free camera (dev mode, bridge option 8 / F7 / TS2_FREECAM=1) ----
        // Player position in the player object: +0x1A0/+0x1A4/+0x1A8 (x, eye height ~1.62, z), ground copy +0x194..+0x19C,
        // template +0xF0..+0xF8, walking speed +0x1B4/+0x1B8. Forward = (sin(yaw), 0, cos(yaw)) (RAM diff ts2_344/346).
        // The position is set anew every frame; game input is frozen (pad override) so that the character
        // neither walks nor shoots. The view direction still comes from the mouse (above).
        void flug(uint8_t *r, uint64_t tick)
        {
            static const bool envAn = [] { const char *e = std::getenv("TS2_FREECAM"); return e && *e == '1'; }();
            static const uint64_t ab = [] { const char *e = std::getenv("TS2_FREECAM_AB"); return e && *e ? std::strtoull(e, nullptr, 10) : 0ull; }();
            const bool an = (envAn && tick >= ab) || ::ps2xGsBridgeOption(8, 0) != 0;
            static bool war = false;
            static float px = 0.f, py = 0.f, pz = 0.f;
            uint32_t pb = 0; std::memcpy(&pb, r + kSpielerZeiger, 4);
            // Only inside a level (pitch limit set, view angles valid) - the player object also exists in the title/menu
            const float grenze = rf(r, kNickGrenze);
            const bool ego = pb >= 0x100000u && pb < (PS2_RAM_SIZE - 0x10000u) && rf(r, pb + 0x148) >= 0.f && rf(r, pb + 0x148) < 360.f && grenze > 1.f && grenze <= 90.f;
            if (!an || !ego)
            {
                if (war) { ps2_stubs::clearPadOverrideState(); war = false; std::fprintf(stderr, "[TS2] free camera off\n"); }
                return;
            }
            if (!war)
            {
                px = rf(r, pb + 0x1A0); py = rf(r, pb + 0x1A4); pz = rf(r, pb + 0x1A8);
                std::fprintf(stderr, "[TS2] free camera on at (%.1f %.1f %.1f)\n", px, py, pz);
                war = true;
            }
            // Input: left stick / WASD (forward/sideways), Cross (Space/E) up, L1 (Ctrl/C) down, L2 (Shift) fast
            uint16_t pt = 0; uint8_t ax[4] = {0x80, 0x80, 0x80, 0x80};
            if (g_skriptPadDa) { pt = g_skriptPad; std::memcpy(ax, g_skriptAx, 4); }
            else ::ps2xGsBridgePad(pt, ax);
            float vor = -(static_cast<float>(ax[1]) - 128.f) / 128.f, seit = (static_cast<float>(ax[0]) - 128.f) / 128.f;
            if (std::fabs(vor) < 0.15f) vor = 0.f;
            if (std::fabs(seit) < 0.15f) seit = 0.f;
            float hoch = ((pt & 0x4000u) ? 1.f : 0.f) - ((pt & 0x0400u) ? 1.f : 0.f);
            static const float tempoBasis = [] { const char *e = std::getenv("TS2_FREECAM_TEMPO"); return e && *e ? static_cast<float>(std::atof(e)) : 0.12f; }();
            const float tempo = tempoBasis * ((pt & 0x0100u) ? 4.f : 1.f);
            const float gier = rf(r, pb + 0x148) * 3.14159265f / 180.f, nick = rf(r, pb + 0x14C) * 3.14159265f / 180.f;
            // View direction (with pitch), sideways at a right angle in the plane
            const float fx = std::sin(gier) * std::cos(nick), fy = std::sin(nick), fz = std::cos(gier) * std::cos(nick);
            const float sx = std::cos(gier), sz = -std::sin(gier);
            px += (fx * vor + sx * seit) * tempo;
            py += (fy * vor + hoch) * tempo;
            pz += (fz * vor + sz * seit) * tempo;
            wf(r, pb + 0x1A0, px); wf(r, pb + 0x1A4, py); wf(r, pb + 0x1A8, pz);
            wf(r, pb + 0x194, px); wf(r, pb + 0x198, py - 1.62f); wf(r, pb + 0x19C, pz);
            wf(r, pb + 0x0F0, px); wf(r, pb + 0x0F4, py - 1.62f); wf(r, pb + 0x0F8, pz);
            wf(r, pb + 0x1B4, 0.f); wf(r, pb + 0x1B8, 0.f);
            // Camera copies at fixed addresses (RAM search ts2_350): eye point (y = ground + 1.62) and ground point; without them
            // the height stays glued to the ground because the game recomputes the eye point from ground contact every frame
            static const bool kopien = [] { const char *e = std::getenv("TS2_FREECAM_KOPIEN"); return !(e && *e == '0'); }();
            if (kopien)
            {
                for (uint32_t a : {0x784708u, 0x784750u, 0x7E82B0u, 0x7E837Cu})
                { wf(r, a, px); wf(r, a + 4, py); wf(r, a + 8, pz); }
                for (uint32_t a : {0x7849A8u, 0x7849F0u, 0x7B2368u, 0x7B23B0u})
                { wf(r, a, px); wf(r, a + 4, py - 1.62f); wf(r, a + 8, pz); }
            }
            // Freeze game input (no walking, no firing); the mouse view keeps running through tick()
            ps2_stubs::setPadOverrideState(0xFFFFu, 0x80, 0x80, 0x80, 0x80);
            (void)tick;
        }
    }

    void ts2WidescreenTick(uint8_t *rdram)
    {
        static const bool an = [] { const char *e = std::getenv("TS2_WIDESCREEN"); return e && *e == '1'; }();
        if (!rdram) return;
        // TS2_POKE="address=value[/16],..." (hex, for test runs only): set memory words every frame, e.g. the
        // unlocks from the CodeBreaker codes (decrypted): 5cc268/5cc26c/5cc270 story Easy/Normal/Hard,
        // 5cc280/16 challenges, 59d6fc "unlock everything".
        {
            struct Poke { uint32_t ad, val; bool half; };
            static const std::vector<Poke> pokes = [] {
                std::vector<Poke> v; const char *e = std::getenv("TS2_POKE");
                for (const char *p = e; p && *p;)
                {
                    char *end = nullptr; Poke k{static_cast<uint32_t>(std::strtoul(p, &end, 16)), 0u, false};
                    if (end && *end == '=') k.val = static_cast<uint32_t>(std::strtoul(end + 1, &end, 16));
                    if (end && *end == '/') { k.half = std::strtoul(end + 1, &end, 10) == 16; }
                    if (k.ad && k.ad + 4 <= PS2_RAM_SIZE) v.push_back(k);
                    p = (end && *end == ',') ? end + 1 : nullptr;
                }
                return v; }();
            for (const auto &k : pokes) { if (k.half) { const uint16_t h = static_cast<uint16_t>(k.val); std::memcpy(rdram + k.ad, &h, 2); } else std::memcpy(rdram + k.ad, &k.val, 4); }
        }
        {   // TS2_HW_K=factor (research #28): scale the screen info half width (vp+0x10) for the whole frame, to see which
            // world effects (virus flame particles) are placed with it
            static const float hwK = [] { const char *e = std::getenv("TS2_HW_K"); return e && *e ? static_cast<float>(std::atof(e)) : 0.f; }();
            static int32_t hwOrig = 0;
            if (hwK > 0.f)
            {
                uint32_t vp = 0; std::memcpy(&vp, rdram + (kTs2PalBuild ? 0x0059E1F8u : 0x0059D378u), 4); vp &= PS2_RAM_MASK;
                if (vp >= 0x100000u && vp <= PS2_RAM_SIZE - 0x40u)
                {
                    int32_t hw = 0; std::memcpy(&hw, rdram + vp + 0x10, 4);
                    if (hwOrig == 0 && hw > 0 && hw < 4096) hwOrig = hw;
                    if (hwOrig > 0) { const int32_t n = static_cast<int32_t>(hwOrig * hwK + 0.5f); std::memcpy(rdram + vp + 0x10, &n, 4); }
                }
            }
        }
        // Sync to the display (bouncing/jitter while turning, RecompLauncher and Reddit reports): with V-Sync on the bridge
        // reports the refresh rate of the window's display (option 60, mHz). Within 1 Hz of the game's rate (60, PAL tests
        // PS2X_VBLANK_HZ) the VBlank runs at the display's rate, as PCSX2's "Sync to host refresh rate" does, so no frame is
        // dropped or shown twice every few seconds. Far from it (120/144 Hz, V-Sync off) the VBlank stays at the game's rate.
        // TS2_HOSTSYNC=0 = off, TS2_HOSTSYNC_LOG=1 logs each change. Not with PS2X_VBLANK_AUTO (the game sets the rate itself).
        {
            static const bool an = [] { const char *e = std::getenv("TS2_HOSTSYNC"); const char *a = std::getenv("PS2X_VBLANK_AUTO");
                                        return !(e && *e == '0') && !(a && *a == '1'); }();
            static const double basis = [] { const char *e = std::getenv("PS2X_VBLANK_HZ"); const double h = (e && *e) ? std::atof(e) : 0.0; return (h >= 20.0 && h <= 240.0) ? h : 60.0; }();
            static uint32_t zaehler = 0, gesetzt = 0;
            if (an && (zaehler++ % 60u) == 0u)
            {
                const int mhz = ::ps2xGsBridgeOption(60, 0);
                const double hz = mhz / 1000.0;
                uint32_t soll = 0;
                if (mhz > 0 && std::fabs(hz - basis) <= 1.0) soll = static_cast<uint32_t>(1000000.0 / hz + 0.5);
                if (soll != gesetzt)
                {
                    g_ps2xVblankUs.store(soll, std::memory_order_relaxed); gesetzt = soll;
                    static const bool lg = std::getenv("TS2_HOSTSYNC_LOG") != nullptr;
                    if (lg) std::fprintf(stderr, "[hostsync] display %.3f Hz -> VBlank %u us\n", hz, soll);
                }
            }
        }
        // Field of view (settings menu slider, bridge option 38; TS2_FOV=<deg> for tests): camera *(0x59DB7C) +0x324
        // holds the current field of view in degrees, 60 when not zoomed. While it sits at the normal 60 (or at the
        // value written last frame) it is set to the chosen one; zoom steps (aim mode, scopes: below 60) stay untouched.
        // TS2_FOVLOG=1 logs the value the game left there whenever it changes.
        {
            static const int envFov = [] { const char *e = std::getenv("TS2_FOV"); return e && *e ? std::clamp(std::atoi(e), 60, 110) : 60; }();
            static uint32_t zf = 0; static int wunsch = 60; static float geschrieben = 0.f;
            // 1.3.3 held the menu slider back (lamp stars vanished at higher values). 2 Dec: flareGfx 0x30A0D0 is scaled to
            // the camera field of view (0x30A570 hook, TS2_FOV_FLARE), so the slider (bridge option 38) is back.
            // 3 Dec (user test: world parts shifting against each other at FOV 110): slider held back, 60 for everyone.
            // TS2_FOV=<deg> keeps working for the FOV research runs; TS2_FOV_MENU=1 reads the menu value again.
            static const bool menuFov = [] { const char *e = std::getenv("TS2_FOV_MENU"); return e && *e == '1'; }();
            if ((zf++ & 31u) == 0) wunsch = menuFov ? std::clamp(::ps2xGsBridgeOption(38, envFov), 60, 110) : envFov;
            if (ts2netplay::aktiv()) wunsch = 60;   // lockstep co-op: the camera words are game memory, every PC keeps the same 60
            g_ts2FovWunsch.store(wunsch, std::memory_order_relaxed);
            uint32_t cam = 0; std::memcpy(&cam, rdram + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK;
            if (cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u))
            {
                float f = 0.f; std::memcpy(&f, rdram + cam + 0x324, 4);
                static const bool flog = std::getenv("TS2_FOVLOG") != nullptr; static float altF = -1.f;
                if (flog && std::fabs(f - altF) > 0.01f) { altF = f; std::fprintf(stderr, "[fov] game %.2f wanted %d\n", f, wunsch); }
                // +0x324 alone is pulled back towards the target 2 degrees per frame (measured): the five words
                // +0x324..+0x334 all hold 60 when not zoomed, so all five are set together.
                auto alleBei = [&](float w) { for (uint32_t o = 0x324; o <= 0x334; o += 4) { float v = 0.f; std::memcpy(&v, rdram + cam + o, 4); if (std::fabs(v - w) > 0.01f) return false; } return true; };
                auto setzeAlle = [&](float w) { for (uint32_t o = 0x324; o <= 0x334; o += 4) std::memcpy(rdram + cam + o, &w, 4); };
                // Aim mode (L2 on the pad, zoom key on the mouse) sets the target back to the game's 60: no rewrite then,
                // otherwise the view swung between both values (measured, pc304).
                const uint16_t roh = g_skriptPadDa ? g_skriptPadRoh : static_cast<uint16_t>(g_ps2xPadRoh.load(std::memory_order_relaxed));
                // Player object *(0x59DC0C) +0x0C: 8 normally, 0xA in aim mode (measured with the uplink and with pistols, 17 Nov)
                uint32_t pl = 0, plStatus = 0; std::memcpy(&pl, rdram + 0x0059DC0Cu, 4); pl &= PS2_RAM_MASK;
                if (pl >= 0x100000u && pl < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&plStatus, rdram + pl + 0x0C, 4);
                // Mouse aiming holds the aim mode permanently (exact shots): that is not zooming. Only a real zoom (zoom key,
                // L2 pressed by the player) counts, otherwise the slider never applied with the mouse.
                const bool eigen = g_ts2EigenesZiel.load(std::memory_order_relaxed);
                // With the mouse layer in first person the aim state of the player object says nothing (held by the port, and
                // still set for a moment while the port pauses it at a weapon change: the view dipped to 60 and jumped back,
                // test b1). There only the port's own zoom state counts.
                const bool mausSchicht = g_ts2MausZielt.load(std::memory_order_relaxed);
                const bool zielt = ((plStatus & 0x2u) != 0 && !mausSchicht) || g_ts2ZoomAktiv.load(std::memory_order_relaxed) || (roh & 0x0100u) != 0 ||
                                   ::ps2xGsBridgeOption(7, 0) != 0 || ::ps2xGsBridgeOption(10, 0) != 0;
                const bool normal = !zielt && (alleBei(60.f) || (geschrieben > 0.f && alleBei(geschrieben)));
                if (wunsch != 60 && (eigen || mausSchicht) && !zielt) { const float n = static_cast<float>(wunsch); setzeAlle(n); geschrieben = n; }
                else if (wunsch != 60 && normal) { const float n = static_cast<float>(wunsch); setzeAlle(n); geschrieben = n; }
                else if (wunsch == 60 && geschrieben > 0.f && alleBei(geschrieben)) { setzeAlle(60.f); geschrieben = 0.f; }
                else if (!normal) geschrieben = 0.f;
            }
        }
        // "Unlock everything" (settings menu, Save data tab; TS2_UNLOCK_ALL=1 for test runs): the game's own switch at
        // 0x59d6fc opens all levels, characters and cheats while it is set. It is not part of the profile, so the
        // player's own progress stays as it is; switching the option off restores the normal state.
        {
            static const int envAn = [] { const char *e = std::getenv("TS2_UNLOCK_ALL"); return (e && *e == '1') ? 1 : 0; }();
            static bool gesetzt = false; static uint32_t zaehler = 0; static int frei = 0;
            // Online+ edition: everything is always unlocked (characters, maps, weapons, modes), so every player in an
            // online lobby has the same choices no matter how far they got in their own save
            static const bool onlinePlus = [] { const char *e = std::getenv("PS2XGS_EDITION"); return e && std::string(e) == "onlineplus"; }();
            if ((zaehler++ & 31u) == 0) frei = onlinePlus ? 1 : ::ps2xGsBridgeOption(31, envAn);
            if (frei) { if (!gesetzt) { uint32_t w; std::memcpy(&w, rdram + 0x0059d6fcu, 4); std::fprintf(stderr, "[TS2] unlock everything: on (switch was %08x)\n", w); } rdram[0x0059d6fcu] = 1; gesetzt = true; }
            else if (gesetzt) { rdram[0x0059d6fcu] = 0; gesetzt = false; }
        }
        // Ultrawide (bridge aspect option "any window shape"): the projection follows the window, A = width/height.
        // Divisor = 4/A (3.0 at 4:3, 2.25 at 16:9) and the aspect constants = A * 7/8 (1.1667 at 4:3, 1.5556 at 16:9).
        // Any window from 4:3 to 32:9 (16:10 included); outside that range 16:9 stays. Read every frame: resizing the window takes effect at once.
        float breit = 0.f;
        if (an) { const int m = ::ps2xGsBridgeAspectMilli(); if (m > 1250 && m < 6000) breit = static_cast<float>(m) / 1000.f; }
        // Menus on ultrawide: the frontend (backdrop, banner, boxes) is laid out for 16:9 at most and was stretched across a
        // 21:9 window. While a frontend screen is up (pointer at gp-0x2A68) the bridge shows the picture at 16:9 with bars and
        // the projection follows; in a level the window is filled as before.
        {
            uint32_t scr = 0; std::memcpy(&scr, rdram + ts2G(0x2A68u), 4);   // gp-0x2A68 (USA 0x59D788; PAL through ts2G, the raw address held a float there: ultrawide stayed 16:9 in PAL, matrix j2746)
            // Lockstep co-op: every PC must compute the same game, and the projection value below is part of the game's
            // memory. With different window shapes (21:9 host, 16:9 guest) the state check reported a desync from the
            // title screen on (run j1896). So in online co-op everybody plays at 16:9, ultrawide windows get side bars.
            const bool fe = ts2netplay::aktiv() || (scr != 0u && (scr & PS2_RAM_MASK) < (PS2_RAM_SIZE - 0x1000u));
            static int altFe = -1; static uint32_t feZ = 0;
            if (static_cast<int>(fe) != altFe || (++feZ & 63u) == 0u)
            {
                if (static_cast<int>(fe) != altFe) std::fprintf(stderr, "[TS2] frontend screen %s (%08x)\n", fe ? "on" : "off", scr);
                altFe = fe ? 1 : 0; ::ps2xGsBridgeText(7, fe ? "1" : "0");
            }
            // MapMaker key help (bridge overlay, option mapmaker_tastenhilfe): the game setup's level 102 is the MapMaker
            // (frontend and editor, j2750 log); the bridge shows the keys bound to the PS2 buttons while keyboard/mouse is used
            {
                uint32_t lv = 0; std::memcpy(&lv, rdram + ts2A(0x004A9030u) + 0x48u, 4);
                static int altMm = -1; const int mm = lv == 102u ? 1 : 0;
                if (mm != altMm || (feZ & 63u) == 0u) { if (mm != altMm) std::fprintf(stderr, "[TS2] MapMaker %s\n", mm ? "on" : "off"); altMm = mm; ::ps2xGsBridgeText(8, mm ? "1" : "0"); }
            }
            if (fe && breit > 16.f / 9.f + 0.05f) breit = 16.f / 9.f;
            if (an && ts2netplay::aktiv()) breit = 16.f / 9.f;   // exactly the same value on every PC (the window ratio in 1/1000 differs slightly even between two 16:9 windows)
        }
        g_ps2xHudFaktor.store(breit > 0.f ? (4.f / 3.f) / breit : 0.75f, std::memory_order_relaxed);
        { static float altBreit = -1.f; if (std::fabs(breit - altBreit) > 0.01f) { altBreit = breit; std::fprintf(stderr, "[TS2] projection aspect %.3f (0 = 16:9 or 4:3 patch)\n", breit); } }
        // Divisor of the hard-coded 4:3 projections (instruction patch in tools/ts2_rec_elf.py): 3.0 = original, 2.25 = 16:9
        if (breit > 0.f) { const float d = 4.f / breit; std::memcpy(rdram + 0x0059e9f0u, &d, 4); }
        else { const uint32_t v = an ? 0x40100000u : 0x40400000u; std::memcpy(rdram + 0x0059e9f0u, &v, 4); }
        // Letterbox in cutscenes (instruction patch, values as in the original or the PCSX2 patch "No Cutscene Letterbox").
        // TS2_LETTERBOX=1 bars as in the original, 0 no bars; default: no bars at 16:9, original at 4:3.
        {
            static const bool balken = [] { const char *e = std::getenv("TS2_LETTERBOX"); const char *w = std::getenv("TS2_WIDESCREEN");
                                            if (e && *e) return *e == '1'; return !(w && *w == '1'); }();
            static const uint16_t orig[7] = {0x40, 0x180, 0x200, 0x40, 0x180, 0x200, 0x1C0};
            static const uint16_t ohne[7] = {0x00, 0x1C0, 0x000, 0x00, 0x000, 0x000, 0x000};
            std::memcpy(rdram + 0x0059e9d0u, balken ? orig : ohne, sizeof(orig));
        }
        // Restored content (user request 18 Nov: "ALLES"), the data changes of the fan mod Vanilla+ (PS2 USA version, by
        // YossarianAssyrian; credited in the release notes). Its ISO patch was only used as a map: compared byte by byte
        // with the user's own disc, every change it makes to SLUS_203.14 lies in the data segment (character unlock table at
        // 0x553404.., weapon table entries for the Desert Eagle / Mox weapon at 0x4C9D68.., Thief teams, arcade levels
        // Dam / Wild West). Applied once at the first VBlank, after the ELF data is in memory; each entry is only written when
        // the original bytes are there, so other discs (PAL) are never touched. TS2_RESTORED=0 = off.
        {
            struct VPlus { uint32_t ad; const char *alt, *neu; };
            static const VPlus kVPlus[] = {
            {0x004a8888U, "00", "02"},
            {0x004a8e4cU, "00", "01"},
            {0x004a8e7cU, "00", "01"},
            {0x004a8eacU, "01", "00"},
            {0x004a8eb0U, "00", "02"},
            {0x004a8eb4U, "00", "09"},
            {0x004c9220U, "11", "01"},
            {0x004c9d68U, "01", "07"},
            {0x004c9d6cU, "00", "07"},
            {0x004c9d80U, "28", "00"},
            {0x004c9daeU, "70", "20"},
            {0x004c9db6U, "7042", "f041"},
            {0x004c9dc8U, "28", "16"},
            {0x004c9dccU, "28", "2a"},
            {0x004c9dd4U, "3333b33ecdcc4c3d", "800000401000003b"},
            {0x004c9df0U, "8b", "96"},
            {0x004c9df4U, "8b", "96"},
            {0x004c9e20U, "ffffffff", "02000000"},
            {0x004c9e78U, "08", "16"},
            {0x004c9e7cU, "0c", "2a"},
            {0x004c9e80U, "cdcc4c", "9a9919"},
            {0x004c9e84U, "00", "80"},
            {0x004c9e86U, "803f0ad7233c", "00401000003b"},
            {0x004c9ea0U, "8b", "96"},
            {0x004c9ea4U, "8b", "96"},
            {0x004c9ed0U, "ffffffff", "02000000"},
            {0x004ca014U, "00", "01"},
            {0x004ca038U, "00", "01"},
            {0x004ca470U, "04", "01"},
            {0x004ca474U, "01", "00"},
            {0x004ca494U, "00", "01"},
            {0x004ca4b8U, "00", "01"},
            {0x004ca500U, "00", "01"},
            {0x004ca524U, "00", "01"},
            {0x004ca53cU, "01", "24"},
            {0x004ca548U, "00", "01"},
            {0x004ca560U, "01", "1d"},
            {0x004ca56cU, "00", "01"},
            {0x004cb078U, "4006", "9005"},
            {0x004cb0c0U, "ba08", "5300"},
            {0x004cb108U, "ba08", "9d05"},
            {0x00553404U, "02", "01"},
            {0x00553424U, "02", "01"},
            {0x00553444U, "02", "01"},
            {0x00553464U, "02", "01"},
            {0x00553484U, "02", "01"},
            {0x005534a4U, "02", "01"},
            {0x005534c4U, "02", "01"},
            {0x005534e4U, "02", "01"},
            {0x00553504U, "02", "01"},
            {0x00553524U, "02", "01"},
            {0x00553544U, "04", "01"},
            {0x00553564U, "04", "01"},
            {0x00553584U, "04", "01"},
            {0x005535a4U, "04", "01"},
            {0x005535c4U, "04", "01"},
            {0x005535e4U, "04", "01"},
            {0x00553604U, "04", "01"},
            {0x00553624U, "04", "01"},
            {0x00553644U, "04", "01"},
            {0x00553664U, "04", "01"},
            {0x00553684U, "04", "01"},
            {0x005536a4U, "04", "01"},
            {0x005536c4U, "04", "01"},
            {0x005536e4U, "04", "01"},
            {0x00553704U, "04", "01"},
            {0x00553724U, "04", "01"},
            {0x00553744U, "04", "01"},
            {0x00553764U, "04", "01"},
            {0x00553784U, "04", "01"},
            {0x005537a4U, "04", "01"},
            {0x005537c4U, "04", "01"},
            {0x005537e4U, "04", "01"},
            {0x00553804U, "04", "01"},
            {0x00553824U, "04", "01"},
            {0x00553844U, "04", "01"},
            {0x00553864U, "04", "01"},
            {0x00553884U, "04", "01"},
            {0x005538a4U, "04", "01"},
            {0x005538c4U, "04", "01"},
            {0x005538e4U, "04", "01"},
            {0x00553904U, "04", "01"},
            {0x00553924U, "04", "01"},
            {0x00553944U, "04", "01"},
            {0x00553964U, "04", "01"},
            {0x00553984U, "04", "01"},
            {0x005539a4U, "04", "01"},
            {0x005539c4U, "04", "01"},
            {0x005539e4U, "04", "01"},
            {0x00553a04U, "04", "01"},
            {0x00553a24U, "04", "01"},
            {0x00553a44U, "04", "01"},
            {0x00553a64U, "04", "01"},
            {0x00553a84U, "04", "01"},
            {0x00553aa4U, "04", "01"},
            {0x00553ac4U, "04", "01"},
            {0x00553ae4U, "04", "01"},
            {0x00553b04U, "04", "01"},
            {0x00553b24U, "04", "01"},
            {0x00553b44U, "04", "01"},
            {0x00553b64U, "04", "01"},
            {0x00553b84U, "04", "01"},
            {0x00553ba4U, "04", "01"},
            {0x00553bc4U, "04", "01"},
            {0x00553be4U, "04", "01"},
            {0x00553c04U, "04", "01"},
            {0x00553c24U, "04", "01"},
            {0x00553c44U, "04", "01"},
            {0x00553c64U, "04", "01"},
            {0x00553c84U, "04", "01"},
            {0x00553ca4U, "04", "01"},
            {0x00553cc4U, "04", "01"},
            {0x00553ce4U, "04", "01"},
            {0x00553d04U, "04", "01"},
            {0x00553d24U, "04", "01"},
            {0x00553d44U, "04", "01"},
            {0x00553d64U, "04", "01"},
            {0x00553d84U, "04", "01"},
            {0x00553da4U, "04", "01"},
            {0x00553dc4U, "04", "01"},
            {0x00553de4U, "04", "01"},
            {0x00553e24U, "04", "01"},
            {0x00553e64U, "04", "01"},
            {0x00553e84U, "04", "01"},
            {0x00553ea4U, "04", "01"},
            {0x00553f04U, "04", "01"},
            {0x00553f24U, "04", "01"},
            {0x00553f64U, "04", "01"},
            {0x00553f84U, "04", "01"},
            {0x00553fc4U, "04", "01"},
            {0x00554004U, "04", "01"},
            {0x00554024U, "04", "01"},
            {0x00554064U, "04", "01"},
            {0x005540a4U, "04", "01"},
            {0x005540c4U, "04", "01"},
            {0x00554104U, "04", "01"},
            {0x00554124U, "00", "01"}
            };
            // PAL (SLES-508.77): the same changes found by byte context in the PAL ELF (tables 0x880/0x9B0 higher; four
            // weapon table bytes differ on PAL and are written from their PAL values).
            static const VPlus kVPlusPal[] = {
                {0x004a9108U, "00", "02"},
                {0x004a96ccU, "00", "01"},
                {0x004a96fcU, "00", "01"},
                {0x004a972cU, "01", "00"},
                {0x004a9730U, "00", "02"},
                {0x004a9734U, "00", "09"},
                {0x004c9bd0U, "11", "01"},
                {0x004ca718U, "01", "07"},
                {0x004ca71cU, "00", "07"},
                {0x004ca730U, "28", "00"},
                {0x004ca75eU, "70", "20"},
                {0x004ca766U, "7042", "f041"},
                {0x004ca778U, "28", "16"},
                {0x004ca77cU, "28", "2a"},
                {0x004ca784U, "3333b33ecdcc4c3d", "800000401000003b"},
                {0x004ca7a0U, "8b", "96"},
                {0x004ca7a4U, "8b", "96"},
                {0x004ca7d0U, "ffffffff", "02000000"},
                {0x004ca828U, "08", "16"},
                {0x004ca82cU, "0c", "2a"},
                {0x004ca830U, "cdcc4c", "9a9919"},
                {0x004ca834U, "00", "80"},
                {0x004ca836U, "803f0ad7233c", "00401000003b"},
                {0x004ca850U, "8b", "96"},
                {0x004ca854U, "8b", "96"},
                {0x004ca880U, "ffffffff", "02000000"},
                {0x004ca9c4U, "00", "01"},
                {0x004ca9e8U, "00", "01"},
                {0x004cae20U, "04", "01"},
                {0x004cae24U, "01", "00"},
                {0x004cae44U, "00", "01"},
                {0x004cae68U, "00", "01"},
                {0x004caeb0U, "00", "01"},
                {0x004caed4U, "00", "01"},
                {0x004caeecU, "01", "24"},
                {0x004caef8U, "00", "01"},
                {0x004caf10U, "01", "1d"},
                {0x004caf1cU, "00", "01"},
                {0x004cba28U, "4006", "9005"},
                {0x004cba70U, "ba08", "5300"},
                {0x004cbab8U, "ba08", "9d05"},
                {0x00553db4U, "02", "01"},
                {0x00553dd4U, "02", "01"},
                {0x00553df4U, "02", "01"},
                {0x00553e14U, "02", "01"},
                {0x00553e34U, "02", "01"},
                {0x00553e54U, "02", "01"},
                {0x00553e74U, "02", "01"},
                {0x00553e94U, "02", "01"},
                {0x00553eb4U, "02", "01"},
                {0x00553ed4U, "02", "01"},
                {0x00553ef4U, "04", "01"},
                {0x00553f14U, "04", "01"},
                {0x00553f34U, "04", "01"},
                {0x00553f54U, "04", "01"},
                {0x00553f74U, "04", "01"},
                {0x00553f94U, "04", "01"},
                {0x00553fb4U, "04", "01"},
                {0x00553fd4U, "04", "01"},
                {0x00553ff4U, "04", "01"},
                {0x00554014U, "04", "01"},
                {0x00554034U, "04", "01"},
                {0x00554054U, "04", "01"},
                {0x00554074U, "04", "01"},
                {0x00554094U, "04", "01"},
                {0x005540b4U, "04", "01"},
                {0x005540d4U, "04", "01"},
                {0x005540f4U, "04", "01"},
                {0x00554114U, "04", "01"},
                {0x00554134U, "04", "01"},
                {0x00554154U, "04", "01"},
                {0x00554174U, "04", "01"},
                {0x00554194U, "04", "01"},
                {0x005541b4U, "04", "01"},
                {0x005541d4U, "04", "01"},
                {0x005541f4U, "04", "01"},
                {0x00554214U, "04", "01"},
                {0x00554234U, "04", "01"},
                {0x00554254U, "04", "01"},
                {0x00554274U, "04", "01"},
                {0x00554294U, "04", "01"},
                {0x005542b4U, "04", "01"},
                {0x005542d4U, "04", "01"},
                {0x005542f4U, "04", "01"},
                {0x00554314U, "04", "01"},
                {0x00554334U, "04", "01"},
                {0x00554354U, "04", "01"},
                {0x00554374U, "04", "01"},
                {0x00554394U, "04", "01"},
                {0x005543b4U, "04", "01"},
                {0x005543d4U, "04", "01"},
                {0x005543f4U, "04", "01"},
                {0x00554414U, "04", "01"},
                {0x00554434U, "04", "01"},
                {0x00554454U, "04", "01"},
                {0x00554474U, "04", "01"},
                {0x00554494U, "04", "01"},
                {0x005544b4U, "04", "01"},
                {0x005544d4U, "04", "01"},
                {0x005544f4U, "04", "01"},
                {0x00554514U, "04", "01"},
                {0x00554534U, "04", "01"},
                {0x00554554U, "04", "01"},
                {0x00554574U, "04", "01"},
                {0x00554594U, "04", "01"},
                {0x005545b4U, "04", "01"},
                {0x005545d4U, "04", "01"},
                {0x005545f4U, "04", "01"},
                {0x00554614U, "04", "01"},
                {0x00554634U, "04", "01"},
                {0x00554654U, "04", "01"},
                {0x00554674U, "04", "01"},
                {0x00554694U, "04", "01"},
                {0x005546b4U, "04", "01"},
                {0x005546d4U, "04", "01"},
                {0x005546f4U, "04", "01"},
                {0x00554714U, "04", "01"},
                {0x00554734U, "04", "01"},
                {0x00554754U, "04", "01"},
                {0x00554774U, "04", "01"},
                {0x00554794U, "04", "01"},
                {0x005547d4U, "04", "01"},
                {0x00554814U, "04", "01"},
                {0x00554834U, "04", "01"},
                {0x00554854U, "04", "01"},
                {0x005548b4U, "04", "01"},
                {0x005548d4U, "04", "01"},
                {0x00554914U, "04", "01"},
                {0x00554934U, "04", "01"},
                {0x00554974U, "04", "01"},
                {0x005549b4U, "04", "01"},
                {0x005549d4U, "04", "01"},
                {0x00554a14U, "04", "01"},
                {0x00554a54U, "04", "01"},
                {0x00554a74U, "04", "01"},
                {0x00554ab4U, "04", "01"},
                {0x00554ad4U, "00", "01"}
            };
            static bool erledigt = false;
            static const bool an = [] { return ts2Opt("restored_names", "TS2_RESTORED", 0) != 0; }();
            if (an && !erledigt)
            {
                erledigt = true; int ok = 0, anders = 0;
                auto hexb = [](const char *h, uint8_t *out) { size_t n = 0; for (; h[0] && h[1]; h += 2) { unsigned v = 0; std::sscanf(h, "%2x", &v); out[n++] = static_cast<uint8_t>(v); } return n; };
                const VPlus *tab = kTs2PalBuild ? kVPlusPal : kVPlus; const size_t nTab = kTs2PalBuild ? sizeof(kVPlusPal) / sizeof(kVPlusPal[0]) : sizeof(kVPlus) / sizeof(kVPlus[0]);
                for (const VPlus &p : std::span<const VPlus>(tab, nTab))
                {
                    uint8_t a[64], b[64]; const size_t na = hexb(p.alt, a), nb = hexb(p.neu, b);
                    if (na != nb || p.ad + na > PS2_RAM_SIZE) continue;
                    if (std::memcmp(rdram + p.ad, a, na) == 0) { std::memcpy(rdram + p.ad, b, nb); ++ok; }
                    else if (std::memcmp(rdram + p.ad, b, nb) == 0) ++ok;   // already the restored value
                    else { if (anders++ < 12) { std::fprintf(stderr, "[restored] no match at %08x: expected %s, found ", p.ad, p.alt); for (size_t i = 0; i < na; ++i) std::fprintf(stderr, "%02x", rdram[p.ad + i]); std::fprintf(stderr, "\n"); } }
                }
                std::fprintf(stderr, "[restored] %d of %zu data changes applied (%d did not match this disc)\n", ok, nTab, anders);
            }
        }
        // More arcade maps (hidden content, user request 18 Nov): the level table (0x540B14) gives several story levels an
        // arcade setup, but the arcade map list (0x4A8B00, 20 slots of 0x30 bytes: name, level, preview, masks, visibility)
        // has no slot for them. tools/ts2_arcadeliste_patch.py points the generated code at a copy at 0x6800; here the copy
        // is refreshed from the original and four maps are appended (slots 20..23), cloned from the Dam slot:
        // Notre Dame (level 34, own arcade archive), Chicago (20), Atom Smasher (31), NeoTokyo (38), level 40 (has an arcade
        // setup and its own arcade name in the level table; test 18 Nov); for the story levels the port loads the story
        // archive (see ts2_sceCdSearchFile). USA and PAL (ts2A). TS2_MEHR_KARTEN=0 = hide them.
        if (true)   // USA and PAL (addresses through ts2A)
        {
            static const bool mehr = [] { return ts2Opt("more_arcade_maps", "TS2_MEHR_KARTEN", 0) != 0; }();
            std::memcpy(rdram + 0x6800u, rdram + ts2A(0x004A8B00u), 20u * 0x30u);
            // Names: the level table's name word belongs to the entry before it (row of level 38 holds "Spacestation", the
            // row of 39 "Planet X", the row of 40 "Robot Factory"), so 39 = Spacestation, 40 = Planet X, 41 = Robot Factory
            // (matches the screenshots of 19 Nov). Spacestation (39) and Robot Factory (41) only fit the game heap of the
            // RAM64 builds (32 MB: "Game thread returned" while loading), so they are shown only there.
            // Robot Factory (41) is the story level: the arcade list already has its own Robot Factory (text 0x69D), so the
            // story one shows the game's own story title "2315 Robot Factory" (text 0x41C) and the two are told apart.
            struct Karte { uint32_t name, level; bool gross; };
            static const Karte kNeu[7] = {{0x697u, 34u, false}, {0x8FEu, 20u, false}, {0x694u, 31u, false}, {0x69Au, 38u, false}, {0x69Cu, 40u, false},
                                          {0x69Bu, 39u, true}, {0x41Cu, 41u, true}};
            for (uint32_t k = 0; k < 7; ++k)
            {
                uint8_t *e = rdram + 0x6800u + (20u + k) * 0x30u;
                std::memcpy(e, rdram + ts2A(0x004A8B00u) + 17u * 0x30u, 0x30u);          // Dam slot as the template
                const uint32_t vis = (mehr && (!kNeu[k].gross || ts2GrossHeap())) ? 1u : 0u, bild = 0xFFFFFFFFu;
                std::memcpy(e + 0, &kNeu[k].name, 4); std::memcpy(e + 4, &kNeu[k].level, 4); std::memcpy(e + 8, &bild, 4); std::memcpy(e + 0x1C, &vis, 4);
            }
            static bool gemeldet = false;
            if (!gemeldet) { gemeldet = true; std::fprintf(stderr, "[restored] arcade map list at 0x6800 with %d more maps (%s)\n", ts2GrossHeap() ? 7 : 5, mehr ? "shown" : "hidden"); }
        }
        // Cheat "Skating" (hidden content, user request 18 Nov): the cheat table (0x4AB728, 0x1C per cheat: name, 6 words)
        // has 13 slots; "Gun Sounds" (slot 0) and "Skating" (slot 7, 0x4AB7EC) have their unlock words zeroed, so they can
        // never be unlocked. Skating gets the unlock words of "All Characters Cloaked" (the slot after it). Gun Sounds
        // stays off: its text slot carries the name of the restored Mox weapon. USA and PAL (ts2A). TS2_SKATING=0 = off.
        if (true)   // USA and PAL (addresses through ts2A)
        {
            static const bool skating = [] { return ts2Opt("skating", "TS2_SKATING", 0) != 0; }();
            uint32_t name = 0, w1 = 0; std::memcpy(&name, rdram + ts2A(0x004AB7ECu), 4); std::memcpy(&w1, rdram + ts2A(0x004AB7F0u), 4);
            if (skating && name == 0x59Cu && w1 == 0u) { std::memcpy(rdram + ts2A(0x004AB7F0u), rdram + ts2A(0x004AB80Cu), 24); std::fprintf(stderr, "[restored] cheat Skating enabled\n"); }
        }
        // More characters (hidden content, user request 18 Nov): the arcade character list (0x553158, 127 x 0x20) is read
        // from 0x9000 (tools/ts2_figurenliste_patch.py moves the 16 accesses and raises 5 loop bounds to 152; the unlock popup loops stay at 127). The
        // port copies the list there every VBlank (changes the game or the restored block make to the original carry
        // over) and appends 25 characters the game never offers: Gasmask Special, X-Ray Skel, Portal Daemon, Barrel
        // Robot, the second R-107 entry (character 103, model chr104, the largest model on the disc, very likely the John
        // Vattic model TCRF describes) and the 20 NeoTokyo pedestrians. Railspider Robot (17) was dropped: its model chr18 is
        // missing from CHRINC.PAK and the preview crashed on it (user report 19 Nov). Entry = {character, bit, word, status, ...}; status 1 =
        // always available, so no unlock bit in the profile is touched. TS2_MEHR_FIGUREN=0 = keep them locked. USA and PAL (ts2A).
        if (true)   // USA and PAL (addresses through ts2A)
        {
            static const bool mehrFig = [] { return ts2Opt("more_characters", "TS2_MEHR_FIGUREN", 0) != 0; }();
            { uint32_t nm = 0; std::memcpy(&nm, rdram + ts2A(0x004BB7A8u), 4); if (nm == 0x53u) { nm = 0x65Au; std::memcpy(rdram + ts2A(0x004BB7A8u), &nm, 4); } }   // Barrel Robot: own name text (see restored names)
            { uint32_t nm = 0; std::memcpy(&nm, rdram + ts2A(0x004BCEC4u), 4); if (nm == 0xA4u) { nm = 0x34Au; std::memcpy(rdram + ts2A(0x004BCEC4u), &nm, 4); } }   // character 103 (John Vattic model): own name text
            static const uint32_t kNeu[25] = {94, 63, 58, 16, 103, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89};
            std::memcpy(rdram + 0x9000u, rdram + ts2A(0x00553158u), 127u * 0x20u);
            uint32_t vorlage[8]; std::memcpy(vorlage, rdram + ts2A(0x00553158u) + 126u * 0x20u, sizeof vorlage);   // Consultant's bit/word
            for (uint32_t k = 0; k < 25u; ++k)
            {
                const uint32_t e[8] = {kNeu[k], vorlage[1], vorlage[2], mehrFig ? 1u : 0u, 0u, 0u, 0u, 0u};
                std::memcpy(rdram + 0x9000u + (127u + k) * 0x20u, e, sizeof e);
            }
            static bool gemeldet = false;
            if (!gemeldet) { gemeldet = true; std::fprintf(stderr, "[restored] character list at 0x9000 with 25 more characters (%s)\n", mehrFig ? "selectable" : "locked"); }
        }
        // Block 1 (parity with Vanilla+, 19 Nov), USA and PAL (ts2A), each change checks the shipped value first:
        // - Thief with teams: the mode table (0x4A8768, 0x1C each) has a team word at +8 (0 = no teams, 1 = always teams
        //   like Team Deathmatch, 2 = team option like Regeneration/Leech). Thief (mode 10) gets 2. TS2_THIEF_TEAMS=0 = off.
        // - Dam and Wild West in Flame Tag and Virus: their arcade setups (level 35 at 0x5084E8, level 32 at 0x4FAFA8)
        //   allow only the Deathmatch group (mode mask 0x4); Flame Tag and Virus use 0x20. TS2_MEHR_MODI=0 = off.
        if (true)   // USA and PAL (addresses through ts2A)
        {
            static const bool thief = [] { return ts2Opt("thief_teams", "TS2_THIEF_TEAMS", 0) != 0; }();
            static const bool modi = [] { return ts2Opt("more_modes", "TS2_MEHR_MODI", 0) != 0; }();
            static bool gemeldet = false;
            uint32_t v = 0;
            std::memcpy(&v, rdram + ts2A(0x004A8888u), 4);
            if (thief && v == 0u) { v = 2u; std::memcpy(rdram + ts2A(0x004A8888u), &v, 4); if (!gemeldet) std::fprintf(stderr, "[restored] Thief with team option\n"); }
            // Research (TS2_PX_STORYSETUP=1, user idea 19 Nov "fill the missing part with data from the game"): level 40's
            // arcade setup pointer (level table row 14 +0x10 = 0x540CE4) is pointed at its STORY setup (0x5189D0), so
            // arcade Story runs with the complete story data instead of the cut "Martian" setup.
            {
                static const bool pxs = [] { const char *e = std::getenv("TS2_PX_STORYSETUP"); return e && *e == '1'; }();
                std::memcpy(&v, rdram + ts2A(0x00540CE4u), 4);
                if (pxs && v == 0x00518CF0u) { const uint32_t st = 0x005189D0u; std::memcpy(rdram + ts2A(0x00540CE4u), &st, 4); std::fprintf(stderr, "[research] Planet X arcade setup -> story setup\n"); }
            }
            // Chicago spawns (19 Nov): its arcade setup (row 3 of the level table, +0x10) has no spawn list (+0x14/+0x18 =
            // 0/0), so every player starts at the same point. The story setup of the level (+0x0C) has 19 spawn entries
            // (0x20 each: +0 mode flags, +4 type 2; the positions come from the level's own pad data by index). They are
            // copied to 0xA400 with the arcade mode bits (0x7F) added and hung into the arcade setup. TS2_CHICAGO_SPAWNS=0 = off.
            {
                static const bool cs = [] { return ts2Opt("chicago_spawns", "TS2_CHICAGO_SPAWNS", 0) != 0; }();
                const uint32_t zeile = ts2A(0x00540B14u) + 3u * 0x20u;
                uint32_t lv = 0, st = 0, ar = 0; std::memcpy(&lv, rdram + zeile, 4); std::memcpy(&st, rdram + zeile + 0xC, 4); std::memcpy(&ar, rdram + zeile + 0x10, 4);
                st &= PS2_RAM_MASK; ar &= PS2_RAM_MASK;
                if (cs && lv == 20u && st > 0x100000u && ar > 0x100000u)
                {
                    uint32_t aPtr = 0, aN = 0, sPtr = 0, sN = 0;
                    std::memcpy(&aPtr, rdram + ar + 0x14, 4); std::memcpy(&aN, rdram + ar + 0x18, 4);
                    std::memcpy(&sPtr, rdram + st + 0x14, 4); std::memcpy(&sN, rdram + st + 0x18, 4); sPtr &= PS2_RAM_MASK;
                    if (aPtr == 0u && aN == 0u && sN > 0u && sN <= 32u && sPtr > 0x100000u)
                    {
                        std::memcpy(rdram + 0xA400u, rdram + sPtr, sN * 0x20u);
                        for (uint32_t k = 0; k < sN; ++k) { uint32_t fl = 0; std::memcpy(&fl, rdram + 0xA400u + k * 0x20u, 4); fl |= 0x7Fu; std::memcpy(rdram + 0xA400u + k * 0x20u, &fl, 4); }
                        const uint32_t np = 0xA400u; std::memcpy(rdram + ar + 0x14, &np, 4); std::memcpy(rdram + ar + 0x18, &sN, 4);
                        if (!gemeldet) std::fprintf(stderr, "[restored] Chicago arcade: %u spawn points from the story setup\n", sN);
                    }
                }
            }
            // Arcade starts for the restored story maps (list #12, Reddit "bots all spawn at the same point"): their arcade
            // setups carry almost no player starts for the Deathmatch group (mode bit 0x4): Planet X (40) 1, Atom Smasher
            // (31) 2, NeoTokyo (38) 5, Spacestation (39) 5, Robot Factory (41) 0, so most players share one start. The story
            // setup of the same level lists its character spawns (type 2, +0x18 = pad id of the level's pad data). Those
            // pads are appended as extra starts: the first arcade start is the template (+8 = start number, +0x18 = pad),
            // duplicate pads are skipped, at most 16 starts. The lists live at 0xC000 + slot * 0x400. Notre Dame (34) loads
            // its own arcade archive, its story pads are not known to exist there, so it is left alone. Chicago (20) has
            // its own fix above. TS2_ARCADE_STARTS=0 = off.
            {
                static const bool as = [] { return ts2Opt("arcade_starts", "TS2_ARCADE_STARTS", 0) != 0; }();
                static const uint32_t kLv[5] = {31u, 38u, 39u, 40u, 41u};
                static bool gemeldetAs[5] = {false, false, false, false, false};
                for (uint32_t zeileNr = 0; as && zeileNr < 31u; ++zeileNr)
                {
                    const uint32_t zeile = ts2A(0x00540B14u) + zeileNr * 0x20u;
                    uint32_t lv = 0, st = 0, ar = 0; std::memcpy(&lv, rdram + zeile, 4); std::memcpy(&st, rdram + zeile + 0xC, 4); std::memcpy(&ar, rdram + zeile + 0x10, 4);
                    uint32_t slot = 5u; for (uint32_t k = 0; k < 5u; ++k) if (kLv[k] == lv) slot = k;
                    if (slot == 5u) continue;
                    st &= PS2_RAM_MASK; ar &= PS2_RAM_MASK;
                    if (st < 0x100000u || ar < 0x100000u || st + 0x20u > PS2_RAM_SIZE || ar + 0x20u > PS2_RAM_SIZE) continue;
                    const uint32_t ziel = 0xC000u + slot * 0x400u;
                    uint32_t aPtr = 0, aN = 0, sPtr = 0, sN = 0;
                    std::memcpy(&aPtr, rdram + ar + 0x14, 4); std::memcpy(&aN, rdram + ar + 0x18, 4);
                    std::memcpy(&sPtr, rdram + st + 0x14, 4); std::memcpy(&sN, rdram + st + 0x18, 4);
                    if ((aPtr & PS2_RAM_MASK) == ziel) continue;   // already done
                    aPtr &= PS2_RAM_MASK; sPtr &= PS2_RAM_MASK;
                    if (sN == 0u || sN > 64u || sPtr < 0x100000u || aN > 24u || (aN > 0u && aPtr < 0x100000u)) continue;
                    uint8_t vorlage[0x20] = {0}; bool hatVorlage = false; uint32_t starts = 0, nummer = 0;
                    std::memcpy(rdram + ziel, rdram + aPtr, aN * 0x20u);
                    for (uint32_t k = 0; k < aN; ++k)
                    {
                        uint32_t w[8]; std::memcpy(w, rdram + ziel + k * 0x20u, 0x20);
                        if (w[1] == 2u) { ++starts; nummer = std::max(nummer, w[2] + 1u); if (!hatVorlage) { std::memcpy(vorlage, w, 0x20); hatVorlage = true; } }
                    }
                    if (!hatVorlage) { const uint32_t t[8] = {0x7Fu, 2u, 0u, 0u, 0xFFFFFFFFu, 0u, 0u, 0u}; std::memcpy(vorlage, t, 0x20); }
                    uint32_t n = aN;
                    for (uint32_t k = 0; k < sN && starts < 16u && n < 32u; ++k)
                    {
                        uint32_t w[8]; std::memcpy(w, rdram + sPtr + k * 0x20u, 0x20);
                        if (w[1] != 2u || w[6] == 0u) continue;
                        bool doppelt = false;
                        for (uint32_t j = 0; j < n && !doppelt; ++j) { uint32_t typ = 0, pad = 0; std::memcpy(&typ, rdram + ziel + j * 0x20u + 4, 4); std::memcpy(&pad, rdram + ziel + j * 0x20u + 0x18, 4); doppelt = typ == 2u && pad == w[6]; }
                        if (doppelt) continue;
                        uint32_t e[8]; std::memcpy(e, vorlage, 0x20); e[0] |= 0x7Fu; e[2] = nummer++; e[6] = w[6];
                        std::memcpy(rdram + ziel + n * 0x20u, e, 0x20); ++n; ++starts;
                    }
                    if (n == aN) continue;
                    std::memcpy(rdram + ar + 0x14, &ziel, 4); std::memcpy(rdram + ar + 0x18, &n, 4);
                    if (!gemeldetAs[slot]) { gemeldetAs[slot] = true; std::fprintf(stderr, "[restored] arcade starts level %u: %u -> %u entries (%u starts)\n", lv, aN, n, starts); }
                }
            }
            // Story enemies (19 Nov): every story level preloads a character list (0x4AB9A0, 0x7C each); its enemy spawners
            // (story setup +0x44 pointer, +0x48 count, 0x50 each, +0xC = place in that list) never use some of the
            // preloaded characters (TCRF: "unused story mode presets"). We point a few existing spawners at them:
            // Wild West (level 32, list Jared 0 / Sally 1 / Molly 2 / ... / Mikey 7): every third Jared spawner -> Lean
            // Molly, every third Mikey spawner -> Ample Sally. Notre Dame (level 34, list Priest 0 / ... / Reaper 5 /
            // Marco 6 / ... / Crypt Zombie 9): every fourth Crypt Zombie -> Reaper Splitter, every fourth Undead Priest ->
            // Marco the Snitch. Data only, the spawn code is untouched. TS2_STORY_GEGNER=1 = on (research, off by default).
            {
                static const bool sg = [] { return ts2Opt("story_enemies", "TS2_STORY_GEGNER", 0) != 0; }();
                struct Tausch { uint32_t level, von, nach, teiler, rest; const char *name; };
                static const Tausch kTausch[] = {
                    {32u, 0u, 2u, 3u, 0u, "Wild West: Lean Molly"}, {32u, 7u, 1u, 3u, 1u, "Wild West: Ample Sally"},
                    {34u, 9u, 5u, 4u, 1u, "Notre Dame: Reaper Splitter"}, {34u, 0u, 6u, 4u, 2u, "Notre Dame: Marco the Snitch"}};
                for (uint32_t r = 0; sg && r < 30u; ++r)
                {
                    const uint32_t zeile = ts2A(0x00540B14u) + r * 0x20u;
                    uint32_t lv = 0, st = 0; std::memcpy(&lv, rdram + zeile, 4); std::memcpy(&st, rdram + zeile + 0xC, 4);
                    st &= PS2_RAM_MASK; if (st < 0x100000u) continue;
                    uint32_t sp = 0, sn = 0; std::memcpy(&sp, rdram + st + 0x44, 4); std::memcpy(&sn, rdram + st + 0x48, 4); sp &= PS2_RAM_MASK;
                    if (sp < 0x100000u || sn == 0u || sn > 200u) continue;
                    for (const Tausch &t : kTausch)
                    {
                        if (t.level != lv) continue;
                        uint32_t n = 0;
                        for (uint32_t k = 0; k < sn; ++k)
                        {
                            uint32_t pl = 0; std::memcpy(&pl, rdram + sp + k * 0x50u + 0xC, 4);
                            if (pl == t.von && k % t.teiler == t.rest) { std::memcpy(rdram + sp + k * 0x50u + 0xC, &t.nach, 4); ++n; }
                        }
                        if (!gemeldet && n) std::fprintf(stderr, "[restored] story enemies %s on %u spawners\n", t.name, n);
                    }
                }
            }
            // Planet X (level 40): its arcade setup 0x518CF0 only allows the cut arcade Story mode (mask 0x80, hangs while
            // loading). In Deathmatch it loads and plays with bots (j1330 test). Add the Deathmatch group (0x4), keep 0x80.
            // TS2_PLANETX=0 = off.
            {
                static const bool px = [] { return ts2Opt("planet_x_arcade", "TS2_PLANETX", 0) != 0; }();
                std::memcpy(&v, rdram + ts2A(0x00518CF0u), 4);
                if (px && v == 0x80u) { v = 0x84u; std::memcpy(rdram + ts2A(0x00518CF0u), &v, 4); if (!gemeldet) std::fprintf(stderr, "[restored] Planet X arcade setup also in Deathmatch\n"); }
            }
            for (const uint32_t a : {ts2A(0x004FAFA8u), ts2A(0x005084E8u)})
            {
                std::memcpy(&v, rdram + a, 4);
                if (modi && v == 0x4u) { v = 0x24u; std::memcpy(rdram + a, &v, 4); if (!gemeldet) std::fprintf(stderr, "[restored] arcade setup %08X also in Flame Tag and Virus\n", a); }
            }
            gemeldet = true;
        }
        // Louie Bignose, earlier voice take (treasure hunt 18 Nov): character 52 has its own voice set at 0x4BFB10, filled
        // with the "suit hood" recordings. The sound bank still holds a full set recorded for him (SFX_MALE_BIGNOSE,
        // sound ids 1287..1295, files male_brad_nu22_*) that no character uses. Menu option or TS2_BIGNOSE=1 puts that set
        // in (5 hit sounds, 4 death sounds, the death slots repeat). On by default since Crystal Cut; option off = shipped voice. USA and PAL (ts2A).
        if (true)   // USA and PAL (addresses through ts2A)
        {
            // Menu option 43 ("Earlier voice takes") or TS2_BIGNOSE=1; switching it off puts the shipped set back.
            static const bool envAn = [] { const char *e = std::getenv("TS2_BIGNOSE"); return e && *e == '1'; }();
            static uint16_t orig[28]; static bool gesichert = false, aktiv = false;
            const bool an = envAn || ::ps2xGsBridgeOption(43, 0) != 0;   // 1 Dec: off by default (1:1 original), Crystal Cut tab turns it on
            uint16_t erst = 0; std::memcpy(&erst, rdram + ts2A(0x004BFB10u), 2);
            if (!gesichert && erst == 851u) { std::memcpy(orig, rdram + ts2A(0x004BFB10u), sizeof orig); gesichert = true; }
            if (gesichert && an && !aktiv)
            {
                uint16_t satz[28] = {1287, 1288, 1289, 1290, 1291, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1292, 1293, 1294, 1295, 1292, 1293};
                std::memcpy(satz + 24, orig + 24, 8);   // keep the extra sounds (his own "huh", on fire)
                std::memcpy(rdram + ts2A(0x004BFB10u), satz, sizeof satz); aktiv = true;
                std::fprintf(stderr, "[restored] Louie Bignose: earlier voice take on\n");
            }
            else if (gesichert && !an && aktiv)
            {
                std::memcpy(rdram + ts2A(0x004BFB10u), orig, sizeof orig); aktiv = false;
                std::fprintf(stderr, "[restored] Louie Bignose: shipped voice\n");
            }
        }
        // Research (treasure hunt): the word 0x4A9088 (USA) is tested at 85 places but never stored with a plain sw.
        // Log every change, together with the game state word 0x4A9118, to learn what each bit means. Always on, cheap.
        if (!kTs2PalBuild)
        {
            static uint32_t altF = 0xFFFFFFFFu, altZ = 0xFFFFFFFFu;
            uint32_t f = 0, z = 0; std::memcpy(&f, rdram + 0x004A9088u, 4); std::memcpy(&z, rdram + 0x004A9118u, 4);
            if (f != altF || z != altZ) { std::fprintf(stderr, "[flags] 4A9088=%08X 4A9118=%08X\n", f, z); altF = f; altZ = z; }
        }
        // Research (TS2_LVL46=1): the arcade map table (0x4A8AFC, 0x30 per map) has a second "Scrapyard" entry for level
        // 46 whose mode mask (+0x14) is 0xA instead of 0xE, so it never shows up in Deathmatch. This shows it, to see
        // which map level 46 really is. USA only.
        if (!kTs2PalBuild)
        {
            static const bool lvl46 = [] { const char *e = std::getenv("TS2_LVL46"); return e && *e == '1'; }();
            if (lvl46) { uint32_t v = 0; std::memcpy(&v, rdram + 0x004A8C00u, 4); if (v == 0xAu) { v = 0xEu; std::memcpy(rdram + 0x004A8C00u, &v, 4); std::fprintf(stderr, "[lvl46] arcade entry for level 46 enabled\n"); } }
            // TS2_LVLTEST=<level number>: the same hidden entry loads another level (e.g. 48 = the story Aztec map with its
            // unused deathmatch setup level48DM, 34 = Notre Dame). Research only.
            static const int lvlTest = [] { const char *e = std::getenv("TS2_LVLTEST"); return e && *e ? std::atoi(e) : 0; }();
            if (lvlTest > 0)
            {
// the visible "Aztec" entry (0x4A8BBC, level 29) loads the test level instead
                uint32_t nr = 0; std::memcpy(&nr, rdram + 0x004A8BC4u, 4);
                if (nr == 29u) { nr = static_cast<uint32_t>(lvlTest); std::memcpy(rdram + 0x004A8BC4u, &nr, 4); std::fprintf(stderr, "[lvltest] arcade entry Aztec now loads level %d\n", lvlTest); }
            }
        }
        // MapMaker place limits (research, 19 Nov): table 0x560D30 = 26 groups, one limit each (32,1,1,4,1,32,32,2 x9,16,16,12,
        // 1,16,50,16,10,32,20); every MapMaker item (table 0x560D98, 20 bytes, +2 = group) belongs to one group. 0x412110 only
        // checks "count < limit" when placing, 0x3FEEE4 / 0x4017A4 count again when the map is checked. Candidates for the
        // enemy spawn points: group 23 (limit 10, 10 items of category 0x42) and group 24 (limit 32, 11 item types). Vanilla+
        // GC raised the spawn limit to 1000, its PS2 port could not. Test only: TS2_MM_SPAWNS=<n> sets group 23,
        // TS2_MM_LIMIT="grp:n,grp:n" any group (written while the group still holds its original value). USA and PAL (ts2A).
        if (true)   // USA and PAL (addresses through ts2A)
        {
            static std::vector<std::pair<int, int>> mmL = [] {
                std::vector<std::pair<int, int>> v;
                if (const char *e = std::getenv("TS2_MM_SPAWNS"); e && *e) v.push_back({23, std::atoi(e)});
                if (const char *e = std::getenv("TS2_MM_LIMIT"); e && *e) { std::string t = e; size_t p = 0;
                    while (p < t.size()) { size_t k = t.find(',', p); if (k == std::string::npos) k = t.size(); int g = 0, n = 0;
                        if (std::sscanf(t.c_str() + p, "%d:%d", &g, &n) == 2 && g >= 0 && g < 26 && n > 0) v.push_back({g, n}); p = k + 1; } }
                return v; }();
            static const uint32_t kOrig[26] = {32, 1, 1, 4, 1, 32, 32, 2, 2, 2, 2, 2, 2, 2, 2, 2, 16, 16, 12, 1, 16, 50, 16, 10, 32, 20};
            if (const int sp = g_ts2MmSpawns.load(std::memory_order_relaxed); sp > 0 && std::getenv("TS2_MM_SPAWNS") == nullptr)
            {
                // settings file "mapmaker_spawns=<n>" (1..1000): group 23 limit (the game value 10 comes back with the next start)
                uint32_t v = 0; std::memcpy(&v, rdram + ts2A(0x00560D8Cu), 4);
                const uint32_t soll = static_cast<uint32_t>(std::min(sp, 1000));
                if (v != soll && (v == 10u || v <= 1000u)) { std::memcpy(rdram + ts2A(0x00560D8Cu), &soll, 4); static int lg = 0; if (lg++ < 3) std::fprintf(stderr, "[mapmaker] place limit group 23 (enemy spawns?) -> %u (settings)\n", soll); }
            }
            for (const auto &[g, n] : mmL)
            {
                const uint32_t ad = ts2A(0x00560D30u) + 4u * static_cast<uint32_t>(g); uint32_t v = 0; std::memcpy(&v, rdram + ad, 4);
                if (v == kOrig[g] && v != static_cast<uint32_t>(n)) { v = static_cast<uint32_t>(n); std::memcpy(rdram + ad, &v, 4); std::fprintf(stderr, "[mapmaker] place limit group %d: %u -> %d\n", g, kOrig[g], n); }
            }
        }
        // MapMaker Gothic tile set (hidden content, user request 18 Nov): the word 0x55EE18 (field +0x1F8 of the table at
        // 0x55EC20, read by 0x40D470) holds 3 in every game state measured (menus, MapMaker, story). The GameCube/PS2 cheat
        // that unlocks the cut Gothic set (James0x57) writes 4 there; with 4 the MapMaker offers tile set "4". Only 3 -> 4,
        // so a value the game sets itself is never pulled down. TS2_GOTHIC=0 = off.
        {
            static const bool gothic = [] { return ts2Opt("gothic_tileset", "TS2_GOTHIC", 0) != 0; }();
            if (gothic) { uint32_t v = 0; std::memcpy(&v, rdram + 0x0055EE18u, 4); if (v == 3u) { v = 4u; std::memcpy(rdram + 0x0055EE18u, &v, 4); } }
            // Its name (patzilla777, 21 Nov): the menu shows tile set names from the pair list at 0x55EC20 (value, string id):
            // 0 Virtual 2007, 1 Industrial 2008, 3 Alien 2010, 2 Victorian 2009. Value 4 has no pair, so the menu printed "4".
            // The game's own text table still holds "Gothic" right after "Alien" (id 2011); the free slot after the list gets it.
            static const bool gothicName = [] { return ts2Opt("gothic_name", "TS2_GOTHIC_NAME", 1) != 0; }();
            if (gothic && gothicName)
            {   // pair list: USA 0x55EC20, PAL 0x55F600 (same shift as the count word, 0x55EE18 -> 0x55F7F8)
                const uint32_t L = kTs2PalBuild ? 0x0055F600u : 0x0055EC20u;
                uint32_t q[10] = {}; std::memcpy(q, rdram + L, sizeof(q));
                // only when the list is the expected one (values 0,1,3,2; Alien = Victorian + 1) and the slot after it is free;
                // Gothic is the string right after Alien
                if (q[0] == 0u && q[2] == 1u && q[4] == 3u && q[6] == 2u && q[5] == q[7] + 1u && q[8] == 0u && q[9] == 0u)
                { const uint32_t neu[2] = {4u, q[5] + 1u}; std::memcpy(rdram + L + 0x20u, neu, 8); }
            }
        }
        // Extended Easy Mode (hidden content, user request 18 Nov; codes from the PS2 cheat community): on Easy the game cuts
        // levels short and leaves things out. The 5 "is this Easy?" checks in the generated code read a mirror at 0x7FF0
        // (tools/ts2_easyplus_patch.py). Mirror = real difficulty, or 1 while the option is on and the game is on Easy, so
        // Normal and Hard never change. The two data words of the code (0x80 / 0x4080 -> 0) are only cleared while it is
        // active and are put back afterwards. Option: settings file "extended_easy=1" / "leicht_plus=1", or TS2_EASY_PLUS=1.
        {
            static int an = -1; static uint32_t zaehler = 0;
            if ((zaehler++ % 120u) == 0u)
            {
                ts2OptLaden();   // Crystal Cut options: refresh every 2 s (bridge menu / profiles write the file)
                int v = 0;       // 1 Dec (user decision): off by default, 1:1 original; on via the Crystal Cut tab
                if (const char *e = std::getenv("TS2_EASY_PLUS")) v = (*e == '1');
                std::string pfad;
                if (const char *c = std::getenv("PS2XGS_CFG"); c && *c) pfad = c;
                else
                {
                    const char *xdg = std::getenv("XDG_CONFIG_HOME"), *home = std::getenv("HOME"), *name = std::getenv("PS2XGS_CFGNAME");
                    pfad = (xdg && *xdg ? std::string(xdg) : std::string(home ? home : ".") + "/.config") + "/" + (name && *name ? name : "ts2-recomp") + "/einstellungen.ini";
                }
                for (const std::string &f : {pfad, pfad.substr(0, pfad.find_last_of("/\\") + 1) + "settings.ini"})
                    if (std::FILE *d = std::fopen(f.c_str(), "r"))
                    {
                        char z[256];
                        while (std::fgets(z, sizeof z, d))
                            if (!std::strncmp(z, "extended_easy=", 14)) v = (z[14] == '1');
                            else if (!std::strncmp(z, "leicht_plus=", 12)) v = (z[12] == '1');
                            else if (!std::strncmp(z, "mapmaker_spawns=", 16)) g_ts2MmSpawns.store(std::atoi(z + 16), std::memory_order_relaxed);
                            else if (!std::strncmp(z, "mapmaker_gegner=", 16)) g_ts2MmSpawns.store(std::atoi(z + 16), std::memory_order_relaxed);   // bridge menu, German key
                        std::fclose(d);
                    }
                // option 44: id 42 is taken by the soft scene cuts (the bridge answers 42 with that setting before its
                // switch), which kept this mode off for everyone with soft cuts off. Bridges without 44 return v.
                v = ::ps2xGsBridgeOption(44, v);   // game menu (Save data tab)
                if (v != an) { std::fprintf(stderr, "[easyplus] Extended Easy Mode %s\n", v ? "on" : "off"); an = v; }
            }
            const uint32_t aDiff = kTs2PalBuild ? 0x004A9904u : 0x004A9084u;
            const uint32_t aD1 = kTs2PalBuild ? 0x004EA8BCu : 0x004E9F0Cu, aD2 = kTs2PalBuild ? 0x00512AD8u : 0x00512128u;
            uint32_t diff = 0; std::memcpy(&diff, rdram + aDiff, 4);
            const bool aktiv = an == 1 && diff == 0u;
            const uint32_t spiegel = aktiv ? 1u : diff; std::memcpy(rdram + 0x7FF0u, &spiegel, 4);
            static bool gesetzt = false; static uint32_t alt1 = 0, alt2 = 0;
            if (aktiv && !gesetzt)
            {
                std::memcpy(&alt1, rdram + aD1, 4); std::memcpy(&alt2, rdram + aD2, 4);
                if (alt1 == 0x80u && alt2 == 0x4080u) { const uint32_t z = 0; std::memcpy(rdram + aD1, &z, 4); std::memcpy(rdram + aD2, &z, 4); gesetzt = true; std::fprintf(stderr, "[easyplus] active on Easy: mirror 1, data words cleared\n"); }
                else { static int n = 0; if (n++ < 3) std::fprintf(stderr, "[easyplus] active on Easy, data words not as expected (%08x %08x): left alone\n", alt1, alt2); }
            }
            else if (!aktiv && gesetzt)
            {
                uint32_t n1 = 0, n2 = 0; std::memcpy(&n1, rdram + aD1, 4); std::memcpy(&n2, rdram + aD2, 4);
                if (n1 == 0u) std::memcpy(rdram + aD1, &alt1, 4);
                if (n2 == 0u) std::memcpy(rdram + aD2, &alt2, 4);
                gesetzt = false; std::fprintf(stderr, "[easyplus] inactive (difficulty %u): data words restored\n", diff);
            }
        }
        // MapMaker, 5 more teleport colours (hidden content, user request 18 Nov): the game names 10 teleports (Red to Pink)
        // but its item table offers 5. tools/ts2_teleport_patch.py points the generated code at copies of the item table
        // (0x560D98, 61 x 20 bytes -> 0x7000, 66 entries) and the place-limit table (0x560D30, 26 groups -> 0x7600, 31 groups).
        // Here the copies are kept up to date: the original entries plus Orange, Purple, Brown, Grey and Pink, each its own
        // group with a limit of 2 (one pair), like the other teleports. USA only for now. TS2_TELEPORTS=0 = old table.
        // PARKED 18 Nov: the palette page and the in-level teleport code (0x3B84F4, 5 colours) are not extended yet, so the
        // patch is not part of the build (tools/ts2_teleport_patch.py) and the copy is only made with TS2_TELEPORTS=1.
        static const bool teleportsAn = [] { const char *e = std::getenv("TS2_TELEPORTS"); return e && *e == '1'; }();
        if (!kTs2PalBuild && teleportsAn)
        {
            static const bool an = true;
            static bool gemeldet = false;
            struct Neu { uint16_t typ; uint32_t farbe; };
            static const Neu kNeu[5] = {{0x0B, 0x7F401080u}, {0x10, 0x5A187D80u}, {0x11, 0x5A381880u}, {0x12, 0x5A5A5A80u}, {0x13, 0x7F3F6080u}};
            uint8_t *ti = rdram + 0x7000u, *tg = rdram + 0x7600u;
            // install once; again only if something else overwrote the copy (the game may also write to its table)
            uint16_t probe = 0; std::memcpy(&probe, ti + 61u * 20u, 2);
            uint32_t g0 = 0, g0alt = 0; std::memcpy(&g0, tg, 4); std::memcpy(&g0alt, rdram + 0x00560D30u, 4);
            if (gemeldet && probe == 0x0B && g0 == g0alt) goto teleportFertig;
            std::memcpy(ti, rdram + 0x00560D98u, 61u * 20u);
            std::memcpy(tg, rdram + 0x00560D30u, 26u * 4u);
            for (int k = 0; k < 5; ++k)
            {
                uint8_t *e = ti + (61u + k) * 20u;
                std::memcpy(e, rdram + 0x00560DD4u, 20u);               // template: the red teleport
                const uint16_t typ = kNeu[k].typ, grp = static_cast<uint16_t>(26 + k);
                const uint32_t idx = static_cast<uint32_t>(5 + k), lim = 2u;
                std::memcpy(e + 0, &typ, 2); std::memcpy(e + 2, &grp, 2); std::memcpy(e + 4, &kNeu[k].farbe, 4); std::memcpy(e + 8, &idx, 4);
                if (!an) { const uint32_t z = 0x7FFFu; std::memcpy(e + 12, &z, 4); }   // category nobody shows
                std::memcpy(tg + (26u + k) * 4u, &lim, 4);
            }
            std::fprintf(stderr, "[teleport] MapMaker item table at 0x7000 with %s%s\n", an ? "10 teleports" : "the original 5 teleports", gemeldet ? " (copy was overwritten, installed again)" : "");
            gemeldet = true;
        }
        teleportFertig:;
        // Restored weapon names (Vanilla+, user request 18 Nov): the weapon list text comes from L_103.PAK, which the EE side
        // reads past the IOP cdvd hook, so the names are fixed in RAM. 1 MB slice per VBlank over the whole RAM (about 0.5 s
        // per pass), whole string incl. the zero, same length. TS2_RESTORED=0 = off.
        {
            static const bool namen = [] { return ts2Opt("restored_names", "TS2_RESTORED", 0) != 0; }();
            static uint32_t scheibe = 0x00400000u;
            if (namen)
            {
                struct Txt { const char *alt, *neu; size_t n; };
                static const Txt kTxt[] = {{"Gun Sounds", "Mox Weapon", 11}, {"All Enemies Small", "Desert Eagle (x2)", 18}, {"Barrel Robot", "Desert Eagle", 13},
                    // character 16 (Barrel Robot) shared text 0x53 with the Desert Eagle name; it now reads the unused text 0x65A
                    // ("Assault Rifle Ammo", no weapon uses it), which carries its name
                    {"Assault Rifle Ammo", "Barrel Robot \0\0\0\0\0", 19},   // trailing space: "Barrel Robot\0" would be turned into "Desert Eagle" by the entry above on the next pass (seen 19 Nov)
                    // character 103 (second R-107 entry, model chr104 = John Vattic, confirmed by screenshot 19 Nov) reads the
                    // unused text 0x34A ("Select Handicap", never referenced), which carries his name
                    {"Select Handicap", "John Vattic\0\0\0\0", 16},
                    // the 20 NeoTokyo pedestrians (now selectable) get short names that fit the character select, as in Vanilla+
                    {"NeoTokyo male pedestrian 1", "NeoTokyo Man 1\0\0\0\0\0\0\0\0\0\0\0\0\0", 27}, {"NeoTokyo male pedestrian 2", "NeoTokyo Man 2\0\0\0\0\0\0\0\0\0\0\0\0\0", 27},
                    {"NeoTokyo male pedestrian 3", "NeoTokyo Man 3\0\0\0\0\0\0\0\0\0\0\0\0\0", 27}, {"NeoTokyo male pedestrian 4", "NeoTokyo Man 4\0\0\0\0\0\0\0\0\0\0\0\0\0", 27},
                    {"NeoTokyo male pedestrian 5", "NeoTokyo Man 5\0\0\0\0\0\0\0\0\0\0\0\0\0", 27}, {"NeoTokyo male pedestrian 6", "NeoTokyo Man 6\0\0\0\0\0\0\0\0\0\0\0\0\0", 27},
                    {"NeoTokyo male pedestrian 7", "NeoTokyo Man 7\0\0\0\0\0\0\0\0\0\0\0\0\0", 27}, {"NeoTokyo male pedestrian 8", "NeoTokyo Man 8\0\0\0\0\0\0\0\0\0\0\0\0\0", 27},
                    {"NeoTokyo male pedestrian 9", "NeoTokyo Man 9\0\0\0\0\0\0\0\0\0\0\0\0\0", 27}, {"NeoTokyo male pedestrian 10", "NeoTokyo Man 10\0\0\0\0\0\0\0\0\0\0\0\0\0", 28},
                    {"NeoTokyo female pedestrian 1", "NeoTokyo Woman 1\0\0\0\0\0\0\0\0\0\0\0\0\0", 29}, {"NeoTokyo female pedestrian 2", "NeoTokyo Woman 2\0\0\0\0\0\0\0\0\0\0\0\0\0", 29},
                    {"NeoTokyo female pedestrian 3", "NeoTokyo Woman 3\0\0\0\0\0\0\0\0\0\0\0\0\0", 29}, {"NeoTokyo female pedestrian 4", "NeoTokyo Woman 4\0\0\0\0\0\0\0\0\0\0\0\0\0", 29},
                    {"NeoTokyo female pedestrian 5", "NeoTokyo Woman 5\0\0\0\0\0\0\0\0\0\0\0\0\0", 29}, {"NeoTokyo female pedestrian 6", "NeoTokyo Woman 6\0\0\0\0\0\0\0\0\0\0\0\0\0", 29},
                    {"NeoTokyo female pedestrian 7", "NeoTokyo Woman 7\0\0\0\0\0\0\0\0\0\0\0\0\0", 29}, {"NeoTokyo female pedestrian 8", "NeoTokyo Woman 8\0\0\0\0\0\0\0\0\0\0\0\0\0", 29},
                    {"NeoTokyo female pedestrian 9", "NeoTokyo Woman 9\0\0\0\0\0\0\0\0\0\0\0\0\0", 29}, {"NeoTokyo female pedestrian 10", "NeoTokyo Woman 10\0\0\0\0\0\0\0\0\0\0\0\0\0", 30}};
                const uint32_t anf = scheibe, end = std::min<uint32_t>(anf + 0x100000u + 32u, PS2_RAM_SIZE);
                for (const Txt &t : kTxt)
                    for (uint32_t i = anf; i + t.n <= end;)
                    {
                        const void *f = std::memchr(rdram + i, t.alt[0], end - i - t.n + 1);
                        if (!f) break;
                        const uint32_t k = static_cast<uint32_t>(static_cast<const uint8_t *>(f) - rdram);
                        if (rdram[k - 1] == 0 && std::memcmp(rdram + k, t.alt, t.n) == 0) { std::memcpy(rdram + k, t.neu, t.n); i = k + static_cast<uint32_t>(t.n); }
                        else i = k + 1;
                    }
                scheibe = (anf + 0x100000u >= PS2_RAM_SIZE) ? 0x00400000u : anf + 0x100000u;
            }
        }
        // Temporal Uplink in hand (issue #12): player = *(0x59DC0C), weapon object +0x584, model +8 (1058 = uplink).
        // The runtime keeps the uplink's player dot out of the widescreen HUD squeeze while it is held.
        {
            uint32_t pb = 0, g = 0, m = 0; std::memcpy(&pb, rdram + 0x0059DC0Cu, 4); pb &= PS2_RAM_MASK;
            if (pb >= 0x100000u && pb < (PS2_RAM_SIZE - 0x10000u)) { std::memcpy(&g, rdram + pb + 0x584, 4); g &= PS2_RAM_MASK; if (g >= 0x100000u && g < (PS2_RAM_SIZE - 0x100u)) std::memcpy(&m, rdram + g + 8, 4); }
            g_ps2xUplink.store(m == 1058u, std::memory_order_relaxed);
        }
        if (!an) return;
        static const uint32_t adr[] = {0x005995dc, 0x00598a08, 0x00599664, 0x0059a304, 0x0059a308, 0x0059a39c, 0x0059a3ac, 0x0059ca10};
        { const float k = breit > 0.f ? breit * 0.875f : 0.f; uint32_t v = 0x3fc71c71u; if (k > 0.f) std::memcpy(&v, &k, 4);
          // TS2_WS_OHNE=bits (hex, research issue #15): leave those of the eight words (bit 0 = first) at the game's value
          static const unsigned ohneBits = [] { const char *e = std::getenv("TS2_WS_OHNE"); return e && *e ? static_cast<unsigned>(std::strtoul(e, nullptr, 16)) : 0u; }();
          for (size_t i = 0; i < sizeof(adr) / sizeof(adr[0]); ++i) if (!((ohneBits >> i) & 1u)) std::memcpy(rdram + adr[i], &v, 4); }
        // Issue #28 (fire of burning players and other effects 4:3 to the centre, measured 25 Nov: offset = factor 0.75):
        // seven more words hold the 4:3 value 1.1667 next to the eight of the PCSX2 patch. Set to the 16:9 value in a
        // running match (j1693) the flames sit on the bodies. Only while a level runs (player object present) and only
        // words that really hold 1.1667 (0x3F955555); outside the level the game's value goes back. TS2_FLAMME=0 = off.
        {
            static const bool fAn = [] { const char *e = std::getenv("TS2_FLAMME"); return !(e && *e == '0'); }();
            static const uint32_t fUsa[] = {0x0059A2F4u, 0x0059A310u, 0x0059A314u, 0x0059A31Cu, 0x0059A3D0u, 0x0059A3D4u, 0x0059A470u};
            constexpr uint32_t kPalVersatz = 0xBF8u;   // PAL: 0x59A304 -> 0x59AEFC like the patch words around them
            static int ok[7] = {-1, -1, -1, -1, -1, -1, -1};   // -1 unchecked, 0 skip, 1 ours
            // first-person view of a running level (set by the mouse layer each VBlank); a valid player pointer alone was not
            // enough: it stays set in the menus, and the words changed the menus (the test route ended on another map, j1695)
            const bool imLevel = fAn && g_ts2EgoAktiv.load(std::memory_order_relaxed);
            uint32_t v = 0x3fc71c71u; { const float k = breit > 0.f ? breit * 0.875f : 0.f; if (k > 0.f) std::memcpy(&v, &k, 4); }
            for (int i = 0; i < 7; ++i)
            {
                const uint32_t a = fUsa[i] + (kTs2PalBuild ? kPalVersatz : 0u);
                uint32_t cur = 0; std::memcpy(&cur, rdram + a, 4);
                if (ok[i] < 0) { if (cur == 0x3f955555u) { ok[i] = 1; std::fprintf(stderr, "[TS2 flame] 0x%06X = 1.1667, follows the picture width\n", a); } else continue; }
                if (ok[i] != 1) continue;
                const uint32_t soll = imLevel ? v : 0x3f955555u;
                if (cur != soll) std::memcpy(rdram + a, &soll, 4);
            }
        }
        // TS2_WS_EXTRA="address[=value],..." (hex): set further data words every frame (search for HUD/weapon constants)
        static const std::vector<std::pair<uint32_t, uint32_t>> extra = [] {
            std::vector<std::pair<uint32_t, uint32_t>> v; const char *e = std::getenv("TS2_WS_EXTRA");
            for (const char *p = e; p && *p;)
            {
                char *end = nullptr; const uint32_t ad = static_cast<uint32_t>(std::strtoul(p, &end, 16)); uint32_t val = 0x3fc71c71u;
                if (end && *end == '=') val = static_cast<uint32_t>(std::strtoul(end + 1, &end, 16));
                if (ad && ad + 4 <= PS2_RAM_SIZE) v.emplace_back(ad, val);
                p = (end && *end == ',') ? end + 1 : nullptr;
            }
            return v; }();
        // TS2_WS_EXTRA_AB=tick: only from that VBlank on (research: change a value in the middle of a running match)
        static const unsigned long long extraAb = [] { const char *e = std::getenv("TS2_WS_EXTRA_AB"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
        if (extraAb == 0ull || g_ps2xInputTick.load(std::memory_order_relaxed) >= extraAb)
            for (const auto &[ad, val] : extra) std::memcpy(rdram + ad, &val, 4);
    }
    // TS2_ANKER (tools/rundown, comparison with PCSX2): "ADDR" = the word holds a RAM pointer, "ADDR=VAL" = equals VAL,
    // conditions joined by '&'. The first VSync at which all hold is the anchor; script entries "+N:key" run N VSyncs
    // after it. Same rule in tools/ts2_referenz.py through PINE, so both start counting at the same game moment.
    uint64_t g_ts2Anker = ~0ull;
    void ts2AnkerTick(const uint8_t *r, uint64_t tick)
    {
        static const char *a = std::getenv("TS2_ANKER");
        if (!a || !*a || g_ts2Anker != ~0ull) return;
        // TS2_ANKER_ZAEHLER=<hex> (2 Dec): count "+N" with the game's own VSync counter (59D6B4), exactly like
        // TS2_REF_ZAEHLER in the PCSX2 run. The counter stands still for some VSyncs after a level start (fade in,
        // measured 25 in Siberia), so plain VSync counting put the port shots that much earlier than the reference.
        // The condition moment still sets the RNG; the anchor itself is placed once the counter moves.
        static const uint32_t zAdr = [] { const char *e = std::getenv("TS2_ANKER_ZAEHLER"); return (e && *e) ? (static_cast<uint32_t>(std::strtoul(e, nullptr, 16)) & PS2_RAM_MASK) : 0u; }();
        static bool zWartet = false; static uint32_t z0 = 0;
        auto ankerSetzen = [&](uint64_t at) {
            g_ts2Anker = at; std::fprintf(stderr, "[anker] %s at VSync %llu\n", a, static_cast<unsigned long long>(at));
            for (uint64_t &st : g_shotTicks) if (st >= (1ull << 62)) st = at + (st - (1ull << 62));
            std::sort(g_shotTicks.begin() + static_cast<std::ptrdiff_t>(std::min(g_shotNext, g_shotTicks.size())), g_shotTicks.end()); };
        if (zWartet)
        {
            uint32_t c = 0; std::memcpy(&c, r + zAdr, 4);
            if (c < z0) { std::fprintf(stderr, "[ankerwarten] game counter reset %u -> %u, keep waiting\n", z0, c); z0 = c; return; }   // level load restarts it, same rule in ts2_referenz.py
            if (c != z0) { const uint64_t d = static_cast<uint64_t>(c - z0); std::fprintf(stderr, "[ankerwarten] game counter moved %u -> %u\n", z0, c); ankerSetzen(tick >= d ? tick - d : 0); zWartet = false; }
            return;
        }
        bool ok = true; const char *q = a;
        while (*q && ok)
        {
            // "*ADDR+OFF": the word at pointer(ADDR) + OFF; "@ADDR+O1+O2+..": pointer chain (each + follows one more pointer)
            const bool deref = *q == '*' || *q == '@'; if (deref) ++q;
            char *e2 = nullptr; uint32_t ad = static_cast<uint32_t>(std::strtoul(q, &e2, 16)) & PS2_RAM_MASK; q = e2;
            uint32_t v = 0; std::memcpy(&v, r + ad, 4);
            if (deref)
            {
                if (*q != '+') { uint32_t p2 = v & PS2_RAM_MASK; if (p2 < 0x100000u || p2 + 4u > PS2_RAM_SIZE) { ok = false; break; } std::memcpy(&v, r + p2, 4); }
                while (ok && *q == '+')
                {
                    const uint32_t off = static_cast<uint32_t>(std::strtoul(q + 1, &e2, 16)); q = e2;
                    const uint32_t p2 = v & PS2_RAM_MASK;
                    if (p2 < 0x100000u || p2 + off + 4u > PS2_RAM_SIZE) { ok = false; break; }
                    std::memcpy(&v, r + p2 + off, 4);
                }
                if (!ok) break;
            }
            if (*q == '=') { const long want = std::strtol(q + 1, &e2, 10); q = e2; ok = static_cast<long>(static_cast<int32_t>(v)) == want; }
            else ok = (v & 0x01FFFFFFu) >= 0x100000u;
            if (*q == '&') ++q; else if (*q) break;
        }
        if (ok) { if (zAdr) { std::memcpy(&z0, r + zAdr, 4); zWartet = true; std::fprintf(stderr, "[ankerwarten] condition at tick %llu, waiting for the game counter (%u)\n", static_cast<unsigned long long>(tick), z0); }
                  else ankerSetzen(tick);
            // TS2_ANKER_RNG=<hex64> (comparison with PCSX2, 1 Dec): set the game's RNG state (newrnd2, 64 bit at 0x59DED8)
            // at the anchor, the PCSX2 run does the same through PINE, so AI, spawns and random events match from here on
            if (const char *rs = std::getenv("TS2_ANKER_RNG"); rs && *rs) { const uint64_t v = std::strtoull(rs, nullptr, 16); std::memcpy(const_cast<uint8_t *>(r) + 0x59DED8u, &v, 8); std::fprintf(stderr, "[anker-rng] RNG state set to %llx\n", static_cast<unsigned long long>(v)); } }
    }
    void ts2InputTickScript(uint64_t tick, const char *envName, int port);
    // Tests: extra scripted pad events for port 0 added at run time (TS2_KOOP_TEST_LEVEL), and a tick window in which the
    // events of the script itself are ignored (so its fixed X does not fire in the middle of the added presses)
    std::vector<std::pair<uint64_t, std::string>> g_skriptExtra; uint64_t g_skriptStummAb = 0, g_skriptStummBis = 0;
    // TS2_EINGABE_AUFNAHME=file: record real pad input per VBlank (only on change: "tick buttons lx ly rx ry",
    // buttons 1 = pressed). TS2_EINGABE_WIEDERGABE=file plays it back through the pad override (reproduce bugs).
    void ts2EingabeAufnahme(uint64_t tick)
    {
        static const char *rep = std::getenv("TS2_EINGABE_WIEDERGABE");
        static const char *rec = std::getenv("TS2_EINGABE_AUFNAHME");
        if (rep && *rep)
        {
            struct E { uint64_t t; uint16_t p; uint8_t a[4]; };
            static std::vector<E> ev = [] {
                std::vector<E> v; if (std::FILE *f = std::fopen(rep, "r")) { unsigned long long t; unsigned p, a0, a1, a2, a3;
                    while (std::fscanf(f, "%llu %x %x %x %x %x", &t, &p, &a0, &a1, &a2, &a3) == 6)
                        v.push_back({t, uint16_t(p), {uint8_t(a0), uint8_t(a1), uint8_t(a2), uint8_t(a3)}}); std::fclose(f); }
                std::fprintf(stderr, "[TS2] input playback: %zu entries\n", v.size()); return v; }();
            static size_t i = 0;
            while (i + 1 < ev.size() && ev[i + 1].t <= tick) ++i;
            if (!ev.empty() && ev[0].t <= tick)
                ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~ev[i].p), ev[i].a[0], ev[i].a[1], ev[i].a[2], ev[i].a[3]);
            return;
        }
        if (!rec || !*rec) return;
        static std::FILE *f = std::fopen(rec, "w");
        if (!f) return;
        uint16_t p = 0; uint8_t a[4] = {0x80, 0x80, 0x80, 0x80};
        if (!::ps2xGsBridgePad(p, a)) return;
        static uint16_t lp = 0xFFFF; static uint8_t la[4] = {0, 0, 0, 0};
        if (p == lp && std::memcmp(a, la, 4) == 0) return;
        lp = p; std::memcpy(la, a, 4);
        std::fprintf(f, "%llu %04x %02x %02x %02x %02x\n", static_cast<unsigned long long>(tick), p, a[0], a[1], a[2], a[3]);
        if ((tick & 63u) == 0u) std::fflush(f);
        static bool atexitReg = [] { std::atexit([] { if (f) std::fflush(f); }); return true; }(); (void)atexitReg;
    }
    void ts2InputTick(uint64_t tick)
    {
        ts2EingabeAufnahme(tick);
        ts2InputTickScript(tick, "SOTC_INPUT", 0);
        ts2InputTickScript(tick, "TS2_INPUT2", 1);   // Split screen: player 2 (port 2)
        ts2InputTickScript(tick, "TS2_INPUT3", 2);   // Multitap: player 3
        ts2InputTickScript(tick, "TS2_INPUT4", 3);   // Multitap: player 4
    }
    void ts2InputTickScript(uint64_t tick, const char *envName, int port)
    {
        const char *script = std::getenv(envName);
        if (!script || !*script) return;
        static std::vector<std::pair<uint64_t, std::string>> evPorts[4];
        static bool parsedPorts[4] = {false, false, false, false};
        if (!parsedPorts[port]) { parsedPorts[port] = true; evPorts[port] = [script] {
            std::vector<std::pair<uint64_t, std::string>> ev; std::string all(script); size_t at = 0;
            while (at < all.size())
            {
                const size_t comma = all.find(',', at);
                const std::string item = all.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
                at = comma == std::string::npos ? all.size() : comma + 1;
                if (const size_t colon = item.find(':'); colon != std::string::npos)
                    ev.emplace_back(item[0] == '+' ? (1ull << 62) + std::strtoull(item.c_str() + 1, nullptr, 10)   // "+N" = after the anchor
                                                   : std::strtoull(item.c_str(), nullptr, 10), item.substr(colon + 1));
            }
            return ev; }(); }
        std::vector<std::pair<uint64_t, std::string>> events = evPorts[port];
        if (port == 0)
        {
            if (tick >= g_skriptStummAb && tick < g_skriptStummBis) events.clear();
            events.insert(events.end(), g_skriptExtra.begin(), g_skriptExtra.end());
        }
        uint8_t b2 = 0xFF, b3 = 0xFF, rx = 0x80, ry = 0x80, lx = 0x80, ly = 0x80;
        for (const auto &[t0, spec] : events)
        {
            if (t0 >= (1ull << 62) && g_ts2Anker == ~0ull) continue;
            const uint64_t t = t0 >= (1ull << 62) ? g_ts2Anker + (t0 - (1ull << 62)) : t0;
            std::string key = spec; uint64_t hold = 8u;
            if (const size_t star = key.find('*'); star != std::string::npos) { hold = std::strtoull(key.c_str() + star + 1, nullptr, 10); key = key.substr(0, star); }
            if (tick < t || tick >= t + hold) continue;
            if (key == "lup") ly = 0x00; else if (key == "ldown") ly = 0xFF; else if (key == "lleft") lx = 0x00; else if (key == "lright") lx = 0xFF;
            else if (key == "rup") ry = 0x00; else if (key == "rdown") ry = 0xFF; else if (key == "rleft") rx = 0x00; else if (key == "rright") rx = 0xFF;
            else if (key.rfind("rx=", 0) == 0) rx = static_cast<uint8_t>(std::clamp(std::atoi(key.c_str() + 3), 0, 255)); else if (key.rfind("ry=", 0) == 0) ry = static_cast<uint8_t>(std::clamp(std::atoi(key.c_str() + 3), 0, 255));
            static const struct { const char *name; int byte; int bit; } kKeys[] = {
                {"select", 2, 0}, {"start", 2, 3}, {"up", 2, 4}, {"right", 2, 5}, {"down", 2, 6}, {"left", 2, 7},
                {"l2", 3, 0}, {"r2", 3, 1}, {"l1", 3, 2}, {"r1", 3, 3}, {"t", 3, 4}, {"o", 3, 5}, {"x", 3, 6}, {"s", 3, 7}};
            for (const auto &k : kKeys)
                if (key == k.name) { if (k.byte == 2) b2 &= static_cast<uint8_t>(~(1u << k.bit)); else b3 &= static_cast<uint8_t>(~(1u << k.bit)); }
        }
        if (port == 0)
        {
            // buttons the override holds (mouse aiming: aim mode L2) also apply to scripted input, like in real play
            g_skriptPadRoh = static_cast<uint16_t>(~(b2 | (b3 << 8)));
            { const unsigned z = g_ps2xPadZusatz.load(std::memory_order_relaxed) | g_ps2xPadPuls.load(std::memory_order_relaxed); b2 &= static_cast<uint8_t>(~(z & 0xFFu)); b3 &= static_cast<uint8_t>(~((z >> 8) & 0xFFu)); }
            { const unsigned m = g_ps2xPadMaske.load(std::memory_order_relaxed); b2 |= static_cast<uint8_t>(m & 0xFFu); b3 |= static_cast<uint8_t>((m >> 8) & 0xFFu); }
            g_skriptRStickRoh[0] = rx; g_skriptRStickRoh[1] = ry;
            if (g_ps2xPadRStickAus.load(std::memory_order_relaxed)) rx = ry = 0x80;   // modern gamepad aiming turns the view itself
            { const unsigned rs = g_ps2xPadRStickSetzen.load(std::memory_order_relaxed); if (rs & 0x10000u) { rx = static_cast<uint8_t>(rs); ry = static_cast<uint8_t>(rs >> 8); } }   // like the live pad path (turret, zoomed stick)
            ps2_stubs::setPadOverrideState(static_cast<uint16_t>(b2 | (b3 << 8)), lx, ly, rx, ry);
            g_skriptPad = static_cast<uint16_t>(~(b2 | (b3 << 8))); g_skriptAx[0] = lx; g_skriptAx[1] = ly; g_skriptAx[2] = rx; g_skriptAx[3] = ry; g_skriptPadDa = true;
        }
        else
        {
            ::ps2xSetPadOverridePlayer(port, static_cast<uint16_t>(b2 | (b3 << 8)), lx, ly, rx, ry);
        }
    }
}

// ---- Online+: quick bot match ----
// The Online+ hub (bridge option 18) asks for a bot match: code = 1 + mode * 16 + level index. From the main menu
// (cursor on "Online+", where the hub was opened) we drive the game's own menus with the pad override:
// Arcade -> Arcade Custom -> pace Normal -> game mode -> level -> GO! -> character -> match against the bots of the
// recommended bot set. The real pad is blocked meanwhile and released afterwards.
namespace ts2feed {
    // Online+ killfeed + scoreboard. The game keeps one record per match participant (stride 0x2A0, heap):
    //   +0      u32 kills                      (found by RAM diffing in a bot match)
    //   -0xE8   pointer to the character object, its +0x18 = pointer into the character name table (0x5ECD8C -> strings)
    //   -0x20C  pointer to the participant's health struct (health +0x19C, max +0x1A0, same layout as the player's)
    // Kill counters going up name the killer, health dropping to 0 names the victim; both are paired within half a second.
    // Results go to the bridge as text: id 1 = feed line "killer\tvictim\tflags" (1 you killed, 2 you died, 4 suicide),
    // id 2 = scoreboard "name\tkills\tdeaths\tyou\n..." (twice a second).
    using ts2impact::ru; using ts2impact::rf;
    constexpr uint32_t kNamenTab = 0x005ECD8Cu, kNamenN = 154;
    // character name strings: in the game image in the 32 MB build (0x5EF900..), on the heap (0x2000000..) in the 128 MB build
    // (dumps j1991: "Ilsa Nadir" at 0x20251DF) - so any printable, terminated string of 2..40 characters counts
    bool istName(const uint8_t *r, uint32_t v)
    {
        if (v < 0x100000u || v >= PS2_RAM_SIZE - 64u) return false;
        if (!((r[v] >= 'A' && r[v] <= 'Z') || (r[v] >= 'a' && r[v] <= 'z'))) return false;
        for (uint32_t i = 1; i < 41u; ++i) { const uint8_t ch = r[v + i]; if (!ch) return i >= 2u; if (ch < 0x20 || ch >= 0x7F) return false; }
        return false;
    }
    bool istGesundheit(const uint8_t *r, uint32_t p)
    {
        p &= PS2_RAM_MASK; if (p < 0x100000u || p > (PS2_RAM_SIZE - 0x1000u)) return false;
        const float m = rf(r, p + 0x1A0), h = rf(r, p + 0x19C);
        return m >= 0.2f && m <= 500.0f && h >= -50.0f && h <= m + 0.01f;
    }
    struct Platz { uint32_t a; uint32_t kills; bool tot; int tode; uint64_t todSeit; std::string name; int su = 0, serie = 0, best = 0; };
    std::vector<Platz> plaetze; uint64_t naechsterScan = 0; uint32_t basis = 0;
    std::mutex letzteM; std::string letzte;   // last scoreboard text of the running match ("name\tkills\tdeaths\tyou\tsu\tstreak\tbest\n")
    // Results of the last match, best first: "1. Name 12  2. Name 8  3. ..." plus the longest streak (empty = no data)
    std::string ergebnis()
    {
        std::string t; { std::lock_guard<std::mutex> l(letzteM); t = letzte; letzte.clear(); }
        struct E { std::string n; int k = 0, d = 0, best = 0; }; std::vector<E> v;
        size_t a = 0; while (a < t.size()) { size_t e = t.find('\n', a); if (e == std::string::npos) e = t.size(); const std::string z = t.substr(a, e - a); a = e + 1;
            std::vector<std::string> f; size_t b = 0; while (b <= z.size()) { size_t c = z.find('\t', b); if (c == std::string::npos) c = z.size(); f.push_back(z.substr(b, c - b)); b = c + 1; }
            if (f.size() >= 3 && !f[0].empty()) { E x; x.n = f[0]; x.k = std::atoi(f[1].c_str()); x.d = std::atoi(f[2].c_str()); if (f.size() >= 7) x.best = std::atoi(f[6].c_str()); v.push_back(x); } }
        if (v.empty()) return "";
        std::stable_sort(v.begin(), v.end(), [](const E &x, const E &y) { return x.k != y.k ? x.k > y.k : x.d < y.d; });
        std::string r = "Results: ";
        for (size_t i = 0; i < v.size() && i < 4; ++i) r += std::to_string(i + 1) + ". " + v[i].n + " " + std::to_string(v[i].k) + (i + 1 < std::min<size_t>(v.size(), 4) ? "   " : "");
        const auto s = std::max_element(v.begin(), v.end(), [](const E &x, const E &y) { return x.best < y.best; });
        if (s->best >= 3) r += "   |   Best streak: " + s->n + " " + std::to_string(s->best);
        return r;
    }
    // Fallback for the player's own kills (TS2_FEED_EIGEN=0 = off): see g_ts2EigenKills.
    uint32_t eigenBasis = 0;
    const bool eigenAn = [] { const char *e = std::getenv("TS2_FEED_EIGEN"); return !(e && *e == '0'); }();
    uint32_t eigenKills(const Platz &p) { if (!eigenAn || !p.name.empty()) return p.kills; const uint32_t e = g_ts2EigenKills.load() - eigenBasis; return (e < 1000u && e > p.kills) ? e : p.kills; }
    std::string nameVon(const uint8_t *r, uint32_t a)
    {
        const uint32_t obj = ru(r, a - 0xE8u) & PS2_RAM_MASK;
        if (obj < 0x100000u || obj > (PS2_RAM_SIZE - 0x1000u)) return "";
        const uint32_t n = ru(r, obj + 0x18u);
        if (!istName(r, n)) return "";
        return std::string(reinterpret_cast<const char *>(r + n), strnlen(reinterpret_cast<const char *>(r + n), 40));
    }
    bool gueltig(const uint8_t *r, uint32_t a) { return ru(r, a) < 1000u && istGesundheit(r, ru(r, a - 0x20Cu)); }
    // The heap moved with the 128 MB build (19 Nov: it starts at 0x2000000), so the old fixed range 0x900000..0x1800000 found
    // nothing any more (j1990: "figures 0", no scoreboard, no killfeed). The whole RAM above the game image is searched now,
    // in slices of 4 MB per VBlank (a full pass takes half a second, no hitch).
    constexpr uint32_t kSuchVon = 0x00900000u, kSuchBis = PS2_RAM_SIZE - 0x00200000u, kSuchScheibe = 0x00400000u;
    uint32_t suchPos = kSuchVon;
    uint32_t meA = 0;   // kill counter address of the local player's record (0 = unknown)
    void suchen(const uint8_t *r, uint32_t von, uint32_t bis)
    {
        // The records sit in one array (stride 0x2A0) that also holds unused/other entries. Participants are the named
        // records (bots: character name) plus the human player's record (no name, field -0x200 = 32 or 2048) lying
        // between the first and the last named one (RAM dumps ts2_601 / ts2_620).
        plaetze.clear(); basis = 0;
        for (uint32_t a = von; a < bis; a += 4u)
        {
            if (ru(r, a) >= 1000u) continue;
            if (nameVon(r, a).empty() || !gueltig(r, a)) continue;
            uint32_t erster = a, letzter = a;
            for (int k = 1; k <= 16; ++k) { const uint32_t c = a - k * 0x2A0u; if (c < kSuchVon || !gueltig(r, c)) break; if (!nameVon(r, c).empty()) erster = c; }
            for (int k = 1; k <= 16; ++k) { const uint32_t c = a + k * 0x2A0u; if (c >= kSuchBis || !gueltig(r, c)) break; if (!nameVon(r, c).empty()) letzter = c; }
            // The local player's record: the player object points at it (+0x584 = record base = kill counter - 0x20C; dumps
            // j1991/j1993: bot match -> unnamed record after the last bot, online -> a named record of the same array).
            // Without that pointer the old rule decides (unnamed, field -0x200 = 32 or 2048, between the named ones).
            const uint32_t spO = ru(r, ts2impact::kSpielerZeiger) & PS2_RAM_MASK;
            const uint32_t meB = spO >= 0x100000u && spO < PS2_RAM_SIZE - 0x1000u ? ru(r, spO + 0x584u) & PS2_RAM_MASK : 0u;
            uint32_t me = meB ? meB + 0x20Cu : 0u;
            if (me && !(me + 17u * 0x2A0u >= erster && me <= letzter + 17u * 0x2A0u && (me > erster ? (me - erster) : (erster - me)) % 0x2A0u == 0u && gueltig(r, me))) me = 0;
            meA = me;
            if (me && me < erster) erster = me;
            if (me && me > letzter) letzter = me;
            bool spieler = false;
            for (uint32_t c = erster; c <= letzter; c += 0x2A0u)
            {
                const std::string n = nameVon(r, c);
                const uint32_t art = ru(r, c - 0x200u);
                if (me) { if (n.empty() && c != me) continue; }
                else if (n.empty() && (spieler || (art != 32u && art != 2048u))) continue;
                if (n.empty()) spieler = true;
                Platz p{c, ru(r, c), false, 0, 0, n};
                p.tot = rf(r, (ru(r, c - 0x20Cu) & PS2_RAM_MASK) + 0x19C) <= 0.0f;
                plaetze.push_back(p);
                if (plaetze.size() >= 16) break;
            }
            if (plaetze.size() >= 2) { basis = erster; return; }
            plaetze.clear();
            a = std::max(a, letzter);
        }
    }
    // Lobby match: the ways out of the level ("Main menu" on GAME OVER, "Quit" for a guest and in the pause menu) lead back
    // to the lobby, so their texts say so. The game's text pointer table (*(gp-12760)) gets our string for those entries
    // while the match runs; the old pointers come back afterwards (only where ours is still in place).
    void lobbyTexte(uint8_t *r, uint64_t t)
    {
        static std::vector<std::pair<uint32_t, uint32_t>> ersetzt;   // table slot address, old pointer
        if (t % 30u != 0u) return;
        constexpr uint32_t kNeu = 0x000F3FE0u;
        const bool an = ts2lobby::imMatch() && (ru(r, ts2impact::kSpielerZeiger) & PS2_RAM_MASK) != 0;
        if (an) { static const char kText[] = "Back to Lobby"; if (std::memcmp(r + kNeu, kText, sizeof kText) != 0) { std::memcpy(r + kNeu, kText, sizeof kText); static int n = 0; if (n < 5) { ++n; std::fprintf(stderr, "[lobby] exit text buffer was overwritten, written again (tick %llu)\n", (unsigned long long)t); } } }   // j2006: the labels were empty
        if (an && ersetzt.empty())
        {
            const uint32_t tab = ru(r, ts2G(0x31D8u)) & PS2_RAM_MASK;
            if (tab < 0x100000u || tab >= PS2_RAM_SIZE - 0x4000u) return;
            static const char kText[] = "Back to Lobby"; std::memcpy(r + kNeu, kText, sizeof kText);
            for (uint32_t i = 0; i < 4000u; ++i)
            {
                const uint32_t z = ru(r, tab + i * 4u);
                if (z < 0x100000u || z >= PS2_RAM_SIZE - 16u) continue;
                if (std::memcmp(r + z, "Main menu", 10) == 0 || std::memcmp(r + z, "Quit", 5) == 0) { ersetzt.push_back({tab + i * 4u, z}); std::memcpy(r + tab + i * 4u, &kNeu, 4); }
            }
            std::fprintf(stderr, "[lobby] %zu exit texts now say Back to Lobby\n", ersetzt.size());
            if (ersetzt.empty()) ersetzt.push_back({0u, 0u});   // nothing found: do not search again every half second
        }
        else if (!an && !ersetzt.empty())
        {
            for (const auto &e : ersetzt) if (e.first && ru(r, e.first) == kNeu) std::memcpy(r + e.first, &e.second, 4);
            ersetzt.clear();
        }
    }
    void tick(const uint8_t *r, uint64_t t)
    {
        if (!r) return;
        if (std::getenv("TS2_LOBBY_EXITTEXT")) lobbyTexte(const_cast<uint8_t *>(r), t);   // off: the rows came out empty (j2006/j2007), the game's own labels stay ("Main menu" / "Quit" lead back to the lobby)
        static const int envAn = [] { const char *e = std::getenv("TS2_IMPACT"); return (e && *e == '1') ? 1 : 0; }();
        static int an = 0; static uint64_t naechsteOpt = 0;
        if (t >= naechsteOpt) { an = ::ps2xGsBridgeOption(22, envAn); naechsteOpt = t + 60; }
        static const bool log = std::getenv("TS2_IMPACT_LOG") != nullptr;
        if (!an) { plaetze.clear(); return; }
        // Issue #49: the kill feed belongs to Arcade matches only. Game setup 0x4A9030 +0x4C = category
        // (measured 1 Dec: 3 = Arcade, 4 = Story, frontend levels 0/3/4). In Story the kill pairing has no participant
        // table and named the player's kills as "suicides".
        { uint32_t kat = 0; std::memcpy(&kat, r + ts2A(0x004A9030u) + 0x4Cu, 4); if (kat != 3u) { if (!plaetze.empty()) { plaetze.clear(); ::ps2xGsBridgeText(2, ""); } return; } }
        // the player must be in a level; otherwise forget the records (next match allocates new ones)
        const uint32_t spObj = ru(r, ts2impact::kSpielerZeiger) & PS2_RAM_MASK;
        if (!spObj) { if (!plaetze.empty()) { plaetze.clear(); ::ps2xGsBridgeText(2, ""); } return; }
        // only during a match: the player's own character must be valid
        // (a dead or respawning character briefly has no valid health pointer: that must not drop the records)
        bool kaputt = plaetze.empty();
        for (const auto &p : plaetze) if (ru(r, p.a) >= 1000u || (t % 60u == 0u && nameVon(r, p.a) != p.name)) { kaputt = true; break; }
        if (kaputt) { const uint32_t hs = ru(r, spObj + 0x1BC) & PS2_RAM_MASK; if (!hs || !istGesundheit(r, hs)) { if (!plaetze.empty()) { plaetze.clear(); ::ps2xGsBridgeText(2, ""); } return; } }
        if (kaputt)
        {
            (void)naechsterScan;
            { const uint32_t von = suchPos, bis = std::min(kSuchBis, suchPos + kSuchScheibe); suchPos = bis >= kSuchBis ? kSuchVon : bis; suchen(r, von, bis); }
            for (const auto &p : plaetze) if (p.name.empty()) eigenBasis = g_ts2EigenKills.load() - p.kills;   // own kills of this match = total - base
            if (log && !plaetze.empty()) { std::fprintf(stderr, "[feed] %zu participants at %08x:", plaetze.size(), basis); for (auto &p : plaetze) std::fprintf(stderr, " %s=%u", p.name.empty() ? "YOU" : p.name.c_str(), p.kills); std::fprintf(stderr, "\n"); }
            return;
        }
        // participants can still be spawning when the block is first found (names missing -> list cut short):
        // look again every 5 s and take a longer list, keeping the counters of known records
        static uint64_t naechsteNachsuche = 0; bool neueListe = false;
        if (t >= naechsteNachsuche)
        {
            naechsteNachsuche = t + 300;
            std::vector<Platz> alt; alt.swap(plaetze);
            { const uint32_t b0 = basis; suchen(r, b0 > kSuchVon + 0x4000u ? b0 - 0x4000u : kSuchVon, std::min(kSuchBis, b0 + 0x4000u)); if (plaetze.empty()) basis = b0; }   // the same array, around the known place
            if (plaetze.size() > alt.size())
            {
                for (auto &p : plaetze) for (const auto &q : alt) if (q.a == p.a) { p = q; p.name = nameVon(r, p.a); break; }
                neueListe = true;
                if (log) { std::fprintf(stderr, "[feed] now %zu participants:", plaetze.size()); for (auto &p : plaetze) std::fprintf(stderr, " %s", p.name.empty() ? "YOU" : p.name.c_str()); std::fprintf(stderr, "\n"); }
            }
            else plaetze.swap(alt);
        }
        // events of this frame
        struct Ev { int wer; uint64_t t; };
        static std::vector<Ev> killer, opfer;
        if (neueListe) { killer.clear(); opfer.clear(); }   // indices refer to the old list
        for (int i = 0; i < static_cast<int>(plaetze.size()); ++i)
        {
            Platz &p = plaetze[i];
            const uint32_t k = ru(r, p.a);
            if (k > p.kills && k - p.kills < 5) for (uint32_t n = p.kills; n < k; ++n) killer.push_back({i, t});
            p.kills = k;
            const uint32_t hp = ru(r, p.a - 0x20Cu);
            if (!istGesundheit(r, hp)) continue;   // between death and respawn: keep the last state
            const bool tot = rf(r, (hp & PS2_RAM_MASK) + 0x19C) <= 0.0f;
            if (tot && !p.tot) { opfer.push_back({i, t}); ++p.tode; }
            p.tot = tot;
        }
        auto nm = [](const Platz &p) { return p.name.empty() ? std::string("YOU") : p.name; };
        // pair: a victim with a killer seen within 30 ticks; a victim alone after 30 ticks = suicide / world
        while (!opfer.empty())
        {
            const Ev o = opfer.front();
            int kIdx = -1;
            for (size_t j = 0; j < killer.size(); ++j) if (killer[j].wer != o.wer && (killer[j].t + 90 >= o.t && o.t + 90 >= killer[j].t)) { kIdx = static_cast<int>(j); break; }
            if (kIdx < 0 && t < o.t + 90) break;   // wait for the counter (it can lag the death by about a second)
            // no counter moved: if the hit detection saw the player kill someone at that moment, the player is the killer
            if (kIdx < 0 && eigenAn && !plaetze[o.wer].name.empty())
                for (auto &kt : g_ts2EigenKillTick)
                {
                    const uint64_t e = kt.load();
                    if (!e || e + 90 < o.t || o.t + 90 < e) continue;
                    for (int i = 0; i < static_cast<int>(plaetze.size()); ++i) if (plaetze[i].name.empty()) { killer.push_back({i, e}); kIdx = static_cast<int>(killer.size()) - 1; break; }
                    if (kIdx >= 0) { kt.store(0); if (log) std::fprintf(stderr, "[feed] tick %llu own kill from the hit detection\n", (unsigned long long)t); }
                    break;
                }
            // no counter, no kill seen: a hit by the player within half a second before the death -> the player's kill
            if (kIdx < 0 && eigenAn && !plaetze[o.wer].name.empty())
                for (auto &ht : g_ts2EigenTrefferTick)
                {
                    const uint64_t e = ht.load();
                    if (!e || e > o.t + 10 || o.t > e + 30) continue;
                    for (int i = 0; i < static_cast<int>(plaetze.size()); ++i) if (plaetze[i].name.empty()) { killer.push_back({i, e}); kIdx = static_cast<int>(killer.size()) - 1; break; }
                    if (kIdx >= 0) { ht.store(0); g_ts2EigenKillTick[g_ts2EigenKills.fetch_add(1) & 7u].store(0); if (log) std::fprintf(stderr, "[feed] tick %llu own kill from a hit just before the death\n", (unsigned long long)t); }
                    break;
                }
            const Platz &v = plaetze[o.wer];
            std::string zeile; int fl = 0;
            if (kIdx >= 0) { Platz &k = plaetze[killer[kIdx].wer]; zeile = nm(k) + "\t" + nm(v); if (k.name.empty()) fl |= 1; ++k.serie; k.best = std::max(k.best, k.serie); killer.erase(killer.begin() + kIdx); }
            else { zeile = std::string("\t") + nm(v); fl |= 4; ++plaetze[o.wer].su; }
            plaetze[o.wer].serie = 0;
            if (v.name.empty()) fl |= 2;
            zeile += "\t" + std::to_string(fl);
            ::ps2xGsBridgeText(1, zeile.c_str());
            if (kIdx >= 0 || true) ts2melde::push(kIdx >= 0 || !(fl & 4) ? (zeile.substr(0, zeile.find('\t')) + "  >>  " + nm(v)) : (nm(v) + "  (suicide)"), 2);
            if (log) std::fprintf(stderr, "[feed] tick %llu %s\n", (unsigned long long)t, zeile.c_str());
            opfer.erase(opfer.begin());
        }
        // stale killer entries (victim not detected): still show the kill
        while (!killer.empty() && t > killer.front().t + 120)
        {
            const Platz &k = plaetze[killer.front().wer];
            const std::string zeile = nm(k) + "\t?\t" + std::to_string(k.name.empty() ? 1 : 0);
            ::ps2xGsBridgeText(1, zeile.c_str());
            if (log) std::fprintf(stderr, "[feed] tick %llu %s\n", (unsigned long long)t, zeile.c_str());
            killer.erase(killer.begin());
        }
        if (t % 30u == 0u)
        {
            std::string sb;
            for (const auto &p : plaetze)
            {
                bool ich = p.name.empty() || (meA && p.a == meA); std::string n = nm(p);
                { bool i2 = false; const std::string ln = ts2lobby::tafelName(p.name, i2); if (!ln.empty()) { n = ln; ich = i2; } }   // lobby match: the player's name; the lobby also knows who is local (the player pointer names slot 0 on a guest, j1994)
                sb += n + "\t" + std::to_string(eigenKills(p)) + "\t" + std::to_string(p.tode) + "\t" + (ich ? "1" : "0") + "\t" +
                                                std::to_string(p.su) + "\t" + std::to_string(p.serie) + "\t" + std::to_string(p.best) + "\n";
            }
            ::ps2xGsBridgeText(2, sb.c_str());
            if (!sb.empty()) { std::lock_guard<std::mutex> l(letzteM); letzte = sb; }   // results line in the lobby after the match
            if (t % 60u == 0u) ::ps2xGsBridgeText(6, ts2lobby::matchInfo().c_str());   // header of the scoreboard (older bridges ignore id 6)
        }
    }
}
std::atomic<bool> g_ts2CheatAmmo{false};
std::atomic<bool> g_ts2OnlineSitzung{false};   // ts2netz: connected to an online server (cheats stay off)
namespace ts2cheat {
    // Optional single-player helpers (launcher: Cheats; all off by default; bridge options 35..37, TS2_CHEAT="health,armor,ammo"
    // for test runs). They do what the well-known raw codes for this disc do, at the data instead of patching code:
    //  - health: code 2023FCA4/AC = "health := max" for the player (health struct *(player+0x1BC): health +0x19C, max +0x1A0)
    //  - armor:  code 203382FC/08 = "armor := max" (armor struct *(X+0x124): value +0x10, max +0x14; X = the player's health struct)
    //  - ammo:   code 202DBCA0 = the reserve ammo store in the reload function 0x2DBBD0 is skipped. Done by a wrapper around
    //            that function (registered at start-up): the reserve array (a0 + 0xA3C, one word per ammo type) is put back
    //            after the call. Weapon data: table 0x4C3818, 0x240 bytes per weapon (index = gun state +0x30; +0x10 ammo type).
    // Never in online matches (Online+ lobby/net play): only while no online session is active.
    using ts2impact::ru; using ts2impact::rf; using ts2impact::wf;
    inline void wu(uint8_t *r, uint32_t a, uint32_t v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); }
    void tick(uint8_t *r, uint64_t t)
    {
        if (!r) return;
        static const std::string env = [] { const char *e = std::getenv("TS2_CHEAT"); return std::string(e ? e : ""); }();
        static const bool log = std::getenv("TS2_CHEATLOG") != nullptr;
        static int h = 0, a = 0, m = 0;
        if (t % 30u == 0u)
        {
            h = ::ps2xGsBridgeOption(35, env.find("health") != std::string::npos ? 1 : 0);
            a = ::ps2xGsBridgeOption(36, env.find("armor") != std::string::npos ? 1 : 0);
            m = ::ps2xGsBridgeOption(37, env.find("ammo") != std::string::npos ? 1 : 0);
        }
        if (g_ts2OnlineSitzung.load(std::memory_order_relaxed)) { h = a = m = 0; }
        if (!m) g_ts2CheatAmmo.store(false, std::memory_order_relaxed);
        if (!h && !a && !m && !log) return;
        const uint32_t pb = ru(r, ts2impact::kSpielerZeiger) & PS2_RAM_MASK;
        if (pb < 0x100000u || pb > (PS2_RAM_SIZE - 0x2000u)) return;
        const uint32_t hs = ru(r, pb + 0x1BC) & PS2_RAM_MASK;
        if (hs < 0x100000u || hs > (PS2_RAM_SIZE - 0x1000u)) return;
        const float mx = rf(r, hs + 0x1A0), hp = rf(r, hs + 0x19C);
        const bool lebt = mx >= 0.2f && mx <= 500.f && hp > 0.f && hp <= mx + 0.01f;
        if (!lebt) { g_ts2CheatAmmo.store(false, std::memory_order_relaxed); return; }
        if (h && hp < mx) wf(r, hs + 0x19C, mx);
        const uint32_t as = ru(r, hs + 0x124) & PS2_RAM_MASK;
        const bool asOk = as >= 0x100000u && as < (PS2_RAM_SIZE - 0x1000u);
        if (a && asOk) { const float am = rf(r, as + 0x14), av = rf(r, as + 0x10); if (am > 0.f && am <= 500.f && av >= 0.f && av < am) wf(r, as + 0x10, am); }
        g_ts2CheatAmmo.store(m != 0, std::memory_order_relaxed);
        if (log && t % 120u == 0u)
            std::fprintf(stderr, "[cheat] t=%llu hp %.2f/%.2f armor %s %.2f/%.2f\n", (unsigned long long)t, hp, mx, asOk ? "ok" : "-", asOk ? rf(r, as + 0x10) : 0.f, asOk ? rf(r, as + 0x14) : 0.f);
    }
}
extern std::atomic<bool> g_ps2xAutoTurbo;   // gs_frontend.cpp: frame limiter off while set
namespace ts2botmatch
{
    // A step either presses a button, or ("select") presses down until the menu item with that text is highlighted.
    // Menu items: text pointer at +0x20, flags at +0x28 (0x100 = item, 0x10 = highlighted).
    struct Schritt { const char *taste; uint32_t warten; std::string text; };
    std::vector<Schritt> plan; size_t pos = 0; uint64_t naechster = 0, loslassen = 0, schrittStart = 0; bool aktiv = false;
    // Online lobby (arcade online): "sig" steps report progress (number in text) to the lobby, "wait" waits until the
    // lobby says go on (all guests are in the game) or 50 s passed
    std::atomic<int> g_planSignal{0}; std::atomic<bool> g_planWeiter{false};
    // direct start ("dx" steps, 29 Nov, user: start without the menu walk): the menu input hook 0x251AF0 calls the
    // handler of the item with that text itself (what X would do), without presses, fades or click sounds.
    // Text "#+n" = n rows below the current cursor, "@" = the item under the cursor.
    std::mutex g_dxM; std::string g_dxZiel; std::atomic<int> g_dxFertig{0};
    std::atomic<bool> g_koopTurbo{false};   // online story co-op: the boot menus after the restart run at full speed (29 Nov, user: co-op must start fast)
    std::atomic<uint32_t> g_dxGp{0};   // gp of the game thread (direct start log)
    std::atomic<int> g_dxArt{0};   // 0 = call the handler, 1 = put the cursor on the item and press X once the menu has faded in ("sx")
    // direct start: call the handler of the dx target if menu m has it (a0 = screen object obj, like the X press in 0x252310)
    bool dxVersuch(uint8_t *r, R5900Context *c, PS2Runtime *rt, uint32_t obj, uint32_t m, const char *wo)
    {
                                std::string ziel; { std::lock_guard<std::mutex> l(ts2botmatch::g_dxM); ziel = ts2botmatch::g_dxZiel; }
                                if (!ziel.empty())
                                {
                                    auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                                    
                                    const uint32_t n = m && m < PS2_RAM_SIZE - 0x400u ? q(m + 0x390) : 0u;
                                    int wahl = -1; uint32_t wit = 0;
                                    if (ziel[0] == '?')
                                    {   // "?text": only report that a menu with this row is on screen (the game name keyboard, j2685)
                                        uint32_t it = q(m + 0x38C) & PS2_RAM_MASK;
                                        for (uint32_t k = 0; k < n && k < 64 && it && it < PS2_RAM_SIZE - 0x100u; ++k, it = q(it + 0x4) & PS2_RAM_MASK)
                                        { const uint32_t tx = q(it + 0x20) & PS2_RAM_MASK;
                                          if (tx && tx < PS2_RAM_SIZE - 0x40u && std::strncmp(reinterpret_cast<const char *>(r + tx), ziel.c_str() + 1, 40) == 0)
                                          { { std::lock_guard<std::mutex> l(ts2botmatch::g_dxM); ts2botmatch::g_dxZiel.clear(); } ts2botmatch::g_dxFertig.fetch_add(1); return false; } }
                                        return false;
                                    }
                                    if (ziel.rfind("=w", 0) == 0)
                                    {   // "=w<width>": the item under the cursor of the menu with that width (rows without text: game list, character select)
                                        // "=w<width>[#row][>minrows]": a fixed row instead of the cursor, at least that many rows (direct online join)
                                        const size_t pr = ziel.find('#'), pm = ziel.find('>');
                                        const int zeile = pr != std::string::npos ? std::atoi(ziel.c_str() + pr + 1) : -1; const uint32_t mind = pm != std::string::npos ? uint32_t(std::atoi(ziel.c_str() + pm + 1)) : 0u;
                                        if (n > 0 && n < 256 && n > mind && q(m + 0x10) == uint32_t(std::atoi(ziel.c_str() + 2)) && (zeile < 0 || uint32_t(zeile) < n))
                                        { const uint32_t cur = zeile >= 0 ? uint32_t(zeile) : q(m + 0x398); uint32_t it = q(m + 0x38C) & PS2_RAM_MASK; for (uint32_t k = 0; k < cur && it; ++k) it = q(it + 0x4) & PS2_RAM_MASK; if (it) { wahl = int(cur); wit = it; } }
                                    }
                                    else if (n > 0 && n < 64)
                                    {
                                        const uint32_t cur = q(m + 0x398);
                                        int ziel_ix = -1;
                                        if (ziel == "@") ziel_ix = int(cur); else if (ziel.rfind("#+", 0) == 0) ziel_ix = int(cur) + std::atoi(ziel.c_str() + 2);
                                        uint32_t it = q(m + 0x38C) & PS2_RAM_MASK;
                                        for (uint32_t k = 0; k < n && it && it < PS2_RAM_SIZE - 0x100u; ++k, it = q(it + 0x4) & PS2_RAM_MASK)
                                        {
                                            bool treffer = int(k) == ziel_ix;
                                            if (ziel_ix < 0) { const uint32_t tx = q(it + 0x20) & PS2_RAM_MASK; treffer = tx && tx < PS2_RAM_SIZE - 0x40u && std::strncmp(reinterpret_cast<const char *>(r + tx), ziel.c_str(), 40) == 0; }
                                            if (treffer) { wahl = int(k); wit = it; break; }
                                        }
                                    }
                                    const uint32_t h = wit ? q(wit + 0x30) : 0u;
                                    if (wahl < 0 && n > 0 && n < 64)
                                    {   // not here: list this menu's rows once (log)
                                        static std::set<uint64_t> gezeigt; const uint64_t key = (uint64_t(m) << 8) | n;
                                        if (gezeigt.size() < 24 && gezeigt.insert(key).second)
                                        {
                                            std::string z; uint32_t it = q(m + 0x38C) & PS2_RAM_MASK;
                                            for (uint32_t k = 0; k < n && k < 20 && it && it < PS2_RAM_SIZE - 0x100u; ++k, it = q(it + 0x4) & PS2_RAM_MASK)
                                            { const uint32_t tx = q(it + 0x20) & PS2_RAM_MASK; z += "'"; if (tx && tx < PS2_RAM_SIZE - 0x40u) z.append(reinterpret_cast<const char *>(r + tx), strnlen(reinterpret_cast<const char *>(r + tx), 24)); { char hb[16]; std::snprintf(hb, sizeof hb, "'/%x ", q(it + 0x30)); z += hb; } }
                                            std::fprintf(stderr, "[Online+] direct: '%s' not in menu %06x (cursor %u): %s\n", ziel.c_str(), m, q(m + 0x398), z.c_str());
                                        }
                                    }
                                    if (wahl >= 0 && h && (q(wit + 0x28) & 9u) == 0u && g_dxArt.load() == 1)
                                    {   // "sx": cursor straight onto the item, the plan presses X (the game's own path; X only counts while +0x3AC < 0.5, the menu is ready)
                                        float f = 0.f; std::memcpy(&f, r + ((m + 0x3ACu) & PS2_RAM_MASK), 4);
                                        if (!(q(obj + 8) & 0x10u) || f < 0.5f)   // 0x2522e0..0x252308: with screen flag 0x10 the X path only calls the handler while +0x3AC < 0.5
                                        {
                                            { std::lock_guard<std::mutex> l(ts2botmatch::g_dxM); ts2botmatch::g_dxZiel.clear(); }
                                            const uint32_t w = uint32_t(wahl); std::memcpy(r + ((m + 0x398) & PS2_RAM_MASK), &w, 4);
                                            std::fprintf(stderr, "[Online+] direct press (%s): menu %06x row %d\n", wo, m, wahl);
                                            ts2botmatch::g_dxFertig.fetch_add(1);
                                        }
                                        return false;
                                    }
                                    if (wahl >= 0 && h && (q(wit + 0x28) & 9u) == 0u)
                                    {
                                        PS2Runtime::RecompiledFunction hf = rt->lookupFunction(h);
                                        if (hf)
                                        {
                                            { std::lock_guard<std::mutex> l(ts2botmatch::g_dxM); ts2botmatch::g_dxZiel.clear(); }
                                            const uint32_t w = uint32_t(wahl); std::memcpy(r + ((m + 0x398) & PS2_RAM_MASK), &w, 4);
                                            std::fprintf(stderr, "[Online+] direct (%s): menu %06x row %d handler %06x\n", wo, m, wahl, h);
                                            ts2botmatch::g_dxFertig.fetch_add(1);   // counted on entry: Join Game's network start can block the game thread for seconds
                                            const R5900Context save = *c;
                                            SET_GPR_U32(c, 4, obj); SET_GPR_U32(c, 31, 0x00252318u); c->pc = h; hf(r, c, rt);
                                            { const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK; const uint32_t so = q(ts2G(0x2A68u)) & PS2_RAM_MASK; g_dxGp.store(gp);
  std::fprintf(stderr, "[Online+] direct: handler %06x returned (pc %x, net %u, screen obj %x desc %x, stack %u)\n", h, c->pc, q(0x01FB4EDCu), so, so ? q(so + 4) : 0u, q(ts2G(0x1200u))); }
                                            *c = save;
                                            return true;
                                        }
                                    }
                                }
        return false;
    }
    uint64_t letzteAbfrage = 0; int druecke = 0; const char *halten = "";
    uint32_t bildVorher = 0; bool bildWarten = false;   // fixed waits end early once the screen switched
    // all copies of the text in the game's string area (menus may use different copies)
    const std::vector<uint32_t> &textAdressen(const uint8_t *r, const std::string &t)
    {
        static std::map<std::string, std::vector<uint32_t>> cache;
        if (auto it = cache.find(t); it != cache.end() && !it->second.empty()) return it->second;
        std::vector<uint32_t> v;
        const std::string such = std::string(1, '\0') + t + std::string(1, '\0');
        const char *b = reinterpret_cast<const char *>(r + 0x400000u); const char *e = b + 0x400000u;
        for (const char *f = b; (f = std::search(f, e, such.begin(), such.end())) != e; ++f) v.push_back(static_cast<uint32_t>(0x400000u + (f - b) + 1));
        // our own menu texts (Online+ entry and its items) live in the unused RAM at 0xF0000..0xF8000
        const char *b2 = reinterpret_cast<const char *>(r + 0x000EFFFFu); const char *e2 = reinterpret_cast<const char *>(r + 0x000F8000u);
        for (const char *f = b2; (f = std::search(f, e2, such.begin(), such.end())) != e2; ++f) v.push_back(static_cast<uint32_t>(0x000EFFFFu + (f - b2) + 1));
        static const std::vector<uint32_t> leer;
        if (v.empty()) return leer;   // not cached while empty: the texts appear when their menu is built
        return cache[t] = v;
    }
    // the same through the ring of created menu items (text compared directly): -1 / 0 / 1 as below
    // only the newest items: older ones may belong to menus that are gone (their memory still holds the old text)
    int zustandRing(const uint8_t *r, const std::string &text, unsigned neueste = 40)
    {
        int z = -1;
        if (text == "Multiplayer" && g_onlinePlusItem && g_onlinePlusItem < PS2_RAM_SIZE - 0x40u)
        {
            uint32_t tp, fl; std::memcpy(&tp, r + g_onlinePlusItem + 0x20, 4); std::memcpy(&fl, r + g_onlinePlusItem + 0x28, 4); tp &= PS2_RAM_MASK;
            if (tp < PS2_RAM_SIZE - 16u && std::strncmp(reinterpret_cast<const char *>(r + tp), "Multiplayer", 12) == 0 && (fl & 0x100u)) return (fl & 0x10u) ? 1 : 0;
        }
        const unsigned n = std::min({g_menuItemN.load(), 256u, neueste}), ende = g_menuItemN.load();
        for (unsigned i = 0; i < n; ++i)
        {
            const uint32_t it = g_menuItemRing[(ende - 1u - i) % 256u];
            if (it < 0x100000u || it >= PS2_RAM_SIZE - 0x40u) continue;
            uint32_t tp, fl; std::memcpy(&tp, r + it + 0x20, 4); std::memcpy(&fl, r + it + 0x28, 4); tp &= PS2_RAM_MASK;
            if (tp < 0x1000u || tp >= PS2_RAM_SIZE - 64u || !(fl & 0x100u) || (fl & ~0xFFFu)) continue;
            if (std::strncmp(reinterpret_cast<const char *>(r + tp), text.c_str(), text.size() + 1) != 0) continue;
            if (fl & 0x10u) return 1;
            z = 0;
        }
        return z;
    }
    // -1 = no such item on screen (yet), 0 = there but not highlighted, 1 = highlighted
    int zustand(const uint8_t *r, const std::vector<uint32_t> &texte, bool debug)
    {
        if (texte.empty()) return -1;
        int z = -1;
        for (uint32_t a = 0x00600000u; a < 0x01FF0000u; a += 4)
        {
            uint32_t v; std::memcpy(&v, r + a, 4);
            if (std::find(texte.begin(), texte.end(), v) == texte.end()) continue;
            uint32_t fl; std::memcpy(&fl, r + a + 8, 4);   // base + 0x28 = (a - 0x20) + 0x28
            if (debug) std::fprintf(stderr, "[Online+] candidate %08x -> text %08x flags(+8) %08x\n", a, v, fl);
            if (!(fl & 0x100u) || (fl & ~0xFFFu)) continue;
            if (fl & 0x10u) return 1;
            z = 0;
        }
        return z;
    }
    void starten(uint64_t t, int code)
    {
        static const char *kModi[] = {"Deathmatch", "Team Deathmatch", "Capture the Bag"};
        static const char *kKarten[] = {"Mexican Mission", "Ice Station", "Hospital", "Training Ground", "Aztec", "Scrapyard", "Nightclub", "Hangar",
                                        "Robot Factory", "Ufopia", "Chinese", "Chasm", "Streets", "Compound", "Site", "Circus"};
        static const char *kKartenCtb[] = {"Mexican Mission", "Ice Station", "Training Ground", "Hangar", "Streets"};
        static const char *kSets[] = {"Recommended", "Misfits", "Freaks", "The Living Dead", "Lovely Ladies", "Military", "Classic", "Leads", "Sidekicks"};
        // code = 1 + (set * 3 + mode) * 16 + level
        const int modus = ((code - 1) >> 4) % 3, level = (code - 1) & 15, set = std::min(((code - 1) >> 4) / 3, 8);
        plan.clear();
        plan.push_back({"", 45, ""});                                       // hub closes, game resumes
        for (int i = 0; i < 4; ++i) plan.push_back({"up", 18, ""});         // main menu: Online+ -> Arcade
        plan.push_back({"sel", 0, "Arcade"});                              // check it (coming back from the hub an extra press can slip in)
        plan.push_back({"x", 115, ""});                                    // -> Arcade Type (wait for the screen)
        plan.push_back({"sel", 0, "Arcade Custom"}); plan.push_back({"x", 115, ""});
        plan.push_back({"sel", 0, "Normal"}); plan.push_back({"x", 125, ""});
        // mode cards and level pictures are not plain menu items: those lists open at the top, so count instead
        for (int i = 0; i < modus; ++i) plan.push_back({"down", 25, ""});
        plan.push_back({"x", 125, ""});
        for (int i = 0; i < level; ++i) plan.push_back({"down", 24, ""});
        plan.push_back({"x", 125, ""});                                    // -> options (cursor on GO!)
        if (set > 0)
        {
            // Bot Set (one up from GO!) -> Setup Bots, the preset selector at the top: right = next preset, triangle = back
            plan.push_back({"up", 25, ""}); plan.push_back({"x", 110, ""});
            for (int i = 0; i < set; ++i) plan.push_back({"right", 25, ""});
            plan.push_back({"tri", 110, ""}); plan.push_back({"down", 25, ""});
        }
        plan.push_back({"x", 125, ""});                                    // GO! -> character
        for (int i = 0; i < 3; ++i) plan.push_back({"x", 90, ""});         // character -> match (a press during a transition is lost)
        pos = 0; naechster = t; aktiv = true; druecke = 0; halten = "";
        std::fprintf(stderr, "[Online+] bot match: %s on %s, bots %s (%zu steps)\n", kModi[modus], modus == 2 ? kKartenCtb[level % 5] : kKarten[level], kSets[set], plan.size());
    }
    // from the lobby thread: handed over to the VBlank thread, which owns plan/pos
    std::mutex g_neuM; std::vector<Schritt> g_neuPlan; std::atomic<bool> g_neuDa{false};
    // 1.4.5: online plans (lobby host and guest) never run in turbo (Steam Deck lobby: with turbo the fixed waits passed
    // faster than real time, the guest's presses landed on screens still waiting on the network and he never got in)
    std::atomic<bool> g_planOnline{false};
    void planStarten(std::vector<Schritt> p, bool online = false)
    {
        { std::lock_guard<std::mutex> l(g_neuM); g_neuPlan = std::move(p); }
        g_planOnline.store(online); g_planWeiter.store(false); g_neuDa.store(true); aktiv = true;
    }
    void tick(const uint8_t *r, uint64_t t)
    {
        // TS2_BOTMATCH="tick:code" (test runs): start the macro at that VBlank without the hub
        static const std::pair<uint64_t, int> testStart = [] { const char *e = std::getenv("TS2_BOTMATCH"); unsigned long long tt = 0; int c = 0;
            if (e && std::sscanf(e, "%llu:%d", &tt, &c) == 2) return std::make_pair(static_cast<uint64_t>(tt), c); return std::make_pair(uint64_t(0), 0); }();
        if (!aktiv && testStart.second > 0 && t == testStart.first) starten(t, testStart.second);
        if (r && t % 30u == 0u) g_hauptmenue.store(zustandRing(r, "MapMaker", 6) >= 0);
        // research (TS2_PROFILSUCHE=<tick>): where the profile names live in RAM (online nickname = the player's profile name)
        if (r) { static const uint64_t ps = [] { const char *e = std::getenv("TS2_PROFILSUCHE"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
            if (ps && t == ps)
            {
                const char *namen[] = {"TS2!", "Cortez", "Zyx"}; 
                for (const char *nm : namen)
                {
                    const std::string such = std::string(nm) + std::string(1, '\0'); int n = 0;
                    const char *b = reinterpret_cast<const char *>(r + 0x100000u), *e = reinterpret_cast<const char *>(r + PS2_RAM_SIZE - 0x100u);
                    for (const char *f = b; n < 40 && (f = std::search(f, e, such.begin(), such.end() - (nm[3] == '!' ? 1 : 0))) != e; ++f)
                    {
                        const uint32_t a0 = uint32_t(0x100000u + (f - b)); char z[200]; int k = 0;
                        for (int i = -16; i < 112 && k < 190; ++i) { const char ch = f[i]; z[k++] = (ch >= 32 && ch < 127) ? ch : '.'; }
                        z[k] = 0; std::fprintf(stderr, "[profilsuche] %s at %08x: %s\n", nm, a0, z); ++n;
                    }
                }
            } }
        if (g_neuDa.exchange(false))
        {
            { std::lock_guard<std::mutex> l(g_neuM); plan = std::move(g_neuPlan); }
            pos = 0; naechster = t + 2; aktiv = true; druecke = 0; halten = ""; schrittStart = 0;
            std::fprintf(stderr, "[Online+] lobby plan started (%zu steps)\n", plan.size());
        }
        if (!aktiv && t - letzteAbfrage >= 10) { letzteAbfrage = t; const int code = ::ps2xGsBridgeOption(18, 0); if (code > 0) starten(t, code); }
        // Lobby plans run behind the loading screen at full speed (29 Nov, user: the menu walk took ages and was noisy).
        // Not while waiting for the other PCs or for a network search (steps with long waits): those timeouts count VBlanks.
        {
            static const bool turboAn = [] { const char *e = std::getenv("TS2_PLAN_TURBO"); return !(e && *e == '0'); }();
            bool turbo = false;
            // the step whose wait is running (after a press the plan waits on that step's time), else the next one
            // polling steps (wait, sel, home) stay on their position while they poll
            const bool pollt = pos < plan.size() && (std::string(plan[pos].taste) == "wait" || std::string(plan[pos].taste) == "sel" || std::string(plan[pos].taste) == "home" || std::string(plan[pos].taste) == "dx" || std::string(plan[pos].taste) == "sx" || std::string(plan[pos].taste) == "netz");
            const size_t ix = (!pollt && t < naechster && pos > 0) ? pos - 1 : pos;
            if (turboAn && aktiv && r && !g_planOnline.load() && ts2fig::ladeAb.load() != 0 && ix < plan.size())
            { const Schritt &s0 = plan[ix]; const std::string k = s0.taste; turbo = k != "wait" && k != "" && s0.warten <= 300u && !(k == "sx" && s0.text.rfind("=w", 0) == 0); }   // "=w" screens wait on the network (game list, joining): real time
            static const bool koopTurboAn = [] { const char *e = std::getenv("TS2_KOOP_TURBO"); return e && *e == '1'; }();   // 1.4.5: no turbo while online
            turbo = turbo || (koopTurboAn && g_koopTurbo.load(std::memory_order_relaxed));
            if (g_ps2xAutoTurbo.load(std::memory_order_relaxed) != turbo) { g_ps2xAutoTurbo.store(turbo, std::memory_order_relaxed); static int n = 0; if (n++ < 40) std::fprintf(stderr, "[Online+] plan turbo %s (step %zu)\n", turbo ? "on" : "off", pos); }
        }
        if (r) { static const bool nl = std::getenv("TS2_NETZLOG") != nullptr; static uint32_t alt = 0xFFFFFFFFu;
            if (nl) { uint32_t v; std::memcpy(&v, r + 0x01FB4EDCu, 4); uint32_t g; std::memcpy(&g, r + 0x01FB4EE0u, 4);
                if (v != alt) { alt = v; std::fprintf(stderr, "[netzlog] tick %llu state %u (+4 %u) screen %x plan %d/%zu\n", (unsigned long long)t, v, g, ts2fig::screen.load(), aktiv ? 1 : 0, pos); }
                static uint32_t altDesc = 0; const uint32_t gp = g_dxGp.load();
                if (gp) { uint32_t so; std::memcpy(&so, r + ((ts2G(0x2A68u)) & PS2_RAM_MASK), 4); so &= PS2_RAM_MASK; uint32_t d = 0; if (so && so < PS2_RAM_SIZE - 8u) std::memcpy(&d, r + so + 4, 4);
                    if (d != altDesc) { altDesc = d; std::fprintf(stderr, "[netzlog] tick %llu current screen obj %x desc %x\n", (unsigned long long)t, so, d); } } } }
        if (!aktiv || !r) return;
        if (t >= naechster)
        {
            halten = "";
            if (pos >= plan.size()) { aktiv = false; ps2_stubs::clearPadOverrideState(); std::fprintf(stderr, "[Online+] bot match: menus done\n"); return; }
            Schritt &s = plan[pos];
            if (std::string(s.taste) == "sig") { g_planSignal.store(std::atoi(s.text.c_str())); ++pos; naechster = t + 2; std::fprintf(stderr, "[Online+] lobby plan: signal %s\n", s.text.c_str()); }
            else if (std::string(s.taste) == "home")
            {
                // back to the main menu from wherever the player is: triangle until the main menu items are on screen
                if (schrittStart == 0) schrittStart = t;
                const int z = zustandRing(r, "MapMaker", 6);   // only the newest menu (the lobby screen keeps a hidden 3-item box)
                if (z >= 0) { std::fprintf(stderr, "[Online+] lobby plan: main menu reached (%d presses)\n", druecke); ++pos; druecke = 0; schrittStart = 0; naechster = t + 40; }
                else if (druecke < 6) { halten = "tri"; loslassen = t + 6; naechster = t + 100; ++druecke; }
                else { std::fprintf(stderr, "[Online+] lobby plan: main menu not reached - stopped\n"); aktiv = false; ps2_stubs::clearPadOverrideState(); return; }
            }
            else if (std::string(s.taste) == "wait")
            {
                if (schrittStart == 0) schrittStart = t;
                if (g_planWeiter.load() || t - schrittStart > 3000) { std::fprintf(stderr, "[Online+] lobby plan: go on (%s)\n", g_planWeiter.load() ? "everyone in" : "timeout"); ++pos; schrittStart = 0; naechster = t + 30; }
                else naechster = t + 10;
            }
            else if (std::string(s.taste) == "netz")
            {   // direct start: the Network screen brings the network up first (0x1FB4EDC == 11 = ready; Start/Join Game do nothing before)
                if (schrittStart == 0) schrittStart = t;
                uint32_t v = 0; std::memcpy(&v, r + 0x01FB4EDCu, 4);
                if (v == 11u || t - schrittStart > 400) { std::fprintf(stderr, "[Online+] direct: network %s after %llu ticks (state %u)\n", v == 11u ? "ready" : "NOT ready", (unsigned long long)(t - schrittStart), v); ++pos; schrittStart = 0; naechster = t + 2; }
                else naechster = t + 2;
            }
            else if (std::string(s.taste) == "sx")
            {
                static int s_sxStand = 0;
                if (schrittStart == 0) { schrittStart = t; s_sxStand = g_dxFertig.load(); g_dxArt.store(1); std::lock_guard<std::mutex> l(g_dxM); g_dxZiel = s.text; }
                if (g_dxFertig.load() != s_sxStand) { std::fprintf(stderr, "[Online+] direct press: '%s' (%llu ticks)\n", s.text.c_str(), (unsigned long long)(t - schrittStart)); ++pos; schrittStart = 0; halten = "x"; loslassen = t + 6; naechster = t + 6 + s.warten; }
                else if (t - schrittStart > 1800)   // 30 s game time: the joining screens wait on the network
                { { std::lock_guard<std::mutex> l(g_dxM); g_dxZiel.clear(); } std::fprintf(stderr, "[Online+] direct press: '%s' not found - stopped\n", s.text.c_str()); aktiv = false; ps2_stubs::clearPadOverrideState(); return; }
                else naechster = t + 2;
            }
            else if (std::string(s.taste) == "dx")
            {
                static int s_dxStand = 0;
                if (schrittStart == 0) { schrittStart = t; s_dxStand = g_dxFertig.load(); g_dxArt.store(0); std::lock_guard<std::mutex> l(g_dxM); g_dxZiel = s.text; }
                if (g_dxFertig.load() != s_dxStand) { std::fprintf(stderr, "[Online+] direct: '%s' (%llu ticks)\n", s.text.c_str(), (unsigned long long)(t - schrittStart)); ++pos; schrittStart = 0; naechster = t + std::max<uint32_t>(s.warten, 4u); }
                else if (t - schrittStart > 600)
                { { std::lock_guard<std::mutex> l(g_dxM); g_dxZiel.clear(); } std::fprintf(stderr, "[Online+] direct: '%s' not found - stopped\n", s.text.c_str()); aktiv = false; ps2_stubs::clearPadOverrideState(); return; }
                else naechster = t + 2;
            }
            else if (std::string(s.taste) == "da")
            {   // wait until a menu with that text is on screen (direct online start: the game name box, j2684)
                if (schrittStart == 0) schrittStart = t;
                static int s_daStand = 0;
                if (t == schrittStart) { s_daStand = g_dxFertig.load(); std::lock_guard<std::mutex> l(g_dxM); g_dxZiel = "?" + s.text; }
                if (g_dxFertig.load() != s_daStand) { std::fprintf(stderr, "[Online+] lobby plan: '%s' on screen (%llu ticks)\n", s.text.c_str(), (unsigned long long)(t - schrittStart)); ++pos; schrittStart = 0; naechster = t + 2; }
                else if (t - schrittStart > 1800) { std::fprintf(stderr, "[Online+] lobby plan: '%s' never came - stopped\n", s.text.c_str()); aktiv = false; ps2_stubs::clearPadOverrideState(); return; }
                else naechster = t + 4;
            }
            else if (std::string(s.taste) == "sel")
            {
                if (druecke == 0 && schrittStart == 0) schrittStart = t;
                int z = zustand(r, textAdressen(r, s.text), false);
                if (z < 0) z = zustandRing(r, s.text);   // texts outside the string area (menus built at run time)
                if (z < 0) z = zustandRing(r, s.text, 256);   // menus built long ago (the main menu's Online+ entry; the 128 MB heap lies above the scanned range)
                if (z == 1) { std::fprintf(stderr, "[Online+] bot match: '%s' selected (%d presses)\n", s.text.c_str(), druecke); ++pos; druecke = 0; schrittStart = 0; naechster = t + 12; }
                else if (z == 0 && druecke < 24) { halten = "down"; loslassen = t + 6; naechster = t + 26; ++druecke; }
                else if (t - schrittStart > 420 || druecke >= 24)
                { std::fprintf(stderr, "[Online+] bot match: '%s' not found - stopped (%zu copies)\n", s.text.c_str(), textAdressen(r, s.text).size()); (void)zustand(r, textAdressen(r, s.text), true); aktiv = false; ps2_stubs::clearPadOverrideState(); return; }
                else naechster = t + 10;   // list not on screen yet (transition)
            }
            else
            {
                halten = s.taste; loslassen = t + 6; naechster = t + 6 + s.warten; ++pos;
                // a press that opens the next screen: go on 80 VBlanks after the switch instead of the full fixed wait
                // not on the way into the Join Game list: its search needs the full time before the next press picks a game
                const bool joinListe = pos >= 2 && std::string(plan[pos - 2].taste) == "sel" && plan[pos - 2].text == "Join Game";
                static const bool frueh = [] { const char *e = std::getenv("TS2_PLAN_FRUEH"); return e && *e == '1'; }();   // j2073: saves ~1 s, but a menu in its fade-in drops the next press - off
                if (frueh && std::string(s.taste) == "x" && s.warten >= 100u && !joinListe) { bildVorher = ts2fig::screen.load(); bildWarten = true; }
            }
        }
        if (bildWarten && t < naechster && ts2fig::screen.load() != bildVorher) { bildWarten = false; naechster = std::min<uint64_t>(naechster, t + 80); }   // j2073: 30 was too short, the new menu ignored the next press during its fade-in
        if (t >= naechster) bildWarten = false;
        uint8_t b2 = 0xFF, b3 = 0xFF;
        if (t < loslassen && halten[0])
        {
            const std::string k = halten;
            if (k == "up") b2 &= ~(1u << 4); else if (k == "down") b2 &= ~(1u << 6); else if (k == "right") b2 &= ~(1u << 5); else if (k == "left") b2 &= ~(1u << 7);
            else if (k == "start") b2 &= ~(1u << 3);
            else if (k == "x") b3 &= ~(1u << 6); else if (k == "tri") b3 &= ~(1u << 4);
        }
        ps2_stubs::setPadOverrideState(static_cast<uint16_t>(b2 | (b3 << 8)), 0x80, 0x80, 0x80, 0x80);
    }
}

namespace
{
// Issue #13 (controller, original PS2 aiming): while zoomed (camera field of view +0x324 below 60) the right stick
// deflection beyond the dead zone is scaled by tan(fov/2)/tan(30), times the zoom sensitivity (option 6, 50 = 1x).
// Runs after the mouse layer (which clears the right-stick override when the mouse is not captured). Modern gamepad
// aiming and turrets are left alone. TS2_PADZOOM=0 = off, TS2_PADZOOMLOG=1 logs.
void ts2PadZoomTick(uint8_t *rdram, uint64_t t)
{
    {   // issue #21: tell the bridge's HUD squeeze when the player looks through a scope (aim mode + zoomed field of view)
        uint32_t cam = 0; std::memcpy(&cam, rdram + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK; float fv = 0.f;
        if (cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&fv, rdram + cam + 0x324, 4);
        uint32_t pl = 0; std::memcpy(&pl, rdram + 0x0059DC0Cu, 4); pl &= PS2_RAM_MASK; uint32_t st = 0;
        if (pl >= 0x100000u && pl < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&st, rdram + pl + 0x0C, 4);
        g_ps2xZoomZiel.store((st & 2u) && fv > 1.f && fv < 59.5f, std::memory_order_relaxed);
    }
    static const bool aus = [] { const char *e = std::getenv("TS2_PADZOOM"); return e && *e == '0'; }();
    static bool gesetzt = false;
    auto loesen = [&] { if (gesetzt) { g_ps2xPadRStickSetzen.store(0u, std::memory_order_relaxed); gesetzt = false; } };
    if (aus || ::ps2xGsBridgeOption(32, 0) != 0) { loesen(); return; }
    const unsigned rs = g_ps2xPadRStickSetzen.load(std::memory_order_relaxed);
    if ((rs & 0x10000u) && !gesetzt) return;   // turret: the mouse layer steers the stick
    uint32_t cam = 0; std::memcpy(&cam, rdram + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK;
    float fov = 0.f; if (cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&fov, rdram + cam + 0x324, 4);
    // Only in aim mode (player +0x0C bit 1): the FOV setting (option 38) can also lower the field of view outside zoom.
    { uint32_t pl = 0; std::memcpy(&pl, rdram + 0x0059DC0Cu, 4); pl &= PS2_RAM_MASK; uint32_t st = 0;
      if (pl >= 0x100000u && pl < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&st, rdram + pl + 0x0C, 4);
      if (!(st & 2u)) { loesen(); return; } }
    static const float testFov = [] { const char *e = std::getenv("TS2_PADZOOM_TESTFOV"); return e ? static_cast<float>(std::atof(e)) : 0.f; }();   // tests only
    if (testFov > 0.f) fov = testFov;
    if (!(fov > 1.f && fov < 59.5f)) { loesen(); return; }
    const float f = std::clamp(std::tan(fov * 0.008726646f) / std::tan(60.f * 0.008726646f) * (static_cast<float>(::ps2xGsBridgeOption(6, 50)) / 50.f), 0.1f, 1.f);
    const unsigned a = g_skriptPadDa ? (static_cast<unsigned>(g_skriptRStickRoh[0]) << 16 | static_cast<unsigned>(g_skriptRStickRoh[1]) << 24) : g_ps2xPadAchsenRoh.load(std::memory_order_relaxed);
    // Issue #21 (sniper / crossbow could not pan while zoomed, 1.3.3): with the scope's small field of view the factor went down to
    // 0.1 and a full stick came out as 24 + 103 * 0.1 = 34, inside the game's own stick dead zone -> no movement at all. Now the
    // scaled part starts at the game's dead zone (TS2_PADZOOM_DZ, default 40) and the factor never drops below 0.3: slower, never stuck.
    static const int gameDz = [] { const char *e = std::getenv("TS2_PADZOOM_DZ"); return e ? std::clamp(std::atoi(e), 0, 100) : 40; }();
    const float fz = std::max(f, 0.3f);
    // j2130: the scaled stick moves the scope's crosshair slower, but the view itself only turns once the crosshair is pushed to the
    // edge with a strong stick - a full push came out at half strength and the view never turned. The outer 15 % of the stick now
    // ramp up to the full value: small pushes = fine aiming (#13), a full push turns the view like the original.
    auto skal = [&](int v) { const int d = v - 128, dz = 24; if (std::abs(d) <= dz) return v; const float teil = std::min(static_cast<float>(std::abs(d) - dz) / static_cast<float>(127 - dz), 1.f);
        static const bool kurve = [] { const char *e = std::getenv("TS2_PADZOOM_KURVE"); return !(e && *e == '0'); }();
        float m;
        if (kurve)
        {   // 0..90 % of the stick: curve (power 2 in scopes, 1.5 for light zoom); from 90 %: the edge, the view turns
            const float pw = fz < 0.5f ? 2.f : 1.5f, x = std::min(teil / 0.9f, 1.f);
            m = static_cast<float>(gameDz) + std::pow(x, pw) * static_cast<float>(127 - gameDz);
        }
        else
        {
            constexpr float kRand = 0.85f;
            m = static_cast<float>(gameDz) + std::min(teil, kRand) * static_cast<float>(127 - gameDz) * fz;
            if (teil > kRand) { const float a0 = m, w = (teil - kRand) / (1.f - kRand); m = a0 + (127.f - a0) * w; }
        }
        const float n = (d > 0 ? 1.f : -1.f) * m; return std::clamp(128 + static_cast<int>(std::lround(n)), 0, 255); };
    int rx = skal(static_cast<int>((a >> 16) & 0xFFu)), ry = skal(static_cast<int>((a >> 24) & 0xFFu));
    // issue #41 (1.4.4): the curve above works per axis, so a diagonal push lost its smaller axis (power curve plus the game's
    // own per-axis dead zone): in the scope the stick snapped between x and y. Now the dead zone and the curve act on the stick's
    // length, the direction is kept, and each axis gets the game's dead zone added in front so the game sees the same angle.
    // TS2_PADZOOM_RADIAL=0 = per-axis rule.
    {
        static const bool radial = [] { const char *e = std::getenv("TS2_PADZOOM_RADIAL"); return !(e && *e == '0'); }();
        const float dx = static_cast<float>(static_cast<int>((a >> 16) & 0xFFu) - 128), dy = static_cast<float>(static_cast<int>((a >> 24) & 0xFFu) - 128);
        const float len = std::sqrt(dx * dx + dy * dy);
        if (radial && len > 24.f)
        {
            const float teil = std::min((std::min(len, 127.f) - 24.f) / 103.f, 1.f);
            const float pw = fz < 0.5f ? 2.f : 1.5f, M = std::pow(std::min(teil / 0.9f, 1.f), pw);
            auto achse = [&](float c) { const float u = c / len, w = std::fabs(u) * M; if (w < 0.02f) return 128;
                const float m = static_cast<float>(gameDz) + w * static_cast<float>(127 - gameDz); return std::clamp(128 + static_cast<int>(std::lround(u > 0.f ? m : -m)), 0, 255); };
            rx = achse(dx); ry = achse(dy);
        }
        else if (radial) { rx = 128; ry = 128; }
    }
    // issue #21 (1.4.4): at the crosshair's edge the original turns the view with the stick. With the scaled stick a real pad
    // (no perfect 255) never turned it: the axis that pushes outwards at the edge gets the raw value again.
    static const bool kante = [] { const char *e = std::getenv("TS2_PADZOOM_KANTE"); return !(e && *e == '0'); }();
    float ksx = 0.f, ksy = 0.f;
    { uint32_t pb = 0; std::memcpy(&pb, rdram + 0x0059DC0Cu, 4); pb &= PS2_RAM_MASK;
      if (pb >= 0x100000u && pb < PS2_RAM_SIZE - 0x900u) { std::memcpy(&ksx, rdram + pb + 0x8B8u, 4); std::memcpy(&ksy, rdram + pb + 0x8BCu, 4); }
      if (!std::isfinite(ksx)) ksx = 0.f; if (!std::isfinite(ksy)) ksy = 0.f; }
    if (kante)
    {
        const int ax = static_cast<int>((a >> 16) & 0xFFu), ay = static_cast<int>((a >> 24) & 0xFFu);
        if (std::fabs(ksx) >= 0.9f && std::abs(ax - 128) > 24 && (ax - 128) * ksx > 0.f && std::abs(ax - 128) > std::abs(rx - 128)) rx = ax;
        if (std::fabs(ksy) >= 0.9f && std::abs(ay - 128) > 24 && std::abs(ay - 128) > std::abs(ry - 128)) ry = ay;
    }
    g_ps2xPadRStickSetzen.store(0x10000u | static_cast<unsigned>(rx) | (static_cast<unsigned>(ry) << 8), std::memory_order_relaxed); gesetzt = true;
    static const bool lg = std::getenv("TS2_PADZOOMLOG") != nullptr; static uint64_t n = 0;
    if (lg && (n++ % 30u) == 0u) std::fprintf(stderr, "[padzoom] t=%llu fov %.1f factor %.2f stick %u,%u -> %d,%d edge %.2f %.2f\n", static_cast<unsigned long long>(t), fov, f, (a >> 16) & 0xFFu, (a >> 24) & 0xFFu, rx, ry, ksx, ksy);
}

}

// Everything the port does once per VBlank (inputs, mouse layer, harness, Online+), see the polling thread / g_ps2xVblankHookEe
static bool s_eeTakt = false; static PS2Runtime *s_eeRt = nullptr;
static void ts2VblankBuendel(PS2Runtime *rt, uint64_t t)
{
    g_ps2xInputTick.store(t, std::memory_order_relaxed); ts2PosLog(rt->memory().getRDRAM(), t); { uint32_t kat = 0; std::memcpy(&kat, rt->memory().getRDRAM() + ts2A(0x004A9030u) + 0x4Cu, 4); g_ps2xSpielArt.store(kat <= 16u ? static_cast<int>(kat) : -1, std::memory_order_relaxed); } g_ps2xBildOben.store(kTs2PalBuild ? -32 : 0, std::memory_order_relaxed); ts2SimLog(rt->memory().getRDRAM(), t); ts2Anchor(rt->memory().getRDRAM(), t); ts2Teleport(rt->memory().getRDRAM(), t); ts2Poke(rt->memory().getRDRAM(), t); ts2Schreib32(rt->memory().getRDRAM()); ts2PauseTick(rt->memory().getRDRAM(), t); /* number keys removed 18 Nov (user: does not work) */ (void)&ts2WaffenTasten; ts2SchnittTick(rt->memory().getRDRAM(), t); ts2WidescreenTick(rt->memory().getRDRAM()); ts2AnkerTick(rt->memory().getRDRAM(), t); ts2InputTick(t); const bool np = ts2netplay::aktiv(); /* netplay: only synced pad input may change the game, local-only RAM writers stay off */ if (!np) { if (!ts2MausAmPad() || t > g_ts2PadLeseTick.load(std::memory_order_relaxed) + (ts2lobby::imMatch() ? ts2MausLuecke() : uint64_t(10))) {   /* offline the old 10 (#32: indoor frames of 3 VBlanks must not get VBlank-thread turns) */ std::unique_lock<std::mutex> ml(g_ts2MausMx, std::try_to_lock); if (ml.owns_lock()) maus::tick(rt->memory().getRDRAM(), t); } maus::flug(rt->memory().getRDRAM(), t); ts2PadZoomTick(rt->memory().getRDRAM(), t); } harnessOnVBlank(rt); { static const bool vt = std::getenv("SOTC_TRACE_VIF") != nullptr; if (vt && t % 100u == 0u) { std::fprintf(stderr, "[VIF-Statistik] tick=%llu\n", (unsigned long long)t); sotc_vif_trace::dump(); } } sotcRamDumpCheck(rt->memory().getRDRAM(), t); ts2Probe(rt->memory().getRDRAM(), t); { uint16_t pt = 0; uint8_t ax[4]; bool f = false; if (g_skriptPadDa) f = (g_skriptPad & 0x0A00u) != 0; else f = ::ps2xGsBridgePad(pt, ax) && (pt & 0x0A00u) != 0; if (!np) ts2impact::tick(rt->memory().getRDRAM(), t, f); } ts2botmatch::tick(rt->memory().getRDRAM(), t); ts2feed::tick(rt->memory().getRDRAM(), t); ts2cheat::tick(rt->memory().getRDRAM(), t);
}

namespace
{
    // Field of view research (block 3, 18 Nov): TS2_FOV60_IN="addr,addr,..." wraps those game functions; while one of them
    // runs, the camera field of view words +0x324..+0x334 are set back to 60 (when the slider widened them) and restored
    // after. The function that draws the held weapon keeps the weapon at its 60 degree place this way.
    namespace fov60 {
        constexpr int kMax = 24;
        static PS2Runtime::RecompiledFunction s_orig[kMax] = {};
        static uint32_t s_adr[kMax] = {};
        static std::atomic<int> s_tiefe{0};
        static uint64_t s_zahl[kMax] = {};
        inline void um(int i, uint8_t *r, R5900Context *c, PS2Runtime *rt)
        {
            ++s_zahl[i];
            uint32_t cam = 0; std::memcpy(&cam, r + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK;
            float alt[5]; bool gesetzt = false; const float sechzig = 60.f;
            if (cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u) && s_tiefe.load(std::memory_order_relaxed) == 0)
            {
                std::memcpy(alt, r + cam + 0x324, sizeof(alt));
                if (alt[0] > 60.5f && alt[0] < 130.f) { for (uint32_t o = 0x324; o <= 0x334; o += 4) std::memcpy(r + cam + o, &sechzig, 4); gesetzt = true; }
            }
            s_tiefe.fetch_add(1, std::memory_order_relaxed);
            s_orig[i](r, c, rt);
            s_tiefe.fetch_sub(1, std::memory_order_relaxed);
            if (gesetzt) for (int k = 0; k < 5; ++k) { float v = 0.f; std::memcpy(&v, r + cam + 0x324 + 4 * k, 4); if (v == sechzig) std::memcpy(r + cam + 0x324 + 4 * k, &alt[k], 4); }
            static const bool zlog = std::getenv("TS2_FOV60_LOG") != nullptr;
            if (zlog && (s_zahl[i] == 1 || s_zahl[i] == 600)) std::fprintf(stderr, "[fov60] %08x called %llu times\n", s_adr[i], (unsigned long long)s_zahl[i]);
        }
        template <int I> void w(uint8_t *r, R5900Context *c, PS2Runtime *rt) { um(I, r, c, rt); }
        template <int... I> constexpr std::array<PS2Runtime::RecompiledFunction, sizeof...(I)> tab(std::integer_sequence<int, I...>) { return {&w<I>...}; }
        inline void einbauen(PS2Runtime &runtime, const char *liste)
        {
            static constexpr auto kW = tab(std::make_integer_sequence<int, kMax>{});
            int n = 0;
            for (const char *q = liste; q && *q && n < kMax;)
            {
                char *end = nullptr; const uint32_t a = static_cast<uint32_t>(std::strtoul(q, &end, 16));
                if (a) { PS2Runtime::RecompiledFunction f = runtime.lookupFunction(a);
                    if (f) { s_orig[n] = f; s_adr[n] = a; runtime.registerFunction(a, kW[n]); std::fprintf(stderr, "[fov60] wrapped %08x\n", a); ++n; }
                    else std::fprintf(stderr, "[fov60] %08x not found\n", a); }
                q = (end && *end == ',') ? end + 1 : nullptr;
            }
        }
    }

    // Field of view research 4: TS2_MAT60_IN="addr,..." wraps game functions; while one runs, the camera's perspective
    // matrix *(camera+0x204) gets the x/y scale it has at 60 degrees (m[0], m[5] times tan(fov/2)/tan(30)), restored after.
    namespace mat60 {
        constexpr int kMax = 12;
        static PS2Runtime::RecompiledFunction s_orig[kMax] = {};
        static uint32_t s_adr[kMax] = {};
        static int s_tiefe = 0;
        inline void um(int i, uint8_t *r, R5900Context *c, PS2Runtime *rt)
        {
            uint32_t cam = 0; std::memcpy(&cam, r + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK;
            uint32_t m = 0; float alt0 = 0.f, alt5 = 0.f; bool gesetzt = false;
            if (s_tiefe == 0 && cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u))
            {
                float f = 0.f; std::memcpy(&f, r + cam + 0x324, 4);
                std::memcpy(&m, r + cam + 0x204, 4); m &= PS2_RAM_MASK;
                if (f > 60.5f && f < 130.f && m >= 0x100000u && m < (PS2_RAM_SIZE - 0x100u))
                {
                    const float k = std::tan(f * 0.5f * 3.14159265f / 180.f) / std::tan(30.f * 3.14159265f / 180.f);
                    std::memcpy(&alt0, r + m, 4); std::memcpy(&alt5, r + m + 0x14, 4);
                    const float n0 = alt0 * k, n5 = alt5 * k; std::memcpy(r + m, &n0, 4); std::memcpy(r + m + 0x14, &n5, 4); gesetzt = true;
                }
            }
            ++s_tiefe; s_orig[i](r, c, rt); --s_tiefe;
            if (gesetzt) { std::memcpy(r + m, &alt0, 4); std::memcpy(r + m + 0x14, &alt5, 4); }
        }
        template <int I> void w(uint8_t *r, R5900Context *c, PS2Runtime *rt) { um(I, r, c, rt); }
        template <int... I> constexpr std::array<PS2Runtime::RecompiledFunction, sizeof...(I)> tab(std::integer_sequence<int, I...>) { return {&w<I>...}; }
        inline void einbauen(PS2Runtime &runtime, const char *liste)
        {
            static constexpr auto kW = tab(std::make_integer_sequence<int, kMax>{});
            int n = 0;
            for (const char *q = liste; q && *q && n < kMax;)
            {
                char *end = nullptr; const uint32_t a = static_cast<uint32_t>(std::strtoul(q, &end, 16));
                if (a) { PS2Runtime::RecompiledFunction f = runtime.lookupFunction(a);
                    if (f) { s_orig[n] = f; s_adr[n] = a; runtime.registerFunction(a, kW[n]); std::fprintf(stderr, "[mat60] wrapped %08x\n", a); ++n; } }
                q = (end && *end == ',') ? end + 1 : nullptr;
            }
        }
    }

    void applyTs2(PS2Runtime &runtime)
    {
        // Complete log: if stdout is a pipe (the launcher writes the play log) the C runtime otherwise buffers
        // in blocks, and the end is missing after a hang/abort. Line buffering is enough (stderr is unbuffered).
#ifdef _WIN32
        std::setvbuf(stdout, nullptr, _IONBF, 0);   // Windows has no line buffering (_IOLBF = block buffering)
        // Windows wakes waiting threads only at the system timer tick (default 15.6 ms). The VBlank pace (16.7 ms) and
        // the frame synchronisation wait through condition_variable/Sleep -> half the frame rate without 1 ms resolution.
        ::timeBeginPeriod(1);
#else
        std::setvbuf(stdout, nullptr, _IOLBF, 1 << 14);
#endif
        configureIso();
        if (const char *e = std::getenv("TS2_FOV60_IN"); e && *e) fov60::einbauen(runtime, e);
        if (const char *e = std::getenv("TS2_MAT60_IN"); e && *e) mat60::einbauen(runtime, e);
        // Block 3 (18 Nov, user test with screenshots): with the field of view slider above 60 the held weapon shrank and
        // slid towards the middle of the screen. The game draws the weapon in 0x280430 with the camera's perspective
        // matrix *(camera+0x204), the same one the world uses. While 0x280430 runs, that matrix gets the x/y scale it has
        // at 60 degrees and is put back right after: the weapon stays where the game puts it, the world stays wide
        // (tests b13, b14, b16). Only when the slider is above 60 and the player does not zoom. TS2_FOV_WAFFE=0 = off.
        // More guest RAM (TS2_RAM64 test builds, 128 MB): the game sets up its heap once at boot with fixed numbers (0x200CC0:
        // start 0x5CA980, size 0x17E7000, end 0x1DB1980) and its main stack is fixed at 0x1FF0000..0x2000000 (crt0, 0x200180),
        // so the heap cannot simply grow upwards. It is moved above 32 MB instead: start 0x2000000, end 2 MB below the new top
        // (the runtime puts its callback/kernel stacks at the top). The level arena the MapMaker preview builds from is the
        // top part of that heap; the old 24 MB stay unused.
        // 1 Dec (rundown A3, user decision): the original 24 MB heap at the original address is the default (1:1 with the PS2;
        // the 32 MB build passes all regression tests). The big heap above 32 MB only with the option "mapmaker_big_budget"
        // (settings file, TS2_MM_GROSS=1), applies on the next start.
        static const bool s_grossHeap = ts2GrossHeap();
        if (s_grossHeap)
        {
            static PS2Runtime::RecompiledFunction s_heapInit = runtime.lookupFunction(0x00202E48u);
            if (s_heapInit)
                runtime.registerFunction(0x00202E48u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static const uint32_t envStart = [] { const char *e = std::getenv("TS2_HEAP_START"); return e && *e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 16)) : 0x2000000u; }();
                    static const uint32_t envEnde = [] { const char *e = std::getenv("TS2_HEAP_ENDE"); return e && *e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 16)) : PS2_RAM_SIZE - 0x200000u; }();
                    const uint32_t start = GPR_U32(c, 4), alt = GPR_U32(c, 5), neuStart = envStart, neuEnde = envEnde;
                    if (start + alt <= 0x2000000u) { SET_GPR_U32(c, 4, neuStart); SET_GPR_U32(c, 5, neuEnde - neuStart);
                        std::fprintf(stderr, "[ram64] game heap %08x+%08x -> %08x+%08x\n", start, alt, neuStart, neuEnde - neuStart); }
                    s_heapInit(r, c, rt);
                });
        }
        // MapMaker tile memory x2 (user request 18 Nov: "3-4 times as much"; tests: 6995 units = 2x builds and plays, 9767 units
        // ran the game's level arena out of memory while building the preview: 0x202F80 calls exit when a request does not fit). Measured (test mm7): 0x4009E8 sums the memory
        // cost of all placed tiles (T junction 63 units, the first room more); the result is the only source of the tile
        // budget: the FREE bar divides it by 3500.0 (0x400C88), 0x400FA0 stores it at 0x59E6F8 and both limit checks compare
        // that word with 3500 (0x400FC8: used + 50 < 3500 before a tile is added, 0x3FEF90: refuses above 3500). Reporting half
        // of the real cost raises the budget to 7000 units everywhere at once and the bar shows the larger room.
        // TS2_MM_FAKTOR=1..8 (default 2), 1 = original budget.
        {
            static const int faktor = [] { const char *e = std::getenv("TS2_MM_FAKTOR"); const int f = e && *e ? std::atoi(e) : (s_grossHeap ? 4 : 1); return std::clamp(f, 1, 8); }();   // 1 = original budget (3500)
            static PS2Runtime::RecompiledFunction s_mmKosten = runtime.lookupFunction(0x004009E8u);
            if (s_mmKosten && faktor > 1)
                runtime.registerFunction(0x004009E8u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    s_mmKosten(r, c, rt);
                    const int32_t v = static_cast<int32_t>(GPR_U32(c, 2));
                    static const bool lg = std::getenv("TS2_MM_LOG") != nullptr; static int32_t alt = -1;
                    if (lg && v != alt) { alt = v; std::fprintf(stderr, "[mapmaker] tile memory %d of %d (reported %d)\n", v, 3500 * faktor, (v + faktor - 1) / faktor); }
                    if (v > 0) SET_GPR_U32(c, 2, static_cast<uint32_t>((v + faktor - 1) / faktor));
                });
        }
        // MapMaker palette research (TS2_MM_PALLOG=1): 0x408398 draws one palette page; log its page descriptor
        // (columns, rows, pages, list pointer) and the item list, once per descriptor/page.
        if (std::getenv("TS2_MM_PALLOG"))
        {
            static PS2Runtime::RecompiledFunction s_pal = runtime.lookupFunction(0x00408398u);
            if (s_pal)
                runtime.registerFunction(0x00408398u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    auto rw = [r](uint32_t a) { uint32_t v = 0; std::memcpy(&v, r + (a & PS2_RAM_MASK), 4); return v; };
                    const uint32_t s2 = GPR_U32(c, 4), gp = GPR_U32(c, 28);
                    const uint32_t v0 = s2 + 0xC, v1 = (rw(s2 + 0x10) << 2) + v0, s6 = rw(v1 + 0x20) & PS2_RAM_MASK;
                    const uint32_t seite = rw(ts2G(0x1B4Cu)) - rw(v0);
                    static std::set<uint64_t> gesehen;
                    if (s6 && gesehen.insert((uint64_t(s6) << 32) | seite).second && gesehen.size() < 200)
                    {
                        const uint32_t sp = s6 + (seite << 2), liste = rw(sp + 0x1C) & PS2_RAM_MASK;
                        std::fprintf(stderr, "[mmpal] obj %08x desc %08x cols %u rows %u pages %u page %u list %08x (ptr at %08x):", s2, s6, rw(s6), rw(s6 + 4), rw(s6 + 8), seite, liste, sp + 0x1C);
                        for (int k = 0; k < 12 && liste; ++k) { uint16_t t = 0; std::memcpy(&t, r + liste + 2 * k, 2); std::fprintf(stderr, " %x", t); }
                        std::fprintf(stderr, "\n");
                    }
                    s_pal(r, c, rt);
                });
        }
        {
            static const bool aus = [] { const char *e = std::getenv("TS2_FOV_WAFFE"); return e && *e == '0'; }();
            static uint8_t s_waffeAlt[64]; static bool s_waffeGanz = false;
            static PS2Runtime::RecompiledFunction s_waffe = runtime.lookupFunction(0x00280430u);
            if (s_waffe && !aus)
                runtime.registerFunction(0x00280430u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    uint32_t cam = 0, m = 0; float alt0 = 0.f, alt5 = 0.f; bool gesetzt = false;
                    // Only while the player is alive: after a death the same draw path shows the player's own body from outside,
                    // and with the weapon scale it came out huge and torn (user test 18 Nov evening, field of view 110).
                    bool lebt = true;
                    {
                        uint32_t pb = 0, hs = 0; float hp = 1.f; std::memcpy(&pb, r + 0x0059DC0Cu, 4); pb &= PS2_RAM_MASK;
                        if (pb >= 0x100000u && pb < (PS2_RAM_SIZE - 0x2000u)) { std::memcpy(&hs, r + pb + 0x1BC, 4); hs &= PS2_RAM_MASK; if (hs >= 0x100000u && hs < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&hp, r + hs + 0x19C, 4); }
                        lebt = hp > 0.f;
                    }
                    if (lebt && g_ts2FovWunsch.load(std::memory_order_relaxed) != 60)
                    {
                        std::memcpy(&cam, r + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK;
                        if (cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u))
                        {
                            float f = 0.f; std::memcpy(&f, r + cam + 0x324, 4);
                            std::memcpy(&m, r + cam + 0x204, 4); m &= PS2_RAM_MASK;
                            if (f > 60.5f && f < 130.f && m >= 0x100000u && m < (PS2_RAM_SIZE - 0x100u))
                            {
                                const float k = std::tan(f * 0.5f * 3.14159265f / 180.f) / std::tan(30.f * 3.14159265f / 180.f);
                                std::memcpy(&alt0, r + m, 4); std::memcpy(&alt5, r + m + 0x14, 4);
                                // 3 Dec (user screenshots, FOV 110: rifle long and bent when looking up or down): the matrix also holds
                                // the view pitch, so x and y are spread over the first two columns. Both columns are scaled whole
                                // (elements 0,4,8,12 and 1,5,9,13); before only 0 and 5. TS2_FOV_WAFFE_SPALTE=0 = old way.
                                static const bool spalte = [] { const char *e = std::getenv("TS2_FOV_WAFFE_SPALTE"); return !(e && *e == '0'); }();
                                if (spalte)
                                {
                                    std::memcpy(s_waffeAlt, r + m, 64);
                                    float mm[16]; std::memcpy(mm, r + m, 64);
                                    static int lg = 0; if (lg++ < 3) std::fprintf(stderr, "[fovwaffe] k %.3f m0 %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f\n", k, mm[0], mm[1], mm[2], mm[3], mm[4], mm[5], mm[6], mm[7], mm[8], mm[9], mm[10], mm[11]);
                                    for (int i = 0; i < 4; ++i) { mm[i * 4] *= k; mm[i * 4 + 1] *= k; }
                                    std::memcpy(r + m, mm, 64); gesetzt = true; s_waffeGanz = true;
                                }
                                else { const float n0 = alt0 * k, n5 = alt5 * k; std::memcpy(r + m, &n0, 4); std::memcpy(r + m + 0x14, &n5, 4); gesetzt = true; s_waffeGanz = false; }
                            }
                        }
                    }
                    {   // TS2_FOVWAFFE_LOG=1: one line per call (weapon draw at FOV > 60, rifle shown unscaled near walls, 3 Dec)
                        static const bool wl = std::getenv("TS2_FOVWAFFE_LOG") != nullptr;
                        if (wl) { float fv = 0.f; if (cam) std::memcpy(&fv, r + cam + 0x324, 4); std::fprintf(stderr, "[fovwaffe] t=%llu lebt %d wunsch %d cam %06x fov %.1f m %06x gesetzt %d ra %08x\n",
                            (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed), lebt ? 1 : 0, g_ts2FovWunsch.load(std::memory_order_relaxed), cam, fv, m, gesetzt ? 1 : 0, GPR_U32(c, 31)); }
                    }
                    s_waffe(r, c, rt);
                    if (gesetzt) { if (s_waffeGanz) std::memcpy(r + m, s_waffeAlt, 64); else { std::memcpy(r + m, &alt0, 4); std::memcpy(r + m + 0x14, &alt5, 4); } }
                });
        }
        // 1.4.6 (#46 follow-up, user: "the weapon still bobs up and down in idle"): steady crosshair also stops the view and
        // weapon bob. 0x2BADE0 runs the bob of the current player (*(gp-0x25E0)): phases +0x180/+0x184 advance, then
        // +0x188 = strength(+0x17C) * 0.5 * sin(+0x180) (up/down) and +0x18C = strength * sin(+0x184) (sideways). While steady
        // crosshair is on, both outputs are set to 0 right after it, on the game thread. TS2_BOB_FIX=0 = off.
        {
            static PS2Runtime::RecompiledFunction s_bob = runtime.lookupFunction(0x002BADE0u);
            static const bool bobFixAn = [] { const char *e = std::getenv("TS2_BOB_FIX"); return !(e && *e == '0'); }();
            if (s_bob && bobFixAn)
                runtime.registerFunction(0x002BADE0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    s_bob(r, c, rt);
                    if (!g_ts2RuhigZiel.load(std::memory_order_relaxed)) return;
                    uint32_t sp = 0; std::memcpy(&sp, r + ts2G(0x25E0u), 4); sp &= PS2_RAM_MASK;
                    if (sp < 0x100000u || sp + 0x190u > PS2_RAM_SIZE) return;
                    const float null = 0.f; std::memcpy(r + sp + 0x188u, &null, 4); std::memcpy(r + sp + 0x18Cu, &null, 4);
                });
        }
        // FOV slider and the world (3 Dec, user test of 1.5.0 at 110: tunnel walls, fence and floor missing towards the
        // screen edges, Siberia start). The room visibility walks the portals in bgPortalCalcPos 0x2614F8 (TS1 bg/bg.c): the
        // view edges are (pixel - centre) / half size from the screen info *(gp-0x2E78) (x: centre +0x8, half +0x10; y: centre
        // +0x1C, half +0x24), which is the projection scale of the game's own 60 degrees. With a wider camera field of view
        // (camera +0x324) the real scale is smaller by tan(30)/tan(fov/2): rooms that are on screen were tested against the
        // narrow 60 degree view and thrown away, and the room clip rectangles came out too small. While the function runs,
        // both halves get the real scale, restored afterwards. 60 (and every zoom below) = untouched. TS2_FOV_PORTAL=0 = off.
        {
            // Calls inside the generated code can be direct (a hook on the callee is then not seen, as with 0x33D598), so the
            // caller bgPortalTick 0x261BF0 is wrapped as well; a depth counter keeps the scaling applied once.
            static int s_tiefe = 0;
            static auto mitSkala = [](PS2Runtime::RecompiledFunction orig, uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                static const bool an = [] { const char *e = std::getenv("TS2_FOV_PORTAL"); return e && *e == '1'; }();   // 3 Dec: off by default (j2938: cut floor at 90/110), research only
                uint32_t vp = 0; std::memcpy(&vp, r + ts2G(0x2E78u), 4); vp &= PS2_RAM_MASK;
                uint32_t cam = 0; std::memcpy(&cam, r + ts2G(0x2674u), 4); cam &= PS2_RAM_MASK; float fv = 60.f;
                if (cam >= 0x100000u && cam < PS2_RAM_SIZE - 0x400u) std::memcpy(&fv, r + cam + 0x324u, 4);
                if (!an || s_tiefe > 0 || vp < 0x100000u || vp > PS2_RAM_SIZE - 0x40u || !std::isfinite(fv) || fv <= 60.5f || fv >= 140.f) { orig(r, c, rt); return; }
                const float kf = std::tan(30.f * 3.14159265f / 180.f) / std::tan(fv * 0.5f * 3.14159265f / 180.f);
                int32_t hw = 0, hh = 0; std::memcpy(&hw, r + vp + 0x10, 4); std::memcpy(&hh, r + vp + 0x24, 4);
                const int32_t nw = std::max<int32_t>(1, static_cast<int32_t>(std::lround(hw * kf))), nh = std::max<int32_t>(1, static_cast<int32_t>(std::lround(hh * kf)));
                std::memcpy(r + vp + 0x10, &nw, 4); std::memcpy(r + vp + 0x24, &nh, 4);
                static int lg = 0; if (lg++ < 2) std::fprintf(stderr, "[fovportal] fov %.1f k %.3f half %d/%d -> %d/%d\n", fv, kf, hw, hh, nw, nh);
                ++s_tiefe; orig(r, c, rt); --s_tiefe;
                std::memcpy(r + vp + 0x10, &hw, 4); std::memcpy(r + vp + 0x24, &hh, 4);
            };
            static PS2Runtime::RecompiledFunction s_portalPos = runtime.lookupFunction(0x002614F8u);
            if (s_portalPos) runtime.registerFunction(0x002614F8u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { mitSkala(s_portalPos, r, c, rt); });
            static PS2Runtime::RecompiledFunction s_portalTick = runtime.lookupFunction(0x00261BF0u);
            if (s_portalTick) runtime.registerFunction(0x00261BF0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { mitSkala(s_portalTick, r, c, rt); });
        }
        static int s_ts2ImGlow = 0;   // > 0 while the glow list call (0x30A570) runs, see the sprite hook for issue #28 below
        // Widescreen light glows (SamuelDowse, 20 Nov): the lamp glow function 0x30A0D0 projects the lamp with its own
        // matrix that still has the 4:3 shape, so in widescreen the glow sat beside the lamp, further out the closer the lamp
        // was to the screen edge (skipping 0x30A0D0 removes the glow, j1486/87). It places the glow at screen centre +
        // half width (int, screen info *(gp-0x2E78) +0x10) x projected x. While it runs, that half width is scaled by (4/3)/A
        // (A = window aspect, 16:9 = 0.75) and restored afterwards. A hook on the transform 0x33D598 did not see this call
        // (direct call, j1491/92). 0x30A0D0 itself is only called directly from 0x30A570, so the hook sits on 0x30A570 (skipping
        // it alone removes the glow, j1494). TS2_GLOW_FIX=0 = off, TS2_GLOW_K=factor (tests). USA and PAL.
        // PAL (j1502 pattern match): function 0x30AC20, list 0x1F67DB0, count gp-0x11B0 = 0x59FB40, screen info gp-0x2AF8
        {
            static PS2Runtime::RecompiledFunction s_glow = runtime.lookupFunction(kTs2PalBuild ? 0x0030AC20u : 0x0030A570u);
            if (s_glow)
                runtime.registerFunction(kTs2PalBuild ? 0x0030AC20u : 0x0030A570u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static const bool aus = [] { const char *e = std::getenv("TS2_GLOW_FIX"); return e && *e == '0'; }();
                    static const bool ws = [] { const char *e = std::getenv("TS2_WIDESCREEN"); return e && *e == '1'; }();
                    static const float kEnv = [] { const char *e = std::getenv("TS2_GLOW_K"); return e && *e ? static_cast<float>(std::atof(e)) : 0.f; }();
                    uint32_t vp = 0; std::memcpy(&vp, r + (kTs2PalBuild ? 0x0059E1F8u : 0x0059D378u), 4); vp &= PS2_RAM_MASK;
                    if (vp < 0x100000u || vp > PS2_RAM_SIZE - 0x40u) { s_glow(r, c, rt); return; }
                    float k = kEnv;
                    if (aus || !ws) k = 1.f;
                    else if (k <= 0.f) k = 1.f;   // records are already right in 16:9 (j1498); the fix is the HUD exemption below
                    // The bright star of each lamp: 0x30A570 draws a list at 0x1F66DB0 (0x24 per entry, count *(gp-0x1540), +0 camera id
                    // = camera +0x214, +0x10/+0x14 screen x/y as float, +0x18/+0x1C half size). Those screen x were made with the 4:3
                    // shape: moved towards the screen centre (screen info +0x8) by k while it draws, put back afterwards.
                    int32_t cxi = 0; std::memcpy(&cxi, r + vp + 0x8, 4); int32_t hwLog = 0; std::memcpy(&hwLog, r + vp + 0x10, 4);
                    uint32_t anz = 0; std::memcpy(&anz, r + (kTs2PalBuild ? 0x0059FB40u : 0x0059ECB0u), 4);
                    const float cx = static_cast<float>(cxi);
                    static thread_local std::vector<std::pair<uint32_t, float>> alt; alt.clear();
                    // TS2_GLOW_A / TS2_GLOW_B (research): x' = A*x + B instead of the centre scaling; TS2_GLOW_KEEP=1: do not restore
                    static const float gA = [] { const char *e = std::getenv("TS2_GLOW_A"); return e && *e ? static_cast<float>(std::atof(e)) : 0.f; }();
                    static const float gB = [] { const char *e = std::getenv("TS2_GLOW_B"); return e && *e ? static_cast<float>(std::atof(e)) : 0.f; }();
                    static const bool keep = std::getenv("TS2_GLOW_KEEP") != nullptr;
                    // Glow sprites are 2D packets, so the bridge's HUD 4:3 squeeze moved them 25 % towards the centre (j1500: with
                    // TS2_HUD43=0 they sit exactly on the lamps). Their centres (640 coordinates) are handed to the bridge, which
                    // leaves 2D packets centred on them in place.
                    static thread_local std::vector<float> pts; pts.clear();
                    if (anz > 0u && anz <= 256u && cxi > 0 && cxi < 8192)
                        for (uint32_t i = 0; i < anz; ++i)
                        {
                            const uint32_t e = (kTs2PalBuild ? 0x01F67DB0u : 0x01F66DB0u) + i * 0x24u; float x = 0.f; std::memcpy(&x, r + e + 0x10, 4);
                            if (!std::isfinite(x)) continue;
                            float y = 0.f; std::memcpy(&y, r + e + 0x14, 4);
                            if (!aus && ws && std::isfinite(y) && pts.size() < 512u) { pts.push_back(x - cx + 320.f); pts.push_back(kTs2PalBuild ? y - 32.f : y); }   // PAL: star y is 32 lines below the drawn sprite (j1540)
                            if (k == 1.f && gA <= 0.f) continue;
                            alt.emplace_back(e, x); const float nx = (gA > 0.f) ? (gA * x + gB) : (cx + (x - cx) * k); std::memcpy(r + e + 0x10, &nx, 4);
                        }
                    // TS2_GLOW_LOG=from-to (ticks): every star of each draw in that span (entry, camera id, x before/after, y)
                    static const std::pair<uint64_t, uint64_t> gl = [] { const char *e = std::getenv("TS2_GLOW_LOG"); unsigned long long a = 0, b = 0; if (e) std::sscanf(e, "%llu-%llu", &a, &b); return std::make_pair(static_cast<uint64_t>(a), static_cast<uint64_t>(b)); }();
                    const uint64_t tk = g_ps2xInputTick.load(std::memory_order_relaxed);
                    if (gl.second && tk >= gl.first && tk <= gl.second && (tk % 100u) == 0u) { uint32_t halo = 0; std::memcpy(&halo, r + (kTs2PalBuild ? 0x0059FB44u : 0x0059ECB4u), 4);
                        uint32_t idx = 0; std::memcpy(&idx, r + (kTs2PalBuild ? 0x0059FB3Cu : 0x0059ECACu), 4); uint32_t tab[12] = {};
                        std::memcpy(tab, r + (kTs2PalBuild ? 0x004D4488u : 0x004D3AD8u), sizeof(tab));   // flare visibility table (0x30B0E0 reads it)
                        std::fprintf(stderr, "[glow] t=%llu count %u halo %u vp %08X centre %d idx %u tab %08X %08X %08X %08X %08X %08X %08X %08X\n", (unsigned long long)tk, anz, halo, vp, cxi,
                                     idx, tab[0], tab[1], tab[2], tab[3], tab[4], tab[5], tab[6], tab[7]);
                        for (size_t q = 0; q + 1 < pts.size(); q += 2) std::fprintf(stderr, "[glow] t=%llu point %.2f %.2f\n", (unsigned long long)tk, pts[q], pts[q + 1]); }
                    if (gl.second && tk >= gl.first && tk <= gl.second)
                        for (const auto &[e, x] : alt) { float y = 0.f, nx = 0.f; uint32_t id = 0; std::memcpy(&y, r + e + 0x14, 4); std::memcpy(&nx, r + e + 0x10, 4); std::memcpy(&id, r + e, 4);
                            std::fprintf(stderr, "[glow] t=%llu e=%06X id=%08X x %.2f -> %.2f y %.2f centre %d hw %d\n", (unsigned long long)tk, e, id, x, nx, y, cxi, hwLog); }
                    // TS2_GLOW_NOHALO=1 (research): the second effect list (count *(gp-0x153C) = 0x59ECB4, drawn by 0x30A0D0 from
                    // here) is emptied while drawing, so only the stars are measured
                    static const bool nohalo = std::getenv("TS2_GLOW_NOHALO") != nullptr;
                    uint32_t halo = 0; if (nohalo) { std::memcpy(&halo, r + 0x0059ECB4u, 4); const uint32_t z = 0; std::memcpy(r + 0x0059ECB4u, &z, 4); }
                    if (!aus && ws) ps2xGlowPunkte(pts.data(), static_cast<uint32_t>(pts.size() / 2u));
                    // FOV slider (2 Dec, j2798): flareGfx 0x30A0D0 (TS1 fx/zbtest.c) places the halo AND its depth test with its own
                    // 60 degree projection: centre + half width (screen info +0x10) / half height (+0x1C) x projected x/y. With a wider
                    // camera field of view (camera +0x324) the test sampled the wrong spot, the wall in front, and every lamp star
                    // disappeared (gfov826: stars at 60, none at 100). While the list draws, both halves are scaled by
                    // tan(30 deg) / tan(fov/2), restored afterwards. 60 = untouched (1:1). TS2_FOV_FLARE=0 = off.
                    static const bool flareAn = [] { const char *e = std::getenv("TS2_FOV_FLARE"); return !(e && *e == '0'); }();
                    int32_t hwAlt = 0, hhAlt = 0; bool fovSkal = false;
                    {
                        uint32_t cam = 0; std::memcpy(&cam, r + ts2G(0x2674u), 4); cam &= PS2_RAM_MASK; float fv = 60.f;
                        if (cam >= 0x100000u && cam < PS2_RAM_SIZE - 0x400u) std::memcpy(&fv, r + cam + 0x324u, 4);
                        if (flareAn && std::isfinite(fv) && fv > 60.5f && fv < 140.f)
                        {
                            const float kf = std::tan(30.f * 3.14159265f / 180.f) / std::tan(fv * 0.5f * 3.14159265f / 180.f);
                            std::memcpy(&hwAlt, r + vp + 0x10, 4); std::memcpy(&hhAlt, r + vp + 0x1C, 4);
                            const int32_t hw = static_cast<int32_t>(std::lround(hwAlt * kf)), hh = static_cast<int32_t>(std::lround(hhAlt * kf));
                            std::memcpy(r + vp + 0x10, &hw, 4); std::memcpy(r + vp + 0x1C, &hh, 4); fovSkal = true;
                            static int lgN = 0; if (lgN++ < 3) { int32_t si[12]; std::memcpy(si, r + vp, sizeof si); std::fprintf(stderr, "[fovflare] fov %.1f k %.3f screen info %d %d %d %d %d %d %d %d %d %d (half %d/%d -> %d/%d)\n", fv, kf, si[0], si[1], si[2], si[3], si[4], si[5], si[6], si[7], si[8], si[9], hwAlt, hhAlt, hw, hh); }
                        }
                    }
                    ++s_ts2ImGlow; s_glow(r, c, rt); --s_ts2ImGlow;
                    if (fovSkal) { std::memcpy(r + vp + 0x10, &hwAlt, 4); std::memcpy(r + vp + 0x1C, &hhAlt, 4); }
                    if (nohalo) std::memcpy(r + 0x0059ECB4u, &halo, 4);
                    if (!keep) for (const auto &[e, x] : alt) std::memcpy(r + e + 0x10, &x, 4);
                });
        }
        // Issue #28 (Virus / Flame Tag, widescreen, SamuelDowse): the bright core of a burning player's light sat 25 %
        // closer to the screen centre, exactly the HUD squeeze. Lamp stars are handed to the bridge from the glow list
        // before 0x30A570 draws (1.3.2), but a moving light (a burning player) is drawn somewhere else than the list said at
        // that moment, so its sprite missed the 2.5 px match and was squeezed like HUD. Now every sprite that 0x30A570
        // draws through 0x3464F8 (stars, and the halos through 0x30A0D0) hands over the centre it is really drawn at
        // (f12..f15 = x0 y0 x1 y1, screen pixels; 640 coordinates for the bridge, PAL y 32 lines up like the stars).
        // TS2_HALO_FIX=0 = off, TS2_HALO_LOG=1 logs each sprite. PAL (pattern match): sprite draw 0x346BB0.
        {
            static PS2Runtime::RecompiledFunction s_spr = runtime.lookupFunction(kTs2PalBuild ? 0x00346BB0u : 0x003464F8u);
            static const bool haloAn = [] { const char *e = std::getenv("TS2_HALO_FIX"); const char *w = std::getenv("TS2_WIDESCREEN");
                                            return !(e && *e == '0') && w && *w == '1'; }();
            if (s_spr && haloAn)
                runtime.registerFunction(kTs2PalBuild ? 0x00346BB0u : 0x003464F8u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    {   // TS2_SPR_LOG=from-to (ticks, research #28): every sprite drawn through this function, caller and screen box
                        static const std::pair<uint64_t, uint64_t> sl = [] { const char *e = std::getenv("TS2_SPR_LOG"); unsigned long long a = 0, b = 0; if (e) std::sscanf(e, "%llu-%llu", &a, &b); return std::make_pair(static_cast<uint64_t>(a), static_cast<uint64_t>(b)); }();
                        const uint64_t tk = g_ps2xInputTick.load(std::memory_order_relaxed);
                        if (sl.second && tk >= sl.first && tk <= sl.second)
                            std::fprintf(stderr, "[spr] t=%llu ra=%08x glow=%d x %.1f-%.1f y %.1f-%.1f\n", (unsigned long long)tk, GPR_U32(c, 31), s_ts2ImGlow, c->f[12], c->f[14], c->f[13], c->f[15]);
                    }
                    if (s_ts2ImGlow > 0)
                    {
                        uint32_t vp = 0; std::memcpy(&vp, r + (kTs2PalBuild ? 0x0059E1F8u : 0x0059D378u), 4); vp &= PS2_RAM_MASK;
                        if (vp >= 0x100000u && vp <= PS2_RAM_SIZE - 0x40u)
                        {
                            int32_t cxi = 0; std::memcpy(&cxi, r + vp + 0x8, 4);
                            const float x = 0.5f * (c->f[12] + c->f[14]), y = 0.5f * (c->f[13] + c->f[15]);
                            if (std::isfinite(x) && std::isfinite(y) && cxi > 0 && cxi < 8192)
                                ps2xGlowPunktDazu(x - static_cast<float>(cxi) + 320.f, kTs2PalBuild ? y - 32.f : y);
                            static const bool lg = std::getenv("TS2_HALO_LOG") != nullptr;
                            if (lg) std::fprintf(stderr, "[halo] t=%llu ra=%08x x %.1f-%.1f y %.1f-%.1f centre %d\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed),
                                                 GPR_U32(c, 31), c->f[12], c->f[14], c->f[13], c->f[15], cxi);
                        }
                    }
                    s_spr(r, c, rt); });
        }
        // In a level: 0x23FBC0 (PAL 0x23FC10, 89 % match) runs once per VBlank only while a level or match runs, never in the
        // title, story level select, difficulty or briefing (call counts j1610). Its tick tells the bridge's HUD squeeze that
        // a level is up; otherwise the frontend is laid out like a menu (no panels jumping to the 16:9 edge).
        {
            static PS2Runtime::RecompiledFunction s_level = runtime.lookupFunction(kTs2PalBuild ? 0x0023FC10u : 0x0023FBC0u);
            if (s_level)
                runtime.registerFunction(kTs2PalBuild ? 0x0023FC10u : 0x0023FBC0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint64_t t = g_ps2xInputTick.load(std::memory_order_relaxed);
                    g_ps2xImLevelTick.store(t ? t : 1u, std::memory_order_relaxed);
                    s_level(r, c, rt);
                });
        }
        // Uplink minigames (issue #43, Anaconda squeezed apart in 16:9): 0x329E98 draws one minigame frame and picks
        // Anaconda / RetroRacer / AstroLander by a game number (gp-9208); it runs once per VBlank only while a minigame
        // is up, in the minigame's own loop (call counts j2652, the main frame update 0x23FD98 stands still then). Each
        // call hands the input tick to the bridge's HUD squeeze, which then keeps the whole screen in its 4:3 layout.
        // PAL: 0x32A490 (address map, same code).
        {
            static PS2Runtime::RecompiledFunction s_mini = runtime.lookupFunction(kTs2PalBuild ? 0x0032A490u : 0x00329E98u);
            if (s_mini)
                runtime.registerFunction(kTs2PalBuild ? 0x0032A490u : 0x00329E98u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint64_t t = g_ps2xInputTick.load(std::memory_order_relaxed);
                    g_ps2xMinispielTick.store(t ? t : 1u, std::memory_order_relaxed);
                    s_mini(r, c, rt);
                });
        }
        // MapMaker editor (Reddit, patzilla777: tiles landed beside the cursor in widescreen): 0x409630 draws the editor
        // picture (full-screen 512x448 background, then grid, tiles and cursor; called once per editor frame from 0x40A5B8,
        // found by call histograms editor vs. menu, j1596). Each call hands the input tick to the bridge's HUD squeeze,
        // which then treats the editor's grid like its tiles and cursor (see g_ps2xMapEditorTick). PAL: 0x409DF8 (88 % match).
        {
            static PS2Runtime::RecompiledFunction s_mapEd = runtime.lookupFunction(kTs2PalBuild ? 0x00409DF8u : 0x00409630u);
            if (s_mapEd)
                runtime.registerFunction(kTs2PalBuild ? 0x00409DF8u : 0x00409630u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint64_t t = g_ps2xInputTick.load(std::memory_order_relaxed);
                    g_ps2xMapEditorTick.store(t ? t : 1u, std::memory_order_relaxed);
                    s_mapEd(r, c, rt);
                });
        }
        // Field of view research 2: the game's perspective matrix builder 0x33D3D0 (f12 aspect, f13 field of view in
        // radians, f14 near, f15 far). TS2_PROJLOG=from-to logs each call (caller, values) in that tick span;
        // TS2_PROJ60_RA=hex,hex: calls from those return addresses get the field of view the camera would have at 60.
        // Block 3 (18 Nov, user test with screenshots): with the field of view slider above 60 the held weapon shrank and
        // slid towards the middle, the scope frame got smaller. The game builds its perspective twice per frame: 12 calls
        // for the world (0x280410) and one extra call for the weapon (return address 0x2B5D68, inside 0x2B4640). That
        // one keeps the field of view the camera has at 60, so the weapon stays where the game puts it (tests b9, b13).
        // TS2_FOV_WAFFE=0 = old behaviour.
        {
            static PS2Runtime::RecompiledFunction s_proj = runtime.lookupFunction(0x0033D3D0u);
            if (s_proj)
                runtime.registerFunction(0x0033D3D0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static uint64_t von = 0, bis = 0; static bool init = false;
                    static std::vector<uint32_t> ras;
                    if (!init) { init = true; if (const char *e = std::getenv("TS2_PROJLOG")) { von = std::strtoull(e, nullptr, 10); const char *m = std::strchr(e, '-'); bis = m ? std::strtoull(m + 1, nullptr, 10) : von + 3; }
                        for (const char *q = std::getenv("TS2_PROJ60_RA"); q && *q;) { char *end = nullptr; const uint32_t a = static_cast<uint32_t>(std::strtoul(q, &end, 16)); if (a) ras.push_back(a); q = (end && *end == ',') ? end + 1 : nullptr; } }
                    const uint32_t ra = GPR_U32(c, 31);
                    const uint64_t t = g_ps2xInputTick.load(std::memory_order_relaxed);
                    if (t >= von && t <= bis) std::fprintf(stderr, "[proj] t=%llu ra=%08x a0=%08x aspect=%.4f fov=%.4f near=%.4f far=%.1f\n", (unsigned long long)t, ra, GPR_U32(c, 4), c->f[12], c->f[13], c->f[14], c->f[15]);
                    static const bool waffeAn = [] { const char *e = std::getenv("TS2_FOV_WAFFE"); return e && *e == '1'; }();
                    const bool waffe = waffeAn && ra == 0x002B5D68u && g_ts2FovWunsch.load(std::memory_order_relaxed) != 60;
                    bool treffer = waffe;
                    for (uint32_t a : ras) if (a == ra) treffer = true;
                    if (treffer)
                    {
                        uint32_t cam = 0; std::memcpy(&cam, r + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK; float f = 0.f;
                        if (cam >= 0x100000u && cam < (PS2_RAM_SIZE - 0x1000u)) std::memcpy(&f, r + cam + 0x324, 4);
                        if (f > 60.5f && f < 130.f) c->f[13] = c->f[13] * 60.f / f;
                    }
                    // TS2_PROJ43_RA=hex,hex (research, pause menu ellipse): calls from those return addresses keep the 4:3 shape
                    static const std::vector<uint32_t> ras43 = [] { std::vector<uint32_t> v; for (const char *q = std::getenv("TS2_PROJ43_RA"); q && *q;) { char *end = nullptr;
                        const uint32_t a = static_cast<uint32_t>(std::strtoul(q, &end, 16)); if (a) v.push_back(a); q = (end && *end == ',') ? end + 1 : nullptr; } return v; }();
                    for (uint32_t a : ras43) if (a == ra && c->f[12] > 1.4f) c->f[12] = 4.f / 3.f;
                    s_proj(r, c, rt);
                });
        }
        // TS2_MCROOT=/path: separate memory card directory (reproducible test runs, do not share disc/inhalt/mc0)
        if (const char *mc = std::getenv("TS2_MCROOT"); mc && *mc)
        {
            PS2Runtime::IoPaths p = PS2Runtime::getIoPaths();
            p.mcRoot = mc;
            PS2Runtime::setIoPaths(p);
            std::fprintf(stderr, "[TS2] Memory Card: %s\n", mc);
        }
        runtime.registerFunction(0x00488DC0u, sceCdLayerSearchFile_0x488dc0);
        // Cheat "infinite ammo" (ts2cheat): wrapper around the reload function, see there. TS2_CHEATLOG logs the calls.
        {
            static PS2Runtime::RecompiledFunction s_reload = runtime.lookupFunction(0x002DBBD0u);
            if (s_reload)
                runtime.registerFunction(0x002DBBD0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static const bool lg = std::getenv("TS2_CHEATLOG") != nullptr;
                    const bool an = g_ts2CheatAmmo.load(std::memory_order_relaxed);
                    const uint32_t b = (GPR_U32(c, 4) & PS2_RAM_MASK) + 0xA3Cu;
                    uint32_t vor[22]; const bool ok = b >= 0x100000u && b + sizeof(vor) <= PS2_RAM_SIZE;
                    if (ok) std::memcpy(vor, r + b, sizeof(vor));
                    s_reload(r, c, rt);
                    if (!ok) return;
                    uint32_t nach[22]; std::memcpy(nach, r + b, sizeof(nach));
                    for (int i = 0; i < 22; ++i)
                        if (nach[i] < vor[i])
                        {
                            if (lg) std::fprintf(stderr, "[cheat] reload: reserve[%d] %u -> %u%s (base %08x)\n", i, vor[i], nach[i], an ? " put back" : "", b);
                            if (an && vor[i] <= 9999u) std::memcpy(r + b + 4u * i, &vor[i], 4);
                        }
                });
        }
        // Issue #14 research (TS2_KACHELLOG=1): MapMaker tile models are loaded at runtime. 0x25F288 builds
        // "host0:ob/tile%d_%d/tile%d_%d.raw" and passes it to 0x490798 (file load). Log every load call that names a
        // MapMaker/tile/pad file with its result.
        if (std::getenv("TS2_KACHELLOG"))
        {
            static PS2Runtime::RecompiledFunction s_laden = runtime.lookupFunction(0x00490798u);
            if (s_laden)
                runtime.registerFunction(0x00490798u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    char name[96] = {}; const uint32_t a1 = GPR_U32(c, 5) & PS2_RAM_MASK, a0 = GPR_U32(c, 4);
                    for (int i = 0; i < 95 && a1 + i < PS2_RAM_SIZE; ++i) { name[i] = static_cast<char>(r[a1 + i]); if (!name[i]) break; }
                    const uint32_t ra = GPR_U32(c, 31);
                    s_laden(r, c, rt);
                    static std::atomic<int> n{0};
                    if ((std::strstr(name, "tile") || std::strstr(name, "mapmaker") || std::strstr(name, "pad/")) && n.fetch_add(1) < 400)
                        std::fprintf(stderr, "[kachel] load a0=%08x '%s' -> v0=%08x (ra %08x, pc %08x)\n", a0, name, GPR_U32(c, 2), ra, c->pc);
                });
            static PS2Runtime::RecompiledFunction s_kachel = runtime.lookupFunction(0x0025F288u);
            if (s_kachel)
                runtime.registerFunction(0x0025F288u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static std::atomic<int> n{0};
                    if (n.fetch_add(1) < 200) std::fprintf(stderr, "[kachel] 0x25F288 a0=%08x a1=%08x a2=%08x a3=%08x\n", GPR_U32(c, 4), GPR_U32(c, 5), GPR_U32(c, 6), GPR_U32(c, 7));
                    s_kachel(r, c, rt);
                });
        }
        // Issue #53 (3 Dec, "whole game bouncing up and down" in certain places, mouse aiming; the player's video measured
        // frame by frame: on the Siberia dam stairs the world jumps for exactly ONE frame every 5 to 7 frames, the held weapon
        // does not, so the view angle twitches, not the picture output). The player's view control 0x3CD7D0 (called once per
        // frame from the player update 0x2BF370, after the pad read where the mouse layer writes the view) changes the pitch
        // +0x14C by itself (recentring / look-ahead while walking). The mouse layer only took that back at the next pad read,
        // so one frame was drawn with the game's pitch. Now the mouse layer's pitch is put back right after the view control,
        // before the frame is drawn. Same limits as the undo rule in maus::tick (small changes only, not on turrets, not
        // during a use press, only while the mouse layer wrote the view in the last few VBlanks). TS2_BLICK_HALTEN=0 = old.
        {
            static PS2Runtime::RecompiledFunction s_blick = runtime.lookupFunction(0x003CD7D0u);
            static const bool an = [] { const char *e = std::getenv("TS2_BLICK_HALTEN"); return !(e && *e == '0'); }();
            if (s_blick && an)
                runtime.registerFunction(0x003CD7D0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    s_blick(r, c, rt);
                    if (!g_ts2NickHalten || g_ts2Geschuetz.load(std::memory_order_relaxed)) return;
                    const uint64_t jetzt = g_ps2xInputTick.load(std::memory_order_relaxed);
                    if (jetzt < g_ts2NickTick || jetzt - g_ts2NickTick > 4u) return;   // mouse layer not active this frame
                    uint32_t pb = 0; std::memcpy(&pb, r + 0x0059DC0Cu, 4); pb &= PS2_RAM_MASK;
                    if (pb < 0x100000u || pb >= (PS2_RAM_SIZE - 0x1000u)) return;
                    float n = 0.f, g = 0.f; std::memcpy(&n, r + pb + 0x14Cu, 4); std::memcpy(&g, r + 0x0059DC1Cu, 4);
                    if (!std::isfinite(n) || !(g > 1.f && g <= 90.f)) return;
                    const float soll = std::clamp(g_ts2NickSoll, -g, g), d = n - soll;
                    if (std::fabs(d) > 0.0005f && std::fabs(d) < 20.f)
                    {
                        std::memcpy(r + pb + 0x14Cu, &soll, 4); ++g_ts2NickGehalten;
                        static const bool lg = std::getenv("TS2_BLICK_LOG") != nullptr;
                        if (lg) std::fprintf(stderr, "[blick] t=%llu game pitch %.3f -> held %.3f\n", (unsigned long long)jetzt, n, soll);
                    }
                });
        }
        // Auto-aim off while the mouse aims: 0x2BBBC8 picks the enemy the aim point is pulled to (+0x8B0/+0x8B4 target,
        // smoothed into +0x8B8/+0x8BC = the real shot direction). With the mouse that felt "magnetic" and the shots did not
        // go where the centre crosshair was. No target -> the aim point stays at the centre. TS2_AUTOAIM=1 keeps it.
        {
            static PS2Runtime::RecompiledFunction s_autoAim = runtime.lookupFunction(0x002BBBC8u);
            static const bool autoAimEnv = [] { const char *e = std::getenv("TS2_AUTOAIM"); return e && *e == '1'; }();
            if (s_autoAim && !autoAimEnv)
                runtime.registerFunction(0x002BBBC8u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    // launcher option "Auto-aim" (bridge option 34, default off): the game's own auto-aim also with the mouse
                    if (g_ts2MausZielt.load(std::memory_order_relaxed) && ::ps2xGsBridgeOption(34, 0) == 0)
                    {
                        uint32_t pl; std::memcpy(&pl, r + 0x0059DC0Cu, 4); pl &= PS2_RAM_MASK;   // *(gp-0x25E0) = player
                        if (pl >= 0x100000u && pl < (PS2_RAM_SIZE - 0x1000u)) { const uint32_t z = 0; std::memcpy(r + pl + 0x8C8u, &z, 4); }
                        SET_GPR_U32(c, 2, 0u); c->pc = GPR_U32(c, 31); return;
                    }
                    s_autoAim(r, c, rt);
                });
        }
        // Zone box test guard (19 Nov, arcade "Story" on Planet X, after the bone guard): 0x260728 loops over the level's
        // zones (count *(gp-0x291C) = 0x59D8D0, array *(gp-0x2944) = 0x59D8A8, 0xB0 per zone) and the game thread never left
        // it. A count that is not plausible (or no array) is logged once and the test returns "no zone". The same check
        // covers the four sibling tests at 0x2602F0/0x2603A8/0x260480/0x260560/0x260648. OFF by default (TS2_ZONEN_SCHUTZ=1): the story regression failed with it on, the count word is not what this assumes. USA only.
        if (!kTs2PalBuild)
        {
            static const bool zAn = [] { const char *e = std::getenv("TS2_ZONEN_SCHUTZ"); return e && *e == '1'; }();   // (gp is read from the context now: the constant guess 0x5A01EC was 4 bytes off, real gp = 0x5A01F0)   // research only: normal story levels read the same 0x7F7FFFFF there (pc385 story regression FAIL), so the gp offset guess is wrong
            static PS2Runtime::RecompiledFunction s_zone[6] = {};
            static const uint32_t kZone[6] = {0x00260728u, 0x002602F0u, 0x002603A8u, 0x00260480u, 0x00260560u, 0x00260648u};
            if (zAn || std::getenv("TS2_ZONEN_LOG"))
                for (int z = 0; z < 6; ++z)
                {
                    s_zone[z] = runtime.lookupFunction(kZone[z]);
                    if (!s_zone[z]) continue;
#define TS2_ZONE_GUARD(IDX) [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { \
                            const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK; int32_t n = 0; uint32_t arr = 0; std::memcpy(&n, r + ts2G(0x291Cu), 4); std::memcpy(&arr, r + ts2G(0x2944u), 4); arr &= PS2_RAM_MASK; \
                            { static int lz = 0; static const bool zl = std::getenv("TS2_ZONEN_LOG") != nullptr; if (zl && lz++ < 8) std::fprintf(stderr, "[zonen] test %08X gp %08X count %d array %06X ra=%08X\n", kZone[IDX], gp, n, arr, GPR_U32(c, 31)); } \
                            if (!zAn) { s_zone[IDX](r, c, rt); return; } \
                            if (n < 0 || n > 4096 || (n > 0 && (arr < 0x1000u || arr + static_cast<uint32_t>(n + 1) * 0xB0u > PS2_RAM_SIZE))) \
                            { static int lg = 0; if (lg++ < 10) std::fprintf(stderr, "[zonen] implausible zone table: count %d array %06X (test %08X, ra=%08X) -> no zone\n", n, arr, kZone[IDX], GPR_U32(c, 31)); \
                              SET_GPR_U32(c, 2, 0u); c->pc = GPR_U32(c, 31); return; } \
                            s_zone[IDX](r, c, rt); }
                    switch (z)
                    {
                        case 0: runtime.registerFunction(kZone[0], TS2_ZONE_GUARD(0)); break;
                        case 1: runtime.registerFunction(kZone[1], TS2_ZONE_GUARD(1)); break;
                        case 2: runtime.registerFunction(kZone[2], TS2_ZONE_GUARD(2)); break;
                        case 3: runtime.registerFunction(kZone[3], TS2_ZONE_GUARD(3)); break;
                        case 4: runtime.registerFunction(kZone[4], TS2_ZONE_GUARD(4)); break;
                        case 5: runtime.registerFunction(kZone[5], TS2_ZONE_GUARD(5)); break;
                    }
                }
        }
        // Research (TS2_ZONE_IMPL=1): 0x260728 rewritten in C++ from the disassembly (zone box test of a point pair a0 against
        // the level zones, writes up to a2 zone numbers to a1, returns the count). If the arcade-Story hang stays with
        // this, the loop is not in 0x260728; a log line every 2^20 calls shows whether it is called endlessly.
        if (!kTs2PalBuild && std::getenv("TS2_ZONE_IMPL"))
            runtime.registerFunction(0x00260728u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                static uint64_t aufrufe = 0; if ((++aufrufe & 0xFFFFFu) == 0) std::fprintf(stderr, "[zonenimpl] %llu calls, ra=%08X\n", (unsigned long long)aufrufe, GPR_U32(c, 31));
                const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK, a0 = GPR_U32(c, 4) & PS2_RAM_MASK, a2 = GPR_U32(c, 6);
                uint32_t a1 = GPR_U32(c, 5) & PS2_RAM_MASK;
                auto f = [&](uint32_t ad) { float v; std::memcpy(&v, r + (ad & PS2_RAM_MASK), 4); return v; };
                int32_t n = 0; uint32_t arr = 0; std::memcpy(&n, r + ts2G(0x291Cu), 4); std::memcpy(&arr, r + ts2G(0x2944u), 4);
                uint32_t treffer = 0;
                if (n > 0 && n < 100000)
                {
                    const float x0 = f(a0 + 0x0), z0 = f(a0 + 0x8), x1 = f(a0 + 0xC), z1 = f(a0 + 0x14), y0 = f(a0 + 0x10);
                    (void)y0;
                    for (int32_t t0 = 1; t0 <= n; ++t0)
                    {
                        const uint32_t v1 = (arr & PS2_RAM_MASK) + 0xB0u * static_cast<uint32_t>(t0);
                        if (x1 < f(v1 + 0x24)) continue;
                        if (f(v1 + 0x30) < x0) continue;
                        if (f(a0 + 0x10) < f(v1 + 0x28)) continue;
                        if (z1 < f(v1 + 0x2C)) continue;
                        if (f(v1 + 0x38) < z0) continue;
                        ++treffer; const uint32_t w = static_cast<uint32_t>(t0); std::memcpy(r + a1, &w, 4); a1 += 4;
                        if (treffer == a2) break;
                    }
                }
                SET_GPR_U32(c, 2, treffer); c->pc = GPR_U32(c, 31);
                (void)rt;
            });
        // PAL 60 Hz: challenge times (issue #33, 1.4.3). The PAL code turns frames into time with 50 frames per second
        // (seconds = frames / 50, hundredths = (frames % 50) * 2). The 60 Hz tables (hz60_befehle*.txt) set the
        // divisors to 60/3600 like USA, but the hundredths stay "remainder * 2", which gives 0..118 at 60 Hz. At these
        // sprintf calls (result screens 0x327BD8.., record list 0x324EC4) the hundredths register is scaled by 5/6, so
        // it matches the USA formula remainder * 100 / 60. TS2_PAL_ZEIT=0 = off.
        if (kTs2PalBuild)
        {
            static PS2Runtime::RecompiledFunction s_sprintf = runtime.lookupFunction(0x00490A40u);
            static const bool zeitAn = [] { const char *e = std::getenv("TS2_PAL_ZEIT"); return !(e && *e == '0'); }();
            if (s_sprintf && zeitAn)
                runtime.registerFunction(0x00490A40u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    int reg = 0;
                    switch (GPR_U32(c, 31))
                    {
                        case 0x00324EE8u: reg = 8; break;                                       // record list: t0
                        case 0x00327C20u: case 0x00327CA4u: case 0x00327DACu: case 0x00327E64u: reg = 9; break;   // results: t1
                        default: break;
                    }
                    if (reg)
                    {
                        const int32_t v = static_cast<int32_t>(GPR_U32(c, reg));
                        if (v >= 0 && v < 120) SET_GPR_U32(c, reg, static_cast<uint32_t>(v * 5 / 6));
                    }
                    s_sprintf(r, c, rt);
                });
        }
        // Health arc (low stimulus option 41 / TS2_LEBENSBOGEN, 2 Dec): the yellow/red arc on the left after a hit is drawn by
        // 0x338B68 (textures 119/120, found with TS2_TEXFENSTER: the only texture lookups that appear exactly while the arc is
        // on screen, j2745). Called from 0x3389BC with the two fade values in a1/a2 (only their low byte is used, as the
        // vertex alpha << 24). Both are scaled here, before anything is drawn, so nothing else on screen is touched (the old
        // GIF packet filter also darkened world strips, kb/51). The second caller 0x218F58 (constant 127) stays untouched.
        // TS2_BOGEN_GIF=1 = old packet filter in the runtime instead.
        if (!std::getenv("TS2_BOGEN_GIF"))
        {
            static PS2Runtime::RecompiledFunction s_bogen = runtime.lookupFunction(0x00338B68u);
            if (s_bogen)
                runtime.registerFunction(0x00338B68u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static const int envProz = [] { const char *e = std::getenv("TS2_LEBENSBOGEN"); return e && *e ? std::clamp(std::atoi(e), 0, 100) : 100; }();
                    static uint64_t naechste = 0; static int proz = 100;
                    const uint64_t t = g_ps2xInputTick.load(std::memory_order_relaxed);
                    if (t >= naechste || t + 120 < naechste) { proz = std::clamp(::ps2xGsBridgeOption(41, envProz), 0, 100); naechste = t + 30; }
                    if (proz < 100 && GPR_U32(c, 31) == 0x003389C4u)
                    {
                        const uint32_t a1 = GPR_U32(c, 5), a2 = GPR_U32(c, 6);
                        const uint32_t n1 = (a1 & 0xFFu) * static_cast<uint32_t>(proz) / 100u, n2 = (a2 & 0xFFu) * static_cast<uint32_t>(proz) / 100u;
                        SET_GPR_U32(c, 5, (a1 & 0xFFFFFF00u) | n1); SET_GPR_U32(c, 6, (a2 & 0xFFFFFF00u) | n2);
                        static int logN = std::getenv("TS2_BOGENLOG") ? 12 : 0;
                        if (logN > 0) { --logN; std::fprintf(stderr, "[bogen] arc fade %08x/%08x -> %02x/%02x (%d %%)\n", a1, a2, n1, n2, proz); }
                    }
                    s_bogen(r, c, rt);
                });
        }
        // Weapon kit (test tool, known bug 6 "crossbow #21"): 0x240A60 (TS1 lvGetGunComboNums) returns the gun combo list the
        // player starts with: +4 count, +8 one word per combo (MapMaker path builds {0, 5, w0..w4}). TS2_KIT_LOG=1 logs it,
        // TS2_KIT_TEST="a,b,.." replaces it for the test run (story kits sit in a static table: test runs only).
        if (std::getenv("TS2_KIT_LOG") || std::getenv("TS2_KIT_TEST"))
        {
            static PS2Runtime::RecompiledFunction s_kit = runtime.lookupFunction(0x00240A60u);
            if (s_kit)
                runtime.registerFunction(0x00240A60u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    s_kit(r, c, rt);
                    const uint32_t k = GPR_U32(c, 2) & PS2_RAM_MASK;
                    if (k < 0x100000u || k + 0x40u >= PS2_RAM_SIZE) return;
                    uint32_t w[10]; std::memcpy(w, r + k, sizeof w);
                    if (const char *e = std::getenv("TS2_KIT_TEST"); e && *e)
                    {
                        std::vector<uint32_t> neu; std::string t = e; size_t p0 = 0;
                        while (p0 < t.size() && neu.size() < 8u) { neu.push_back(static_cast<uint32_t>(std::strtoul(t.c_str() + p0, nullptr, 10))); const size_t q = t.find(',', p0); if (q == std::string::npos) break; p0 = q + 1; }
                        const uint32_t n = static_cast<uint32_t>(neu.size()); std::memcpy(r + k + 4, &n, 4);
                        for (uint32_t i = 0; i < n; ++i) std::memcpy(r + k + 8 + 4 * i, &neu[i], 4);
                    }
                    static int logN = 0;
                    if (logN++ < 12) std::fprintf(stderr, "[kit] list %06X: %u %u | %u %u %u %u %u %u %u %u%s\n", k, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], std::getenv("TS2_KIT_TEST") ? " (replaced)" : "");
                });
        }
        // TS2_PAIN_FARBE=<hex> (research): hudPainGfx 0x331690 (TS1 name; the bright haze over the whole picture on a hit, j2743,
        // NOT the arc) is drawn in that colour (a0 = 0x7F140A3D..: low byte fades = alpha)
        if (const char *pf = std::getenv("TS2_PAIN_FARBE"))
        {
            static const uint32_t farbe = static_cast<uint32_t>(std::strtoul(pf, nullptr, 16));
            static PS2Runtime::RecompiledFunction s_pain = runtime.lookupFunction(0x00331690u);
            if (s_pain)
                runtime.registerFunction(0x00331690u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { SET_GPR_U32(c, 4, farbe); s_pain(r, c, rt); });
        }
        // TS2_TEXLOG=<tick> (research, health arc): every new pair (caller, texture id) of the texture lookup 0x253FD8 seen
        // after that tick is logged once - HUD elements that only show up after a hit appear as new pairs
        if (const char *e = std::getenv("TS2_TEXLOG"))
        {
            static const uint64_t ab = std::strtoull(e, nullptr, 10);
            static PS2Runtime::RecompiledFunction s_tex = runtime.lookupFunction(0x00253FD8u);
            if (s_tex)
                runtime.registerFunction(0x00253FD8u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static std::mutex m; static std::set<uint64_t> vorher, danach;
                    const uint64_t t = g_ps2xInputTick.load(std::memory_order_relaxed);
                    const uint64_t k = (uint64_t(GPR_U32(c, 31)) << 20) ^ (GPR_U32(c, 4) & 0xFFFFFu);
                    // TS2_TEXFENSTER=a,b,c,d: call counts per pair in [a,b) and [c,d); at d the pairs only seen in the 2nd window
                    static const std::array<uint64_t, 4> fw = [] { std::array<uint64_t, 4> f{0, 0, 0, 0}; if (const char *q = std::getenv("TS2_TEXFENSTER")) std::sscanf(q, "%llu,%llu,%llu,%llu", (unsigned long long *)&f[0], (unsigned long long *)&f[1], (unsigned long long *)&f[2], (unsigned long long *)&f[3]); return f; }();
                    static std::map<uint64_t, std::pair<uint32_t, uint32_t>> zahl; static bool fertig = false;
                    if (fw[3])
                    {
                        std::lock_guard<std::mutex> l(m);
                        if (t >= fw[0] && t < fw[1]) ++zahl[k].first; else if (t >= fw[2] && t < fw[3]) ++zahl[k].second;
                        else if (t >= fw[3] && !fertig) { fertig = true;
                            for (const auto &z : zahl) std::fprintf(stderr, "[texfenster] ra %08X id %llu: %u -> %u%s\n", uint32_t(z.first >> 20), (unsigned long long)(z.first & 0xFFFFFu), z.second.first, z.second.second, z.second.first == 0 && z.second.second ? "  ONLY AFTER" : ""); }
                    }
                    { std::lock_guard<std::mutex> l(m);
                      if (t < ab) vorher.insert(k);
                      else if (!vorher.count(k) && danach.insert(k).second && danach.size() < 200)
                          std::fprintf(stderr, "[texlog] t=%llu new: ra %08X id %u\n", (unsigned long long)t, GPR_U32(c, 31), GPR_U32(c, 4)); }
                    s_tex(r, c, rt);
                });
        }
        // TS2_CHALLOG=1 (research, PAL medal issue): the challenge score conditions (0x3B5E80 returns the challenge setup;
        // +0x1C entries of 0x14 bytes: +0 flags 0x80 time / 0x100 score, +4 type, +8 value per medal...), logged once per setup
        if (std::getenv("TS2_CHALLOG"))
        {
            static PS2Runtime::RecompiledFunction s_chs = runtime.lookupFunction(0x003B5E80u);
            if (s_chs)
                runtime.registerFunction(0x003B5E80u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    s_chs(r, c, rt);
                    const uint32_t v = GPR_U32(c, 2) & PS2_RAM_MASK; static std::set<uint32_t> gesehen;
                    if (v >= 0x100000u && v + 0x40u < PS2_RAM_SIZE && gesehen.insert(v).second && gesehen.size() < 40)
                    {
                        uint32_t e = 0, n = 0; std::memcpy(&e, r + v + 0x1C, 4); std::memcpy(&n, r + v + 0x20, 4); e &= PS2_RAM_MASK;
                        std::fprintf(stderr, "[chal] setup %06X entries %u at %06X:", v, n, e);
                        for (uint32_t k = 0; k < n && k < 12u && e + k * 0x14u + 0x14u < PS2_RAM_SIZE; ++k)
                        {
                            uint32_t w[5]; std::memcpy(w, r + e + k * 0x14u, 20);
                            std::fprintf(stderr, " [%08X %d %d %d %d]", w[0], (int)w[1], (int)w[2], (int)w[3], (int)w[4]);
                        }
                        std::fprintf(stderr, "\n");
                    }
                });
        }
        // Level start log (once per level): level number and player count from the game setup 0x4A9030.
        {
            static PS2Runtime::RecompiledFunction s_lstart = runtime.lookupFunction(kTs2PalBuild ? 0x00235600u : 0x002355B0u);
            if (s_lstart)
                runtime.registerFunction(kTs2PalBuild ? 0x00235600u : 0x002355B0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    // the level start first copies the pending setup 0x4A90C0 (0x90 bytes) over the game setup 0x4A9030
                    uint32_t w[24]; std::memcpy(w, r + ts2A(0x004A90C0u), sizeof w);
                    // Research: TS2_LEVEL_UMLEITEN="from:to" swaps the level number before the start (test route shortcut)
                    if (const char *e = std::getenv("TS2_LEVEL_UMLEITEN"); e && *e)
                    {
                        int von = 0, nach = 0;
                        if (std::sscanf(e, "%d:%d", &von, &nach) == 2 && ((int)w[18] == von || (von < 0 && (int)w[18] < 100 && (int)w[18] != nach)))
                        { const uint32_t z = (uint32_t)nach; std::memcpy(r + ts2A(0x004A90C0u) + 0x48u, &z, 4); std::memcpy(r + ts2A(0x004A9030u) + 0x48u, &z, 4); w[18] = z;   /* both setups: the intro cutscene is picked from 0x4A9030 (j2173: Chicago hung loading Siberia's CS_L_35) */ std::fprintf(stderr, "[levelstart] redirected %d -> %d\n", von, nach); }
                    }
                    std::fprintf(stderr, "[levelstart] level %d players %d +4=%d +8=%d +c=%d +4c=%d ra=%08X\n", (int)w[18], (int)w[0], (int)w[1], (int)w[2], (int)w[3], (int)w[19], GPR_U32(c, 31));
                    // MapMaker Story co-op: MapMaker maps play as level 100; in Story (category 4, +0x4C) the frontend
                    // always hands over 1 player. TS2_MM_KOOP=<2..4> sets the player count of the setup before the start.
                    if (w[19] == 4u && w[18] < 101u)
                    {
                        const int n = ts2KoopSpieler((int)w[18], (int)w[0]);
                        if (n != (int)w[0])
                        {
                            // +0 = players in game, +4 = human players (the forced 1-player block 0x235710 sets both to 1;
                            // j1415-j1420: with only +0 = 2 player 2 is created but never placed)
                            const uint32_t z = (uint32_t)n; std::memcpy(r + ts2A(0x004A90C0u), &z, 4);
                            static const bool k4 = [] { const char *e = std::getenv("TS2_KOOP_MENSCHEN"); return !(e && *e == '0'); }();
                            if (k4) std::memcpy(r + ts2A(0x004A90C0u) + 4u, &z, 4);
                        }
                    }
                    s_lstart(r, c, rt);
                    int32_t n; std::memcpy(&n, r + ((ts2G(0x2ABCu)) & PS2_RAM_MASK), 4);
                    std::fprintf(stderr, "[levelstart] -> players in game %d\n", (int)n);
                });
        }
        // Research: TS2_FIGURLOG=1 logs every character the game prepares (0x2C6260, a0 = master index) with the caller.
        if (std::getenv("TS2_FIGURLOG") && !kTs2PalBuild)
        {
            static PS2Runtime::RecompiledFunction s_fig = runtime.lookupFunction(0x002C6260u);
            if (s_fig)
                runtime.registerFunction(0x002C6260u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    std::fprintf(stderr, "[figur] index %d a1=%08X ra=%08X s0=%08X s1=%08X\n", (int)GPR_U32(c, 4), GPR_U32(c, 5), GPR_U32(c, 31), GPR_U32(c, 16), GPR_U32(c, 17));
                    s_fig(r, c, rt);
                });
            // 0x356168: enemy spawn (a0 = spawner, a2 = character index from the level list, slot = spawner +0xC)
            static PS2Runtime::RecompiledFunction s_spawn = runtime.lookupFunction(0x00356168u);
            if (s_spawn)
                runtime.registerFunction(0x00356168u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t sp = GPR_U32(c, 4) & PS2_RAM_MASK; uint32_t w[8] = {0};
                    if (sp + 32 < PS2_RAM_SIZE) std::memcpy(w, r + sp, 32);
                    std::fprintf(stderr, "[spawn] figur %d a3=%d spawner %08X [%08X %08X %08X slot %d %08X %08X] ra=%08X\n", (int)GPR_U32(c, 6), (int)GPR_U32(c, 7), GPR_U32(c, 4), w[0], w[1], w[2], (int)w[3], w[4], w[5], GPR_U32(c, 31));
                    s_spawn(r, c, rt);
                });
        }
        // MapMaker Story co-op, player starts: 0x241E60 resolves the start list of the level's setup (+0x14 list, 0x20
        // each, +0x18 pad -> +0x1C; +0x18 count). For MapMaker maps (level 100, setup 0x540FF0) the MapMaker fills that
        // list while loading, story maps carry one start, so player 2 gets none (j1414: starts at 0/0/0 and falls).
        // With TS2_MM_KOOP=n and TS2_KOOP_START=1 the list is copied to 0xB000 (0xA400 is Chicago) right before it is
        // resolved, and every start gets n - 1 twins at the end, one per extra player.
        if (!kTs2PalBuild)
        {
            static PS2Runtime::RecompiledFunction s_starts = runtime.lookupFunction(0x00241E60u);
            if (s_starts)
                runtime.registerFunction(0x00241E60u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    uint32_t lv = 0, mode = 0, anz = 0; std::memcpy(&lv, r + ts2A(0x004A9030u) + 0x48u, 4); std::memcpy(&mode, r + ts2A(0x004A9030u) + 0x4Cu, 4);
                    std::memcpy(&anz, r + ts2G(0x2ABCu), 4);
                    if (lv == 100u)
                    {
                        uint32_t sp = 0, sn = 0; std::memcpy(&sp, r + ts2A(0x00540FF0u) + 0x14u, 4); std::memcpy(&sn, r + ts2A(0x00540FF0u) + 0x18u, 4); sp &= PS2_RAM_MASK;
                        std::fprintf(stderr, "[koop] MapMaker starts: %u at %08X (mode %u, players %u)\n", sn, sp, mode, anz);
                        for (uint32_t k = 0; k < sn && k < 8u && sp >= 0x10000u; ++k)
                        { uint32_t e[8]; std::memcpy(e, r + sp + k * 0x20u, 32); std::fprintf(stderr, "[koop]  start %u: %08X %08X %08X %08X %08X %08X %08X %08X\n", k, e[0], e[1], e[2], e[3], e[4], e[5], e[6], e[7]); }
                        // j1419: doubling the whole list did not give player 2 a start (it holds objects too); research only
                        static const bool kstart = [] { const char *e = std::getenv("TS2_KOOP_LISTE"); return e && *e == '1'; }();
                        if (kstart && mode == 4u && anz >= 2u && anz <= 4u && sn >= 1u && sn <= 16u && sp >= 0x10000u && sp != 0xB000u)
                        {
                            std::memmove(r + 0xB000u, r + sp, sn * 0x20u);
                            uint32_t neuN = sn;
                            for (uint32_t extra = 1; extra < anz; ++extra) for (uint32_t k = 0; k < sn; ++k) { std::memcpy(r + 0xB000u + neuN * 0x20u, r + sp + k * 0x20u, 0x20u); ++neuN; }
                            const uint32_t np = 0xB000u; std::memcpy(r + ts2A(0x00540FF0u) + 0x14u, &np, 4); std::memcpy(r + ts2A(0x00540FF0u) + 0x18u, &neuN, 4);
                            std::fprintf(stderr, "[koop] MapMaker starts doubled: %u -> %u\n", sn, neuN);
                        }
                    }
                    s_starts(r, c, rt);
                });
        }
        ts2rufz::alle(runtime);
        // Tests (1 Dec): TS2_START_PAD=<pad id> puts player 1 at that pad instead of the setup's start. 0x2B8D38 reads the
        // start pad through 0x273838 (pad id -> pad, position +0xC..) at 0x2B8F0C and then lets the game find the room
        // itself (moveFindRoom 0x2B0730 -> info +0x8A0/+0x8A4, prop +0x14), so the world is drawn normally there.
        if (const char *e = std::getenv("TS2_START_PAD"); e && *e)
        {
            // PAL (SLES-508.77): same function at 0x273E58, return address 0x2B95AC (pal/notizen/adresskarte_code.txt)
            static PS2Runtime::RecompiledFunction s_padHol = runtime.lookupFunction(kTs2PalBuild ? 0x273E58u : 0x00273838u);
            static const int32_t s_startPad = (int32_t)std::strtol(e, nullptr, 0);
            if (s_padHol)
                runtime.registerFunction(kTs2PalBuild ? 0x273E58u : 0x00273838u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    uint32_t feld = 0; std::memcpy(&feld, r + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK;
                    if (GPR_U32(c, 31) == (kTs2PalBuild ? 0x2B95ACu : 0x002B8F14u) && (GPR_U32(c, 16) & PS2_RAM_MASK) == feld)
                    {
                        std::fprintf(stderr, "[start] player 1 start pad %d -> %d (TS2_START_PAD)\n", (int)GPR_U32(c, 4), s_startPad);
                        SET_GPR_U32(c, 4, (uint32_t)s_startPad);
                        s_padHol(r, c, rt);
                        // TS2_START_OFS="dx:dy:dz[:facing]": copy the pad to 0xBC00 (free low RAM, 0xB000 is the MapMaker start
                        // list) and move it, for objects without a pad on the right side (roof MG: the pad is at its muzzle).
                        if (const char *o = std::getenv("TS2_START_OFS"); o && *o)
                        {
                            const uint32_t pad = GPR_U32(c, 2) & PS2_RAM_MASK; float d[4] = {0, 0, 0, 0}; bool dreh = false;
                            { char *q = const_cast<char *>(o); for (int k = 0; k < 4 && *q; ++k) { d[k] = std::strtof(q, &q); if (k == 3) dreh = true; if (*q == ':') ++q; else break; } }
                            if (pad >= 0x100000u && pad + 0x20u < PS2_RAM_SIZE)
                            {
                                std::memcpy(r + 0xBC00u, r + pad, 0x20u); float f[4]; std::memcpy(f, r + 0xBC00u + 0xCu, 16);
                                f[0] += d[0]; f[1] += d[1]; f[2] += d[2]; if (dreh) f[3] = d[3]; std::memcpy(r + 0xBC00u + 0xCu, f, 16);
                                SET_GPR_U32(c, 2, 0xBC00u);
                                std::fprintf(stderr, "[start] pad moved to %.2f %.2f %.2f facing %.2f (TS2_START_OFS)\n", f[0], f[1], f[2], f[3]);
                            }
                        }
                        return;
                    }
                    s_padHol(r, c, rt);
                });
        }
        // MapMaker Story co-op, the real fix (j1425): 0x2B9D20(info) puts a player into the level at its start position
        // info +0xF0..+0x104 (position + facing) and sets up character, camera and HUD from there. It is called once per
        // player (from 0x243FFC). MapMaker story maps carry one start, so player 2 arrives with +0xF0.. = 0 and falls
        // from 0/0/0 into the void. TS2_KOOP_START=1: before player 2..4 is put in, an empty start is filled with
        // player 1's start, moved 1 m sideways per extra player. The game then does everything else itself.
        if (!kTs2PalBuild)
        {
            static PS2Runtime::RecompiledFunction s_spawnSpieler = runtime.lookupFunction(0x002B9D20u);
            if (s_spawnSpieler)
                runtime.registerFunction(0x002B9D20u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static const bool an = [] { const char *e = std::getenv("TS2_KOOP_START"); return e && *e == '1'; }();
                    uint32_t lv = 0, mode = 0, anz = 0, feld = 0;
                    std::memcpy(&lv, r + ts2A(0x004A9030u) + 0x48u, 4); std::memcpy(&mode, r + ts2A(0x004A9030u) + 0x4Cu, 4);
                    std::memcpy(&anz, r + ts2G(0x2ABCu), 4); std::memcpy(&feld, r + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK;
                    const uint32_t info = GPR_U32(c, 4) & PS2_RAM_MASK;
                    {
                        float m6[6] = {0}; if (info >= 0x100000u && info + 0x110u < PS2_RAM_SIZE) std::memcpy(m6, r + info + 0xF0u, 24);
                        std::fprintf(stderr, "[koop] put-in 0x2B9D20 info %08X (array %08X, n %u) level %u mode %u start (%.1f %.1f %.1f) ra=%08X\n", info, feld, anz, lv, mode, m6[0], m6[1], m6[2], GPR_U32(c, 31));
                    }
                    if (an && lv == 100u && mode == 4u && anz >= 2u && anz <= 4u && feld >= 0x100000u && info > feld && info < feld + anz * 0xD60u && (info - feld) % 0xD60u == 0u)
                    {
                        const uint32_t k = (info - feld) / 0xD60u;
                        float mein[6], erst[6]; std::memcpy(mein, r + info + 0xF0u, 24); std::memcpy(erst, r + feld + 0xF0u, 24);
                        const bool leer = mein[0] == 0.f && mein[1] == 0.f && mein[2] == 0.f;
                        const bool erstOk = std::isfinite(erst[0]) && (erst[0] != 0.f || erst[2] != 0.f);
                        if (leer && erstOk)
                        {
                            erst[0] += 1.0f * (float)k; std::memcpy(r + info + 0xF0u, erst, 24);
                            std::fprintf(stderr, "[koop] player %u gets player 1's start (%.1f %.1f %.1f)\n", k + 1, erst[0], erst[1], erst[2]);
                        }
                    }
                    // TS2_START_POS="x:y:z" (tests, 1 Dec): player 1 is put into the level at this position instead of the setup's
                    // start; the game does the rest (room, camera, HUD), so a test can begin right at a turret or minigame
                    if (const char *sp = std::getenv("TS2_START_POS"); sp && *sp && info == feld && info >= 0x100000u && info + 0x110u < PS2_RAM_SIZE)
                    {
                        float pz[3]; if (std::sscanf(sp, "%f:%f:%f", &pz[0], &pz[1], &pz[2]) == 3) { std::memcpy(r + info + 0xF0u, pz, 12);
                            std::fprintf(stderr, "[start] player 1 put in at %.2f %.2f %.2f (TS2_START_POS)\n", pz[0], pz[1], pz[2]); }
                    }
                    s_spawnSpieler(r, c, rt);
                });
        }
        // Research: TS2_DATEILOG=<text> logs every file the game looks up in its archives (0x231D50, a0 = name) whose
        // name contains <text> (e.g. chrimage = character portraits), with the caller.
        if (const char *e = std::getenv("TS2_DATEILOG"); e && *e)
        {
            static PS2Runtime::RecompiledFunction s_datei = runtime.lookupFunction(0x00231D50u);
            static std::string s_muster = e;
            if (s_datei)
                runtime.registerFunction(0x00231D50u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t a0 = GPR_U32(c, 4) & PS2_RAM_MASK; char nm[96] = {0};
                    for (int k = 0; k < 95 && a0 + k < PS2_RAM_SIZE; ++k) { nm[k] = static_cast<char>(r[a0 + k]); if (!nm[k]) break; }
                    if (std::strstr(nm, s_muster.c_str())) std::fprintf(stderr, "[datei] %s ra=%08X\n", nm, GPR_U32(c, 31));
                    s_datei(r, c, rt);
                });
        }
        // Research: TS2_RUFRING=1 starts a host thread that every 4 s prints which guest calls dominate the call ring
        // (from -> to, last 4096 calls). Works while the game thread is stuck, unlike the VBlank reports.
        if (std::getenv("TS2_RUFRING"))
        {
            static std::thread s_ring([] {
                for (;;)
                {
                    std::this_thread::sleep_for(std::chrono::seconds(4));
                    const uint32_t end = g_ps2xCallRingPos.load(std::memory_order_relaxed);
                    std::map<std::pair<uint32_t, uint32_t>, uint32_t> h;
                    for (uint32_t k = (end > 4096u ? end - 4096u : 0u); k < end; ++k) ++h[{g_ps2xCallRing[k & 4095u].from, g_ps2xCallRing[k & 4095u].to}];
                    std::vector<std::pair<uint32_t, std::pair<uint32_t, uint32_t>>> v; for (const auto &[k, n] : h) v.push_back({n, k});
                    std::sort(v.rbegin(), v.rend());
                    std::fprintf(stderr, "[rufring] pos %u:", end);
                    for (size_t i = 0; i < v.size() && i < 10; ++i) std::fprintf(stderr, " %08X->%08X x%u", v[i].second.first, v[i].second.second, v[i].first);
                    std::fprintf(stderr, "\n");
                }
            });
            s_ring.detach();
        }
        // Research: SOTC_COUNT_FUNCS=0xADDR,... counts calls of guest functions, SOTC_CALLERS=1 adds a $ra histogram
        // (printed every 500 VBlanks by harnessOnVBlank). The counting code existed, the switch was never wired up.
        if (const char *e = std::getenv("SOTC_COUNT_FUNCS"); e && *e)
        {
            g_countCallers = std::getenv("SOTC_CALLERS") != nullptr;
            std::string t = e; size_t p0 = 0;
            while (p0 < t.size() && g_countN < kCountSlots)
            {
                size_t k = t.find(',', p0); if (k == std::string::npos) k = t.size();
                const uint32_t ad = static_cast<uint32_t>(std::strtoul(t.substr(p0, k - p0).c_str(), nullptr, 16));
                if (PS2Runtime::RecompiledFunction f = ad ? runtime.lookupFunction(ad) : nullptr)
                { g_countOrig[g_countN] = f; g_countAddr[g_countN] = ad; runtime.registerFunction(ad, g_countTramps[g_countN]); ++g_countN; }
                p0 = k + 1;
            }
            std::fprintf(stderr, "[zaehler] %d functions counted%s\n", g_countN, g_countCallers ? " with callers" : "");
        }
        // Bone-tree guard (19 Nov, arcade "Story" on Planet X hung for ever): 0x26A940 walks a skeleton recursively, node
        // index a2 in an array of 0x90-byte nodes that ends at the header *(a0) (word = node count): +0 type, +1 matrix,
        // +3 first child, +4 next sibling (signed bytes, -1 = none). The self-recursion is inside the generated function,
        // so the whole tree is checked once at the outside call: every index must be below the count and no node may be
        // reached twice (a cycle made the walk run away until the stack pointer was garbage). A broken tree is logged
        // (object, count, first bad index) and skipped, the rest of the level loads. TS2_KNOCHEN_SCHUTZ=1 = on (research only, default off). USA only.
        if (!kTs2PalBuild)
        {
            static PS2Runtime::RecompiledFunction s_knochen = runtime.lookupFunction(0x0026A940u);
            static const bool kAn = [] { const char *e = std::getenv("TS2_KNOCHEN_SCHUTZ"); return e && *e == '1'; }();   // research only (arcade Story); ON IN NORMAL PLAY IT SKIPPED REAL SKELETONS (1.3.0 picture bug, 19 Nov): off by default
            if (s_knochen && kAn)
                runtime.registerFunction(0x0026A940u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t a0 = GPR_U32(c, 4) & PS2_RAM_MASK, idx = GPR_U32(c, 6);
                    uint32_t hdr = 0; if (a0 + 4u <= PS2_RAM_SIZE) std::memcpy(&hdr, r + a0, 4); hdr &= PS2_RAM_MASK;
                    uint32_t n = 0; if (hdr + 4u <= PS2_RAM_SIZE) std::memcpy(&n, r + hdr, 4);
                    bool ok = hdr >= 0x1000u && n > 0u && n <= 512u && idx < n && hdr >= n * 0x90u;
                    int schlecht = -1;
                    // the walk runs for every animated object every frame: a tree checked once (same header, count and
                    // start) is not checked again
                    static std::unordered_map<uint32_t, uint32_t> geprueft;
                    const uint32_t schluessel = (n << 8) | (idx & 0xFFu);
                    if (ok) { const auto it = geprueft.find(hdr); if (it != geprueft.end() && it->second == schluessel) { s_knochen(r, c, rt); return; } }
                    if (ok)
                    {
                        const uint32_t basis = hdr - n * 0x90u;
                        // real cycle test (grey = on the current path), so a node shared by two branches is allowed
                        std::vector<uint8_t> farbe(n, 0); std::vector<std::pair<uint32_t, int>> stapel{{idx, 0}};
                        while (!stapel.empty() && ok)
                        {
                            auto &[k, schritt] = stapel.back();
                            if (schritt == 0) { if (farbe[k] == 1) { ok = false; schlecht = static_cast<int>(k); break; } if (farbe[k] == 2) { stapel.pop_back(); continue; } farbe[k] = 1; }
                            if (schritt >= 2) { farbe[k] = 2; stapel.pop_back(); continue; }
                            const uint8_t *nd = r + basis + k * 0x90u;
                            const int8_t x = static_cast<int8_t>(nd[schritt == 0 ? 3 : 4]);
                            const uint32_t kk = k; ++schritt;
                            if (x >= 0)
                            {
                                if (static_cast<uint32_t>(x) >= n) { ok = false; schlecht = static_cast<int>(kk); break; }
                                if (farbe[x] == 1) { ok = false; schlecht = static_cast<int>(x); break; }
                                if (farbe[x] == 0) stapel.push_back({static_cast<uint32_t>(x), 0});
                            }
                        }
                    }
                    if (!ok)
                    {
                        static int lg = 0;
                        if (lg++ < 20)
                        {
                            std::fprintf(stderr, "[knochen] broken skeleton skipped: object %06X header %06X nodes %u start %u bad %d ra=%08X gp=%08X sp=%08X\n", a0, hdr, n, idx, schlecht, GPR_U32(c, 31), GPR_U32(c, 28), GPR_U32(c, 29));
                            // object words and any pointer in them that leads to readable text (model / file names)
                            for (uint32_t w = 0; w < 24u && a0 + 4u * w + 4u <= PS2_RAM_SIZE; ++w)
                            {
                                uint32_t v = 0; std::memcpy(&v, r + a0 + 4u * w, 4);
                                char txt[40] = {0}; const uint32_t pv = v & PS2_RAM_MASK;
                                if (pv > 0x100000u && pv + 32u < PS2_RAM_SIZE) { int k = 0; for (; k < 32; ++k) { const char ch = static_cast<char>(r[pv + k]); if (ch == 0) break; if (ch < 32 || ch > 126) { k = -1; break; } txt[k] = ch; } if (k < 4) txt[0] = 0; }
                                std::fprintf(stderr, "[knochen]   +%02X %08X %s\n", 4u * w, v, txt);
                            }
                            if (n > 0u && n <= 512u && hdr >= n * 0x90u && schlecht >= 0)
                            {
                                const uint8_t *nd = r + hdr - n * 0x90u + static_cast<uint32_t>(schlecht) * 0x90u;
                                std::fprintf(stderr, "[knochen]   node %d: type %d matrix %d child %d sibling %d\n", schlecht, static_cast<int8_t>(nd[0]), static_cast<int8_t>(nd[1]), static_cast<int8_t>(nd[3]), static_cast<int8_t>(nd[4]));
                            }
                        }
                        c->pc = GPR_U32(c, 31); return;
                    }
                    if (geprueft.size() > 4096u) geprueft.clear();
                    geprueft[hdr] = schluessel;
                    s_knochen(r, c, rt);
                });
        }
        // #32: the game's pad read (scePadRead, pad 1) calls the mouse / modern pad aiming on the game thread
        if (ts2MausAmPad())
            g_ps2xPadLeseHaken.store([](uint8_t *r) {
                if (ts2netplay::aktiv()) return;
                const uint64_t t = g_ps2xInputTick.load(std::memory_order_relaxed);
                std::lock_guard<std::mutex> ml(g_ts2MausMx); maus::s_ausPad = true; maus::tick(r, t); maus::s_ausPad = false; g_ts2PadLeseTick.store(t, std::memory_order_relaxed);
            });
        // 0x24FFF8 (menu background animation, runs every frame in the menus): wraps animation phases with a float loop
        // "while (1.0 <= phase) phase -= 1.0". A phase of +inf / >= 2^24 never gets smaller -> the game thread spins
        // forever. Seen in the Online+ lobby about every second run (regression suite, haenger735-737). Before each call
        // the object's float words that are not finite or absurdly large are logged once and reset to 0.
        {
            static PS2Runtime::RecompiledFunction s_menuAnim = runtime.lookupFunction(0x0024FFF8u);
            static const bool aus = [] { const char *e = std::getenv("TS2_ANIM_SCHUTZ"); return e && *e == '0'; }();
            if (s_menuAnim && !aus)
                runtime.registerFunction(0x0024FFF8u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t o = GPR_U32(c, 4) & PS2_RAM_MASK;
                    if (o >= 0x100000u && o + 0x200u < PS2_RAM_SIZE)
                        for (uint32_t k : {0xE8u, 0x140u, 0x170u, 0x178u})   // phases of the two elements (+0xC0, stride 0x58, +0x28) and the timers
                        {
                            float v; std::memcpy(&v, r + o + k, 4);
                            if (!std::isfinite(v) || std::fabs(v) > 1048576.f)
                            {
                                static std::atomic<int> s_n{0};
                                float t170, t174, t178; std::memcpy(&t170, r + o + 0x170, 4); std::memcpy(&t174, r + o + 0x174, 4); std::memcpy(&t178, r + o + 0x178, 4);
                                if (s_n.fetch_add(1) < 20)
                                    std::fprintf(stderr, "[anim-schutz] object 0x%06X phase +0x%03X = %g -> 0 (+170 %g +174 %g +178 %g) ra=0x%08X\n", o, k, v, t170, t174, t178, GPR_U32(c, 31));
                                const float z = 0.f; std::memcpy(r + o + k, &z, 4);
                            }
                        }
                    // The loop itself yields to the scheduler (checkpoint) and resumes here with pc = 0x2501E0 and the
                    // phase in f0: a value that subtracting 1.0 cannot shrink (inf, NaN-free huge) is wrapped directly.
                    if (c->pc == 0x002501E0u && (!std::isfinite(c->f[0]) || c->f[0] >= 8388608.f))
                    {
                        static std::atomic<int> s_m{0};
                        if (s_m.fetch_add(1) < 20)
                            std::fprintf(stderr, "[anim-schutz] phase loop f0=%g f1=%g object 0x%06X -> 0\n", c->f[0], c->f[1], GPR_U32(c, 7) & PS2_RAM_MASK);
                        c->f[0] = 0.f;
                    }
                    s_menuAnim(r, c, rt);
                });
        }
        // Resume entry of the phase loop (the scheduler continues a function at its checkpoint pc through this table entry)
        {
            static PS2Runtime::RecompiledFunction s_resume = runtime.lookupFunction(0x002501E0u);
            std::fprintf(stderr, "[anim-schutz] resume entry 0x2501E0 %s\n", s_resume ? "found" : "not in the table");
            if (s_resume)
                runtime.registerFunction(0x002501E0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static std::atomic<int> s_k{0};
                    if (!std::isfinite(c->f[0]) || c->f[0] >= 8388608.f || s_k.load() < 3)
                    {
                        if (s_k.fetch_add(1) < 20)
                            std::fprintf(stderr, "[anim-schutz] resume f0=%g f1=%g object 0x%06X\n", c->f[0], c->f[1], GPR_U32(c, 7) & PS2_RAM_MASK);
                        if (!std::isfinite(c->f[0]) || c->f[0] >= 8388608.f) c->f[0] = 0.f;
                    }
                    s_resume(r, c, rt);
                });
        }
        // The aim-mode crosshair itself (round bracket crosshair at +0x8B8/+0x8BC, found by skipping candidates, ts2_674):
        // hidden while the mouse aims with the permanent aim mode, the port's centre crosshair is the only one.
        // Zooming keeps it (sniper scope).
        {
            static PS2Runtime::RecompiledFunction s_kreuz = runtime.lookupFunction(0x00335B90u);
            if (s_kreuz)
                runtime.registerFunction(0x00335B90u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    if (g_ts2EigenesZiel.load(std::memory_order_relaxed)) { c->pc = GPR_U32(c, 31); return; }
                    {   // TS2_HUDTICK_LOG=tick (crosshair research): arguments and free-aim offset at that tick
                        static const long long tl = [] { const char *e = std::getenv("TS2_HUDTICK_LOG"); return e ? std::atoll(e) : -1LL; }();
                        if (tl >= 0 && static_cast<long long>(g_ps2xInputTick.load(std::memory_order_relaxed)) == tl)
                        { uint32_t pb = 0; std::memcpy(&pb, r + ts2impact::kSpielerZeiger, 4); pb &= PS2_RAM_MASK; float sx = 0.f, sy = 0.f;
                          if (pb >= 0x100000u && pb < PS2_RAM_SIZE - 0x900u) { std::memcpy(&sx, r + pb + 0x8B8u, 4); std::memcpy(&sy, r + pb + 0x8BCu, 4); }
                          std::fprintf(stderr, "[kreuz2] t=%lld ra=%08x a0=%08x a1=%08x a2=%08x a3=%08x f12=%.3f f13=%.3f f14=%.3f f15=%.3f sway %.4f %.4f\n", tl, GPR_U32(c, 31),
                                       GPR_U32(c, 4), GPR_U32(c, 5), GPR_U32(c, 6), GPR_U32(c, 7), c->f[12], c->f[13], c->f[14], c->f[15], sx, sy);
                          // issue #21: the shot direction is forward + sway * k * cam+0x320 (x) / cam+0x31C (y), k = *(gp-0x6AF8) (0x2BC5CC)
                          { uint32_t cam = 0; std::memcpy(&cam, r + 0x0059DB7Cu, 4); cam &= PS2_RAM_MASK; float k = 0.f, k2 = 0.f, k3 = 0.f; std::memcpy(&k, r + 0x005996F8u, 4); std::memcpy(&k2, r + 0x005996FCu, 4); std::memcpy(&k3, r + 0x005996F4u, 4);
                            if (cam >= 0x100000u && cam < PS2_RAM_SIZE - 0x400u) { float cx = 0.f, cy = 0.f; std::memcpy(&cx, r + cam + 0x320u, 4); std::memcpy(&cy, r + cam + 0x31Cu, 4);
                              std::fprintf(stderr, "[kreuz3] cam %06x +320 %.5f +31C %.5f k(-6AF8) %.5f (-6AF4) %.5f (-6AFC) %.5f\n", cam, cx, cy, k, k2, k3); } } }
                    }
                    // Issues #20/#21: hand the crosshair centre to the bridge, so its HUD edge rule leaves it where the shots go.
                    // Measured (j1516): centre x = 320 + offset * 203.3 (640 coordinates; offset 0.9991 -> 523), y = 224 + offset * 178.2 (j1518: 0.9987 -> 402; PAL 202.8, j1526/27). TS2_KREUZ_FIX=0 = off.
                    {
                        static const bool an = [] { const char *e = std::getenv("TS2_KREUZ_FIX"); return !(e && *e == '0'); }();
                        uint32_t pb = 0; std::memcpy(&pb, r + ts2impact::kSpielerZeiger, 4); pb &= PS2_RAM_MASK;
                        if (g_ts2RuhigZiel.load(std::memory_order_relaxed) && pb >= 0x100000u && pb < PS2_RAM_SIZE - 0x900u) { const float null = 0.f; std::memcpy(r + pb + 0x8B8u, &null, 4); std::memcpy(r + pb + 0x8BCu, &null, 4); }   // issue #35
                        if (an && pb >= 0x100000u && pb < PS2_RAM_SIZE - 0x900u)
                        { float sx = 0.f, sy = 0.f; std::memcpy(&sx, r + pb + 0x8B8u, 4); std::memcpy(&sy, r + pb + 0x8BCu, 4);
                          if (std::isfinite(sx) && std::isfinite(sy) && std::fabs(sx) <= 1.5f && std::fabs(sy) <= 1.5f) ps2xKreuzPunkt(320.f + sx * 203.3f, 224.f + sy * (kTs2PalBuild ? 202.8f : 178.2f)); }
                    }
                    s_kreuz(r, c, rt);
                });
        }
        // PAL: the aim-mode crosshair is 0x3362B0 there (pattern match, 20 Nov), player pointer 0x59EAAC. Only the crosshair
        // centre is handed to the bridge (issues #20/#21); the rest of the USA aim block above is not ported yet.
        // The player offsets +0x8B8/+0x8BC are taken over from USA unchecked -> to be confirmed in the PAL test.
        if (kTs2PalBuild)
        {
            static PS2Runtime::RecompiledFunction s_kreuzPal = runtime.lookupFunction(0x003362B0u);
            if (s_kreuzPal)
                runtime.registerFunction(0x003362B0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static const bool an = [] { const char *e = std::getenv("TS2_KREUZ_FIX"); return !(e && *e == '0'); }();
                    uint32_t pb = 0; std::memcpy(&pb, r + 0x0059EAACu, 4); pb &= PS2_RAM_MASK;
                    if (g_ts2RuhigZiel.load(std::memory_order_relaxed) && pb >= 0x100000u && pb < PS2_RAM_SIZE - 0x900u) { const float null = 0.f; std::memcpy(r + pb + 0x8B8u, &null, 4); std::memcpy(r + pb + 0x8BCu, &null, 4); }   // issue #35
                    if (an && pb >= 0x100000u && pb < PS2_RAM_SIZE - 0x900u)
                    { float sx = 0.f, sy = 0.f; std::memcpy(&sx, r + pb + 0x8B8u, 4); std::memcpy(&sy, r + pb + 0x8BCu, 4);
                      if (std::isfinite(sx) && std::isfinite(sy) && std::fabs(sx) <= 1.5f && std::fabs(sy) <= 1.5f) ps2xKreuzPunkt(320.f + sx * 203.3f, 224.f + sy * (kTs2PalBuild ? 202.8f : 178.2f));
                      static const long long tl = [] { const char *e = std::getenv("TS2_HUDTICK_LOG"); return e ? std::atoll(e) : -1LL; }();
                      if (tl >= 0 && static_cast<long long>(g_ps2xInputTick.load(std::memory_order_relaxed)) == tl) std::fprintf(stderr, "[kreuz2] t=%lld pal sway %.4f %.4f\n", tl, sx, sy); }
                    s_kreuzPal(r, c, rt);
                });
        }
        // TS2_SKIP_FN=addr,addr (diagnosis): these game functions return at once
        if (const char *e = std::getenv("TS2_SKIP_FN"))
        {
            std::string all(e); size_t p0 = 0;
            while (p0 < all.size())
            {
                const size_t q = all.find(',', p0); const uint32_t a = static_cast<uint32_t>(std::strtoul(all.substr(p0, q == std::string::npos ? std::string::npos : q - p0).c_str(), nullptr, 16));
                if (a)
                {   // TS2_SKIP_FN_AB=<tick> (4 Dec): skip only from that tick on (functions also used while loading), up to 8
                    static int n = 0;
                    static const PS2Runtime::RecompiledFunction tab[8] = {ts2skip::fn<0>, ts2skip::fn<1>, ts2skip::fn<2>, ts2skip::fn<3>,
                                                                          ts2skip::fn<4>, ts2skip::fn<5>, ts2skip::fn<6>, ts2skip::fn<7>};
                    if (const char *e2 = std::getenv("TS2_SKIP_FN_AB")) ts2skip::ab = std::strtoull(e2, nullptr, 10);
                    if (n < 8) { ts2skip::orig[n] = runtime.lookupFunction(a); runtime.registerFunction(a, tab[n]); ++n; }
                    std::fprintf(stderr, "[skip] %08x from tick %llu\n", a, (unsigned long long)ts2skip::ab);
                }
                if (q == std::string::npos) break; p0 = q + 1;
            }
        }
        // Aim-mode HUD (wobbling crosshair at the free-aim point +0x8B8/+0x8BC, player object): skipped while the mouse aims
        {
            static PS2Runtime::RecompiledFunction s_zielHud = runtime.lookupFunction(0x002E18E8u);
            if (s_zielHud)
                runtime.registerFunction(0x002E18E8u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static unsigned n = 0, weg = 0; const bool aus = g_ts2EigenesZiel.load(std::memory_order_relaxed);
                    if (g_ts2RuhigZiel.load(std::memory_order_relaxed)) { uint32_t pz = 0; std::memcpy(&pz, r + ts2impact::kSpielerZeiger, 4); pz &= PS2_RAM_MASK; if (pz >= 0x100000u && pz < PS2_RAM_SIZE - 0x900u) { const float null = 0.f; std::memcpy(r + pz + 0x8B8u, &null, 4); std::memcpy(r + pz + 0x8BCu, &null, 4); } }   // issue #35
                    if (aus) ++weg;
                    if (++n == 1 || n % 600 == 0) std::fprintf(stderr, "[zielhud] %u calls, %u hidden\n", n, weg);
                    {   // TS2_HUDTICK_LOG=tick (crosshair research): free-aim offset of the player at that tick
                        static const long long tl = [] { const char *e = std::getenv("TS2_HUDTICK_LOG"); return e ? std::atoll(e) : -1LL; }();
                        if (tl >= 0 && static_cast<long long>(g_ps2xInputTick.load(std::memory_order_relaxed)) == tl)
                        { uint32_t pb = 0; std::memcpy(&pb, r + ts2impact::kSpielerZeiger, 4); pb &= PS2_RAM_MASK; float sx = 0.f, sy = 0.f;
                          if (pb >= 0x100000u && pb < PS2_RAM_SIZE - 0x900u) { std::memcpy(&sx, r + pb + 0x8B8u, 4); std::memcpy(&sy, r + pb + 0x8BCu, 4); }
                          std::fprintf(stderr, "[kreuz] t=%lld sway %.4f %.4f\n", tl, sx, sy); }
                    }
                    if (aus) { c->pc = GPR_U32(c, 31); return; }
                    s_zielHud(r, c, rt);
                });
        }
        runtime.registerFunction(0x0044E248u, sceMtapPortOpen_0x44e248);
        runtime.registerFunction(0x0044E2B8u, sceMtapPortClose_0x44e2b8);
        runtime.registerFunction(0x0044E328u, sceMtapGetConnection_0x44e328);
        g_ps2xGameGParamAddr = 0x0056A250u;   // sceGsResetGraph runs as original code and writes the video mode there   // libcdvd without a server -> ISO9660
        startWatchdog(runtime);
#if defined(__linux__)
        haenger::start(runtime);   // Hang report into the log (without gdb)
#endif
        startMemWatch(runtime);      // SOTC_MEMWATCH=0xADDR,...
        startWriteProtect(runtime);  // SOTC_WPROT=0xADDR
        startTestHarness(runtime);
        sotc_prof::start();
        // Test harness: until the game's VBlank handler is known, poll the VSync counters from a thread of our own.
        PS2Runtime *rt = &runtime;
        // Netplay (TS2_NETPLAY) and the deterministic runtime: all per-VBlank work runs on the EE thread at the VBlank
        // itself (g_ps2xVblankHookEe, EeScheduler), not on this polling thread, so it lands at the same point of the
        // game on every PC. Without them nothing changes.
        if (std::getenv("TS2_NETPLAY") && *std::getenv("TS2_NETPLAY")) { ts2SetEnv("PS2X_DETERMINISTIC", "1"); }
        s_eeTakt = [] { const char *e = std::getenv("PS2X_DETERMINISTIC"); return e && *e == '1'; }();
        if (s_eeTakt)
        {
            s_eeRt = rt; ts2netplay::start();
            g_ps2xVblankHookEe = [](uint64_t t) { ++g_vblankHits; ts2VblankBuendel(s_eeRt, t); ts2netplay::tick(s_eeRt->memory().getRDRAM(), t); };
        }
        else ts2lobby::start();   // online co-op lobby (Online+ hub page), only outside netplay
        std::thread([rt]() {
            uint64_t last = 0;
            for (;;)
            {
                const uint64_t t = rt->memory().gs().vsyncTick.load();
                ts2RufStat(t);
                if (t != last) { last = t; ++g_vblankHits; if (!s_eeTakt) ts2VblankBuendel(rt, t); }
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
        }).detach();
        // ---- Online+ edition: own entry "Online+" in the game's main menu ----
        // The main menu is built by 0x3F35F0: five items via 0x24C8E0 (create item in menu, 0x23, 0x100), text pointer at
        // item+0x20, style 0x15/3 at +0x1C/+0x24, width from 0x2533F8 at +0x34, 5 at +0x38, handler at +0x30; then
        // 0x253498 lays the menu out. We add a sixth item right before that layout call, with the same functions, so it
        // looks and navigates like the original ones. Its handler (a free slot in the code table) asks the bridge to
        // open the Online+ page (server browser, stats, settings). Text lives at 0xF0000 (always unused RAM).
        // 2 Dec rework (user: "Co-op Story" and "Multiplayer" in the first main menu): the online menu, lobby and direct start
        // are there in BOTH editions (the launcher sets PS2XGS_ONLINE=1 for both). Only the Online+ extras stay Online+:
        // "Profile & Ranks", the rank/XP panel (and in the bridge: impact effects, XP, unlock all).
        static const bool s_plus = [] { const char *ed = std::getenv("PS2XGS_EDITION"); return ed && std::string(ed) == "onlineplus"; }();
        if (const char *on = std::getenv("PS2XGS_ONLINE"); s_plus || (on && *on == '1'))
        {
            static PS2Runtime::RecompiledFunction s_origMenu = runtime.lookupFunction(0x003F35F0u);
            static PS2Runtime::RecompiledFunction s_origLayout = runtime.lookupFunction(0x00253498u);
            static PS2Runtime::RecompiledFunction s_neuItem = runtime.lookupFunction(0x0024C8E0u);
            static PS2Runtime::RecompiledFunction s_breite = runtime.lookupFunction(0x002533F8u);
            static std::atomic<bool> s_baue{false};
            // Online+ lobby (see below): descriptor, builder and item handler addresses, texts, build state
            // (handlers must live inside the generated function table 0x200000..0x499F20: unused padding words after
            //  "jr ra" in the menu code serve as addresses - never executed as code)
            constexpr uint32_t kLobbyDesc = 0x000F1000u, kLobbyBau = 0x003E039Cu, kLobbyText = 0x000F0200u;
            static const uint32_t kLobbyItemAdr[6] = {0x003E04BCu, 0x003E07FCu, 0x003E0A94u, 0x003E0EDCu, 0x003E10D4u, 0x003E15B4u};
            static const char *kLobbyEintraege[] = {"Quick Match", "Server Browser", "Gateways", "Bot Match", "Profile & Ranks", "Back"};
            constexpr int kLobbyN = 6;
            static bool s_lobbyBau = false; static std::vector<uint32_t> s_lobbyItems; static uint32_t s_lobbyMenu = 0;
            // in-game server browser (same technique): 6 server rows + Refresh + Back; rows are refreshed in place
            static auto opName = []() {
                std::string name = "Player";

                        {
                            const char *xdg = std::getenv("XDG_CONFIG_HOME"); const char *home = std::getenv("HOME"); const char *app = std::getenv("APPDATA");
                            const char *cn = std::getenv("PS2XGS_CFGNAME");
                            std::string basis = xdg && *xdg ? std::string(xdg) : app && *app ? std::string(app) : std::string(home ? home : ".") + "/.config";
                            for (const char *datei : {"/settings.ini", "/einstellungen.ini"})
                            {
                                std::ifstream in(basis + "/" + (cn && *cn ? cn : "ts2-recomp") + datei);
                                for (std::string z; std::getline(in, z);) if (z.rfind("online_name=", 0) == 0 && z.size() > 12) { name = z.substr(12, 20); while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back(); }
                                if (name != "Player") break;
                            }
                        }
                return name; };
            static int s_lobbyModus = 1;   // 1 = lobby, 2 = server browser (which menu the layout hook builds)
            constexpr uint32_t kBrowserDesc = 0x000F1020u, kBrowserBau = 0x003E162Cu, kBrowserUpd = 0x003E20DCu, kBrowserText = 0x000F0A00u;
            static const uint32_t kBrowserItemAdr[8] = {0x003E224Cu, 0x003E227Cu, 0x003E29FCu, 0x003E323Cu, 0x003E385Cu, 0x003E3D5Cu, 0x003E406Cu, 0x003E4134u};
            constexpr int kBrowserN = 8, kBrowserServer = 6;
            static uint32_t s_browserItem[8] = {}; static std::vector<std::string> s_browserAdr;
            static int s_seite = 2;   // which 8-row page is open: 2 = server browser, 3 = profile & ranks
            constexpr uint32_t kProfilDesc = 0x000F1040u, kProfilBau = 0x003E41D4u;
            // native co-op lobby page (same 8-row layout as the browser), builder in a free padding word of the menu code
            static uint32_t s_koopMenu = 0, s_koopVorschau[7] = {}, s_vollMenu = 0, s_vollItem[16] = {}, s_vollRechts[10] = {}; static int s_vollStruktur = -1; static uint32_t s_vollRoster = 0, s_vollMitte = 0, s_vollMitteItem[2] = {}; static int s_kartenIdx = 0; static std::string s_kartenName, s_kartenStatus; static bool s_panelBereit[2] = {}; static uint32_t s_panelZiel[2] = {}; static constexpr uint32_t kPanelMenu[2] = {0x000F6000u, 0x000F6400u}, kPanelPunkte[2] = {0x000F4000u, 0x000F5000u};
            constexpr uint32_t kVollText = 0x000F2400u, kVollTextR = 0x000F2800u, kVollTextM = 0x000F2B00u;   // 16 + 10 text slots of 0x40 (unused RAM like the others)
            static std::map<uint32_t, std::vector<uint32_t>> s_probeItems;   // TS2_MENU_PROBE
            constexpr uint32_t kKoopVorschauText = 0x000F2000u;   // 7 x 0x40 text slots for the preview panel (unused RAM like the others)
            // the full lobby screen: the game's own frontend screen (backdrop, banner "Online Lobby", footer) without a menu
            // box; the bridge draws the lobby panels into it. Builder/update in free padding words of the menu code.
            constexpr uint32_t kVollDesc = 0x000F1080u, kVollBau = 0x003E46B4u, kVollUpd = 0x003E6CBCu;
            constexpr uint32_t kKoopDesc = 0x000F1060u, kKoopBau = 0x003E467Cu;   // padding word after jr ra (RAM dump check, 27 Nov)
            static std::vector<std::string> s_profilZeilen;
            // fills the browser rows from the bridge's list; returns the row texts
            static auto browserZeilen = []() {
                std::vector<std::string> z; s_browserAdr.clear();
                static char buf[8192]; ::ps2xGsBridgeTextGet(1, buf, sizeof buf);
                std::string all(buf); size_t p0 = 0;
                while (p0 < all.size() && z.size() < static_cast<size_t>(kBrowserServer))
                {
                    const size_t nl = all.find('\n', p0); const std::string l = all.substr(p0, nl == std::string::npos ? std::string::npos : nl - p0);
                    p0 = nl == std::string::npos ? all.size() : nl + 1;
                    std::vector<std::string> f; size_t q = 0;
                    while (true) { const size_t t2 = l.find('\t', q); f.push_back(l.substr(q, t2 == std::string::npos ? std::string::npos : t2 - q)); if (t2 == std::string::npos) break; q = t2 + 1; }
                    if (f.size() < 6) continue;
                    s_browserAdr.push_back(f[0]);
                    z.push_back(f[1].substr(0, 16) + "  " + f[2] + "/" + f[3] + "  " + f[4] + "ms" + (f[5] == "1" ? "  PW" : ""));
                }
                const bool sucht = ::ps2xGsBridgeOption(28, 0) != 0;
                if (z.empty()) z.push_back(sucht ? "Searching ..." : "No servers found");
                while (z.size() < static_cast<size_t>(kBrowserServer)) z.push_back(" ");
                z.push_back("Refresh"); z.push_back("Back");
                return z; };
            constexpr uint32_t kText = 0x000F0000u, kHandler = 0x003F392Cu, kKoopHandler = 0x003E6D4Cu;   // kKoopHandler: padding word after jr ra (never executed), the Co-op Story entry
            if (s_origMenu && s_origLayout && s_neuItem && s_breite)
            {
                runtime.registerFunction(0x003F35F0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_baue = true; s_origMenu(r, c, rt); s_baue = false; });
                runtime.registerFunction(0x00253498u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    if (s_lobbyBau && s_lobbyModus == 5 && s_lobbyItems.size() >= 3)
                    {
                        // lobby screen, left box: info rows, the game's real map card (picture), actions - all real menu items
                        const uint32_t menu = GPR_U32(c, 4) & PS2_RAM_MASK;
                        s_vollMenu = menu;
                        const std::vector<ts2lobby::LZ> lz = ts2lobby::links();
                        const R5900Context save = *c;
                        auto rufe = [&](PS2Runtime::RecompiledFunction f, uint32_t adr, uint32_t a0, uint32_t a1, uint32_t a2) -> uint32_t {
                            SET_GPR_U32(c, 4, a0); SET_GPR_U32(c, 5, a1); SET_GPR_U32(c, 6, a2); SET_GPR_U32(c, 31, 0x003E9E28u);
                            c->pc = adr; f(r, c, rt); return GPR_U32(c, 2); };
                        auto w32 = [&](uint32_t a, uint32_t v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        auto r32 = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        std::fill(std::begin(s_vollItem), std::end(s_vollItem), 0u);
                        for (size_t i = 0; i < lz.size() && i < 16; ++i)
                        {
                            const bool karte = lz[i].typ == 2;
                            uint32_t it = (i < 3 && !karte) ? s_lobbyItems[i] : rufe(s_neuItem, 0x0024C8E0u, menu, karte ? 0x50u : 0x16u, 0x100u) & PS2_RAM_MASK;
                            if (!it || it >= (PS2_RAM_SIZE - 0x1000u)) continue;
                            s_vollItem[i] = it;
                            const uint32_t ta = kVollText + static_cast<uint32_t>(i) * 0x40u;
                            std::memcpy(r + ta, lz[i].text.c_str(), std::min<size_t>(lz[i].text.size() + 1, 0x3F)); r[ta + 0x3F] = 0;
                            w32(it + 0x20, ta); w32(it + 0x24, 3u);
                            w32(it + 0x28, (r32(it + 0x28) & ~1u) | 0x100u);   // never greyed out
                            if (karte) { w32(it + 0x1C, 0x14u); w32(it + 0x34, 0x14u); w32(it + 0x38, 0x21u); w32(it + 0x18, static_cast<uint32_t>(lz[i].idx)); w32(it + 0x30, 0u); w32(it + 0x50, 0x003EAA58u); }
                            else
                            {
                                if (i < 3) w32(it + 0x70, 0x1Au);   // the reused Arcade Type rows: compact
                                w32(it + 0x1C, 0x14u);
                                w32(it + 0x34, rufe(s_breite, 0x002533F8u, it, 0u, 0u)); w32(it + 0x38, 5u);
                                w32(it + 0x30, (lz[i].typ == 1 || lz[i].typ == 3) && lz[i].idx < kBrowserN ? kBrowserItemAdr[lz[i].idx] : 0u);   // blank rows: their handler finds no action
                            }
                        }
                        // the reused Arcade Type items that got no row: blank and inert
                        for (size_t i = lz.size(); i < 3; ++i) { const uint32_t it = s_lobbyItems[i]; if (!it) continue; std::memcpy(r + kVollText + 0x3C0u, " ", 2); w32(it + 0x20, kVollText + 0x3C0u); w32(it + 0x30, 0u); }
                        w32(menu + 0x2C, 0x0Cu); w32(menu + 0x30, 0x0Cu);   // tighter padding: the lobby fits between banner and footer
                        { uint32_t y = 0; for (size_t i = 0; i < 16; ++i) { const uint32_t it = s_vollItem[i]; if (!it) continue; w32(it + 0x68, y); y += r32(it + 0x70); } if (y) w32(menu + 0x14, y); }   // rows were resized: lay them out again
                        const uint32_t hoehe = r32(menu + 0x14);
                        w32(menu + 0x20, hoehe); w32(menu + 0x28, hoehe);
                        *c = save;
                    }
                    else if (s_lobbyBau && s_lobbyItems.size() >= 3)
                    {
                        const uint32_t menu = GPR_U32(c, 4) & PS2_RAM_MASK;
                        if (s_lobbyModus == 1) s_lobbyMenu = menu;
                        if (s_lobbyModus == 4) s_koopMenu = menu;
                        const bool browser = s_lobbyModus >= 2;
                        const std::vector<std::string> bz = s_lobbyModus == 2 ? browserZeilen() : s_lobbyModus == 3 ? s_profilZeilen : s_lobbyModus == 4 ? ts2lobby::zeilen() : std::vector<std::string>{};
                        const R5900Context save = *c;
                        auto rufe = [&](PS2Runtime::RecompiledFunction f, uint32_t adr, uint32_t a0, uint32_t a1, uint32_t a2) -> uint32_t {
                            SET_GPR_U32(c, 4, a0); SET_GPR_U32(c, 5, a1); SET_GPR_U32(c, 6, a2); SET_GPR_U32(c, 31, 0x003E9E28u);
                            c->pc = adr; f(r, c, rt); return GPR_U32(c, 2); };
                        auto w32 = [&](uint32_t a, uint32_t v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        auto r32 = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        uint32_t tp = kLobbyText + 0x20u;
                        auto text = [&](const char *t) { const uint32_t a = tp; const size_t n = std::strlen(t) + 1; std::memcpy(r + a, t, n); tp += static_cast<uint32_t>((n + 15) & ~15u); return a; };
                        const int anzahl = browser ? kBrowserN : kLobbyN;
                        for (int i = 0; i < anzahl; ++i)
                        {
                            if (!browser && i == 4 && !s_plus) continue;   // "Profile & Ranks" is an Online+ feature
                            uint32_t it = i < 3 ? s_lobbyItems[static_cast<size_t>(i)] : rufe(s_neuItem, 0x0024C8E0u, menu, 0x23u, 0x100u) & PS2_RAM_MASK;
                            if (!it || it >= (PS2_RAM_SIZE - 0x1000u)) continue;
                            { const unsigned k = g_menuItemN.fetch_add(1); g_menuItemRing[k % 256u] = it; }   // menu walks (plans) find these items by their text
                            uint32_t ta;
                            if (browser) { ta = kBrowserText + static_cast<uint32_t>(i) * 0x40u; const std::string &t = bz[static_cast<size_t>(i)]; std::memcpy(r + ta, t.c_str(), std::min<size_t>(t.size() + 1, 0x3F)); r[ta + 0x3F] = 0; s_browserItem[i] = it; }
                            else ta = text(kLobbyEintraege[i]);
                            // co-op lobby: the game's smaller menu font (style 0x14, as "Network Type"), so a roster fits beside the preview
                            w32(it + 0x20, ta); w32(it + 0x1C, s_lobbyModus == 4 ? 0x14u : 0x15u); w32(it + 0x24, 3u);
                            w32(it + 0x28, (r32(it + 0x28) & ~1u) | 0x100u);   // never greyed out
                            w32(it + 0x34, rufe(s_breite, 0x002533F8u, it, 0u, 0u)); w32(it + 0x38, 5u); w32(it + 0x30, browser ? kBrowserItemAdr[i] : kLobbyItemAdr[i]);
                        }
                        const uint32_t hoehe = r32(menu + 0x14);
                        w32(menu + 0x20, hoehe); w32(menu + 0x28, hoehe);
                        *c = save;
                    }
                    {
                        // TS2_MENU_PROBE=1 (research: text styles of other menus, e.g. the small rows of the options screen)
                        static const bool probe = std::getenv("TS2_MENU_PROBE") != nullptr;
                        if (probe)
                        {
                            const uint32_t pm = GPR_U32(c, 4) & PS2_RAM_MASK;
                            auto it = s_probeItems.find(pm);
                            if (it != s_probeItems.end())
                                for (uint32_t item : it->second)
                                {
                                    if (!item || item >= PS2_RAM_SIZE - 0x100u) continue;
                                    uint32_t w[16]; std::memcpy(w, r + item, 64); std::string t;
                                    const uint32_t tp = w[8] & PS2_RAM_MASK; if (tp > 0x1000u && tp < PS2_RAM_SIZE - 64u) t.assign(reinterpret_cast<const char *>(r + tp), strnlen(reinterpret_cast<const char *>(r + tp), 40));
                                    std::fprintf(stderr, "[menuprobe] layout menu %08x item %08x '%s' 1c=%x 24=%x 28=%x 30=%08x 34=%u 38=%u 0c=%x 10=%x 14=%x 18=%x\n", pm, item, t.c_str(), w[7], w[9], w[10], w[12], w[13], w[14], w[3], w[4], w[5], w[6]);
                                }
                        }
                    }
                    if (s_baue.exchange(false))
                    {
                        const uint32_t menu = GPR_U32(c, 4);
                        // 2 Dec rework (user): two own entries in the first menu layout, "Multiplayer" and "Co-op Story"
                        static const char txt[] = "Multiplayer", txt2[] = "Co-op Story";
                        std::memcpy(r + kText, txt, sizeof txt); std::memcpy(r + kText + 0x20u, txt2, sizeof txt2);
                        const R5900Context save = *c;
                        auto rufe = [&](PS2Runtime::RecompiledFunction f, uint32_t adr, uint32_t a0, uint32_t a1, uint32_t a2) -> uint32_t {
                            SET_GPR_U32(c, 4, a0); SET_GPR_U32(c, 5, a1); SET_GPR_U32(c, 6, a2); SET_GPR_U32(c, 31, 0x003F3854u);
                            c->pc = adr; f(r, c, rt); return GPR_U32(c, 2); };
                        auto w32 = [&](uint32_t a, uint32_t v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        const uint32_t item = rufe(s_neuItem, 0x0024C8E0u, menu, 0x23u, 0x100u) & PS2_RAM_MASK;
                        if (item && item < (PS2_RAM_SIZE - 0x1000u))
                        {
                            g_onlinePlusItem = item;   // menu walks find the Online+ entry by this (built once, long before any plan)
                            w32(item + 0x20, kText); w32(item + 0x1C, 0x15u); w32(item + 0x24, 3u);
                            const uint32_t w = rufe(s_breite, 0x002533F8u, item, 0u, 0u);
                            w32(item + 0x34, w); w32(item + 0x38, 5u); w32(item + 0x30, kHandler);
                            const uint32_t item2 = rufe(s_neuItem, 0x0024C8E0u, menu, 0x23u, 0x100u) & PS2_RAM_MASK;
                            if (item2 && item2 < (PS2_RAM_SIZE - 0x1000u))
                            {
                                w32(item2 + 0x20, kText + 0x20u); w32(item2 + 0x1C, 0x15u); w32(item2 + 0x24, 3u);
                                const uint32_t w2 = rufe(s_breite, 0x002533F8u, item2, 0u, 0u);
                                w32(item2 + 0x34, w2); w32(item2 + 0x38, 5u); w32(item2 + 0x30, kKoopHandler);
                            }
                            // the builder copied the menu height (+0x14, grows with every item) to +0x20/+0x28 before
                            // this call - copy it again so the box shows all six rows instead of scrolling
                            uint32_t hoehe; std::memcpy(&hoehe, r + ((menu + 0x14) & (PS2_RAM_SIZE - 4u)), 4);
                            w32(menu + 0x20, hoehe); w32(menu + 0x28, hoehe);
                            std::fprintf(stderr, "[Online+] main menu item added (item %08x, width %u)\n", item, w);
                        }
                        *c = save;
                    }
                    s_origLayout(r, c, rt);
                });
                // Online+ goes straight into the game's own network menu (host a game with bots / join one) - the same
                // screen as Arcade -> Network (its item handler 0x3E9C70 = 0x3D5A98(screen 0x5554F8)). The connection to
                // the Online+ server runs in the background, so online games show up in the game's own game list.
                static PS2Runtime::RecompiledFunction s_netzMenue = runtime.lookupFunction(0x003E9C70u);
                // ---- Online+ lobby: an own screen built with the game's menu engine (looks/behaves like every TS2 menu) ----
                // A screen is a 6-word descriptor {update, draw, 0, 0, builder, 0}; 0x3D5A98(descriptor) switches to it.
                // update 0x3E9F40 / draw 0x3E9F08 are the generic ones (menu input, triangle = back). The builder is ours
                // (registered at a free address) and creates the menu through the game's own functions, exactly like the
                // Arcade Type builder 0x3E9C90 does.
                // handlers must live inside the generated function table (0x200000..0x499F20): unused padding words after
                // "jr ra" in the menu code serve as addresses (never executed as code)

                static PS2Runtime::RecompiledFunction s_screen = runtime.lookupFunction(0x003D5A98u);
                // research (TS2_SCREENLOG=1): every screen switch with its descriptor {update, draw, 0, 0, builder, 0} and the caller
                    // Online story co-op, full screen per PC: with 2 players the game splits the screen (0x235FF4: camera of
                    // player 1 gets the top half, player 2 the bottom half through 0x2143D0(viewport, x0, y0, x1, y1)). In netplay
                    // each PC shows its own player full screen; the other camera gets the same size just below the picture: same frustum on both PCs (lockstep), never seen.
                    // RESEARCH ONLY (TS2_KOOP_VOLLBILD=1): the game's simulation depends on the camera viewports (DESYNC from the
                    // level start in j1981 with a 2x2 view, j1982 with a same-size view below the picture, j1983 hash without the
                    // viewport structs 0x221D9A4/0x221E934), so the default stays the original split screen.
                    {   // direct start: menu input 0x251AF0(a0 = screen object, a1 = menu); X calls the item handler (item +0x30) with
                        // a0 = screen object from 0x252310 - here the plan's "dx" step does that without a press (also skips the
                        // fade-in check +0x3AC that swallowed early presses)
                        static PS2Runtime::RecompiledFunction s_menuEin = runtime.lookupFunction(0x00251AF0u);
                        if (s_menuEin && !std::getenv("TS2_DIREKT_AUS"))
                            runtime.registerFunction(0x00251AF0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                                if (ts2botmatch::dxVersuch(r, c, rt, GPR_U32(c, 4) & PS2_RAM_MASK, GPR_U32(c, 5) & PS2_RAM_MASK, "input") && !std::getenv("TS2_DX_ORIG")) return;   // the old menu may already be gone (the switch rebuilt the menus)
                                c->pc = 0x00251AF0u; s_menuEin(r, c, rt);
                            });
                    }
                    if (const char *hl = std::getenv("TS2_HANDLERLOG"))
                    {   // research (direct match start without menus): log every call of the listed functions (hex, comma separated)
                        // with a0..a3, ra, the current screen and the cursor row of a0 if it looks like a menu
                        struct HL { uint32_t adr = 0; PS2Runtime::RecompiledFunction orig = nullptr; };
                        static HL s_hl[16]; static int s_hn = 0;
                        auto logEins = [](int i, uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                            auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                            const uint32_t a0 = GPR_U32(c, 4) & PS2_RAM_MASK;
                            std::fprintf(stderr, "[handlerlog] %06x a0 %x a1 %x a2 %x a3 %x ra %x screen %x a0+390 %u a0+398 %u a0+4 %x gp-1cb4 %x\n", s_hl[i].adr, GPR_U32(c, 4), GPR_U32(c, 5), GPR_U32(c, 6), GPR_U32(c, 7), GPR_U32(c, 31),
                                ts2fig::screen.load(), a0 ? q(a0 + 0x390) : 0u, a0 ? q(a0 + 0x398) : 0u, a0 ? q(a0 + 4) : 0u, q((GPR_U32(c, 28) & PS2_RAM_MASK) - 0x1CB4u));
                            c->pc = s_hl[i].adr; s_hl[i].orig(r, c, rt); };
                        static void (*s_le)(int, uint8_t *, R5900Context *, PS2Runtime *) = logEins;
                        using Fn = void (*)(uint8_t *, R5900Context *, PS2Runtime *);
                        static const Fn kFn[16] = {
                            [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(0, r, c, rt); }, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(1, r, c, rt); },
                            [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(2, r, c, rt); }, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(3, r, c, rt); },
                            [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(4, r, c, rt); }, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(5, r, c, rt); },
                            [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(6, r, c, rt); }, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(7, r, c, rt); },
                            [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(8, r, c, rt); }, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(9, r, c, rt); },
                            [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(10, r, c, rt); }, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(11, r, c, rt); },
                            [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(12, r, c, rt); }, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(13, r, c, rt); },
                            [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(14, r, c, rt); }, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_le(15, r, c, rt); }};
                        std::string l = hl; size_t pos = 0;
                        while (pos < l.size() && s_hn < 16)
                        {
                            size_t e = l.find(',', pos); if (e == std::string::npos) e = l.size();
                            const uint32_t adr = uint32_t(std::strtoul(l.substr(pos, e - pos).c_str(), nullptr, 16)); pos = e + 1;
                            if (!adr) continue;
                            PS2Runtime::RecompiledFunction o = runtime.lookupFunction(adr);
                            if (!o) { std::fprintf(stderr, "[handlerlog] %06x: no function\n", adr); continue; }
                            s_hl[s_hn].adr = adr; s_hl[s_hn].orig = o; runtime.registerFunction(adr, kFn[s_hn]); ++s_hn;
                            std::fprintf(stderr, "[handlerlog] watching %06x\n", adr);
                        }
                    }
                    if (std::getenv("TS2_SCISSORLOG"))
                    {   // research (4 PCs: a patch of player 4's view stays visible): every new scissor rect 0x343C48(a0..a3) and its caller, in a level
                        static PS2Runtime::RecompiledFunction s_sch = runtime.lookupFunction(0x00343C48u);
                        runtime.registerFunction(0x00343C48u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                            static std::set<std::string> gesehen; char k[160];
                            const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK; uint32_t cur = 0; std::memcpy(&cur, r + ((ts2G(11896u)) & (PS2_RAM_SIZE - 4u)), 4);
                            std::snprintf(k, sizeof k, "ra %06x rect %d %d %d %d curvp %06x", GPR_U32(c, 31), static_cast<int32_t>(GPR_U32(c, 4)), static_cast<int32_t>(GPR_U32(c, 5)), static_cast<int32_t>(GPR_U32(c, 6)), static_cast<int32_t>(GPR_U32(c, 7)), cur & PS2_RAM_MASK);
                            uint32_t nsp = 0; std::memcpy(&nsp, r + ((ts2G(10940u)) & (PS2_RAM_SIZE - 4u)), 4);
                            const uint32_t sra = GPR_U32(c, 31);
                            if (nsp >= 3u && nsp <= 4u && sra != 0x00280764u && (sra & 0xFFF000u) != 0x00252000u && gesehen.size() < 400 && gesehen.insert(k).second) std::fprintf(stderr, "[schere] %s tick %u\n", k, static_cast<unsigned>(g_ps2xInputTick.load(std::memory_order_relaxed)));
                            c->pc = 0x00343C48u; s_sch(r, c, rt);
                        });
                    }
                    if (std::getenv("TS2_VPLOG"))
                    {   // research: who makes which viewport struct the current one (0x214390), new combinations only
                        static PS2Runtime::RecompiledFunction s_vpSet = runtime.lookupFunction(0x00214390u);
                        runtime.registerFunction(0x00214390u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                            static std::set<uint64_t> gesehen; const uint64_t k = (uint64_t(GPR_U32(c, 31)) << 32) | (GPR_U32(c, 4) & PS2_RAM_MASK);
                            if (gesehen.size() < 200 && gesehen.insert(k).second) std::fprintf(stderr, "[vplog] current vp %06x from %06x tick %u\n", GPR_U32(c, 4) & PS2_RAM_MASK, GPR_U32(c, 31), static_cast<unsigned>(g_ps2xInputTick.load(std::memory_order_relaxed)));
                            c->pc = 0x00214390u; s_vpSet(r, c, rt);
                        });
                    }
                    // Story with 3 or 4 players (TS2_STORY4=1, research): the main menu builder 0x3F35F0 greys Story out when the
                    // player count gp-7092 is 3 or more (0x3F36BC slti 3). While it builds, it sees 2 (co-op label, Story enabled).
                    if (std::getenv("TS2_STORY4") || (std::getenv("TS2_NETPLAY_N") && std::atoi(std::getenv("TS2_NETPLAY_N")) >= 3))
                    {
                        static PS2Runtime::RecompiledFunction s_hauptBau = runtime.lookupFunction(0x003F35F0u);
                        runtime.registerFunction(0x003F35F0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                            const uint32_t a = (GPR_U32(c, 28) - 7092u) & PS2_RAM_MASK; uint32_t n; std::memcpy(&n, r + a, 4);
                            const bool tausch = n == 3u || n == 4u; const uint32_t zwei = 2u;
                            if (tausch) { std::memcpy(r + a, &zwei, 4); std::fprintf(stderr, "[koop] main menu with %u players: Story enabled\n", n); }
                            c->pc = 0x003F35F0u; s_hauptBau(r, c, rt);
                            if (tausch) std::memcpy(r + a, &n, 4);
                        });
                    }
                    // Online co-op with 3 or 4 PCs (j2038-j2045): PC 1-3 kept a stale patch in the old quarter of player 4 (PC 4,
                    // whose own view is drawn last, was clean). The frame loop 0x200280 renders every camera with 0x2B61B0
                    // (camera in gp-0x2674; in a level the player views are drawn by 0x2B61B0 from the per-player loop, ra 0x200808, j2077). Here the own camera is drawn after the last
                    // player's camera instead of in its place, so the own full-screen view covers whatever the hidden ones left.
                    // TS2_KOOP_ORDER=1 turns it on (research).
                    {
                        static PS2Runtime::RecompiledFunction s_kamZeichnen = runtime.lookupFunction(0x002B61B0u);
                        runtime.registerFunction(0x002B61B0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                            static const bool an = [] { const char *e = std::getenv("TS2_KOOP_ORDER"); return e && *e == '1'; }();   // OFF: j2079 drawing the own view last DESYNCED 4 PCs (91 checks) - drawing changes game state, the order must stay
                            const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK; const uint32_t ra = GPR_U32(c, 31);
                            auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                            const uint32_t anz = q(ts2G(10940u));
                            const int ich = ts2netplay::ich();
                            { static std::set<uint64_t> gs; const uint64_t key = (uint64_t(ra) << 32) | (q(ts2G(0x2674u)) & PS2_RAM_MASK);
                              if (an && gs.size() < 16 && ts2netplay::aktiv() && anz >= 3u && gs.insert(key).second) std::fprintf(stderr, "[koop] view draw ra %06x cam %06x anz %u ich %d tick %u\n", ra, q(ts2G(0x2674u)) & PS2_RAM_MASK, anz, ich, static_cast<unsigned>(g_ps2xInputTick.load(std::memory_order_relaxed))); }
                            if (!an || !ts2netplay::aktiv() || anz < 3u || anz > 4u || ich < 0 || ich >= int(anz) - 1 || ra != 0x00200808u)
                            { c->pc = 0x002B61B0u; s_kamZeichnen(r, c, rt); return; }
                            const uint32_t pl = q(ts2G(9700u)) & PS2_RAM_MASK; const uint32_t cam = q(ts2G(0x2674u));
                            const uint32_t eigen = pl ? q(pl + uint32_t(ich) * 3424u + 8u) : 0u, letzte = pl ? q(pl + (anz - 1u) * 3424u + 8u) : 0u;
                            if (!eigen || !letzte) { c->pc = 0x002B61B0u; s_kamZeichnen(r, c, rt); return; }
                            if (cam == eigen) return;   // later, after the last player's camera
                            const R5900Context save = *c;
                            c->pc = 0x002B61B0u; s_kamZeichnen(r, c, rt);
                            if (cam == letzte)
                            {
                                const R5900Context nach = *c; *c = save;
                                // the loop also keeps the current player's info record in gp-0x25E0 (camera = info + 8)
                                const uint32_t infoAlt = q(ts2G(0x25E0u)), infoEigen = pl + uint32_t(ich) * 3424u;
                                std::memcpy(r + ((ts2G(0x2674u)) & (PS2_RAM_SIZE - 4u)), &eigen, 4);
                                std::memcpy(r + ((ts2G(0x25E0u)) & (PS2_RAM_SIZE - 4u)), &infoEigen, 4);
                                c->pc = 0x002B61B0u; s_kamZeichnen(r, c, rt);
                                std::memcpy(r + ((ts2G(0x2674u)) & (PS2_RAM_SIZE - 4u)), &letzte, 4);
                                std::memcpy(r + ((ts2G(0x25E0u)) & (PS2_RAM_SIZE - 4u)), &infoAlt, 4);
                                *c = nach;
                                static int n = 0; if (n++ < 2) std::fprintf(stderr, "[koop] own camera drawn last (player %d of %u)\n", ich + 1, anz);
                            }
                        });
                    }
                    static PS2Runtime::RecompiledFunction s_vpOrig = runtime.lookupFunction(0x002143D0u);
                    runtime.registerFunction(0x002143D0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        // default since j2009: with both players moving, 143 position samples of both players were identical on both
                        // PCs (the DESYNC lines of j1981-j1983 came from the state hash, which covered render data). TS2_KOOP_SPLIT=1 = split screen.
                        static const bool voll = std::getenv("TS2_KOOP_SPLIT") == nullptr;
                        // only the camera set-ups (level start 0x236018/0x236038, per frame 0x2B6CC0). Other callers set an explicit rect
                        // on purpose: the in-level menu (GAME OVER, pause; 0x215118 -> 0x214398(0, 0, 511, 447)) draws in player 1's
                        // viewport struct, so hiding it there took the guest's menu rows away (j2009/j2010)
                        const uint32_t ra = GPR_U32(c, 31);
                        {   // research (TS2_VPLOG=1): every new combination of caller, struct and rect, with the tick
                            static const bool vplog = std::getenv("TS2_VPLOG") != nullptr; static std::set<std::string> gesehen;
                            if (vplog) { char k[120]; std::snprintf(k, sizeof k, "ra %06x vp %06x rect %d %d %d %d", ra, GPR_U32(c, 4) & PS2_RAM_MASK, static_cast<int32_t>(GPR_U32(c, 5)), static_cast<int32_t>(GPR_U32(c, 6)), static_cast<int32_t>(GPR_U32(c, 7)), static_cast<int32_t>(GPR_U32(c, 8)));
                                if (gesehen.size() < 200 && gesehen.insert(k).second) std::fprintf(stderr, "[vplog] %s tick %u\n", k, static_cast<unsigned>(g_ps2xInputTick.load(std::memory_order_relaxed))); }
                        }
                        // 3 or 4 players (j2037): the four quarter views are set once at level start from 0x2B8BBC (ra 0x2B8BC4)
                        const bool kamera = ra == 0x00236020u || ra == 0x00236040u || ra == 0x002B6CC8u || ra == 0x002B8BC4u;
                        static const bool kooplog = std::getenv("TS2_KOOP_LOG") != nullptr;
                        if (kamera && kooplog)
                        {
                            auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                            const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK; const uint32_t anzSp = q(ts2G(10940u));
                            {   // research (j2034: 4 PCs stayed in split screen): which count / struct the camera set-up sees
                                static std::set<uint64_t> gs; const uint64_t key = (uint64_t(ra) << 40) ^ (uint64_t(GPR_U32(c, 4) & PS2_RAM_MASK) << 8) ^ anzSp; if (gs.size() < 40 && gs.insert(key).second) { const uint32_t pl = q(ts2G(9700u)) & PS2_RAM_MASK;
                                    std::fprintf(stderr, "[koop] cam set-up ra %06x vp %06x count %u (gp-0x2ABC %u) cams", ra, GPR_U32(c, 4) & PS2_RAM_MASK, anzSp, q(ts2G(0x2ABCu)));
                                    for (uint32_t k = 0; pl && k < 4u; ++k) std::fprintf(stderr, " %06x", (q(pl + k * 3424u + 8u) & PS2_RAM_MASK) + 548u);
                                    std::fprintf(stderr, "\n"); }
                            }
                        }
                        // Level start (camera set-up 0x236018) remembered: the end of level comes later in the same level.
                        static uint64_t levelAb = 0; static bool endeGetauscht = false;
                        if (ra == 0x00236020u) { levelAb = g_ps2xInputTick.load(std::memory_order_relaxed); endeGetauscht = false; }
                        // End of level (GAME OVER / FAILED / complete): 0x2489FC makes one end screen per player and copies the camera's
                        // rect into it. The menu rows (Retry / Quit) belong to player 1 and are drawn with player 1's camera, HUD and end
                        // screen viewports, which are the hidden corner on the guest (j2017). From here on the guest shows player 1's views
                        // (the host's), its own become the corner: both PCs show the same end screen, sizes stay the same.
                        if (voll && ra == 0x00248A04u && ts2netplay::aktiv() && ts2netplay::ich() >= 1 && levelAb && g_ps2xInputTick.load(std::memory_order_relaxed) > levelAb + 600u)
                        {
                            auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                            const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK;
                            const uint32_t fx0 = q(ts2G(11936u)), fy0 = q(ts2G(11916u)), fx1 = q(ts2G(11932u)), fy1 = q(ts2G(11912u));
                            const bool erst = !endeGetauscht;   // only this call's rect was taken from the cameras before the swap
                            if (!endeGetauscht)
                            {
                                endeGetauscht = true;
                                const uint32_t pl = q(ts2G(9700u)) & PS2_RAM_MASK; const uint32_t anz = std::clamp<uint32_t>(q(ts2G(10940u)), 2u, 4u);
                                uint32_t ziele[8] = {}; for (uint32_t k = 0; k < anz; ++k) { ziele[2 * k] = pl ? (q(pl + k * 3424u + 8u) & PS2_RAM_MASK) + 548u : 0u; ziele[2 * k + 1] = ts2A(0x004AF12Cu + k * 0x7C0u); }
                                for (uint32_t k = 0; k < 2u * anz; ++k)
                                {
                                    if (!ziele[k] || ziele[k] >= PS2_RAM_SIZE - 0x100u) continue;
                                    const bool zeigen = k < 2u;   // player 1's camera / HUD shown, the others hidden (2 to 4 players)
                                    const R5900Context save = *c;
                                    SET_GPR_U32(c, 4, ziele[k]);
                                    if (zeigen) { SET_GPR_U32(c, 5, fx0); SET_GPR_U32(c, 6, fy0); SET_GPR_U32(c, 7, fx1); SET_GPR_U32(c, 8, fy1); }
                                    else { SET_GPR_U32(c, 5, 511u); SET_GPR_U32(c, 6, 447u); SET_GPR_U32(c, 7, 511u + (fx1 - fx0)); SET_GPR_U32(c, 8, 447u + (fy1 - fy0)); }
                                    SET_GPR_U32(c, 31, 0x002143C4u); c->pc = 0x002143D0u; s_vpOrig(r, c, rt); *c = save;
                                }
                                std::fprintf(stderr, "[koop] end of level: the guest shows player 1's views now\n");
                            }
                            const int32_t ex0 = static_cast<int32_t>(GPR_U32(c, 5)), ey0 = static_cast<int32_t>(GPR_U32(c, 6));
                            const int32_t ex1 = static_cast<int32_t>(GPR_U32(c, 7)), ey1 = static_cast<int32_t>(GPR_U32(c, 8));
                            if (erst && ex0 == 511 && ey0 == 447) { SET_GPR_U32(c, 5, 0u); SET_GPR_U32(c, 6, 0u); SET_GPR_U32(c, 7, static_cast<uint32_t>(ex1 - 511)); SET_GPR_U32(c, 8, static_cast<uint32_t>(ey1 - 447)); }
                            else if (erst && ex0 == 0 && ey0 == 0) { SET_GPR_U32(c, 5, 511u); SET_GPR_U32(c, 6, 447u); SET_GPR_U32(c, 7, static_cast<uint32_t>(511 + ex1)); SET_GPR_U32(c, 8, static_cast<uint32_t>(447 + ey1)); }
                            std::fprintf(stderr, "[koop] end screen viewport %06x: %s\n", GPR_U32(c, 4) & PS2_RAM_MASK, static_cast<int32_t>(GPR_U32(c, 5)) == 0 ? "shown (player 1's)" : "hidden");
                        }
                        if (voll && kamera && ts2netplay::aktiv())
                        {
                            auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                            const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK;
                            const uint32_t anzSp = q(ts2G(10940u));
                            if (anzSp >= 2u && anzSp <= 4u)
                            {
                                // 2 to 4 players: player k's camera viewport = camera(player array + k * 3424 + 8) + 548
                                const uint32_t pl = q(ts2G(9700u)) & PS2_RAM_MASK, a0 = GPR_U32(c, 4) & PS2_RAM_MASK;
                                int wer = -1; for (uint32_t k = 0; pl && a0 && k < anzSp; ++k) if (a0 == (q(pl + k * 3424u + 8u) & PS2_RAM_MASK) + 548u) { wer = int(k); break; }
                                if (wer >= 0)
                                {
                                    ts2koopbild::vp[wer].store(a0);
                                    { if (wer != ts2netplay::ich()) g_ps2xKoopVersteckTick.store(g_ps2xInputTick.load(std::memory_order_relaxed)); }
                                    const uint32_t x0 = q(ts2G(11936u)), y0 = q(ts2G(11916u)), x1 = q(ts2G(11932u)), y1 = q(ts2G(11912u));
                                    if (wer == ts2netplay::ich()) { SET_GPR_U32(c, 5, x0); SET_GPR_U32(c, 6, y0); SET_GPR_U32(c, 7, x1); SET_GPR_U32(c, 8, y1); }
                                    else
                                    {
                                        // the other view keeps its full size (a small one changes the simulation: j2011 really desynced,
                                        // positions differed) and is moved out of the picture. Below the picture it painted over the host's
                                        // lower half (j2010); TS2_KOOP_VERSTECK picks the side for tests: r = right (default), o = above, l = left
                                        // Default 'e' (corner): the per-view scissor (0x2B6340: x0, y0, x1-1, y1-1, clamped to 511/447 by 0x343C48,
                                        // and an empty rect falls back to FULL screen) becomes exactly one pixel when the view starts at (511, 447):
                                        // same size for the simulation, nothing visible. Right/above/below all made empty rects -> full screen.
                                        static const char wo = [] { const char *e = std::getenv("TS2_KOOP_VERSTECK"); return e && *e ? *e : 'e'; }();
                                        const uint32_t breit = x1 - x0 + 1u, hoch = y1 - y0 + 1u;
                                        if (wo == 'e') { SET_GPR_U32(c, 5, 511u); SET_GPR_U32(c, 6, 447u); SET_GPR_U32(c, 7, 511u + (x1 - x0)); SET_GPR_U32(c, 8, 447u + (y1 - y0)); }
                                        else if (wo == 'o') { SET_GPR_U32(c, 5, x0); SET_GPR_U32(c, 6, y0 - hoch); SET_GPR_U32(c, 7, x1); SET_GPR_U32(c, 8, y1 - hoch); }
                                        else if (wo == 'l') { SET_GPR_U32(c, 5, x0 - breit); SET_GPR_U32(c, 6, y0); SET_GPR_U32(c, 7, x1 - breit); SET_GPR_U32(c, 8, y1); }
                                        else { SET_GPR_U32(c, 5, x0 + breit); SET_GPR_U32(c, 6, y0); SET_GPR_U32(c, 7, x1 + breit); SET_GPR_U32(c, 8, y1); }
                                    }
                                    static int n = 0; if (n < 12) { ++n; std::fprintf(stderr, "[koop] viewport player %d -> %s (struct %06x)\n", wer + 1, wer == ts2netplay::ich() ? "full screen" : "hidden", a0); }
                                }
                                else if (anzSp == 3u && ra == 0x002B8BC4u)
                                {   // 3 players: the empty 4th quarter (struct 0x5A8F30, rect 258 225 511 447, set once before the level from
                                    // 0x2B8BBC) is drawn black over the own full screen view (j2715, 3 PCs). Same corner trick as the other
                                    // views: same size, the scissor shrinks to one pixel, identical on every PC
                                    const int32_t bx = int32_t(GPR_U32(c, 7)) - int32_t(GPR_U32(c, 5)), by = int32_t(GPR_U32(c, 8)) - int32_t(GPR_U32(c, 6));
                                    SET_GPR_U32(c, 5, 511u); SET_GPR_U32(c, 6, 447u); SET_GPR_U32(c, 7, uint32_t(511 + bx)); SET_GPR_U32(c, 8, uint32_t(447 + by));
                                    std::fprintf(stderr, "[koop] empty 4th quarter (struct %06x) -> hidden\n", a0);
                                }
                            }
                        }
                        c->pc = 0x002143D0u; s_vpOrig(r, c, rt);
                    });
                    // online direct start (see namespace ts2direkt): runs on the game thread in every frontend screen's update prologue
                    static PS2Runtime::RecompiledFunction s_prolog = runtime.lookupFunction(0x003D9548u);
                    // the direct start runs on the game thread wherever the frontend is: every screen's update prologue, and the
                    // lobby screen's own update (it has no prologue; the guest waits there, j2690). Returns true when it ran a
                    // game function in place of the caller's next step (tail call).
                    ts2direkt::lauf = [](uint8_t *r, R5900Context *c, PS2Runtime *rt) -> bool {
                        uint32_t goTail = 0, goA0 = 0, goA1 = 0;   // a game function to run in place of the prologue (tail call, may wait on other threads)
                        {   // Co-op Story boot after the lobby's restart (TS2_KOOP_BOOT = "level:difficulty:players", 2 Dec rework):
                            // no scripted presses, the steps below run on every PC at the same frame (deterministic runtime)
                            static int s_koop = [] { const char *e = std::getenv("TS2_KOOP_BOOT"); return e && *e ? 1 : 0; }();
                            if (s_koop == 1 && ts2fig::screen.load() == 0x00555468u) { s_koop = 2; ts2direkt::auftrag.store(4); }
                        }
                        const int auf = ts2direkt::auftrag.load();
                        if (auf != 0 || ts2direkt::laeuft.load())
                        {
                            auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                            auto w = [&](uint32_t a, uint32_t v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                            auto ruf = [&](uint32_t adr, uint32_t a0 = 0, uint32_t a1 = 0) -> uint32_t {
                                PS2Runtime::RecompiledFunction f = rt->lookupFunction(adr); if (!f) { std::fprintf(stderr, "[direkt] no function at %08x\n", adr); return 0xFFFFFFFFu; }
                                const R5900Context save = *c; SET_GPR_U32(c, 4, a0); SET_GPR_U32(c, 5, a1); SET_GPR_U32(c, 31, 0x00252318u); c->pc = adr; f(r, c, rt);
                                if (c->pc != 0x00252318u) std::fprintf(stderr, "[direkt] %08x did not run to its end (pc %08x)\n", adr, c->pc);
                                const uint32_t v = GPR_U32(c, 2); *c = save; return v; };
                            const uint32_t gp = GPR_U32(c, 28) & PS2_RAM_MASK; const uint32_t fe = 0x01FB4ED0u;
                            const uint64_t tick = g_ps2xInputTick.load(std::memory_order_relaxed);
                            const uint32_t bild = ts2fig::screen.load();
                            auto abbruch = [&](int grund, const char *was) {
                                std::fprintf(stderr, "[direkt] abort (%s), screen %06x net %u\n", was, bild, q(0x01FB4EDCu));
                                if (bild == 0x005554E0u || bild == 0x005554C8u || bild == 0x00555528u || bild == 0x00555570u) ruf(0x00370010u);   // leave the session like the waiting room's Back
                                ts2direkt::fehler.store(grund); ts2direkt::phase.store(0); ts2direkt::laeuft.store(false); ts2direkt::auftrag.store(0);
                                ts2botmatch::g_dxZiel.clear(); ts2fig::ladeAb.store(0);
                                ts2lobby::befehlExtern("direktfehler");
                                ruf(0x003D5A98u, 0x000F1080u); };   // back to the lobby screen (kVollDesc)
                            if (auf == 9) abbruch(2, "lobby");
                            else if (auf == 4)
                            {   // co-op boot, step 1 (title screen): one profile per player (signonNew 0x237998, signonSet 0x238770, as the
                                // name keyboard and the profile screen do), local player count gp-10940, then straight to the main menu
                                int lv = 0, sw = 1, n = 2; { const char *e = std::getenv("TS2_KOOP_BOOT"); if (e) std::sscanf(e, "%d:%d:%d", &lv, &sw, &n); }
                                n = std::clamp(n, 1, 4);
                                std::string namen = std::getenv("TS2_KOOP_NAMEN") ? std::getenv("TS2_KOOP_NAMEN") : "";
                                ts2direkt::auftrag.store(0); ts2direkt::laeuft.store(true); ts2direkt::seit = tick; ts2direkt::gast = false; ts2direkt::kette.clear();
                                for (int pl = 0; pl < n; ++pl)
                                {
                                    std::string nm; { size_t a0 = 0; for (int k = 0; k < pl && a0 != std::string::npos; ++k) { a0 = namen.find(',', a0); if (a0 != std::string::npos) ++a0; }
                                                      if (a0 != std::string::npos && a0 < namen.size()) nm = namen.substr(a0, namen.find(',', a0) == std::string::npos ? std::string::npos : namen.find(',', a0) - a0); }
                                    if (nm.empty()) nm = "PLAYER " + std::to_string(pl + 1);
                                    if (nm.size() > 15) nm.resize(15);
                                    const uint32_t na = 0x000F0E00u + uint32_t(pl) * 0x20u; std::memcpy(r + na, nm.c_str(), nm.size() + 1);
                                    const uint32_t idx = ruf(0x00237998u, na);
                                    ruf(0x00238770u, uint32_t(pl), idx);
                                    std::fprintf(stderr, "[direkt] co-op: player %d profile '%s' -> %d\n", pl + 1, nm.c_str(), int(idx));
                                }
                                w(ts2G(10940u), uint32_t(n)); w(ts2G(0x1BB4u), uint32_t(n));   // gp-0x1BB4: the title's "N Players" choice (0x3F7B48/0x3F7EA0), the story start 0x3F93D8 takes the player count from it
                                ts2direkt::phase.store(30); goTail = 0x003D5A98u; goA0 = 0x00555420u;
                            }
                            else if (ts2direkt::phase.load() == 30 && bild == 0x00555420u && q(q(ts2G(10820u)) + 768u) == 0u && !goTail)
                            {   // step 2 (main menu): story level and difficulty into the frontend block as the story screens do
                                // (level select 0x3EB950: +12 = 4 story, +16 = level; difficulty 0x3EB3F0: +20, +112 = 0, +100/+101 = 0,
                                // +80 = 5), then the frontend's exit 0x3D5858(current screen): the frontend loads the level by itself
                                int lv = 0, sw = 1, n = 2; { const char *e = std::getenv("TS2_KOOP_BOOT"); if (e) std::sscanf(e, "%d:%d:%d", &lv, &sw, &n); }
                                const uint32_t fe = 0x01FB4ED0u;
                                w(fe + 12u, 4u); w(fe + 16u, uint32_t(std::clamp(lv, 0, 9))); w(fe + 20u, uint32_t(std::clamp(sw, 0, 2))); w(fe + 112u, 0u);
                                r[(fe + 100u) & PS2_RAM_MASK] = 0; r[(fe + 101u) & PS2_RAM_MASK] = 0; w(fe + 80u, 6u); w(ts2G(0x29D4u), 0u);
                                // straight to the loading screen 0x554288 like the main menu's Story item (0x3F3530: +12 = 3, hub level 105) and
                                // the hub's hold-X bar (state 5 -> 6 in 0x3D78D0, only runs in level 105): with +12 = 4 it loads the story level +16
                                ts2direkt::phase.store(31); goTail = 0x003D5A98u; goA0 = 0x00554288u;
                                std::fprintf(stderr, "[direkt] co-op: story level %d, difficulty %d -> loading\n", lv, sw);
                            }
                            else if (auf == 1 || auf == 2)
                            {
                                std::string modus; int karte, figur; { std::lock_guard<std::mutex> l(ts2direkt::m); modus = ts2direkt::modusName; karte = ts2direkt::karte; figur = ts2direkt::figur; }
                                ts2direkt::auftrag.store(0); ts2direkt::laeuft.store(true); ts2direkt::seit = tick; ts2direkt::fehler.store(0); ts2direkt::gast = auf == 2; ts2direkt::gastBeigetreten = false; ts2direkt::kette.clear();
                                ruf(0x003FB670u, 1);   // Network screen: network arcade (frontend state 13)
                                if (auf == 1)
                                {
                                    // mode by its name from the game's text table (mode table 0x4A8768, 0x1C per mode, +0x14 = two text ids)
                                    int mw = -1; const uint32_t tab = q(0x0059D018u) & PS2_RAM_MASK;
                                    for (int k = 0; k < 19 && tab && mw < 0; ++k)
                                    {
                                        const uint32_t t = q(ts2A(0x004A8768u) + uint32_t(k) * 0x1Cu + 0x14u);
                                        for (uint32_t id : {t & 0xFFFFu, t >> 16})
                                        {
                                            if (!id || id >= 0x900u) continue; const uint32_t sp = q(tab + id * 4u) & PS2_RAM_MASK; if (!sp || sp >= PS2_RAM_SIZE - 0x40u) continue;
                                            const char *z = reinterpret_cast<const char *>(r + sp);
                                            { auto norm = [](const char *x, size_t mx) { std::string o; for (size_t i = 0; i < mx && x[i]; ++i) if (std::isalnum(static_cast<unsigned char>(x[i]))) o += char(std::tolower(static_cast<unsigned char>(x[i]))); return o; };
                                              if (norm(z, 40) == norm(modus.c_str(), modus.size())) { mw = k; break; } }
                                        }
                                    }
                                    if (mw < 0) { abbruch(3, "mode unknown"); }
                                    else
                                    {
                                        w(ts2G(0x1CB4u), 1u);   // host
                                        w(fe + 0x2Cu, uint32_t(mw)); w(fe + 0x30u, q(ts2A(0x004A8768u) + uint32_t(mw) * 0x1Cu));
                                        w(fe + 0x18u, uint32_t(karte)); w(fe + 0x1Cu, q(ts2A(0x004A8B04u) + uint32_t(karte) * 0x30u));
                                        // match options into the player profile (layout of the Options screen's store 0x3E5220)
                                        const uint32_t S = ruf(0x002376C8u) & PS2_RAM_MASK, M = S + 0x24u + q(fe + 0x30u) * 0x14u;
                                        static const int32_t kOff[18] = {0x0, 0x4, 0x8, -0x100, 0x20, -0x104, -0x108, -0x10C, 0x18, 0x1C, -0x110, 0xC, 0x10, 0x14, -1, 0x4B4, 0x4B8, 0x4BC};
                                        int n = 0;
                                        for (int id = 0; id < 18 && S; ++id)
                                        {
                                            const int v = ts2lobby::optWert(id); if (v < 0 || kOff[id] == -1) continue;
                                            const uint32_t ad = kOff[id] <= -0x100 ? M + uint32_t(-kOff[id] - 0x100) : S + uint32_t(kOff[id]);
                                            w(ad, uint32_t(v)); ++n;
                                        }
                                        std::fprintf(stderr, "[direkt] host: mode %s = %d, map %d (level %u), %d options, character %d\n", modus.c_str(), mw, karte, q(fe + 0x1Cu), n, figur);
                                        // Online rework (2 Dec): no game screen at all. What Options GO, Select Character, the name keyboard and
                                        // "Choose Network Configuration" would do is written here directly:
                                        //   player/bot table 0x3D55C8(1); character of player 0 into the profile (0x3E4B10, as the character
                                        //   item handler 0x3E3F30 does) and its pick state gp-4616 = 5 (done); network configuration index
                                        //   gp-4956 = 0 (handler 0x3FD8E8 -> 0x371598); then 0x2C53B0 (waits on another thread: tail call,
                                        //   next frame), then 0x3FC708(name) = name 0x36E8A8 + the game's start 0x3F93D8 (opens the waiting room)
                                        // one game function per frame, each run as the game's own flow (several of them wait on other threads)
                                        { const uint32_t a = ts2G(4616u) & PS2_RAM_MASK; r[a] = 5u; }
                                        w(ts2G(4956u), 0u); w(ts2G(7348u), 1u); w(ts2G(0x1CB4u), 1u);
                                        std::string nm; { std::lock_guard<std::mutex> l(ts2direkt::m); nm = ts2direkt::hostName.empty() ? std::string("TS2 Online") : ts2direkt::hostName; }
                                        if (nm.size() > 31) nm.resize(31);
                                        std::memcpy(r + 0x000F0E00u, nm.c_str(), nm.size() + 1);
                                        ts2direkt::kette = {{0x003D55C8u, 1u, 0u}, {0x003E4B10u, 0u, uint32_t(figur)}, {0x002C53B0u, 0u, 0u},
                                                            {0x003FC708u, 0x000F0E00u, 0u},      // game name 0x36E8A8 + the game's start 0x3F93D8
                                                            {0x003D5A98u, 0x00555540u, 0u}};     // network connect (what the configuration row's handler opens)
                                        ts2direkt::phase.store(20);
                                    }
                                }
                                else
                                {
                                    // guest, same step chain as the host (2 Dec rework): role guest (gp-7348 = 2 as the Join Game handler
                                    // 0x3FB770 sets it, gp-0x1CB4 = 2), network configuration 0, character into the profile, then the game's
                                    // own connect -> session (searches, j2688: 0x555570 -> 0x555528 -> game list)
                                    w(ts2G(0x1CB4u), 2u); w(ts2G(7348u), 2u); w(ts2G(4956u), 0u);
                                    { const uint32_t a = ts2G(4616u) & PS2_RAM_MASK; r[a] = 5u; }
                                    ts2fig::matchId.store(figur);
                                    ts2direkt::kette = {{0x003E4B10u, 0u, uint32_t(figur)}, {0x003D5A98u, 0x00555540u, 0u}};
                                    ts2direkt::phase.store(20); ts2direkt::gast = true;
                                    std::fprintf(stderr, "[direkt] guest: joining, character %d\n", figur);
                                }
                            }
                            else if (auf == 3 && bild == 0x005554E0u && ts2direkt::phase.load() == 2)
                            {
                                ts2direkt::auftrag.store(0); ts2direkt::phase.store(3); ts2direkt::seit = tick;
                                std::fprintf(stderr, "[direkt] host: everyone in -> start\n");
                            }
                            // host: start as soon as the game's own session holds every expected guest (slot table 0x3702E0, all
                            // ready 0x36D8A0) instead of waiting for the lobby's messages (about 3 s faster, j2698)
                            if (ts2direkt::phase.load() == 2 && bild == 0x005554E0u && auf == 0 && ts2direkt::erwartet.load() > 0 && (tick & 3u) == 0u)
                            {
                                int belegt = 0; for (uint32_t k = 0; k < 16u; ++k) if (ruf(0x003702E0u, k) != 0u) ++belegt;
                                const uint32_t bereit = ruf(0x0036D8A0u);
                                static int s_alt = -1; if (belegt != s_alt) { s_alt = belegt; std::fprintf(stderr, "[direkt] host: session slots in use %d (guests expected %d, all ready %u)\n", belegt, ts2direkt::erwartet.load(), bereit); }
                                if (belegt >= ts2direkt::erwartet.load() + 1 && bereit != 0u)
                                { ts2direkt::phase.store(3); ts2direkt::seit = tick; std::fprintf(stderr, "[direkt] host: %d players in the session -> start\n", belegt); }
                            }
                            // host start: the waiting room's Start 0x3FACF8 only works while no screen switch is pending
                            // (*(gp-10820) + 768 = the incoming screen; a guest joining re-opens the waiting room, j2697)
                            if (ts2direkt::phase.load() == 3 && bild == 0x005554E0u && auf == 0 && !goTail)
                            {
                                const uint32_t fe2 = q(ts2G(10820u)) & PS2_RAM_MASK;
                                if (q(fe2 + 768u) == 0u && (tick & 7u) == 0u)
                                {
                                    goTail = 0x003FACF8u;   // run as the game's own flow
                                    static uint64_t s_gemeldet = 0; if (tick - s_gemeldet > 120u) { s_gemeldet = tick; std::fprintf(stderr, "[direkt] host: start\n"); }
                                }
                            }
                            // the step chain: one game function per frame (tail call below)
                            if (ts2direkt::laeuft.load() && ts2direkt::phase.load() == 20 && auf == 0 && !goTail)
                            {
                                if (!ts2direkt::kette.empty())
                                {
                                    const auto st = ts2direkt::kette.front(); ts2direkt::kette.erase(ts2direkt::kette.begin());
                                    goTail = st[0]; goA0 = st[1]; goA1 = st[2];
                                    std::fprintf(stderr, "[direkt] step %08x(%x, %x)\n", st[0], st[1], st[2]);
                                }
                                else ts2direkt::phase.store(ts2direkt::gast ? (ts2direkt::gastBeigetreten ? 15 : 11) : 21);
                            }
                            // progress: the game's own screen switches
                            const int ph = ts2direkt::phase.load();
                            if (ts2direkt::laeuft.load())
                            {
                                if (ph == 1 && bild == 0x00554368u)
                                {   // Select Character: the lobby character (cursor set by the Select Character hook), its handler starts the game's GO
                                    ts2direkt::phase.store(4); ts2direkt::dxStand = ts2botmatch::g_dxFertig.load();
                                    { std::lock_guard<std::mutex> l(ts2botmatch::g_dxM); ts2botmatch::g_dxZiel = "=w352>20"; } ts2botmatch::g_dxArt.store(0);
                                    std::fprintf(stderr, "[direkt] host: Select Character, taking the character\n");
                                }
                                else if (ph == 4 && ts2botmatch::g_dxFertig.load() != ts2direkt::dxStand)
                                {   // after the character the game asks for the game name (keyboard box "Enter Game Name", j2680): its END item
                                    // takes the name as it stands (the profile name) and goes on
                                    ts2direkt::phase.store(5); ts2direkt::dxStand = ts2botmatch::g_dxFertig.load();
                                    // the keyboard is no menu (j2681: its only menu row is the title), the cursor already sits on END: the
                                    // game's own X takes the name, pressed once the box has faded in (covered by the loading picture)
                                    ts2botmatch::planStarten({ts2botmatch::Schritt{"da", 0, "Enter Game Name"}, ts2botmatch::Schritt{"", 30, ""}, ts2botmatch::Schritt{"x", 30, ""}, ts2botmatch::Schritt{"sx", 0, "1. TS2 Online"}});   // END once the box is up, then "Choose Network Configuration" row 1 (j2682)
                                    std::fprintf(stderr, "[direkt] host: character taken, game name box -> X on END\n");
                                }
                                else if (ph == 5 && false)
                                {   // a match setup box may follow (0x1C2 wide, cursor on its GO row)
                                    ts2direkt::phase.store(6); ts2direkt::dxStand = ts2botmatch::g_dxFertig.load();
                                    { std::lock_guard<std::mutex> l(ts2botmatch::g_dxM); ts2botmatch::g_dxZiel = "=w450"; } ts2botmatch::g_dxArt.store(0);
                                    std::fprintf(stderr, "[direkt] host: game name taken\n");
                                }
                                else if ((ph == 1 || ph == 4 || ph == 5 || ph == 6 || ph == 21) && bild == 0x005554E0u) { ts2direkt::phase.store(2); ts2direkt::seit = tick; ts2botmatch::g_planSignal.store(1); std::fprintf(stderr, "[direkt] host: waiting room open\n"); }
                                else if (ph == 11 && bild == 0x005554C8u)
                                {   // the game list (0x5554C8, rows 0x1A9 wide): the host's game by its name (0x4E7D20 + row * 0x20, count gp-0x2178)
                                    const int n = int(q(ts2G(0x2178u))); std::string host; { std::lock_guard<std::mutex> l(ts2direkt::m); host = ts2direkt::hostName; }
                                    int zeile = -1;
                                    for (int k = 0; k < n && k < 8; ++k)
                                    { const char *z = reinterpret_cast<const char *>(r + ts2A(0x004E7D20u) + uint32_t(k) * 0x20u); if (!host.empty() && std::strncmp(z, host.c_str(), 31) == 0) { zeile = k; break; } }
                                    if (zeile < 0 && n == 1) zeile = 0;   // one game in the list: that is the lobby's (the game name can differ from the lobby name)
                                    if (zeile >= 0)
                                    {
                                        // join (what the row handler 0x3FA0F8 and then the search screen's update 0x3FC480 do, without their
                                        // character screen): role guest, gp-4612 = game index, 0x3D5750(0x368298(i), 0x368260(i)) takes the game's
                                        // mode and team flag, 0x3D55C8(1) player table, 0x3680A8(i) joins the session (gp-8452 function);
                                        // 0x3680C8 (gp-8604) becomes non-zero once in, then the waiting room 0x5554E0 (phase 15 below)
                                        w(ts2G(7348u), 2u); w(ts2G(4612u), uint32_t(zeile));
                                        const uint32_t s0 = ruf(0x00368298u, uint32_t(zeile)), s1 = ruf(0x00368260u, uint32_t(zeile));
                                        // the session search screen's update keeps the network polled while joining (0x3FC4C8: gp-7400 = 2 joining,
                                        // gp-7132 = 1 a game is chosen, gp-7392 = tries; with tries > 0 it only polls 0x3680C8 and opens the waiting room)
                                        r[ts2G(7400u) & PS2_RAM_MASK] = 2u; r[ts2G(7132u) & PS2_RAM_MASK] = 1u; w(ts2G(7392u), 1u);
                                        ts2direkt::kette = {{0x003D5750u, s0, s1}, {0x003D55C8u, 1u, 0u}, {0x003680A8u, uint32_t(zeile), 0u}, {0x003D5A98u, 0x00555528u, 0u}}; ts2direkt::gastBeigetreten = true;
                                        ts2direkt::phase.store(20);
                                        std::fprintf(stderr, "[direkt] guest: host's game in row %d of %d -> join (%x, %x)\n", zeile, n, s0, s1);
                                    }
                                }
                                else if (ph == 12 && ts2botmatch::g_dxFertig.load() != ts2direkt::dxStand)
                                {   // joined: Select Character (rows 0x160 wide, one per character), the cursor is on the lobby character
                                    ts2direkt::phase.store(14); ts2direkt::dxStand = ts2botmatch::g_dxFertig.load();
                                    { std::lock_guard<std::mutex> l(ts2botmatch::g_dxM); ts2botmatch::g_dxZiel = "=w352>20"; } ts2botmatch::g_dxArt.store(0);
                                    std::fprintf(stderr, "[direkt] guest: joining, picking the character\n");
                                }
                                else if (ph == 15 && q(ts2G(8604u)) != 0u && auf == 0 && !goTail)
                                {   // in the session: the waiting room (what 0x3FC52C does)
                                    w(ts2G(7392u), 0u); ts2direkt::phase.store(14); goTail = 0x003D5A98u; goA0 = 0x005554E0u;
                                    std::fprintf(stderr, "[direkt] guest: joined the session -> waiting room\n");
                                }
                                else if ((ph == 11 || ph == 12 || ph == 14) && bild == 0x005554E0u) { ts2direkt::phase.store(13); ts2direkt::laeuft.store(false); ts2botmatch::g_planSignal.store(2); std::fprintf(stderr, "[direkt] guest: in the waiting room\n"); }
                                else if (ph == 31 && bild == 0x00554288u) { ts2direkt::phase.store(0); ts2direkt::laeuft.store(false); std::fprintf(stderr, "[direkt] co-op: level loading\n"); }
                                else if (ph == 3 && bild == 0x00554288u) { ts2direkt::phase.store(0); ts2direkt::laeuft.store(false); std::fprintf(stderr, "[direkt] host: match loading\n"); }
                                // the game fell back to the Network screen (search failed, session refused) or nothing happens for 45 s
                                if (ts2direkt::laeuft.load() && ph != 2 && ph < 30 && (bild == 0x005554F8u || tick - ts2direkt::seit > 2700u))
                                    abbruch(2, bild == 0x005554F8u ? "back on the Network screen" : "timeout");
                            }
                        }
                        if (goTail)
                        {   // a0 = 0 (no menu), ra stays the screen update's return address: the function returns where the prologue would
                            PS2Runtime::RecompiledFunction g = rt->lookupFunction(goTail);
                            if (g) { SET_GPR_U32(c, 4, goA0); SET_GPR_U32(c, 5, goA1); c->pc = goTail; g(r, c, rt); return true; }
                        }
                        return false;
                    };
                    if (s_prolog) runtime.registerFunction(0x003D9548u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        if (ts2direkt::lauf(r, c, rt)) return;
                        c->pc = 0x003D9548u; s_prolog(r, c, rt);
                    });
                    // the title screen's update (0x3F7628) has no prologue: the co-op boot's first step runs from here
                    static PS2Runtime::RecompiledFunction s_titelUpd = runtime.lookupFunction(0x003F7628u);
                    if (s_titelUpd && std::getenv("TS2_KOOP_BOOT")) runtime.registerFunction(0x003F7628u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        if (ts2direkt::lauf(r, c, rt)) return;
                        c->pc = 0x003F7628u; s_titelUpd(r, c, rt);
                    });
                    runtime.registerFunction(0x003D5A98u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        uint32_t d = GPR_U32(c, 4) & PS2_RAM_MASK; const uint32_t ra = GPR_U32(c, 31);
                        auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        // back from a network match (GAME OVER -> Main menu ends on the Network Game screen, caller 0x3F8348, j1997):
                        // a lobby match returns to the lobby instead
                        if (d == 0x005554F8u && ra == 0x003F8348u && ts2lobby::imMatch())
                        {
                            ts2lobby::befehlExtern("matchende"); ts2lobby::zeigen();
                            d = kVollDesc; SET_GPR_U32(c, 4, kVollDesc);
                        }
                        ts2fig::screen.store(d);
                        // Tests (TS2_KOOP_TEST_LEVEL=<n>): when the story level select (USA 0x5544B8, measured j2187) comes up on the
                        // co-op host, press Down n times, so the host's scripted X picks story level n+1 like a player would
                        if (d == 0x005544B8u)
                        {
                            static const int n = [] { const char *e = std::getenv("TS2_KOOP_TEST_LEVEL"); return e && *e ? std::atoi(e) : 0; }();
                            static bool erledigt = false;
                            if (n > 0 && n < 20 && !erledigt && ts2netplay::aktiv() && ts2netplay::ich() == 0 && !ts2botmatch::aktiv)
                            {
                                erledigt = true;
                                // through the scripted input (it sets the pad every tick, a plan press would be overwritten): after the
                                // fade-in n x Down, then X; the script's own presses are muted meanwhile
                                const uint64_t t0 = g_ps2xInputTick.load(std::memory_order_relaxed) + 120u;
                                for (int k = 0; k < n; ++k) g_skriptExtra.emplace_back(t0 + uint64_t(k) * 40u, "down");
                                const uint64_t tx = t0 + uint64_t(n) * 40u + 30u; g_skriptExtra.emplace_back(tx, "x");
                                g_skriptStummAb = t0 - 120u; g_skriptStummBis = tx + 60u;
                                std::fprintf(stderr, "[koop] test: level select, %d x Down then X (ticks %llu..%llu)\n", n, (unsigned long long)t0, (unsigned long long)tx);
                            }
                        }
                        if (d == 0x00554288u) ts2fig::ladeAb.store(0);   // the game's own LOADING screen takes over
                        if (d == 0x00554368u || d == 0x005554C8u)
                        {
                            const uint32_t gp = GPR_U32(c, 28); auto b8 = [&](uint32_t a) { return static_cast<unsigned>(r[a & PS2_RAM_MASK]); };
                            { uint32_t lv, md; std::memcpy(&lv, r + ts2A(0x004A9030u) + 0x48u, 4); std::memcpy(&md, r + ts2A(0x004A9030u) + 0x4Cu, 4); if (ts2fig::logAn) std::fprintf(stderr, "[figwahl] game: level %u mode %u, gp-10944 %d\n", lv, md, static_cast<int32_t>(q(GPR_U32(c, 28) - 10944u))); }
                            if (ts2fig::logAn) std::fprintf(stderr, "[figwahl] game opens Select Character %06x: players %d, picker %d, state %u %u %u %u, 0x507:20176+12 %d, +20188 %d, flag8 %x\n", d,
                                static_cast<int32_t>(q(ts2G(7092u))), static_cast<int32_t>(q(ts2G(10820u))), b8(ts2G(4616u)), b8(ts2G(4615u)), b8(ts2G(4614u)), b8(ts2G(4613u)),
                                static_cast<int32_t>(q(0x01FB0000u + 20176u + 12u)), static_cast<int32_t>(q(0x01FB0000u + 20188u)), q(d + 8));
                        }
                        static const bool log = std::getenv("TS2_SCREENLOG") != nullptr;
                        if (log && d && d < PS2_RAM_SIZE - 0x20u)
                            std::fprintf(stderr, "[screenlog] switch to %06x {%x %x %x %x %x %x} from %x tick %u\n", d, q(d), q(d + 4), q(d + 8), q(d + 12), q(d + 16), q(d + 20), ra,
                                         static_cast<unsigned>(g_ps2xInputTick.load(std::memory_order_relaxed)));
                        c->pc = 0x003D5A98u; s_screen(r, c, rt);
                        // research (TS2_SETUPDIFF=1, direct match start): which game globals each screen of the network match
                        // setup changed - words of the setup area 0x4A8000..0x4AC000 and the gp area gp-0x3000..gp, against the
                        // last screen switch
                        static const bool sdiff = std::getenv("TS2_SETUPDIFF") != nullptr;
                        if (sdiff)
                        {
                            static std::vector<uint32_t> alt1, alt2; const uint32_t gpb = (GPR_U32(c, 28) & PS2_RAM_MASK) - 0x3000u;
                            std::vector<uint32_t> n1(0x1000), n2(0xC00);
                            std::memcpy(n1.data(), r + 0x004A8000u, 0x4000); std::memcpy(n2.data(), r + gpb, 0x3000);
                            if (!alt1.empty())
                            {
                                int k = 0;
                                for (size_t i = 0; i < n1.size() && k < 60; ++i) if (n1[i] != alt1[i]) { ++k; std::fprintf(stderr, "[setupdiff] %06x: %08x -> %08x\n", unsigned(0x004A8000u + i * 4), alt1[i], n1[i]); }
                                for (size_t i = 0; i < n2.size() && k < 120; ++i) if (n2[i] != alt2[i]) { ++k; std::fprintf(stderr, "[setupdiff] gp-%04x: %08x -> %08x\n", unsigned(0x3000u - i * 4), alt2[i], n2[i]); }
                            }
                            alt1 = n1; alt2 = n2;
                        }
                    });
                static PS2Runtime::RecompiledFunction s_zurueck = runtime.lookupFunction(0x003D5A10u);
                // Select Character (screen 0x554368 / 0x5554C8): item handler 0x3E3F30 takes the head the cursor is on (menu +0x398 =
                // index, item +0x18 = character id). Opened from the lobby: take the id, back to the lobby. In the lobby's match
                // setup (plan): put the cursor on the character picked in the lobby first.
                {
                    static PS2Runtime::RecompiledFunction s_figOrig = runtime.lookupFunction(0x003E3F30u);
                    static PS2Runtime::RecompiledFunction s_aktMenu = runtime.lookupFunction(0x0024D0D0u);
                    runtime.registerFunction(0x003E3F30u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        const R5900Context save = *c;
                        const uint32_t a0 = GPR_U32(c, 4) & PS2_RAM_MASK;
                        uint32_t m = 0;
                        auto menuArtig = [&](uint32_t x) { return x && x < PS2_RAM_SIZE - 0x400u && q(x + 0x390) > 20u && q(x + 0x390) < 400u; };
                        if (menuArtig(a0)) m = a0;
                        else if (s_aktMenu && a0) { SET_GPR_U32(c, 4, a0); SET_GPR_U32(c, 31, 0x003E3F30u); c->pc = 0x0024D0D0u; s_aktMenu(r, c, rt); const uint32_t v = GPR_U32(c, 2) & PS2_RAM_MASK; *c = save; if (menuArtig(v)) m = v; }
                        auto itemAt = [&](uint32_t k) { uint32_t it = q(m + 0x38C) & PS2_RAM_MASK; for (uint32_t j = 0; j < k && it; ++j) it = q(it + 0x4) & PS2_RAM_MASK; return it; };
                        if (ts2fig::wahl.load() && g_ps2xInputTick.load(std::memory_order_relaxed) < ts2fig::wahlAb.load() + 20u) { std::fprintf(stderr, "[lobby] Select Character: the opening press is ignored\n"); return; }
                        if (m && ts2fig::wahl.load())
                        {
                            const uint32_t it = itemAt(q(m + 0x398)); const int id = it ? static_cast<int>(q(it + 0x18)) : -1;
                            int idx = -1; for (int i = 0; i < ts2fig::kN; ++i) if (static_cast<int>(q(0x00009000u + static_cast<uint32_t>(i) * 0x20u)) == id) { idx = i; break; }
                            std::fprintf(stderr, "[lobby] Select Character: id %d -> list %d\n", id, idx);
                            if (idx >= 0) ts2lobby::befehlExtern("figur =" + std::to_string(idx));
                            ts2fig::wahl.store(false);
                            if (s_screen) { SET_GPR_U32(c, 4, kVollDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); }
                            return;
                        }
                        if (m && ts2botmatch::aktiv)
                        {
                            const int want = ts2fig::matchId.load();
                            if (want >= 0)
                            {
                                uint32_t it = q(m + 0x38C) & PS2_RAM_MASK; const uint32_t n = q(m + 0x390);
                                for (uint32_t k = 0; k < n && it; ++k, it = q(it + 0x4) & PS2_RAM_MASK)
                                    if (k > 0 && static_cast<int>(q(it + 0x18)) == want && q(it + 0x30) == 0x003E3F30u) { std::memcpy(r + ((m + 0x398) & PS2_RAM_MASK), &k, 4); std::fprintf(stderr, "[lobby] match setup: character id %d (row %u)\n", want, k); break; }
                            }
                        }
                        c->pc = 0x003E3F30u; s_figOrig(r, c, rt);
                    });
                    // The pick itself runs in the screen's update 0x3E4760: per local player a state byte at gp-4616 (1 = picking,
                    // then on to 5 = done; when all are done the game starts the level). The pick is the word at
                    // *(gp-11028) + player * 8404 + 208 (handler 0x3E3F30 writes it there). Opened from the lobby: as soon as the
                    // state leaves 1, take that character and go back to the lobby before the game moves on (j1955: level 0
                    // started). Lobby match setup: keep the cursor on the lobby's character while the state is 1.
                    static PS2Runtime::RecompiledFunction s_figUpd = runtime.lookupFunction(0x003E4760u);
                    runtime.registerFunction(0x003E4760u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        const uint32_t gp = GPR_U32(c, 28), scr = GPR_U32(c, 4) & PS2_RAM_MASK;
                        const unsigned st = r[(ts2G(4616u)) & PS2_RAM_MASK];
                        {   // research log: state changes of the local picker (both ways of opening)
                            static unsigned alt = 99u; if (st != alt) { if (ts2fig::logAn) std::fprintf(stderr, "[figwahl] state %u -> %u (%s, tick %u)\n", alt, st, ts2fig::wahl.load() ? "lobby" : "game", static_cast<unsigned>(g_ps2xInputTick.load(std::memory_order_relaxed))); alt = st; }
                        }
                        bool zurueck = false;
                        if (ts2fig::wahl.load())
                        {   // triangle on the screen: the game ignores it here (network flow), so back to the lobby without a change
                            uint16_t pt = 0; uint8_t ax[4] = {0x80, 0x80, 0x80, 0x80};
                            if (g_skriptPadDa) pt = g_skriptPad; else ::ps2xGsBridgePad(pt, ax);
                            static bool vorher = true; const bool jetzt = (pt & 0x1000u) != 0;
                            zurueck = jetzt && !vorher && g_ps2xInputTick.load(std::memory_order_relaxed) > ts2fig::wahlAb.load() + 20u; vorher = jetzt;
                        }
                        if (zurueck)
                        {
                            std::fprintf(stderr, "[lobby] Select Character: back without a pick\n");
                            ts2fig::wahl.store(false);
                            if (s_screen) { SET_GPR_U32(c, 4, kVollDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); }
                            return;
                        }
                        const bool startPos = ts2fig::wahl.load() && st == 2u && ts2fig::wahlStartId.load() >= 0;
                        if (scr && (startPos || (!ts2fig::wahl.load() && ts2botmatch::aktiv && st == 1u)))
                        {
                            const int want = startPos ? ts2fig::wahlStartId.exchange(-1) : ts2fig::matchId.load();
                            if (want >= 0 && s_aktMenu)
                            {
                                const R5900Context save = *c;
                                SET_GPR_U32(c, 4, scr); SET_GPR_U32(c, 31, 0x003E4760u); c->pc = 0x0024D0D0u; s_aktMenu(r, c, rt); const uint32_t m = GPR_U32(c, 2) & PS2_RAM_MASK; *c = save;
                                if (m && m < PS2_RAM_SIZE - 0x400u && q(m + 0x390) > 20u && q(m + 0x390) < 400u)
                                {
                                    uint32_t it = q(m + 0x38C) & PS2_RAM_MASK; const uint32_t n = q(m + 0x390);
                                    for (uint32_t k = 0; k < n && it; ++k, it = q(it + 0x4) & PS2_RAM_MASK)
                                        if (k > 0 && static_cast<int>(q(it + 0x18)) == want && q(it + 0x30) == 0x003E3F30u)
                                        {
                                            if (q(m + 0x398) != k) { std::memcpy(r + ((m + 0x398) & PS2_RAM_MASK), &k, 4); std::fprintf(stderr, "[lobby] match setup: cursor on character id %d (row %u)\n", want, k); }
                                            break;
                                        }
                                }
                            }
                        }
                        c->pc = 0x003E4760u; s_figUpd(r, c, rt);
                    });
                }
                static PS2Runtime::RecompiledFunction s_menuNeu = runtime.lookupFunction(0x0024C718u);
                static PS2Runtime::RecompiledFunction s_lay2 = runtime.lookupFunction(0x002534B0u);
                static PS2Runtime::RecompiledFunction s_strcpy = runtime.lookupFunction(0x00490180u);
                static PS2Runtime::RecompiledFunction s_f24db58 = runtime.lookupFunction(0x0024DB58u);
                static PS2Runtime::RecompiledFunction s_f2530e0 = runtime.lookupFunction(0x002530E0u);
                static PS2Runtime::RecompiledFunction s_f24d848 = runtime.lookupFunction(0x0024D848u);
                static PS2Runtime::RecompiledFunction s_f250620 = runtime.lookupFunction(0x00250620u);
                static PS2Runtime::RecompiledFunction s_f2507a8 = runtime.lookupFunction(0x002507A8u);
                static PS2Runtime::RecompiledFunction s_f3d9528 = runtime.lookupFunction(0x003D9528u);
                

                {
                    uint8_t *r0 = runtime.memory().getRDRAM();
                    const uint32_t desc[6] = {0x003E9F40u, 0x003E9F08u, 0u, 0u, kLobbyBau, 0u};
                    std::memcpy(r0 + kLobbyDesc, desc, sizeof desc);
                }
                // The lobby screen reuses the game's own Arcade Type builder 0x3E9C90 (so frame, glow, footer hints and
                // animation are exactly the game's) and rewrites its menu right before the layout call: the three items get
                // our texts/handlers, three more are added, the box is widened, the title replaced.
                static PS2Runtime::RecompiledFunction s_arcadeBau = runtime.lookupFunction(0x003E9C90u);
                // the box width has to be set before the items exist (they take their position from it)
                static PS2Runtime::RecompiledFunction s_menuNeuOrig = runtime.lookupFunction(0x0024C718u);
                // research (TS2_OPT_DUMP=1): the arcade Options screen of the running game mode: every option (id, name), its
                // choices and the value the game loads (0x3E4EC0 fills them from the match settings)
                static PS2Runtime::RecompiledFunction s_optLaden = runtime.lookupFunction(0x003E4EC0u);
                static PS2Runtime::RecompiledFunction s_optFinde = runtime.lookupFunction(0x0024CF10u);
                runtime.registerFunction(0x003E4EC0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t menu = GPR_U32(c, 4) & PS2_RAM_MASK;
                    s_optLaden(r, c, rt);
                    if (menu && menu < PS2_RAM_SIZE - 0x400u)
                    {
                        // online lobby: the host's match settings go into the screen's rows (the screen stores its rows
                        // into the match settings itself, 0x3E5220), so the match runs with exactly these rules
                        auto q0 = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        uint32_t it0 = q0(menu + 0x38C) & PS2_RAM_MASK; int gesetzt = 0;
                        for (uint32_t k = 0; k < 40 && it0 && it0 < PS2_RAM_SIZE - 0x100u; ++k, it0 = q0(it0 + 0x4) & PS2_RAM_MASK)
                        {
                            const uint32_t id = q0(it0 + 0x18); if (id >= 32u) continue;
                            const int w = ts2lobby::optWert(static_cast<int>(id)); if (w < 0 || static_cast<uint32_t>(w) >= q0(it0 + 0x40)) continue;
                            const uint32_t wv = static_cast<uint32_t>(w); std::memcpy(r + it0 + 0x44, &wv, 4); ++gesetzt;
                            std::fprintf(stderr, "[Online+] match setting %u = %d\n", id, w);
                        }
                        if (gesetzt) std::fprintf(stderr, "[Online+] %d match settings written into the Options screen\n", gesetzt);
                    }
                    static const bool dump = std::getenv("TS2_OPT_DUMP") != nullptr;
                    if (!dump || !menu || menu >= PS2_RAM_SIZE - 0x400u) return;
                    const R5900Context save = *c;
                    auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                    auto str = [&](uint32_t a) { a &= PS2_RAM_MASK; return a && a < PS2_RAM_SIZE - 0x40u ? std::string(reinterpret_cast<const char *>(r + a), strnlen(reinterpret_cast<const char *>(r + a), 40)) : std::string(); };
                    std::fprintf(stderr, "[opt] mode %u type %u menu %06x items %u\n", q(0x01FB4EFCu), q(0x01FB4F00u), menu, q(menu + 0x390));
                    uint32_t it = q(menu + 0x38C) & PS2_RAM_MASK;
                    for (uint32_t k = 0; k < 40 && it && it < PS2_RAM_SIZE - 0x100u; ++k, it = q(it + 0x4) & PS2_RAM_MASK)
                    {
                        const uint32_t id = q(it + 0x18);
                        uint32_t o = 0;
                        if (s_optFinde && id < 0x100u) { SET_GPR_U32(c, 4, menu); SET_GPR_U32(c, 5, id); SET_GPR_U32(c, 31, 0x003E4EE8u); c->pc = 0x0024CF10u; s_optFinde(r, c, rt); o = GPR_U32(c, 2) & PS2_RAM_MASK; *c = save; }
                        std::string wahl; uint32_t ch = q(it + 0x48) & PS2_RAM_MASK;
                        for (uint32_t n = 0; n < 40 && ch && ch < PS2_RAM_SIZE - 0x40u; ++n, ch = q(ch + 0x18) & PS2_RAM_MASK) wahl += "|" + str(q(ch + 0x4));
                        std::fprintf(stderr, "[opt]   id %d '%s' item %06x obj %06x n %u it44 %d obj44 %d choices %s\n", static_cast<int32_t>(id), str(q(it + 0x20)).c_str(), it, o, q(it + 0x40), static_cast<int32_t>(q(it + 0x44)), o && o < PS2_RAM_SIZE - 0x80u ? static_cast<int32_t>(q(o + 0x44)) : -9, wahl.c_str());
                    }
                });
                // ---- drawing helpers with the game's own 2D routines (frontend coordinates 512 x 448) ----
                static PS2Runtime::RecompiledFunction s_texSlot = runtime.lookupFunction(0x00253FD8u);
                static PS2Runtime::RecompiledFunction s_texBind = runtime.lookupFunction(0x003436C8u);
                static PS2Runtime::RecompiledFunction s_blend = runtime.lookupFunction(0x00343A38u);
                static PS2Runtime::RecompiledFunction s_quad = runtime.lookupFunction(0x00345238u);
                static PS2Runtime::RecompiledFunction s_text = runtime.lookupFunction(0x002059F8u);
                static PS2Runtime::RecompiledFunction s_teamBalken = runtime.lookupFunction(0x003DA988u);
                static PS2Runtime::RecompiledFunction s_schereFn = runtime.lookupFunction(0x00343C48u);
                static PS2Runtime::RecompiledFunction s_textBreite = runtime.lookupFunction(0x00204388u);
                static PS2Runtime::RecompiledFunction s_schrift = runtime.lookupFunction(0x00204088u);
                struct Zeichner
                {
                    uint8_t *r; R5900Context *c; PS2Runtime *rt; R5900Context basis;
                    uint32_t basisSp() { R5900Context *b = &basis; return GPR_U32(b, 29); }
                    void ruf(PS2Runtime::RecompiledFunction f, uint32_t adr)
                    { SET_GPR_U32(c, 29, basisSp() - 0x200u); SET_GPR_U32(c, 31, 0x00253F30u); c->pc = adr; f(r, c, rt); }
                    void frisch() { *c = basis; }
                    void schere(int x0, int y0, int x1, int y1)
                    {
                        if (!s_schereFn) return;
                        frisch(); SET_GPR_U32(c, 4, static_cast<uint32_t>(x0)); SET_GPR_U32(c, 5, static_cast<uint32_t>(y0)); SET_GPR_U32(c, 6, static_cast<uint32_t>(x1)); SET_GPR_U32(c, 7, static_cast<uint32_t>(y1));
                        ruf(s_schereFn, 0x00343C48u);
                    }
                    // texture (game texture id) into a rect, colour 0xRRGGBB80-style as the game passes it
                    void bild(uint32_t tex, int x0, int y0, int x1, int y1, uint32_t farbe = 0x80808080u, uint32_t modus = 2u)
                    {
                        if (!s_texSlot || !s_texBind || !s_blend || !s_quad) return;
                        frisch(); SET_GPR_U32(c, 4, tex); ruf(s_texSlot, 0x00253FD8u); const uint32_t slot = GPR_U32(c, 2);
                        frisch(); SET_GPR_U32(c, 4, slot); ruf(s_texBind, 0x003436C8u);
                        frisch(); SET_GPR_U32(c, 4, modus); ruf(s_blend, 0x00343A38u);
                        uint32_t basisTab; std::memcpy(&basisTab, r + ts2G(0x22D0u), 4); /* gp-0x22D0 (USA 0x59DF20; PAL through ts2G) */ basisTab &= PS2_RAM_MASK; uint32_t eintrag; std::memcpy(&eintrag, r + basisTab, 4); eintrag &= PS2_RAM_MASK;
                        uint16_t tw = 64, th = 64;
                        if (eintrag && eintrag < PS2_RAM_SIZE - 0x10000u) { const uint32_t e = eintrag + slot * 0xACu; if (e < PS2_RAM_SIZE - 0x100u) { std::memcpy(&tw, r + e + 0x78, 2); std::memcpy(&th, r + e + 0x86, 2); } }
                        { static int protokoll = 0; if (protokoll < 12 && tex >= 264 && tex <= 275) { ++protokoll; std::fprintf(stderr, "[Online+] tex %u slot %u tab %06x entry %06x w %u h %u\n", tex, slot, basisTab, eintrag, tw, th); } }
                        frisch();
                        SET_GPR_U32(c, 4, static_cast<uint32_t>(x0)); SET_GPR_U32(c, 5, static_cast<uint32_t>(y0)); SET_GPR_U32(c, 6, static_cast<uint32_t>(x1)); SET_GPR_U32(c, 7, static_cast<uint32_t>(y1));
                        SET_GPR_U32(c, 8, 0u); SET_GPR_U32(c, 9, 0u); SET_GPR_U32(c, 10, static_cast<uint32_t>(tw) * 16u); SET_GPR_U32(c, 11, static_cast<uint32_t>(th) * 16u);   // UV in 1/16 texel
                        const uint32_t sp = basisSp() - 0x200u; std::memcpy(r + (sp & PS2_RAM_MASK), &farbe, 4);
                        ruf(s_quad, 0x00345238u);
                    }
                    // flat colour rect the way the game fills its menu boxes (texture 0x74, blend 5, colour 0xRRGGBB00)
                    void rechteck(int x0, int y0, int x1, int y1, uint32_t farbe)
                    {
                        if (!s_texSlot || !s_texBind || !s_blend || !s_quad) return;
                        frisch(); SET_GPR_U32(c, 4, 0x74u); ruf(s_texSlot, 0x00253FD8u); const uint32_t slot = GPR_U32(c, 2);
                        frisch(); SET_GPR_U32(c, 4, slot); ruf(s_texBind, 0x003436C8u);
                        frisch(); SET_GPR_U32(c, 4, 5u); ruf(s_blend, 0x00343A38u);
                        frisch();
                        SET_GPR_U32(c, 4, static_cast<uint32_t>(x0)); SET_GPR_U32(c, 5, static_cast<uint32_t>(y0)); SET_GPR_U32(c, 6, static_cast<uint32_t>(x1)); SET_GPR_U32(c, 7, static_cast<uint32_t>(y1));
                        SET_GPR_U32(c, 8, 0u); SET_GPR_U32(c, 9, 0u); SET_GPR_U32(c, 10, 8u); SET_GPR_U32(c, 11, 8u);
                        const uint32_t sp = basisSp() - 0x200u; std::memcpy(r + (sp & PS2_RAM_MASK), &farbe, 4);
                        ruf(s_quad, 0x00345238u);
                    }
                    int breite(uint32_t adr) { if (!s_textBreite) return 0; frisch(); SET_GPR_U32(c, 4, adr); ruf(s_textBreite, 0x00204388u); return static_cast<int32_t>(GPR_U32(c, 2)); }
                    uint32_t schrift(uint32_t nr) { if (!s_schrift) return 0; frisch(); SET_GPR_U32(c, 4, nr); ruf(s_schrift, 0x00204088u); return GPR_U32(c, 2); }   // returns the font before
                    void text(uint32_t adr, float x, float y, uint32_t farbe = 0x80808080u, uint32_t schatten = 0x14141480u)
                    {
                        if (!s_text) return;
                        if (s_blend) { frisch(); SET_GPR_U32(c, 4, 1u); ruf(s_blend, 0x00343A38u); }   // normal blending again after a flat rect (mode 5 turns glyphs into blocks)
                        frisch(); SET_GPR_U32(c, 4, adr); SET_GPR_U32(c, 5, farbe); SET_GPR_U32(c, 6, schatten); c->f[12] = x; c->f[13] = y;
                        ruf(s_text, 0x002059F8u);
                    }
                    void balken(int team, int x, int y, int w, int h, float alpha)
                    {
                        if (!s_teamBalken) return;
                        frisch(); SET_GPR_U32(c, 4, static_cast<uint32_t>(team)); SET_GPR_U32(c, 5, static_cast<uint32_t>(x)); SET_GPR_U32(c, 6, static_cast<uint32_t>(y));
                        SET_GPR_U32(c, 7, static_cast<uint32_t>(w)); SET_GPR_U32(c, 8, static_cast<uint32_t>(h)); c->f[12] = alpha;
                        ruf(s_teamBalken, 0x003DA988u);
                    }
                };
                // ---- glowing panels (lobby: map panel and party): TS2 keeps outline and glow only for the menu with focus,
                // so each side menu is drawn through a stand-in menu in unused RAM: a copy of the left box (draw state and
                // glow animation) placed on the side menu's rect. Prepared after each update; its background goes under the
                // side menu's rows (pass 1), outline and glow come right after the left box's glow (pass 2).
                static PS2Runtime::RecompiledFunction s_menuGlanzOrig = runtime.lookupFunction(0x00252F48u);
                static PS2Runtime::RecompiledFunction s_menuZeichnenOrig = runtime.lookupFunction(0x00252998u);
                static PS2Runtime::RecompiledFunction s_rahmenLinie = runtime.lookupFunction(0x0024EF80u);
                static PS2Runtime::RecompiledFunction s_rahmenGlanz = runtime.lookupFunction(0x0024F9B8u);
                static PS2Runtime::RecompiledFunction s_rahmenGrund = runtime.lookupFunction(0x0024E5A0u);
                static PS2Runtime::RecompiledFunction s_schere = runtime.lookupFunction(0x00343C48u);
                static void (*s_ladeFn)(uint8_t *, R5900Context *, PS2Runtime *) = nullptr; static uint64_t s_ladeTick = 0;
                // research (TS2_SCISSORLOG=1): scissor rects 0x343C48 with caller, once per new combination (split screen viewports)
                if (std::getenv("TS2_SCISSORLOG"))
                {
                    static PS2Runtime::RecompiledFunction s_schOrig = runtime.lookupFunction(0x00343C48u);
                    runtime.registerFunction(0x00343C48u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        static std::set<std::string> gesehen;
                        char k[96]; std::snprintf(k, sizeof k, "%d %d %d %d ra %x", static_cast<int32_t>(GPR_U32(c, 4)), static_cast<int32_t>(GPR_U32(c, 5)), static_cast<int32_t>(GPR_U32(c, 6)), static_cast<int32_t>(GPR_U32(c, 7)), GPR_U32(c, 31));
                        if (gesehen.size() < 300 && gesehen.insert(k).second) std::fprintf(stderr, "[scissor] %s tick %u\n", k, static_cast<unsigned>(g_ps2xInputTick.load(std::memory_order_relaxed)));
                        c->pc = 0x00343C48u; s_schOrig(r, c, rt);
                    });
                }
                // Loading screen of the online lobby: while the game sets the match up through its own menus (lobby plan), every
                // screen on that way draws this after its menus (they have to be drawn: the lobby plan reads the highlight flags they set, j1963), opaque (alpha 0x80): dark background, a lobby style panel with the map picture,
                // mode, map and players. Ends at the game's own LOADING screen, back in the lobby, or after 150 s.
                {
                    static void (*s_lade)(uint8_t *, R5900Context *, PS2Runtime *) = [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        const uint64_t ab = ts2fig::ladeAb.load(), t = g_ps2xInputTick.load(std::memory_order_relaxed);
                        if (!ab) return;
                        s_ladeTick = t;
                        if (t > ab + 9000u) { ts2fig::ladeAb.store(0); return; }
                        auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        const R5900Context save = *c;
                        Zeichner z{r, c, rt, save};
                        z.schere(0, 0, 640, 480);
                        z.rechteck(0, 370, 512, 448, 0x05060C80u); z.rechteck(0, 368, 512, 370, 0x4060B480u);   // footer bar: hides the hints of the screens behind
                        const int pw = 300, ph = 196, px = 256 - pw / 2, py = 120;
                        z.rechteck(px - 2, py - 2, px + pw + 2, py + ph + 2, 0x4060B480u);   // the lobby's blue edge
                        z.rechteck(px, py, px + pw, py + ph, 0x0C0E2080u);
                        const std::vector<std::string> zl = ts2lobby::ladeZeilen();
                        const int bild = ts2lobby::ladeBild();
                        auto zeile = [&](int k, const std::string &txt, int y, uint32_t font, uint32_t farbe) {
                            const uint32_t ta = 0x000F3C00u + static_cast<uint32_t>(k) * 0x80u;
                            std::memcpy(r + ta, txt.c_str(), std::min<size_t>(txt.size() + 1, 0x7F)); r[ta + 0x7F] = 0;
                            const uint32_t alt = z.schrift(font); const int w = z.breite(ta);
                            z.text(ta, static_cast<float>(256 - w / 2), static_cast<float>(y), farbe, 0x0A0A0A80u); z.schrift(alt);
                        };
                        // dots move, so the screen is visibly alive
                        const int pkt = static_cast<int>((t / 30u) % 4u);
                        if (zl.size() >= 3) zeile(0, zl[0] + std::string(static_cast<size_t>(pkt), '.'), py + 10, 1u, 0x80808080u);
                        const int bx0 = 256 - 120, by0 = py + 36, bx1 = 256 + 120, by1 = by0 + 112;
                        if (bild >= 0) { const uint32_t tex = q(ts2A(0x004A8B00u) + static_cast<uint32_t>(bild) * 0x30u + 8u); if (tex && tex < 0x800u) z.bild(tex, bx0, by0, bx1, by1, 0x80808080u, 1u); else z.rechteck(bx0, by0, bx1, by1, 0x1A183000u); }
                        else z.rechteck(bx0, by0, bx1, by1, 0x1A183000u);
                        if (zl.size() >= 3) { zeile(1, zl[1], by1 + 8, 1u, 0x80808080u); zeile(2, zl[2], by1 + 24, 1u, 0x60708080u); }
                        z.frisch();
                    };
                    s_ladeFn = s_lade;
                    // drawn once per frame after ALL screen objects (0x248390 walks the screen list gp-10820: screen draw, its parts,
                    // its overlay), so nothing of the screens behind leaks through (Searching LAN, Connecting, hints)
                    static PS2Runtime::RecompiledFunction s_alleOrig = runtime.lookupFunction(0x00248390u);
                    runtime.registerFunction(0x00248390u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        const bool an = ts2fig::ladeAb.load() != 0;
                        if (an)
                        {   // every screen on the way gets the lobby's title
                            auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                            static const char kTitel[] = "Online Lobby"; std::memcpy(r + 0x000F3FC0u, kTitel, sizeof kTitel);
                            const uint32_t liste = q((GPR_U32(c, 28) & PS2_RAM_MASK) - 10820u) & PS2_RAM_MASK;
                            const int n = liste && liste < PS2_RAM_SIZE - 0x100u ? static_cast<int>(q(liste + 36u)) : 0;
                            for (int k = 0; k < n && k < 32; ++k)
                            {
                                const uint32_t o = q(liste + 8u + 4u * static_cast<uint32_t>(k)) & PS2_RAM_MASK;
                                if (!o || o >= PS2_RAM_SIZE - 0x900u) continue;
                                const uint32_t tp = q(o + 0x828u) & PS2_RAM_MASK;
                                if (tp && tp < PS2_RAM_SIZE - 0x40u) { const uint32_t neuT = 0x000F3FC0u; std::memcpy(r + o + 0x828u, &neuT, 4); }
                            }
                        }
                        const R5900Context vor = *c; c->pc = 0x00248390u; s_alleOrig(r, c, rt);
                        if (an && ts2fig::ladeAb.load()) { R5900Context nach = *c; *c = vor; s_lade(r, c, rt); *c = nach; }
                    });
                    // texts of the screens behind (Searching LAN, "1 Player", hints) come through any panel (the game sorts its text
                    // on top), so while the loading screen is up only the loading screen's own lines (buffer 0x0F3C00) are drawn
                    // GAME OVER menu of a lobby match: "Main menu" leads back to the lobby, so it says so (text and its width)
                    static auto s_lobbyText = [](uint8_t *r, uint32_t a) -> uint32_t {
                        if (a < 0x100000u || a >= PS2_RAM_SIZE - 16u || r[a] != 'M' || std::memcmp(r + a, "Main menu", 10) != 0 || !ts2lobby::imMatch()) return a;
                        static const char kNeu[] = "Back to Lobby"; std::memcpy(r + 0x000F3FE0u, kNeu, sizeof kNeu); return 0x000F3FE0u;
                    };
                    static PS2Runtime::RecompiledFunction s_breiteOrig = runtime.lookupFunction(0x00204388u);
                    runtime.registerFunction(0x00204388u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        const uint32_t a = GPR_U32(c, 4) & PS2_RAM_MASK, n = s_lobbyText(r, a); if (n != a) SET_GPR_U32(c, 4, n);
                        c->pc = 0x00204388u; s_breiteOrig(r, c, rt);
                    });
                    static PS2Runtime::RecompiledFunction s_textOrig = runtime.lookupFunction(0x002059F8u);
                    runtime.registerFunction(0x002059F8u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        uint32_t a = GPR_U32(c, 4) & PS2_RAM_MASK;
                        if (const uint32_t n = s_lobbyText(r, a); n != a) { a = n; SET_GPR_U32(c, 4, n); }
                        // never skip the call (the guest's lobby plan needs what the text pass records, j1975-j1989: the guest stayed
                        // on Select Character): draw it fully transparent instead
                        if (ts2fig::ladeAb.load() && ts2fig::screen.load() != kVollDesc && (a < 0x000F3C00u || a >= 0x000F4000u)) { SET_GPR_U32(c, 5, GPR_U32(c, 5) & 0xFFFFFF00u); SET_GPR_U32(c, 6, GPR_U32(c, 6) & 0xFFFFFF00u); }
                        c->pc = 0x002059F8u; s_textOrig(r, c, rt);
                    });
                    // the core text routines behind the other text calls (hints like "Back" use them directly): text in a2
                    static PS2Runtime::RecompiledFunction s_kern1 = runtime.lookupFunction(0x00205078u), s_kern2 = runtime.lookupFunction(0x00205108u);
                    runtime.registerFunction(0x00205078u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        uint32_t a = GPR_U32(c, 6) & PS2_RAM_MASK;
                        if (const uint32_t n = s_lobbyText(r, a); n != a) { a = n; SET_GPR_U32(c, 6, n); }
                        if (ts2fig::ladeAb.load() && ts2fig::screen.load() != kVollDesc && (a < 0x000F3C00u || a >= 0x000F4000u)) SET_GPR_U32(c, 7, GPR_U32(c, 7) & 0xFFFFFF00u);   // colour a3: transparent
                        c->pc = 0x00205078u; s_kern1(r, c, rt);
                    });
                    runtime.registerFunction(0x00205108u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        uint32_t a = GPR_U32(c, 6) & PS2_RAM_MASK;
                        if (const uint32_t n = s_lobbyText(r, a); n != a) { a = n; SET_GPR_U32(c, 6, n); }
                        if (ts2fig::ladeAb.load() && ts2fig::screen.load() != kVollDesc && (a < 0x000F3C00u || a >= 0x000F4000u)) { SET_GPR_U32(c, 7, GPR_U32(c, 7) & 0xFFFFFF00u); SET_GPR_U32(c, 8, GPR_U32(c, 8) & 0xFFFFFF00u); }
                        c->pc = 0x00205108u; s_kern2(r, c, rt);
                    });
                }
                runtime.registerFunction(0x00252998u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t m = GPR_U32(c, 4) & PS2_RAM_MASK;
                    if (m && m < PS2_RAM_SIZE - 0x400u) { uint32_t o; std::memcpy(&o, r + m + 4, 4); o &= PS2_RAM_MASK; if (o && o < PS2_RAM_SIZE - 0x900u) ts2botmatch::dxVersuch(r, c, rt, o, m, "draw"); }   // menus whose input runs through a direct call
                    if (ts2fig::ladeAb.load() && m && m < PS2_RAM_SIZE - 0x400u)
                    {
                        // loading screen of the online lobby: the setup menus fade out (alpha +0xB8 = 0, they still run and set their
                        // highlight flags for the lobby plan), the banner says what is going on
                        const float null = 0.f; std::memcpy(r + ((m + 0xB8u) & PS2_RAM_MASK), &null, 4);
                        uint32_t scr; std::memcpy(&scr, r + ((m + 0x4u) & PS2_RAM_MASK), 4); scr &= PS2_RAM_MASK;
                        if (scr && scr < PS2_RAM_SIZE - 0x900u)
                        {
                            static const char kTitel[] = "Online Lobby"; std::memcpy(r + 0x000F3FC0u, kTitel, sizeof kTitel);
                            const uint32_t tp = 0x000F3FC0u; std::memcpy(r + ((scr + 0x828u) & PS2_RAM_MASK), &tp, 4);
                        }
                        // (no panel from here: drawing inside the menu pass broke the lobby plan's menu search, j1966)
                        (void)s_ladeFn; (void)s_ladeTick;
                    }
                    {   // research (TS2_MENU_SPION=1): which fields the game's own screens put on their rows (pictures, draw callbacks)
                        static const bool spion = std::getenv("TS2_MENU_SPION") != nullptr;
                        static std::set<uint64_t> gesehen;
                        if (spion && m && m < PS2_RAM_SIZE - 0x400u)
                        {
                            auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                            const uint32_t n = q(m + 0x390), erst = q(m + 0x38C) & PS2_RAM_MASK, scr = q(m + 0x4) & PS2_RAM_MASK;
                            const uint32_t tp = scr && scr < PS2_RAM_SIZE - 0x900u ? q(scr + 0x828) & PS2_RAM_MASK : 0u;
                            const uint64_t key = (static_cast<uint64_t>(tp) << 32) | (static_cast<uint64_t>(n) << 16) | (erst && erst < PS2_RAM_SIZE - 0x100u ? (q(erst + 0x38) & 0xFFFFu) : 0u);
                            if (gesehen.size() < 80 && gesehen.insert(key).second)
                            {
                                const char *titel = tp && tp < PS2_RAM_SIZE - 0x40u ? reinterpret_cast<const char *>(r + tp) : "?";
                                std::fprintf(stderr, "[spion] menu %06x title '%.24s' w %u items %u\n", m, titel, q(m + 0x10), n);
                                uint32_t it = erst;
                                for (uint32_t k = 0; k < n && k < 26 && it && it < PS2_RAM_SIZE - 0x100u; ++k, it = q(it + 0x4) & PS2_RAM_MASK)
                                {
                                    const uint32_t tx = q(it + 0x20) & PS2_RAM_MASK;
                                    std::fprintf(stderr, "[spion]   text %u: '%.40s'\n", k, tx && tx < PS2_RAM_SIZE - 0x40u ? reinterpret_cast<const char *>(r + tx) : "");
                                    if (k < 26)
                                    std::fprintf(stderr, "[spion]   item %u: 18 %x 1c %x 20 %x 28 %x 30 %x 34 %x 38 %x 50 %x 54 %x 58 %x 5c %x 60 %x 70 %x\n", k, q(it + 0x18), q(it + 0x1C), q(it + 0x20), q(it + 0x28), q(it + 0x30), q(it + 0x34), q(it + 0x38), q(it + 0x50), q(it + 0x54), q(it + 0x58), q(it + 0x5C), q(it + 0x60), q(it + 0x70));
                                }
                            }
                        }
                    }
                    const bool aktiv = g_ps2xInputTick.load(std::memory_order_relaxed) <= g_lobbyScreenTick.load() + 3u;
                    int p = -1; for (int i = 0; i < 2; ++i) if (aktiv && s_panelBereit[i] && s_panelZiel[i] == m) p = i;
                    if (p < 0 || !s_rahmenGrund || !s_schere) { s_menuZeichnenOrig(r, c, rt); return; }
                    const R5900Context save = *c;
                    SET_GPR_U32(c, 4, 0u); SET_GPR_U32(c, 5, 0u); SET_GPR_U32(c, 6, 0x200u); SET_GPR_U32(c, 7, 0x1C0u); SET_GPR_U32(c, 31, 0x00253F30u);
                    c->pc = 0x00343C48u; s_schere(r, c, rt);
                    *c = save; SET_GPR_U32(c, 4, kPanelMenu[p]); SET_GPR_U32(c, 31, 0x00253F30u); c->pc = 0x0024E5A0u; s_rahmenGrund(r, c, rt);
                    *c = save; s_menuZeichnenOrig(r, c, rt);
                    const R5900Context fertig = *c;
                    // ---- the party as player bars (Halo style in TS2 colours): one bar per slot in the party panel, team
                    // colour bar of the game's own player list, emblem square, name, character, status on the right ----
                    // ---- map panel: the level's own picture (level table 0x4A8B00, +8 = texture) large, its name on it ----
                    if (p == 0)
                    {
                        auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        const int px = static_cast<int32_t>(q(m + 0x3C)), py = static_cast<int32_t>(q(m + 0x40)), pw = static_cast<int32_t>(q(m + 0x44)), ph = static_cast<int32_t>(q(m + 0x48));
                        const int tex = (s_kartenIdx >= 0 && s_kartenIdx < 64) ? static_cast<int32_t>(q(ts2A(0x004A8B08u) + static_cast<uint32_t>(s_kartenIdx) * 0x30u)) : -1;
                        if (pw > 80 && ph > 60)
                        {
                            Zeichner z{r, c, rt, save};
                            z.schere(0, 0, 0x200, 0x1C0);
                            auto schreib = [&](uint32_t ta, const std::string &t, float x, float y, uint32_t farbe = 0x80808080u) {
                                std::memcpy(r + ta, t.c_str(), std::min<size_t>(t.size() + 1, 0x3F)); r[ta + 0x3F] = 0; z.text(ta, x, y, farbe); };
                            schreib(0x000F3440u, s_kartenStatus, static_cast<float>(px + 12), static_cast<float>(py + 8));
                            const int bx0 = px + 10, by0 = py + 30, bx1 = px + pw - 10, by1 = py + ph - 10;
                            if (tex >= 0 && tex < 0x800)
                            {
                                z.rechteck(bx0 - 1, by0 - 1, bx1 + 1, by0, 0x4060B400u); z.rechteck(bx0 - 1, by1, bx1 + 1, by1 + 1, 0x4060B400u);   // light edge: four thin lines,
                                z.rechteck(bx0 - 1, by0, bx0, by1, 0x4060B400u); z.rechteck(bx1, by0, bx1 + 1, by1, 0x4060B400u);                 // nothing bright under the picture
                                z.bild(static_cast<uint32_t>(tex), bx0, by0, bx1, by1);
                                z.rechteck(bx0, by1 - 20, bx1, by1, 0x0C0A1600u);
                                schreib(0x000F3400u, s_kartenName, static_cast<float>(bx0 + 6), static_cast<float>(by1 - 18));
                            {
                                    const std::string rg = ts2lobby::regeln();
                                    if (!rg.empty())
                                    {
                                        const uint32_t ta = 0x000F3700u; std::memcpy(r + ta, rg.c_str(), std::min<size_t>(rg.size() + 1, 0x7F)); r[ta + 0x7F] = 0;
                                        z.rechteck(bx0, by0, bx1, by0 + 14, 0x0C0A1600u); const uint32_t alt = z.schrift(1u); z.text(ta, static_cast<float>(bx0 + 6), static_cast<float>(by0 + 1), 0x70809880u); z.schrift(alt);
                                    }
                                }
                            }
                            else
                            {
                                // not in a lobby: what the online lobby offers
                                static const char *const kInfoFrei[] = {"Arcade for up to 8", "15 modes, 24 maps", "No port forwarding", "Create Game, or join", "a game from the list"};
                                static const char *const kInfoStory[] = {"Story Co-op", "2 to 4 players, one per PC", "Cutscenes included", "Host picks level and", "difficulty, then Start"};
                                static const char *const kInfoKoop[] = {"Story co-op for up to 4", "Each player on own PC", "No port forwarding", "Create Co-op Game,", "or join from the list"};
                                const char *const *kInfo = s_kartenName == "Story Co-op" ? kInfoStory : ts2lobby::art.load() == 2 ? kInfoKoop : kInfoFrei;
                                for (int i = 0; i < 5; ++i) schreib(0x000F3480u + static_cast<uint32_t>(i) * 0x40u, kInfo[i], static_cast<float>(px + 12), static_cast<float>(by0 + 2 + i * 20), 0x60687800u | 0x80u);
                            }
                        }
                    }
                    if (p == 1)
                    {
                        auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        const int px = static_cast<int32_t>(q(m + 0x3C)), py = static_cast<int32_t>(q(m + 0x40)), pw = static_cast<int32_t>(q(m + 0x44)), ph = static_cast<int32_t>(q(m + 0x48));
                        float alpha = 1.f; std::memcpy(&alpha, r + ((s_vollMenu + 0xB8) & (PS2_RAM_SIZE - 4u)), 4);
                        if (ts2lobby::browserModus() && pw > 80 && ph > 80)
                        {
                            // ---- server browser table (Black Ops style in TS2 colours): header line, column titles, one row per
                            // game; the row of the highlighted "Join" entry on the left is lit, games in progress are marked ----
                            Zeichner z{r, c, rt, save};
                            z.schere(0, 0, 0x200, 0x1C0);
                            const uint32_t a8 = static_cast<uint32_t>(std::clamp(alpha, 0.f, 1.f) * 128.f) & 0xFFu;
                            const std::vector<ts2lobby::BR> liste = ts2lobby::browser();
                            uint32_t gewaehlt = 0;
                            for (int i = 0; i < 16; ++i) { const uint32_t it = s_vollItem[i]; if (!it) continue; uint32_t fl; std::memcpy(&fl, r + ((it + 0x28) & (PS2_RAM_SIZE - 4u)), 4); if (fl & 0x10u) { gewaehlt = ts2lobby::browserSitzung(i); break; } }
                            uint32_t slot = 0x000F3000u;   // text slots 0x40 each (unused RAM, the same area the party bars use)
                            auto txt = [&](const std::string &t, int x, int y, uint32_t farbe, uint32_t font, bool rechtsBuendig = false) {
                                const uint32_t ta = slot; slot += 0x40u; if (slot >= 0x000F3A00u) slot = 0x000F3000u;
                                std::memcpy(r + ta, t.c_str(), std::min<size_t>(t.size() + 1, 0x3F)); r[ta + 0x3F] = 0;
                                const uint32_t alt = z.schrift(font); const int w = rechtsBuendig ? z.breite(ta) : 0;
                                z.text(ta, static_cast<float>(x - w), static_cast<float>(y), farbe | a8, 0x0A0A0A00u | a8); z.schrift(alt); };
                            const int x0 = px + 6, x1 = px + pw - 6, w = x1 - x0;
                            // columns: name 37 %, map 25 %, players 15 %, mode 12 %, ping right
                            const int cN = x0 + 4, cK = x0 + w * 37 / 100, cS = x0 + w * 62 / 100, cM = x0 + w * 77 / 100, cP = x1 - 4;
                            txt(ts2lobby::kopfRechts(), x0 + 4, py + 6, 0x80808000u, 1u);
                            const int kopfY = py + 24;
                            z.rechteck(x0, kopfY, x1, kopfY + 13, 0x1E2A5A00u); z.rechteck(x0, kopfY + 13, x1, kopfY + 14, 0x4060B400u);
                            txt("GAME", cN, kopfY + 1, 0x70809800u, 0u); txt("MAP", cK, kopfY + 1, 0x70809800u, 0u); txt("PLAYERS", cS, kopfY + 1, 0x70809800u, 0u);
                            txt("MODE", cM, kopfY + 1, 0x70809800u, 0u); txt("PING", cP, kopfY + 1, 0x70809800u, 0u, true);
                            const int zh = 15, y0 = kopfY + 17, maxZ = std::max(1, (py + ph - 8 - y0) / zh);
                            if (liste.empty()) txt("No games yet - create one!", cN, y0 + 4, 0x58647800u, 1u);
                            for (int i = 0; i < static_cast<int>(liste.size()) && i < maxZ; ++i)
                            {
                                const ts2lobby::BR &e = liste[static_cast<size_t>(i)];
                                const int y = y0 + i * zh; const bool an = gewaehlt && e.session == gewaehlt;
                                if (an) { z.rechteck(x0, y - 1, x1, y + zh - 2, 0x4060B400u); z.rechteck(x0 + 1, y, x1 - 1, y + zh - 3, 0x2A3C7800u); }
                                else if (i % 2) z.rechteck(x0, y - 1, x1, y + zh - 2, 0x0E101E00u);
                                const uint32_t f = e.imSpiel ? 0x70605000u : 0x80808000u;
                                txt(e.name, cN, y, f, 0u); txt(e.karte, cK, y, f, 0u); txt(e.spieler, cS, y, f, 0u); { const bool voll = e.status == "Full"; txt(voll ? "Full" : e.imSpiel ? "In Game" : e.modus, cM, y, voll ? 0x80801010u : e.imSpiel ? 0x80682000u : f, 0u); }
                                txt(e.ping, cP, y, e.ping == "--" ? 0x58647800u : (std::atoi(e.ping.c_str()) < 60 ? 0x40804000u : std::atoi(e.ping.c_str()) < 130 ? 0x80702000u : 0x80303000u), 0u, true);
                            }
                            *c = fertig;
                            return;
                        }
                        const std::vector<ts2lobby::SP> sp = ts2lobby::spieler();
                        if (pw > 80 && ph > 80 && !sp.empty())
                        {
                            Zeichner z{r, c, rt, save};
                            z.schere(0, 0, 0x200, 0x1C0);   // the menu's own draw leaves the clip on its last row
                            const int kopf = 26, n = 8, luecke = 2, rand = 8;
                            { const std::string kt = ts2lobby::kopfRechts(); const uint32_t ta = 0x000F3600u; std::memcpy(r + ta, kt.c_str(), std::min<size_t>(kt.size() + 1, 0x3F)); r[ta + 0x3F] = 0; z.text(ta, static_cast<float>(px + 12), static_cast<float>(py + 7)); }
                            const int bh = std::max(12, (ph - kopf - rand - (n - 1) * luecke) / n), bx = px + rand, bw = pw - 2 * rand;
                            const uint32_t a8 = static_cast<uint32_t>(std::clamp(alpha, 0.f, 1.f) * 128.f) & 0xFFu;
                            for (int i = 0; i < n && i < static_cast<int>(sp.size()); ++i)
                            {
                                const ts2lobby::SP &s = sp[static_cast<size_t>(i)];
                                const int by = py + kopf + i * (bh + luecke);
                                // bar: TS2 box colours; red / blue in team modes, an open slot stays dark; a light edge on top and left
                                const uint32_t grund = !s.da ? 0x0C0A1600u : s.team == 1 ? 0x5A161600u : s.team == 2 ? 0x16285E00u : 0x1E2A5A00u;
                                const uint32_t kante = !s.da ? 0x1A183000u : s.team == 1 ? 0xA0303000u : s.team == 2 ? 0x3050B000u : 0x4060B400u;
                                z.rechteck(bx, by, bx + bw, by + bh, kante);
                                z.rechteck(bx + 1, by + 1, bx + bw - 1, by + bh - 1, grund);
                                if (!s.da)
                                {
                                    static const bool fontTest = std::getenv("TS2_FONT_TEST") != nullptr;   // research: which font index is the small one
                                    if (fontTest) for (int k = 0; k < 2; ++k)
                                    {
                                        const uint32_t f = static_cast<uint32_t>((i - 2) * 2 + k); char t[40]; std::snprintf(t, sizeof t, "F%u Sgt Cortez 12", f);
                                        const uint32_t tz = 0x000F3A00u + f * 0x40u; std::memcpy(r + tz, t, std::strlen(t) + 1);
                                        const uint32_t alt = z.schrift(f); z.text(tz, static_cast<float>(bx + 4 + k * 128), static_cast<float>(by + 6)); z.schrift(alt);
                                    }
                                    if (!fontTest && s.offen)
                                    {   // open slot: says so, small and dim
                                        static const char kOffen[] = "Open slot"; const uint32_t tz = 0x000F3800u + static_cast<uint32_t>(i) * 0x40u; std::memcpy(r + tz, kOffen, sizeof kOffen);
                                        const uint32_t alt = z.schrift(1u); z.text(tz, static_cast<float>(bx + 8), static_cast<float>(by + (bh - 10) / 2), 0x38405800u | a8, 0x0A0A0A00u | a8); z.schrift(alt);
                                    }
                                    continue;
                                }
                                // portrait: the head picture of the character select. Its list is the table at 0x553158 (0x20 per
                                // entry: character id, head texture) in list order, the same order as the lobby's character pick.
                                int kt = -1;
                                if (s.figur >= 0 && s.figur < ts2fig::kN) { const uint32_t ea = 0x00009000u + static_cast<uint32_t>(s.figur) * 0x20u; if (q(ea) < 0x100u) kt = static_cast<int32_t>(q(ea + 4)); }
                                if (kt >= 0 && kt < 0x800) z.bild(static_cast<uint32_t>(kt), bx + 2, by + 1, bx + bh, by + bh - 1, 0x80808080u, 1u);
                                else z.rechteck(bx + 2, by + 2, bx + bh - 2, by + bh - 2, kante);   // no head picture: emblem square
                                const uint32_t ta = 0x000F3000u + static_cast<uint32_t>(i) * 0x80u;
                                std::memcpy(r + ta, s.name.c_str(), std::min<size_t>(s.name.size() + 1, 0x3F)); r[ta + 0x3F] = 0;
                                std::memcpy(r + ta + 0x40u, s.status.c_str(), std::min<size_t>(s.status.size() + 1, 0x3F)); r[ta + 0x7F] = 0;
                                const float ty = static_cast<float>(by) + 1.f;
                                z.text(ta, static_cast<float>(bx + bh + 6), ty, 0x80808000u | a8, 0x14141400u | a8);
                                if (!s.zweite.empty() && bh >= 28)
                                {
                                    // second line in the small font (the level card's caption font): character, level
                                    const uint32_t tz = 0x000F3800u + static_cast<uint32_t>(i) * 0x40u; std::memcpy(r + tz, s.zweite.c_str(), std::min<size_t>(s.zweite.size() + 1, 0x3F)); r[tz + 0x3F] = 0;
                                    const int statusB = z.breite(ta + 0x40u);
                                    const uint32_t alt = z.schrift(1u);
                                    // never into the status on the right: shorten until it fits
                                    { const int platz = bw - bh - 7 - 8 - statusB - 8; size_t len = std::strlen(reinterpret_cast<const char *>(r + tz));
                                      while (len > 4 && z.breite(tz) > platz) { char *t0 = reinterpret_cast<char *>(r + tz); char *cut = nullptr; for (char *q2 = t0; (q2 = std::strstr(q2, "   ")) != nullptr; q2 += 3) cut = q2; if (!cut) break; *cut = 0; len = std::strlen(t0); }   // whole parts go first (mode stays, map goes)
                                      while (len > 4 && z.breite(tz) > platz) { --len; r[tz + len] = 0; r[tz + len - 1] = '.'; r[tz + len - 2] = '.'; } }   // font 1: the game's small font (0 is smaller still, 2+ are the menu sizes)
                                    z.text(tz, static_cast<float>(bx + bh + 7), static_cast<float>(by + bh - 13), 0x58647800u | a8, 0x14141400u | a8);
                                    z.schrift(alt);
                                }
                                z.text(ta + 0x40u, static_cast<float>(bx + bw - 8 - z.breite(ta + 0x40u)), ty + 7.f, (s.status == "Host" ? 0x80682000u : s.bereit ? 0x40804000u : 0x70707000u) | a8, 0x14141400u | a8);
                            }
                        }
                    }
                    *c = fertig;
                });
                runtime.registerFunction(0x00252F48u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t m = GPR_U32(c, 4) & PS2_RAM_MASK;
                    const R5900Context save = *c;
                    s_menuGlanzOrig(r, c, rt);
                    const bool aktiv = g_ps2xInputTick.load(std::memory_order_relaxed) <= g_lobbyScreenTick.load() + 3u;
                    if (!aktiv || m != s_vollMenu || !s_rahmenLinie || !s_rahmenGlanz) return;
                    const R5900Context nach = *c;
                    for (int p = 0; p < 2; ++p)
                    {
                        if (!s_panelBereit[p]) continue;
                        auto ruf = [&](PS2Runtime::RecompiledFunction f, uint32_t adr, uint32_t a1) {
                            *c = save; SET_GPR_U32(c, 4, kPanelMenu[p]); SET_GPR_U32(c, 5, a1); SET_GPR_U32(c, 31, 0x00253FB8u); c->pc = adr; f(r, c, rt); };
                        ruf(s_rahmenLinie, 0x0024EF80u, 0u);
                        ruf(s_rahmenLinie, 0x0024EF80u, 1u);
                        if (p == 1) ruf(s_rahmenGlanz, 0x0024F9B8u, 0u);   // light rays only once on the right (both panels: too bright)
                    }
                    static const bool raster = std::getenv("TS2_TEX_RASTER") != nullptr;
                    if (raster)
                    {
                        // research: which texture ids are the character portraits; 10 x 6 grid, a new page every 9 s
                        static const uint32_t start = g_ps2xInputTick.load();
                        const uint32_t seite = static_cast<uint32_t>((g_ps2xInputTick.load() - start) / 360u) % 4u, basisId = 240u + seite * 30u;
                        Zeichner z{r, c, rt, save};
                        for (uint32_t k = 0; k < 30; ++k)
                        {
                            const int x = 16 + static_cast<int>(k % 6) * 80, y = 104 + static_cast<int>(k / 6) * 60;
                            z.bild(basisId + k, x, y, x + 76, y + 56);
                        }
                        char t[32]; std::snprintf(t, sizeof t, "TEX %u-%u", basisId, basisId + 29); std::memcpy(r + 0x000F2C00u, t, std::strlen(t) + 1);
                        z.text(0x000F2C00u, 20.f, 96.f);
                    }
                    *c = nach;
                });
                runtime.registerFunction(0x0024C718u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    if (s_lobbyBau) SET_GPR_U32(c, 5, s_lobbyModus == 5 ? 0xD8u : s_lobbyModus == 4 ? 0x120u : s_lobbyModus >= 2 ? 0x170u : 0xF0u);
                    s_menuNeuOrig(r, c, rt);
                });
                runtime.registerFunction(0x0024C8E0u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    static const bool probe = std::getenv("TS2_MENU_PROBE") != nullptr;
                    const uint32_t pm = GPR_U32(c, 4), pa1 = GPR_U32(c, 5), pa2 = GPR_U32(c, 6), pra = GPR_U32(c, 31);
                    s_neuItem(r, c, rt);
                    { const unsigned k = g_menuItemN.fetch_add(1); g_menuItemRing[k % 256u] = GPR_U32(c, 2) & PS2_RAM_MASK; }
                    if (probe) { s_probeItems[pm & PS2_RAM_MASK].push_back(GPR_U32(c, 2) & PS2_RAM_MASK); std::fprintf(stderr, "[menuprobe] new item menu %08x a1 %x a2 %x ra %08x -> %08x\n", pm, pa1, pa2, pra, GPR_U32(c, 2)); }
                    if (s_lobbyBau) s_lobbyItems.push_back(GPR_U32(c, 2) & PS2_RAM_MASK);
                });
                runtime.registerFunction(kLobbyBau, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t screen = GPR_U32(c, 4) & PS2_RAM_MASK;
                    s_lobbyItems.clear(); s_lobbyBau = true; s_lobbyModus = 1;
                    ::ps2xGsBridgeOption(28, 1);   // fetch the server list in the background (Quick Match / browser)
                    c->pc = 0x003E9C90u; s_arcadeBau(r, c, rt);
                    s_lobbyBau = false;
                    // ---- right panel: profile (name, level/rank, XP, kills) as a second, non-selectable menu ----
                    {
                        const R5900Context save = *c;
                        auto rufe = [&](PS2Runtime::RecompiledFunction f, uint32_t adr, uint32_t a0, uint32_t a1, uint32_t a2) -> uint32_t {
                            SET_GPR_U32(c, 4, a0); SET_GPR_U32(c, 5, a1); SET_GPR_U32(c, 6, a2); SET_GPR_U32(c, 31, 0x003E9E28u);
                            c->pc = adr; f(r, c, rt); return GPR_U32(c, 2); };
                        auto w32 = [&](uint32_t a, uint32_t v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        auto r32 = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        auto wf = [&](uint32_t a, float v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        auto rf2 = [&](uint32_t a) { float v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        uint32_t tp = kLobbyText + 0x400u;
                        auto text = [&](const std::string &t) { const uint32_t a = tp; std::memcpy(r + a, t.c_str(), t.size() + 1); tp += static_cast<uint32_t>((t.size() + 16) & ~15u); return a; };
                        // nickname from the settings (online_name), otherwise "Player"
                        const std::string name = opName();
                        static const char *kRang[] = {"Recruit", "Private", "Corporal", "Sergeant", "Lieutenant", "Captain", "Major", "Colonel", "Commander", "General", "Legend"};
                        const int lv = ::ps2xGsBridgeOption(24, 1), xp = ::ps2xGsBridgeOption(25, 0), kills = ::ps2xGsBridgeOption(26, 0), naechst = ::ps2xGsBridgeOption(27, 500);
                        const std::vector<std::string> zeilen = s_plus ? std::vector<std::string>{name, kRang[std::clamp(lv / 5, 0, 10)], "Level " + std::to_string(lv),
                                                      "XP " + std::to_string(xp), "Kills " + std::to_string(kills)} : std::vector<std::string>{name};   // rank/XP: Online+ only
                        (void)naechst;
                        const uint32_t m1 = s_lobbyMenu;
                        const uint32_t m2 = rufe(s_menuNeuOrig, 0x0024C718u, screen, 0xD0u, 0u) & PS2_RAM_MASK;
                        if (m2 && m2 < (PS2_RAM_SIZE - 0x1000u))
                        {
                            for (const auto &z : zeilen)
                            {
                                const uint32_t it = rufe(s_neuItem, 0x0024C8E0u, m2, 0x23u, 0x100u) & PS2_RAM_MASK;
                                if (!it || it >= (PS2_RAM_SIZE - 0x1000u)) continue;
                                w32(it + 0x20, text(z)); w32(it + 0x1C, 0x15u); w32(it + 0x24, 3u);
                                w32(it + 0x34, rufe(s_breite, 0x002533F8u, it, 0u, 0u)); w32(it + 0x38, 5u); w32(it + 0x30, 0u);
                                w32(it + 0x28, r32(it + 0x28) | 1u);   // not selectable
                            }
                            w32(m2 + 0x2C, 0x1Eu); w32(m2 + 0x30, 0x1Au); w32(m2 + 0x24, 0u);
                            w32(m2 + 0x28, r32(m2 + 0x14)); w32(m2 + 0x20, r32(m2 + 0x14));
                            wf(m2 + 0x18, static_cast<float>(static_cast<int32_t>(rufe(s_origLayout, 0x00253498u, m2, 0u, 0u))));
                            wf(m2 + 0x1C, static_cast<float>(static_cast<int32_t>(rufe(s_lay2, 0x002534B0u, m2, 0u, 0u))));
                            // side by side: lobby menu left, profile right (same top)
                            if (m1)
                            {
                                const float b1 = static_cast<float>(r32(m1 + 0x10)), b2 = static_cast<float>(r32(m2 + 0x10));
                                const float gesamt = b1 + 16.0f + b2, x0 = 320.0f - gesamt * 0.5f - 24.0f;   // a little left: the right edge of the picture clips
                                std::fprintf(stderr, "[Online+] lobby panels: menu1 x %.0f y %.0f, menu2 x %.0f y %.0f\n", rf2(m1 + 0x18), rf2(m1 + 0x1C), rf2(m2 + 0x18), rf2(m2 + 0x1C));
                                wf(m1 + 0x18, x0); wf(m2 + 0x18, x0 + b1 + 16.0f); wf(m2 + 0x1C, rf2(m1 + 0x1C));
                            }
                            w32(m2 + 0x188, 2u); w32(m2 + 0x184, r32(screen + 0x830) + 0xA);
                            rufe(s_f24db58, 0x0024DB58u, m2, 0u, 0u);
                            rufe(s_f2530e0, 0x002530E0u, m2, 0u, 0u);
                            rufe(s_f2507a8, 0x002507A8u, m2, 0u, 0u);
                        }
                        *c = save;
                    }
                    const char titel[] = "Multiplayer";
                    std::memcpy(r + kLobbyText, titel, sizeof titel);
                    uint32_t tp = kLobbyText; std::memcpy(r + ((screen + 0x828) & (PS2_RAM_SIZE - 4u)), &tp, 4);
                    std::fprintf(stderr, "[Online+] lobby screen built (%zu items)\n", s_lobbyItems.size());
                });
                // item handlers: 0 quick match / 1 create lobby -> the game's network menu for now; 5 back
                // (function pointers without captures: one small lambda per item)
                static void (*s_lobbyItem)(int, uint8_t *, R5900Context *, PS2Runtime *) = [](int i, uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    std::fprintf(stderr, "[Online+] lobby item %d\n", i);
                    if (i == 0)
                    {
                        // Quick Match: no server chosen yet -> the best answering one from the list (most players, lowest ping)
                        std::lock_guard<std::mutex> lk(g_opServerM);
                        char buf[512]; ::ps2xGsBridgeTextGet(2, buf, sizeof buf);
                        if (g_opServerWahl.empty() && !buf[0])
                        {
                            static char liste[8192]; ::ps2xGsBridgeTextGet(1, liste, sizeof liste);
                            const std::string l(liste); const size_t t = l.find('\t');
                            if (t != std::string::npos) { g_opServerWahl = l.substr(0, t); ::ps2xGsBridgeText(4, g_opServerWahl.c_str()); std::fprintf(stderr, "[Online+] quick match: server %s\n", g_opServerWahl.c_str()); }
                        }
                    }
                    // Bot Match: the game's own Arcade "Custom" setup (bots, map, rules) - offline against bots
                    if (i == 3) { static PS2Runtime::RecompiledFunction s_custom = rt->lookupFunction(0x003E9C40u); if (s_custom) { c->pc = 0x003E9C40u; s_custom(r, c, rt); return; } }
                    if (i == 4 && s_screen) { SET_GPR_U32(c, 4, kProfilDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }
                    if (i == 2 && s_screen) { SET_GPR_U32(c, 4, kBrowserDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }
                    static const bool s_nativSeite = [] { const char *e = std::getenv("TS2_LOBBY_NATIV"); return e && *e == '1'; }();
                    if (i == 1 && !s_nativSeite && s_screen) { ts2lobby::zeigen(); SET_GPR_U32(c, 4, kVollDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }   // the lobby screen
                    if (i == 1 && s_screen) { SET_GPR_U32(c, 4, kKoopDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }   // native co-op lobby page
                    // Quick Match (29 Nov): straight into a game on the gateway - the fullest open lobby, or a new one
                    if (i == 0 && s_screen) { ts2lobby::zeigen(); ts2lobby::schnell(); SET_GPR_U32(c, 4, kVollDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }
                    if (i == 0 && s_netzMenue) { c->pc = 0x003E9C70u; s_netzMenue(r, c, rt); return; }
                    if (i == 5 && s_zurueck) { c->pc = 0x003D5A10u; s_zurueck(r, c, rt); return; }
                    SET_GPR_U32(c, 2, 0u); c->pc = GPR_U32(c, 31);
                };
                runtime.registerFunction(kLobbyItemAdr[0], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_lobbyItem(0, r, c, rt); });
                runtime.registerFunction(kLobbyItemAdr[1], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_lobbyItem(1, r, c, rt); });
                runtime.registerFunction(kLobbyItemAdr[2], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_lobbyItem(2, r, c, rt); });
                runtime.registerFunction(kLobbyItemAdr[3], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_lobbyItem(3, r, c, rt); });
                runtime.registerFunction(kLobbyItemAdr[4], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_lobbyItem(4, r, c, rt); });
                runtime.registerFunction(kLobbyItemAdr[5], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_lobbyItem(5, r, c, rt); });
                // ---- in-game server browser screen ----
                {
                    uint8_t *r0 = runtime.memory().getRDRAM();
                    const uint32_t desc[6] = {kBrowserUpd, 0x003E9F08u, 0u, 0u, kBrowserBau, 0u};
                    std::memcpy(r0 + kBrowserDesc, desc, sizeof desc);
                }
                static PS2Runtime::RecompiledFunction s_updGen = runtime.lookupFunction(0x003E9F40u);
                runtime.registerFunction(kBrowserBau, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t screen = GPR_U32(c, 4) & PS2_RAM_MASK;
                    ::ps2xGsBridgeOption(28, 1);
                    s_lobbyItems.clear(); s_lobbyBau = true; s_lobbyModus = 2; s_seite = 2;
                    c->pc = 0x003E9C90u; s_arcadeBau(r, c, rt);
                    s_lobbyBau = false; s_lobbyModus = 1;
                    const char titel[] = "Gateways";
                    std::memcpy(r + kLobbyText + 0x10, titel, sizeof titel);
                    uint32_t tp = kLobbyText + 0x10; std::memcpy(r + ((screen + 0x828) & (PS2_RAM_SIZE - 4u)), &tp, 4);
                    std::fprintf(stderr, "[Online+] server browser built (%zu servers)\n", s_browserAdr.size());
                });
                {
                    uint8_t *r0 = runtime.memory().getRDRAM();
                    const uint32_t desc[6] = {kBrowserUpd, 0x003E9F08u, 0u, 0u, kProfilBau, 0u};
                    std::memcpy(r0 + kProfilDesc, desc, sizeof desc);
                }
                // ---- Profile & Ranks screen: name, rank, level, XP to the next level, kills, next rank ----
                runtime.registerFunction(kProfilBau, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t screen = GPR_U32(c, 4) & PS2_RAM_MASK;
                    static const char *kRang[] = {"Recruit", "Private", "Corporal", "Sergeant", "Lieutenant", "Captain", "Major", "Colonel", "Commander", "General", "Legend"};
                    const int lv = ::ps2xGsBridgeOption(24, 1), xp = ::ps2xGsBridgeOption(25, 0), kills = ::ps2xGsBridgeOption(26, 0), naechst = ::ps2xGsBridgeOption(27, 500);
                    const int rg = std::clamp(lv / 5, 0, 10);
                    s_profilZeilen = {opName(), "Rank: " + std::string(kRang[rg]), "Level " + std::to_string(lv),
                                      "XP " + std::to_string(xp) + " / " + std::to_string(naechst), "Kills " + std::to_string(kills),
                                      rg < 10 ? "Next rank: " + std::string(kRang[rg + 1]) + " (Lv " + std::to_string((rg + 1) * 5) + ")" : std::string("Top rank reached"),
                                      " ", "Back"};
                    s_lobbyItems.clear(); s_lobbyBau = true; s_lobbyModus = 3; s_seite = 3;
                    c->pc = 0x003E9C90u; s_arcadeBau(r, c, rt);
                    s_lobbyBau = false; s_lobbyModus = 1;
                    // info rows are not selectable: only "Back" (last row)
                    for (int i = 0; i < kBrowserN - 1; ++i) { const uint32_t it = s_browserItem[i]; if (it && it < (PS2_RAM_SIZE - 0x1000u)) { uint32_t f; std::memcpy(&f, r + it + 0x28, 4); f |= 1u; std::memcpy(r + it + 0x28, &f, 4); } }
                    const char titel[] = "Profile & Ranks";
                    std::memcpy(r + kBrowserText + 0x300u, titel, sizeof titel);
                    uint32_t tp = kBrowserText + 0x300u; std::memcpy(r + ((screen + 0x828) & (PS2_RAM_SIZE - 4u)), &tp, 4);
                    std::fprintf(stderr, "[Online+] profile screen built (level %d)\n", lv);
                });
                // ---- the full lobby screen (Online+ -> Co-op Lobby): the game's screen, the bridge draws the content ----
                {
                    uint8_t *r0 = runtime.memory().getRDRAM();
                    const uint32_t desc[6] = {kVollUpd, 0x003E9F08u, 0u, 0u, kVollBau, 0u};
                    std::memcpy(r0 + kVollDesc, desc, sizeof desc);
                }
                runtime.registerFunction(kVollBau, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    ts2fig::ladeAb.store(0);   // the lobby screen is built again: no loading screen (the lobby keeps running a few frames after the match setup started, so not in its update)
                    ts2fig::wahl.store(false);   // back in the lobby (also after Back on the Select Character screen); not in the lobby update: it runs one more frame after the switch (j1960)
                    if (ts2fig::artGesetzt) { ts2fig::cursorZurueck = true; std::memcpy(r + 0x01FB4EDCu, &ts2fig::artAlt[0], 4); std::memcpy(r + ((GPR_U32(c, 28) - 10944u) & PS2_RAM_MASK), &ts2fig::artAlt[3], 4); ts2fig::artGesetzt = false; r[(GPR_U32(c, 28) - 4616u) & PS2_RAM_MASK] = 0u; }
                    const uint32_t screen = GPR_U32(c, 4) & PS2_RAM_MASK;
                    s_lobbyItems.clear(); s_lobbyBau = true; s_lobbyModus = 5; s_seite = 5; s_vollStruktur = ts2lobby::struktur();
                    c->pc = 0x003E9C90u; s_arcadeBau(r, c, rt);
                    s_lobbyBau = false; s_lobbyModus = 1;
                    // ---- right column (Halo / MW2 style): map panel on top, the party below; both are menus of the game
                    // that get a glowing frame through the panel hooks; the left box keeps the options and the cursor ----
                    {
                        const R5900Context save = *c;
                        auto rufe = [&](PS2Runtime::RecompiledFunction f, uint32_t adr, uint32_t a0, uint32_t a1, uint32_t a2) -> uint32_t {
                            SET_GPR_U32(c, 4, a0); SET_GPR_U32(c, 5, a1); SET_GPR_U32(c, 6, a2); SET_GPR_U32(c, 31, 0x003E9E28u);
                            c->pc = adr; f(r, c, rt); return GPR_U32(c, 2); };
                        auto w32 = [&](uint32_t a, uint32_t v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        auto r32 = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        auto wf = [&](uint32_t a, float v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        auto ok = [](uint32_t a) { return a && a < (PS2_RAM_SIZE - 0x1000u); };
                        constexpr uint32_t kRand = 0x08u, kLinksRand = 0x0Cu, kBreiteL = 0xD8u, kBreiteR = 0x108u, kLuecke = 8u, kZeileL = 0x14u, kBildH = 0x70u;
                        // one text row (style, height) in a side menu, not selectable
                        auto zeile = [&](uint32_t menu, uint32_t ta, const std::string &t, uint32_t stil, uint32_t hoehe) -> uint32_t {
                            const uint32_t it = rufe(s_neuItem, 0x0024C8E0u, menu, hoehe, 0x100u) & PS2_RAM_MASK;
                            if (!ok(it)) return 0u;
                            std::memcpy(r + ta, t.c_str(), std::min<size_t>(t.size() + 1, 0x3F)); r[ta + 0x3F] = 0;
                            w32(it + 0x20, ta); w32(it + 0x1C, stil); w32(it + 0x24, 3u);
                            w32(it + 0x34, rufe(s_breite, 0x002533F8u, it, 0u, 0u)); w32(it + 0x38, 5u); w32(it + 0x30, 0u);
                            w32(it + 0x28, r32(it + 0x28) & ~1u);   // bright text and no lock on the map card; these menus never get the cursor
                            return it; };
                        auto fertig = [&](uint32_t menu, uint32_t rand) {
                            // the box is as tall as +0x20 and the rows start below the top padding: rows + both paddings
                            w32(menu + 0x2C, rand); w32(menu + 0x30, rand); w32(menu + 0x24, 0u);
                            w32(menu + 0x28, r32(menu + 0x14) + 2u * rand); w32(menu + 0x20, r32(menu + 0x14) + 2u * rand); };
                        const uint32_t m1 = s_vollMenu;
                        // map panel: status line + the map card (picture and name, the level select's own drawing)
                        const std::vector<ts2lobby::LZ> mz = ts2lobby::mitte();
                        const uint32_t m3 = rufe(s_menuNeuOrig, 0x0024C718u, screen, kBreiteL, 0u) & PS2_RAM_MASK;
                        s_vollMitte = ok(m3) ? m3 : 0u; std::fill(std::begin(s_vollMitteItem), std::end(s_vollMitteItem), 0u);
                        if (ok(m3) && mz.size() >= 2)
                        {
                            s_vollMitteItem[0] = zeile(m3, kVollTextM, " ", 0x14u, 0x18u);   // the status line is drawn bright by the panel hook
                            s_kartenStatus = mz[0].text;
                            s_vollMitteItem[1] = zeile(m3, kVollTextM + 0x40u, " ", 0x14u, kBildH);   // room for the map picture (drawn by the panel hook)
                            s_kartenIdx = mz[1].idx; s_kartenName = mz[1].text;
                            fertig(m3, kRand);
                        }
                        // the party: header + 8 rows
                        const std::vector<std::string> rz = ts2lobby::rechts();
                        const uint32_t m2 = rufe(s_menuNeuOrig, 0x0024C718u, screen, kBreiteR, 0u) & PS2_RAM_MASK;
                        s_vollRoster = ok(m2) ? m2 : 0u; std::fill(std::begin(s_vollRechts), std::end(s_vollRechts), 0u);
                        if (ok(m1) && ok(m2) && ok(m3))
                        {
                            // left column: options on top, map panel below; the party takes the whole right column (Halo: roster)
                            uint32_t n = 0; for (uint32_t it : s_vollItem) if (it) ++n;
                            { uint32_t y = 0; for (uint32_t it : s_vollItem) { if (!it) continue; w32(it + 0x68, y); w32(it + 0x70, kZeileL); y += kZeileL; } w32(m1 + 0x14, n * kZeileL); fertig(m1, kLinksRand); }
                            const uint32_t h1 = n * kZeileL + 2u * kLinksRand, h3 = r32(m3 + 0x14) + 2u * kRand, gesamt = h1 + kLuecke + h3;
                            // party: header + 8 slots filling the column height
                            const uint32_t kopfH = 0x18u, slotH = (gesamt - 2u * kRand - kopfH) / 8u;
                            for (size_t i = 0; i < rz.size() && i < 9; ++i)
                                s_vollRechts[i] = zeile(m2, kVollTextR + static_cast<uint32_t>(i) * 0x40u, rz[i], 0x14u, i == 0 ? kopfH : slotH);
                            fertig(m2, kRand);
                            const float x0 = 256.0f - static_cast<float>(kBreiteL + kLuecke + kBreiteR) * 0.5f;
                            const float y0 = std::max(102.0f, 252.0f - static_cast<float>(gesamt) * 0.5f);
                            wf(m1 + 0x18, x0); wf(m1 + 0x1C, y0);
                            wf(m3 + 0x18, x0); wf(m3 + 0x1C, y0 + static_cast<float>(h1 + kLuecke));
                            wf(m2 + 0x18, x0 + static_cast<float>(kBreiteL + kLuecke)); wf(m2 + 0x1C, y0);
                            std::fprintf(stderr, "[Online+] lobby layout: x0 %.0f y0 %.0f total h %u (options %u, map %u), slot %u\n", x0, y0, gesamt, h1, h3, slotH);
                        }
                        uint32_t puffer = 0x000F7000u;
                        for (uint32_t mm : {m3, m2})
                        {
                            if (!ok(mm)) continue;
                            w32(mm + 0x188, 2u); w32(mm + 0x184, r32(screen + 0x830) + 0xA);
                            w32(mm + 0xBC, puffer); puffer += 0x1000u;   // own outline buffer (the game's is shared by all menus)
                            rufe(s_f24db58, 0x0024DB58u, mm, 0u, 0u);
                            rufe(s_f2530e0, 0x002530E0u, mm, 0u, 0u);
                            rufe(s_f2507a8, 0x002507A8u, mm, 0u, 0u);
                        }
                        *c = save;
                    }
                    const char titel[] = "Online Lobby";
                    std::memcpy(r + kBrowserText + 0x380u, titel, sizeof titel);
                    uint32_t tp = kBrowserText + 0x380u; std::memcpy(r + ((screen + 0x828) & (PS2_RAM_SIZE - 4u)), &tp, 4);
                    g_lobbyScreenTick.store(g_ps2xInputTick.load(std::memory_order_relaxed) + 1u);
                    {   // research: character table 0x540478 (id -> data, +0x80 portrait texture), names for the id mapping
                        static bool einmal = false;
                        if (!einmal) { einmal = true;
                            for (uint32_t id = 0; id < 66; ++id)
                            {
                                uint32_t d; std::memcpy(&d, r + 0x540478u + id * 4u, 4); d &= PS2_RAM_MASK;
                                if (!d || d >= PS2_RAM_SIZE - 0x200u) continue;
                                uint32_t tex; std::memcpy(&tex, r + d + 0x80, 4);
                                std::string name;
                                uint32_t tab; std::memcpy(&tab, r + 0x0059D018u, 4); tab &= PS2_RAM_MASK;
                                for (uint32_t o = 0; o < 0x80 && tab && tab < PS2_RAM_SIZE - 0x4000u; o += 2)
                                {
                                    uint16_t v; std::memcpy(&v, r + d + o, 2);
                                    if (v == 0 || v >= 0x900) continue;
                                    uint32_t sp; std::memcpy(&sp, r + tab + v * 4u, 4); sp &= PS2_RAM_MASK;
                                    if (!sp || sp >= PS2_RAM_SIZE - 0x40u) continue;
                                    const char *q = reinterpret_cast<const char *>(r + sp);
                                    if (std::isupper(static_cast<unsigned char>(q[0])) && std::isalpha(static_cast<unsigned char>(q[1])) && std::isalpha(static_cast<unsigned char>(q[2])))
                                        name += " +" + std::to_string(o) + "=" + std::to_string(v) + ":" + std::string(q, strnlen(q, 20));
                                    if (name.size() > 150) break;
                                }
                                std::fprintf(stderr, "[Online+] char %u data %06x tex %d %s\n", id, d, static_cast<int>(tex), name.c_str());
                            }
                        }
                    }
                    std::fprintf(stderr, "[Online+] lobby screen built\n");
                });
                runtime.registerFunction(kVollUpd, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    if (ts2direkt::lauf && (ts2direkt::auftrag.load() != 0 || ts2direkt::laeuft.load()) && ts2direkt::lauf(r, c, rt)) return;   // direct online start
                    { const uint64_t jetzt = g_ps2xInputTick.load(std::memory_order_relaxed), alt = g_lobbyScreenTick.load(); if (alt == 0 || jetzt > alt + 5u) g_lobbyOffenAb.store(jetzt); }
                    g_lobbyScreenTick.store(g_ps2xInputTick.load(std::memory_order_relaxed) + 1u);
                    if (s_vollMenu && s_vollMenu < PS2_RAM_SIZE - 0x400u)
                    {
                        if (ts2fig::cursorZurueck) { ts2fig::cursorZurueck = false; const int32_t fz = ts2lobby::figurZeile(); if (fz >= 0) std::memcpy(r + ((s_vollMenu + 0x398u) & PS2_RAM_MASK), &fz, 4); }
                        int32_t z; std::memcpy(&z, r + ((s_vollMenu + 0x398u) & PS2_RAM_MASK), 4); ts2lobby::cursorZeile(z);
                    }
                    if (!ts2fig::da.load())
                    {
                        // character names for the lobby: list at 0x9000 {id, head, ...}, name text index = int16 at the character
                        // table 0x4BB368 + id * 0x44 (as the Select Character preview 0x3E2A00 does), text pointers at *(ts2G(12760u))
                        auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        const uint32_t texte = q(GPR_U32(c, 28) - 12760u) & PS2_RAM_MASK;
                        if (texte && texte < PS2_RAM_SIZE - 0x10000u)
                        {
                            int gut = 0;
                            std::lock_guard<std::mutex> l(ts2fig::m);
                            for (int i = 0; i < ts2fig::kN; ++i)
                            {
                                const uint32_t id = q(0x00009000u + static_cast<uint32_t>(i) * 0x20u); ts2fig::ids[i] = id < 0x100u ? static_cast<int>(id) : -1;
                                if (id >= 0x100u) continue;
                                int16_t si; std::memcpy(&si, r + ((ts2A(0x004BB368u) + id * 0x44u) & PS2_RAM_MASK), 2);
                                if (si < 0) continue;
                                const uint32_t sp = q(texte + static_cast<uint32_t>(si) * 4u) & PS2_RAM_MASK;
                                if (!sp || sp >= PS2_RAM_SIZE - 0x40u) continue;
                                std::string n(reinterpret_cast<const char *>(r + sp), strnlen(reinterpret_cast<const char *>(r + sp), 0x30));
                                if (!n.empty()) { ts2fig::namen[i] = n; ++gut; }
                            }
                            if (gut > 20) { ts2fig::da.store(true); std::fprintf(stderr, "[lobby] %d character names read (first: %s, last: %s)\n", gut, ts2fig::namen[0].c_str(), ts2fig::namen[ts2fig::kN - 1].c_str()); }
                        }
                    }
                    static int n = 0;
                    if (++n % 10 == 0 && s_breite)
                    {
                        // the rows change (players join, ready, votes): a different set of rows builds the screen again,
                        // otherwise only the texts are refreshed in place
                        if (const int st = ts2lobby::struktur(); st != s_vollStruktur && s_screen) { s_vollStruktur = st; std::fprintf(stderr, "[Online+] lobby screen rebuilt (%d)\n", st); SET_GPR_U32(c, 4, kVollDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }
                        const R5900Context save = *c;
                        auto setze = [&](uint32_t it, uint32_t ta, const std::string &t, bool breite) {
                            if (!it || it >= (PS2_RAM_SIZE - 0x1000u)) return;
                            if (std::strncmp(reinterpret_cast<const char *>(r + ta), t.c_str(), 0x3F) == 0) return;
                            std::memcpy(r + ta, t.c_str(), std::min<size_t>(t.size() + 1, 0x3F)); r[ta + 0x3F] = 0;
                            if (breite) { SET_GPR_U32(c, 4, it); SET_GPR_U32(c, 31, kVollUpd); c->pc = 0x002533F8u; s_breite(r, c, rt); const uint32_t w = GPR_U32(c, 2); std::memcpy(r + ((it + 0x34) & (PS2_RAM_SIZE - 4u)), &w, 4); *c = save; }
                        };
                        const std::vector<ts2lobby::LZ> lz = ts2lobby::links();
                        for (size_t i = 0; i < lz.size() && i < 16; ++i)
                        {
                            setze(s_vollItem[i], kVollText + static_cast<uint32_t>(i) * 0x40u, lz[i].text, lz[i].typ != 2);
                            if (lz[i].typ != 2 && s_vollItem[i]) { const uint32_t st = 0x14u; std::memcpy(r + ((s_vollItem[i] + 0x1C) & (PS2_RAM_SIZE - 4u)), &st, 4); }
                            if (lz[i].typ == 2 && s_vollItem[i]) { const uint32_t ix = static_cast<uint32_t>(lz[i].idx); std::memcpy(r + ((s_vollItem[i] + 0x18) & (PS2_RAM_SIZE - 4u)), &ix, 4); }
                        }
                        const std::vector<std::string> rz = ts2lobby::rechts();
                        for (size_t i = 0; i < rz.size() && i < 9; ++i) setze(s_vollRechts[i], kVollTextR + static_cast<uint32_t>(i) * 0x40u, rz[i], true);
                        const std::vector<ts2lobby::LZ> mz = ts2lobby::mitte();
                        if (mz.size() >= 2)
                        {
                            s_kartenStatus = mz[0].text;
                            s_kartenIdx = mz[1].idx; s_kartenName = mz[1].text;
                        }
                        {   // banner subtitle: whose lobby (Halo)
                            const std::string t = ts2lobby::titel().substr(0, 0x3E);
                            if (std::strncmp(reinterpret_cast<const char *>(r + kBrowserText + 0x380u), t.c_str(), 0x3F) != 0) { std::memcpy(r + kBrowserText + 0x380u, t.c_str(), t.size() + 1); }
                        }
                    }
                    c->pc = 0x003E9F40u; s_updGen(r, c, rt);
                    // stand-in menus for the panels (see the draw hooks): left box copied, side menu's rect, outline moved
                    s_panelZiel[0] = s_vollMitte; s_panelZiel[1] = s_vollRoster;
                    for (int p = 0; p < 2; ++p)
                    {
                        s_panelBereit[p] = false;
                        const uint32_t m = s_vollMenu, ro = s_panelZiel[p];
                        if (!m || !ro || m >= (PS2_RAM_SIZE - 0x400u) || ro >= (PS2_RAM_SIZE - 0x400u)) continue;
                        auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        auto si = [&](uint32_t a) { return static_cast<float>(static_cast<int32_t>(q(a))); };
                        const uint32_t n = q(m + 0xAC), pts = q(m + 0xBC) & PS2_RAM_MASK;
                        if (n < 2 || n > 0x50 || !pts || pts >= (PS2_RAM_SIZE - 0x2000u)) continue;
                        const uint32_t dm = kPanelMenu[p], dp = kPanelPunkte[p];
                        std::memcpy(r + dm, r + m, 0x400);
                        for (uint32_t off : {0x10u, 0x14u, 0x18u, 0x1Cu, 0x20u, 0x28u, 0x34u, 0x38u, 0x3Cu, 0x40u, 0x44u, 0x48u}) std::memcpy(r + dm + off, r + ro + off, 4);
                        const float wl = si(m + 0x44), hl = si(m + 0x48);
                        const float dUrX = si(ro + 0x34) - si(m + 0x34), dUrY = si(ro + 0x38) - si(m + 0x38);
                        const float dLinks = si(ro + 0x3C) - si(m + 0x3C), dRechts = (si(ro + 0x3C) + si(ro + 0x44)) - (si(m + 0x3C) + wl);
                        const float dOben = si(ro + 0x40) - si(m + 0x40), dUnten = (si(ro + 0x40) + si(ro + 0x48)) - (si(m + 0x40) + hl);
                        const float mitteX = si(m + 0x3C) + wl * 0.5f, mitteY = si(m + 0x40) + hl * 0.5f;
                        std::memcpy(r + dp, r + pts, n * 0x2Cu);
                        for (uint32_t k = 0; k < n; ++k)
                        {
                            const uint32_t pa = dp + k * 0x2Cu;
                            float x, y, sx, sy; std::memcpy(&x, r + pa, 4); std::memcpy(&y, r + pa + 4, 4); std::memcpy(&sx, r + pa + 8, 4); std::memcpy(&sy, r + pa + 12, 4);
                            const float ddx = sx > mitteX ? dRechts : dLinks, ddy = sy > mitteY ? dUnten : dOben;
                            x += ddx - dUrX; sx += ddx; y += ddy - dUrY; sy += ddy;
                            std::memcpy(r + pa, &x, 4); std::memcpy(r + pa + 4, &y, 4); std::memcpy(r + pa + 8, &sx, 4); std::memcpy(r + pa + 12, &sy, 4);
                        }
                        std::memcpy(r + dm + 0xBC, &dp, 4);
                        const uint32_t null = 0; std::memcpy(r + ro + 0xAC, &null, 4);   // the side menu's own (collapsed) frame and background stay off
                        s_panelBereit[p] = true;
                    }
                });
                // ---- native co-op lobby page (story co-op online): rows from ts2lobby, refreshed while it is open ----
                {
                    uint8_t *r0 = runtime.memory().getRDRAM();
                    const uint32_t desc[6] = {kBrowserUpd, 0x003E9F08u, 0u, 0u, kKoopBau, 0u};
                    std::memcpy(r0 + kKoopDesc, desc, sizeof desc);
                }
                runtime.registerFunction(kKoopBau, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const uint32_t screen = GPR_U32(c, 4) & PS2_RAM_MASK;
                    s_lobbyItems.clear(); s_lobbyBau = true; s_lobbyModus = 4; s_seite = 4;
                    c->pc = 0x003E9C90u; s_arcadeBau(r, c, rt);
                    s_lobbyBau = false; s_lobbyModus = 1;
                    // ---- right panel (preview, Halo/MW2 style): a second, non-selectable menu beside the roster ----
                    {
                        const R5900Context save = *c;
                        auto rufe = [&](PS2Runtime::RecompiledFunction f, uint32_t adr, uint32_t a0, uint32_t a1, uint32_t a2) -> uint32_t {
                            SET_GPR_U32(c, 4, a0); SET_GPR_U32(c, 5, a1); SET_GPR_U32(c, 6, a2); SET_GPR_U32(c, 31, 0x003E9E28u);
                            c->pc = adr; f(r, c, rt); return GPR_U32(c, 2); };
                        auto w32 = [&](uint32_t a, uint32_t v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        auto r32 = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; };
                        auto wf = [&](uint32_t a, float v) { std::memcpy(r + (a & (PS2_RAM_SIZE - 4u)), &v, 4); };
                        const std::vector<std::string> vz = ts2lobby::vorschau();
                        const uint32_t m1 = s_koopMenu;
                        const uint32_t m2 = rufe(s_menuNeuOrig, 0x0024C718u, screen, 0xC8u, 0u) & PS2_RAM_MASK;
                        if (m2 && m2 < (PS2_RAM_SIZE - 0x1000u))
                        {
                            for (size_t i = 0; i < vz.size() && i < 7; ++i)
                            {
                                const uint32_t it = rufe(s_neuItem, 0x0024C8E0u, m2, 0x23u, 0x100u) & PS2_RAM_MASK;
                                s_koopVorschau[i] = (it && it < (PS2_RAM_SIZE - 0x1000u)) ? it : 0u;
                                if (!s_koopVorschau[i]) continue;
                                const uint32_t ta = kKoopVorschauText + static_cast<uint32_t>(i) * 0x40u;
                                std::memcpy(r + ta, vz[i].c_str(), std::min<size_t>(vz[i].size() + 1, 0x3F)); r[ta + 0x3F] = 0;
                                w32(it + 0x20, ta); w32(it + 0x1C, i == 0 ? 0x14u : 0x12u); w32(it + 0x24, 3u);   // headline medium, details small (fits the panel)
                                w32(it + 0x34, rufe(s_breite, 0x002533F8u, it, 0u, 0u)); w32(it + 0x38, 5u); w32(it + 0x30, 0u);
                                w32(it + 0x28, r32(it + 0x28) | 1u);   // not selectable
                            }
                            w32(m2 + 0x2C, 0x1Eu); w32(m2 + 0x30, 0x1Au); w32(m2 + 0x24, 0u);
                            w32(m2 + 0x28, r32(m2 + 0x14)); w32(m2 + 0x20, r32(m2 + 0x14));
                            wf(m2 + 0x18, static_cast<float>(static_cast<int32_t>(rufe(s_origLayout, 0x00253498u, m2, 0u, 0u))));
                            wf(m2 + 0x1C, static_cast<float>(static_cast<int32_t>(rufe(s_lay2, 0x002534B0u, m2, 0u, 0u))));
                            if (m1)
                            {
                                // roster left, preview right, both on the same top line, centred together in the 640 wide frontend
                                const float b1 = static_cast<float>(r32(m1 + 0x10)), b2 = static_cast<float>(r32(m2 + 0x10));
                                float y1 = 0.f; std::memcpy(&y1, r + ((m1 + 0x1C) & (PS2_RAM_SIZE - 4u)), 4);
                                const float x0 = 256.0f - (b1 + 12.0f + b2) * 0.5f;   // the frontend is 512 wide (PS2 frame buffer), not 640
                                wf(m1 + 0x18, x0); wf(m2 + 0x18, x0 + b1 + 12.0f); wf(m2 + 0x1C, y1);
                                std::fprintf(stderr, "[Online+] co-op lobby panels: roster w %.0f, preview w %.0f, x0 %.0f\n", b1, b2, x0);
                            }
                            w32(m2 + 0x188, 2u); w32(m2 + 0x184, r32(screen + 0x830) + 0xA);
                            rufe(s_f24db58, 0x0024DB58u, m2, 0u, 0u);
                            rufe(s_f2530e0, 0x002530E0u, m2, 0u, 0u);
                            rufe(s_f2507a8, 0x002507A8u, m2, 0u, 0u);
                        }
                        *c = save;
                    }
                    const char titel[] = "Online Co-op Lobby";
                    std::memcpy(r + kBrowserText + 0x340u, titel, sizeof titel);
                    uint32_t tp = kBrowserText + 0x340u; std::memcpy(r + ((screen + 0x828) & (PS2_RAM_SIZE - 4u)), &tp, 4);
                    std::fprintf(stderr, "[Online+] co-op lobby page built\n");
                });
                // update: the game's generic menu update, plus refreshing the rows twice a second while the list changes
                runtime.registerFunction(kBrowserUpd, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    const R5900Context save = *c;
                    static int n = 0;
                    if ((s_seite == 2 || s_seite == 4) && ++n % (s_seite == 4 ? 10 : 30) == 0 && s_breite)
                    {
                        const std::vector<std::string> bz = s_seite == 4 ? ts2lobby::zeilen() : browserZeilen();
                        for (int i = 0; i < (s_seite == 4 ? kBrowserN : kBrowserServer); ++i)
                        {
                            const uint32_t it = s_browserItem[i]; if (!it || it >= (PS2_RAM_SIZE - 0x1000u)) continue;
                            const uint32_t ta = kBrowserText + static_cast<uint32_t>(i) * 0x40u; const std::string &t = bz[static_cast<size_t>(i)];
                            if (std::strncmp(reinterpret_cast<const char *>(r + ta), t.c_str(), 0x3F) == 0) continue;
                            std::memcpy(r + ta, t.c_str(), std::min<size_t>(t.size() + 1, 0x3F)); r[ta + 0x3F] = 0;
                            SET_GPR_U32(c, 4, it); SET_GPR_U32(c, 31, kBrowserUpd); c->pc = 0x002533F8u; s_breite(r, c, rt);
                            const uint32_t w = GPR_U32(c, 2); std::memcpy(r + ((it + 0x34) & (PS2_RAM_SIZE - 4u)), &w, 4);
                            *c = save;
                        }
                    }
                    if (s_seite == 4 && n % 10 == 5 && s_breite)
                    {
                        const std::vector<std::string> vz = ts2lobby::vorschau();
                        for (int i = 0; i < 7; ++i)
                        {
                            const uint32_t it = s_koopVorschau[i]; if (!it || it >= (PS2_RAM_SIZE - 0x1000u)) continue;
                            const uint32_t ta = kKoopVorschauText + static_cast<uint32_t>(i) * 0x40u; const std::string &t = vz[static_cast<size_t>(i)];
                            if (std::strncmp(reinterpret_cast<const char *>(r + ta), t.c_str(), 0x3F) == 0) continue;
                            std::memcpy(r + ta, t.c_str(), std::min<size_t>(t.size() + 1, 0x3F)); r[ta + 0x3F] = 0;
                            SET_GPR_U32(c, 4, it); SET_GPR_U32(c, 31, kBrowserUpd); c->pc = 0x002533F8u; s_breite(r, c, rt);
                            const uint32_t w = GPR_U32(c, 2); std::memcpy(r + ((it + 0x34) & (PS2_RAM_SIZE - 4u)), &w, 4);
                            *c = save;
                        }
                    }
                    c->pc = 0x003E9F40u; s_updGen(r, c, rt);
                });
                static void (*s_browserItemFn)(int, uint8_t *, R5900Context *, PS2Runtime *) = [](int i, uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    if (s_seite == 3) { if (i == kBrowserN - 1 && s_zurueck) { c->pc = 0x003D5A10u; s_zurueck(r, c, rt); return; } }
                    else if (s_seite == 4) { if (ts2lobby::aktion(i) && s_zurueck) { s_seite = 2; c->pc = 0x003D5A10u; s_zurueck(r, c, rt); return; } }
                    else if (s_seite == 5)
                    {
                        // lobby screen actions (action number = handler number); "Character" opens the game's own Select Character screen
                        if (ts2lobby::aktion5(i) == 1 && s_screen) { ts2fig::wahl.store(true); ts2fig::wahlAb.store(g_ps2xInputTick.load(std::memory_order_relaxed)); ts2fig::wahlStartId.store(ts2lobby::meineFigurId());
                            { auto q = [&](uint32_t a) { uint32_t v; std::memcpy(&v, r + (a & (PS2_RAM_SIZE - 4u)), 4); return v; }; const uint32_t gp = GPR_U32(c, 28); auto b8 = [&](uint32_t a) { return static_cast<unsigned>(r[a & PS2_RAM_MASK]); };
                              if (ts2fig::logAn) std::fprintf(stderr, "[figwahl] lobby opens Select Character: players %d, picker %d, state %u %u %u %u, 0x507:20176+12 %d, +20188 %d\n",
                                static_cast<int32_t>(q(ts2G(7092u))), static_cast<int32_t>(q(ts2G(10820u))), b8(ts2G(4616u)), b8(ts2G(4615u)), b8(ts2G(4614u)), b8(ts2G(4613u)),
                                static_cast<int32_t>(q(0x01FB0000u + 20176u + 12u)), static_cast<int32_t>(q(0x01FB0000u + 20188u))); }
                            // as the arcade flow leaves it before this screen (j1949): the local picker (player 0) is in state 1 = picking
                            // and the game type word 0x1FB4EDC as in the network arcade flow (13); with 0 the preview loads level 0's pack and aborts (j1950)
                            if (!ts2fig::artGesetzt) { std::memcpy(&ts2fig::artAlt[0], r + 0x01FB4EDCu, 4); std::memcpy(&ts2fig::artAlt[1], r + ts2A(0x004A9030u) + 0x48u, 4); std::memcpy(&ts2fig::artAlt[2], r + ts2A(0x004A9030u) + 0x4Cu, 4); std::memcpy(&ts2fig::artAlt[3], r + ((GPR_U32(c, 28) - 10944u) & PS2_RAM_MASK), 4); ts2fig::artGesetzt = true; }
                            { const uint32_t art = 13u; std::memcpy(r + 0x01FB4EDCu, &art, 4); }
                            // the level the screen loads its models from (gp-10944, see 0x2321xx: cdrom0:\\PAK\\ARCADE\\L_%d%s.PAK): in the
                            // game's own flow it is the frontend level 101 (j1956); from the lobby it was 0 (load of L_0 failed, j1950) and
                            // a map level made the preview wait forever (j1961)
                            { const uint32_t a = (GPR_U32(c, 28) - 10944u) & PS2_RAM_MASK; uint32_t lvAkt; std::memcpy(&lvAkt, r + a, 4);
                              const uint32_t lv = 101u; std::memcpy(r + a, &lv, 4);
                              if (ts2fig::logAn) std::fprintf(stderr, "[figwahl] gp-10944 %u -> 101 for the Select Character screen\n", lvAkt); }
                            { const uint32_t gp = GPR_U32(c, 28); r[(ts2G(4616u)) & PS2_RAM_MASK] = 1u; uint32_t pk; std::memcpy(&pk, r + ((ts2G(10820u)) & (PS2_RAM_SIZE - 4u)), 4); pk &= PS2_RAM_MASK; if (pk && pk < PS2_RAM_SIZE - 4u) { const uint32_t null = 0; std::memcpy(r + pk, &null, 4); } } SET_GPR_U32(c, 4, 0x00554368u); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }
                    }
                    else if (i < kBrowserServer && i < static_cast<int>(s_browserAdr.size()))
                    {
                        { std::lock_guard<std::mutex> lk(g_opServerM); g_opServerWahl = s_browserAdr[static_cast<size_t>(i)]; }
                        ::ps2xGsBridgeText(4, s_browserAdr[static_cast<size_t>(i)].c_str());
                        std::fprintf(stderr, "[Online+] server chosen: %s\n", s_browserAdr[static_cast<size_t>(i)].c_str());
                        if (s_netzMenue) { c->pc = 0x003E9C70u; s_netzMenue(r, c, rt); return; }
                    }
                    else if (i == kBrowserN - 2) ::ps2xGsBridgeOption(28, 1);   // Refresh
                    else if (i == kBrowserN - 1 && s_zurueck) { c->pc = 0x003D5A10u; s_zurueck(r, c, rt); return; }
                    SET_GPR_U32(c, 2, 0u); c->pc = GPR_U32(c, 31);
                };
                runtime.registerFunction(kBrowserItemAdr[0], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_browserItemFn(0, r, c, rt); });
                runtime.registerFunction(kBrowserItemAdr[1], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_browserItemFn(1, r, c, rt); });
                runtime.registerFunction(kBrowserItemAdr[2], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_browserItemFn(2, r, c, rt); });
                runtime.registerFunction(kBrowserItemAdr[3], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_browserItemFn(3, r, c, rt); });
                runtime.registerFunction(kBrowserItemAdr[4], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_browserItemFn(4, r, c, rt); });
                runtime.registerFunction(kBrowserItemAdr[5], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_browserItemFn(5, r, c, rt); });
                runtime.registerFunction(kBrowserItemAdr[6], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_browserItemFn(6, r, c, rt); });
                runtime.registerFunction(kBrowserItemAdr[7], [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { s_browserItemFn(7, r, c, rt); });
                runtime.registerFunction(kKoopHandler, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    // Co-op Story: straight into the co-op lobby page (no hub): create a co-op lobby or join an open one
                    std::fprintf(stderr, "[Online+] main menu: Co-op Story -> co-op lobby\n");
                    ts2lobby::art.store(2); ::ps2xGsBridgeOption(17, 1);
                    if (s_screen) { ts2lobby::zeigen(); SET_GPR_U32(c, 4, kVollDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }
                    SET_GPR_U32(c, 2, 0u); c->pc = GPR_U32(c, 31);
                });
                runtime.registerFunction(kHandler, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                    std::fprintf(stderr, "[Online+] main menu item selected -> lobby screen\n");
                    ts2lobby::art.store(1);
                    ::ps2xGsBridgeOption(17, 1);
                    if (s_screen) { SET_GPR_U32(c, 4, kLobbyDesc); c->pc = 0x003D5A98u; s_screen(r, c, rt); return; }
                    SET_GPR_U32(c, 2, 0u);
                    c->pc = GPR_U32(c, 31);
                });
                // Flush the Online+ message queue from the game thread: 0x367B60 (number of players) is asked many times per
                // frame while a match runs. After the original call the queued texts go to screen 0 through 0x32A9B0.
                static PS2Runtime::RecompiledFunction s_anzahl = runtime.lookupFunction(0x00367B60u);
                static PS2Runtime::RecompiledFunction s_melden = runtime.lookupFunction(0x0032A9B0u);
                if (s_anzahl && s_melden)
                    runtime.registerFunction(0x00367B60u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                        s_anzahl(r, c, rt);
                        static bool drin = false;
                        if (drin) return;
                        // TS2_MELDETEST="tick:type:text;..." (tests): push texts at VBlank ticks
                        static std::vector<std::tuple<uint64_t, int, std::string>> test = [] {
                            std::vector<std::tuple<uint64_t, int, std::string>> v; const char *e = std::getenv("TS2_MELDETEST"); if (!e) return v;
                            std::string all(e); size_t p = 0;
                            while (p < all.size()) { size_t q2 = all.find(';', p); std::string it = all.substr(p, q2 == std::string::npos ? std::string::npos : q2 - p);
                                unsigned long long tk = 0; int ty = 0; const size_t c1 = it.find(':'), c2 = it.find(':', c1 + 1);
                                if (c1 != std::string::npos && c2 != std::string::npos) { tk = std::strtoull(it.c_str(), nullptr, 10); ty = std::atoi(it.c_str() + c1 + 1); v.emplace_back(tk, ty, it.substr(c2 + 1)); }
                                if (q2 == std::string::npos) break; p = q2 + 1; }
                            return v; }();
                        if (!test.empty())
                        {
                            const uint64_t tk = rt->memory().gs().vsyncTick.load();
                            for (auto it = test.begin(); it != test.end();) { if (std::get<0>(*it) <= tk) { ts2melde::push(std::get<2>(*it), std::get<1>(*it)); it = test.erase(it); } else ++it; }
                        }
                        std::string t; int typ = 3;
                        if (!ts2melde::pop(t, typ)) return;
                        drin = true;
                        constexpr uint32_t kPuffer = 0x000F0100u;   // free RAM (like the menu text at 0xF0000)
                        if (t.size() > 100) t.resize(100);
                        std::memcpy(r + kPuffer, t.c_str(), t.size() + 1);
                        const R5900Context save = *c;
                        SET_GPR_U32(c, 4, 0u); SET_GPR_U32(c, 5, static_cast<uint32_t>(std::clamp(typ, 1, 6))); SET_GPR_U32(c, 6, kPuffer);
                        float null = 0.0f; std::memcpy(&c->f[12], &null, 4);
                        SET_GPR_U32(c, 31, 0x00367B60u); c->pc = 0x0032A9B0u;
                        s_melden(r, c, rt);
                        *c = save;
                        drin = false;
                        static const bool lg = std::getenv("TS2_IMPACT_LOG") != nullptr;
                        if (lg) std::fprintf(stderr, "[melde] type %d: %s\n", typ, t.c_str());
                    });
            }
        }
        // Diagnosis: how often do the GS handler (frame done, INTC 0) and the render timeout alarm fire?
        static PS2Runtime::RecompiledFunction s_origGs = runtime.lookupFunction(0x0020267Cu);
        static PS2Runtime::RecompiledFunction s_origAlarm = runtime.lookupFunction(0x00202150u);
        static std::atomic<uint64_t> s_gsHits{0}, s_alarmHits{0};
        if (s_origGs)
            runtime.registerFunction(0x0020267Cu, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) { ++s_gsHits; ++g_gsIrqHits; s_origGs(r, c, rt); });
        if (s_origAlarm)
            runtime.registerFunction(0x00202150u, [](uint8_t *r, R5900Context *c, PS2Runtime *rt) {
                const uint64_t n = ++s_alarmHits;
                if (n <= 5 || n % 100 == 0)
                    std::fprintf(stderr, "[TS2] render timeout alarm #%llu at vsync %llu (GS handler so far %llu)\n", (unsigned long long)n,
                                 (unsigned long long)rt->memory().gs().vsyncTick.load(), (unsigned long long)s_gsHits.load());
                s_origAlarm(r, c, rt); });
        // TS2_FPUTEST=1: call the game's translated libm functions with edge values (PS2 FPU: no Inf/NaN, x/0 = +-Fmax)
        if (std::getenv("TS2_FPUTEST"))
        {
            struct T { const char *name; uint32_t addr; } fns[] = {{"acosf", 0x00484870u}, {"sinf", 0x00483DA8u}, {"cosf", 0x00483CA8u}};
            const uint32_t ins[] = {0xC1233333u /*-10.2*/, 0x3F800001u /*1.0000001*/, 0x3F800000u, 0x7F7FFFFFu /*+Fmax*/, 0xFF7FFFFFu,
                                    0x7F800000u /*Inf pattern*/, 0x7FC00000u /*NaN pattern*/, 0x4B800000u /*2^24*/, 0x40490FDBu /*pi*/};
            for (const auto &fn : fns)
            {
                auto f = runtime.lookupFunction(fn.addr);
                if (!f) { std::fprintf(stderr, "[FPUTEST] %s missing\n", fn.name); continue; }
                for (uint32_t in : ins)
                {
                    R5900Context c{};
                    c.r[29] = _mm_set_epi64x(0, 0x01F80000);
                    std::memcpy(&c.f[12], &in, 4);
                    f(runtime.memory().getRDRAM(), &c, &runtime);
                    uint32_t out; std::memcpy(&out, &c.f[0], 4);
                    float fi, fo; std::memcpy(&fi, &in, 4); std::memcpy(&fo, &out, 4);
                    std::fprintf(stderr, "[FPUTEST] %s(0x%08X = %g) = 0x%08X = %g\n", fn.name, in, (double)fi, out, (double)fo);
                }
            }
        }
        std::fprintf(stderr, "[TS2 override] applied (SLUS-203.14)\n");
        { uint32_t h = 2166136261u; for (unsigned i = 0; i < sizeof(kTs2Formattabelle); ++i) h = (h ^ kTs2Formattabelle[i]) * 16777619u; g_ts2Formatsumme.store(h); }
    }
}

PS2_REGISTER_GAME_OVERRIDE("TimeSplitters 2 (NTSC-U)", "SLUS_203.14", 0x00200008u, 0u, applyTs2)

// =====================================================================================================================
// Online multiplayer (virtual LAN through a TS2 server, see src/server/ts2_server.cpp)
//
// TS2 has a LAN mode for the PS2 network adapter. The chain in the original:
//   Boot: DEV9.IRX (result 0 = adapter present) -> network menu -> load INET/NETCNF/EZNETCNF -> network configuration
//   from the memory card (ezNetCnf) -> INETCTL/SMAP/MSIFRPC/LIBNETB -> connection (ezNetCtl) -> the game's own socket
//   layer (0x479178 Open, 0x479378 SendTo, ...) on top of libnet (Sony INET through SIF RPC + ring buffers on the IOP).
// Replaced:
//   * module loading (0x44B000/0x44B020): DEV9 reports "adapter present", the network modules count as loaded
//   * ezNetCnf/ezNetCtl: one configuration "TS2 Online", connection "connected" right away
//   * the backend of the socket layer (0x479F90.., 16 entry points): a tunnel to the TS2 server instead of libnet.
//     Every player gets a virtual IP 10.13.x.y there; broadcasts (game search) go to everyone on the server.
// Socket types of the game layer: 0 TCP connect, 1 UDP, 2 TCP wait (the peer connects), 3 ICMP (ping).
// Backend error codes: 0 ok, 1 error, 2 parameter, 5 not initialised, 0xD connection closed.
//
// Enable: TS2_ONLINE_SERVER=host[:port] (default port 27713), TS2_ONLINE_NAME, TS2_ONLINE_PASSWORT
// or ~/.config/ts2-native/online.ini (server=, name=, passwort=). TS2_NETLOG=1: log every call.
// =====================================================================================================================
#include <condition_variable>
#include <deque>
#include <fstream>
#if defined(__linux__)
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#define TS2_NETZ_SOCKETS 1
namespace ts2netz
{
    // the public Online+ gateway (EU): default server and preset favourite (29 Nov: the user's VPS, approved for the package)
    inline int netzSchliessen(int s) { return ::close(s); }
    inline void nichtBlockierend(int s) { fcntl(s, F_SETFL, O_NONBLOCK); }
    inline int netzPoll(pollfd *p, int n, int ms) { return ::poll(p, nfds_t(n), ms); }
    constexpr int kSendeFlags = MSG_NOSIGNAL;
    inline bool netzStart() { return true; }
}
#elif defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>

// Laptops with two graphics chips: Nvidia and AMD drivers read these two symbols from the program file and then run the
// game on the fast card instead of the power-saving one (without them Windows picked the Intel chip - laptop test,
// GTX 1050: "Intel(R) HD Graphics 630"). They have to be exported from the .exe itself, a DLL does not count.
#ifdef _WIN32
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif
#define TS2_NETZ_SOCKETS 1
namespace ts2netz
{
    inline int netzSchliessen(int s) { return closesocket(SOCKET(s)); }
    inline void nichtBlockierend(int s) { u_long an = 1; ioctlsocket(SOCKET(s), FIONBIO, &an); }
    inline int netzPoll(pollfd *p, int n, int ms) { return WSAPoll(p, ULONG(n), ms); }
    constexpr int kSendeFlags = 0;
    inline bool netzStart() { static const bool ok = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }(); return ok; }
}
#else
#define TS2_NETZ_SOCKETS 0
#endif
void sub_0044ADD8_0x44add8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime); // Stub sceSifLoadModule (generated)
void ps2xGsBridgeOnlineBrowser();                   // gs_frontend.cpp: open the server browser in the game menu
void ps2xGsBridgeOnlineStatus(const char *text);    // gs_frontend.cpp: connection status in the server browser

namespace ts2netz
{
    constexpr uint16_t kProtokoll = 1;
    constexpr uint16_t kStandardPort = 27713;
    inline constexpr const char *kStandardGateway = "31.70.93.64:27713";   // official EU gateway, all platforms
    constexpr uint32_t kBroadcast = 0x0A0DFFFFu;
    enum : uint8_t
    {
        M_HELLO = 1, M_WELCOME = 2, M_REJECT = 3, M_DGRAM = 10, M_SCONNECT = 20, M_SINCOMING = 21, M_SACCEPT = 22,
        M_SRESULT = 23, M_SDATA = 24, M_SCLOSE = 25, M_PING = 30, M_KEEPALIVE = 40, M_INFO = 41, M_OPSTAT = 50, M_OPPROFIL = 51,
    };

    struct Konfig
    {
        bool aktiv = false;
        std::string host, name, passwort;
        uint16_t port = kStandardPort;
        bool log = false;
    };

    inline std::string trim(std::string s)
    {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        size_t i = 0;
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        return s.substr(i);
    }

    // Settings file of the game menu (ESC/F1 -> Online): <XDG_CONFIG_HOME|~/.config>/<PS2XGS_CFGNAME>/einstellungen.ini
    inline std::string iniPfad()
    {
        if (const char *c = std::getenv("PS2XGS_CFG"); c && *c) return c;
        const char *xdg = std::getenv("XDG_CONFIG_HOME");
        const char *home = std::getenv("HOME");
        const char *name = std::getenv("PS2XGS_CFGNAME");
        const std::string basis = xdg && *xdg ? std::string(xdg) : std::string(home ? home : ".") + "/.config";
        return basis + "/" + (name && *name ? name : "ts2-recomp") + "/einstellungen.ini";
    }

    // Online+ profile: a random id + secret key, created once and kept in onlineplus_profil.ini next to the settings
    // (the launcher's update backups include it). The server keeps level/XP per id, so the rank stays with the player
    // on every server and computer; nobody else can write to it without the key. No personal data is involved.
    std::string profilDatei() { std::string p = iniPfad(); const size_t e = p.find_last_of("/\\"); return (e == std::string::npos ? std::string(".") : p.substr(0, e)) + "/onlineplus_profil.ini"; }
    bool profil(std::string &id, std::string &schluessel)
    {
        std::ifstream in(profilDatei());
        for (std::string z; std::getline(in, z);)
        {
            if (z.rfind("id=", 0) == 0) id = trim(z.substr(3));
            else if (z.rfind("schluessel=", 0) == 0) schluessel = trim(z.substr(11));
        }
        auto ok = [](const std::string &h) { return h.size() == 32 && h.find_first_not_of("0123456789abcdef") == std::string::npos; };
        if (ok(id) && ok(schluessel)) return true;
        std::random_device rd;
        auto hex = [&] { std::string h; for (int i = 0; i < 4; ++i) { char b[9]; std::snprintf(b, sizeof b, "%08x", rd()); h += b; } return h; };
        id = hex(); schluessel = hex();
        std::ofstream out(profilDatei());
        out << "# Online+ profile (keep this file: it holds your rank on the Online+ servers)\nid=" << id << "\nschluessel=" << schluessel << "\n";
        return static_cast<bool>(out);
    }

    Konfig lesen()
    {
        Konfig c;
        std::string server, name, pw;
#if TS2_NETZ_SOCKETS
        // English packages keep the settings in settings.ini next to einstellungen.ini (29 Nov, first VPS match: the name typed
        // in the launcher was not used, everybody showed up as "Player1234"). Both files, settings.ini wins when it has a value.
        const std::string pfad0 = iniPfad();
        for (const std::string &datei : {pfad0, pfad0.substr(0, pfad0.find_last_of("/\\") + 1) + "settings.ini"})
        {
            std::ifstream in(datei);
            for (std::string z; std::getline(in, z);)
            {
                const auto p = z.find('=');
                if (z.empty() || z[0] == '#' || p == std::string::npos) continue;
                const std::string key = trim(z.substr(0, p)), val = trim(z.substr(p + 1));
                if (val.empty()) continue;
                if (key == "online_server") server = val;
                else if (key == "online_name") name = val;
                else if (key == "online_passwort") pw = val;
            }
        }
#endif
        { std::lock_guard<std::mutex> lk(g_opServerM); if (!g_opServerWahl.empty()) server = g_opServerWahl; }   // Online+ in-game browser
        if (const char *e = std::getenv("TS2_ONLINE_SERVER")) server = e;
        if (const char *e = std::getenv("TS2_ONLINE_NAME")) name = e;
        if (const char *e = std::getenv("TS2_ONLINE_PASSWORT")) pw = e;
        // never the system user name (it would be sent to a public server): a neutral default instead
        if (name.empty()) { std::random_device rd; name = "Player" + std::to_string(1000 + rd() % 9000); }
        server = trim(server);
        // No server chosen yet: the public Online+ gateway (EU), so Online+ works out of the box without the launcher.
        // Anybody can run an own gateway/server (server/ in the package) and pick it in the in-game browser.
        if (server.empty()) server = kStandardGateway;
        if (!server.empty())
        {
            std::string h = server; // host, host:port, [v6]:port
            if (h[0] == '[' && h.find(']') != std::string::npos)
            {
                const size_t e = h.find(']');
                if (e + 1 < h.size() && h[e + 1] == ':') c.port = uint16_t(std::atoi(h.c_str() + e + 2));
                h = h.substr(1, e - 1);
            }
            else if (std::count(h.begin(), h.end(), ':') == 1)
            {
                c.port = uint16_t(std::atoi(h.c_str() + h.find(':') + 1));
                h = h.substr(0, h.find(':'));
            }
            c.host = h;
            c.aktiv = TS2_NETZ_SOCKETS && !h.empty() && c.port != 0;
        }
        c.name = name;
        c.passwort = pw;
        c.log = std::getenv("TS2_NETLOG") != nullptr;
        return c;
    }

    Konfig &konfig()
    {
        static Konfig k = lesen();
        return k;
    }

    // Report the network adapter: always (online mode selectable), except with TS2_ONLINE=0 or without socket support
    inline bool adapterAn()
    {
        static const bool an = [] { const char *e = std::getenv("TS2_ONLINE"); return TS2_NETZ_SOCKETS && !(e && *e == '0'); }();
        return an;
    }

    inline std::string ipText(uint32_t ip)
    {
        char b[20];
        std::snprintf(b, sizeof b, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
        return b;
    }
    inline bool ipLesen(const std::string &s, uint32_t &ip)
    {
        unsigned a, b, c, d;
        char rest;
        if (std::sscanf(s.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &rest) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return false;
        ip = (a << 24) | (b << 16) | (c << 8) | d;
        return true;
    }
    inline void put16(std::string &s, uint16_t v) { s.push_back(char(v)); s.push_back(char(v >> 8)); }
    inline void put32(std::string &s, uint32_t v) { for (int i = 0; i < 4; ++i) s.push_back(char(v >> (8 * i))); }
    inline uint16_t get16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
    inline uint32_t get32(const uint8_t *p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

    struct Datagramm { uint32_t vip; uint16_t port; std::string daten; };
    struct PingAntwort { uint32_t vip; uint16_t id; };

    struct Sock
    {
        int typ = 1;
        uint16_t lport = 0;
        std::deque<Datagramm> rx;        // UDP
        uint32_t sid = 0, cid = 0;       // TCP stream
        int zustand = 0;                 // 0 waiting, 1 connecting, 2 open, 3 closed/refused
        std::string srx;                 // TCP receive buffer
        uint32_t peerVip = 0;
        uint16_t peerPort = 0;
        std::deque<PingAntwort> prx;     // ICMP
    };

#if TS2_NETZ_SOCKETS
    class Tunnel
    {
    public:
        std::mutex m;
        std::condition_variable cv;
        int zustand = 0; // 0 off, 1 connecting, 2 online, 3 error
        std::string fehler, servername, motd;
        std::atomic<int> onlineSpieler{-1};   // everybody on this server right now (UDP query T2IN every 5 s), -1 = not known yet
        uint32_t vip = 0, token = 0;
        int spieler = 0;
        std::map<int, Sock> socks;
        int naechsterHandle = 1;
        uint16_t naechsterPort = 50000;
        uint32_t naechsteCid = 1;

        // Start (idempotent); waits until online or error, at most ms
        bool online(int ms)
        {
            std::unique_lock<std::mutex> l(m);
            if (zustand == 0 || zustand == 3)
            {
                zustand = 1;
                fehler.clear();
                if (thread.joinable()) { l.unlock(); thread.join(); l.lock(); }
                thread = std::thread([this] { lauf(); });
            }
            cv.wait_for(l, std::chrono::milliseconds(ms), [this] { return zustand == 2 || zustand == 3; });
            return zustand == 2;
        }

        // Disconnect from the server (e.g. another server was chosen); game sockets are dropped
        void beenden()
        {
            {
                std::lock_guard<std::mutex> l(m);
                if (zustand != 1 && zustand != 2) return;
                trennen = true;
            }
            wecken();
            if (thread.joinable()) thread.join();
            std::lock_guard<std::mutex> l(m);
            zustand = 0;
            trennen = false;
            socks.clear();
            vip = 0;
            std::fprintf(stderr, "[ONLINE] disconnected from the server\n");
        }

        void senden(uint8_t typ, const std::string &nutz)
        {
            std::string f;
            put32(f, uint32_t(nutz.size() + 1));
            f.push_back(char(typ));
            f += nutz;
            std::lock_guard<std::mutex> l(ausM);
            if (aus.size() < (16u << 20)) aus += f;
            wecken();
        }

        // TS2_NET_DELAY_MS=<ms> (tests, showcase): every outgoing datagram leaves this PC that much later, a simulated
        // slow line (one way; ping rises by twice the value when both sides use it). Order stays as sent.
        void datagramm(uint16_t srcport, uint32_t dstvip, uint16_t dstport, const uint8_t *d, size_t n)
        {
            static const int verz = [] { const char *e = std::getenv("TS2_NET_DELAY_MS"); return e ? std::clamp(std::atoi(e), 0, 2000) : 0; }();
            if (verz <= 0 || dstvip == vip) { datagrammJetzt(srcport, dstvip, dstport, d, n); return; }
            struct Paket { std::chrono::steady_clock::time_point faellig; uint16_t sp; uint32_t dv; uint16_t dp; std::string daten; };
            static std::mutex qm; static std::condition_variable qc; static std::deque<Paket> q; static bool laeuft = false;
            {
                std::lock_guard<std::mutex> l(qm);
                q.push_back({std::chrono::steady_clock::now() + std::chrono::milliseconds(verz), srcport, dstvip, dstport, std::string(reinterpret_cast<const char *>(d), n)});
                if (!laeuft)
                {
                    laeuft = true;
                    std::thread([this] {
                        for (;;)
                        {
                            Paket pk;
                            { std::unique_lock<std::mutex> l(qm); qc.wait(l, [] { return !q.empty(); }); pk = q.front(); q.pop_front(); }
                            std::this_thread::sleep_until(pk.faellig);
                            datagrammJetzt(pk.sp, pk.dv, pk.dp, reinterpret_cast<const uint8_t *>(pk.daten.data()), pk.daten.size());
                        }
                    }).detach();
                    std::fprintf(stderr, "[netz] simulated line: every datagram %d ms late\n", verz);
                }
            }
            qc.notify_one();
        }
        void datagrammJetzt(uint16_t srcport, uint32_t dstvip, uint16_t dstport, const uint8_t *d, size_t n)
        {
            if (dstvip == vip) // to itself
            {
                std::lock_guard<std::mutex> l(m);
                zustellen(vip, srcport, dstport, d, n);
                return;
            }
            if (udpOk.load() && n <= 1400)
            {
                std::string p;
                put32(p, token); put32(p, vip); put16(p, srcport); put32(p, dstvip); put16(p, dstport);
                p.append(reinterpret_cast<const char *>(d), n);
                if (int(::sendto(udp, p.data(), int(p.size()), 0, reinterpret_cast<sockaddr *>(&srv), srvLen)) == int(p.size())) return;
            }
            std::string p;
            put16(p, srcport); put32(p, dstvip); put16(p, dstport);
            p.append(reinterpret_cast<const char *>(d), n);
            senden(M_DGRAM, p);
        }

        // m must be held
        void zustellen(uint32_t srcvip, uint16_t srcport, uint16_t dstport, const uint8_t *d, size_t n)
        {
            for (auto &kv : socks)
            {
                Sock &s = kv.second;
                if (s.typ == 1 && s.lport == dstport)
                {
                    if (s.rx.size() >= 512) s.rx.pop_front();
                    s.rx.push_back({srcvip, srcport, std::string(reinterpret_cast<const char *>(d), n)});
                    return;
                }
            }
        }

    private:
        std::thread thread;
        int tcp = -1, udp = -1, weck = -1; // weck: UDP socket on 127.0.0.1 that wakes the network thread (instead of a pipe, also on Windows)
        sockaddr_in weckAdr{};
        sockaddr_storage srv{};
        socklen_t srvLen = 0;
        std::mutex ausM;
        std::string aus, ein;
        std::atomic<bool> udpOk{false};
        bool trennen = false; // m

        void wecken() { if (weck >= 0) { const char c = 1; (void)::sendto(weck, &c, 1, 0, reinterpret_cast<const sockaddr *>(&weckAdr), sizeof weckAdr); } }

        void scheitern(const std::string &grund)
        {
            std::lock_guard<std::mutex> l(m);
            if (zustand != 3) { std::fprintf(stderr, "[ONLINE] connection: %s\n", grund.c_str()); ::ps2xGsBridgeOnlineStatus(("Not connected: " + grund).c_str()); }
            fehler = grund;
            zustand = 3;
            for (auto &kv : socks) if (kv.second.typ == 0 || kv.second.typ == 2) if (kv.second.zustand < 3 && kv.second.zustand > 0) kv.second.zustand = 3;
            cv.notify_all();
        }

        bool verbinden()
        {
            if (!netzStart()) { scheitern("Network (Winsock) not available"); return false; }
            const Konfig &k = konfig();
            addrinfo hint{}, *res = nullptr;
            hint.ai_family = AF_UNSPEC;
            hint.ai_socktype = SOCK_STREAM;
            const std::string port = std::to_string(k.port);
            if (getaddrinfo(k.host.c_str(), port.c_str(), &hint, &res) != 0 || !res) { scheitern("Server \"" + k.host + "\" not found"); return false; }
            for (addrinfo *a = res; a; a = a->ai_next)
            {
                const int fd = int(::socket(a->ai_family, SOCK_STREAM, 0));
                if (fd < 0) continue;
                nichtBlockierend(fd);
                ::connect(fd, a->ai_addr, a->ai_addrlen);
                pollfd p{decltype(pollfd::fd)(fd), POLLOUT, 0};
                int err = 0;
                socklen_t el = sizeof err;
                if (netzPoll(&p, 1, 4000) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&err), &el) == 0 && err == 0)
                {
                    tcp = fd;
                    std::memcpy(&srv, a->ai_addr, a->ai_addrlen);
                    srvLen = a->ai_addrlen;
                    break;
                }
                netzSchliessen(fd);
            }
            freeaddrinfo(res);
            if (tcp < 0) { scheitern("Server " + k.host + ":" + port + " does not answer"); return false; }
            int ja = 1;
            setsockopt(tcp, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&ja), sizeof ja);
            udp = int(::socket(srv.ss_family, SOCK_DGRAM, 0));
            if (udp >= 0) nichtBlockierend(udp);
            return true;
        }

        void nachricht(uint8_t typ, const uint8_t *p, size_t n)
        {
            std::unique_lock<std::mutex> l(m);
            switch (typ)
            {
            case M_WELCOME:
                if (n < 8) break;
                vip = get32(p);
                token = get32(p + 4);
                {
                    const std::string rest(reinterpret_cast<const char *>(p + 8), n - 8);
                    servername = rest.substr(0, rest.find('\0'));
                    motd = rest.find('\0') != std::string::npos ? rest.substr(rest.find('\0') + 1) : "";
                }
                zustand = 2;
                {
                    std::string id, sl;
                    if (profil(id, sl))
                    {
                        std::string pr;
                        auto bytes = [&](const std::string &h) { for (size_t i = 0; i + 1 < h.size(); i += 2) pr.push_back(char(std::stoi(h.substr(i, 2), nullptr, 16))); };
                        bytes(id); bytes(sl);
                        l.unlock(); senden(M_OPPROFIL, pr); l.lock();
                    }
                }
                std::fprintf(stderr, "[ONLINE] connected to \"%s\" as %s%s%s\n", servername.c_str(), ipText(vip).c_str(),
                             motd.empty() ? "" : " - ", motd.c_str());
                ::ps2xGsBridgeOnlineStatus(("Connected to \"" + servername + "\"" + (motd.empty() ? "" : " - " + motd)).c_str());
                cv.notify_all();
                break;
            case M_REJECT:
                l.unlock();
                scheitern("abgelehnt: " + std::string(reinterpret_cast<const char *>(p), n));
                break;
            case M_INFO:
                if (n >= 4) spieler = int(get32(p));
                break;
            case M_OPPROFIL:
                // server copy of the profile: xp (2x u32), kills, hits -> the game shows the higher of local and server values
                if (n >= 16)
                {
                    const uint64_t xp = uint64_t(get32(p)) | (uint64_t(get32(p + 4)) << 32);
                    const std::string t = std::to_string(xp) + "\t" + std::to_string(get32(p + 8)) + "\t" + std::to_string(get32(p + 12));
                    ::ps2xGsBridgeText(3, t.c_str());
                }
                break;
            case M_DGRAM:
                if (n >= 8) zustellen(get32(p), get16(p + 4), get16(p + 6), p + 8, n - 8);
                break;
            case M_SINCOMING:
            {
                if (n < 12) break;
                const uint32_t sid = get32(p), src = get32(p + 4);
                const uint16_t sport = get16(p + 8), dport = get16(p + 10);
                bool ok = false;
                for (auto &kv : socks)
                {
                    Sock &s = kv.second;
                    if (s.typ == 2 && s.lport == dport && s.zustand == 0)
                    {
                        s.sid = sid; s.zustand = 2; s.peerVip = src; s.peerPort = sport;
                        ok = true;
                        break;
                    }
                }
                l.unlock();
                std::string r;
                put32(r, sid);
                r.push_back(ok ? 1 : 0);
                senden(M_SACCEPT, r);
                if (konfig().log) std::fprintf(stderr, "[ONLINE] incoming from %s:%u to port %u -> %s\n", ipText(src).c_str(), sport, dport, ok ? "angenommen" : "abgelehnt");
                break;
            }
            case M_SRESULT:
            {
                if (n < 9) break;
                const uint32_t cid = get32(p), sid = get32(p + 4);
                for (auto &kv : socks)
                    if (kv.second.cid == cid && kv.second.zustand == 1)
                    {
                        kv.second.sid = sid;
                        kv.second.zustand = p[8] ? 2 : 3;
                    }
                cv.notify_all();
                break;
            }
            case M_SDATA:
            {
                if (n < 4) break;
                const uint32_t sid = get32(p);
                for (auto &kv : socks)
                    if (kv.second.sid == sid && kv.second.zustand == 2 && kv.second.srx.size() < (4u << 20))
                        kv.second.srx.append(reinterpret_cast<const char *>(p + 4), n - 4);
                break;
            }
            case M_SCLOSE:
            {
                if (n < 4) break;
                const uint32_t sid = get32(p);
                for (auto &kv : socks)
                    if (kv.second.sid == sid) kv.second.zustand = 3;
                break;
            }
            case M_PING:
            {
                if (n < 11) break;
                const uint32_t von = get32(p);
                const uint16_t id = get16(p + 4);
                if (!p[10]) // query -> answer right away
                {
                    l.unlock();
                    std::string r;
                    put32(r, von);
                    r.append(reinterpret_cast<const char *>(p + 4), 6);
                    r.push_back(1);
                    senden(M_PING, r);
                    break;
                }
                for (auto &kv : socks)
                    if (kv.second.typ == 3 && kv.second.prx.size() < 64) kv.second.prx.push_back({von, id});
                break;
            }
            default:
                break;
            }
        }

        void udpLesen()
        {
            uint8_t b[2048];
            for (;;)
            {
                const int n = int(::recv(udp, reinterpret_cast<char *>(b), sizeof b, 0));
                if (n < 0) return;
                if (n >= 14 && std::memcmp(b, "T2IN", 4) == 0) { onlineSpieler.store(int(get16(b + 10))); continue; }   // players online (gateway status)
                if (n == 4 && std::memcmp(b, "T2OK", 4) == 0)
                {
                    if (!udpOk.exchange(true)) std::fprintf(stderr, "[ONLINE] UDP channel active\n");
                    continue;
                }
                if (n < 8) continue;
                std::lock_guard<std::mutex> l(m);
                zustellen(get32(b), get16(b + 4), get16(b + 6), b + 8, size_t(n) - 8);
            }
        }

        void lauf()
        {
            if (!verbinden()) return;
            weck = int(::socket(AF_INET, SOCK_DGRAM, 0));
            if (weck >= 0)
            {
                weckAdr.sin_family = AF_INET;
                weckAdr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                socklen_t wl = sizeof weckAdr;
                if (::bind(weck, reinterpret_cast<sockaddr *>(&weckAdr), sizeof weckAdr) == 0 && getsockname(weck, reinterpret_cast<sockaddr *>(&weckAdr), &wl) == 0)
                    nichtBlockierend(weck);
                else { netzSchliessen(weck); weck = -1; }
            }
            {
                const Konfig &k = konfig();
                std::string h;
                put16(h, kProtokoll);
                h += k.name;
                h.push_back('\0');
                h += k.passwort;
                senden(M_HELLO, h);
            }
            auto letzteReg = std::chrono::steady_clock::now() - std::chrono::seconds(10);
            auto letzterKeep = std::chrono::steady_clock::now() - std::chrono::seconds(4);   // first status query right after connecting
            g_opTrefferOffen = 0; g_opKillsOffen = 0;   // only what happens while connected counts on the server
            struct OnlineMarke { OnlineMarke() { g_ts2OnlineSitzung.store(true); } ~OnlineMarke() { g_ts2OnlineSitzung.store(false); } } onlineMarke;
            for (;;)
            {
                const auto jetzt = std::chrono::steady_clock::now();
                if (udp >= 0 && vip && jetzt - letzteReg > std::chrono::milliseconds(udpOk ? 2000 : 500))
                {
                    letzteReg = jetzt;
                    std::string r;
                    put32(r, token); put32(r, vip); put16(r, 0); put32(r, 0); put16(r, 0);
                    (void)::sendto(udp, r.data(), 12, 0, reinterpret_cast<sockaddr *>(&srv), srvLen);
                }
                if (jetzt - letzterKeep > std::chrono::seconds(5))
                {
                    letzterKeep = jetzt; senden(M_KEEPALIVE, "");
                    if (udp >= 0) { std::string q("T2IN", 4); put32(q, 0x54533249u); (void)::sendto(udp, q.data(), int(q.size()), 0, reinterpret_cast<sockaddr *>(&srv), srvLen); }   // how many are online
                    // Online+: report hits/kills to the server (servers without Online+ ignore the message)
                    const uint32_t h = g_opTrefferOffen.exchange(0), k = g_opKillsOffen.exchange(0);
                    if (h || k) { std::string st; put32(st, h); put32(st, k); senden(M_OPSTAT, st); }
                }
                bool schreiben;
                { std::lock_guard<std::mutex> l(ausM); schreiben = !aus.empty(); }
                using fd_t = decltype(pollfd::fd);
                pollfd p[3] = {{fd_t(tcp), short(POLLIN | (schreiben ? POLLOUT : 0)), 0}, {fd_t(udp), POLLIN, 0}, {fd_t(weck), POLLIN, 0}};
                if (netzPoll(p, weck >= 0 ? 3 : 2, weck >= 0 ? 250 : 5) < 0) continue;
                { std::lock_guard<std::mutex> l(m); if (trennen) break; }
                if (weck >= 0 && (p[2].revents & POLLIN)) { char d[64]; while (::recv(weck, d, sizeof d, 0) > 0) {} }
                if (p[1].revents & POLLIN) udpLesen();
                if (p[0].revents & (POLLERR | POLLHUP)) { scheitern("Lost connection to the server"); break; }
                if (p[0].revents & POLLIN)
                {
                    char b[16384];
                    const int n = int(::recv(tcp, b, sizeof b, 0));
                    if (n <= 0) { scheitern(zustand == 2 ? "Lost connection to the server" : "Server closed the connection"); break; }
                    ein.append(b, size_t(n));
                    size_t pos = 0;
                    while (ein.size() - pos >= 5)
                    {
                        const uint32_t len = get32(reinterpret_cast<const uint8_t *>(ein.data() + pos));
                        if (len == 0 || len > (1u << 20)) { scheitern("invalid data from the server"); pos = ein.size(); break; }
                        if (ein.size() - pos < 4 + len) break;
                        const uint8_t *msg = reinterpret_cast<const uint8_t *>(ein.data() + pos + 4);
                        nachricht(msg[0], msg + 1, len - 1);
                        pos += 4 + len;
                    }
                    ein.erase(0, pos);
                    std::lock_guard<std::mutex> l(m);
                    if (zustand == 3) break;
                }
                {
                    std::lock_guard<std::mutex> l(ausM);
                    while (!aus.empty())
                    {
                        const int n = int(::send(tcp, aus.data(), int(aus.size()), kSendeFlags));
                        if (n <= 0) break;
                        aus.erase(0, size_t(n));
                    }
                }
            }
            netzSchliessen(tcp); tcp = -1;
            if (udp >= 0) { netzSchliessen(udp); udp = -1; }
            if (weck >= 0) { netzSchliessen(weck); weck = -1; }
            udpOk = false;
            std::lock_guard<std::mutex> l(ausM);
            aus.clear();
            ein.clear();
        }
    };

    Tunnel &tunnel()
    {
        static Tunnel *t = new Tunnel(); // never destroyed on purpose (the thread runs until the process ends)
        return *t;
    }
#endif

    // ---- Helpers for guest memory ----
    inline std::string gStr(uint8_t *rdram, uint32_t a, size_t max = 255)
    {
        std::string s;
        if (!a) return s;
        for (size_t i = 0; i < max; ++i) { const char c = char(rdram[(a + i) & kRamMask]); if (!c) break; s.push_back(c); }
        return s;
    }
    inline void gStrSchreiben(uint8_t *rdram, uint32_t a, const std::string &s)
    {
        if (!a) return;
        for (size_t i = 0; i < s.size(); ++i) rdram[(a + i) & kRamMask] = uint8_t(s[i]);
        rdram[(a + s.size()) & kRamMask] = 0;
    }
    inline void g8(uint8_t *rdram, uint32_t a, uint8_t v) { if (a) rdram[a & kRamMask] = v; }
    inline void g16(uint8_t *rdram, uint32_t a, uint16_t v) { if (a) std::memcpy(rdram + (a & kRamMask), &v, 2); }
    inline void g32(uint8_t *rdram, uint32_t a, uint32_t v) { if (a) std::memcpy(rdram + (a & kRamMask), &v, 4); }
    inline uint32_t r32(uint8_t *rdram, uint32_t a) { uint32_t v = 0; std::memcpy(&v, rdram + (a & kRamMask), 4); return v; }

    inline bool istNetzModul(const std::string &pfad)
    {
        static const char *namen[] = {"\\INET.IRX", "\\NETCNF.IRX", "\\EZNETCNF.IRX", "\\INETCTL.IRX", "\\SMAP.IRX",
                                      "\\MSIFRPC.IRX", "\\LIBNETB.IRX", "\\EZNETCTL.IRX"};
        std::string p = pfad;
        for (auto &c : p) c = char(std::toupper(static_cast<unsigned char>(c)));
        for (const char *n : namen)
            if (p.find(n) != std::string::npos) return true;
        return false;
    }

    // sceSifLoadModule(path, argsize, args) = 0x44B000, sceSifLoadStartModule(path, argsize, args, int *result) = 0x44B020
    void ladeModul(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, bool mitErgebnis)
    {
        const std::string pfad = gStr(rdram, arg(ctx, 4));
        const uint32_t ergebnis = mitErgebnis ? arg(ctx, 7) : 0u;
        std::string grossPfad = pfad;
        for (auto &c : grossPfad) c = char(std::toupper(static_cast<unsigned char>(c)));
        const bool dev9 = grossPfad.find("\\DEV9.IRX") != std::string::npos;
        if (adapterAn() && (dev9 || istNetzModul(pfad)))
        {
            static int naechsteId = 0x60;
            if (ergebnis) g32(rdram, ergebnis, 0); // module "stays resident"
            std::fprintf(stderr, "[ONLINE] Modul %s -> nachgebildet\n", pfad.c_str());
            ret(ctx, naechsteId++);
            leave(ctx);
            return;
        }
        SET_GPR_U32(ctx, 8, 0); // t0 = 0 as in the original
        if (!mitErgebnis) SET_GPR_U32(ctx, 7, 0);
        sub_0044ADD8_0x44add8(rdram, ctx, rt); // sets pc = ra, v0 = module ID
        // Start result: the runtime does not write it. DEV9 without online = no adapter (as before in practice).
        if (ergebnis) g32(rdram, ergebnis, dev9 ? 1u : 0u);
    }
    void ts2_LoadModule(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) { ladeModul(rdram, ctx, rt, false); }
    void ts2_LoadStartModule(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) { ladeModul(rdram, ctx, rt, true); }

    // ---- ezNetCnf / ezNetCtl (libezcnf.c / libezctl.c) ----
    void ts2_ezNetCnf_A(uint8_t *, R5900Context *ctx, PS2Runtime *) // 0x482150 Init, 0x482218 Exit, 0x482298 GetCount
    {
        const uint32_t pc = ctx->pc;
        const bool an = adapterAn();
        if (pc == 0x482298u) ret(ctx, an ? 1 : 0);
        else if (pc == 0x482218u) ret(ctx, 0);
        else ret(ctx, an ? 1 : 0);
        if (konfig().log) std::fprintf(stderr, "[ONLINE] ezNetCnf %06X\n", pc);
        leave(ctx);
    }
    void ts2_ezNetCnfGetCombinationList(uint8_t *rdram, R5900Context *ctx, PS2Runtime *) // (path, list)
    {
        const uint32_t list = arg(ctx, 5);
        if (!adapterAn() || !list) { ret(ctx, 0); leave(ctx); return; }
        for (uint32_t i = 0; i < 0x30 + 0x68; i += 4) g32(rdram, list + i, 0);
        g32(rdram, list + 0, 1); // count
        g32(rdram, list + 4, 1); // default (1-based)
        const uint32_t e = list + 0x30;
        g32(rdram, e + 0, 1);
        gStrSchreiben(rdram, e + 0x04, "TS2 Online");
        gStrSchreiben(rdram, e + 0x28, "TS2 Online");
        gStrSchreiben(rdram, e + 0x48, "Server");
        std::fprintf(stderr, "[ONLINE] Netzwerk-Konfiguration \"TS2 Online\" bereitgestellt\n");
        if (!std::getenv("TS2_ONLINE_SERVER")) ::ps2xGsBridgeOnlineBrowser(); // show the server browser (the game waits in the menu)
        ret(ctx, 1);
        leave(ctx);
    }
    void ts2_ret0(uint8_t *, R5900Context *ctx, PS2Runtime *) { ret(ctx, 0); leave(ctx); }
    void ts2_ezNetCtl_Init(uint8_t *, R5900Context *ctx, PS2Runtime *) // 0x4826B8 Init, 0x482780 Exit
    {
        ret(ctx, ctx->pc == 0x482780u ? 0 : (adapterAn() ? 1 : 0));
        leave(ctx);
    }
    void ts2_ezNetCtl_Status(uint8_t *rdram, R5900Context *ctx, PS2Runtime *) // 0x4829E8 GetStatus(st), 0x482A88
    {
        if (ctx->pc == 0x4829E8u)
        {
            const uint32_t st = arg(ctx, 4);
            g32(rdram, st + 0, 0);
            g32(rdram, st + 4, 0);
            g32(rdram, st + 8, adapterAn() ? 1u : 0u); // 1 = connected
        }
        ret(ctx, 0);
        leave(ctx);
    }

    // ---- Backend of the socket layer ----
    void backend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const uint32_t pc = ctx->pc;
        const uint32_t a0 = arg(ctx, 4), a1 = arg(ctx, 5), a2 = arg(ctx, 6), a3 = arg(ctx, 7);
        const uint32_t t0 = arg(ctx, 8), t1 = arg(ctx, 9);
        int r = 1;
#if TS2_NETZ_SOCKETS
        Tunnel &T = tunnel();
        const bool log = konfig().log;
        auto handle = [&](uint32_t h) -> Sock * { auto it = T.socks.find(int(h)); return it == T.socks.end() ? nullptr : &it->second; };
        switch (pc)
        {
        case 0x479FC0u: // Init
        {
            {
                const Konfig neu = lesen();
                bool anders, online;
                {
                    std::lock_guard<std::mutex> l(T.m);
                    anders = neu.host != konfig().host || neu.port != konfig().port || neu.name != konfig().name || neu.passwort != konfig().passwort;
                    online = T.zustand == 1 || T.zustand == 2;
                }
                if (anders && online) T.beenden(); // another server chosen: reconnect
                if (anders || !online) konfig() = neu;
            }
            if (!konfig().aktiv)
            {
                std::fprintf(stderr, "[ONLINE] no server set (game menu ESC/F1 -> Online)\n");
                ::ps2xGsBridgeOnlineStatus("No server selected - connect to one in the Online tab");
                r = 1;
                break;
            }
            std::fprintf(stderr, "[ONLINE] Server %s Port %u, Name \"%s\"\n", konfig().host.c_str(), konfig().port, konfig().name.c_str());
            if (std::getenv("TS2_NETHIST") && !g_ps2xStateHist.exchange(true)) // Diagnosis: count calls of the game's network layer
                std::thread([] {
                    std::map<uint32_t, uint64_t> vorher;
                    for (;;)
                    {
                        std::this_thread::sleep_for(std::chrono::seconds(5));
                        g_ps2xStateHist.store(true);
                        std::string z;
                        std::lock_guard<std::mutex> cl(g_ps2xCallHistMutex);
                        for (const auto &[pc, n] : g_ps2xCallHist)
                            if (pc >= 0x458000u && pc < 0x47C000u && n != vorher[pc])
                            {
                                char b[40]; std::snprintf(b, sizeof b, " %06X:%llu", pc, (unsigned long long)(n - vorher[pc]));
                                z += b; vorher[pc] = n;
                            }
                        std::fprintf(stderr, "[NETHIST]%s\n", z.c_str());
                    }
                }).detach();
            r = T.online(6000) ? 0 : 1;
            std::fprintf(stderr, "[ONLINE] Netzwerk-Start -> %s\n", r == 0 ? "ok" : T.fehler.c_str());
            break;
        }
        case 0x47A088u: // Term
        {
            std::lock_guard<std::mutex> l(T.m);
            // only the game's own sockets end here. The lobby (0x4C42) and the co-op netplay (0x4E50) keep theirs: the game ends
            // its network at the end of a match, and the lobby went deaf with it (j1998: the host lost the guest after the match)
            for (auto it = T.socks.begin(); it != T.socks.end();)
            {
                if (it->first == 0x4C42 || it->first == 0x4E50) { ++it; continue; }
                if (it->second.sid && it->second.zustand == 2) { std::string p; put32(p, it->second.sid); T.senden(M_SCLOSE, p); }
                it = T.socks.erase(it);
            }
            r = 0;
            break;
        }
        case 0x47A108u: // Open(int *out, const char *host, u16 port, cfg*)
        {
            const int typ = int(r32(rdram, a3));
            const std::string host = gStr(rdram, a1);
            const uint16_t port = uint16_t(a2);
            std::unique_lock<std::mutex> l(T.m);
            if (T.zustand != 2) { r = 1; break; }
            Sock s;
            s.typ = typ;
            s.lport = port;
            if (typ == 0)
            {
                uint32_t ziel = 0;
                if (!ipLesen(host, ziel)) { r = 1; break; }
                s.lport = T.naechsterPort++;
                if (T.naechsterPort < 50000) T.naechsterPort = 50000;
                s.cid = T.naechsteCid++;
                s.zustand = 1;
                s.peerVip = ziel;
                s.peerPort = port;
                const int h = T.naechsterHandle++;
                T.socks[h] = s;
                std::string p;
                put32(p, s.cid); put16(p, s.lport); put32(p, ziel); put16(p, port);
                l.unlock();
                T.senden(M_SCONNECT, p);
                l.lock();
                T.cv.wait_for(l, std::chrono::milliseconds(5000), [&] { auto it = T.socks.find(h); return it == T.socks.end() || it->second.zustand != 1; });
                auto it = T.socks.find(h);
                if (it != T.socks.end() && it->second.zustand == 2) { g32(rdram, a0, uint32_t(h)); r = 0; }
                else { if (it != T.socks.end()) T.socks.erase(it); r = 1; }
                if (log) std::fprintf(stderr, "[ONLINE] TCP verbinden %s:%u -> %s\n", host.c_str(), port, r ? "fehlgeschlagen" : "ok");
                break;
            }
            if (typ == 1 && port == 0) { s.lport = T.naechsterPort++; }
            if (typ < 1 || typ > 3) { r = 3; break; }
            const int h = T.naechsterHandle++;
            T.socks[h] = s;
            g32(rdram, a0, uint32_t(h));
            r = 0;
            if (log) std::fprintf(stderr, "[ONLINE] Open Typ %d Port %u -> Handle %d\n", typ, s.lport, h);
            break;
        }
        case 0x47A3C0u: // Close(h)
        {
            std::lock_guard<std::mutex> l(T.m);
            auto it = T.socks.find(int(a0));
            if (it == T.socks.end()) { r = 2; break; }
            if (it->second.sid && it->second.zustand == 2) { std::string p; put32(p, it->second.sid); T.senden(M_SCLOSE, p); }
            T.socks.erase(it);
            r = 0;
            break;
        }
        case 0x47A410u: // Send(h, buf, u16 len, u16 *sent)
        {
            std::unique_lock<std::mutex> l(T.m);
            Sock *s = handle(a0);
            if (!s || !a1 || !a3) { r = 2; break; }
            g16(rdram, a3, 0);
            if (s->zustand == 3) { r = 0xD; break; }
            if (s->zustand != 2) { r = 0; break; } // not connected yet: nothing sent
            const uint32_t sid = s->sid;
            l.unlock();
            std::string p;
            put32(p, sid);
            for (uint32_t i = 0; i < (a2 & 0xFFFF); ++i) p.push_back(char(rdram[(a1 + i) & kRamMask]));
            T.senden(M_SDATA, p);
            g16(rdram, a3, uint16_t(a2));
            r = 0;
            break;
        }
        case 0x47A4A8u: // SendTo(h, const char *host, u16 port, buf, u16 len, u16 *sent)
        {
            uint16_t lport = 0;
            {
                std::lock_guard<std::mutex> l(T.m);
                Sock *s = handle(a0);
                if (!s || !a1 || !a3 || !t1) { r = 2; break; }
                lport = s->lport;
            }
            g16(rdram, t1, 0);
            uint32_t ziel = 0;
            const std::string host = gStr(rdram, a1);
            if (!ipLesen(host, ziel)) { r = 1; break; }
            const uint16_t n = uint16_t(t0);
            std::vector<uint8_t> d(n);
            for (uint32_t i = 0; i < n; ++i) d[i] = rdram[(a3 + i) & kRamMask];
            T.datagramm(lport, ziel, uint16_t(a2), d.data(), d.size());
            g16(rdram, t1, n);
            r = 0;
            static int z = 0;
            if (log && z++ < 200) std::fprintf(stderr, "[ONLINE] SendTo %u -> %s:%u (%u Bytes)\n", lport, host.c_str(), uint16_t(a2), n);
            break;
        }
        case 0x47A598u: // PingSend(h, u8 *ok, const char *host, u16 id)
        {
            g8(rdram, a1, 0);
            uint32_t ziel = 0;
            if (!ipLesen(gStr(rdram, a2), ziel)) { r = 1; break; }
            {
                std::lock_guard<std::mutex> l(T.m);
                if (!handle(a0)) { r = 2; break; }
                if (ziel == T.vip) { handle(a0)->prx.push_back({ziel, uint16_t(a3)}); g8(rdram, a1, 1); r = 0; break; }
            }
            std::string p;
            put32(p, ziel); put16(p, uint16_t(a3)); put32(p, 0); p.push_back(0);
            T.senden(M_PING, p);
            g8(rdram, a1, 1);
            r = 0;
            break;
        }
        case 0x47A658u: // Recv(h, buf, u16 len, u16 *got)
        {
            std::lock_guard<std::mutex> l(T.m);
            Sock *s = handle(a0);
            if (!s || !a1 || !a3) { r = 2; break; }
            g16(rdram, a3, 0);
            const uint32_t n = std::min<uint32_t>(a2 & 0xFFFF, uint32_t(s->srx.size()));
            if (n == 0) { r = s->zustand == 3 ? 0xD : 0; break; }
            for (uint32_t i = 0; i < n; ++i) rdram[(a1 + i) & kRamMask] = uint8_t(s->srx[i]);
            s->srx.erase(0, n);
            g16(rdram, a3, uint16_t(n));
            r = 0;
            break;
        }
        case 0x47A708u: // RecvFrom(h, char *host, u16 *port, buf, u16 len, u16 *got)
        {
            std::lock_guard<std::mutex> l(T.m);
            Sock *s = handle(a0);
            if (!s || !a1 || !a2 || !a3 || !t1) { r = 2; break; }
            g16(rdram, t1, 0);
            r = 0;
            if (s->rx.empty()) break;
            Datagramm d = std::move(s->rx.front());
            s->rx.pop_front();
            const uint32_t n = std::min<uint32_t>(t0 & 0xFFFF, uint32_t(d.daten.size()));
            for (uint32_t i = 0; i < n; ++i) rdram[(a3 + i) & kRamMask] = uint8_t(d.daten[i]);
            g16(rdram, a2, d.port);
            gStrSchreiben(rdram, a1, ipText(d.vip));
            g16(rdram, t1, uint16_t(n));
            static int z = 0;
            if (log && z++ < 200) std::fprintf(stderr, "[ONLINE] RecvFrom %s:%u (%u Bytes)\n", ipText(d.vip).c_str(), d.port, n);
            break;
        }
        case 0x47A810u: // PingReceive(h, u8 *got, char *host, u16 *id)
        {
            std::lock_guard<std::mutex> l(T.m);
            Sock *s = handle(a0);
            if (!s || !a1 || !a2) { r = 2; break; }
            g8(rdram, a1, 0);
            r = 0;
            if (s->prx.empty()) break;
            const PingAntwort p = s->prx.front();
            s->prx.pop_front();
            g8(rdram, a1, 1);
            gStrSchreiben(rdram, a2, ipText(p.vip));
            g16(rdram, a3, p.id);
            break;
        }
        case 0x47A8E0u: // Available(h, u16 *out)
        {
            std::lock_guard<std::mutex> l(T.m);
            Sock *s = handle(a0);
            if (!s || !a1) { r = 2; break; }
            uint32_t n = s->typ == 1 ? (s->rx.empty() ? 0u : uint32_t(s->rx.front().daten.size())) : uint32_t(s->srx.size());
            g16(rdram, a1, uint16_t(std::min<uint32_t>(n, 0xFFFF)));
            r = (n == 0 && s->zustand == 3) ? 0xD : 0;
            break;
        }
        case 0x47A978u: // OwnIP(char *out)
            if (!a0) { r = 2; break; }
            gStrSchreiben(rdram, a0, ipText(T.vip));
            r = 0;
            break;
        case 0x47A9C0u: // Broadcast(char *out)
            if (!a0) { r = 2; break; }
            gStrSchreiben(rdram, a0, ipText(kBroadcast));
            r = 0;
            break;
        case 0x47AA08u: // Resolve(const char *name, char *out)
        {
            uint32_t ip = 0;
            if (!a0 || !a1) { r = 2; break; }
            if (!ipLesen(gStr(rdram, a0), ip)) { r = 1; break; }
            gStrSchreiben(rdram, a1, ipText(ip));
            r = 0;
            break;
        }
        case 0x479F90u: // Thunk -> 0x47AAB8
        case 0x47AAB8u: // Peer(h, char *out)
        {
            std::lock_guard<std::mutex> l(T.m);
            Sock *s = handle(a0);
            if (!s || !a1) { r = 2; break; }
            gStrSchreiben(rdram, a1, ipText(s->peerVip ? s->peerVip : T.vip));
            r = 0;
            break;
        }
        case 0x479FA8u: // Thunk -> 0x47AB68
        case 0x47AB68u: // Query
            r = 0;
            break;
        default:
            std::fprintf(stderr, "[ONLINE] unbekannter Backend-Einstieg 0x%06X\n", pc);
            r = 1;
            break;
        }
        if (log && pc != 0x47A708u && pc != 0x47A658u && pc != 0x47A810u && pc != 0x47A8E0u && pc != 0x47A4A8u && pc != 0x47AB68u && pc != 0x479FA8u)
            std::fprintf(stderr, "[ONLINE] Backend %06X (%08X %08X %08X %08X %08X %08X) -> %d\n", pc, a0, a1, a2, a3, t0, t1, r);
#else
        (void)rdram; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1;
        r = 5;
#endif
        ret(ctx, r);
        leave(ctx);
    }
}
// Issue #14 (MapMaker levels: walls invisible, collision fine). 0x30B940 blends an array of vertex colours towards a
// colour (MapMaker lighting). It is the only place in the game that uses the MMI instruction PMULTH, and the
// recompiler translated it wrongly (sum of all products instead of one product per lane): every lit vertex came out
// with alpha 0 and constant green/blue, so the tile geometry was drawn fully transparent. Native version, lane by lane
// like the hardware: a0 = source colours, a1 = destination, a2 = count, a3 = base colour, t0 = factor colour.
namespace ts2farbe
{
    void mischen(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        uint32_t src = GPR_U32(ctx, 4), dst = GPR_U32(ctx, 5), n = GPR_U32(ctx, 6);
        const uint32_t basis = GPR_U32(ctx, 7), faktor = GPR_U32(ctx, 8);
        do
        {
            uint32_t c; std::memcpy(&c, rdram + (src & PS2_RAM_MASK), 4); uint32_t aus = 0;
            for (int k = 0; k < 4; ++k)
            {
                const int16_t q = static_cast<int16_t>((c >> (8 * k)) & 0xFFu), b = static_cast<int16_t>((basis >> (8 * k)) & 0xFFu), f = static_cast<int16_t>((faktor >> (8 * k)) & 0xFFu);
                const int32_t prod = static_cast<int32_t>(static_cast<int16_t>(q - b)) * f;                 // pmulth, lane k
                const int16_t summe = static_cast<int16_t>(b + static_cast<int16_t>((static_cast<uint32_t>(prod) & 0xFFFFu) >> 8));   // psrlh 8, paddh
                aus |= (static_cast<uint32_t>(std::min(summe, q)) & 0xFFu) << (8 * k);                       // pminh, ppacb x2
            }
            std::memcpy(rdram + (dst & PS2_RAM_MASK), &aus, 4);
            src += 4; dst += 4; --n;
        } while (n != 0);
        SET_GPR_U32(ctx, 4, src); SET_GPR_U32(ctx, 5, dst); SET_GPR_U32(ctx, 6, 0);
        ctx->pc = GPR_U32(ctx, 31);
    }
}

// ---- Online co-op lobby (27 Nov) ----
// Runs on its own thread while the game is played normally (not in netplay). The lobby uses the online server's tunnel
// (virtual LAN, port kLobbyPort): a host announces his lobby to everyone on the server (broadcast), guests see it in the
// list, join, set "ready" and chat. When the host starts, both PCs restart the game in netplay mode with the same
// session number, a fresh co-op memory card and the host's gameplay settings, and find each other through the server
// again (ts2netplay, TS2_NETPLAY=vhost/vjoin). The overlay (bridge, Online+ hub page "ONLINE CO-OP") only draws: it gets
// the state as text (ps2xgs_text id 5) and hands over the player's commands (ps2xgs_text_get id 5).
//   state lines: "S\tstate\tsession\thost\tstatus"  state 0 offline, 1 connecting, 2 browsing, 3 in lobby, 4 starting
//                "L\tsession\thostname\tplayers\tping\tlevel"   lobbies on the server
//                "M\tname\tready\tping\thost\tlevel"           members of my lobby
//                "C\tname\ttext"                                 chat (last 10 lines)
//                "G\tcountdown"                                  host started: seconds until the restart
//   commands:    "connect", "create", "join <session>", "leave", "ready 0|1", "chat <text>", "start"
#if TS2_NETZ_SOCKETS && !defined(_WIN32)
extern char **environ;
#endif
namespace ts2lobby
{
#if TS2_NETZ_SOCKETS
    constexpr uint16_t kLobbyPort = 27812;
    constexpr uint8_t kVersion = 1;   // packet header; stays 1: the gateway lists lobbies for the launcher by it
    // Lobby build, 2 since 1.5.0 (3 Dec): the co-op start, the lobby kinds (Multiplayer / Co-op Story) and the call-off
    // message changed, mixed lobbies of 1.4.x and 1.5 would hang at the start. Hosts send it at the end of the announce,
    // guests at the end of the join (older builds send neither = 1). A 1.5 guest does not join another build and says why;
    // a 1.5 host turns an older guest away (that one reads "The lobby is full").
    constexpr uint8_t kBau = 2;
    // Region byte after kBau (3 Dec, user + Lukas test: PAL host, USA guest in story co-op -> desync from the first second).
    // 1 = USA, 2 = PAL, 0 = unknown (older builds: not checked).
    constexpr uint8_t kRegion = kTs2PalBuild ? 2 : 1;
    // region of this build (lobby packets); co-op across regions is open since 4 Dec (see regionEgal)
    // PALUS (4 Dec): Siberia runs identically across the regions (cycle estimate fix, j3008), other story levels still part
    // (j3033ff: enemy hits only on one region). User decision 4 Dec 08:08: story co-op keeps the region lock until every level
    // is clean; arcade stays open to both. TS2_REGION_EGAL=1 opens co-op across the regions (PALUS tests).
    inline bool regionEgal() { static const bool v = [] { const char *e = std::getenv("TS2_REGION_EGAL"); return e && *e == '1'; }(); return v; }
    inline const char *regionName(int r) { return r == 2 ? "PAL" : r == 1 ? "USA" : "?"; }
    static int64_t s_hostZuletzt = 0;                  // guest: last sign of life of the host (P_STATE)
    enum : uint8_t { P_ANNOUNCE = 1, P_JOIN = 2, P_STATE = 3, P_READY = 4, P_CHAT = 5, P_LEAVE = 6, P_START = 7, P_PING = 8, P_PONG = 9, P_FULL = 10, P_JETZT = 11, P_IMSPIEL = 12, P_VOTE = 13, P_KICK = 14, P_ABBRUCH = 15 };
    // Lobby modes: 0 = Story Co-op (lockstep netplay, 2 players), 1..15 = arcade online through the game's own network
    // game (up to 8 players here): the host's game sets the match up through the real menus, the guests join it.
    static const char *kAModi[] = {"Story Co-op", "One on One", "Deathmatch", "Team Deathmatch", "Capture the Bag", "BagTag", "Elimination", "Shrink", "Vampire", "Thief", "Flame Tag", "Virus", "Regeneration", "Leech", "Zones", "Gladiator"};
    constexpr int kAModiN = 16;
    // the network game's map list in its order (j1836) and each map's picture index in the level card table 0x4A8B00
    static const char *kKarten[] = {"Mexican Mission", "Ice Station", "Hospital", "Training Ground", "Aztec", "Scrapyard", "Nightclub", "Hangar",
                                    "Robot Factory", "Ufopia", "Chinese", "Chasm", "Streets", "Compound", "Site", "Circus", "Dam", "Wild West",
                                    "Notre Dame", "Chicago", "Atom Smasher", "NeoTokyo", "Planet X", "Spacestation"};
    static const int kKartenBild[] = {0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20, 21, 22, 23, 24, 25};
    constexpr int kKartenN = 24;
    // arcade character list of the network game's Select Character screen, in its order (j1828, all unlocked)
    static const char *kFiguren[] = {"Sgt Cortez", "Corp Hart", "Ilsa Nadir", "Gregor Lenko", "Jake Fenton", "Lady Jane", "Viola", "Mr Underwood", "Hank Nova",
        "Candi Skyler", "Ghost", "Chastity", "Elijah Jones", "Ramona Sosa", "Harry Tipper", "Kitten Celeste", "Captain Ash", "Jungle Queen", "Gretel Mk II",
        "R-109", "Monkey", "Hybrid Mutant", "Big Tony", "Jacque de la Morte", "Ozor Mox", "Sadako"};
    constexpr int kFigurenN = ts2fig::kN;
    static int s_figur = 0;   // my own pick (index in the character list at 0x9000)
    static std::atomic<int> s_cursorZeile{-1};   // cursor row of the lobby's left menu (set on the game thread)
    static std::string figurName(int i)
    {
        std::string n = ts2fig::name(i);
        if (n.empty()) n = (i >= 0 && i < 26) ? std::string(kFiguren[i]) : "Character " + std::to_string(i + 1);
        return n;
    }
    // map vote (Halo Reach style, arcade): before the match the lobby votes for one of three mode/map pairs for 15 s
    static bool s_vote = true; static int64_t s_voteEnde = 0; static int s_voteOpt[3][2] = {}; static int s_voteN[3] = {}; static int s_meineStimme = -1; static int s_voteArt = 0;   // 0 = map vote (before the start), 1 = mode vote (the lobby changes its game mode)
    static std::map<uint32_t, int> s_stimmen;
    static bool s_zuschauen = false;   // this PC asked to spectate (full game)
    struct Mitglied { uint32_t vip = 0; std::string name; bool bereit = false; int ping = -1; int level = 0; int64_t zuletzt = 0; int figur = 0; bool naechste = false; bool zuschauer = false; };   /* zuschauer: joined a full arcade lobby, watches the lobby and takes a free slot after a round (always naechste too) */   // naechste: joined during a running match, plays from the next round
    struct Lobby { uint32_t session = 0, vip = 0; std::string host; int spieler = 1, ping = -1, level = 0; int64_t zuletzt = 0; int modus = -1, karte = 0, max = 0, figur = -1, status = 0, bau = 1, region = 0; };   // status 1 = match running; bau = lobby build of the host (kBau)
    struct Zeile { std::string name, text; };

    static std::mutex s_m;
    static int s_zustand = 0;                       // 0 offline, 1 connecting, 2 browsing, 3 in lobby, 4 starting
    static bool s_istHost = false;
    static uint32_t s_session = 0, s_hostVip = 0;
    static std::vector<Mitglied> s_mitglieder;      // host: everyone incl. himself; guest: copy of the host's list
    static std::atomic<int> s_koopLevel{0}, s_koopStufe{1};
    static const char *const kKoopLevel[10] = {"Siberia", "Chicago", "Notre Dame", "Planet X", "NeoTokyo", "Wild West", "Atom Smasher", "Aztec Ruins", "Robot Factory", "Space Station"};   // story order (fe+16 index, kb/20: levels 35 20 34 40 38 32 31 48 41 39)
    static const char *const kKoopStufe[3] = {"Easy", "Normal", "Hard"};   // Co-op Story: level 0..9 (Siberia..), difficulty 0 easy 1 normal 2 hard (host's choice)
    static std::map<uint32_t, Lobby> s_lobbys;
    static std::atomic<int64_t> s_schnellAb{0};   // Quick Match asked for at this time (0 = no)
    static std::deque<Zeile> s_chat; static std::string s_titel = "Online Lobby";
    static std::string s_status;
    static int64_t s_startAb = 0;                   // ms: restart time after the host pressed start
    static std::string s_einst;                     // host's gameplay settings for the session (ini lines)
    static int s_sock = 0x4C42;
    static int s_modus = 0, s_karte = 0;                 // lobby mode (kAModi), arcade map (kKarten)
    // ---- match settings: the options of the game's own arcade Options screen (ids = the screen's row ids, choices in
    // its order; read out per game mode, run j1891). The host sets them in the lobby; at the start they are written
    // into that screen (hook on 0x3E4EC0), so the match runs with the game's real rules. ----
    struct OptDef { int id; const char *name; std::vector<const char *> wahl; };
    static const std::vector<OptDef> kOptDefs = {
        {7, "Score Limit", {"None", "3 points", "5 points", "10 points", "20 points", "50 points", "100 points"}},
        {6, "Time Limit", {"None", "2 mins", "5 mins", "10 mins", "15 mins", "30 mins", "1 hour"}},
        {8, "Scoring", {"Kills - Losses", "Kills", "Kills - Suicides"}},
        {10, "Lives", {"1", "2", "3", "4", "5", "10", "15", "20", "25", "30", "Off"}},
        {17, "Bloodlust", {"Low", "Medium", "High"}},
        {9, "One Shot Kill", {"No", "Yes"}},
        {3, "Teamplay", {"No", "Yes"}},
        {4, "Friendly Fire", {"No", "Yes"}},
        {2, "Carrier Can Shoot", {"No", "Yes"}},
        {5, "Radar", {"No", "Yes"}},
        {12, "Abilities", {"No", "Yes"}},
        {13, "Powerups", {"No", "Yes"}},
        {15, "Weapons", {"Recommended", "Assorted", "Plasma", "Conventional", "Explosives", "Firestarter", "Retro", "Neon", "Rockets", "MapMaker"}},
    };
    // per lobby mode (index in kAModi): the option ids its Options screen has, with the game's default choice
    static const std::map<int, std::vector<std::pair<int, int>>> kModusOpt = {
        {1, {{7, 3}, {6, 3}, {8, 2}, {9, 0}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {2, {{7, 3}, {6, 3}, {8, 2}, {9, 0}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {3, {{7, 3}, {6, 3}, {8, 2}, {9, 0}, {4, 1}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {4, {{7, 2}, {6, 3}, {9, 0}, {4, 1}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {5, {{6, 1}, {9, 0}, {2, 0}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {6, {{10, 4}, {6, 3}, {9, 0}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {7, {{7, 3}, {6, 3}, {8, 2}, {9, 0}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {8, {{7, 3}, {6, 3}, {17, 1}, {10, 4}, {9, 0}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {9, {{7, 3}, {6, 3}, {9, 0}, {3, 0}, {4, 1}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {10, {{6, 1}, {5, 1}, {13, 1}, {15, 0}}},
        {11, {{6, 1}, {5, 1}, {13, 1}, {15, 0}}},
        {12, {{7, 3}, {6, 3}, {8, 2}, {3, 0}, {4, 1}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {13, {{7, 3}, {6, 3}, {8, 2}, {3, 0}, {4, 1}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {14, {{6, 2}, {9, 0}, {4, 1}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
        {15, {{7, 3}, {6, 3}, {9, 0}, {5, 1}, {12, 1}, {13, 1}, {15, 0}}},
    };
    static int s_opt[32] = {};          // current choice per option id (valid for the ids of the lobby's mode)
    static std::set<uint32_t> s_gesperrt;   // host: players removed from this lobby (they cannot come straight back)
    static int s_optSeite = 0;          // left box: 0 = lobby actions, 1.. = match settings pages
    static const OptDef *optDef(int id) { for (const auto &d : kOptDefs) if (d.id == id) return &d; return nullptr; }
    static const std::vector<std::pair<int, int>> &modusOpt() { static const std::vector<std::pair<int, int>> leer; const auto it = kModusOpt.find(s_modus); return it == kModusOpt.end() ? leer : it->second; }
    static void optStandard()
    {
        for (int &v : s_opt) v = -1; for (const auto &kv : modusOpt()) s_opt[kv.first] = kv.second;
        // tests (TS2_LOBBY_TEST_OPT="6=1,7=1": option id = choice): other defaults, also for a lobby made by pad
        if (const char *oo = std::getenv("TS2_LOBBY_TEST_OPT")) for (const char *c = oo; c && *c;) { const int id = std::atoi(c); const char *g = std::strchr(c, '='); if (!g) break; if (id >= 0 && id < 32 && s_opt[id] >= 0) s_opt[id] = std::atoi(g + 1); c = std::strchr(g, ','); if (c) ++c; }
    }   // a new mode: its own list and defaults
    static std::string optText(int id) { const OptDef *d = optDef(id); if (!d || id < 0 || id >= 32 || s_opt[id] < 0 || s_opt[id] >= int(d->wahl.size())) return "-"; return d->wahl[size_t(s_opt[id])]; }
    static std::atomic<bool> s_sichtbar{false};          // the bridge's full-screen lobby is open
    static std::set<uint32_t> s_imSpiel;                 // host: guests that report they are in the network game
    // Over the internet single UDP packets get lost (29 Nov, first VPS match: the guest never saw P_JETZT and both waited on
    // "Setting up the match"). The host repeats P_START and P_JETZT every second until each guest answers.
    static bool s_jetztOffen = false; static int64_t s_letzteWiederholung = 0, s_arcadeAb = 0, s_raumAb = 0;
    static int maxSpieler()   // story co-op: up to 4 PCs, one player each; TS2_LOBBY_TEST_MAX: smaller arcade games for tests (full lobby, spectators)
    { static const int testMax = [] { const char *e = std::getenv("TS2_LOBBY_TEST_MAX"); return e ? std::atoi(e) : 0; }(); return s_modus == 0 ? 4 : (testMax >= 2 && testMax < 8 ? testMax : 8); }

    static bool meinZuschauer() { const uint32_t ich = ts2netz::tunnel().vip; for (const auto &m : s_mitglieder) if (m.vip == ich) return m.zuschauer; return false; }   // caller holds s_m
    static int64_t ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static std::string meinName()
    {
        std::string n = ts2netz::konfig().name; if (n.empty()) n = "Player";
        for (char &c : n) if (c == '\t' || c == '\n' || c < 32) c = ' ';
        return n.substr(0, 20);
    }
    static void putStr(std::string &p, const std::string &s) { p.push_back(char(std::min<size_t>(s.size(), 200))); p.append(s.substr(0, 200)); }
    // 4 Dec (co-op on level 3 booted the guest into level 0, j3022): the host's settings went through putStr, which cuts at 200
    // characters and turns every line break into a space, so the guest's restart never found "koop_level=" (and none of the
    // host's gameplay settings). The start packet carries them with a 2-byte length and keeps the line breaks.
    static void putLang(std::string &p, const std::string &s) { const size_t n = std::min<size_t>(s.size(), 1200); p.push_back(char(n & 0xFF)); p.push_back(char(n >> 8)); p.append(s.substr(0, n)); }
    static bool getLang(const std::string &d, size_t &o, std::string &s) { if (o + 2 > d.size()) return false; const size_t n = uint8_t(d[o]) | (size_t(uint8_t(d[o + 1])) << 8); o += 2; if (n > 1200 || o + n > d.size()) return false; s = d.substr(o, n); o += n; for (char &c : s) if (c != '\n' && c >= 0 && c < 32) c = ' '; return true; }
    static bool getStr(const std::string &d, size_t &o, std::string &s) { if (o >= d.size()) return false; const size_t n = uint8_t(d[o++]); if (o + n > d.size()) return false; s = d.substr(o, n); o += n; for (char &c : s) if (c == '\t' || c == '\n' || (c >= 0 && c < 32)) c = ' '; return true; }
    static void senden(uint32_t vip, uint8_t typ, const std::string &nutz)
    {
        std::string p = "T2LB"; p.push_back(char(kVersion)); p.push_back(char(typ)); ts2netz::put32(p, s_session); p += nutz;
        ts2netz::tunnel().datagramm(kLobbyPort, vip, kLobbyPort, reinterpret_cast<const uint8_t *>(p.data()), p.size());
    }
    static void chatDazu(const std::string &n, const std::string &t) { s_chat.push_back({n, t.substr(0, 120)}); while (s_chat.size() > 10) s_chat.pop_front(); }

    // the gameplay settings both PCs must share (everything else, graphics/sound/controls, stays each player's own)
    static std::string einstellungenLesen()
    {
        static const char *kSchluessel[] = {"alles_frei", "unlock_all", "leicht_plus", "extended_easy", "fruehere_stimmen", "earlier_voices", "mapmaker_gegner", "mapmaker_spawns", "auto_ziel", "auto_aim", "blickwinkel_max", "pitch_limit", "effekte", "effects"};
        std::string aus; std::ifstream f(ts2netz::iniPfad()); std::string z;
        while (std::getline(f, z))
        {
            const size_t e = z.find('='); if (e == std::string::npos) continue;
            const std::string k = ts2netz::trim(z.substr(0, e));
            for (const char *s : kSchluessel) if (k == s) { aus += z + "\n"; break; }
        }
        return aus;
    }

    // Restart the game in netplay mode (same program, same arguments, new environment)
    [[noreturn]] static void neustart(bool host, uint32_t session, const std::string &einst, int slot, int anzahl)
    {
        std::fprintf(stderr, "[lobby] restarting into online co-op (%s, session %u, player %d of %d)\n", host ? "host" : "guest", session, slot + 1, anzahl);
        // a running video recording (PS2XGS_CAPTURE) continues in a second file: the restarted game would overwrite the first
        if (const char *cap = std::getenv("PS2XGS_CAPTURE"); cap && *cap)
        {
            std::string c2 = cap; const size_t pkt = c2.rfind('.');
            c2.insert(pkt == std::string::npos ? c2.size() : pkt, "_match");
#ifdef _WIN32
            _putenv_s("PS2XGS_CAPTURE", c2.c_str());
#else
            setenv("PS2XGS_CAPTURE", c2.c_str(), 1);
#endif
        }
        // fresh co-op memory card + co-op settings file next to the normal settings
        std::string basis = ts2netz::iniPfad(); { const size_t e = basis.find_last_of("/\\"); basis = e == std::string::npos ? std::string(".") : basis.substr(0, e); }
        const std::string mc = basis + "/koop_mc";
        std::error_code ec; std::filesystem::remove_all(mc, ec); std::filesystem::create_directories(mc, ec);
        const std::string ini = basis + "/koop_einstellungen.ini";
        {
            // own file first (graphics, controls, server, name), then the host's gameplay settings win
            std::ifstream f(ts2netz::iniPfad()); std::ofstream o(ini, std::ios::trunc); std::string z;
            while (std::getline(f, z)) o << z << "\n";
            o << "alles_frei=1\n" << einst;
        }
#ifdef _WIN32
        _putenv_s("PS2XGS_MENU_TAB", "");
#else
        unsetenv("PS2XGS_MENU_TAB");   // test runs: the menu opened at start must not come back after the restart
#endif
        ts2SetEnv("TS2_NETPLAY", host ? "vhost" : ("vjoin:" + std::to_string(slot)).c_str());
        ts2SetEnv("TS2_NETPLAY_N", std::to_string(anzahl).c_str());
        ts2SetEnv("TS2_NETPLAY_SESSION", std::to_string(session).c_str());
        ts2SetEnv("TS2_MCROOT", mc.c_str());
        ts2SetEnv("PS2XGS_CFG", ini.c_str());
        ts2SetEnv("PS2XGS_CFG_SPIEL", "1");   // the bridge treats PS2XGS_CFG alone as a test run without sound (3 Dec: no sound after the co-op restart)
        ts2SetEnv("PS2X_NETPLAY_TIME", std::to_string(1795000000u + (session % 100000u) * 60u).c_str());
        // PALUS (4 Dec, j3002): a VBlank needs the EE cycle estimate AND the host time. The PAL code is built differently in
        // about 3 % of the places, so a heavy frame fitted into one VBlank on one region and not on the other: PAL ran one game
        // frame ahead after the Siberia intro. With a quarter of the estimate every frame fits on both, USA and PAL step
        // identically (j3002: 300 of 300 ticks equal with movement). Lockstep co-op only, single player keeps the original.
        if (!std::getenv("PS2X_EE_LOOP_CYCLES")) ts2SetEnv("PS2X_EE_LOOP_CYCLES", "8");
        if (!std::getenv("PS2X_EE_CALL_CYCLES")) ts2SetEnv("PS2X_EE_CALL_CYCLES", "2");
        // Co-op Story boot (2 Dec rework): no menu scripts any more. Every PC starts the same way (lockstep): profiles for all
        // players written straight away, then the frontend loads the story level (ts2direkt, auftrag 4, TS2_KOOP_BOOT)
        {
            auto wert = [&](const char *k, int d) { const std::string s = std::string("\n") + k + "="; const std::string t = "\n" + einst; const size_t p = t.find(s); return p == std::string::npos ? d : std::atoi(t.c_str() + p + s.size()); };
            const int lv = std::clamp(wert("koop_level", 0), 0, 9), sw = std::clamp(wert("koop_stufe", 1), 0, 2);
            std::string namen; for (int i = 0; i < anzahl; ++i) { std::string nm = i < int(s_mitglieder.size()) ? s_mitglieder[size_t(i)].name : std::string(); nm.erase(std::remove(nm.begin(), nm.end(), ','), nm.end()); if (nm.empty()) nm = "PLAYER " + std::to_string(i + 1); if (i) namen += ","; namen += nm; }
            ts2SetEnv("TS2_KOOP_BOOT", (std::to_string(lv) + ":" + std::to_string(sw) + ":" + std::to_string(anzahl)).c_str());
            ts2SetEnv("TS2_KOOP_NAMEN", namen.c_str());
            ts2SetEnv("TS2_KOOP_AUTOPILOT", "");
            ts2SetEnv("PS2XGS_EDITION", "original"); ts2SetEnv("TS2_IMPACT", "0");   // lockstep: every PC runs the classic game (no Online+ extras that could differ)
            if (anzahl >= 3) ts2SetEnv("TS2_MULTITAP", "1");   // players 3/4 sit on the multitap, the same on every PC
            std::fprintf(stderr, "[lobby] co-op boot: level %d, difficulty %d, %d players\n", lv, sw, anzahl);
        }
        // test runs: the scripted pad input of the first start must not replay after the restart; TS2_KOOP_TEST_INPUT replaces it
        if (std::getenv("SOTC_INPUT")) { const char *k = std::getenv("TS2_KOOP_TEST_INPUT"); ts2SetEnv("SOTC_INPUT", k ? k : ""); }
        std::fflush(stdout); std::fflush(stderr);
#ifdef _WIN32
        wchar_t exe[MAX_PATH] = {}; ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
        STARTUPINFOW si{}; si.cb = sizeof(si); PROCESS_INFORMATION pi{};
        std::wstring cmd = ::GetCommandLineW();
        if (::CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { ::CloseHandle(pi.hThread); ::CloseHandle(pi.hProcess); }
        ::ExitProcess(0);
#else
        std::vector<std::string> args; { std::ifstream f("/proc/self/cmdline", std::ios::binary); std::string a; while (std::getline(f, a, '\0')) args.push_back(a); }
        std::vector<char *> argv; for (auto &a : args) argv.push_back(a.data()); argv.push_back(nullptr);
        // execve keeps open descriptors: the old server connection stayed logged in, and with 4 PCs behind one address
        // (LAN party, test runs) the server's per-address limit refused the new connections (j2039). Close everything but stdio.
        // close-on-exec instead of close (j2094: closing the display/GL descriptors under the running render threads ended in
        // "double free or corruption" on one of 4 PCs): execve drops them at once, the other threads never see a dead descriptor
        for (int fd = 3; fd < 4096; ++fd) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::execve("/proc/self/exe", argv.data(), environ);
        std::fprintf(stderr, "[lobby] restart failed\n"); std::_Exit(1);
#endif
    }

    static void zustandMelden()
    {
        std::string t;
        {
            std::lock_guard<std::mutex> l(s_m);
            t = "S\t" + std::to_string(s_zustand) + "\t" + std::to_string(s_session) + "\t" + (s_istHost ? "1" : "0") + "\t" + s_status + "\n";
            const int64_t jetzt = ms();
            for (auto &kv : s_lobbys) if (jetzt - kv.second.zuletzt < 4000)
                t += "L\t" + std::to_string(kv.first) + "\t" + kv.second.host + "\t" + std::to_string(kv.second.spieler) + "\t" + std::to_string(kv.second.ping) + "\t" + std::to_string(kv.second.level) + "\n";
            for (auto &m : s_mitglieder)
                t += "M\t" + m.name + "\t" + (m.bereit ? "1" : "0") + "\t" + std::to_string(m.ping) + "\t" + (m.vip == s_hostVip ? "1" : "0") + "\t" + std::to_string(m.level) + "\t" + figurName(std::clamp(m.figur, 0, kFigurenN - 1)) + "\n";
            t += std::string("F\t") + figurName(s_figur) + "\n";
            if (s_zustand == 8)
            {
                int n[3] = {}; if (s_istHost) { for (auto &kv : s_stimmen) if (kv.second >= 0 && kv.second < 3) ++n[kv.second]; } else for (int i = 0; i < 3; ++i) n[i] = s_voteN[i];
                t += "W\t" + std::to_string(std::max<int64_t>(0, (s_voteEnde - ms() + 999) / 1000)) + "\t" + std::to_string(s_meineStimme);
                for (int i = 0; i < 3; ++i) t += std::string("\t") + kAModi[s_voteOpt[i][0]] + " - " + kKarten[s_voteOpt[i][1]] + "\t" + std::to_string(n[i]);
                t += "\n";
            }
            t += std::string("X\t") + (s_vote ? "1" : "0") + "\n";
            for (auto &c : s_chat) t += "C\t" + c.name + "\t" + c.text + "\n";
            if (s_zustand == 4) t += "G\t" + std::to_string(std::max<int64_t>(0, (s_startAb - jetzt + 999) / 1000)) + "\n";
            t += std::string("V\t") + (s_sichtbar.load() ? "1" : "0") + "\n";
            t += "O\t" + std::to_string(s_modus) + "\t" + std::to_string(maxSpieler()) + "\t" + kAModi[s_modus] + "\t" + kKarten[s_karte] + "\n";
        }
        ::ps2xGsBridgeText(5, t.c_str());
    }

    static std::string mitgliederPaket()
    {
        std::string p; p.push_back(char(std::min<size_t>(s_mitglieder.size(), 12)));
        for (size_t i = 0; i < s_mitglieder.size() && i < 12; ++i) { const auto &m = s_mitglieder[i]; ts2netz::put32(p, m.vip); putStr(p, m.name); p.push_back(char((m.bereit ? 1 : 0) | (m.naechste ? 2 : 0) | (m.zuschauer ? 4 : 0)));   /* bit 2: joined during the match (next round) */ ts2netz::put16(p, uint16_t(std::clamp(m.ping, 0, 9999))); p.push_back(char(std::clamp(m.level, 0, 99))); p.push_back(char(std::clamp(m.figur, 0, kFigurenN - 1))); }
        uint8_t n = uint8_t(std::min<size_t>(s_chat.size(), 10)); p.push_back(char(n));
        for (size_t i = s_chat.size() - n; i < s_chat.size(); ++i) { putStr(p, s_chat[i].name); putStr(p, s_chat[i].text); }
        p.push_back(char(s_modus)); p.push_back(char(s_karte));
        p.push_back(char(s_zustand == 8 ? 1 + s_voteArt : 0));
        if (s_zustand == 8)
        {
            int n[3] = {}; for (auto &kv : s_stimmen) if (kv.second >= 0 && kv.second < 3) ++n[kv.second];
            p.push_back(char(std::clamp<int64_t>((s_voteEnde - ms() + 999) / 1000, 0, 99)));
            for (int i = 0; i < 3; ++i) { p.push_back(char(s_voteOpt[i][0])); p.push_back(char(s_voteOpt[i][1])); p.push_back(char(n[i])); }
        }
        p.push_back(char(0x4F)); p.push_back(char(32)); for (int v : s_opt) p.push_back(char(v < 0 ? 0xFF : v));   // match settings ('O', count, values)
        p.push_back(char(0x4B)); p.push_back(char(s_koopLevel.load())); p.push_back(char(s_koopStufe.load()));   // Co-op Story level + difficulty ('K')
        return p;
    }

    static void empfangen(uint32_t von, const std::string &d)
    {
        if (d.size() < 10 || d.compare(0, 4, "T2LB") != 0 || uint8_t(d[4]) != kVersion) return;
        const uint8_t typ = uint8_t(d[5]); const uint32_t ses = ts2netz::get32(reinterpret_cast<const uint8_t *>(d.data()) + 6);
        size_t o = 10; const int64_t jetzt = ms();
        if (von == ts2netz::tunnel().vip) return;
        bool neustartJetzt = false; std::string einst;
        {
            std::lock_guard<std::mutex> l(s_m);
            auto mitglied = [&](uint32_t vip) { return std::find_if(s_mitglieder.begin(), s_mitglieder.end(), [&](const Mitglied &m) { return m.vip == vip; }); };
            switch (typ)
            {
            case P_ANNOUNCE:
            {
                std::string n; if (!getStr(d, o, n) || o + 2 > d.size()) return;
                Lobby &lb = s_lobbys[ses]; lb.session = ses; lb.vip = von; lb.host = n; lb.spieler = uint8_t(d[o]); lb.level = uint8_t(d[o + 1]); lb.zuletzt = jetzt;
                if (o + 6 <= d.size()) { lb.modus = std::min<int>(uint8_t(d[o + 2]), kAModiN - 1); lb.karte = std::min<int>(uint8_t(d[o + 3]), kKartenN - 1); lb.max = uint8_t(d[o + 4]); lb.figur = std::min<int>(uint8_t(d[o + 5]), kFigurenN - 1); lb.status = o + 7 <= d.size() ? uint8_t(d[o + 6]) : 0; lb.bau = o + 8 <= d.size() ? uint8_t(d[o + 7]) : 1; lb.region = o + 9 <= d.size() ? uint8_t(d[o + 8]) : 0; }   // newer hosts: mode, map, size, the host's character
                break;
            }
            case P_PING: senden(von, P_PONG, d.substr(10)); break;
            case P_PONG:
                if (d.size() >= 18) { int64_t t0 = 0; std::memcpy(&t0, d.data() + 10, 8); const int p = int(jetzt - t0);
                    if (auto it = mitglied(von); it != s_mitglieder.end()) it->ping = p;
                    for (auto &kv : s_lobbys) if (kv.second.vip == von) kv.second.ping = p; }
                break;
            case P_JOIN:
            {
                if (!s_istHost || ses != s_session || s_zustand < 3) return;
                std::string n; if (!getStr(d, o, n)) return; const int lv = o < d.size() ? uint8_t(d[o]) : 0; const int fg = o + 1 < d.size() ? std::min<int>(uint8_t(d[o + 1]), kFigurenN - 1) : 0;
                auto it = mitglied(von);
                if (it == s_mitglieder.end())
                {
                    if (s_gesperrt.count(von)) { senden(von, P_KICK, ""); senden(von, P_FULL, ""); return; }   // removed by the host
                    if ((o + 3 < d.size() ? uint8_t(d[o + 3]) : 1) != kBau)
                    {   // another lobby build (1.4.x has none): it could not follow this lobby's start
                        senden(von, P_FULL, ""); static int64_t s_gesagt = 0;
                        if (jetzt - s_gesagt > 15000) { s_gesagt = jetzt; chatDazu("*", n + " tried to join with another game version"); std::fprintf(stderr, "[lobby] join turned away: other lobby build\n"); }
                        return;
                    }
                    if (const int rg = o + 4 < d.size() ? uint8_t(d[o + 4]) : 0; !regionEgal() && s_modus == 0 && rg != 0 && rg != kRegion)
                    {   // story co-op is lockstep: PAL and USA compute different games (3 Dec user test)
                        senden(von, P_FULL, ""); static int64_t s_gesagtR = 0;
                        if (jetzt - s_gesagtR > 15000) { s_gesagtR = jetzt; chatDazu("*", n + " has the " + regionName(rg) + " version: co-op needs " + regionName(kRegion)); std::fprintf(stderr, "[lobby] co-op join turned away: region %s, mine %s\n", regionName(rg), regionName(kRegion)); }
                        return;
                    }
                    const bool spaeter = s_modus != 0 && s_zustand >= 5 && s_zustand <= 7;   // arcade match running: joins the lobby, plays from the next round
                    if (s_zustand != 3 && !spaeter) return;   // story co-op starting: no new players
                    const bool willZuschauen = o + 2 < d.size() && d[o + 2] != 0;
                    const int spielerJetzt = int(std::count_if(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &x) { return !x.zuschauer; }));
                    bool zuschauer = false;
                    if (spielerJetzt >= maxSpieler())
                    {   // full: arcade games take spectators (up to 4), story co-op does not (every PC is a player in the lockstep)
                        if (!willZuschauen || s_modus == 0 || int(s_mitglieder.size()) >= maxSpieler() + 4) { senden(von, P_FULL, ""); return; }
                        zuschauer = true;
                    }
                    Mitglied m; m.vip = von; m.name = n; m.level = lv; m.figur = fg; m.zuletzt = jetzt; m.naechste = spaeter || zuschauer; m.zuschauer = zuschauer; s_mitglieder.push_back(m);
                    chatDazu("*", n + (zuschauer ? " is watching (plays when a slot is free)" : spaeter ? " joins the next round" : " joined the lobby")); s_status = "Player 2 joined, waiting for ready"; std::fprintf(stderr, "[lobby] a player joined\n");
                }
                else { it->zuletzt = jetzt; it->figur = fg; }
                break;
            }
            case P_READY:
                if (s_istHost && ses == s_session) if (auto it = mitglied(von); it != s_mitglieder.end() && o < d.size()) { it->bereit = d[o] != 0; it->zuletzt = jetzt;
                    s_status = it->bereit ? "Everyone is ready, start the co-op!" : "Player 2 joined, waiting for ready"; }
                break;
            case P_CHAT:
            {
                if (ses != s_session || s_zustand < 3) return;
                std::string n, t; if (!getStr(d, o, n) || !getStr(d, o, t) || t.empty()) return;
                if (s_istHost) { if (mitglied(von) == s_mitglieder.end()) return; chatDazu(n, t); }   // guests see it with the next state
                break;
            }
            case P_LEAVE:
                if (s_istHost && ses == s_session) { if (auto it = mitglied(von); it != s_mitglieder.end()) { chatDazu("*", it->name + " left"); s_mitglieder.erase(it); } }
                else if (!s_istHost && ses == s_session && von == s_hostVip) { s_zustand = 2; s_session = 0; s_mitglieder.clear(); s_status = "The host closed the lobby"; }
                break;
            case P_KICK:
                if (!s_istHost && ses == s_session && von == s_hostVip) { std::fprintf(stderr, "[lobby] removed by the host\n"); s_zustand = 2; s_session = 0; s_mitglieder.clear(); s_status = "The host removed you"; }
                break;
            case P_FULL:
                if (!s_istHost && ses == s_session && s_zustand != 2) { s_zustand = 2; s_session = 0; s_status = "The lobby is full"; }
                break;
            case P_STATE:
            {
                if (!s_istHost && ses == s_session && von == s_hostVip) s_hostZuletzt = jetzt;
                if (s_istHost || ses != s_session || von != s_hostVip || (s_zustand != 3 && s_zustand != 8) || o >= d.size()) return;   // also during a vote: live vote counts, and the way back into the lobby when it ends (guests stayed in the vote, run j1906)
                std::vector<Mitglied> neu; const int n = uint8_t(d[o++]);
                for (int i = 0; i < n; ++i)
                {
                    Mitglied m; if (o + 4 > d.size()) return; m.vip = ts2netz::get32(reinterpret_cast<const uint8_t *>(d.data()) + o); o += 4;
                    if (!getStr(d, o, m.name) || o + 5 > d.size()) return; m.bereit = (d[o] & 1) != 0; m.naechste = (d[o] & 2) != 0; m.zuschauer = (d[o] & 4) != 0; m.ping = ts2netz::get16(reinterpret_cast<const uint8_t *>(d.data()) + o + 1); m.level = uint8_t(d[o + 3]); m.figur = std::min<int>(uint8_t(d[o + 4]), kFigurenN - 1); o += 5;
                    neu.push_back(m);
                }
                std::deque<Zeile> chat; if (o < d.size()) { const int c = uint8_t(d[o++]); for (int i = 0; i < c; ++i) { Zeile z; if (!getStr(d, o, z.name) || !getStr(d, o, z.text)) break; chat.push_back(z); } }
                if (o + 2 <= d.size()) { s_modus = std::clamp(int(uint8_t(d[o])), 0, kAModiN - 1); s_karte = std::clamp(int(uint8_t(d[o + 1])), 0, kKartenN - 1); o += 2; }
                if (o < d.size())
                {
                    const int wahlArt = uint8_t(d[o++]); const bool wahl = wahlArt != 0; if (wahl) s_voteArt = wahlArt == 2 ? 1 : 0;
                    if (wahl && o + 10 <= d.size())
                    {
                        s_voteEnde = ms() + int64_t(uint8_t(d[o])) * 1000; ++o;
                        for (int i = 0; i < 3; ++i) { s_voteOpt[i][0] = std::clamp(int(uint8_t(d[o])), 1, kAModiN - 1); s_voteOpt[i][1] = std::clamp(int(uint8_t(d[o + 1])), 0, kKartenN - 1); s_voteN[i] = uint8_t(d[o + 2]); o += 3; }
                        if (s_zustand == 3) { s_zustand = 8; s_meineStimme = -1; s_status = "Vote for the next match"; }
                    }
                    else if (!wahl && s_zustand == 8) s_zustand = 3;
                }
                if (o + 2 <= d.size() && uint8_t(d[o]) == 0x4F) { const int n = uint8_t(d[o + 1]); o += 2; for (int i = 0; i < n && o < d.size(); ++i, ++o) if (i < 32) s_opt[i] = uint8_t(d[o]) == 0xFF ? -1 : int(uint8_t(d[o])); }
                if (o + 3 <= d.size() && uint8_t(d[o]) == 0x4B) { s_koopLevel.store(std::clamp(int(uint8_t(d[o + 1])), 0, 9)); s_koopStufe.store(std::clamp(int(uint8_t(d[o + 2])), 0, 2)); o += 3; }
                // my own ping is measured here, not by the host
                const uint32_t ich = ts2netz::tunnel().vip; int meinPing = -1; for (auto &m : s_mitglieder) if (m.vip == s_hostVip) meinPing = m.ping;
                for (auto &m : neu) if (m.vip == s_hostVip) m.ping = meinPing; else if (m.vip == ich) m.ping = meinPing;
                s_mitglieder = std::move(neu); s_chat = std::move(chat);
                if (s_status.rfind("Joining ", 0) == 0) s_status = "In the lobby, press Ready when you are set";
                break;
            }
            case P_START:
                if (!s_istHost && ses == s_session && von == s_hostVip && (s_zustand == 3 || s_zustand == 8))   // also straight out of the map vote: the host starts the moment the vote ends, before the next lobby state went out (4 player run j1904: all guests stayed in the vote)
                {
                    std::string e; if (!getLang(d, o, e)) break; s_einst = e;
                    const bool arcade = o < d.size() && d[o] != 0;
                    if (arcade)
                    {
                        s_zustand = 5; s_status = "Host is setting up the match";
                        if (!ts2direkt::aus)
                        {
                            ts2fig::matchId.store(ts2fig::id(s_figur));
                            if (!std::getenv("TS2_LADE_AUS")) ts2fig::ladeAb.store(g_ps2xInputTick.load(std::memory_order_relaxed) + 1u);
                            break;
                        }
                        // guest goes ahead to the Network screen while the host sets up (29 Nov: the guest only started after the
                        // host's game was open and then searched - most of the waiting); "wait" holds it there until P_JETZT
                        using S = ts2botmatch::Schritt;
                        std::vector<S> pl = std::getenv("TS2_DIREKT_AUS")
                            ? std::vector<S>{S{"home", 0, ""}, S{"sel", 0, "Arcade"}, S{"x", 115, ""}, S{"sel", 0, "Network"}, S{"x", 115, ""}, S{"wait", 0, ""},
                                             S{"sel", 0, "Join Game"}, S{"x", 115, ""}, S{"x", 300, ""}, S{"", 240, ""}, S{"x", 150, ""}}
                            : std::vector<S>{S{"home", 0, ""}, S{"sx", 10, "Arcade"}, S{"sx", 10, "Network"}, S{"wait", 0, ""},
                                             S{"sx", 115, "Join Game"}, S{"x", 300, ""}, S{"", 240, ""}, S{"x", 150, ""}};   // from the game list on the proven fixed timing (the joining screens wait on
                                             // the network; pressing earlier or on detection failed in j2105-j2110)
                        ts2fig::matchId.store(ts2fig::id(s_figur));   // the Select Character hook puts the cursor on it
                        if (!std::getenv("TS2_LADE_AUS")) ts2fig::ladeAb.store(g_ps2xInputTick.load(std::memory_order_relaxed) + 1u);   // TS2_LADE_AUS=1: research, the setup screens stay visible
                        // two more presses: one landing in a screen change is lost and the guest then waits in the character select forever (showcase run j1936, Ilsa); on the waiting screen after it X does nothing
                        pl.push_back(S{"x", 120, ""}); pl.push_back(S{"x", 120, ""}); pl.push_back(S{"x", 120, ""}); pl.push_back(S{"sig", 0, "2"});
                        ts2botmatch::planStarten(pl, true);
                    }
                    else { s_zustand = 4; s_startAb = jetzt + 3000; s_status = "Starting online co-op"; }
                }
                break;
            case P_JETZT:   // arcade: the host's network game is open -> join it
                std::fprintf(stderr, "[lobby] P_JETZT from %08x (host %08x, session %u/%u, state %d)\n", von, s_hostVip, ses, s_session, s_zustand);
                if (!s_istHost && ses == s_session && von == s_hostVip && s_zustand == 7) { senden(s_hostVip, P_IMSPIEL, ""); break; }   // the host missed our answer
                if (!s_istHost && ses == s_session && von == s_hostVip && s_zustand == 5)
                {   // the plan already waits on the Network screen (started with P_START): go on to Join Game
                    s_zustand = 6; s_status = "Joining the match"; ts2botmatch::g_planWeiter.store(true);
                    if (!ts2direkt::aus)
                    {
                        std::string hn; for (auto &m : s_mitglieder) if (m.vip == s_hostVip) hn = m.name;
                        { std::lock_guard<std::mutex> l(ts2direkt::m); ts2direkt::hostName = hn; ts2direkt::figur = ts2fig::id(s_figur); }
                        s_status = hn.empty() ? "Joining the match" : "Joining " + hn + "'s match"; ts2direkt::auftrag.store(2);
                    }
                }
                break;
            case P_ABBRUCH:   // the host called the match setup off: back into the lobby
                if (!s_istHost && ses == s_session && von == s_hostVip && s_zustand >= 5 && s_zustand <= 7)
                {
                    if (ts2direkt::laeuft.load() || ts2direkt::auftrag.load() != 0) ts2direkt::auftrag.store(9);
                    s_zustand = 3; s_status = "The host called the match off, back in the lobby"; ts2fig::ladeAb.store(0);
                    std::fprintf(stderr, "[lobby] host called the match off\n");
                }
                break;
            case P_VOTE:
                if (s_istHost && ses == s_session && s_zustand == 8 && o < d.size() && uint8_t(d[o]) < 3) s_stimmen[von] = uint8_t(d[o]);
                break;
            case P_IMSPIEL:
                if (s_istHost && ses == s_session) { s_imSpiel.insert(von); size_t gaeste = 0; for (auto &m : s_mitglieder) if (m.vip != ts2netz::tunnel().vip && !m.naechste) ++gaeste;
                    if (s_imSpiel.size() >= gaeste) ts2botmatch::g_planWeiter.store(true); }
                break;
            default: break;
            }
            (void)neustartJetzt; (void)einst;
        }
    }

    static void befehl(const std::string &b)
    {
        auto &tn = ts2netz::tunnel();
        std::lock_guard<std::mutex> l(s_m);
        if (b == "closed") { s_sichtbar.store(false); return; }
        if (b == "connect") { if (s_zustand == 0) { s_zustand = 1; s_status = "Connecting to the server"; } return; }
        if (s_zustand < 2) return;
        if (b == "refresh" && s_zustand == 2)
        {   // browser: drop games that went quiet, ask everybody for a ping again (the announcements fill the list within a second)
            const int64_t jetzt = ms(); for (auto it = s_lobbys.begin(); it != s_lobbys.end();) if (jetzt - it->second.zuletzt > 2500) it = s_lobbys.erase(it); else ++it;
            std::string p(8, '\0'); std::memcpy(p.data(), &jetzt, 8); for (auto &kv : s_lobbys) senden(kv.second.vip, P_PING, p);
            s_status = "List refreshed"; return;
        }
        if (b == "create" && s_zustand == 2)
        {
            s_istHost = true; s_session = [] { std::random_device rd; uint32_t v = 0; while (v == 0) v = (uint32_t(rd()) ^ (uint32_t(rd()) << 1)) % 1000000000u; return v; }(); s_hostVip = tn.vip; s_mitglieder.clear(); s_chat.clear();
            Mitglied m; m.vip = tn.vip; m.name = meinName(); m.bereit = true; m.ping = 0; m.level = ::ps2xGsBridgeOption(24, 0); m.figur = s_figur; s_mitglieder.push_back(m);
            s_modus = ts2lobby::art.load() == 2 ? 0 : 2; s_karte = 0;   // 2 Dec rework: Co-op Story lobby = story co-op, Multiplayer lobby starts as Deathmatch
            s_zustand = 3; s_status = "Lobby open, waiting for player 2"; chatDazu("*", "Lobby created"); optStandard(); s_optSeite = 0; s_gesperrt.clear();
            std::fprintf(stderr, "[lobby] lobby created\n");
        }
        else if ((b.rfind("join ", 0) == 0 || b.rfind("spectate ", 0) == 0) && s_zustand == 2)
        {
            s_zuschauen = b[0] == 's';   // a full game: in the lobby as spectator, plays when a slot is free (29 Nov, user)
            const uint32_t ses = uint32_t(std::strtoul(b.c_str() + (s_zuschauen ? 9 : 5), nullptr, 10)); auto it = s_lobbys.find(ses); if (it == s_lobbys.end()) return;
            if (it->second.bau != kBau)
            {
                s_status = it->second.bau < kBau ? "The host must update" : "Update needed to join";   // shown in the browser's status row (26 characters, "The host..." texts)
                std::fprintf(stderr, "[lobby] join refused: lobby build %d, mine %d\n", it->second.bau, int(kBau)); return;
            }
            if (!regionEgal() && it->second.modus == 0 && it->second.region != 0 && it->second.region != kRegion)
            {
                s_status = std::string("Co-op host has ") + regionName(it->second.region);   // status row (26 characters)
                std::fprintf(stderr, "[lobby] co-op join refused: host region %s, mine %s\n", regionName(it->second.region), regionName(kRegion)); return;
            }
            s_istHost = false; s_session = ses; s_hostVip = it->second.vip; s_mitglieder.clear(); s_chat.clear(); s_zustand = 3; s_status = "Joining " + it->second.host;
            std::string p; putStr(p, meinName()); p.push_back(char(std::clamp(::ps2xGsBridgeOption(24, 0), 0, 99))); p.push_back(char(s_figur)); p.push_back(char(s_zuschauen ? 1 : 0)); p.push_back(char(kBau)); p.push_back(char(kRegion)); senden(s_hostVip, P_JOIN, p);
        }
        else if (b == "klevel" && s_zustand == 3 && s_istHost) { s_koopLevel.store((s_koopLevel.load() + 1) % 10); s_status = std::string("Level: ") + kKoopLevel[s_koopLevel.load()]; }
        else if (b == "kstufe" && s_zustand == 3 && s_istHost) { s_koopStufe.store((s_koopStufe.load() + 1) % 3); s_status = std::string("Difficulty: ") + kKoopStufe[s_koopStufe.load()]; }
        else if (b == "mode" && s_zustand == 3 && s_istHost)
        {
            // next mode (2 Dec rework): the Co-op Story lobby has only story co-op, the Multiplayer lobby only arcade modes
            if (ts2lobby::art.load() == 2) { s_modus = 0; return; }
            int n = (s_modus + 1) % kAModiN; if (n == 0) n = 1;
            s_modus = n; for (auto &m : s_mitglieder) if (m.vip != tn.vip) m.bereit = false;   // new rules: everyone confirms again
            optStandard();
            s_status = std::string("Mode: ") + kAModi[s_modus];
        }
        else if (b == "optseite") { const int n = int(modusOpt().size()) + 2 + std::max(0, int(s_mitglieder.size()) - 1); const int seiten = (n + 4) / 5; s_optSeite = s_optSeite >= seiten ? 0 : s_optSeite + 1; }
        else if (b.rfind("kick ", 0) == 0 && s_istHost && s_zustand == 3)
        {
            // the host removes a player: that PC is told (P_KICK; P_FULL for older versions), and it stays out of this lobby
            const uint32_t vip = uint32_t(std::strtoul(b.c_str() + 5, nullptr, 10));
            auto it = std::find_if(s_mitglieder.begin(), s_mitglieder.end(), [&](const Mitglied &m) { return m.vip == vip; });
            if (it != s_mitglieder.end() && vip != tn.vip)
            {
                for (int i = 0; i < 3; ++i) { senden(vip, P_KICK, ""); senden(vip, P_FULL, ""); }
                chatDazu("*", it->name + " was removed"); s_status = it->name + " was removed"; std::fprintf(stderr, "[lobby] host removed a player\n");
                s_gesperrt.insert(vip); s_mitglieder.erase(it); s_optSeite = 0;
            }
        }
        else if (b == "optzurueck") s_optSeite = 0;
        else if (b == "optweiter" && s_optSeite > 0) { const int n = int(modusOpt().size()) + 2 + std::max(0, int(s_mitglieder.size()) - 1); const int seiten = std::max(1, (n + 3) / 4); s_optSeite = s_optSeite >= seiten ? 1 : s_optSeite + 1; }
        else if (b.rfind("opt ", 0) == 0 && s_zustand == 3 && s_istHost)
        {
            const int id = std::atoi(b.c_str() + 4); const OptDef *d = optDef(id);
            if (d && id >= 0 && id < 32 && s_opt[id] >= 0) { s_opt[id] = (s_opt[id] + 1) % int(d->wahl.size()); for (auto &m : s_mitglieder) if (m.vip != tn.vip) m.bereit = false; s_status = std::string(d->name) + ": " + optText(id); }
        }
        else if (b.rfind("figur", 0) == 0 && s_zustand >= 2 && s_zustand <= 3)
        {
            if (b.rfind("figur =", 0) == 0) s_figur = std::clamp(std::atoi(b.c_str() + 7), 0, kFigurenN - 1);   // picked on the Select Character screen
            else { const int d = b == "figur -" ? -1 : 1; s_figur = (s_figur + d + kFigurenN) % kFigurenN; }
            for (auto &m : s_mitglieder) if (m.vip == tn.vip) m.figur = s_figur;   // host: own entry; guests: shown at once, the host learns it with the next keep-alive
        }
        else if (b == "map" && s_zustand == 3 && s_istHost && s_modus != 0) { s_karte = (s_karte + 1) % kKartenN; s_status = std::string("Map: ") + kKarten[s_karte]; }
        else if (b == "leave" && s_zustand == 3)
        {
            if (s_istHost) senden(ts2netz::kBroadcast, P_LEAVE, ""); else senden(s_hostVip, P_LEAVE, "");
            s_zustand = 2; s_session = 0; s_istHost = false; s_mitglieder.clear(); s_chat.clear(); s_status.clear();
        }
        else if (b == "direktfehler" && s_zustand >= 5 && s_zustand <= 7)
        {
            const int f = ts2direkt::fehler.load();
            const char *was = f == 1 ? "the network did not start" : f == 3 ? "this game mode is unknown" : s_istHost ? "nobody got into the match" : "could not get into the host's match";
            s_status = std::string("Match not started: ") + was; chatDazu("*", s_status); std::fprintf(stderr, "[lobby] %s\n", s_status.c_str());
            if (s_istHost) { for (int i = 0; i < 3; ++i) for (auto &m : s_mitglieder) if (m.vip != tn.vip) senden(m.vip, P_ABBRUCH, ""); }
            s_zustand = 3; s_imSpiel.clear(); s_jetztOffen = false; s_raumAb = 0;
        }
        else if (b == "matchende" && s_zustand >= 5 && s_zustand <= 7 && s_modus != 0)
        {
            // the game came back from the network match (GAME OVER -> Main menu): everybody lands in the lobby again; the
            // guests are "not ready" until they are back and say so, so the host cannot start into a running match
            s_zustand = 3; s_optSeite = 0; s_imSpiel.clear(); s_status = "Back in the lobby"; chatDazu("*", "Match over");
            {   // the ones who joined during the match play this round; spectators take the free slots
                int spieler = int(std::count_if(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &x) { return !x.zuschauer; }));
                for (auto &m : s_mitglieder) { if (m.zuschauer) { if (spieler < maxSpieler()) { m.zuschauer = false; ++spieler; chatDazu("*", m.name + " plays now"); } } if (!m.zuschauer) m.naechste = false; }
            }
            if (s_istHost) { const std::string e = ts2feed::ergebnis(); if (!e.empty()) { chatDazu("*", e); std::fprintf(stderr, "[lobby] %s\n", e.c_str()); } }   // everybody sees the final standings in the lobby chat
            if (s_istHost) { for (auto &m : s_mitglieder) if (m.vip != tn.vip) m.bereit = false; }
            else { std::string p; p.push_back(char(0)); for (int i = 0; i < 3; ++i) senden(s_hostVip, P_READY, p); for (auto &m : s_mitglieder) if (m.vip == tn.vip) m.bereit = false; }
            std::fprintf(stderr, "[lobby] match over: back in the lobby (%s)\n", s_istHost ? "host" : "guest");
        }
        else if (b.rfind("ready ", 0) == 0 && s_zustand == 3 && !s_istHost)
        {
            const bool r = b[6] == '1'; std::string p; p.push_back(char(r)); senden(s_hostVip, P_READY, p);
            for (auto &m : s_mitglieder) if (m.vip == tn.vip) m.bereit = r;
        }
        else if (b.rfind("chat ", 0) == 0 && s_zustand == 3)
        {
            std::string t = b.substr(5, 120); for (char &c : t) if (c == '\t' || c == '\n') c = ' '; if (t.empty()) return;
            if (s_istHost) chatDazu(meinName(), t); else { std::string p; putStr(p, meinName()); putStr(p, t); senden(s_hostVip, P_CHAT, p); }
        }
        else if (b.rfind("vote ", 0) == 0 && s_zustand == 8)
        {
            const int i = std::clamp(std::atoi(b.c_str() + 5), 0, 2); s_meineStimme = i;
            if (s_istHost) s_stimmen[tn.vip] = i; else { std::string p; p.push_back(char(i)); for (int k = 0; k < 2; ++k) senden(s_hostVip, P_VOTE, p); }
        }
        else if (b == "votetoggle" && s_zustand == 3 && s_istHost) s_vote = !s_vote;
        else if (b == "start" && s_zustand == 3 && s_istHost && s_modus != 0 && s_vote)
        {
            if (s_mitglieder.size() < 2 || !std::all_of(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &m) { return m.bereit || m.zuschauer; })) { s_status = "Everyone has to be ready"; return; }
            // three choices: the host's pick and two random other mode/map pairs
            std::random_device rd; std::mt19937 g(rd());
            s_voteOpt[0][0] = s_modus; s_voteOpt[0][1] = s_karte;
            for (int i = 1; i < 3; ++i) { s_voteOpt[i][0] = s_modus; s_voteOpt[i][1] = int(g() % 16u); }   // the lobby keeps its game mode: the vote only picks the map
            for (int i = 1; i < 3; ++i) for (int k = 0; k < i; ++k) if (s_voteOpt[i][1] == s_voteOpt[k][1]) { s_voteOpt[i][1] = (s_voteOpt[i][1] + 1 + i) % 16; k = -1; }   // three different maps (the rows show the map)
            s_stimmen.clear(); s_meineStimme = -1; s_voteEnde = ms() + 15000; s_zustand = 8; s_voteArt = 0; s_status = "Vote for the next match";
            std::fprintf(stderr, "[lobby] map vote started\n");
        }
        else if (b == "modevote" && s_zustand == 3 && s_istHost && s_modus != 0)
        {
            // the lobby keeps its mode until the players vote for another one: the current mode and two others
            if (s_mitglieder.size() < 2) { s_status = "A vote needs at least 2 players"; return; }
            std::random_device rd; std::mt19937 g(rd());
            s_voteOpt[0][0] = s_modus; s_voteOpt[0][1] = s_karte;
            for (int i = 1; i < 3; ++i) { s_voteOpt[i][1] = s_karte; do { s_voteOpt[i][0] = 1 + int(g() % 15u); } while (s_voteOpt[i][0] == s_voteOpt[0][0] || (i == 2 && s_voteOpt[2][0] == s_voteOpt[1][0])); }
            s_stimmen.clear(); s_meineStimme = -1; s_voteEnde = ms() + 15000; s_zustand = 8; s_voteArt = 1; s_optSeite = 0; s_status = "Vote for the game mode";
            std::fprintf(stderr, "[lobby] mode vote started (%s / %s / %s)\n", kAModi[s_voteOpt[0][0]], kAModi[s_voteOpt[1][0]], kAModi[s_voteOpt[2][0]]);
        }
        else if ((b == "start" || b == "start!") && s_zustand == 3 && s_istHost)
        {
            if (s_mitglieder.size() < 2 || !std::all_of(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &m) { return m.bereit || m.zuschauer; })) { s_status = "Everyone has to be ready"; return; }
            s_einst = einstellungenLesen() + "koop_level=" + std::to_string(s_koopLevel.load()) + "\nkoop_stufe=" + std::to_string(s_koopStufe.load()) + "\n";
            std::string p; putLang(p, s_einst); p.push_back(char(s_modus != 0));
            for (int i = 0; i < 5; ++i) for (auto &m : s_mitglieder) if (m.vip != tn.vip && !m.zuschauer) senden(m.vip, P_START, p);
            if (s_modus == 0) { s_zustand = 4; s_startAb = ms() + 3000; s_status = "Starting online co-op"; }
            else
            {
                // arcade online: set the network game up through the game's real menus, then wait for the guests
                s_zustand = 5; s_status = "Setting up the match"; s_imSpiel.clear(); s_jetztOffen = false; s_arcadeAb = ms(); s_letzteWiederholung = ms();
                using S = ts2botmatch::Schritt;
                if (!ts2direkt::aus)
                {   // 30 Nov: no menu walk at all, the game thread sets the match up with the game's own functions (namespace ts2direkt)
                    { std::lock_guard<std::mutex> l(ts2direkt::m); ts2direkt::modusName = kAModi[s_modus]; ts2direkt::karte = s_karte; ts2direkt::figur = ts2fig::id(s_figur); }
                    ts2fig::matchId.store(ts2fig::id(s_figur)); ts2botmatch::g_planWeiter.store(false);
                    if (!std::getenv("TS2_LADE_AUS")) ts2fig::ladeAb.store(g_ps2xInputTick.load(std::memory_order_relaxed) + 1u);
                    { int g = 0; for (auto &m : s_mitglieder) if (m.vip != tn.vip && !m.naechste && !m.zuschauer) ++g; ts2direkt::erwartet.store(g); }
                    s_status = "Opening the match"; s_raumAb = 0; ts2direkt::auftrag.store(1);
                    std::fprintf(stderr, "[lobby] direct start: %s, map %d\n", kAModi[s_modus], s_karte);
                    return;
                }
                static const bool direkt = !std::getenv("TS2_DIREKT_AUS");   // direct start: the item handlers are called without the menu walk
                std::vector<S> plan;
                if (direkt)
                {   // the game's own X path with the cursor set directly (no down presses, no fixed waits: X goes in the moment the
                    // menu has faded in). Calling the handlers directly (dx) switched screens but left the old menus alive and the
                    // new ones never faded in (j2087-j2095)
                    plan = {S{"home", 0, ""}, S{"sx", 10, "Arcade"}, S{"sx", 10, "Network"}, S{"sx", 20, "Start Game"}, S{"sx", 125, kAModi[s_modus]}};
                    for (int i = 0; i < s_karte; ++i) plan.push_back(S{"down", 24, ""});
                    plan.push_back(S{"x", 125, ""}); plan.push_back(S{"x", 125, ""});            // level -> options, GO! -> Select Character
                }
                else
                {
                plan = {S{"home", 0, ""}, S{"sel", 0, "Arcade"}, S{"x", 115, ""}, S{"sel", 0, "Network"}, S{"x", 115, ""},
                                       S{"sel", 0, "Start Game"}, S{"x", 115, ""}, S{"sel", 0, kAModi[s_modus]}, S{"x", 125, ""}};
                for (int i = 0; i < s_karte; ++i) plan.push_back(S{"down", 24, ""});
                plan.push_back(S{"x", 125, ""}); plan.push_back(S{"x", 125, ""});            // level -> options, GO! -> Select Character
                }
                ts2fig::matchId.store(ts2fig::id(s_figur));   // the character picked in the lobby: the Select Character hook puts the cursor on it
                if (!std::getenv("TS2_LADE_AUS")) ts2fig::ladeAb.store(g_ps2xInputTick.load(std::memory_order_relaxed) + 1u);   // TS2_LADE_AUS=1: research, the setup screens stay visible
                for (const S &x : {S{"x", 120, ""}, S{"x", 120, ""}, S{"x", 150, ""}, S{"sig", 0, "1"}, S{"wait", 0, ""}, S{"", 120, ""}, S{"start", 120, ""}, S{"x", 120, ""}, S{"start", 120, ""}}) plan.push_back(x);   // start (the game may ask once more)
                ts2botmatch::planStarten(plan, true);
            }
        }
    }

    static void lauf()
    {
        int64_t letzteAnsage = 0, letzterPing = 0, letzterStand = 0, letzteMeldung = 0, letzterStartSend = 0;
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            // commands from the overlay
            for (int i = 0; i < 8; ++i) { char b[256] = {}; if (::ps2xGsBridgeTextGet(5, b, sizeof b) <= 0) break; befehl(b); }
            {   // test (TS2_LOBBY_TEST_KICK=<seconds>): the host removes its first guest that long after it joined
                static const int kt = [] { const char *e = std::getenv("TS2_LOBBY_TEST_KICK"); return e ? std::atoi(e) : 0; }();
                static int64_t seit = 0; static bool getan = false;
                if (kt > 0 && !getan)
                {
                    uint32_t vip = 0; { std::lock_guard<std::mutex> l(s_m); if (s_istHost && s_zustand == 3) for (auto &m : s_mitglieder) if (m.vip != ts2netz::tunnel().vip) vip = m.vip; }
                    if (!vip) seit = 0; else if (!seit) seit = ms(); else if (ms() - seit > kt * 1000) { getan = true; befehl("kick " + std::to_string(vip)); }
                }
            }
            // the game's lobby screen was left (triangle, or a plan pressed back): the bridge stops drawing the lobby
            if (const uint64_t lt = g_lobbyScreenTick.load(); lt != 0 && g_ps2xInputTick.load(std::memory_order_relaxed) > lt + 20u)
            { g_lobbyScreenTick.store(0); if (s_sichtbar.exchange(false)) std::fprintf(stderr, "[lobby] lobby screen left\n"); }
            // started from the launcher's lobby list (TS2_LOBBY_JOIN=<session>): go online and join that lobby once it is seen
            {
                static const uint32_t ziel = [] { const char *e = std::getenv("TS2_LOBBY_JOIN"); return e ? uint32_t(std::strtoul(e, nullptr, 10)) : 0u; }();
                static int schrittJ = 0; static int64_t abJ = ms();
                if (ziel && schrittJ < 2)
                {
                    int zz; bool da; { std::lock_guard<std::mutex> l(s_m); zz = s_zustand; da = s_lobbys.count(ziel) != 0; }
                    // the lobby screen comes up once the player is in the main menu (profile loaded)
                    const bool warte = zz == 2 && da && !g_hauptmenue.load();
                    if (warte) abJ = ms();
                    else if (zz == 2 && da) {}   // the native server browser opens by itself (TS2_ONLINE_START, below)
                    if (warte) {}
                    else if (zz == 0 && schrittJ == 0) { befehl("connect"); schrittJ = 1; std::fprintf(stderr, "[lobby] launcher join: connecting\n"); }
                    else if (zz == 2 && da) { befehl("join " + std::to_string(ziel)); schrittJ = 2; std::fprintf(stderr, "[lobby] launcher join: joining\n"); }
                    else if (ms() - abJ > 30000) { schrittJ = 2; std::lock_guard<std::mutex> l(s_m); s_status = "The lobby from the launcher was not found"; }
                }
            }
            // Started from the launcher's Online page (TS2_ONLINE_START=1, also with TS2_LOBBY_JOIN): once the player is in the
            // main menu, open Online+ -> Server Browser directly (cursor set straight onto each item, X once the menu is ready, plan turbo)
            {
                static const bool onlineStart = [] { const char *e = std::getenv("TS2_ONLINE_START"); return e && *e == '1'; }();
                static bool geoeffnet = false; static int64_t hauptAb = 0;
                if (onlineStart && !geoeffnet)
                {
                    if (!g_hauptmenue.load()) hauptAb = 0; else if (!hauptAb) hauptAb = ms();
                    if (hauptAb && ms() - hauptAb > 1500 && !ts2botmatch::aktiv)
                    {
                        geoeffnet = true; using S = ts2botmatch::Schritt;
                        ts2botmatch::planStarten({S{"home", 0, ""}, S{"sx", 10, "Multiplayer"}, S{"sx", 10, "Server Browser"}});   // cursor straight onto the item, no visible menu walk (Deck test 29 Nov)
                        std::fprintf(stderr, "[lobby] launcher: opening the server browser\n");
                    }
                }
            }
            // Quick Match: once online and the announcements had 2 s to come in, join the fullest open game, else create one
            if (const int64_t qa = s_schnellAb.load(); qa)
            {
                int zz; uint32_t beste = 0; int64_t seitOnline = 0;
                { std::lock_guard<std::mutex> l(s_m); zz = s_zustand;
                  if (zz == 2) { static int64_t onlineAb = 0; if (!onlineAb) onlineAb = ms(); seitOnline = ms() - std::max(onlineAb, qa);
                    int bestN = -1; const int64_t jetzt = ms();
                    for (auto &kv : s_lobbys) { const Lobby &lb = kv.second; if (jetzt - lb.zuletzt >= 4000 || lb.status || lb.bau != kBau || (!regionEgal() && lb.modus == 0 && lb.region != 0 && lb.region != kRegion) || (lb.max > 0 && lb.spieler >= lb.max)) continue; if (lb.spieler > bestN) { bestN = lb.spieler; beste = kv.first; } } } }
                if (zz >= 3 || ms() - qa > 30000) s_schnellAb.store(0);
                else if (zz == 2 && (beste || seitOnline > 2000)) { s_schnellAb.store(0); std::fprintf(stderr, "[lobby] quick match: %s\n", beste ? "joining the fullest open game" : "no open game, staying in the server browser");
                    // 3 Dec (user test of 1.5.0): with no open game Quick Match created a lobby at once - the player never saw the
                    // server browser and sat in his own hosted game without asking for it. Now the browser stays (Create Game
                    // is its first row) and says why.
                    if (beste) befehl("join " + std::to_string(beste)); else { std::lock_guard<std::mutex> l(s_m); s_status = "No open games yet"; } }
            }
            // showcase script (TS2_LOBBY_SHOW="step;step;...", trailer footage): the lobby is operated slowly like a player does.
            // h = wait for the main menu, B = menus -> server browser, w<ms> = wait, k<key> = one pad press, c<cmd> = lobby
            // command, z<n> = wait for lobby state n, m<n> = wait for n members, a<n> = wait until n members are all ready,
            // o = wait until a game is listed, i = wait until a listed game is running
            {
                static const std::vector<std::string> show = [] { std::vector<std::string> v; const char *e = std::getenv("TS2_LOBBY_SHOW"); std::string t = e ? e : ""; size_t p0 = 0;
                    while (p0 < t.size()) { size_t q0 = t.find(';', p0); if (q0 == std::string::npos) q0 = t.size(); if (q0 > p0) v.push_back(t.substr(p0, q0 - p0)); p0 = q0 + 1; } return v; }();
                static size_t si = 0; static int64_t bis = 0; static bool planLief = false;
                if (si < show.size() && ms() >= bis && !(planLief && ts2botmatch::aktiv))
                {
                    planLief = false;
                    const std::string &st = show[si]; const char art = st[0]; const std::string arg = st.substr(1);
                    int zz; size_t nm = 0; bool alle = false, offen = false, laeuft = false;
                    { std::lock_guard<std::mutex> l(s_m); zz = s_zustand; nm = s_mitglieder.size(); alle = std::all_of(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &m) { return m.bereit || m.zuschauer; });
                      const int64_t jetzt = ms(); for (auto &kv : s_lobbys) if (jetzt - kv.second.zuletzt < 4000) { offen = true; if (kv.second.status) laeuft = true; } }
                    bool weiter = true; using S = ts2botmatch::Schritt;
                    if (art == 'h') weiter = g_hauptmenue.load();
                    else if (art == 'B') { ts2botmatch::planStarten({S{"home", 0, ""}, S{"sel", 0, "Multiplayer"}, S{"x", 150, ""}, S{"sel", 0, "Server Browser"}, S{"x", 60, ""}}); planLief = true; }
                    else if (art == 'w') bis = ms() + std::atoll(arg.c_str());
                    else if (art == 'k') { static std::string taste; taste = arg; ts2botmatch::planStarten({S{taste.c_str(), 14, ""}}); planLief = true; }
                    else if (art == 'c') { std::string b2 = arg; std::replace(b2.begin(), b2.end(), '_', ' '); befehl(b2); }
                    else if (art == 'z') weiter = zz == std::atoi(arg.c_str());
                    else if (art == 'm') weiter = int(nm) >= std::atoi(arg.c_str());
                    else if (art == 'a') weiter = int(nm) >= std::atoi(arg.c_str()) && alle;
                    else if (art == 'o') weiter = offen;
                    else if (art == 'i') weiter = laeuft;
                    else if (art == 'q') { std::lock_guard<std::mutex> l(s_m); weiter = std::any_of(s_chat.begin(), s_chat.end(), [](const Zeile &z) { return z.name != "*"; }); }   // somebody wrote in the chat
                    if (weiter) { std::fprintf(stderr, "[show] %zu %s\n", si, st.c_str()); ++si; if (art != 'w') bis = std::max<int64_t>(bis, ms() + 60); }
                }
            }
            // automatic test (TS2_LOBBY_TEST=host|guest): the host opens a lobby and starts once the guest is ready,
            // the guest joins the first lobby it sees and sets ready. Both then restart into netplay like real players.
            {
                static const std::string tst = [] { const char *e = std::getenv("TS2_LOBBY_TEST"); return std::string(e ? e : ""); }();
                static int schritt = 0; static int64_t ab = ms();
                static const int64_t pause = [] { const char *e = std::getenv("TS2_LOBBY_TEST_PAUSE"); return e ? int64_t(std::atoll(e)) : int64_t(0); }();   // ms between steps (screenshots)
                static int64_t letzter = 0;
                static const int64_t startAb = [] { const char *e = std::getenv("TS2_LOBBY_TEST_START"); return e ? int64_t(std::atoll(e)) : int64_t(4000); }();
                if (!tst.empty() && ms() - ab > startAb && ms() - letzter >= pause)
                {
                    static bool artGesetzt = false;   // TS2_LOBBY_TEST_ART=2: test the Co-op Story lobby (both PCs), TS2_LOBBY_TEST_KOOP="level:difficulty"
                    if (!artGesetzt) { artGesetzt = true; if (const char *ea = std::getenv("TS2_LOBBY_TEST_ART")) ts2lobby::art.store(std::atoi(ea));
                        if (const char *ek = std::getenv("TS2_LOBBY_TEST_KOOP")) { int lv = 0, sw = 1; std::sscanf(ek, "%d:%d", &lv, &sw); s_koopLevel.store(std::clamp(lv, 0, 9)); s_koopStufe.store(std::clamp(sw, 0, 2)); } }
                    const int vorher = schritt; static bool modusWahlGemacht = false;
                    // test runs over the real gateway (TS2_LOBBY_TEST_HOST=<name>, 29 Nov, user): test guests only join the test host's
                    // game, never a real player's lobby
                    static const std::string testHost = [] { const char *e = std::getenv("TS2_LOBBY_TEST_HOST"); return std::string(e ? e : ""); }();
                    auto testHostOk = [&](const std::string &h) { return testHost.empty() || h == testHost; };
                    int zz; size_t nm = 0; bool alle = false; uint32_t erste = 0;
                    { std::lock_guard<std::mutex> l(s_m); zz = s_zustand; nm = s_mitglieder.size(); alle = nm >= 2 && std::all_of(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &m) { return m.bereit; }); for (auto &kv : s_lobbys) if (testHostOk(kv.second.host)) { erste = kv.first; break; } }
                    if (schritt == 0 && zz >= 1) { schritt = 1; if (const char *fg = std::getenv("TS2_LOBBY_TEST_FIGUR")) { std::lock_guard<std::mutex> l(s_m); s_figur = std::clamp(std::atoi(fg), 0, kFigurenN - 1); } }   // already online (lobby screen)
                    else if (zz == 0 && schritt == 0) { befehl("connect"); schritt = 1; if (std::getenv("TS2_LOBBY_ZEIGEN")) s_sichtbar.store(true);
                        if (const char *fg = std::getenv("TS2_LOBBY_TEST_FIGUR")) { std::lock_guard<std::mutex> l(s_m); s_figur = std::clamp(std::atoi(fg), 0, kFigurenN - 1); } }
                    else if (zz == 2 && tst == "host" && schritt == 1) { befehl("create"); schritt = 2;
                        if (const char *mm = std::getenv("TS2_LOBBY_TEST_MODE")) { const int ziel = std::atoi(mm); for (int k = 0; k < 16; ++k) { int jetzt; { std::lock_guard<std::mutex> l(s_m); jetzt = s_modus; } if (jetzt == ziel) break; befehl("mode"); } }
                        if (const char *oo = std::getenv("TS2_LOBBY_TEST_OPT")) { std::lock_guard<std::mutex> l(s_m); for (const char *c = oo; c && *c;) { const int id = std::atoi(c); const char *g = std::strchr(c, '='); if (!g) break; if (id >= 0 && id < 32 && s_opt[id] >= 0) s_opt[id] = std::atoi(g + 1); c = std::strchr(g, ','); if (c) ++c; } }   // test: "7=1,6=1" (option id = choice)
                        if (std::getenv("TS2_LOBBY_TEST_OPTSEITE")) befehl("optseite"); }
                    else if (zz == 2 && tst == "guest" && schritt == 1 && erste) { befehl("join " + std::to_string(erste)); schritt = 2; }   // view: stays in the browser (screenshots)
                    else if (tst == "menu" && schritt == 1 && g_hauptmenue.load())
                    {   // screenshots: open the Online+ menu and stay there
                        using S = ts2botmatch::Schritt; ts2botmatch::planStarten({S{"home", 0, ""}, S{"sel", 0, "Multiplayer"}, S{"x", 115, ""}}); schritt = 2;
                    }
                    else if (tst == "browse" && schritt == 1 && g_hauptmenue.load())
                    {   // trailer: through the menus into the server browser like a player, look at the list, then join the open game
                        using S = ts2botmatch::Schritt;
                        ts2botmatch::planStarten({S{"home", 0, ""}, S{"sel", 0, "Multiplayer"}, S{"x", 115, ""}, S{"sel", 0, "Server Browser"}, S{"x", 115, ""}}); schritt = 8;
                    }
                    else if (tst == "browse" && zz == 2 && schritt == 8 && !ts2botmatch::aktiv)
                    {
                        static int64_t seit = 0; if (!seit) seit = ms();
                        uint32_t offen = 0; { std::lock_guard<std::mutex> l(s_m); const int64_t jetzt = ms(); for (auto &kv : s_lobbys) if (!kv.second.status && jetzt - kv.second.zuletzt < 4000 && testHostOk(kv.second.host)) offen = kv.first; }
                        if (offen && ms() - seit > 4000) { befehl("join " + std::to_string(offen)); schritt = 2; std::fprintf(stderr, "[lobby] test: joins from the server browser\n"); }
                    }
                    else if (tst == "spec" && schritt == 1 && g_hauptmenue.load())
                    {   // spectator test: into the server browser, then watch the first full game
                        using S = ts2botmatch::Schritt;
                        ts2botmatch::planStarten({S{"home", 0, ""}, S{"sel", 0, "Multiplayer"}, S{"x", 115, ""}, S{"sel", 0, "Server Browser"}, S{"x", 115, ""}}); schritt = 6;
                    }
                    else if (tst == "spec" && zz == 2 && schritt == 6 && !ts2botmatch::aktiv)
                    {
                        uint32_t voll = 0; { std::lock_guard<std::mutex> l(s_m); const int64_t jetzt = ms(); for (auto &kv : s_lobbys) if (kv.second.max > 0 && kv.second.spieler >= kv.second.max && jetzt - kv.second.zuletzt < 4000 && testHostOk(kv.second.host)) voll = kv.first; }
                        if (voll) { befehl("spectate " + std::to_string(voll)); schritt = 7; std::fprintf(stderr, "[lobby] test: spectating a full game\n"); }
                    }
                    else if (tst == "late" && schritt == 1 && g_hauptmenue.load())
                    {   // late joiner: first into the server browser like a player
                        using S = ts2botmatch::Schritt;
                        ts2botmatch::planStarten({S{"home", 0, ""}, S{"sel", 0, "Multiplayer"}, S{"x", 115, ""}, S{"sel", 0, "Server Browser"}, S{"x", 115, ""}}); schritt = 5;
                    }
                    else if (tst == "late" && zz == 2 && schritt == 5 && !ts2botmatch::aktiv)
                    {   // late joiner: waits until a game is running, then joins it (plays from the next round)
                        uint32_t laufend = 0; { std::lock_guard<std::mutex> l(s_m); const int64_t jetzt = ms(); for (auto &kv : s_lobbys) if (kv.second.status && jetzt - kv.second.zuletzt < 4000 && testHostOk(kv.second.host)) laufend = kv.first; }
                        if (laufend) { befehl("join " + std::to_string(laufend)); schritt = 2; std::fprintf(stderr, "[lobby] test: late join into a running game\n"); }
                    }
                    else if (tst == "view" && schritt == 1 && g_hauptmenue.load())
                    {   // view: open Online+ -> Server Browser through the menus like a player, then stay there
                        using S = ts2botmatch::Schritt;
                        ts2botmatch::planStarten({S{"home", 0, ""}, S{"sel", 0, "Multiplayer"}, S{"x", 115, ""}, S{"sel", 0, "Server Browser"}, S{"x", 115, ""}});   // fresh main menu: the cursor starts on Online+ (Online+ edition); Server Browser is its 2nd item
                        schritt = 2; std::fprintf(stderr, "[lobby] test: viewer opens the server browser\n");
                    }
                    else if (zz == 3 && (tst == "guest" || tst == "browse") && schritt == 2 && nm >= 2) { static const std::string ct = [] { const char *e = std::getenv("TS2_LOBBY_TEST_CHAT"); return std::string(e ? e : "hello from the guest"); }(); if (!ct.empty()) befehl("chat " + ct); befehl("ready 1"); schritt = 3; }
                    else if (zz == 8 && (tst == "guest" || tst == "browse") && schritt == 3) { befehl("vote 1"); schritt = 4; std::fprintf(stderr, "[lobby] test: guest votes for option 2\n"); }
                    else if (zz == 3 && (tst == "guest" || tst == "browse") && schritt == 4) { befehl("ready 1"); schritt = 3; }   // after a mode vote: back in the lobby, ready again (the map vote follows)
                    else if (zz == 3 && tst == "host" && schritt == 2 && alle && !modusWahlGemacht && std::getenv("TS2_LOBBY_TEST_MODEVOTE")) { modusWahlGemacht = true; befehl("modevote"); }
                    else if (zz == 3 && tst == "host" && schritt == 2 && alle && nm >= size_t([] { const char *e = std::getenv("TS2_LOBBY_TEST_MIN"); return e ? std::max(2, std::atoi(e)) : 2; }())) { befehl("chat lets go"); befehl("start"); schritt = 3; std::fprintf(stderr, "[lobby] test: host starts\n"); }
                    if (schritt != vorher) letzter = ms();
                }
            }
            int z; { std::lock_guard<std::mutex> l(s_m); z = s_zustand; }
            if (z == 0) { if (ms() - letzteMeldung > 1000) { letzteMeldung = ms(); zustandMelden(); } continue; }
            auto &tn = ts2netz::tunnel();
            if (z == 1)
            {
                const bool ok = tn.online(15000);
                std::lock_guard<std::mutex> l(s_m);
                if (ok) { std::lock_guard<std::mutex> l2(tn.m); ts2netz::Sock so; so.typ = 1; so.lport = kLobbyPort; tn.socks[s_sock] = so; s_zustand = 2; s_status = "Online: " + tn.servername; }
                else { s_zustand = 0; s_status = "Server not reachable (pick one under Play Online)"; }
                continue;
            }
            // receive
            for (;;)
            {
                ts2netz::Datagramm d;
                { std::lock_guard<std::mutex> l(tn.m); auto it = tn.socks.find(s_sock); if (it == tn.socks.end()) { break; } if (it->second.rx.empty()) break; d = std::move(it->second.rx.front()); it->second.rx.pop_front(); }
                empfangen(d.vip, d.daten);
            }
            if (tn.zustand != 2) { std::lock_guard<std::mutex> l(s_m); if (s_zustand != 0) std::fprintf(stderr, "[lobby] connection to the server lost (lobby state %d)\n", s_zustand); s_zustand = 0; s_status = "Connection to the server lost"; s_mitglieder.clear(); continue; }
            const int64_t jetzt = ms();
            bool neu = false; std::string einst; bool host = false; uint32_t ses = 0; bool neuStart = false; int slot = 0, anzahl = 2;
            {
                std::lock_guard<std::mutex> l(s_m);
                // lobbies nobody announced for 4 s are gone
                for (auto it = s_lobbys.begin(); it != s_lobbys.end();) if (jetzt - it->second.zuletzt > 4000) it = s_lobbys.erase(it); else ++it;
                // Guest in the lobby or in a vote: the host sends the member list four times a second. Nothing for 8 s = the
                // host's game crashed or lost its connection without saying goodbye; before, the guest sat in a dead lobby.
                {
                    static int s_zVor = 0; static uint32_t s_sesVor = 0;
                    const bool gastInLobby = !s_istHost && (s_zustand == 3 || s_zustand == 8);
                    if (gastInLobby && (s_zVor != s_zustand || s_sesVor != s_session)) s_hostZuletzt = jetzt;   // just entered: give the host time
                    s_zVor = s_zustand; s_sesVor = s_session;
                    if (gastInLobby && jetzt - s_hostZuletzt > 8000)
                    { s_zustand = 2; s_session = 0; s_mitglieder.clear(); s_status = "The host disconnected"; std::fprintf(stderr, "[lobby] host silent for 8 s -> back to the browser\n"); }
                }
                if (s_istHost && s_zustand >= 3)
                {
                    if (jetzt - letzteAnsage > 1000 && s_zustand >= 3 && s_zustand <= 8)   // also during the match: browsers show it "In Game" (join for the next round)
                    {
                        letzteAnsage = jetzt; std::string p; putStr(p, meinName()); p.push_back(char(std::count_if(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &x) { return !x.zuschauer; }))); p.push_back(char(std::clamp(::ps2xGsBridgeOption(24, 0), 0, 99)));
                        p.push_back(char(s_modus)); p.push_back(char(s_modus == 0 ? s_koopLevel.load() : s_karte)); p.push_back(char(maxSpieler())); p.push_back(char(s_figur));   // co-op: the map byte carries the story level (browser list)
                        p.push_back(char(s_zustand >= 4 && s_zustand <= 7 ? 1 : 0));   // newer browsers: match running (older ones ignore the byte)
                        p.push_back(char(kBau)); p.push_back(char(kRegion));
                        senden(ts2netz::kBroadcast, P_ANNOUNCE, p);   // also when full: lists show "2/2" (launcher, browser)
                    }
                    // guests that went silent for 6 s are dropped
                    for (auto it = s_mitglieder.begin(); it != s_mitglieder.end();) { if (it->vip != tn.vip && jetzt - it->zuletzt > 6000) { chatDazu("*", it->name + " lost connection"); it = s_mitglieder.erase(it); } else ++it; }
                    if (jetzt - letzterStand > 250) { letzterStand = jetzt; const std::string p = mitgliederPaket(); for (auto &m : s_mitglieder) if (m.vip != tn.vip) senden(m.vip, P_STATE, p); }
                }
                // arcade plan progress: host's network game is open -> guests join; guest is in -> tell the host
                if (const int sg = ts2botmatch::g_planSignal.exchange(0); sg != 0)
                {
                    std::fprintf(stderr, "[lobby] plan signal %d (host %d, state %d)\n", sg, s_istHost ? 1 : 0, s_zustand);
                    if (sg == 1 && s_istHost) { for (int i = 0; i < 4; ++i) for (auto &m : s_mitglieder) if (m.vip != tn.vip) senden(m.vip, P_JETZT, ""); s_status = "Waiting for the players to join"; s_jetztOffen = true; }
                    if (sg == 2 && !s_istHost) { for (int i = 0; i < 3; ++i) senden(s_hostVip, P_IMSPIEL, ""); s_zustand = 7; s_status = "In the match"; }
                }
                if (s_istHost && s_zustand == 5 && jetzt - s_letzteWiederholung > 1000 && jetzt - s_arcadeAb < 120000)
                {
                    s_letzteWiederholung = jetzt;
                    if (!s_jetztOffen) { std::string p; putStr(p, s_einst); p.push_back(char(1)); for (auto &m : s_mitglieder) if (m.vip != tn.vip && !m.naechste) senden(m.vip, P_START, p); }
                    else for (auto &m : s_mitglieder) if (m.vip != tn.vip && !m.naechste && !s_imSpiel.count(m.vip)) senden(m.vip, P_JETZT, "");
                }
                if (s_istHost && s_zustand == 5 && !ts2botmatch::aktiv && !ts2direkt::laeuft.load() && ts2direkt::auftrag.load() == 0 && (ts2direkt::aus || ts2direkt::phase.load() == 0)) { s_zustand = 7; s_status = "In the match"; s_jetztOffen = false; }
                if (s_istHost && s_zustand == 5 && !ts2direkt::aus && ts2direkt::phase.load() == 2 && ts2direkt::auftrag.load() == 0)
                {
                    size_t gaeste = 0; for (auto &m : s_mitglieder) if (m.vip != tn.vip && !m.naechste && !m.zuschauer) ++gaeste;
                    if (s_raumAb == 0) s_raumAb = jetzt;
                    s_status = "Waiting for the players (" + std::to_string(s_imSpiel.size()) + "/" + std::to_string(gaeste) + " in)";
                    if (gaeste > 0 && s_imSpiel.size() >= gaeste) { ts2direkt::auftrag.store(3); s_status = "Everyone is in, starting"; }
                    else if (jetzt - s_raumAb > 45000)
                    {
                        for (auto &m : s_mitglieder) if (m.vip != tn.vip && !m.naechste && !m.zuschauer && !s_imSpiel.count(m.vip)) chatDazu("*", m.name + " could not join the match");
                        if (!s_imSpiel.empty()) { ts2direkt::auftrag.store(3); s_status = "Starting without the missing players"; }
                        else { ts2direkt::auftrag.store(9); }
                        std::fprintf(stderr, "[lobby] direct start: %zu of %zu players in after 45 s\n", s_imSpiel.size(), gaeste);
                    }
                }
                if (s_istHost && s_zustand == 8 && jetzt >= s_voteEnde)
                {
                    int n[3] = {}; for (auto &kv : s_stimmen) if (kv.second >= 0 && kv.second < 3) ++n[kv.second];
                    int best = 0; for (int i = 1; i < 3; ++i) if (n[i] > n[best]) best = i;
                    { const int alt = s_modus; s_modus = s_voteOpt[best][0]; if (s_modus != alt) optStandard(); } s_karte = s_voteOpt[best][1]; s_zustand = 3;
                    if (s_voteArt == 1)
                    {
                        // mode vote: new mode with its own settings, back to the lobby, everybody confirms again
                        for (auto &m : s_mitglieder) if (m.vip != tn.vip) m.bereit = false;
                        s_status = std::string("Mode: ") + kAModi[s_modus]; chatDazu("*", std::string("Vote: ") + kAModi[s_modus]);
                        std::fprintf(stderr, "[lobby] mode vote: %s wins (%d votes)\n", kAModi[s_modus], n[best]);
                    }
                    else
                    {
                    std::fprintf(stderr, "[lobby] map vote: option %d wins (%d votes)\n", best + 1, n[best]);
                    // the winning map goes out right now: the start follows at once, and guests used to keep the old map picture
                    { const std::string p = mitgliederPaket(); for (int k = 0; k < 2; ++k) for (auto &m : s_mitglieder) if (m.vip != tn.vip) senden(m.vip, P_STATE, p); }
                    neuStart = true;
                    }
                }
                if (!s_istHost && s_zustand >= 3 && jetzt - letzterStand > 1000)
                {
                    letzterStand = jetzt; std::string p; putStr(p, meinName()); p.push_back(char(std::clamp(::ps2xGsBridgeOption(24, 0), 0, 99))); p.push_back(char(s_figur)); p.push_back(char(s_zuschauen ? 1 : 0)); p.push_back(char(kBau)); p.push_back(char(kRegion)); senden(s_hostVip, P_JOIN, p);   // keep-alive
                }
                if (jetzt - letzterPing > 1000)
                {
                    letzterPing = jetzt; std::string p(8, '\0'); std::memcpy(p.data(), &jetzt, 8);
                    if (s_zustand == 3) { for (auto &m : s_mitglieder) if (m.vip != tn.vip) senden(m.vip, P_PING, p); }
                    else for (auto &kv : s_lobbys) senden(kv.second.vip, P_PING, p);
                }
                if (s_zustand == 4)
                {
                    if (s_istHost && jetzt - letzterStartSend > 300) { letzterStartSend = jetzt; std::string p; putLang(p, s_einst); p.push_back(char(0)); for (auto &m : s_mitglieder) if (m.vip != tn.vip) senden(m.vip, P_START, p); }
                    if (jetzt >= s_startAb)
                    {
                        neu = true; einst = s_einst; host = s_istHost; ses = s_session;
                        // player slot = place in the host's member list (host first), story co-op for up to 4 PCs
                        anzahl = std::clamp(int(s_mitglieder.size()), 2, 4); slot = host ? 0 : 1;
                        for (size_t i = 0; i < s_mitglieder.size(); ++i) if (s_mitglieder[i].vip == tn.vip) { slot = int(i); break; }
                        if (slot >= anzahl) slot = anzahl - 1;
                    }
                }
            }
            if (neuStart) befehl("start!");
            if (jetzt - letzteMeldung > 200) { letzteMeldung = jetzt; zustandMelden(); }
            if (neu) neustart(host, ses, einst, slot, anzahl);
        }
    }

    void start()
    {
        static bool s_laeuft = false; if (s_laeuft) return; s_laeuft = true;
        std::thread(lauf).detach();
    }
    // open the full-screen lobby of the bridge (Online+ menu item); online right away
    void zeigen() { befehl("connect"); }   // the game's own lobby screen shows everything (no bridge drawing)
    // ---- the lobby screen built from the game's own menu parts (Online+ -> Co-op Lobby) ----
    // left box: info rows, the real map card (picture from the game's level card table), actions; right box: roster
    static std::vector<std::pair<int, std::string>> s_aktionen;   // action number -> command, in row order (filled by links())
    int struktur()
    {
        std::lock_guard<std::mutex> l(s_m);
        const int klasse = s_zustand <= 2 ? 0 : s_zustand == 8 ? 2 : 1;
        int n = 0; if (klasse == 0) { const int64_t jetzt = ms(); for (auto &kv : s_lobbys) if (jetzt - kv.second.zuletzt < 4000) ++n; }
        (void)klasse; (void)n;
        return 1;   // fixed set of rows: the screen is never rebuilt, only its texts change
    }
    std::vector<LZ> links()
    {
        // always the same 10 rows (the screen is built once; rows change only their text): 3 info rows, the map card,
        // 6 action rows (blank ones do nothing)
        std::lock_guard<std::mutex> l(s_m);
        std::vector<std::string> inf; std::vector<std::pair<std::string, std::string>> akt; std::string karteText = "Online Lobby"; int karteBild = 17;
        auto ping = [](int p) { return p < 0 ? std::string("--") : std::to_string(p) + " ms"; };
        if (s_zustand <= 2)
        {
            // server browser (29 Nov, user: Black Ops style, everything in game): gateway, players online, games; Create Game,
            // the games to join (the table on the right shows them all), Refresh
            const int online = ts2netz::tunnel().onlineSpieler.load();
            inf.push_back(s_zustand == 2 ? "Gateway: " + ts2netz::tunnel().servername.substr(0, 18) : s_zustand == 1 ? "Connecting to the gateway ..." : "Offline");
            if (s_zustand <= 1) { inf.push_back("Story Co-op and Arcade online"); akt.push_back({s_zustand == 1 ? "Connecting ..." : "Go Online", "connect"}); }
            else
            {
                const int64_t jetzt = ms(); int n = 0, alle = 0;
                const bool koopL = ts2lobby::art.load() == 2;
                for (auto &kv : s_lobbys) if (jetzt - kv.second.zuletzt < 4000 && (kv.second.modus == 0) == koopL) ++alle;
                inf.push_back((online >= 0 ? std::to_string(online) + (online == 1 ? " Player Online" : " Players Online") : std::string("Players Online: ...")) + "   " + std::to_string(alle) + (alle == 1 ? " Game" : " Games"));
                akt.push_back({koopL ? "Create Co-op Game" : "Create Game", "create"});
                for (auto &kv : s_lobbys) { if (jetzt - kv.second.zuletzt >= 4000 || n >= 4 || (kv.second.modus == 0) != koopL) continue;
                    if (kv.second.max > 0 && kv.second.spieler >= kv.second.max)
                    {   // full: "Full" in the list; arcade games can be watched from the lobby (plays when a slot is free)
                        if (kv.second.modus != 0) { ++n; akt.push_back({"Spectate " + kv.second.host.substr(0, 12), "spectate " + std::to_string(kv.first)}); }
                        continue;
                    }
                    ++n;
                    akt.push_back({std::string(kv.second.bau < kBau ? "Old version: " : kv.second.bau > kBau ? "Update to join: " : (!regionEgal() && kv.second.modus == 0 && kv.second.region != 0 && kv.second.region != kRegion) ? (kv.second.region == 2 ? "PAL co-op: " : "USA co-op: ") : kv.second.status ? "Join (next round) " : "Join ") + kv.second.host.substr(0, 12), "join " + std::to_string(kv.first)}); }
                akt.push_back({"Refresh", "refresh"});
            }
        }
        else
        {
            std::string leiter = "-"; int bereit = 0; for (auto &m : s_mitglieder) { if (m.vip == s_hostVip) leiter = m.name; bereit += m.bereit ? 1 : 0; }
            inf.push_back(leiter.substr(0, 14) + "'s Lobby");
            if (s_zustand == 4) inf.push_back("Starting in " + std::to_string(std::max<int64_t>(0, (s_startAb - ms() + 999) / 1000)) + " ...");
            else if (s_zustand == 8) inf.push_back("Map vote  " + std::to_string(std::max<int64_t>(0, (s_voteEnde - ms() + 999) / 1000)));
            else if (s_zustand >= 5) inf.push_back(s_zustand == 7 ? "Match running" : "Setting up the match ...");
            else { const int sp = int(std::count_if(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &x) { return !x.zuschauer; })); inf.push_back("Ready " + std::to_string(bereit) + "/" + std::to_string(sp) + "     Players " + std::to_string(sp) + "/" + std::to_string(maxSpieler())); }
            inf.push_back(s_modus == 0 ? "Story Co-op" : std::string("Arcade Online - ") + kAModi[s_modus]);
            karteText = s_modus == 0 ? "Story Co-op" : kKarten[s_karte]; karteBild = s_modus == 0 ? 17 : kKartenBild[s_karte];
            if (s_zustand == 8)
            {
                int n[3] = {}; if (s_istHost) { for (auto &kv : s_stimmen) if (kv.second >= 0 && kv.second < 3) ++n[kv.second]; } else for (int i = 0; i < 3; ++i) n[i] = s_voteN[i];
                for (int i = 0; i < 3; ++i) akt.push_back({std::string(s_meineStimme == i ? "> " : "") + (s_voteArt == 1 ? kAModi[s_voteOpt[i][0]] : kKarten[s_voteOpt[i][1]]) + "  (" + std::to_string(n[i]) + ")", "vote " + std::to_string(i)});
            }
            else if (s_zustand == 3)
            {
                bool ichBereit = false; for (auto &m : s_mitglieder) if (m.vip == ts2netz::tunnel().vip) ichBereit = m.bereit;
                if (s_modus == 0 || !s_istHost) s_optSeite = 0;
                if (s_optSeite > 0)
                {
                    // match settings pages (host): 5 settings per page, X changes the value; the last row turns the page
                    std::vector<std::pair<std::string, std::string>> alle;
                    alle.push_back({std::string("Map Vote: ") + (s_vote ? "On" : "Off"), "votetoggle"});
                    alle.push_back({"Vote on Game Mode", "modevote"});
                    for (const auto &kv : modusOpt()) if (const OptDef *d = optDef(kv.first)) alle.push_back({std::string(d->name) + ": " + optText(kv.first), "opt " + std::to_string(kv.first)});
                    for (const auto &m : s_mitglieder) if (m.vip != ts2netz::tunnel().vip) alle.push_back({"Remove " + m.name.substr(0, 12), "kick " + std::to_string(m.vip)});   // host: kick
                    // 4 settings per page, then "More Settings" (next page, wraps) and "Back to Lobby" on every page (29 Nov, user:
                    // getting back meant clicking through every page)
                    const int seiten = (int(alle.size()) + 3) / 4; if (s_optSeite > seiten) s_optSeite = seiten;
                    for (int i = (s_optSeite - 1) * 4; i < s_optSeite * 4; ++i) { if (i < int(alle.size())) akt.push_back(alle[size_t(i)]); else akt.push_back({" ", ""}); }
                    if (seiten > 1) akt.push_back({"More Settings (" + std::to_string(s_optSeite) + "/" + std::to_string(seiten) + ")", "optweiter"}); else akt.push_back({" ", ""});
                    akt.push_back({"Back to Lobby", "optzurueck"});
                }
                else
                {
                    if (s_istHost && s_modus == 0) { akt.push_back({"Start Co-op", "start"}); akt.push_back({std::string("Level: ") + kKoopLevel[s_koopLevel.load()], "klevel"}); akt.push_back({std::string("Difficulty: ") + kKoopStufe[s_koopStufe.load()], "kstufe"}); }
                    else if (s_istHost) { akt.push_back({"Start Match", "start"}); akt.push_back({std::string("Mode: ") + kAModi[s_modus], "mode"}); if (s_modus != 0) { akt.push_back({std::string("Map: ") + kKarten[s_karte], "map"}); akt.push_back({"Match Settings", "optseite"}); } }
                    else if (meinZuschauer()) akt.push_back({"Watching: you play", ""}), akt.push_back({"when a slot is free", ""});
                    else akt.push_back({ichBereit ? "Not Ready" : "Ready", ichBereit ? "ready 0" : "ready 1"});
                    if (s_modus == 0 && !s_istHost) { akt.push_back({std::string("Level: ") + kKoopLevel[s_koopLevel.load()], ""}); akt.push_back({std::string("Difficulty: ") + kKoopStufe[s_koopStufe.load()], ""}); }
                    if (s_modus != 0) akt.push_back({std::string("Character: ") + figurName(s_figur), "figurwahl"});   // the story has its own two heroes
                    akt.push_back({"Leave Lobby", "leave"});
                }
            }
            else if (s_zustand >= 5 && s_zustand <= 7)
            {   // match is being set up / running: the menu panel shows what was decided instead of staying empty
                akt.push_back({s_zustand == 7 ? "Match running" : "Get ready ...", ""});
                akt.push_back({std::string("Mode: ") + (s_modus == 0 ? std::string("Story Co-op") : std::string(kAModi[s_modus])), ""});
                if (s_modus == 0) akt.push_back({std::string(kKoopLevel[s_koopLevel.load()]) + ", " + kKoopStufe[s_koopStufe.load()], ""});
                if (s_modus != 0) { akt.push_back({std::string("Map: ") + kKarten[s_karte], ""}); akt.push_back({std::string("Character: ") + figurName(s_figur), ""}); }
            }
        }
        (void)karteText; (void)karteBild;
        std::vector<LZ> z;
        s_titel = s_zustand <= 2 ? std::string(ts2lobby::art.load() == 2 ? "Co-op Story" : "Server Browser") : (inf.empty() ? std::string("Online Lobby") : inf[0]).substr(0, 30);   // banner subtitle (Halo: whose lobby)
        s_aktionen.clear();
        for (int i = 0; i < 6; ++i)
        {
            if (i < int(akt.size())) { z.push_back({akt[size_t(i)].first.substr(0, 40), 1, i}); s_aktionen.push_back({i, akt[size_t(i)].second}); }
            else z.push_back({" ", 3, i});   // blank row
        }
        return z;
    }
    std::string titel() { std::lock_guard<std::mutex> l(s_m); return s_titel; }
    // the main rules in one short line (map panel, for everybody)
    std::string regeln()
    {
        std::lock_guard<std::mutex> l(s_m);
        if (s_zustand <= 2 || s_modus == 0) return "";
        std::string t; auto dazu = [&](const std::string &x) { if (!t.empty()) t += "   "; t += x; };
        for (const auto &kv : modusOpt())
        {
            const int id = kv.first; if (s_opt[id] < 0) continue;
            if (id == 7) dazu(s_opt[id] == 0 ? "No score limit" : optText(id));
            else if (id == 6) dazu(s_opt[id] == 0 ? "No time limit" : optText(id));
            else if (id == 10) dazu(s_opt[id] == 10 ? "Lives off" : optText(id) + (s_opt[id] == 0 ? " life" : " lives"));
            else if (id == 9 && s_opt[id] == 1) dazu("One shot kill");
            else if (id == 15 && s_opt[id] != 0) dazu(optText(id));
        }
        return t;
    }
    // value the host's lobby wants for an option id of the game's Options screen, -1 = leave the game's value
    int optWert(int id)
    {
        std::lock_guard<std::mutex> l(s_m);
        if (!s_istHost || s_modus == 0 || s_zustand < 5 || s_zustand > 6 || id < 0 || id >= 32) return -1;
        bool drin = false; for (const auto &kv : modusOpt()) if (kv.first == id) drin = true;
        return drin ? s_opt[id] : -1;
    }
    std::vector<LZ> mitte()
    {
        std::lock_guard<std::mutex> l(s_m);
        std::string status; std::string karte = "Online Lobby"; int bild = -1;   // -1: not in a lobby, the panel shows the info lines
        if (s_zustand <= 2)
        {
            status = s_zustand == 2 ? "Gateway: " + ts2netz::tunnel().servername.substr(0, 16) : s_zustand == 1 ? "Connecting ..." : "Offline";
            if (s_zustand == 2 && (s_status.rfind("The host", 0) == 0 || s_status.rfind("The lobby is full", 0) == 0 || s_status.rfind("Update needed", 0) == 0 || s_status.rfind("No open games", 0) == 0 || s_status.rfind("Co-op host has", 0) == 0)) status = s_status.substr(0, 26);   // why the player is back in the list (removed, lobby closed, full)
        }
        else
        {
            int bereit = 0; for (auto &m : s_mitglieder) bereit += m.bereit ? 1 : 0;
            const std::string modus = s_modus == 0 ? std::string("Story Co-op") : std::string(kAModi[s_modus]);
            if (s_zustand == 4) status = "Starting in " + std::to_string(std::max<int64_t>(0, (s_startAb - ms() + 999) / 1000)) + " ...";
            else if (s_zustand == 8) status = std::string(s_voteArt == 1 ? "Mode vote  " : "Map vote  ") + std::to_string(std::max<int64_t>(0, (s_voteEnde - ms() + 999) / 1000)) + " s";
            else if (s_zustand >= 5) status = s_zustand == 7 ? "Match running" : "Setting up the match ...";
            else { status = "Ready " + std::to_string(bereit) + " / " + std::to_string(std::count_if(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &x) { return !x.zuschauer; })); (void)modus; }
            karte = s_modus == 0 ? "Story Co-op" : kKarten[s_karte]; bild = s_modus == 0 ? 17 : kKartenBild[s_karte];
            // during a map vote the card follows the option under the cursor (rows 0..2 of the left menu)
            const int zeile = s_cursorZeile.load();
            if (s_zustand == 8 && s_voteArt == 0 && zeile >= 0 && zeile < 3) { karte = kKarten[s_voteOpt[zeile][1]]; bild = kKartenBild[s_voteOpt[zeile][1]]; }
        }
        return {{status.substr(0, 34), 0, 0}, {karte, 2, bild}};
    }
    std::string kopfRechts()
    {
        std::lock_guard<std::mutex> l(s_m);
        if (s_zustand <= 1) return ts2lobby::art.load() == 2 ? "Co-op Story" : "Server Browser";
        if (s_zustand == 2) { const int64_t jetzt = ms(); int n = 0; const bool koopK = ts2lobby::art.load() == 2; for (auto &kv : s_lobbys) if (jetzt - kv.second.zuletzt < 4000 && (kv.second.modus == 0) == koopK) ++n;
            const int online = ts2netz::tunnel().onlineSpieler.load();
            int alt = 0; for (auto &kv : s_lobbys) if (jetzt - kv.second.zuletzt < 4000 && kv.second.bau != kBau) ++alt;
            return (online >= 0 ? std::to_string(online) + " Online   " : std::string()) + std::to_string(n) + (n == 1 ? " Game" : " Games") + (alt > 0 ? "   (" + std::to_string(alt) + " on another version)" : std::string()); }
        const int zu = int(std::count_if(s_mitglieder.begin(), s_mitglieder.end(), [](const Mitglied &x) { return x.zuschauer; }));
        return "Players  " + std::to_string(int(s_mitglieder.size()) - zu) + " / " + std::to_string(maxSpieler()) + (zu > 0 ? "   +" + std::to_string(zu) + " watching" : std::string());
    }
    bool browserModus() { std::lock_guard<std::mutex> l(s_m); return s_zustand == 2; }
    void schnell() { s_schnellAb.store(ms()); }
    std::vector<BR> browser()
    {
        static const char *kKurz[] = {"Story", "1 on 1", "DM", "TDM", "CTB", "BagTag", "Elim", "Shrink", "Vampire", "Thief", "Flame", "Virus", "Regen", "Leech", "Zones", "Gladiat."};
        std::lock_guard<std::mutex> l(s_m);
        std::vector<BR> z; const int64_t jetzt = ms();
        const bool koopB = ts2lobby::art.load() == 2;
        std::vector<const Lobby *> v; for (auto &kv : s_lobbys) if (jetzt - kv.second.zuletzt < 4000 && (kv.second.modus == 0) == koopB) v.push_back(&kv.second);
        std::stable_sort(v.begin(), v.end(), [](const Lobby *a, const Lobby *b) { if (a->status != b->status) return a->status < b->status; return a->spieler > b->spieler; });
        for (const Lobby *lb : v)
        {
            BR e; e.session = lb->session; e.imSpiel = lb->status != 0;
            e.name = lb->host.substr(0, 13) + "'s Game";
            e.karte = lb->modus == 0 ? std::string(kKoopLevel[std::clamp(lb->karte, 0, 9)]) : std::string(kKarten[std::clamp(lb->karte, 0, kKartenN - 1)]).substr(0, 16);
            e.modus = lb->modus < 0 ? std::string("-") : kKurz[std::clamp(lb->modus, 0, 15)];
            e.spieler = std::to_string(lb->spieler) + " (" + std::to_string(lb->max > 0 ? lb->max : 8) + ")";
            e.ping = lb->ping < 0 ? std::string("--") : std::to_string(lb->ping);
            e.status = (lb->max > 0 && lb->spieler >= lb->max) ? "Full" : e.imSpiel ? "In Game" : "Lobby";
            z.push_back(e);
        }
        return z;
    }
    uint32_t browserSitzung(int zeile)
    {
        std::lock_guard<std::mutex> l(s_m);
        for (auto &a : s_aktionen) if (a.first == zeile && a.second.rfind("join ", 0) == 0) return uint32_t(std::strtoul(a.second.c_str() + 5, nullptr, 10));
        return 0;
    }
    std::vector<SP> spieler()
    {
        std::lock_guard<std::mutex> l(s_m);
        std::vector<SP> z;
        if (s_zustand <= 2)
        {
            // not in a lobby yet: the right panel is the lobby browser, one bar per open lobby
            const int64_t jetzt = ms();
            for (auto &kv : s_lobbys)
            {
                if (jetzt - kv.second.zuletzt >= 4000 || z.size() >= 8) continue;
                SP e; e.da = true; e.figur = -1; e.name = kv.second.host.substr(0, 12) + "'s Lobby";
                const Lobby &lb = kv.second; e.figur = lb.figur;
                e.status = std::to_string(lb.spieler) + (lb.max > 0 ? " / " + std::to_string(lb.max) : std::string(lb.spieler == 1 ? " player" : " players"));
                e.zweite = lb.modus < 0 ? (lb.ping < 0 ? std::string() : std::to_string(lb.ping) + " ms") : lb.modus == 0 ? std::string("Story Co-op   ") + kKoopLevel[std::clamp(lb.karte, 0, 9)] : std::string(kAModi[lb.modus]) + "   " + kKarten[lb.karte];

                z.push_back(e);
            }
            z.resize(8);
            return z;
        }
        const bool teams = s_modus == 3 || s_modus == 4;   // Team Deathmatch, Capture the Bag (index in kAModi): red / blue bars
        for (int i = 0; i < std::min(8, std::max(maxSpieler(), int(s_mitglieder.size()))); ++i)   // spectators get rows below the seats
        {
            SP s; s.offen = true;
            if (i < int(s_mitglieder.size()))
            {
                const Mitglied &m = s_mitglieder[size_t(i)];
                s.da = true; s.name = m.name.substr(0, 14); s.bereit = m.bereit; s.figur = m.figur; s.figurName = figurName(std::clamp(m.figur, 0, kFigurenN - 1)); if (s_modus == 0) { s.figur = i == 0 ? 0 : 1; s.figurName = kFiguren[s.figur]; }   // story co-op: player 1 is Cortez, player 2 Hart
                s.zweite = s.figurName + (m.level > 0 ? "    Level " + std::to_string(m.level) : std::string());
                if (m.ping >= 0 && m.vip != ts2netz::tunnel().vip) s.zweite += "    " + std::to_string(m.ping) + " ms";   // ping always visible (was only shown while not ready)
                s.team = teams ? 1 + (i % 2) : 0;
                s.status = m.vip == s_hostVip ? std::string("Host") : m.zuschauer ? std::string("Spectator") : m.naechste ? std::string("Next round") : m.bereit ? std::string("Ready") : std::string("Not ready");
            }
            z.push_back(s);
        }
        return z;
    }
    std::vector<std::string> rechts()
    {
        std::vector<std::string> z;
        z.resize(9, " ");
        return z;
    }
    void befehlExtern(const std::string &b) { befehl(b); }
    void cursorZeile(int z) { s_cursorZeile.store(z); }
    int meineFigurId() { int f; { std::lock_guard<std::mutex> l(s_m); f = s_figur; } return ts2fig::id(f); }
    int figurZeile() { std::lock_guard<std::mutex> l(s_m); for (auto &a : s_aktionen) if (a.second == "figurwahl") return a.first; return -1; }
    // scoreboard row of a lobby match: the lobby player who plays this character (only if exactly one does), ich = that is me
    std::string tafelName(const std::string &figur, bool &ich)
    {
        std::lock_guard<std::mutex> l(s_m);
        if (s_zustand < 5 || s_zustand > 7 || figur.empty()) return "";
        const Mitglied *einer = nullptr; int n = 0;
        for (const auto &m : s_mitglieder) if (figurName(m.figur) == figur) { einer = &m; ++n; }
        if (n != 1) return "";
        ich = einer->vip == ts2netz::tunnel().vip;
        return einer->name;
    }
    bool imMatch() { std::lock_guard<std::mutex> l(s_m); return s_zustand >= 5 && s_zustand <= 7 && s_modus != 0; }   // an arcade lobby match is being set up or runs
    // for the Online+ scoreboard (bridge text 6): "mode\tmap\trules\tlobby" while a lobby match runs, else empty
    std::string matchInfo()
    {
        std::string kopf;
        { std::lock_guard<std::mutex> l(s_m); if (s_zustand < 5 || s_zustand > 7 || s_modus == 0) return ""; kopf = std::string(kAModi[s_modus]) + "\t" + kKarten[s_karte]; }
        return kopf + "\t" + regeln() + "\t" + titel();
    }
    std::vector<std::string> ladeZeilen()
    {
        std::lock_guard<std::mutex> l(s_m);
        const size_t n = s_mitglieder.size();
        return {"Setting up the match", s_modus == 0 ? std::string("Story Co-op") : std::string(kAModi[s_modus]) + " on " + kKarten[s_karte],
                std::to_string(n) + (n == 1 ? " player" : " players")};
    }
    int ladeBild() { std::lock_guard<std::mutex> l(s_m); return s_modus == 0 ? -1 : kKartenBild[s_karte]; }
    int aktion5(int nr)
    {
        // the X that opened the screen (a player's press or a menu walk's last step) must not also pick its first row
        // (j2080: the launcher's walk into the Server Browser created a game right away)
        if (g_ps2xInputTick.load(std::memory_order_relaxed) < g_lobbyOffenAb.load() + 20u) { std::fprintf(stderr, "[lobby] screen action %d ignored (screen just opened)\n", nr); return 0; }
        std::string cmd;
        { std::lock_guard<std::mutex> l(s_m); for (auto &a : s_aktionen) if (a.first == nr) cmd = a.second; }
        std::fprintf(stderr, "[lobby] screen action %d: %s\n", nr, cmd.c_str());
        if (cmd == "figurwahl") return 1;   // the caller opens the game's Select Character screen
        if (!cmd.empty()) befehl(cmd);
        return 0;
    }
    // The native lobby page in the game's own menus (Online+ edition, built like the server browser): 8 rows.
    std::vector<std::string> zeilen()
    {
        std::vector<std::string> z;
        std::lock_guard<std::mutex> l(s_m);
        auto ping = [](int p) { return p < 0 ? std::string("--") : std::to_string(p) + "ms"; };
        if (s_zustand <= 1)
        {
            z = {s_zustand == 1 ? "Connecting ..." : "Go Online", s_status.empty() ? (ts2lobby::art.load() == 2 ? "Story co-op online" : "Multiplayer online") : s_status.substr(0, 30), " ", "P1 = Cortez, P2 = Hart", "No port forwarding", " ", " ", "Back"};
        }
        else if (s_zustand == 2)
        {
            const bool koop = ts2lobby::art.load() == 2;
            z.push_back(koop ? "Create Co-op Lobby" : "Create Match Lobby");
            const int64_t jetzt = ms(); int n = 0;
            for (auto &kv : s_lobbys) { if (jetzt - kv.second.zuletzt >= 4000 || n >= 5 || (kv.second.modus == 0) != koop) continue; ++n;
                z.push_back(kv.second.host.substr(0, 14) + "  " + std::to_string(kv.second.spieler) + "/2  " + ping(kv.second.ping)); }
            if (n == 0) z.push_back("No open lobby yet");
            while (z.size() < 6) z.push_back(" ");
            z.push_back(koop ? "Co-op Story only" : "Arcade modes"); z.push_back("Back");
        }
        else
        {
            const Mitglied *p1 = nullptr, *p2 = nullptr;
            for (auto &m : s_mitglieder) { if (m.vip == s_hostVip) p1 = &m; else if (!p2) p2 = &m; }
            auto zeile = [&](const char *nr, const Mitglied *m) {
                if (!m) return std::string(nr) + "  waiting for player ...";
                return std::string(nr) + "  " + m->name.substr(0, 12) + "  " + (m->vip == s_hostVip ? std::string("Host") : ping(m->ping)) + "  " + (m->bereit ? "READY" : "-"); };
            z.push_back(zeile("P1", p1)); z.push_back(zeile("P2", p2));
            if (s_mitglieder.size() > 2) z.back() += "  +" + std::to_string(s_mitglieder.size() - 2);
            if (s_zustand == 4) z.push_back("Starting in " + std::to_string(std::max<int64_t>(0, (s_startAb - ms() + 999) / 1000)) + " ...");
            else if (!s_chat.empty()) { const auto &c = s_chat.back(); z.push_back((c.name == "*" ? c.text : c.name + ": " + c.text).substr(0, 30)); }
            else z.push_back(" ");
            // short status for the native box (the overlay shows the long one)
            std::string kurz = s_status;
            if (kurz == "Player 2 joined, waiting for ready") kurz = "Waiting for Ready";
            else if (kurz == "Everyone is ready, start the co-op!") kurz = "All ready - start!";
            else if (kurz == "In the lobby, press Ready when you are set") kurz = "Press Ready when set";
            else if (kurz == "Lobby open, waiting for player 2") kurz = "Waiting for player 2";
            z.push_back(kurz.substr(0, 30).empty() ? " " : kurz.substr(0, 30));
            z.push_back(std::string("Mode: ") + kAModi[s_modus]);
            bool ichBereit = false; for (auto &m : s_mitglieder) if (m.vip == ts2netz::tunnel().vip) ichBereit = m.bereit;
            if (s_zustand >= 5) z.push_back(s_zustand == 7 ? "Match running" : "Setting up ...");
            else z.push_back(s_istHost ? (s_modus == 0 ? "Start Co-op" : "Start Match") : (ichBereit ? "Not Ready" : "Ready"));
            z.push_back(s_modus == 0 ? std::string(" ") : std::string("Map: ") + kKarten[s_karte]);
            z.push_back("Leave Lobby");
        }
        while (z.size() < 8) z.push_back(" ");
        z.resize(8);
        return z;
    }
    // right panel of the native lobby (Halo/MW2 style preview): mode, players, server, ping - 7 rows
    std::vector<std::string> vorschau()
    {
        std::lock_guard<std::mutex> l(s_m);
        std::vector<std::string> z;
        auto ping = [](int p) { return p < 0 ? std::string("--") : std::to_string(p) + " ms"; };
        std::string kopf = kAModi[s_modus]; for (char &ch : kopf) ch = char(std::toupper(static_cast<unsigned char>(ch)));
        z.push_back(kopf);
        if (s_zustand >= 3)
        {
            int pg = -1; for (auto &m : s_mitglieder) if (m.vip != s_hostVip) pg = m.ping;
            z.push_back("Players " + std::to_string(s_mitglieder.size()) + "/" + std::to_string(maxSpieler()));
            z.push_back(s_modus == 0 ? "Cortez + Hart" : std::string(kKarten[s_karte]));
            z.push_back(s_modus == 0 ? "All missions" : "Up to 8 players");
            z.push_back(s_istHost ? "Host: you" : "Host: " + (s_mitglieder.empty() ? std::string("-") : s_mitglieder.front().name.substr(0, 10)));
            z.push_back("Ping " + ping(pg));
            z.push_back(s_zustand == 4 ? "Starting ..." : s_modus == 0 ? "Mission: in game" : " ");
        }
        else
        {
            const std::string sv = ts2netz::tunnel().servername;
            z.push_back(s_zustand == 2 ? sv.substr(0, 14) : "Offline");
            z.push_back(std::to_string(s_lobbys.size()) + " lobbies");
            z.push_back("Co-op + Arcade");
            z.push_back("Own PC each");
            z.push_back("No port setup");
            z.push_back(" ");
        }
        z.resize(7, " ");
        return z;
    }
    // a row was chosen; true = leave the page (Back)
    bool aktion(int i)
    {
        int zz; bool host; std::vector<uint32_t> sessions; bool ichBereit = false;
        {
            std::lock_guard<std::mutex> l(s_m); zz = s_zustand; host = s_istHost;
            const bool koop = ts2lobby::art.load() == 2;
            const int64_t jetzt = ms(); for (auto &kv : s_lobbys) if (jetzt - kv.second.zuletzt < 4000 && sessions.size() < 5 && (kv.second.modus == 0) == koop) sessions.push_back(kv.first);
            for (auto &m : s_mitglieder) if (m.vip == ts2netz::tunnel().vip) ichBereit = m.bereit;
        }
        std::fprintf(stderr, "[lobby] page row %d (state %d)\n", i, zz);
        if (zz <= 1) { if (i == 0) befehl("connect"); return i == 7; }
        if (zz == 2)
        {
            if (i == 0) befehl("create");
            else if (i >= 1 && i <= 5 && size_t(i - 1) < sessions.size()) befehl("join " + std::to_string(sessions[size_t(i - 1)]));
            return i == 7;
        }
        if (zz == 3)
        {
            if (i == 5) befehl(host ? "start" : (ichBereit ? "ready 0" : "ready 1"));
            if (i == 4 && host && ts2lobby::art.load() != 2) befehl("mode");
            if (i == 6 && host) befehl("map");
            if (i == 7) befehl("leave");
        }
        return false;
    }
#else
    void start() {}
    std::vector<std::string> zeilen() { return std::vector<std::string>(8, " "); }
    std::vector<std::string> vorschau() { return std::vector<std::string>(7, " "); }
    void zeigen() {}
    std::vector<SP> spieler() { return {}; }
    std::string kopfRechts() { return ""; }
    std::vector<BR> browser() { return {}; } bool browserModus() { return false; } uint32_t browserSitzung(int) { return 0; } void schnell() {}
    std::vector<LZ> links() { return {}; } std::vector<LZ> mitte() { return {}; } std::string titel() { return "Online Lobby"; } std::string regeln() { return ""; } std::string matchInfo() { return ""; } bool imMatch() { return false; } std::string tafelName(const std::string &, bool &) { return ""; } int optWert(int) { return -1; } std::vector<std::string> rechts() { return {}; } int struktur() { return 0; } int aktion5(int) { return 0; } void befehlExtern(const std::string &) {} std::vector<std::string> ladeZeilen() { return {}; } int ladeBild() { return -1; } void cursorZeile(int) {} int figurZeile() { return -1; } int meineFigurId() { return -1; }
    bool aktion(int) { return false; }
#endif
}

// ---- Online co-op: lockstep netplay (research, 27 Nov) ----
// Every PC runs the whole game. Per VBlank only the controller inputs go over the network; the game advances a frame only
// when the inputs of all players for that frame are there, so every PC computes exactly the same game (needs the
// deterministic runtime, PS2X_DETERMINISTIC=1, set automatically). Each player plays on his own port: host = player 1,
// guest = player 2, like two controllers on one PS2 (story co-op, arcade split screen, MapMaker co-op, challenges).
//   TS2_NETPLAY=host:<port>            wait for the guest on UDP <port>
//   TS2_NETPLAY=join:<address>:<port>  connect to the host
//   TS2_NETPLAY=vhost / vjoin          the same through the online server's tunnel (virtual LAN, no port forwarding):
//                                      both sides find each other by TS2_NETPLAY_SESSION (number from the lobby)
//   TS2_NETPLAY_DELAY=<frames>         input delay (default 3 = 50 ms, hides the network round trip)
// Packet (UDP): "T2NP", u8 type, u8 player, u16 reserved, u32 first tick, u8 count, then count x {u16 buttons, u8 axes[4]};
// type 1 = inputs (the last 8 frames, repeated against packet loss), type 2 = state hash {u32 tick, u32 hash}.
// Both start with the same boot: the first VBlank waits until the other side is there.
namespace ts2netplay
{
#if TS2_NETZ_SOCKETS
    struct Eingabe { uint16_t knoepfe = 0; uint8_t achsen[4] = {0x80, 0x80, 0x80, 0x80}; bool da = false; };
    constexpr uint32_t kRing = 1024;
    constexpr int kMax = 4;   // up to 4 PCs (story co-op for 4: title "4 Players", one player per PC)
    static Eingabe s_ein[kMax][kRing];
    static int s_sock = -1, s_ich = 0, s_delay = 3, s_n = 2;
    static sockaddr_in s_peer{}; static bool s_peerDa = false;
    static uint64_t s_hashTick[kMax] = {0, 0, 0, 0}; static uint32_t s_hash[kMax] = {0, 0, 0, 0};
    static Eingabe &ein(int sp, uint64_t t) { return s_ein[sp][t % kRing]; }
    static bool s_aktiv = false;
    bool aktiv() { return s_aktiv; }
    int ich() { return s_ich; }
    int anzahl() { return s_aktiv ? s_n : 0; }
    // Co-op autopilot (TS2_KOOP_AUTOPILOT="tick:key[*hold],..."): after the restart from the lobby the boot menus
    // (title "2 Players", both profiles) are pressed automatically for this PC's player, same keys as the test scripts.
    // Every PC only scripts its own player, so it goes through the normal input exchange like real presses.
    struct AutoEv { uint64_t t, halt; uint16_t knopf; int achse; uint8_t wert; };
    static std::vector<AutoEv> s_auto; static uint64_t s_autoEnde = 0;
    static void autoLesen()
    {
        const char *e = std::getenv("TS2_KOOP_AUTOPILOT"); if (!e || !*e) return;
        static const struct { const char *n; uint16_t bit; } kK[] = {{"select", 1u << 0}, {"start", 1u << 3}, {"up", 1u << 4}, {"right", 1u << 5}, {"down", 1u << 6}, {"left", 1u << 7},
            {"l2", 1u << 8}, {"r2", 1u << 9}, {"l1", 1u << 10}, {"r1", 1u << 11}, {"t", 1u << 12}, {"o", 1u << 13}, {"x", 1u << 14}, {"s", 1u << 15}};
        std::string all(e); size_t at = 0;
        while (at < all.size())
        {
            const size_t c = all.find(',', at); const std::string it = all.substr(at, c == std::string::npos ? std::string::npos : c - at); at = c == std::string::npos ? all.size() : c + 1;
            const size_t k = it.find(':'); if (k == std::string::npos) continue;
            AutoEv ev{std::strtoull(it.c_str(), nullptr, 10), 8, 0, -1, 0x80};
            std::string key = it.substr(k + 1); if (const size_t st = key.find('*'); st != std::string::npos) { ev.halt = std::strtoull(key.c_str() + st + 1, nullptr, 10); key = key.substr(0, st); }
            if (key == "lup") { ev.achse = 1; ev.wert = 0; } else if (key == "ldown") { ev.achse = 1; ev.wert = 0xFF; } else if (key == "lleft") { ev.achse = 0; ev.wert = 0; } else if (key == "lright") { ev.achse = 0; ev.wert = 0xFF; }
            for (const auto &kk : kK) if (key == kk.n) ev.knopf = kk.bit;
            s_auto.push_back(ev); s_autoEnde = std::max(s_autoEnde, ev.t + ev.halt + 1);
        }
        std::fprintf(stderr, "[netplay] co-op autopilot: %zu steps until tick %llu\n", s_auto.size(), (unsigned long long)s_autoEnde);
    }
    // tunnel mode: packets go through ts2netz::tunnel() to the partner's virtual IP, port kPort
    constexpr uint16_t kPort = 27811;
    static bool s_tunnel = false; static int s_tSock = 0; static uint32_t s_session = 0;
    static uint32_t s_vip[kMax] = {0, 0, 0, 0}; static bool s_da[kMax] = {false, false, false, false};   // tunnel: the other PCs by player slot
    static bool alleDa() { for (int k = 0; k < s_n; ++k) if (k != s_ich && !s_da[k]) return false; return true; }
    static void hallo()
    {
        if (!s_tunnel) return;
        uint8_t b[16]; std::memcpy(b, "T2NP", 4); b[4] = 3; b[5] = uint8_t(s_ich); b[6] = b[7] = 0; std::memcpy(b + 8, &s_session, 4); std::memset(b + 12, 0, 4);
        if (!alleDa()) ts2netz::tunnel().datagramm(kPort, ts2netz::kBroadcast, kPort, b, 16);   // until every other PC is known
        for (int k = 0; k < s_n; ++k) if (k != s_ich && s_da[k]) ts2netz::tunnel().datagramm(kPort, s_vip[k], kPort, b, 16);
    }

    static void sende(const uint8_t *b, size_t n)
    {
        if (s_tunnel) { for (int k = 0; k < s_n; ++k) if (k != s_ich && s_da[k]) ts2netz::tunnel().datagramm(kPort, s_vip[k], kPort, b, n); return; }
        if (s_sock < 0 || !s_peerDa) return;
        ::sendto(s_sock, reinterpret_cast<const char *>(b), int(n), 0, reinterpret_cast<const sockaddr *>(&s_peer), sizeof(s_peer));
    }
    static void sendeEingaben(uint64_t bis)
    {
        uint8_t b[16 + 8 * 6]; std::memcpy(b, "T2NP", 4); b[4] = 1; b[5] = uint8_t(s_ich); b[6] = b[7] = 0;
        const uint64_t von = bis >= 7 ? bis - 7 : 0; const uint32_t v32 = uint32_t(von); std::memcpy(b + 8, &v32, 4);
        uint8_t n = 0; size_t o = 13;
        for (uint64_t t = von; t <= bis; ++t, ++n) { const Eingabe &e = ein(s_ich, t); std::memcpy(b + o, &e.knoepfe, 2); std::memcpy(b + o + 2, e.achsen, 4); o += 6; }
        b[12] = n; sende(b, o);
    }
    static void empfange()
    {
        for (;;)
        {
            uint8_t b[512]; int n = 0; sockaddr_in von{}; uint32_t vonVip = 0;
            if (s_tunnel)
            {
                auto &tn = ts2netz::tunnel(); std::lock_guard<std::mutex> l(tn.m);
                auto it = tn.socks.find(s_tSock); if (it == tn.socks.end() || it->second.rx.empty()) return;
                const ts2netz::Datagramm d = std::move(it->second.rx.front()); it->second.rx.pop_front();
                n = int(std::min<size_t>(d.daten.size(), sizeof(b))); std::memcpy(b, d.daten.data(), size_t(n)); vonVip = d.vip;
            }
            else
            {
                socklen_t vl = sizeof(von);
                n = int(::recvfrom(s_sock, reinterpret_cast<char *>(b), sizeof(b), 0, reinterpret_cast<sockaddr *>(&von), &vl));
            }
            if (n < 13 || std::memcmp(b, "T2NP", 4) != 0) { if (s_tunnel) continue; return; }
            const int sp = b[5] & 3; if (sp == s_ich || sp >= s_n) continue;
            if (s_tunnel)
            {
                uint32_t ses = 0; if (n >= 12) std::memcpy(&ses, b + 8, 4);
                if (b[4] == 3) { if (ses != s_session) continue; if (!s_da[sp]) { s_vip[sp] = vonVip; s_da[sp] = true; std::fprintf(stderr, "[netplay] player %d connected through the server\n", sp + 1); hallo(); } continue; }
                if (!s_da[sp] || vonVip != s_vip[sp]) continue;
            }
            else if (!s_peerDa) { s_peer = von; s_peerDa = true; std::fprintf(stderr, "[netplay] player %d connected\n", 2 - s_ich); }
            if (b[4] == 1)
            {
                uint32_t v32; std::memcpy(&v32, b + 8, 4); const int k = b[12];
                for (int i = 0; i < k && 13 + 6 * i + 6 <= n; ++i)
                {
                    Eingabe &e = ein(sp, uint64_t(v32) + uint64_t(i));
                    std::memcpy(&e.knoepfe, b + 13 + 6 * i, 2); std::memcpy(e.achsen, b + 13 + 6 * i + 2, 4); e.da = true;
                }
            }
            else if (b[4] == 2 && n >= 16) { uint32_t tk, h; std::memcpy(&tk, b + 8, 4); std::memcpy(&h, b + 12, 4); s_hashTick[sp] = tk; s_hash[sp] = h; }
        }
    }
    void start()
    {
        const char *e = std::getenv("TS2_NETPLAY");
        if (!e || !*e || !ts2netz::netzStart()) return;
        const std::string a(e);
        if (const char *d = std::getenv("TS2_NETPLAY_DELAY"); d && *d) s_delay = std::clamp(std::atoi(d), 1, 30);
        autoLesen();
        if (a == "vhost" || a.rfind("vjoin", 0) == 0)
        {
            // vhost = player 1, vjoin = player 2, vjoin:<k> = player k + 1; TS2_NETPLAY_N = number of PCs (2..4)
            s_ich = a == "vhost" ? 0 : (a.size() > 6 && a[5] == ':' ? std::clamp(std::atoi(a.c_str() + 6), 1, kMax - 1) : 1); s_tunnel = true;
            if (const char *nn = std::getenv("TS2_NETPLAY_N"); nn && *nn) s_n = std::clamp(std::atoi(nn), 2, kMax);
            if (s_ich >= s_n) s_n = s_ich + 1;
            if (const char *z = std::getenv("TS2_NETPLAY_SESSION"); z && *z) s_session = uint32_t(std::strtoul(z, nullptr, 10));
            auto &tn = ts2netz::tunnel();
            if (!tn.online(20000)) { std::fprintf(stderr, "[netplay] online server not reachable\n"); return; }
            { std::lock_guard<std::mutex> l(tn.m); s_tSock = 0x4E50; ts2netz::Sock so; so.typ = 1; so.lport = kPort; tn.socks[s_tSock] = so; }
            std::fprintf(stderr, "[netplay] %s through the server as player %d of %d (session %u, input delay %d frames)\n", s_ich ? "joining" : "hosting", s_ich + 1, s_n, s_session, s_delay);
            for (int t = 0; t < s_delay; ++t) for (int k = 0; k < s_n; ++k) ein(k, uint64_t(t)).da = true;
            s_aktiv = true;
            return;
        }
        s_sock = int(::socket(AF_INET, SOCK_DGRAM, 0));
        if (s_sock < 0) { std::fprintf(stderr, "[netplay] no socket\n"); return; }
        ts2netz::nichtBlockierend(s_sock);
        if (a.rfind("host:", 0) == 0)
        {
            s_ich = 0;
            sockaddr_in me{}; me.sin_family = AF_INET; me.sin_addr.s_addr = htonl(INADDR_ANY); me.sin_port = htons(uint16_t(std::atoi(a.c_str() + 5)));
            if (::bind(s_sock, reinterpret_cast<sockaddr *>(&me), sizeof(me)) != 0) { std::fprintf(stderr, "[netplay] port %s busy\n", a.c_str() + 5); return; }
            std::fprintf(stderr, "[netplay] host on UDP %s, waiting for player 2 (input delay %d frames)\n", a.c_str() + 5, s_delay);
        }
        else if (a.rfind("join:", 0) == 0)
        {
            s_ich = 1;
            const std::string rest = a.substr(5); const size_t c = rest.rfind(':');
            const std::string host = rest.substr(0, c); const int port = c == std::string::npos ? 27800 : std::atoi(rest.c_str() + c + 1);
            addrinfo hint{}, *res = nullptr; hint.ai_family = AF_INET; hint.ai_socktype = SOCK_DGRAM;
            if (::getaddrinfo(host.c_str(), nullptr, &hint, &res) != 0 || !res) { std::fprintf(stderr, "[netplay] host %s not found\n", host.c_str()); return; }
            s_peer = *reinterpret_cast<sockaddr_in *>(res->ai_addr); s_peer.sin_port = htons(uint16_t(port)); s_peerDa = true; ::freeaddrinfo(res);
            std::fprintf(stderr, "[netplay] joining %s:%d as player 2 (input delay %d frames)\n", host.c_str(), port, s_delay);
        }
        else return;
        for (int t = 0; t < s_delay; ++t) { ein(0, uint64_t(t)).da = true; ein(1, uint64_t(t)).da = true; }   // the first frames: no input
        s_aktiv = true;
    }
    // Hash of the game state that matters for the simulation (characters, level state): the game data area. A difference
    // between the PCs means they no longer compute the same game (desync).
    static uint32_t zustandsHash(const uint8_t *r)
    {
        uint32_t h = 2166136261u;
        bool vollbild = false; for (auto &v : ts2koopbild::vp) vollbild = vollbild || v.load() != 0u;
        // PALUS (3 Dec): the raw game data area sits at other addresses in PAL, so its hash can never match a USA PC. The check
        // is the simulation itself in every state (positions and health of every player). TS2_HASH_ROH=1 = old raw hash.
        static const bool roh = [] { const char *e = std::getenv("TS2_HASH_ROH"); return e && *e == '1'; }();
        if (!roh) vollbild = true;
        if (vollbild)
        {
            // full screen per PC: the game data area holds render data that differs per PC on purpose, so the check is the
            // simulation itself: position vectors and health of every player
            uint32_t anz = 0, feld = 0; std::memcpy(&anz, r + ts2G(0x2ABCu), 4); std::memcpy(&feld, r + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK;
            if (anz >= 1u && anz <= 4u && feld >= 0x100000u && feld + 4u * 0xD60u < PS2_RAM_SIZE)
                for (uint32_t k = 0; k < anz; ++k)
                {
                    // PALUS: before the game fills the records they hold whatever was in RAM (differs between USA and PAL
                    // binaries, j2979 t=120). Records with positions outside the world are not hashed.
                    { float pv[6]; std::memcpy(pv, r + feld + k * 0xD60u + 0x194u, 24); bool ok = true; for (float x : pv) ok = ok && std::isfinite(x) && std::fabs(x) < 100000.f; if (!ok) continue; }
                    for (uint32_t o = 0x194u; o < 0x1ACu; o += 4u) { uint32_t w; std::memcpy(&w, r + feld + k * 0xD60u + o, 4); h = (h ^ w) * 16777619u; }
                    uint32_t hs; std::memcpy(&hs, r + feld + k * 0xD60u + 0x1BCu, 4); hs &= PS2_RAM_MASK;
                    if (hs >= 0x100000u && hs < PS2_RAM_SIZE - 0x200u) { uint32_t w; std::memcpy(&w, r + hs + 0x19Cu, 4); h = (h ^ w) * 16777619u; }
                }
            return h;
        }
        for (uint32_t a = 0x004A8000u; a < 0x00560000u; a += 4)
        {
            { bool eigen = false; for (auto &vv : ts2koopbild::vp) { const uint32_t v = vv.load(); eigen = eigen || (v && a >= v && a < v + 0x100u); } if (eigen) continue; }   // own full screen view per PC
            uint32_t w; std::memcpy(&w, r + a, 4); h = (h ^ w) * 16777619u;
        }
        uint32_t pl = 0; std::memcpy(&pl, r + 0x0059DC0Cu, 4); pl &= PS2_RAM_MASK;
        if (pl >= 0x100000u && pl < PS2_RAM_SIZE - 0x200u) for (uint32_t o = 0x1A0; o < 0x1AC; o += 4) { uint32_t w; std::memcpy(&w, r + pl + o, 4); h = (h ^ w) * 16777619u; }
        return h;
    }
    // On the EE thread at every VBlank, before the game reads its pads: put in the inputs of all players for tick t,
    // waiting for the other PC if they are not there yet.
    void tick(uint8_t *rdram, uint64_t t)
    {
        if (!s_aktiv) return;
        {   // test only (TS2_KOOP_TEST_TOD=<tick>): every PC sets player 1's health to 0 on the same lockstep tick -> end of level
            static const uint64_t tod = [] { const char *e = std::getenv("TS2_KOOP_TEST_TOD"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
            if (tod && t == tod && rdram)
            {
                uint32_t feld = 0; std::memcpy(&feld, rdram + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK; uint32_t hs = 0;
                if (feld >= 0x100000u && feld < PS2_RAM_SIZE - 0x1000u) { std::memcpy(&hs, rdram + feld + 0x1BCu, 4); hs &= PS2_RAM_MASK; }
                if (hs >= 0x100000u && hs < PS2_RAM_SIZE - 0x1000u) { const float null0 = 0.f; std::memcpy(rdram + hs + 0x19Cu, &null0, 4); }
                std::fprintf(stderr, "[netplay] test: player 1 health set to 0 at tick %llu (char %06x)\n", (unsigned long long)t, hs);
            }
        }
        // own input for tick t + delay
        {
            Eingabe &m = ein(s_ich, t + uint64_t(s_delay));
            uint16_t p = 0; uint8_t ax[4] = {0x80, 0x80, 0x80, 0x80};
            const uint64_t tz = t + uint64_t(s_delay);
            {   // boot menus of the co-op start at full speed until shortly after the last scripted press (lockstep keeps every PC in step)
                static const bool aus = [] { const char *e = std::getenv("TS2_KOOP_TURBO"); return e && *e == '0'; }();
                const uint64_t kEnde = s_n <= 2 ? 3110u : s_n == 3 ? 5660u : 7860u;   // last scripted press of ANY player (kGast / kSp3 / kSp4): every PC stays fast until all are through
                const bool tb = !aus && s_autoEnde > 0 && t < std::max<uint64_t>(s_autoEnde, kEnde) + 240u;
                if (ts2botmatch::g_koopTurbo.load(std::memory_order_relaxed) != tb) { ts2botmatch::g_koopTurbo.store(tb); static const auto t0 = std::chrono::steady_clock::now(); std::fprintf(stderr, "[netplay] co-op start turbo %s (tick %llu, %.1f s after start)\n", tb ? "on" : "off", (unsigned long long)t, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); }
            }
            if (tz < s_autoEnde)
            {
                for (const auto &ev : s_auto) if (tz >= ev.t && tz < ev.t + ev.halt) { p |= ev.knopf; if (ev.achse >= 0) ax[ev.achse] = ev.wert; }
            }
            else if (g_skriptPadDa) { p = g_skriptPad; std::memcpy(ax, g_skriptAx, 4); }   // test runs: the scripted input (SOTC_INPUT) is this PC's controller
            else
            {
                ::ps2xGsBridgePad(p, ax);
                // Mouse in online co-op: the mouse layer writes the camera directly (only for the local player 1), so in
                // netplay the mouse becomes right stick input instead and goes through the normal input exchange. Works
                // the same for host and guest. Strong movements saturate like a fully pushed stick.
                int dx = 0, dy = 0;
                if (::ps2xGsBridgeMouse(dx, dy) != 0 && (dx || dy))
                {
                    static float fx = 0.f, fy = 0.f;   // short smoothing: mouse deltas come in bursts, the stick should not flicker
                    fx = fx * 0.45f + float(dx) * 0.55f; fy = fy * 0.45f + float(dy) * 0.55f;
                    const float k = 7.0f;
                    ax[2] = uint8_t(std::clamp(128.f + fx * k, 0.f, 255.f)); ax[3] = uint8_t(std::clamp(128.f + fy * k, 0.f, 255.f));
                }
            }
            m.knoepfe = p; std::memcpy(m.achsen, ax, 4); m.da = true;
            ein(s_ich, t + uint64_t(s_delay) + kRing / 2).da = false;   // ring slot far ahead is free again
            for (int k = 0; k < s_n; ++k) if (k != s_ich) ein(k, t + uint64_t(s_delay) + kRing / 2).da = false;
        }
        sendeEingaben(t + uint64_t(s_delay));
        empfange();
        // wait for the other player's input for tick t
        const auto t0 = std::chrono::steady_clock::now(); auto letztes = t0; bool gemeldet = false;
        auto fehlt = [&]() { for (int k = 0; k < s_n; ++k) if (k != s_ich && !ein(k, t).da) return k; return -1; };
        while (fehlt() >= 0)
        {
            std::this_thread::sleep_for(std::chrono::microseconds(250));
            empfange();
            const auto jetzt = std::chrono::steady_clock::now();
            if (jetzt - letztes > std::chrono::milliseconds(15)) { letztes = jetzt; if (s_tunnel ? !alleDa() : !s_peerDa) hallo(); sendeEingaben(t + uint64_t(s_delay)); }
            if (!gemeldet && jetzt - t0 > std::chrono::seconds(2) && t > uint64_t(s_delay)) { gemeldet = true; std::fprintf(stderr, "[netplay] waiting for player %d (tick %llu)\n", fehlt() + 1, (unsigned long long)t); }
            if (jetzt - t0 > std::chrono::seconds(t <= uint64_t(s_delay) ? 600 : 20)) { std::fprintf(stderr, "[netplay] player %d lost at tick %llu, playing on alone\n", fehlt() + 1, (unsigned long long)t); s_aktiv = false; return; }
        }
        // put both players in: host = port 1, guest = port 2 (buttons active low as the pad override expects)
        {   // research (4 PCs, patch of player 4's quarter): TS2_KOOP_RT=0 keeps the 5th camera (256x256 render target, made at
                    // 0x2B8570) from drawing: draw flag = bit 32 of its +0x218 word
                    static const bool rtAus = [] { const char *e = std::getenv("TS2_KOOP_RT"); return e && *e == '0'; }();
                    uint32_t kf = 0, ka = 0; std::memcpy(&kf, rdram + ts2G(0x267Cu), 4); std::memcpy(&ka, rdram + ts2G(0x2678u), 4); kf &= PS2_RAM_MASK;
                    if (rtAus && t % 600u == 0u && kf >= 0x100000u && kf + 6u * 0xF90u < PS2_RAM_SIZE)
                    { std::fprintf(stderr, "[koop] cams %u:", ka); for (uint32_t k = 0; k < 6u && k < ka + 1u; ++k) { uint32_t f2[2]; std::memcpy(f2, rdram + kf + k * 0xF90u + 0x218u, 8); std::fprintf(stderr, " c%u=%08x%08x", k, f2[1], f2[0]); } std::fprintf(stderr, "\n"); }
                    if (rtAus && ka == 5u && kf >= 0x100000u && kf + 5u * 0xF90u < PS2_RAM_SIZE)
                    { uint32_t hi; std::memcpy(&hi, rdram + kf + 4u * 0xF90u + 0x21Cu, 4); if (hi & 1u) { hi &= ~1u; std::memcpy(rdram + kf + 4u * 0xF90u + 0x21Cu, &hi, 4); static int n = 0; if (n++ < 3) std::fprintf(stderr, "[koop] 5th camera kept from drawing\n"); } }
                }
        // PALUS (j2988, 3 Dec): with the same inputs the PAL build computes exactly the USA game, one frame earlier (it takes
        // the pad state set at this VBlank into the current frame, the USA build into the next). So the PAL build applies the
        // inputs of the previous tick: both regions then step identically. TS2_NET_VERSATZ=<0|1> overrides (tests).
        static const uint64_t versatz = [] { const char *e = std::getenv("TS2_NET_VERSATZ"); return e && *e ? std::strtoull(e, nullptr, 10) : 0ull; }();   /* 4 Dec: 0 for both since the cycle estimate fix (j3004: the shift moved PAL players one frame late) */
        const uint64_t te = t >= versatz ? t - versatz : 0u;
        const Eingabe &e0 = ein(0, te);
        ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~e0.knoepfe), e0.achsen[0], e0.achsen[1], e0.achsen[2], e0.achsen[3]);
        for (int k = 1; k < s_n; ++k) { const Eingabe &e = ein(k, te); ::ps2xSetPadOverridePlayer(k, static_cast<uint16_t>(~e.knoepfe), e.achsen[0], e.achsen[1], e.achsen[2], e.achsen[3]); }   // players 3/4 switch the multitap on
        {   // TS2_SIMLOG=2 (PALUS): every tick, player 1 position and view, plus the game's VSync counter, to find where USA and PAL part
            static const bool jeder = [] { const char *e = std::getenv("TS2_SIMLOG"); return e && *e == '2'; }();
            {   // TS2_SIMDUMP=t1,t2,..: words of player 1's info record (0xD60) and character (0x800) at those ticks (USA/PAL compare)
                static const std::vector<uint64_t> dumpT = [] { std::vector<uint64_t> v; if (const char *e = std::getenv("TS2_SIMDUMP")) for (const char *q = e; *q;) { char *en = nullptr; v.push_back(std::strtoull(q, &en, 10)); q = (*en == ',') ? en + 1 : en; if (en == q && !*q) break; } return v; }();
                if (std::find(dumpT.begin(), dumpT.end(), t) != dumpT.end())
                {
                    uint32_t feld = 0; std::memcpy(&feld, rdram + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK;
                    if (feld >= 0x100000u && feld + 0xD60u < PS2_RAM_SIZE)
                    {
                        uint32_t ch = 0; std::memcpy(&ch, rdram + feld + 0x1BCu, 4); ch &= PS2_RAM_MASK;
                        std::string z = "[simdump] t=" + std::to_string(t) + " rec";
                        for (uint32_t o = 0; o < 0xD60u; o += 4u) { uint32_t w; std::memcpy(&w, rdram + feld + o, 4); char b2[20]; std::snprintf(b2, sizeof b2, " %x:%08x", o, w); z += b2; }
                        z += " chr";
                        if (ch >= 0x100000u && ch + 0x800u < PS2_RAM_SIZE) for (uint32_t o = 0; o < 0x800u; o += 4u) { uint32_t w; std::memcpy(&w, rdram + ch + o, 4); char b2[20]; std::snprintf(b2, sizeof b2, " %x:%08x", o, w); z += b2; }
                        std::fprintf(stderr, "%s\n", z.c_str());
                    }
                }
            }
            if (jeder && t % 50u == 0u && t < 7900u)
            {   // where does the one-frame lead of the PAL build come from: the game's VSync counter every 50 ticks from the start
                uint32_t vs = 0; std::memcpy(&vs, rdram + (kTs2PalBuild ? 0x0059E534u : 0x0059D6B4u), 4);
                std::fprintf(stderr, "[simv] t=%llu vs %u\n", (unsigned long long)t, vs);
            }
            static const uint64_t allAb = [] { const char *e = std::getenv("TS2_SIMALL_AB"); return e ? std::strtoull(e, nullptr, 10) : 7900ull; }();
            static const uint64_t allBis = [] { const char *e = std::getenv("TS2_SIMALL_BIS"); return e ? std::strtoull(e, nullptr, 10) : 12000ull; }();
            static const uint64_t allSchritt = [] { const char *e = std::getenv("TS2_SIMALL_SCHRITT"); return e ? std::max<uint64_t>(1, std::strtoull(e, nullptr, 10)) : 4ull; }();
            if (jeder && t >= allAb && t <= allBis && t % allSchritt == 0u)
            {   // every player (records 0xD60 apart): position and health, the same fields the desync hash uses
                uint32_t anz = 0, feld = 0; std::memcpy(&anz, rdram + ts2G(0x2ABCu), 4); std::memcpy(&feld, rdram + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK;
                if (anz >= 1u && anz <= 4u && feld >= 0x100000u && feld + 4u * 0xD60u < PS2_RAM_SIZE)
                {
                    std::string z = "[simall] t=" + std::to_string(t);
                    { uint64_t rng = 0; std::memcpy(&rng, rdram + (kTs2PalBuild ? 0x0059ED84u : 0x0059DEE4u), 8); char b3[40]; std::snprintf(b3, sizeof b3, " rng %016llx", (unsigned long long)rng); z += b3; }   // game rand() state (0x33E870: gp-0x230C)
                    for (uint32_t k = 0; k < anz; ++k)
                    {
                        float v[3]; std::memcpy(v, rdram + feld + k * 0xD60u + 0x194u, 12); float hp = -1.f;
                        uint32_t hs; std::memcpy(&hs, rdram + feld + k * 0xD60u + 0x1BCu, 4); hs &= PS2_RAM_MASK;
                        if (hs >= 0x100000u && hs < PS2_RAM_SIZE - 0x200u) std::memcpy(&hp, rdram + hs + 0x19Cu, 4);
                        char b2[96]; std::snprintf(b2, sizeof b2, " | %.4f %.4f %.4f h %.2f", v[0], v[1], v[2], hp); z += b2;
                    }
                    std::fprintf(stderr, "%s\n", z.c_str());
                }
            }
            if (jeder && t >= 7900u && t <= 8400u)
            {
                uint32_t feld = 0; std::memcpy(&feld, rdram + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK; uint32_t vs = 0; std::memcpy(&vs, rdram + (kTs2PalBuild ? 0x0059E534u : 0x0059D6B4u), 4);
                if (feld >= 0x100000u && feld + 0x200u < PS2_RAM_SIZE) { float v[3], g[2]; std::memcpy(v, rdram + feld + 0x194u, 12); std::memcpy(g, rdram + feld + 0x148u, 8);
                    std::fprintf(stderr, "[simt] t=%llu vs %u p %.5f %.5f %.5f yaw %.4f pitch %.4f\n", (unsigned long long)t, vs, v[0], v[1], v[2], g[0], g[1]); }
            }
        }
        // desync check once a second
        if (t % 60u == 0u && t > 0u)
        {
            {   // TS2_NETPOS=1: positions of the players every 2 s (compare the logs of both PCs: the real test for a desync)
                static const bool npos = std::getenv("TS2_NETPOS") != nullptr;
                if (npos && t % 120u == 0u)
                {
                    uint32_t anz = 0, feld = 0; std::memcpy(&anz, rdram + ts2G(0x2ABCu), 4); std::memcpy(&feld, rdram + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK;
                    if (anz >= 1u && anz <= 4u && feld >= 0x100000u && feld + 4u * 0xD60u < PS2_RAM_SIZE)
                    {
                        std::string z = "[netpos] t=" + std::to_string(t);
                        for (uint32_t k = 0; k < anz; ++k) { float v[3]; std::memcpy(v, rdram + feld + k * 0xD60u + 0x194u, 12); char b[80]; std::snprintf(b, sizeof b, " p%u (%.2f %.2f %.2f)", k, v[0], v[1], v[2]); z += b; }
                        std::fprintf(stderr, "%s\n", z.c_str());
                    }
                }
            }
            {   // TS2_NETBLOCK=1 (research, 3 Dec: DESYNC in menus only under CPU load): hash of every 4 KB block of the
                // checked area, logged per check tick, so the logs of both PCs show WHICH block differs first
                static const bool nb = std::getenv("TS2_NETBLOCK") != nullptr;
                if (nb && t <= 9000u)
                {
                    std::string z = "[netblock] t=" + std::to_string(t);
                    for (uint32_t a = 0x004A8000u; a < 0x00560000u; a += 0x1000u)
                    { uint32_t hb = 2166136261u; for (uint32_t o = 0; o < 0x1000u; o += 4u) { uint32_t w; std::memcpy(&w, rdram + a + o, 4); hb = (hb ^ w) * 16777619u; }
                      char b2[16]; std::snprintf(b2, sizeof b2, " %08x", hb); z += b2; }
                    std::fprintf(stderr, "%s\n", z.c_str());
                }
                // TS2_NETRAW=lo:hi (hex, research): raw words of that area per check tick up to t 900, "[netraw] t=.. adr=word"
                static uint32_t rawLo = 0, rawHi = 0; static bool rawInit = false;
                if (!rawInit) { rawInit = true; if (const char *e = std::getenv("TS2_NETRAW")) std::sscanf(e, "%x:%x", &rawLo, &rawHi); }
                if (rawHi > rawLo && rawHi - rawLo <= 0x8000u && t <= 900u)
                {
                    std::string z = "[netraw] t=" + std::to_string(t);
                    for (uint32_t a = rawLo & ~3u; a < rawHi; a += 4u) { uint32_t w; std::memcpy(&w, rdram + a, 4); char b2[24]; std::snprintf(b2, sizeof b2, " %x=%08x", a, w); z += b2; }
                    std::fprintf(stderr, "%s\n", z.c_str());
                }
            }
            const uint32_t h = zustandsHash(rdram); s_hashTick[s_ich] = t; s_hash[s_ich] = h;
            {   // TS2_SIMLOG=1: the simulated state behind the hash, for USA/PAL lockstep comparisons (PALUS)
                static const bool sl = std::getenv("TS2_SIMLOG") != nullptr;
                if (sl) { uint32_t anz = 0, feld = 0; std::memcpy(&anz, rdram + ts2G(0x2ABCu), 4); std::memcpy(&feld, rdram + 0x0059DC0Cu, 4); feld &= PS2_RAM_MASK;
                    std::fprintf(stderr, "[simnp] t=%llu h %08x n %u", (unsigned long long)t, h, anz);
                    if (anz >= 1u && anz <= 4u && feld >= 0x100000u && feld + 4u * 0xD60u < PS2_RAM_SIZE)
                        for (uint32_t k = 0; k < anz; ++k) { float v[6]; std::memcpy(v, rdram + feld + k * 0xD60u + 0x194u, 24); std::fprintf(stderr, " | %.4f %.4f %.4f %.4f %.4f %.4f", v[0], v[1], v[2], v[3], v[4], v[5]); }
                    std::fprintf(stderr, "\n"); }
            }
            uint8_t b[16]; std::memcpy(b, "T2NP", 4); b[4] = 2; b[5] = uint8_t(s_ich); b[6] = b[7] = 0; const uint32_t t32 = uint32_t(t); std::memcpy(b + 8, &t32, 4); std::memcpy(b + 12, &h, 4); sende(b, 16);
        }
        {   // every PC's hash of the same tick: all equal = in sync
            bool gleich = s_hashTick[0] != 0; for (int k = 1; k < s_n; ++k) gleich = gleich && s_hashTick[k] == s_hashTick[0];
            static uint64_t geprueft = 0, abweichung = 0;
            if (gleich && s_hashTick[0] != geprueft)
            {
                geprueft = s_hashTick[0]; int anders = -1; for (int k = 1; k < s_n; ++k) if (s_hash[k] != s_hash[0]) anders = k;
                if (anders >= 0) { ++abweichung; std::fprintf(stderr, "[netplay] DESYNC at tick %llu (player 1 %08x vs player %d %08x), %llu so far\n", (unsigned long long)geprueft, s_hash[0], anders + 1, s_hash[anders], (unsigned long long)abweichung); }
                else if (geprueft % 600u == 0u) std::fprintf(stderr, "[netplay] in sync at tick %llu (%d PCs)\n", (unsigned long long)geprueft, s_n);
            }
        }
    }
#else
    bool aktiv() { return false; }
    int ich() { return 0; }
    int anzahl() { return 0; }
    void start() {}
    void tick(uint8_t *, uint64_t) {}
#endif
}

TS2_DEFINE(sub_0030B940_0x30b940, ts2farbe::mischen)
TS2_DEFINE(sub_0044B000_0x44b000, ts2netz::ts2_LoadModule)
TS2_DEFINE(sub_0044B020_0x44b020, ts2netz::ts2_LoadStartModule)
TS2_DEFINE(sub_00482150_0x482150, ts2netz::ts2_ezNetCnf_A)
TS2_DEFINE(sub_00482358_0x482358, ts2netz::ts2_ezNetCnfGetCombinationList)
TS2_DEFINE(sub_00482518_0x482518, ts2netz::ts2_ret0)
TS2_DEFINE(sub_004825E0_0x4825e0, ts2netz::ts2_ret0)
TS2_DEFINE(sub_004826B8_0x4826b8, ts2netz::ts2_ezNetCtl_Init)
TS2_DEFINE(sub_00482800_0x482800, ts2netz::ts2_ret0)
TS2_DEFINE(sub_004829E8_0x4829e8, ts2netz::ts2_ezNetCtl_Status)
TS2_DEFINE(sub_00482B00_0x482b00, ts2netz::ts2_ret0)
TS2_DEFINE(sub_00482B78_0x482b78, ts2netz::ts2_ret0)
TS2_DEFINE(sub_00479F90_0x479f90, ts2netz::backend)

// ---- Built-in sampling profiler (3 Dec, "runs on a toaster"): the host has no perf and ptrace is limited to children,
// so the game samples itself. PS2X_PROFIL=<file>: SIGPROF every 2 ms of process CPU time records the interrupted
// instruction pointer and the thread; at exit the samples are written with /proc/self/maps and the thread names
// (tools/ts2_profil.py turns them into a function list). Not set = nothing installed, no cost.
#ifdef __linux__
#include <ucontext.h>
#include <sys/time.h>
extern "C" { extern volatile uint32_t g_ts2IopPc; }
namespace ts2profil
{
    constexpr size_t kMax = 1u << 21;
    static uintptr_t *s_pc = nullptr; static int *s_tid = nullptr; static std::atomic<size_t> s_n{0};
    static uintptr_t *s_ret = nullptr; static uint32_t *s_iop = nullptr;
    static void handler(int, siginfo_t *, void *ctx)
    {
        const size_t i = s_n.fetch_add(1, std::memory_order_relaxed);
        if (i >= kMax) return;
        const ucontext_t *uc = static_cast<const ucontext_t *>(ctx);
#if defined(__aarch64__)   // Android / ARM64: pc, and the link register stands in for the return address
        s_pc[i] = static_cast<uintptr_t>(uc->uc_mcontext.pc);
        s_tid[i] = static_cast<int>(syscall(SYS_gettid));
        s_ret[i] = static_cast<uintptr_t>(uc->uc_mcontext.regs[30]);
#else
        s_pc[i] = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]);
        s_tid[i] = static_cast<int>(syscall(SYS_gettid));
        // word at the stack pointer: the return address for leaf functions (vdso clock_gettime, memcpy) -> who calls them
        s_ret[i] = *reinterpret_cast<const uintptr_t *>(uc->uc_mcontext.gregs[REG_RSP]);
#endif
        s_iop[i] = g_ts2IopPc;
    }
    static void dumpNach(bool stoppen)
    {
        const char *p = std::getenv("PS2X_PROFIL"); if (!p || !s_pc) return;
        if (stoppen) { itimerval aus{}; setitimer(ITIMER_PROF, &aus, nullptr); }
        std::string tmp = std::string(p) + ".tmp";
        FILE *f = std::fopen(tmp.c_str(), "w"); if (!f) return;
        if (FILE *m = std::fopen("/proc/self/maps", "r")) { char z[600]; while (std::fgets(z, sizeof z, m)) std::fprintf(f, "#map %s", z); std::fclose(m); }
        const size_t k = std::min(s_n.load(), kMax);
        std::set<int> tids; for (size_t i = 0; i < k; ++i) tids.insert(s_tid[i]);
        for (int t : tids) { char pfad[64]; std::snprintf(pfad, sizeof pfad, "/proc/self/task/%d/comm", t); char name[64] = "?"; if (FILE *c = std::fopen(pfad, "r")) { if (std::fgets(name, sizeof name, c)) name[std::strcspn(name, "\n")] = 0; std::fclose(c); } std::fprintf(f, "#thread %d %s\n", t, name); }
        for (size_t i = 0; i < k; ++i) std::fprintf(f, "%lx %d %lx %x\n", static_cast<unsigned long>(s_pc[i]), s_tid[i], static_cast<unsigned long>(s_ret[i]), s_iop[i]);
        std::fclose(f); std::rename(tmp.c_str(), p);
    }
    static void dump() { dumpNach(true); }
    struct Start
    {
        Start()
        {
            if (!std::getenv("PS2X_PROFIL")) return;
            s_pc = static_cast<uintptr_t *>(std::calloc(kMax, sizeof(uintptr_t))); s_tid = static_cast<int *>(std::calloc(kMax, sizeof(int)));
            s_ret = static_cast<uintptr_t *>(std::calloc(kMax, sizeof(uintptr_t))); s_iop = static_cast<uint32_t *>(std::calloc(kMax, sizeof(uint32_t)));
            if (!s_pc || !s_tid || !s_ret || !s_iop) return;
            struct sigaction sa{}; sa.sa_sigaction = handler; sa.sa_flags = SA_SIGINFO | SA_RESTART; sigemptyset(&sa.sa_mask);
            sigaction(SIGPROF, &sa, nullptr);
            const char *us = std::getenv("PS2X_PROFIL_US"); const long iv = us ? std::max(200L, std::atol(us)) : 2000L;
            itimerval t{}; t.it_interval.tv_usec = iv; t.it_value.tv_usec = iv; setitimer(ITIMER_PROF, &t, nullptr);
            std::atexit(dump); std::at_quick_exit(dump);
            // periodic snapshot: the test harness can end the process via _exit, which skips atexit
            std::thread([] { for (;;) { std::this_thread::sleep_for(std::chrono::seconds(15)); dumpNach(false); } }).detach();
            std::fprintf(stderr, "[profil] sampling every %ld us -> %s\n", iv, std::getenv("PS2X_PROFIL"));
        }
    } s_start;
}
#endif
