#include "ps2_runtime.h"
#include "games_database.h"
#if defined(PS2X_ENABLE_DEBUG_UI) && !defined(PLATFORM_VITA)
#include "ps2_debug_panel.h"
#endif

#ifdef _DEBUG
#include "ps2_log.h"
#endif

#include <iostream>
#include <string>
#include <filesystem>
#include <fstream>
#include <exception>
#include <algorithm>
#include <cstdlib>

#if defined(__ANDROID__)
#include <android/log.h>
#include <sys/system_properties.h>
#include <unistd.h>
#include <thread>
#include <cstdio>
#include <cstring>
#endif

namespace
{
#if defined(__ANDROID__)
    int g_logcatPipeFds[2]{-1, -1};
    std::thread g_logcatThread;

    void stopLogcatRedirect()
    {
        std::fflush(stdout);
        std::fflush(stderr);
        close(STDOUT_FILENO);
        close(STDERR_FILENO);
        if (g_logcatPipeFds[1] >= 0)
        {
            close(g_logcatPipeFds[1]);
            g_logcatPipeFds[1] = -1;
        }
        if (g_logcatThread.joinable())
        {
            g_logcatThread.join();
        }
    }

    void redirectStdioToLogcat()
    {
        if (pipe(g_logcatPipeFds) != 0)
        {
            return;
        }

        setvbuf(stdout, nullptr, _IOLBF, 0);
        setvbuf(stderr, nullptr, _IONBF, 0);
        dup2(g_logcatPipeFds[1], STDOUT_FILENO);
        dup2(g_logcatPipeFds[1], STDERR_FILENO);

        g_logcatThread = std::thread([]()
                                     {
                                         FILE *reader = fdopen(g_logcatPipeFds[0], "r");
                                         if (!reader)
                                         {
                                             return;
                                         }
                                         char line[1024];
                                         while (fgets(line, sizeof(line), reader))
                                         {
                                             size_t len = std::strlen(line);
                                             if (len > 0 && line[len - 1] == '\n')
                                             {
                                                 line[len - 1] = '\0';
                                             }
                                             __android_log_write(ANDROID_LOG_INFO, "ps2x", line);
                                         }
                                         fclose(reader);
                                         g_logcatPipeFds[0] = -1;
                                     });
        if (std::atexit(stopLogcatRedirect) != 0)
        {
            close(STDOUT_FILENO);
            close(STDERR_FILENO);
            close(g_logcatPipeFds[1]);
            g_logcatPipeFds[1] = -1;
            if (g_logcatThread.joinable())
            {
                g_logcatThread.join();
            }
        }
    }
#endif

    void setupTerminateLogger() // to help on release build crashs
    {
        std::set_terminate([]()
                           {
                               std::cerr << "[terminate] unhandled exception" << std::endl;
                               const std::exception_ptr ep = std::current_exception();
                               if (ep)
                               {
                                   try
                                   {
                                       std::rethrow_exception(ep);
                                   }
                                   catch (const std::system_error &e)
                                   {
                                       std::cerr << "[terminate] std::system_error code=" << e.code().value()
                                                 << " category=" << e.code().category().name()
                                                 << " message=" << e.what() << std::endl;
                                   }
                                   catch (const std::exception &e)
                                   {
                                       std::cerr << "[terminate] std::exception: " << e.what() << std::endl;
                                   }
                                   catch (...)
                                   {
                                       std::cerr << "[terminate] non-std exception" << std::endl;
                                   }
                               }
                               std::abort(); });
    }

    std::string normalizeGameId(const std::string &folderName)
    {
        std::string result = folderName;

        size_t underscore = result.find('_');
        if (underscore != std::string::npos)
            result[underscore] = '-';

        size_t dot = result.find('.');
        if (dot != std::string::npos)
            result.erase(dot, 1);

        std::ranges::transform(result, result.begin(), [](unsigned char character)
                               { return static_cast<char>(std::toupper(character)); });

        return result;
    }

    std::filesystem::path getExecutablePath(int argc, char *argv[])
    {
        if (argc >= 2 && argv[1] && argv[1][0] != '\0')
        {
            std::cout << "Using argv boot path" << std::endl;
            return std::filesystem::path(argv[1]);
        }
#if defined(PS2X_DEFAULT_BOOT_ELF)
        std::cout << "Using default boot file" << std::endl;
        const std::filesystem::path configuredPath = std::filesystem::path(PS2X_DEFAULT_BOOT_ELF);
#if defined(PLATFORM_VITA)
        return configuredPath;
#endif
        if (configuredPath.is_absolute())
        {
            return configuredPath;
        }
        return (std::filesystem::current_path() / configuredPath).lexically_normal();
#else
        throw std::runtime_error("Unable to determine executable path. Pass the guest ELF as argv[1] or define PS2X_DEFAULT_BOOT_ELF.");
#endif
    }
}

int ps2xGsPrepareShaders();   // gs_frontend.cpp
int main(int argc, char *argv[])
{
#if defined(__ANDROID__)
    redirectStdioToLogcat();
    {   // TS2 Android (4 Dec 2026): the player's own game data lives in the app's internal files folder (no storage
        // permission needed): files/disc/inhalt (extracted disc, as on PC) and optionally files/TimeSplitters2.iso
        const std::string base = "/data/user/0/io.github.destinity13.ts2crystalcut/files";   // app-internal (shared external app folders are not readable for files copied in by others)
        std::error_code ec;
        std::filesystem::current_path(base + "/disc/inhalt", ec);
        if (ec) std::cerr << "[android] no game data in " << base << "/disc/inhalt (" << ec.message() << ")" << std::endl;
        // files/env.txt (optional, KEY=VALUE per line): test settings, e.g. TS2_JUMP for a replayed input file. Set before the
        // defaults below, so it overrides them.
        // Read once: the file is renamed to env.txt.benutzt right away, so a test that is cut off (device asleep, connection
        // lost) can never leave its settings behind for the player's next start (5 Dec, AYN Thor). Lines of any length
        // (scripted pad input is longer than 512 characters).
        if (std::ifstream f(base + "/env.txt"); f)
        {
            std::string l;
            while (std::getline(f, l))
            {
                while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
                const size_t eq = l.find('='); if (l.empty() || l[0] == '#' || eq == std::string::npos || eq == 0) continue;
                setenv(l.substr(0, eq).c_str(), l.substr(eq + 1).c_str(), 1);
                std::cerr << "[android] env.txt: " << l.substr(0, eq) << std::endl;
            }
            f.close();
            std::filesystem::rename(base + "/env.txt", base + "/env.txt.benutzt", ec);
        }
        if (std::ifstream f(base + "/version.txt"); f)   // package version, written by StartActivity from the APK kit
        {
            std::string v; std::getline(f, v);
            while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
            if (!v.empty()) setenv("TS2_VERSION", v.c_str(), 0);
        }
        // Recomp Achievements: the RL_SESSION extra of RecompLauncher's intent, written by StartActivity (one start only)
        if (std::ifstream f(base + "/rl_session"); f)
        {
            std::string sess; std::getline(f, sess); f.close();
            std::filesystem::remove(base + "/rl_session", ec);
            if (!sess.empty()) setenv("RL_SESSION", sess.c_str(), 1);
        }
        const std::string iso = base + "/TimeSplitters2.iso";
        if (!std::getenv("TS2_ISO") && std::filesystem::exists(iso, ec)) setenv("TS2_ISO", iso.c_str(), 0);
        // PCSX2 bridge (graphics + sound): libps2xgs.so ships in the APK; its resources (shaders, fonts) in files/gs
        setenv("HOME", base.c_str(), 1);   // config, saves and logs of the bridge stay inside the app
        setenv("XDG_CONFIG_HOME", (base + "/config").c_str(), 1);
        setenv("PS2X_PCSX2_GS", "libps2xgs.so", 0);
        setenv("PS2XGS_APPROOT", (base + "/gs").c_str(), 0);
        setenv("PS2X_PCSX2_LIVEFILE", (base + "/ps2x_live.gs").c_str(), 0);   // /data/local/tmp is not writable for apps
        std::filesystem::create_directories(base + "/tmp", ec); setenv("TMPDIR", (base + "/tmp").c_str(), 0);
        {   // renderer: files/renderer.txt ("12" OpenGL ES, "14" Vulkan), until the app has its own settings screen
            std::string r = "12";
            if (FILE *f = std::fopen((base + "/renderer.txt").c_str(), "r")) { char buf[8] = {}; if (std::fgets(buf, sizeof buf, f) && std::atoi(buf) > 0) r = std::to_string(std::atoi(buf)); std::fclose(f); }
            setenv("PS2X_PCSX2_RENDERER", r.c_str(), 0);   // OpenGL (ES on Android); Vulkan = 14
        }
        setenv("PS2X_PCSX2_UPSCALE", "2", 0);
        setenv("PS2XGS_SERIAL", "SLUS-20314", 0);   // GameDB entry + fixes of TS2 (otherwise the bridge falls back to its SotC default)
        // Same defaults as the PC start script (tools/ts2_starten.sh): compiled VU1 programs, fast VU1 path (no long double:
        // on ARM64 long double is 128-bit software float, j3132 profile: 95 % of the game thread in the VU1 interpreter),
        // MTGS/MTVU, vblank pacing, EE rounding, GS options, 16:9, save paths, menu names.
        const char *standard[][2] = {
            {"PS2X_MTGS", "1"}, {"PS2X_VU1_FAST", "1"}, {"PS2X_MTVU", "1"}, {"PS2X_MTVU_SPIN", "50"}, {"PS2X_VU1_REC", "1"},
            {"PS2X_VBLANK_AUTO", "1"}, {"PS2X_VBLANK_HZ", "60"}, {"PS2X_EE_ROUND", "chop_daz"},
            {"PS2XGS_GSOPT", "HWDownloadMode=0"}, {"PS2XGS_CRC", "0"}, {"PS2XGS_KREUZ_LOG", "0"}, {"TS2_HOSTSYNC_LOG", "0"},
            {"TS2_WIDESCREEN", "1"}, {"PS2X_PCSX2_WIDESCREEN", "1"},
            {"PS2XGS_TITEL", "TIMESPLITTERS 2"}, {"PS2XGS_CFGNAME", "ts2-recomp"}, {"PS2XGS_STARTNAME", "TS2-Recomp"},
            {"PS2XGS_SPEICHERHINWEIS", "Saving works in the game as on the PS2 (profile, options and progress)."},
            {"PS2X_WINDOW_TITLE", "TimeSplitters 2 (TS2 Native Recomp)"}};
        for (auto &e : standard) setenv(e[0], e[1], 0);
        std::filesystem::create_directories(base + "/spielstand/mc0", ec);
        setenv("TS2_MCROOT", (base + "/spielstand/mc0").c_str(), 0);
        setenv("SOTC_MEMCARD", (base + "/spielstand/Mcd001.ps2").c_str(), 0);
        setenv("PS2XGS_CFG", (base + "/einstellungen.ini").c_str(), 0);
        // A fixed PS2XGS_CFG alone marks a windowless test run in the bridge: no sound device (SPU2 "Null"). This is the
        // real game with its own settings file: PS2XGS_CFG_SPIEL=1 = normal session with sound (5 Dec: no sound on Android).
        setenv("PS2XGS_CFG_SPIEL", "1", 0);
        setenv("TS2_LAUNCHER", "1", 0);   // as before on Android: no settings menu at start (it opens from the menu button)
        if (argc < 2)
        {
            static std::string elf = base + "/disc/inhalt/SLUS_203.14";
            // PAL APK (kit, assets/region.txt = pal): the start screen extracted SLES_508.77. Same as tools/ts2_starten.sh:
            // PAL save names mapped to the USA ones, game language from the phone's system language (en, fr, es, de, it)
            if (std::filesystem::exists(base + "/disc/inhalt/SLES_508.77", ec))
            {
                elf = base + "/disc/inhalt/SLES_508.77";
                setenv("PS2X_MC_ALIAS", "BESLES-50877=BASLUS-20314", 0);
                char loc[PROP_VALUE_MAX] = {};
                if (__system_property_get("persist.sys.locale", loc) <= 0) __system_property_get("ro.product.locale", loc);
                const char *sprache = nullptr;
                if (!std::strncmp(loc, "fr", 2)) sprache = "2";
                else if (!std::strncmp(loc, "es", 2)) sprache = "3";
                else if (!std::strncmp(loc, "de", 2)) sprache = "4";
                else if (!std::strncmp(loc, "it", 2)) sprache = "5";
                if (sprache) setenv("PS2X_LANGUAGE", sprache, 0);
            }
            static char *av[] = {argv[0], elf.data(), nullptr};
            argv = av; argc = 2;
        }
    }
#endif
#if !defined(__ANDROID__)
    // 22 Dec 2026 (user: shaders are prepared at installation or before the start, never while the game runs):
    // TS2_GS_PREPARE=1 = build the specialised draw shaders that are missing for this driver and these settings, then
    // exit. No game, no window. Setup and the start scripts run this before the game (gs_frontend.cpp, ts2gs_core.h).
    if (const char *prep = std::getenv("TS2_GS_PREPARE"); prep && *prep && *prep != '0')
    {
        const int rc = ps2xGsPrepareShaders();
        std::fflush(nullptr); std::_Exit(rc);
    }
#endif
    setupTerminateLogger();

    try
    {
        std::filesystem::path pathObj = getExecutablePath(argc, argv);

        std::string filePathStr = pathObj.string();
        std::string elfName = pathObj.filename().string();
        std::string normalizedId = normalizeGameId(elfName);

        std::string windowTitle = "PS2-Recomp | ";
        const char *gameName = getGameName(normalizedId);

#if !defined(PLATFORM_VITA)
        if (gameName)
        {
            windowTitle += std::string(gameName) + " | " + elfName;
        }
        else
#endif
        {
            windowTitle += elfName;
        }

        PS2Runtime runtime;
#if defined(PS2X_ENABLE_DEBUG_UI) && !defined(PLATFORM_VITA)
        // This hook is to prevent leak rlimgui deps to recompiler etc
        PS2DebugPanel debugPanel;
        runtime.setDebugUiCallbacks(
            [](PS2Runtime &rt, void *userData)
            {
                (void)rt;
                static_cast<PS2DebugPanel *>(userData)->initialize();
            },
            [](PS2Runtime &rt, void *userData)
            {
                static_cast<PS2DebugPanel *>(userData)->draw(rt);
            },
            [](PS2Runtime &rt, void *userData)
            {
                (void)rt;
                static_cast<PS2DebugPanel *>(userData)->shutdown();
            },
            &debugPanel);
#endif
        if (!runtime.initialize(windowTitle.c_str()))
        {
            std::cerr << "Failed to initialize PS2 runtime" << std::endl;
            return 1;
        }

        if (!runtime.loadELF(filePathStr))
        {
            std::cerr << "Failed to load ELF file: " << filePathStr << std::endl;
            return 1;
        }

        runtime.run();

#ifdef _DEBUG
        ps2_log::print_saved_location();
#endif
        std::cout.flush();
        std::cerr.flush();
        std::_Exit(0);
    }
    catch (const std::exception &e)
    {
        std::cerr << "[main] fatal exception: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "[main] fatal exception: unknown" << std::endl;
    }

    std::cout.flush();
    std::cerr.flush();
    std::_Exit(1);
}
