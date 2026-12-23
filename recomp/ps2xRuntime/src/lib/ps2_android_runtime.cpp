// TS2 Android (4 Dec 2026): window and input of the NativeActivity when the PCSX2 bridge (libps2xgs.so) draws the picture.
// raylib's InitWindow would put its own EGL surface on the window (a window takes only one producer), so with the bridge the
// runtime does not open a raylib window: it waits for the activity's ANativeWindow, hands it to the bridge, and reads the
// gamepad itself (Android key and motion events -> PS2 buttons + sticks -> ps2xgs_android_pad). Touch points go raw to the
// bridge (ps2xgs_android_touch), which owns the on-screen pad: layout, hit tests and drawing.
#if defined(__ANDROID__)
#include <android_native_app_glue.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/sensor.h>
#include <android/native_window.h>
#include <dlfcn.h>
#include <sched.h>
#include <dirent.h>
#include <unistd.h>
#include <chrono>
#include <cstring>
#include <vector>
#include <string>
#include <cstdlib>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

extern "C" struct android_app *GetAndroidApp(void);   // raylib (rcore_android.c)

namespace ps2xandroid
{
    using PadFn = void (*)(unsigned int, unsigned int, int);
    static PadFn s_pad = nullptr;
    using TouchFn = void (*)(int, const float *, float);
    static TouchFn s_touch = nullptr;
    static std::atomic<uint32_t> s_btns{0};
    static float s_ax[8] = {0, 0, 0, 0, 0, 0, 0, 0};   // lx ly rx ry l2 r2 hatx haty
    static bool s_da = false;
    using LookFn = void (*)(float, float);
    static LookFn s_look = nullptr;

    // Gyro aiming (4 Dec 2026): the gyroscope turns the view through the bridge's mouse path (ps2xgs_android_look), like
    // the gyro of a Switch or Steam Deck. The accelerometer tells which way the phone lies in landscape (gravity along the
    // device x axis: + = rotated left, - = rotated right). Rate in rad/s -> mouse counts: PS2X_GYRO (default 1 = the view
    // turns 1.5 times as far as the phone, 0 = off). Small rates are ignored (resting on a table).
    static ASensorEventQueue *s_sq = nullptr; static const ASensor *s_gyro = nullptr, *s_acc = nullptr;
    static float s_gx = 9.8f; static int64_t s_tGyro = 0;
    static float gyroFaktor() { static const float f = [] { const char *e = std::getenv("PS2X_GYRO"); return (e && *e) ? std::strtof(e, nullptr) : 1.0f; }(); return f; }
    static void sensorenAn(struct android_app *app)
    {
        if (s_sq || !app || !app->looper || gyroFaktor() <= 0.0f) return;
        ASensorManager *mgr = ASensorManager_getInstanceForPackage("io.github.destinity13.ts2crystalcut");
        if (!mgr) return;
        s_gyro = ASensorManager_getDefaultSensor(mgr, ASENSOR_TYPE_GYROSCOPE);
        s_acc = ASensorManager_getDefaultSensor(mgr, ASENSOR_TYPE_ACCELEROMETER);
        if (!s_gyro) { __android_log_print(ANDROID_LOG_INFO, "ps2x", "[android] no gyroscope"); return; }
        s_sq = ASensorManager_createEventQueue(mgr, app->looper, LOOPER_ID_USER, nullptr, nullptr);
        if (!s_sq) return;
        ASensorEventQueue_enableSensor(s_sq, s_gyro); ASensorEventQueue_setEventRate(s_sq, s_gyro, 5000);   // 200 Hz
        if (s_acc) { ASensorEventQueue_enableSensor(s_sq, s_acc); ASensorEventQueue_setEventRate(s_sq, s_acc, 20000); }
        __android_log_print(ANDROID_LOG_INFO, "ps2x", "[android] gyro aiming on (factor %.2f)", gyroFaktor());
    }
    static void sensorenLesen()
    {
        if (!s_sq) return;
        ASensorEvent ev[16]; ssize_t n;
        while ((n = ASensorEventQueue_getEvents(s_sq, ev, 16)) > 0)
            for (ssize_t i = 0; i < n; ++i)
            {
                if (ev[i].type == ASENSOR_TYPE_ACCELEROMETER) { s_gx = 0.9f * s_gx + 0.1f * ev[i].acceleration.x; continue; }
                if (ev[i].type != ASENSOR_TYPE_GYROSCOPE) continue;
                const int64_t t = ev[i].timestamp; const float dt = s_tGyro ? static_cast<float>(t - s_tGyro) * 1e-9f : 0.0f; s_tGyro = t;
                if (dt <= 0.0f || dt > 0.1f || !s_look) continue;
                const float sg = s_gx >= 0.0f ? 1.0f : -1.0f;
                float hoch = ev[i].vector.x * sg, quer = ev[i].vector.y * sg;      // rate about the screen's up axis / right axis
                const float tot = 0.03f;                                         // rad/s
                hoch = std::fabs(hoch) < tot ? 0.0f : hoch; quer = std::fabs(quer) < tot ? 0.0f : quer;
                if (hoch == 0.0f && quer == 0.0f) continue;
                const float k = 3900.0f * gyroFaktor() * dt;                    // 1 rad -> ~86 deg of view at the default sensitivity
                s_look(-hoch * k, -quer * k);
            }
    }

    // PS2 pad bits as used by the bridge (ps2xin): SELECT 0x1, L3 0x2, R3 0x4, START 0x8, UP 0x10, RIGHT 0x20, DOWN 0x40,
    // LEFT 0x80, L2 0x100, R2 0x200, L1 0x400, R1 0x800, TRI 0x1000, CIRCLE 0x2000, CROSS 0x4000, SQUARE 0x8000
    static uint32_t bitFuer(int32_t key)
    {
        switch (key)
        {
        case AKEYCODE_BUTTON_A: return 0x4000;
        case AKEYCODE_BUTTON_B: return 0x2000;
        case AKEYCODE_BUTTON_X: return 0x8000;
        case AKEYCODE_BUTTON_Y: return 0x1000;
        case AKEYCODE_BUTTON_L1: return 0x0400;
        case AKEYCODE_BUTTON_R1: return 0x0800;
        case AKEYCODE_BUTTON_L2: return 0x0100;
        case AKEYCODE_BUTTON_R2: return 0x0200;
        case AKEYCODE_BUTTON_THUMBL: return 0x0002;
        case AKEYCODE_BUTTON_THUMBR: return 0x0004;
        case AKEYCODE_BUTTON_START: return 0x0008;
        case AKEYCODE_BUTTON_SELECT: case AKEYCODE_BACK: return 0x0001;
        case AKEYCODE_DPAD_UP: return 0x0010;
        case AKEYCODE_DPAD_RIGHT: return 0x0020;
        case AKEYCODE_DPAD_DOWN: return 0x0040;
        case AKEYCODE_DPAD_LEFT: return 0x0080;
        default: return 0;
        }
    }
    static uint8_t achse(float v) { const int i = static_cast<int>(std::lround(128.0f + v * 127.0f)); return static_cast<uint8_t>(i < 0 ? 0 : (i > 255 ? 255 : i)); }

    static void senden()
    {
        if (!s_pad) return;
        uint32_t b = s_btns.load();
        if (s_ax[4] > 0.5f) b |= 0x0100;
        if (s_ax[5] > 0.5f) b |= 0x0200;
        if (s_ax[6] < -0.5f) b |= 0x0080; else if (s_ax[6] > 0.5f) b |= 0x0020;
        if (s_ax[7] < -0.5f) b |= 0x0010; else if (s_ax[7] > 0.5f) b |= 0x0040;
        const uint32_t a = achse(s_ax[0]) | (achse(s_ax[1]) << 8) | (achse(s_ax[2]) << 16) | (static_cast<uint32_t>(achse(s_ax[3])) << 24);
        s_pad(b, a, s_da ? 1 : 0);
    }

    static int32_t eingabe(struct android_app *, AInputEvent *ev)
    {
        const int32_t typ = AInputEvent_getType(ev), quelle = AInputEvent_getSource(ev);
        if (typ == AINPUT_EVENT_TYPE_KEY)
        {
            const uint32_t bit = bitFuer(AKeyEvent_getKeyCode(ev));
            if (!bit) return 0;
            if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_DOWN) s_btns.fetch_or(bit); else if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_UP) s_btns.fetch_and(~bit);
            s_da = true; senden();
            return 1;
        }
        if (typ == AINPUT_EVENT_TYPE_MOTION && (quelle & AINPUT_SOURCE_TOUCHSCREEN) == AINPUT_SOURCE_TOUCHSCREEN)
        {
            struct android_app *app = GetAndroidApp();
            const float w = (app && app->window) ? static_cast<float>(ANativeWindow_getWidth(app->window)) : 1.0f;
            const float h = (app && app->window) ? static_cast<float>(ANativeWindow_getHeight(app->window)) : 1.0f;
            const int32_t aktion = AMotionEvent_getAction(ev), art = aktion & AMOTION_EVENT_ACTION_MASK;
            const size_t weg = (aktion & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
            float p[30]; int n = 0;
            if (art != AMOTION_EVENT_ACTION_UP && art != AMOTION_EVENT_ACTION_CANCEL)
            {
                const size_t z = AMotionEvent_getPointerCount(ev);
                for (size_t i = 0; i < z && n < 10; ++i)
                {
                    if (art == AMOTION_EVENT_ACTION_POINTER_UP && i == weg) continue;
                    p[n * 3] = static_cast<float>(AMotionEvent_getPointerId(ev, i));
                    p[n * 3 + 1] = AMotionEvent_getX(ev, i) / w;
                    p[n * 3 + 2] = AMotionEvent_getY(ev, i) / h;
                    ++n;
                }
            }
            if (s_touch) s_touch(n, p, w / h);
            return 1;
        }
        if (typ == AINPUT_EVENT_TYPE_MOTION && ((quelle & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK || (quelle & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD))
        {
            s_ax[0] = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_X, 0);
            s_ax[1] = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_Y, 0);
            s_ax[2] = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_Z, 0);
            s_ax[3] = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RZ, 0);
            s_ax[4] = std::fmax(AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_LTRIGGER, 0), AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_BRAKE, 0));
            s_ax[5] = std::fmax(AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_RTRIGGER, 0), AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_GAS, 0));
            s_ax[6] = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HAT_X, 0);
            s_ax[7] = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HAT_Y, 0);
            s_da = true; senden();
            return 1;
        }
        return 0;
    }

    static void pumpe(int ms)
    {
        struct android_app *app = GetAndroidApp();
        if (!app) return;
        int ereignisse = 0; struct android_poll_source *quelle = nullptr;
        sensorenAn(app);
        int id;
        while ((id = ALooper_pollOnce(ms, nullptr, &ereignisse, reinterpret_cast<void **>(&quelle))) >= 0)
        {
            if (id == LOOPER_ID_USER) sensorenLesen();
            else if (quelle) quelle->process(app, quelle);
            ms = 0;
            if (app->destroyRequested) break;
        }
    }
}

// The activity's window (waits until Android created it). nullptr after 10 s.
void *ps2xAndroidFenster(int &breite, int &hoehe)
{
    struct android_app *app = GetAndroidApp();
    if (!app) return nullptr;
    app->onInputEvent = ps2xandroid::eingabe;
    for (int i = 0; i < 1000 && !app->window; ++i) ps2xandroid::pumpe(10);
    if (!app->window) return nullptr;
    breite = ANativeWindow_getWidth(app->window); hoehe = ANativeWindow_getHeight(app->window);
    __android_log_print(ANDROID_LOG_INFO, "ps2x", "[android] window %dx%d for the PCSX2 bridge", breite, hoehe);
    // The game runs at 60 Hz. On 90/120/144 Hz screens (AYN Thor: 120 Hz) Android otherwise keeps the high rate and the
    // 60 fps frames land unevenly (judder, VSync waits that cost frames). ANativeWindow_setFrameRate (API 30, the Android
    // frame pacing recommendation) asks for a 60 Hz mode or an exact multiple. PS2X_ANDROID_HZ=0 = off.
    {
        const char *e = std::getenv("PS2X_ANDROID_HZ");
        const float hz = (e && *e) ? std::strtof(e, nullptr) : 60.0f;
        if (hz > 0.0f)
        {
            // through dlsym from libandroid.so like the ADPF calls (the runtime library does not link libandroid itself)
            using SetFrameRateFn = int32_t (*)(ANativeWindow *, float, int8_t);
            static SetFrameRateFn setRate = [] { void *h = dlopen("libandroid.so", RTLD_NOW); return h ? reinterpret_cast<SetFrameRateFn>(dlsym(h, "ANativeWindow_setFrameRate")) : nullptr; }();
            const int r = setRate ? setRate(app->window, hz, ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_FIXED_SOURCE) : -999;
            __android_log_print(ANDROID_LOG_INFO, "ps2x", "[android] frame rate %.0f Hz requested (%d)", hz, r);
        }
    }
    return app->window;
}
// StartActivity writes files/gamepad_da when a real gamepad is connected at start (built-in controls of handhelds like the
// AYN Thor, or a paired controller): the bridge then hides the touch buttons until the screen is touched.
void ps2xAndroidPadZiel(void *fn)
{
    ps2xandroid::s_pad = reinterpret_cast<ps2xandroid::PadFn>(fn);
    const char *home = std::getenv("HOME");
    if (home && *home && access((std::string(home) + "/gamepad_da").c_str(), F_OK) == 0)
    {
        ps2xandroid::s_da = true;
        ps2xandroid::senden();
        __android_log_print(ANDROID_LOG_INFO, "ps2x", "[android] gamepad present at start, touch buttons hidden");
    }
}
void ps2xAndroidTouchZiel(void *fn) { ps2xandroid::s_touch = reinterpret_cast<ps2xandroid::TouchFn>(fn); }
// Frame pacing hint (5 Dec 2026, level profile j3180: 48 fps in Siberia while the CPU cores ran at 1-2.2 GHz of 3.5-4.3):
// Android's performance hint API (ADPF, API 33+) tells the scheduler the game's threads must finish a frame in 16.7 ms,
// so it raises the clocks and moves them to the big cores instead of guessing from load. Called by the EE at every
// VBlank; reports the real time between VBlanks. Threads: GameThread (EE + VU1 worker), GS, CPU Thread (MTGS), found by
// name 5 s after the first call. Loaded with dlsym (minSdk 31). PS2X_ADPF=0 = off.
void ps2xAndroidVblankHint()
{
    using Mgr = void; using Sess = void;
    using GetMgrFn = Mgr *(*)(); using CreateFn = Sess *(*)(Mgr *, const int32_t *, size_t, int64_t);
    using ReportFn = int (*)(Sess *, int64_t); using SetFn = int (*)(Sess *, const int32_t *, size_t);
    static bool aus = [] { const char *e = std::getenv("PS2X_ADPF"); return e && *e == '0'; }();
    if (aus) return;
    static GetMgrFn getMgr = nullptr; static CreateFn create = nullptr; static ReportFn report = nullptr; static SetFn setThreads = nullptr;
    static Sess *sess = nullptr; static int stufe = 0;
    static auto t0 = std::chrono::steady_clock::now(); static auto letzte = t0;
    const auto jetzt = std::chrono::steady_clock::now();
    if (stufe == 0)
    {
        stufe = 1;
        if (void *h = dlopen("libandroid.so", RTLD_NOW))
        {
            getMgr = reinterpret_cast<GetMgrFn>(dlsym(h, "APerformanceHint_getManager"));
            create = reinterpret_cast<CreateFn>(dlsym(h, "APerformanceHint_createSession"));
            report = reinterpret_cast<ReportFn>(dlsym(h, "APerformanceHint_reportActualWorkDuration"));
            setThreads = reinterpret_cast<SetFn>(dlsym(h, "APerformanceHint_setThreads"));
        }
        if (!getMgr || !create || !report) { aus = true; __android_log_print(ANDROID_LOG_INFO, "ps2x", "[android] no performance hint API"); return; }
    }
    if (stufe == 1 && jetzt - t0 > std::chrono::seconds(5))
    {
        stufe = 2;
        std::vector<int32_t> tids;
        if (DIR *d = opendir("/proc/self/task"))
        {
            while (dirent *e = readdir(d))
            {
                if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
                char pfad[64], name[32] = {}; std::snprintf(pfad, sizeof pfad, "/proc/self/task/%s/comm", e->d_name);
                if (FILE *f = std::fopen(pfad, "r")) { if (std::fgets(name, sizeof name, f)) {} std::fclose(f); }
                if (!std::strncmp(name, "GameThread", 10) || !std::strncmp(name, "GS", 2) || !std::strncmp(name, "CPU Thread", 10))
                {
                    const int tid = std::atoi(e->d_name); tids.push_back(static_cast<int32_t>(tid));
                    // PS2X_ANDROID_KERNE=1 (test): game threads (EE, VU1) on the fastest cores, GS/MTGS on the next ones.
                    // The fastest cores are the ones with the highest cpuinfo_max_freq (OnePlus 13: cpu6/7 4.32 GHz).
                    static const bool kerne = [] { const char *k = std::getenv("PS2X_ANDROID_KERNE"); return k && *k == '1'; }();
                    if (kerne)
                    {
                        static cpu_set_t gross, mittel; static bool init = false;
                        if (!init)
                        {
                            init = true; CPU_ZERO(&gross); CPU_ZERO(&mittel); long mx = 0, f[16] = {};
                            for (int c = 0; c < 16; ++c) { char q[96]; std::snprintf(q, sizeof q, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
                                if (FILE *ff = std::fopen(q, "r")) { if (std::fscanf(ff, "%ld", &f[c]) != 1) f[c] = 0; std::fclose(ff); } if (f[c] > mx) mx = f[c]; }
                            for (int c = 0; c < 16; ++c) if (f[c]) { if (f[c] == mx) CPU_SET(c, &gross); else CPU_SET(c, &mittel); }
                        }
                        const bool spiel = !std::strncmp(name, "GameThread", 10);
                        const int r = sched_setaffinity(tid, sizeof(cpu_set_t), spiel ? &gross : &mittel);
                        __android_log_print(ANDROID_LOG_INFO, "ps2x", "[android] %s (%d) -> %s cores %s", name, tid, spiel ? "fastest" : "other", r == 0 ? "ok" : "refused");
                    }
                }
            }
            closedir(d);
        }
        if (tids.empty()) tids.push_back(static_cast<int32_t>(gettid()));
        if (Mgr *m = getMgr()) sess = create(m, tids.data(), tids.size(), 16666667);
        __android_log_print(ANDROID_LOG_INFO, "ps2x", "[android] performance hint session %s for %zu threads", sess ? "on" : "failed", tids.size());
        if (!sess) { aus = true; return; }
    }
    const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(jetzt - letzte).count(); letzte = jetzt;
    if (sess && ns > 1000000 && ns < 500000000) report(sess, ns);
    (void)setThreads;
}
void ps2xAndroidLookZiel(void *fn) { ps2xandroid::s_look = reinterpret_cast<ps2xandroid::LookFn>(fn); }
void ps2xAndroidPumpe(int ms) { ps2xandroid::pumpe(ms); }
#endif // __ANDROID__
