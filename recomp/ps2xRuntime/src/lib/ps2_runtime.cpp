#include "runtime/ts2_prof.h"
#ifndef _WIN32
#include <pthread.h>
#endif
#include <map>
#include "ps2x/iop/spu_bridge.h"
#include "runtime/ps2x_simd.h"
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include "ps2_runtime.h"
#include "ps2_log.h"
#include "ps2_stubs.h"
#include "ps2_syscalls.h"
#include "game_overrides.h"
#include "ps2_runtime_macros.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ee_scheduler.h"
#include "ThreadNaming.h"
#include "Kernel/Stubs/Audio.h"
#include "Kernel/Stubs/GS.h"
#include "Kernel/Stubs/MPEG.h"
#include "ps2_host_backend.h"
#include "ps2_iop_host.h"
#include "ps2x/iop/iop_subsystem.h"

#include <iostream>
#include <stdexcept>
#include <fstream>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <chrono>
#include <time.h>
#include <atomic>
#include <thread>
#include <deque>
#include <functional>
#include <condition_variable>
#include <unordered_map>
#include <sstream>
#include "ps2_callring.h"

// 16 Dec 2026 (user: "new techniques, not only PS2 ones"): the program's code on 2 MB pages. The game binary is ~80 MB of
// code (recompiled game + runtime); with 4 KB pages the CPU spends time on instruction TLB misses. Same technique as
// Chromium, Node, Postgres and Facebook's "hot text on huge pages" (Intel iodlr): at start-up, before any thread runs, the
// 2 MB-aligned part of the code segment is copied into anonymous memory backed by huge pages and moved over the original
// with mremap (atomic; the bytes are identical, so the running code goes on unchanged). If anything fails, nothing
// changes. PS2X_HUGETEXT=0 = off (profiling with TS2_PROF needs it off: the code then no longer belongs to the file).
#if defined(__linux__) && defined(__x86_64__)
#include <sys/mman.h>
#include <link.h>
#ifndef MADV_COLLAPSE
#define MADV_COLLAPSE 25
#endif
namespace
{
    struct Ps2xHugeText
    {
        Ps2xHugeText()
        {
            if (const char *e = std::getenv("PS2X_HUGETEXT"); e && *e == '0') return;
            uintptr_t r[2] = {0, 0};
            dl_iterate_phdr([](dl_phdr_info *info, size_t, void *d) -> int {
                uintptr_t *out = static_cast<uintptr_t *>(d);
                for (int i = 0; i < info->dlpi_phnum; ++i)
                {
                    const auto &ph = info->dlpi_phdr[i];
                    if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X)) { out[0] = info->dlpi_addr + ph.p_vaddr; out[1] = out[0] + ph.p_memsz; break; }
                }
                return 1;   // only the first object: the executable itself
            }, r);
            const uintptr_t H = uintptr_t(2) << 20;
            const uintptr_t a = (r[0] + H - 1) & ~(H - 1), b = r[1] & ~(H - 1);
            if (!r[0] || b <= a || b - a < 4 * H) return;
            const size_t n = b - a;
            void *tmp = mmap(nullptr, n + H, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (tmp == MAP_FAILED) return;
            const uintptr_t t = (reinterpret_cast<uintptr_t>(tmp) + H - 1) & ~(H - 1);
            madvise(reinterpret_cast<void *>(t), n, MADV_HUGEPAGE);
            std::memcpy(reinterpret_cast<void *>(t), reinterpret_cast<const void *>(a), n);
            madvise(reinterpret_cast<void *>(t), n, MADV_COLLAPSE);   // Linux 6.1+; older kernels: khugepaged / fault-time THP
            if (mprotect(reinterpret_cast<void *>(t), n, PROT_READ | PROT_EXEC) != 0) { munmap(tmp, n + H); return; }
            if (mremap(reinterpret_cast<void *>(t), n, n, MREMAP_MAYMOVE | MREMAP_FIXED, reinterpret_cast<void *>(a)) == MAP_FAILED)
            { munmap(tmp, n + H); return; }
            const uintptr_t s0 = reinterpret_cast<uintptr_t>(tmp), s1 = s0 + n + H;
            if (t > s0) munmap(tmp, t - s0);
            if (s1 > t + n) munmap(reinterpret_cast<void *>(t + n), s1 - (t + n));
            std::fprintf(stderr, "[ps2x] code on 2 MB pages: %zu MB of %zu MB\n", n >> 20, size_t((r[1] - r[0]) >> 20));
        }
    } s_ps2xHugeText;
}
#endif
PS2CallRingEntry g_ps2xCallRing[4096];
std::atomic<uint32_t> g_ps2xCallRingPos{0};
uint32_t ps2xEeLoopCycles() noexcept;
uint32_t ps2xEeCallCycles() noexcept;

extern std::atomic<bool> g_ps2xSkipDraws;
extern std::atomic<bool> g_ps2xKoopVu1Aus;   // ps2_memory.cpp: a hidden co-op player's part of the picture
bool ps2xGsBridgeActive(); // gs_frontend.cpp (globaler Namensraum)
void ps2xGsBridgeFlush();  // gs_frontend.cpp (globaler Namensraum)
namespace
{
    // SOTC_SKIP_VU1_NODRAW=1: skip VU1 programs during the lead-in (drawing off).
    inline bool ps2xSkipVu1WhileNoDraw()
    {
        static const bool enabled = [] {
            const char *e = std::getenv("SOTC_SKIP_VU1_NODRAW");
            return e && *e && std::atoi(e) != 0 && !ps2xGsBridgeActive(); // "0" means off; never with the PCSX2 GS
        }();
        return enabled && g_ps2xSkipDraws.load(std::memory_order_relaxed);
    }
    // Online story co-op (p49, see g_ps2xKoopVu1Aus): the VU1 programs that make vertices are not started for players this PC does not show.
    // The micro program of TimeSplitters 2 (USA and PAL are the same bytes) has 19 entries: 0x0000 to 0x35C0 always make vertices, 0x3CB8 to
    // 0x3EE8 only prepare VU1 memory, 0x3FD0 sends a finished GS packet (registers, the scissor marks of ps2xKoopMarkenFix, sprites). Counted
    // over 15 million programs in two levels (j5397). Only the first group is left out. TS2_KOOP_VU1DROP=0 = run everything.
    inline bool ps2xSkipVu1Koop(uint32_t startPC)
    {
        static const bool an = [] { const char *e = std::getenv("TS2_KOOP_VU1DROP"); return !(e && *e == '0'); }();
        static bool weggelassen = false;   // for MSCNT: it goes on with the program before it (TS2 never uses it)
        if (startPC != ~0u) weggelassen = an && startPC < 0x3CB8u && g_ps2xKoopVu1Aus.load(std::memory_order_relaxed);
        return weggelassen;
    }
}

namespace ps2_stubs
{
    void resetSifState();
}

#define ELF_MAGIC 0x464C457F // "\x7FELF" in little endian
#define ET_EXEC 2            // Executable file
#define EM_MIPS 8            // MIPS architecture
#define PT_LOAD 1            // Loadable segment

static constexpr int FB_WIDTH = 640;
static constexpr int FB_HEIGHT = 512;
static constexpr int DEFAULT_DISPLAY_HEIGHT = 448;
static constexpr uint32_t DEFAULT_FB_SIZE = FB_WIDTH * FB_HEIGHT * 4;
static constexpr uint32_t DEFAULT_FB_ADDR = (PS2_RAM_SIZE - DEFAULT_FB_SIZE - 0x10000u);
#if defined(PLATFORM_VITA)
static constexpr int HOST_WINDOW_WIDTH = 960;
static constexpr int HOST_WINDOW_HEIGHT = 544;
#else
static constexpr int HOST_WINDOW_WIDTH = FB_WIDTH;
static constexpr int HOST_WINDOW_HEIGHT = DEFAULT_DISPLAY_HEIGHT;
#endif
struct ElfHeader
{
    uint32_t magic;
    uint8_t elf_class;
    uint8_t endianness;
    uint8_t version;
    uint8_t os_abi;
    uint8_t abi_version;
    uint8_t padding[7];
    uint16_t type;
    uint16_t machine;
    uint32_t version2;
    uint32_t entry;
    uint32_t phoff;
    uint32_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
};

struct ProgramHeader
{
    uint32_t type;
    uint32_t offset;
    uint32_t vaddr;
    uint32_t paddr;
    uint32_t filesz;
    uint32_t memsz;
    uint32_t flags;
    uint32_t align;
};

namespace
{
    constexpr uint32_t kGuestHeapDefaultBase = 0x00100000u;
    constexpr uint32_t kGuestHeapDefaultAlignment = 16u;
    constexpr uint32_t kGuestHeapSafetyPad = 0x1000u;
    constexpr uint32_t kGuestHeapHardLimit = 0x01F00000u;

    constexpr uint32_t COP0_CAUSE_EXCCODE_MASK = 0x0000007Cu;
    constexpr uint32_t COP0_CAUSE_BD = 0x80000000u;
    constexpr uint32_t COP0_STATUS_EXL = 0x00000002u;
    constexpr uint32_t COP0_STATUS_BEV = 0x00400000u;
    constexpr uint32_t EXCEPTION_VECTOR_GENERAL = 0x80000080u;
    constexpr uint32_t EXCEPTION_VECTOR_TLB_REFILL = 0x80000000u;
    constexpr uint32_t EXCEPTION_VECTOR_BOOT = 0xBFC00200u;

    struct DispatchHistory
    {
        std::array<uint32_t, 64> pcs{};
        uint32_t next = 0u;
        bool wrapped = false;
    };

    thread_local DispatchHistory g_dispatchHistory;

    bool computeFileCrc32(const std::string &path, uint32_t &crcOut)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
        {
            return false;
        }

        static const std::array<uint32_t, 256> table = []
        {
            std::array<uint32_t, 256> values{};
            for (uint32_t i = 0; i < values.size(); ++i)
            {
                uint32_t value = i;
                for (uint32_t bit = 0; bit < 8; ++bit)
                {
                    value = (value & 1u) ? (0xEDB88320u ^ (value >> 1u)) : (value >> 1u);
                }
                values[i] = value;
            }
            return values;
        }();

        uint32_t crc = 0xFFFFFFFFu;
        std::array<uint8_t, 16 * 1024> buffer{};
        while (file.good())
        {
            file.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const std::streamsize count = file.gcount();
            for (std::streamsize i = 0; i < count; ++i)
            {
                crc = table[(crc ^ buffer[static_cast<size_t>(i)]) & 0xFFu] ^ (crc >> 8u);
            }
        }
        if (file.bad())
        {
            return false;
        }
        crcOut = ~crc;
        return true;
    }

    void pushDispatchPc(uint32_t pc)
    {
        DispatchHistory &h = g_dispatchHistory;
        h.pcs[h.next] = pc;
        h.next = (h.next + 1u) % static_cast<uint32_t>(h.pcs.size());
        if (h.next == 0u)
        {
            h.wrapped = true;
        }
    }

    std::string formatDispatchHistory()
    {
        const DispatchHistory &h = g_dispatchHistory;
        const uint32_t count = h.wrapped ? static_cast<uint32_t>(h.pcs.size()) : h.next;
        if (count == 0u)
        {
            return "(empty)";
        }

        std::ostringstream oss;
        bool first = true;
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint32_t idx = (h.next + h.pcs.size() - count + i) % static_cast<uint32_t>(h.pcs.size());
            if (!first)
            {
                oss << " -> ";
            }
            first = false;
            oss << "0x" << std::hex << h.pcs[idx];
        }
        return oss.str();
    }

    uint32_t selectExceptionVector(const R5900Context *ctx, bool tlbRefill)
    {
        if (ctx->cop0_status & COP0_STATUS_BEV)
        {
            return EXCEPTION_VECTOR_BOOT;
        }
        return tlbRefill ? EXCEPTION_VECTOR_TLB_REFILL : EXCEPTION_VECTOR_GENERAL;
    }

    void seedVu0IdleSuccess(R5900Context *ctx)
    {
        if (!ctx)
        {
            return;
        }

        ctx->vu0_clip_flags = 0;
        ctx->vu0_clip_flags2 = 0;
        ctx->vu0_mac_flags = 0;
        ctx->vu0_status = 0;
        ctx->vu0_q = 1.0f;
        ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(0x3F800000));
        ctx->vu0_vpu_stat = 0;
        ctx->vu0_vpu_stat2 = 0;
    }

    void copyVu0ContextToState(const R5900Context *ctx, VU1State &state)
    {
        std::memset(&state, 0, sizeof(state));

        for (uint32_t i = 0; i < 32u; ++i)
        {
            _mm_storeu_ps(state.vf[i], ctx->vu0_vf[i]);
        }
        for (uint32_t i = 0; i < 16u; ++i)
        {
            state.vi[i] = static_cast<int16_t>(ctx->vi[i]);
        }

        _mm_storeu_ps(state.acc, ctx->vu0_acc);
        state.q = ctx->vu0_q;
        state.p = ctx->vu0_p;
        state.i = ctx->vu0_i;
        alignas(16) uint32_t rWords[4]{};
        _mm_storeu_si128(reinterpret_cast<__m128i *>(rWords), _mm_castps_si128(ctx->vu0_r));
        state.r = 0x3F800000u | (rWords[0] & 0x007FFFFFu);
        state.pc = ctx->vu0_pc;
        state.mac = ctx->vu0_mac_flags;
        state.clip = ctx->vu0_clip_flags;
        state.status = ctx->vu0_status;
        state.itop = ctx->vu0_itop;
        state.dBitEnabled = (ctx->vu0_fbrst & (1u << 2)) != 0u;
        state.tBitEnabled = (ctx->vu0_fbrst & (1u << 3)) != 0u;

        state.vf[0][0] = 0.0f;
        state.vf[0][1] = 0.0f;
        state.vf[0][2] = 0.0f;
        state.vf[0][3] = 1.0f;
        state.vi[0] = 0;
    }

    void copyVu0StateToContext(const VU1State &state, R5900Context *ctx)
    {
        for (uint32_t i = 0; i < 32u; ++i)
        {
            ctx->vu0_vf[i] = _mm_loadu_ps(state.vf[i]);
        }
        for (uint32_t i = 0; i < 16u; ++i)
        {
            ctx->vi[i] = static_cast<uint16_t>(state.vi[i]);
        }

        ctx->vu0_acc = _mm_loadu_ps(state.acc);
        ctx->vu0_q = state.q;
        ctx->vu0_p = state.p;
        ctx->vu0_i = state.i;
        ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(state.r)));
        ctx->vu0_mac_flags = state.mac;
        ctx->vu0_clip_flags = state.clip;
        ctx->vu0_clip_flags2 = state.clip;
        ctx->vu0_status = static_cast<uint16_t>(state.status);
        ctx->vu0_itop = state.itop;
        ctx->vu0_pc = state.pc;
        ctx->vu0_tpc = state.pc;
        ctx->vu0_vpu_stat = (ctx->vu0_vpu_stat & 0xFF00u) | (state.stoppedByD ? (1u << 1) : 0u) | (state.stoppedByT ? (1u << 2) : 0u);
        ctx->vu0_vpu_stat2 = 0;

        ctx->vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
        ctx->vi[0] = 0;
    }

    void raiseCop0Exception(R5900Context *ctx, uint32_t exceptionCode, bool tlbRefill = false)
    {
        if (ctx->in_delay_slot)
        {
            ctx->cop0_epc = ctx->branch_pc;
            ctx->cop0_cause = (ctx->cop0_cause & ~COP0_CAUSE_EXCCODE_MASK) |
                              ((exceptionCode << 2) & COP0_CAUSE_EXCCODE_MASK) |
                              COP0_CAUSE_BD;
        }
        else
        {
            ctx->cop0_epc = ctx->pc;
            ctx->cop0_cause = (ctx->cop0_cause & ~(COP0_CAUSE_EXCCODE_MASK | COP0_CAUSE_BD)) |
                              ((exceptionCode << 2) & COP0_CAUSE_EXCCODE_MASK);
        }

        ctx->cop0_status |= COP0_STATUS_EXL;
        ctx->pc = selectExceptionVector(ctx, tlbRefill);
        ctx->in_delay_slot = false;
    }

    std::filesystem::path normalizeAbsolutePath(const std::filesystem::path &path)
    {
        if (path.empty())
        {
            return {};
        }

#if defined(PLATFORM_VITA)
        const std::string generic = path.generic_string();
        const std::size_t colon = generic.find(':');
        if (colon != std::string::npos && colon != 0u)
        {
            const std::size_t slash = generic.find_first_of("/\\");
            if (slash == std::string::npos || colon < slash)
            {
                return path.lexically_normal();
            }
        }
#endif

        std::error_code ec;
        const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
        if (ec)
        {
            return path.lexically_normal();
        }
        return absolute.lexically_normal();
    }

    PS2Runtime::IoPaths &runtimeIoPaths()
    {
        static PS2Runtime::IoPaths paths = []()
        {
            PS2Runtime::IoPaths defaults;
            std::error_code ec;
            const std::filesystem::path cwd = std::filesystem::current_path(ec);
            defaults.elfDirectory = ec ? std::filesystem::path(".") : cwd.lexically_normal();
            defaults.hostRoot = defaults.elfDirectory;
            defaults.cdRoot = defaults.elfDirectory;
            defaults.mcRoot = defaults.elfDirectory / "mc0";
            return defaults;
        }();

        return paths;
    }

    std::string readGuestPrintableString(const uint8_t *rdram, uint32_t addr, size_t maxLen)
    {
        std::string out;
        if (!rdram || maxLen == 0)
        {
            return out;
        }

        out.reserve(std::min<size_t>(maxLen, 64));
        for (size_t i = 0; i < maxLen; ++i)
        {
            const char ch = static_cast<char>(rdram[(addr + static_cast<uint32_t>(i)) & PS2_RAM_MASK]);
            if (ch == '\0')
            {
                break;
            }
            if (ch >= 0x20 && ch < 0x7F)
            {
                out.push_back(ch);
            }
            else
            {
                out.push_back('.');
            }
        }
        return out;
    }
}

static void UploadFrame(Texture2D &tex, PS2Runtime *rt, uint32_t &outWidth, uint32_t &outHeight)
{
    static uint64_t s_lastPresentationTick = std::numeric_limits<uint64_t>::max();
    static bool s_hasLatchedInitialFrame = false;
    static uint32_t s_lastDisplayFbp = std::numeric_limits<uint32_t>::max();
    static uint32_t s_lastSourceFbp = std::numeric_limits<uint32_t>::max();
    static bool s_lastPreferred = false;
    static uint32_t s_lastWidth = 0u;
    static uint32_t s_lastHeight = 0u;
    static bool s_hasUploadedFrame = false;
    static std::vector<uint8_t> s_scratch;
    static std::vector<uint8_t> s_uploadBuffer(DEFAULT_FB_SIZE, 0u);

    // With the PCSX2 GS its window draws: no longer assemble our old picture from graphics memory (saved ~7 % CPU)
    if (ps2xGsBridgeActive())
    {
        outWidth = FB_WIDTH;
        outHeight = DEFAULT_DISPLAY_HEIGHT;
        return;
    }
    const uint64_t currentTick = rt->eeScheduler().currentVSyncTick();
    const bool needsLatch = !s_hasLatchedInitialFrame || currentTick != s_lastPresentationTick;
    if (needsLatch)
    {
        rt->gs().latchHostPresentationFrame();
        s_lastPresentationTick = currentTick;
        s_hasLatchedInitialFrame = true;
    }
    else if (s_hasUploadedFrame)
    {
        outWidth = (s_lastWidth != 0u) ? s_lastWidth : FB_WIDTH;
        outHeight = (s_lastHeight != 0u) ? s_lastHeight : DEFAULT_DISPLAY_HEIGHT;
        return;
    }

    s_scratch.clear();
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t displayFbp = 0u;
    uint32_t sourceFbp = 0u;
    bool usedPreferredDisplaySource = false;
    if (!rt->gs().copyLatchedHostPresentationFrame(s_scratch,
                                                   width,
                                                   height,
                                                   &displayFbp,
                                                   &sourceFbp,
                                                   &usedPreferredDisplaySource))
    {
        Image blank = GenImageColor(FB_WIDTH, FB_HEIGHT, MAGENTA);
        UpdateTexture(tex, blank.data);
        UnloadImage(blank);
        outWidth = FB_WIDTH;
        outHeight = DEFAULT_DISPLAY_HEIGHT;
        s_lastWidth = outWidth;
        s_lastHeight = outHeight;
        s_hasUploadedFrame = true;
        return;
    }

    PS2_IF_AGRESSIVE_LOGS({
        static uint32_t s_uploadDebugCount = 0u;
        if (s_uploadDebugCount < 128u ||
            displayFbp != s_lastDisplayFbp ||
            sourceFbp != s_lastSourceFbp ||
            usedPreferredDisplaySource != s_lastPreferred ||
            width != s_lastWidth ||
            height != s_lastHeight)
        {
            std::cout << "[frame:upload] idx=" << s_uploadDebugCount
                      << " tick=" << currentTick
                      << " displayFbp=" << displayFbp
                      << " sourceFbp=" << sourceFbp
                      << " size=" << width << "x" << height
                      << " preferred=" << static_cast<uint32_t>(usedPreferredDisplaySource ? 1u : 0u)
                      << std::endl;
        }
        ++s_uploadDebugCount;
    });
    s_lastDisplayFbp = displayFbp;
    s_lastSourceFbp = sourceFbp;
    s_lastPreferred = usedPreferredDisplaySource;
    s_lastWidth = width;
    s_lastHeight = height;

    std::fill(s_uploadBuffer.begin(), s_uploadBuffer.end(), 0u);
    if (!s_scratch.empty() && width != 0u && height != 0u)
    {
        const uint32_t copyWidth = std::min<uint32_t>(width, FB_WIDTH);
        const uint32_t copyHeight = std::min<uint32_t>(height, FB_HEIGHT);
        const size_t srcRowBytes = static_cast<size_t>(width) * 4u;
        const size_t dstRowBytes = static_cast<size_t>(FB_WIDTH) * 4u;
        const size_t copyRowBytes = static_cast<size_t>(copyWidth) * 4u;
        for (uint32_t y = 0; y < copyHeight; ++y)
        {
            const size_t srcOffset = static_cast<size_t>(y) * srcRowBytes;
            const size_t dstOffset = static_cast<size_t>(y) * dstRowBytes;
            if (srcOffset + copyRowBytes > s_scratch.size() ||
                dstOffset + copyRowBytes > s_uploadBuffer.size())
            {
                break;
            }
            std::memcpy(s_uploadBuffer.data() + dstOffset, s_scratch.data() + srcOffset, copyRowBytes);
        }
    }

    UpdateTexture(tex, s_uploadBuffer.data());
    outWidth = width;
    outHeight = height;
    s_hasUploadedFrame = true;
}

PS2Runtime::PS2Runtime()
{
    m_iopHost = std::make_unique<PS2IopHostAdapter>(*this);
    m_iopSubsystem = std::make_unique<ps2x::iop::IopSubsystem>(*m_iopHost);

    m_eeScheduler = std::make_unique<EeScheduler>(*this);

    // Assign rather than memset: R5900Context's constructor zeroes itself and
    // then applies the COP0 reset values, which a memset here would discard.
    m_cpuContext = R5900Context{};

    // R0 is always zero in MIPS
    m_cpuContext.r[0] = _mm_set1_epi32(0);
    m_cpuContext.vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
    m_cpuContext.vu0_q = 1.0f;
    m_cpuContext.vu0_r = _mm_castsi128_ps(_mm_set1_epi32(0x3F800000));

    // Stack pointer (SP) and global pointer (GP) will be set by the loaded ELF

    m_loadedModules.clear();
    m_guestHeapBlocks.clear();
    m_guestHeapBase = kGuestHeapDefaultBase;
    m_guestHeapEnd = kGuestHeapDefaultBase;
    m_guestHeapLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    m_guestHeapSuggestedBase = kGuestHeapDefaultBase;
    m_guestHeapConfigured = false;
    m_asyncCallbackStackFloor = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    m_asyncCallbackStackTop = PS2_RAM_SIZE;
}

void PS2Runtime::setDebugUiCallbacks(DebugUiCallback initCallback,
                                     DebugUiCallback drawCallback,
                                     DebugUiCallback shutdownCallback,
                                     void *userData)
{
    if (m_debugUiInitialized && m_debugUiShutdownCallback)
    {
        m_debugUiShutdownCallback(*this, m_debugUiUserData);
        m_debugUiInitialized = false;
    }

    m_debugUiInitCallback = initCallback;
    m_debugUiDrawCallback = drawCallback;
    m_debugUiShutdownCallback = shutdownCallback;
    m_debugUiUserData = userData;
}


// ---- MTVU (PS2X_MTVU=1): VIF1 + VU1 on their own thread, like PCSX2's MTVU ------------------------------
// The EE thread only copies the VIF1 DMA data and carries on; unpacking, VU1 programs and their GIF packets
// are done by the worker in order. Waiting only happens where the EE depends on it (ps2xVu1Fence) and per VSync.
extern std::atomic<bool> g_ps2xVu1Pending;
extern thread_local bool g_ps2xOnVu1Worker;
extern void (*g_ps2xVu1Sync)();

// ---- Diagnosis PS2X_FLOATLOG=1: floating-point special cases with guest PC (see ps2_runtime_macros.h) ----
void (*g_ps2xFloatHook)(int kind, float a, float b, float r) = nullptr;
extern R5900Context *g_ps2xCurCtx;
namespace
{
    void ps2xFloatLog(int kind, float a, float b, float r)
    {
        const uint32_t ur = std::bit_cast<uint32_t>(r) & 0x7FFFFFFFu;
        const bool exp255 = (ur & 0x7F800000u) == 0x7F800000u;
        const bool huge = ur >= 0x7B800000u; // |r| >= 2^120
        const bool divZero = kind == 4 || kind == 7;
        const bool negRoot = (kind == 6 && std::signbit(a)) || (kind == 8 && std::signbit(b));
        if (!(exp255 || huge || divZero || negRoot))
            return;
        static const char *kKind[] = {"?", "add", "sub", "mul", "div/0", "div", "sqrt", "rsqrt/0", "rsqrt"};
        static std::map<std::pair<uint32_t, int>, uint32_t> s_seen;
        static std::mutex s_m;
        static uint64_t s_total = 0;
        const uint32_t pc = g_ps2xCurCtx ? g_ps2xCurCtx->pc : 0u;
        std::lock_guard<std::mutex> lk(s_m);
        const uint32_t n = ++s_seen[{pc, kind}];
        ++s_total;
        if (n <= 2 || (s_total & (s_total - 1)) == 0)
            std::fprintf(stderr, "[FLOAT] pc=%08x %s a=%g(%08x) b=%g(%08x) -> %g(%08x)  #%u at this place, %llu total\n", pc,
                         kKind[kind], a, std::bit_cast<uint32_t>(a), b, std::bit_cast<uint32_t>(b), r, std::bit_cast<uint32_t>(r), n,
                         static_cast<unsigned long long>(s_total));
    }
    struct FloatLogInit { FloatLogInit() { if (std::getenv("PS2X_FLOATLOG")) g_ps2xFloatHook = &ps2xFloatLog; } } s_floatLogInit;
}
namespace ps2x_mtvu
{
    static std::mutex g_mutex;
    static std::condition_variable g_cvWork, g_cvIdle;
    static std::thread g_thread;
    static std::deque<std::function<void()>> g_jobs;
    static bool g_running = false, g_quit = false, g_started = false;
    std::atomic<uint32_t> g_fbrst{0};    // VU0 FBRST at the time of handover (D/T bit enable)
    std::atomic<uint32_t> g_stopBits{0}; // D/T stop of the last program
    static std::atomic<uint64_t> g_waits{0}, g_jobCount{0}, g_waitUs{0}, g_busyUs{0}, g_cpuUs{0};
    static bool statAn() { static const bool on = [] { const char *e = std::getenv("PS2X_MTVU_STAT"); return e && *e == '1'; }(); return on; }   // 1.4.3
    // PS2X_MTVU_SPIN=<us>: spin this long before sleeping on the condition variable, on both sides of the handover
    // (like PCSX2's MTVU WorkSema::WaitForWorkWithSpin / WaitForEmptyWithSpin). On ARM phones waking a sleeping thread
    // through the futex costs tens of microseconds, and TS2 hands over thousands of VU1 jobs per frame. 0 = off (PC default).
    static std::atomic<bool> g_haveJobs{false};
    static int spinUs() { static const int us = [] { const char *e = std::getenv("PS2X_MTVU_SPIN"); return (e && *e) ? std::max(0, std::atoi(e)) : 0; }(); return us; }
    static inline void cpuRelax()
    {
#if defined(__aarch64__)
        __asm__ __volatile__("yield");
#elif defined(__x86_64__) || defined(_M_X64)
        _mm_pause();
#endif
    }
    template <class F> static bool spinUntil(F done)
    {
        const int us = spinUs();
        if (us <= 0) return done();
        const auto t0 = std::chrono::steady_clock::now();
        for (uint32_t i = 0;; ++i)
        {
            if (done()) return true;
            cpuRelax();
            if ((i & 255u) == 255u && std::chrono::steady_clock::now() - t0 > std::chrono::microseconds(us)) return false;
        }
    }

    bool enabled()
    {
        static const bool on = [] { const char *e = std::getenv("PS2X_MTVU"); return e && *e && *e != '0'; }();
        return on;
    }
    void waitIdle()
    {
        if (!g_ps2xVu1Pending.load(std::memory_order_acquire) || g_ps2xOnVu1Worker)
            return;
        // the worker clears the pending flag (release, under the lock) exactly when it is idle; only this EE thread sets it
        if (spinUs() > 0 && !statAn() && spinUntil([] { return !g_ps2xVu1Pending.load(std::memory_order_acquire); }))
            return;
        if (!statAn())
        {
            std::unique_lock<std::mutex> lk(g_mutex);
            g_cvIdle.wait(lk, [] { return !g_running && g_jobs.empty(); });
            return;
        }
        const auto t0 = std::chrono::steady_clock::now();
        {
            std::unique_lock<std::mutex> lk(g_mutex);
            g_cvIdle.wait(lk, [] { return !g_running && g_jobs.empty(); });
        }
        const uint64_t n = g_waits.fetch_add(1, std::memory_order_relaxed) + 1;
        g_waitUs.fetch_add(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count(), std::memory_order_relaxed);
        static std::chrono::steady_clock::time_point s_last = t0;
        if (t0 - s_last > std::chrono::seconds(5))
        {
            s_last = t0;
            std::fprintf(stderr, "[MTVU] %llu jobs, %llu wait points, EE waited %.1f ms, worker busy %.1f ms, of that compute time %.1f ms\n", (unsigned long long)g_jobCount.load(),
                         (unsigned long long)n, g_waitUs.load() / 1000.0, g_busyUs.load() / 1000.0, g_cpuUs.load() / 1000.0);
        }
    }
    void workerMain()
    {
        g_ps2xOnVu1Worker = true;
#ifndef _WIN32
        pthread_setname_np(pthread_self(), "ts2-vu1");   // 16 Dec: own name (it inherited "GameThread"), for CPU studies
#endif
        ts2ProfThread("ts2-vu1");
        // VU rounding (towards zero) + no denormals (FTZ/DAZ) like the PS2 VU and like without MTVU on the EE thread.
        // Without FTZ/DAZ the VU1 thread computed differently from the EE path -> SotC: picture turns white, hair/reins explode.
        _mm_setcsr(_mm_getcsr() | 0x6000u | 0x8040u);
        for (;;)
        {
            std::function<void()> job;
            if (spinUs() > 0) spinUntil([] { return g_haveJobs.load(std::memory_order_acquire); });
            {
                std::unique_lock<std::mutex> lk(g_mutex);
                g_cvWork.wait(lk, [] { return !g_jobs.empty() || g_quit; });
                if (g_jobs.empty())
                    return;
                job = std::move(g_jobs.front());
                g_jobs.pop_front();
                if (g_jobs.empty()) g_haveJobs.store(false, std::memory_order_relaxed);
                g_running = true;
            }
            if (statAn())
            {
                const auto tj = std::chrono::steady_clock::now();
                timespec c0{}, c1{}; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c0);
                job();
                clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c1); // pure computing time of the job (without waiting for the GS thread)
                g_cpuUs.fetch_add((uint64_t)((c1.tv_sec - c0.tv_sec) * 1000000LL + (c1.tv_nsec - c0.tv_nsec) / 1000LL), std::memory_order_relaxed);
                ::ps2xGsBridgeFlush(); // Grafikpakete dieses Auftrags abgeben
                g_busyUs.fetch_add(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - tj).count(), std::memory_order_relaxed);
            }
            else
            {
                job();
                ::ps2xGsBridgeFlush();
            }
            bool idle;
            {
                std::lock_guard<std::mutex> lk(g_mutex);
                g_running = false;
                idle = g_jobs.empty();
                if (idle)
                    g_ps2xVu1Pending.store(false, std::memory_order_release);
            }
            if (idle)
                g_cvIdle.notify_all();
        }
    }
    void submit(std::function<void()> fn, uint32_t fbrst)
    {
        if (!g_started)
        {
            g_started = true;
            g_ps2xVu1Sync = &waitIdle;
            g_thread = std::thread(workerMain);
        }
        g_jobCount.fetch_add(1, std::memory_order_relaxed);
        ::ps2xGsBridgeFlush(); // first the EE's packets, then the worker's
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            g_fbrst.store(fbrst, std::memory_order_relaxed);
            g_jobs.push_back(std::move(fn));
            g_haveJobs.store(true, std::memory_order_release);
            g_ps2xVu1Pending.store(true, std::memory_order_release);
        }
        g_cvWork.notify_one();
    }
    void shutdown()
    {
        if (!g_started)
            return;
        waitIdle();
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            g_quit = true;
        }
        g_cvWork.notify_all();
        if (g_thread.joinable())
            g_thread.join();
    }
}
void ps2xMtvuWaitIdle() { ps2x_mtvu::waitIdle(); }
namespace ps2x_mtvu
{
    static std::atomic<uint64_t> g_vsSubmitted{0}, g_vsDone{0};
    static bool pipeOn()
    {
        static const bool on = [] { const char *e = std::getenv("PS2X_MTVU_PIPE"); return e && *e == '1'; }();
        return on;
    }
}
// At the end of the frame: only wait for the PREVIOUS frame (its VSync job), not for the current one.
void ps2xMtvuFrameFence()
{
    using namespace ps2x_mtvu;
    if (!pipeOn())
    {
        waitIdle();
        return;
    }
    if (g_ps2xOnVu1Worker || g_vsDone.load(std::memory_order_acquire) >= g_vsSubmitted.load(std::memory_order_relaxed))
        return;
    const auto t0 = std::chrono::steady_clock::now();
    {
        std::unique_lock<std::mutex> lk(g_mutex);
        g_cvIdle.wait(lk, [] { return g_vsDone.load(std::memory_order_acquire) >= g_vsSubmitted.load(std::memory_order_relaxed); });
    }
    g_waitUs.fetch_add(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count(), std::memory_order_relaxed);
}
// Append work to the VU1 worker instead of waiting for it (the EE's GIF packets/GS registers, in order).
// false = the worker is idle, the caller does it itself right away.
bool ps2xMtvuDefer(std::function<void()> fn)
{
    using namespace ps2x_mtvu;
    if (!pipeOn() || g_ps2xOnVu1Worker || !g_ps2xVu1Pending.load(std::memory_order_acquire))
        return false;
    ::ps2xGsBridgeFlush();
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_jobs.push_back(std::move(fn));
            g_haveJobs.store(true, std::memory_order_release);
        g_ps2xVu1Pending.store(true, std::memory_order_release);
    }
    g_cvWork.notify_one();
    return true;
}
// Attach the VSync to the worker if work of this frame is still queued there. false = send it yourself right away.
bool ps2xMtvuPipeVsync(std::function<void()> fn)
{
    using namespace ps2x_mtvu;
    if (!pipeOn() || g_ps2xOnVu1Worker || !g_ps2xVu1Pending.load(std::memory_order_acquire))
        return false;
    g_vsSubmitted.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_jobs.push_back([f = std::move(fn)]()
                         {
                             f();
                             g_vsDone.fetch_add(1, std::memory_order_release);
                             { std::lock_guard<std::mutex> l2(g_mutex); }
                             g_cvIdle.notify_all(); });
        g_haveJobs.store(true, std::memory_order_release);
        g_ps2xVu1Pending.store(true, std::memory_order_release);
    }
    g_cvWork.notify_one();
    return true;
}
bool ps2xMtvuEnabled() { return ps2x_mtvu::enabled(); }
PS2Runtime *g_ps2xMtvuRuntime = nullptr;
void ps2xMtvuSubmit(std::function<void()> fn)
{
    uint32_t fbrst = 0;
    if (g_ps2xMtvuRuntime)
    {
        R5900Context *c = g_ps2xMtvuRuntime->eeScheduler().currentContext();
        fbrst = c ? c->vu0_fbrst : 0u;
    }
    ps2x_mtvu::submit(std::move(fn), fbrst);
}

PS2Runtime::~PS2Runtime()
{
    try
    {
        ps2x_mtvu::shutdown();
        requestStop();
        m_iopSubsystem.reset();
        m_iopHost.reset();
#if defined(PLATFORM_VITA)
        m_audioBackend.stopAll();
        m_audioBackend.setAudioReady(false);
#else
        if (IsAudioDeviceReady())
        {
            CloseAudioDevice();
            m_audioBackend.setAudioReady(false);
        }
#endif
        if (m_debugUiInitialized && m_debugUiShutdownCallback)
        {
            m_debugUiShutdownCallback(*this, m_debugUiUserData);
            m_debugUiInitialized = false;
        }

        if (IsWindowReady())
        {
            CloseWindow();
        }

        m_loadedModules.clear();
    }
    catch (const std::exception &e)
    {
        std::cerr << "[~PS2Runtime] cleanup exception: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "[~PS2Runtime] cleanup exception: unknown" << std::endl;
    }
}

ps2x::iop::ModuleLoadResult PS2Runtime::loadIopModule(std::string_view path, const void *arguments, uint32_t argumentSize)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->loadModule(path, arguments, argumentSize);
}

ps2x::iop::ModuleLoadResult PS2Runtime::loadIopModuleBuffer(uint32_t guestAddress, const void *arguments, uint32_t argumentSize)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->loadModuleBuffer(guestAddress, arguments, argumentSize);
}

bool PS2Runtime::stopIopModule(int32_t moduleId, int32_t *result)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->stopModule(moduleId, result);
}

ps2x::iop::RpcAbi PS2Runtime::selectIopRpcAbi(const ps2x::iop::RpcAbiRequest &request) const
{
    return m_iopSubsystem->selectRpcAbi(request);
}

bool PS2Runtime::canBindIopRpc(uint32_t sid) const noexcept
{
    return m_iopSubsystem->canBindRpc(sid);
}

ps2x::iop::RpcResult PS2Runtime::handleIopRpc(uint8_t *rdram, R5900Context *ctx, ps2x::iop::RpcRequest request)
{
    auto scope = m_iopHost->enterCall(ctx, rdram);
    request.callToken = scope.token();
    return m_iopSubsystem->handleRpc(request);
}

void PS2Runtime::notifyIopSifTransfer(uint8_t *rdram, const ps2x::iop::SifTransfer &transfer)
{
    auto scope = m_iopHost->enterCall(nullptr, rdram);
    m_iopSubsystem->onSifTransfer(transfer);
}

void PS2Runtime::advanceIopEeCycles(uint64_t eeCycles) noexcept
{
    m_iopSubsystem->runEeCycles(eeCycles);
}

void PS2Runtime::resetIop()
{
    m_iopSubsystem->reset();
}

ps2x::iop::DebugSnapshot PS2Runtime::iopDebugSnapshot() const
{
    return m_iopSubsystem->debugSnapshot();
}

uint32_t PS2Runtime::allocateIopMemory(uint32_t size, uint32_t alignment)
{
    return m_iopSubsystem ? m_iopSubsystem->allocateMemory(size, alignment) : 0u;
}

bool PS2Runtime::freeIopMemory(uint32_t address)
{
    return m_iopSubsystem && m_iopSubsystem->freeMemory(address);
}

bool PS2Runtime::readIopMemory(uint32_t address, void *destination, size_t size) const
{
    return m_iopSubsystem && m_iopSubsystem->readMemory(address, destination, size);
}

bool PS2Runtime::writeIopMemory(uint32_t address, const void *source, size_t size)
{
    return m_iopSubsystem && m_iopSubsystem->writeMemory(address, source, size);
}

bool PS2Runtime::zeroIopMemory(uint32_t address, size_t size)
{
    return m_iopSubsystem && m_iopSubsystem->zeroMemory(address, size);
}

bool PS2Runtime::isIopMemoryRange(uint32_t address, size_t size) const
{
    return m_iopSubsystem && m_iopSubsystem->isMemoryRange(address, size);
}

bool PS2Runtime::syncCoreSubsystems()
{
    uint8_t *const rdram = m_memory.getRDRAM();
    uint8_t *const gsVram = m_memory.getGSVRAM();
    if (!rdram || !gsVram)
    {
        return false;
    }

    if (m_boundRdram == rdram && m_boundGSVram == gsVram)
    {
        return true;
    }

    m_gs.init(gsVram, static_cast<uint32_t>(PS2_GS_VRAM_SIZE), &m_memory.gs());
    m_gifArbiter.setProcessPacketFn([this](const uint8_t *data, uint32_t size)
                                    { m_gs.processGIFPacket(data, size); });
    m_memory.setGifArbiter(&m_gifArbiter);
    g_ps2xMtvuRuntime = this;
    m_memory.setVu1MscalCallback([this](uint32_t startPC, uint32_t top, uint32_t itop)
                                 {
                                     // Test speed-up: in the fast lead-in (nothing is drawn)
                                     // the VU1 does not need to compute – its output only goes to the graphics chip.
                                     if (ps2xSkipVu1WhileNoDraw() || ps2xSkipVu1Koop(startPC))
                                         return;
                                     R5900Context *cpuContext = g_ps2xOnVu1Worker ? nullptr : (m_eeScheduler ? m_eeScheduler->currentContext() : nullptr);
                                     if (!cpuContext && !g_ps2xOnVu1Worker)
                                     {
                                         cpuContext = &m_cpuContext;
                                     }
                                     const uint32_t fbrstNow = cpuContext ? cpuContext->vu0_fbrst : ps2x_mtvu::g_fbrst.load();
                                     m_vu1.state().dBitEnabled =
                                         (fbrstNow & (1u << 10)) != 0u;
                                     m_vu1.state().tBitEnabled =
                                         (fbrstNow & (1u << 11)) != 0u;
                                     m_vu1.execute(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
                                                   m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
                                                   m_gs, &m_memory, startPC, top, itop, 65536);
                                     const uint32_t stopBits = (m_vu1.state().stoppedByD ? 0x0200u : 0u) | (m_vu1.state().stoppedByT ? 0x0400u : 0u);
                                     if (cpuContext)
                                         cpuContext->vu0_vpu_stat = (cpuContext->vu0_vpu_stat & ~0x0600u) | stopBits;
                                     else
                                         ps2x_mtvu::g_stopBits.store(stopBits); });
    m_memory.setVu1MscntCallback([this](uint32_t top, uint32_t itop)
                                 {
                                     if (ps2xSkipVu1WhileNoDraw() || ps2xSkipVu1Koop(~0u))
                                         return;
                                     R5900Context *cpuContext = g_ps2xOnVu1Worker ? nullptr : (m_eeScheduler ? m_eeScheduler->currentContext() : nullptr);
                                     if (!cpuContext && !g_ps2xOnVu1Worker)
                                     {
                                         cpuContext = &m_cpuContext;
                                     }
                                     const uint32_t fbrstNow = cpuContext ? cpuContext->vu0_fbrst : ps2x_mtvu::g_fbrst.load();
                                     m_vu1.state().dBitEnabled =
                                         (fbrstNow & (1u << 10)) != 0u;
                                     m_vu1.state().tBitEnabled =
                                         (fbrstNow & (1u << 11)) != 0u;
                                     m_vu1.resume(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
                                                  m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
                                                  m_gs, &m_memory, top, itop, 65536);
                                     const uint32_t stopBits = (m_vu1.state().stoppedByD ? 0x0200u : 0u) | (m_vu1.state().stoppedByT ? 0x0400u : 0u);
                                     if (cpuContext)
                                         cpuContext->vu0_vpu_stat = (cpuContext->vu0_vpu_stat & ~0x0600u) | stopBits;
                                     else
                                         ps2x_mtvu::g_stopBits.store(stopBits); });
    resetIop();
    m_vu0.reset();
    m_vu1.reset();

    m_boundRdram = rdram;
    m_boundGSVram = gsVram;
    return true;
}

#if defined(__ANDROID__)
// Android (4 Dec): raylib runs on its native activity there, no GLFW; the surface is always there once the activity started
// With the PCSX2 bridge (libps2xgs.so) the bridge draws on the activity window; then raylib must not put its EGL surface on it
static bool ps2xOpenGlVerfuegbar() { const char *gs = std::getenv("PS2X_PCSX2_GS"); return !(gs && *gs); }
void ps2xAndroidPumpe(int ms);
#else
extern "C"
{
    int glfwInit(void);
    void glfwTerminate(void);
    void glfwWindowHint(int hint, int value);
    void glfwDefaultWindowHints(void);
    void *glfwCreateWindow(int width, int height, const char *title, void *monitor, void *share);
    void glfwDestroyWindow(void *window);
}
static bool ps2xOpenGlVerfuegbar()
{
    if (const char *e = std::getenv("PS2X_OHNE_HOSTFENSTER"); e && *e == '1') return false;   // Test
    if (!glfwInit()) return false;
    glfwDefaultWindowHints();
    glfwWindowHint(0x00020004 /* GLFW_VISIBLE */, 0);
    void *w = glfwCreateWindow(64, 64, "probe", nullptr, nullptr);
    if (w) glfwDestroyWindow(w);
    glfwTerminate();
    return w != nullptr;
}
#endif

bool PS2Runtime::initialize(const char *title)
{
    try
    {
        if (!m_memory.initialize())
        {
            std::cerr << "Failed to initialize PS2 memory" << std::endl;
            return false;
        }

        if (!syncCoreSubsystems())
        {
            std::cerr << "Failed to bind runtime core subsystems" << std::endl;
            return false;
        }
#if defined(PLATFORM_VITA)
        InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title); // raylib vita does not support audio
#else
        {
            // With the PCSX2 GS its window is the only game window (picture + input); our old one stays invisible
            const char *gsLib = std::getenv("PS2X_PCSX2_GS");
            const char *show = std::getenv("PS2X_SHOW_HOST_WINDOW");
            unsigned int flags = FLAG_WINDOW_RESIZABLE;
            if (gsLib && *gsLib && !(show && *show == '1'))
                flags |= FLAG_WINDOW_HIDDEN;
            SetConfigFlags(flags);
        }
        // raylib 5.5 still calls rlglInit after a failed window creation (OpenGL function pointers empty ->
        // crash). Without OpenGL (VM without a graphics driver, remote desktop, no DISPLAY) do not create a host window at all:
        // first try an invisible probe window with GLFW (included in raylib).
        if (ps2xOpenGlVerfuegbar())
            InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title);
        else
            std::fprintf(stderr, "[init] no OpenGL - without host window (picture/input through the PCSX2 window)\n");
        // Start the PCSX2 bridge (graphics + sound) early: the IOP's sound driver sets up the SPU2 while booting
        (void)ps2xGsBridgeActive();
        InitAudioDevice();
        // With the real SPU2 (PCSX2 bridge) the chip plays the sound; the old sample playback then stays off
        m_audioBackend.setAudioReady(IsAudioDeviceReady() && !ps2x::iop::g_spuBridge.async);
        if (IsWindowReady())   // without OpenGL there is no host window (GLFW calls with an empty window crash)
        {
            // Test-Fenster: PS2X_WINDOW_SIZE=w,h  PS2X_WINDOW_POS=x,y  PS2X_WINDOW_TITLE=text
            int a = 0, b = 0;
            if (const char *ws = std::getenv("PS2X_WINDOW_SIZE"); ws && std::sscanf(ws, "%d,%d", &a, &b) == 2 && a > 0 && b > 0)
                SetWindowSize(a, b);
            if (const char *wp = std::getenv("PS2X_WINDOW_POS"); wp && std::sscanf(wp, "%d,%d", &a, &b) == 2)
                SetWindowPosition(a, b);
            if (const char *wt = std::getenv("PS2X_WINDOW_TITLE"); wt && *wt)
                SetWindowTitle(wt);
        }
#endif
        SetTargetFPS(60);
        if (m_debugUiInitCallback && IsWindowReady())
        {
            m_debugUiInitCallback(*this, m_debugUiUserData);
            m_debugUiInitialized = true;
        }

        return true;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Failed to initialize PS2 runtime: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "Failed to initialize PS2 runtime: unknown exception" << std::endl;
    }

    return false;
}

bool PS2Runtime::loadELF(const std::string &elfPath)
{
    configureIoPathsFromElf(elfPath);

    std::ifstream file(elfPath, std::ios::binary);
    if (!file)
    {
        std::cerr << "Failed to open ELF file: " << elfPath << std::endl;
        return false;
    }

    file.seekg(0, std::ios::end);
    const std::streamoff fileSize = file.tellg();
    if (fileSize < static_cast<std::streamoff>(sizeof(ElfHeader)))
    {
        std::cerr << "ELF file is too small: " << elfPath << std::endl;
        return false;
    }
    file.seekg(0, std::ios::beg);

    ElfHeader header{};
    if (!file.read(reinterpret_cast<char *>(&header), sizeof(header)))
    {
        std::cerr << "Failed to read ELF header from: " << elfPath << std::endl;
        return false;
    }

    if (header.magic != ELF_MAGIC)
    {
        std::cerr << "Invalid ELF magic number" << std::endl;
        return false;
    }

    if (header.elf_class != 1u || header.endianness != 1u)
    {
        std::cerr << "Unsupported ELF format (expected 32-bit little-endian)." << std::endl;
        return false;
    }

    if (header.machine != EM_MIPS || header.type != ET_EXEC)
    {
        std::cerr << "Not a MIPS executable ELF file" << std::endl;
        return false;
    }

    if (header.phnum != 0u && header.phentsize < sizeof(ProgramHeader))
    {
        std::cerr << "Unsupported ELF program-header entry size: " << header.phentsize << std::endl;
        return false;
    }

    const uint64_t programHeaderTableEnd =
        static_cast<uint64_t>(header.phoff) +
        static_cast<uint64_t>(header.phnum) * static_cast<uint64_t>(header.phentsize);
    if (programHeaderTableEnd > static_cast<uint64_t>(fileSize))
    {
        std::cerr << "ELF program-header table is out of range." << std::endl;
        return false;
    }

    m_cpuContext.pc = header.entry;
    m_debugPc.store(m_cpuContext.pc, std::memory_order_relaxed);

    uint32_t maxLoadedRdramEnd = kGuestHeapDefaultBase;
    uint32_t moduleBase = std::numeric_limits<uint32_t>::max();
    uint32_t moduleEnd = 0u;
    bool loadedAnySegment = false;

    for (uint16_t i = 0; i < header.phnum; i++)
    {
        const uint64_t phOffset =
            static_cast<uint64_t>(header.phoff) +
            static_cast<uint64_t>(i) * static_cast<uint64_t>(header.phentsize);
        if (phOffset + sizeof(ProgramHeader) > static_cast<uint64_t>(fileSize))
        {
            std::cerr << "ELF program header " << i << " is out of range." << std::endl;
            return false;
        }

        ProgramHeader ph{};
        file.seekg(static_cast<std::streamoff>(phOffset), std::ios::beg);
        if (!file.read(reinterpret_cast<char *>(&ph), sizeof(ph)))
        {
            std::cerr << "Failed to read ELF program header " << i << std::endl;
            return false;
        }

        if (ph.type != PT_LOAD || ph.memsz == 0u)
        {
            continue;
        }

        if (ph.filesz > ph.memsz)
        {
            std::cerr << "ELF segment " << i << " has filesz > memsz." << std::endl;
            return false;
        }

        const uint64_t segmentFileEnd = static_cast<uint64_t>(ph.offset) + static_cast<uint64_t>(ph.filesz);
        if (segmentFileEnd > static_cast<uint64_t>(fileSize))
        {
            std::cerr << "ELF segment " << i << " exceeds file bounds." << std::endl;
            return false;
        }

        const bool scratch =
            ph.vaddr >= PS2_SCRATCHPAD_BASE &&
            ph.vaddr < (PS2_SCRATCHPAD_BASE + PS2_SCRATCHPAD_SIZE);

        uint32_t physAddr = 0u;
        try
        {
            physAddr = m_memory.translateAddress(ph.vaddr);
        }
        catch (const std::exception &e)
        {
            std::cerr << "Failed to translate ELF segment " << i
                      << " virtual address 0x" << std::hex << ph.vaddr
                      << std::dec << ": " << e.what() << std::endl;
            return false;
        }
        const uint64_t regionSize = scratch ? static_cast<uint64_t>(PS2_SCRATCHPAD_SIZE)
                                            : static_cast<uint64_t>(PS2_RAM_SIZE);
        const uint64_t segmentMemEnd = static_cast<uint64_t>(physAddr) + static_cast<uint64_t>(ph.memsz);
        if (segmentMemEnd > regionSize)
        {
            std::cerr << "ELF segment " << i << " exceeds "
                      << (scratch ? "scratchpad" : "RDRAM")
                      << " bounds (vaddr=0x" << std::hex << ph.vaddr
                      << " memsz=0x" << ph.memsz << std::dec << ")." << std::endl;
            return false;
        }

        uint8_t *destBase = scratch ? m_memory.getScratchpad() : m_memory.getRDRAM();
        if (!destBase)
        {
            std::cerr << "ELF segment " << i << " has no destination memory backing." << std::endl;
            return false;
        }

        uint8_t *dest = destBase + physAddr;
        if (ph.filesz > 0u)
        {
            file.seekg(static_cast<std::streamoff>(ph.offset), std::ios::beg);
            if (!file.read(reinterpret_cast<char *>(dest), ph.filesz))
            {
                std::cerr << "Failed to read ELF segment " << i << " payload." << std::endl;
                return false;
            }
        }

        if (ph.memsz > ph.filesz)
        {
            std::memset(dest + ph.filesz, 0, ph.memsz - ph.filesz);
        }

        RUNTIME_LOG("Loading segment: 0x" << std::hex << ph.vaddr
                                          << " - 0x" << (static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.memsz))
                                          << " (filesz: 0x" << ph.filesz
                                          << ", memsz: 0x" << ph.memsz << ")"
                                          << std::dec << std::endl);

        if (!scratch)
        {
            maxLoadedRdramEnd = std::max(maxLoadedRdramEnd, static_cast<uint32_t>(segmentMemEnd));
        }

        if (ph.flags & 0x1u) // PF_X
        {
            const uint64_t execEnd = static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.filesz);
            if (execEnd <= std::numeric_limits<uint32_t>::max())
            {
                m_memory.registerCodeRegion(ph.vaddr, static_cast<uint32_t>(execEnd));
            }
        }

        loadedAnySegment = true;
        moduleBase = std::min(moduleBase, ph.vaddr);
        const uint64_t segmentVirtualEnd = static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.memsz);
        const uint32_t clampedVirtualEnd =
            (segmentVirtualEnd > std::numeric_limits<uint32_t>::max())
                ? std::numeric_limits<uint32_t>::max()
                : static_cast<uint32_t>(segmentVirtualEnd);
        moduleEnd = std::max(moduleEnd, clampedVirtualEnd);
    }

    if (!loadedAnySegment)
    {
        std::cerr << "ELF contains no loadable PT_LOAD segments." << std::endl;
        return false;
    }

    if (maxLoadedRdramEnd > PS2_RAM_SIZE)
    {
        maxLoadedRdramEnd = PS2_RAM_SIZE;
    }

    const uint32_t paddedEnd = (maxLoadedRdramEnd > (PS2_RAM_SIZE - kGuestHeapSafetyPad))
                                   ? PS2_RAM_SIZE
                                   : (maxLoadedRdramEnd + kGuestHeapSafetyPad);
    const uint32_t suggestedHeapBase = alignGuestHeapValue(paddedEnd, kGuestHeapDefaultAlignment);
    {
        std::lock_guard<std::mutex> lock(m_guestHeapMutex);
        if (!m_guestHeapConfigured)
        {
            const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
            m_guestHeapSuggestedBase = std::min(suggestedHeapBase, hardLimit);
            m_guestHeapBase = m_guestHeapSuggestedBase;
            m_guestHeapEnd = m_guestHeapSuggestedBase;
            m_guestHeapLimit = hardLimit;
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_asyncCallbackStackMutex);
        const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
        m_asyncCallbackStackFloor = std::min(std::max(hardLimit, suggestedHeapBase), PS2_RAM_SIZE);
        m_asyncCallbackStackTop = PS2_RAM_SIZE;
        // Real PS2: interrupt handlers run on the kernel stack (kernel RAM below 0x80000), not in game memory.
        // Games (e.g. SotC) use RAM up to the main stack; callback stacks there destroyed game data.
        if (!std::getenv("PS2X_CBSTACK_ALT"))
        {
            m_asyncCallbackStackFloor = 0x00080000u;
            m_asyncCallbackStackTop = 0x00100000u;
        }
    }

    LoadedModule module;
    module.name = elfPath.substr(elfPath.find_last_of("/\\") + 1);
    module.baseAddress = (moduleBase == std::numeric_limits<uint32_t>::max()) ? 0x00100000u : moduleBase;
    module.size = (moduleEnd > module.baseAddress) ? static_cast<size_t>(moduleEnd - module.baseAddress) : 0u;
    module.active = true;

    m_loadedModules.push_back(module);

    uint32_t elfCrc32 = 0u;
    const bool elfCrc32Valid = computeFileCrc32(elfPath, elfCrc32);
    if (!elfCrc32Valid)
    {
        std::cerr << "[ps2xIOP] failed to compute ELF CRC32 for '" << elfPath << "'" << std::endl;
    }
    ps2x::iop::GameIdentity identity;
    identity.elfName = module.name;
    identity.entryPoint = m_cpuContext.pc;
    identity.crc32 = elfCrc32;
    std::string romError;
    if (!m_romDevice.configure(identity, &romError))
    {
        std::cerr << "[ROM0] failed to configure profile: " << romError << std::endl;
        return false;
    }

    m_iopSubsystem->reset();

    ps2_game_overrides::applyMatching(*this,
                                      elfPath,
                                      m_cpuContext.pc,
                                      elfCrc32,
                                      elfCrc32Valid);

    RUNTIME_LOG("ELF file loaded successfully. Entry point: 0x" << std::hex << m_cpuContext.pc << std::dec);
    return true;
}

const PS2Runtime::IoPaths &PS2Runtime::getIoPaths()
{
    return runtimeIoPaths();
}

void PS2Runtime::setIoPaths(const IoPaths &paths)
{
    IoPaths normalized = paths;
    normalized.elfPath = normalizeAbsolutePath(normalized.elfPath);
    normalized.elfDirectory = normalizeAbsolutePath(normalized.elfDirectory);
    normalized.hostRoot = normalizeAbsolutePath(normalized.hostRoot);
    normalized.cdRoot = normalizeAbsolutePath(normalized.cdRoot);
    normalized.mcRoot = normalizeAbsolutePath(normalized.mcRoot);
    normalized.cdImage = normalizeAbsolutePath(normalized.cdImage);

    if (normalized.elfDirectory.empty() && !normalized.elfPath.empty())
    {
        normalized.elfDirectory = normalized.elfPath.parent_path();
    }

    if (normalized.hostRoot.empty())
    {
        normalized.hostRoot = normalized.elfDirectory;
    }
    if (normalized.cdRoot.empty())
    {
        normalized.cdRoot = normalized.elfDirectory;
    }
    if (normalized.mcRoot.empty())
    {
        normalized.mcRoot = normalized.elfDirectory / "mc0";
    }

    runtimeIoPaths() = normalized;
}

void PS2Runtime::configureIoPathsFromElf(const std::string &elfPath)
{
    IoPaths paths = runtimeIoPaths();
    paths.elfPath = normalizeAbsolutePath(std::filesystem::path(elfPath));
    if (!paths.elfPath.empty())
    {
        paths.elfDirectory = paths.elfPath.parent_path();
    }

    if (!paths.elfDirectory.empty())
    {
        paths.hostRoot = paths.elfDirectory;
        paths.cdRoot = paths.elfDirectory;
        paths.mcRoot = paths.elfDirectory / "mc0";
    }

    setIoPaths(paths);
}

namespace
{
    bool generatedFunctionTableSlot(uint32_t address, uint32_t &slot)
    {
        if ((address & 3u) != 0u || g_ps2RecompiledFunctionTableSlotCount == 0u)
        {
            return false;
        }

        if (address < g_ps2RecompiledFunctionTableBase || address >= g_ps2RecompiledFunctionTableEnd)
        {
            return false;
        }

        const uint32_t offset = address - g_ps2RecompiledFunctionTableBase;
        slot = offset >> 2;
        return slot < g_ps2RecompiledFunctionTableSlotCount;
    }
}

bool PS2Runtime::replaceFunction(uint32_t address, RecompiledFunction func)
{
    uint32_t slot = 0u;
    if (!generatedFunctionTableSlot(address, slot))
    {
        std::cerr << "[function-table] cannot replace guest PC 0x" << std::hex << address
                  << ": outside generated dense table [0x" << g_ps2RecompiledFunctionTableBase
                  << ", 0x" << g_ps2RecompiledFunctionTableEnd << ")"
                  << std::dec << std::endl;
        return false;
    }

    g_ps2RecompiledFunctionTable[slot] = func;
    return true;
}

bool PS2Runtime::registerFunction(uint32_t address, RecompiledFunction func)
{
    return replaceFunction(address, func);
}

bool PS2Runtime::hasFunction(uint32_t address) const
{
    uint32_t slot = 0u;
    return generatedFunctionTableSlot(address, slot) && g_ps2RecompiledFunctionTable[slot] != nullptr;
}

const char *describeGuestBranchKind(PS2Runtime::GuestBranchKind kind)
{
    switch (kind)
    {
    case PS2Runtime::GuestBranchKind::DirectJump:
        return "DirectJump";
    case PS2Runtime::GuestBranchKind::DirectCall:
        return "DirectCall";
    case PS2Runtime::GuestBranchKind::IndirectJump:
        return "IndirectJump";
    case PS2Runtime::GuestBranchKind::IndirectCall:
        return "IndirectCall";
    case PS2Runtime::GuestBranchKind::Return:
        return "Return";
    default:
        return "Unknown";
    }
}

PS2Runtime::RecompiledFunction PS2Runtime::lookupFunction(uint32_t address)
{
    pushDispatchPc(address);

    uint32_t slot = 0u;
    if (generatedFunctionTableSlot(address, slot))
    {
        RecompiledFunction fn = g_ps2RecompiledFunctionTable[slot];
        if (fn != nullptr)
        {
            return fn;
        }
    }

    std::cerr << "Error: No exact recompiled function for guest PC 0x" << std::hex << address
              << " tableBase=0x" << g_ps2RecompiledFunctionTableBase
              << " tableEnd=0x" << g_ps2RecompiledFunctionTableEnd
              << " codeRegion=" << (m_memory.isCodeAddress(address) ? "yes" : "no")
              << " trace=" << formatDispatchHistory()
              << std::dec << std::endl;

    static RecompiledFunction missingFunction = [](uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t badPc = ctx->pc;
        runtime->reportMissingFunction(rdram,
                                       ctx,
                                       badPc,
                                       0u,
                                       PS2Runtime::GuestBranchKind::IndirectJump,
                                       "dispatch");
    };

    return missingFunction;
}

void PS2Runtime::setMissingFunctionPolicy(MissingFunctionPolicy policy)
{
    m_missingFunctionPolicy.store(static_cast<uint32_t>(policy), std::memory_order_release);
}

PS2Runtime::MissingFunctionPolicy PS2Runtime::missingFunctionPolicy() const
{
    return static_cast<MissingFunctionPolicy>(m_missingFunctionPolicy.load(std::memory_order_acquire));
}

void PS2Runtime::resetMissingFunctionReportOnce()
{
    m_missingFunctionReported.store(false, std::memory_order_release);
}

void PS2Runtime::reportMissingFunction(uint8_t *rdram,
                                       R5900Context *ctx,
                                       uint32_t targetPc,
                                       uint32_t sourcePc,
                                       GuestBranchKind kind,
                                       const char *debugName)
{
    const MissingFunctionPolicy policy = missingFunctionPolicy();
    const bool firstReport = !m_missingFunctionReported.exchange(true, std::memory_order_acq_rel);

    const uint32_t pc = ctx->pc;
    const uint32_t ra = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[31], 0));
    const uint32_t sp = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[29], 0));
    const uint32_t gp = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[28], 0));
    const uint32_t a0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[4], 0));
    const uint32_t a1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[5], 0));
    const uint32_t a2 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[6], 0));
    const uint32_t a3 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[7], 0));
    const uint32_t s0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[16], 0));
    const uint32_t s1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[17], 0));
    const uint32_t v0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[2], 0));
    const uint32_t v1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[3], 0));

    auto readGuestU32At = [rdram](uint32_t addr, uint32_t &out) -> bool
    {
        // TODO this !rdram exist only because of test fix those test later
        if (!rdram || addr > PS2_RAM_SIZE - sizeof(uint32_t))
        {
            out = 0u;
            return false;
        }

        std::memcpy(&out, rdram + addr, sizeof(uint32_t));
        return true;
    };

    auto readGuestU32Offset = [&readGuestU32At](uint32_t base, uint32_t offset, uint32_t &out) -> bool
    {
        if (base > PS2_RAM_SIZE - sizeof(uint32_t) || offset > PS2_RAM_SIZE - sizeof(uint32_t) - base)
        {
            out = 0u;
            return false;
        }

        return readGuestU32At(base + offset, out);
    };

    uint32_t a0Word0 = 0u;
    uint32_t a0Word4 = 0u;
    uint32_t a0Word8 = 0u;
    uint32_t a0WordC = 0u;
    const bool a0Readable =
        readGuestU32Offset(a0, 0x00u, a0Word0) &&
        readGuestU32Offset(a0, 0x04u, a0Word4) &&
        readGuestU32Offset(a0, 0x08u, a0Word8) &&
        readGuestU32Offset(a0, 0x0cu, a0WordC);

    uint32_t s0Word0 = 0u;
    uint32_t s0Word4 = 0u;
    uint32_t s0Word8 = 0u;
    uint32_t s0WordC = 0u;
    const bool s0Readable =
        readGuestU32Offset(s0, 0x00u, s0Word0) &&
        readGuestU32Offset(s0, 0x04u, s0Word4) &&
        readGuestU32Offset(s0, 0x08u, s0Word8) &&
        readGuestU32Offset(s0, 0x0cu, s0WordC);

    uint32_t recordWord0 = 0u;
    uint32_t recordWord4 = 0u;
    uint32_t recordWord8 = 0u;
    uint32_t recordWordC = 0u;
    const bool recordReadable =
        s0Readable && s0Word4 != 0u &&
        readGuestU32Offset(s0Word4, 0x00u, recordWord0) &&
        readGuestU32Offset(s0Word4, 0x04u, recordWord4) &&
        readGuestU32Offset(s0Word4, 0x08u, recordWord8) &&
        readGuestU32Offset(s0Word4, 0x0cu, recordWordC);

    uint32_t vtableSlot0 = 0u;
    uint32_t vtableSlot4 = 0u;
    uint32_t vtableSlot8 = 0u;
    uint32_t vtableSlotC = 0u;
    const bool vtableReadable =
        a0Readable && a0Word0 != 0u &&
        readGuestU32Offset(a0Word0, 0x00u, vtableSlot0) &&
        readGuestU32Offset(a0Word0, 0x04u, vtableSlot4) &&
        readGuestU32Offset(a0Word0, 0x08u, vtableSlot8) &&
        readGuestU32Offset(a0Word0, 0x0cu, vtableSlotC);

    if (firstReport)
    {
        std::ostringstream oss;
        oss << "[guest-branch:missing-target] kind=" << describeGuestBranchKind(kind)
            << " op=" << (debugName ? debugName : "<unknown>")
            << " source=0x" << std::hex << sourcePc
            << " target=0x" << targetPc
            << " pc=0x" << pc
            << " ra=0x" << ra
            << " sp=0x" << sp
            << " gp=0x" << gp
            << " a0=0x" << a0
            << " a1=0x" << a1
            << " a2=0x" << a2
            << " a3=0x" << a3
            << " s0=0x" << s0
            << " s1=0x" << s1
            << " v0=0x" << v0
            << " v1=0x" << v1
            << " a0Readable=" << (a0Readable ? "yes" : "no")
            << " a0[0]=0x" << a0Word0
            << " a0[4]=0x" << a0Word4
            << " a0[8]=0x" << a0Word8
            << " a0[c]=0x" << a0WordC
            << " s0Readable=" << (s0Readable ? "yes" : "no")
            << " s0[0]=0x" << s0Word0
            << " s0[4]=0x" << s0Word4
            << " s0[8]=0x" << s0Word8
            << " s0[c]=0x" << s0WordC
            << " recordReadable=" << (recordReadable ? "yes" : "no")
            << " record[0]=0x" << recordWord0
            << " record[4]=0x" << recordWord4
            << " record[8]=0x" << recordWord8
            << " record[c]=0x" << recordWordC
            << " vtableReadable=" << (vtableReadable ? "yes" : "no")
            << " vtbl[0]=0x" << vtableSlot0
            << " vtbl[4]=0x" << vtableSlot4
            << " vtbl[8]=0x" << vtableSlot8
            << " vtbl[c]=0x" << vtableSlotC
            << " codeRegion=" << (m_memory.isCodeAddress(targetPc) ? "yes" : "no")
            << " policy=" << static_cast<uint32_t>(policy)
            << " trace=" << formatDispatchHistory()
            << std::dec;

        static std::mutex s_missingFunctionLogMutex;
        {
            std::lock_guard<std::mutex> lock(s_missingFunctionLogMutex);
            std::cerr << oss.str() << std::endl;
        }
    }

    if (firstReport && policy == MissingFunctionPolicy::BreakOnce)
    {
#if defined(_MSC_VER)
        __debugbreak();
#endif // TODO others breakpoints
    }

    if (ctx)
    {
        ctx->pc = targetPc;
    }

    if (policy == MissingFunctionPolicy::Stop)
    {
        requestStop();
    }
}

namespace { thread_local uint64_t g_dispatchUnwindCount = 0; }
extern std::atomic<bool> g_ps2xStateHist;
std::mutex g_ps2xCallHistMutex;
std::unordered_map<uint32_t, uint64_t> g_ps2xCallHist;

bool PS2Runtime::dispatchGuestBranch(uint8_t *rdram,
                                     R5900Context *ctx,
                                     uint32_t targetPc,
                                     uint32_t sourcePc,
                                     uint32_t fallthroughPc,
                                     GuestBranchKind kind,
                                     const char *debugName)
{
    ctx->pc = targetPc;
    const bool isCall = (kind == GuestBranchKind::DirectCall || kind == GuestBranchKind::IndirectCall);
    if (isCall && g_ps2xStateHist.load(std::memory_order_relaxed))
    {
        std::lock_guard<std::mutex> lock(g_ps2xCallHistMutex);
        ++g_ps2xCallHist[targetPc];
    }
    // All jump diagnostics (PS2X_SPCHECK_*, PS2X_CALLRING, PS2X_TRACE_BRANCH_TARGET) behind one switch:
    // in normal operation a single predictable check instead of six per function call.
    static const bool s_branchDiag = std::getenv("PS2X_SPCHECK_LO") || std::getenv("PS2X_CALLRING") || std::getenv("PS2X_TRACE_BRANCH_TARGET");
    if (__builtin_expect(s_branchDiag, 0))
    {
    {
        // SotC diagnostics: stack consistency for calls made from inside a watched function range.
        static const uint32_t rangeLo = [] { const char *e = std::getenv("PS2X_SPCHECK_LO"); return e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) : 0u; }();
        static const uint32_t rangeHi = [] { const char *e = std::getenv("PS2X_SPCHECK_HI"); return e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) : 0u; }();
        static const uint32_t frameSize = [] { const char *e = std::getenv("PS2X_SPCHECK_FRAME"); return e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) : 0u; }();
        if (rangeLo != 0u)
        {
            const uint32_t sp = static_cast<uint32_t>(_mm_cvtsi128_si32(ctx->r[29]));
            static uint32_t expected = 0u;
            static uint32_t lastTarget = 0u, lastSource = 0u, lastSp = 0u;
            static int reports = 0;
            if (targetPc == rangeLo)
                expected = sp - frameSize; // frame after the prologue
            else if (sourcePc >= rangeLo && sourcePc < rangeHi && expected != 0u)
            {
                if (sp != expected && reports < 30)
                {
                    ++reports;
                    std::fprintf(stderr, "[spcheck] call from 0x%08X -> 0x%08X with sp=0x%08X, expected 0x%08X (diff %d). previous call from 0x%08X -> 0x%08X had sp=0x%08X\n",
                                 sourcePc, targetPc, sp, expected, static_cast<int>(sp - expected), lastSource, lastTarget, lastSp);
                }
                lastTarget = targetPc; lastSource = sourcePc; lastSp = sp;
            }
        }
    }
    {
        // PS2X_CALLRING=1: last jumps per context in a ring (printed when a thread ends with pc=0)
        static const bool ring = std::getenv("PS2X_CALLRING") != nullptr;
        if (ring)
        {
            const uint32_t sp = static_cast<uint32_t>(_mm_cvtsi128_si32(ctx->r[29]));
            const uint32_t i = g_ps2xCallRingPos.fetch_add(1, std::memory_order_relaxed) & 4095u;
            g_ps2xCallRing[i] = {ctx, sourcePc, targetPc, sp};
            static const uint32_t dumpAt = [] { const char *e = std::getenv("PS2X_CALLRING_AT"); return e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) : 0u; }();
            if (dumpAt != 0u && targetPc == dumpAt)
            {
                std::fprintf(stderr, "[ring] call of 0x%08X reached (from 0x%08X), history:\n", dumpAt, sourcePc);
                const uint32_t end = i + 1u;
                for (uint32_t k = (end > 4096u ? end - 4096u : 0u); k < end; ++k)
                {
                    const PS2CallRingEntry &e = g_ps2xCallRing[k & 4095u];
                    if (e.ctx == ctx) std::fprintf(stderr, "  [ring] 0x%08X -> 0x%08X sp=0x%08X\n", e.from, e.to, e.sp);
                }
            }
        }
    }
    {
        // SotC diagnostics: who enters ClipCollisionDirectCallBackObjAry, and with which callback (t2)?
        static const uint32_t watchTarget = [] { const char *e = std::getenv("PS2X_TRACE_BRANCH_TARGET"); return e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) : 0u; }();
        if (watchTarget != 0u && targetPc == watchTarget)
        {
            static int reports = 0;
            const uint32_t t2 = static_cast<uint32_t>(_mm_cvtsi128_si32(ctx->r[10]));
            const uint32_t sp = static_cast<uint32_t>(_mm_cvtsi128_si32(ctx->r[29]));
            const bool bad = t2 != 0u && (t2 < 0x00100000u || t2 >= 0x01600000u);
            static uint32_t firstSp = sp;
            if ((reports < 10 || bad || sp != firstSp) && reports < 300)
            {
                ++reports;
                std::fprintf(stderr, "[branch-target] 0x%08X from 0x%08X kind=%d sp=0x%08X t2=0x%08X ra=0x%08X%s\n",
                             targetPc, sourcePc, static_cast<int>(kind), sp, t2,
                             static_cast<uint32_t>(_mm_cvtsi128_si32(ctx->r[31])), bad ? " BAD" : "");
            }
        }
    }
    } // s_branchDiag

    // Every inter-function transfer is also a deterministic EE safe point.
    // Backward edges inside generated functions use eeCheckpointDue(), while
    // this charge bounds straight-line call chains that have no local loop.
    if (m_eeScheduler && eeCallCheckpointDue())
    {
        ++g_dispatchUnwindCount; // ctx->pc now names a not-yet-executed target; callers must unwind
        return false;
    }

    if (!isCall)
    {
        ++g_dispatchUnwindCount;
        if (!hasFunction(targetPc))
        {
            reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);
        }

        ctx->pc = targetPc;
        return false;
    }

    uint32_t targetSlot = 0u;
    RecompiledFunction targetFn = generatedFunctionTableSlot(targetPc, targetSlot) ? g_ps2RecompiledFunctionTable[targetSlot] : nullptr;
    if (targetFn == nullptr)
    {
        reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);

        const MissingFunctionPolicy policy = missingFunctionPolicy();

        if (policy == MissingFunctionPolicy::SkipCallDebug && isCall)
        {
            ctx->pc = fallthroughPc;
            return true;
        }

        if (policy == MissingFunctionPolicy::ContinueToTarget)
        {
            ctx->pc = targetPc;
            // if you need the app to keep open to open debug pannel change this to false
            return false;
        }

        return false;
    }

    pushDispatchPc(targetPc); // like lookupFunction (crash log)
    const uint32_t entryPc = ctx->pc;
    static const bool spReturnCheck = std::getenv("PS2X_SP_RETURN_CHECK") != nullptr;
    const uint32_t spBeforeCall = static_cast<uint32_t>(_mm_cvtsi128_si32(ctx->r[29]));
    const uint64_t unwindsBefore = g_dispatchUnwindCount;
    targetFn(rdram, ctx, this);
    const bool unwound = g_dispatchUnwindCount != unwindsBefore;
    if (spReturnCheck && ctx->pc == fallthroughPc)
    {
        const uint32_t spAfter = static_cast<uint32_t>(_mm_cvtsi128_si32(ctx->r[29]));
        static int reports = 0;
        static const uint32_t skipSource = [] { const char *e = std::getenv("PS2X_SP_RETURN_SKIP"); return e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) : 0u; }();
        if (spAfter != spBeforeCall && sourcePc != skipSource && reports < 40)
        {
            ++reports;
            std::fprintf(stderr, "[sp-return] call 0x%08X -> 0x%08X returned with sp 0x%08X, was 0x%08X (diff %d)\n",
                         sourcePc, targetPc, spAfter, spBeforeCall, static_cast<int>(spAfter - spBeforeCall));
        }
    }

    if (isStopRequested() || ctx->pc == 0u)
    {
        return false;
    }

    // A callee that never touched ctx->pc (HLE stub) counts as returned. But if a nested dispatch
    // unwound with ctx->pc == targetPc (recursive call interrupted by a checkpoint), the call has NOT
    // completed: treating it as returned skipped the nested frames' epilogues and leaked stack (SotC
    // collision recursion 0x1129AF0 <-> 0x112F2D8 lost 0x70 bytes per level, then jumped to garbage).
    if (ctx->pc == entryPc && !unwound)
    {
        ctx->pc = fallthroughPc;
    }

    return ctx->pc == fallthroughPc;
}

void PS2Runtime::SignalException(R5900Context *ctx, PS2Exception exception)
{
    if (exception == EXCEPTION_INTEGER_OVERFLOW)
    {
        HandleIntegerOverflow(ctx);
        return;
    }

    raiseCop0Exception(ctx, static_cast<uint32_t>(exception),
                       exception == EXCEPTION_TLB_REFILL);
}

void PS2Runtime::executeVU0Microprogram(uint8_t *rdram, R5900Context *ctx, uint32_t address)
{
    (void)rdram;

    uint8_t *const vu0Code = m_memory.getVU0Code();
    uint8_t *const vu0Data = m_memory.getVU0Data();
    const uint32_t startPC = address & ~0x7u;

    if (!vu0Code || !vu0Data || startPC + 8u > PS2_VU0_CODE_SIZE)
    {
        seedVu0IdleSuccess(ctx);
        return;
    }

    m_vu0.reset();
    copyVu0ContextToState(ctx, m_vu0.state());
    // VU0 micro programs (SotC: physics, cloth, hair, reins) run to the E bit on the PS2.
    // Previously cut off after 4096 cycles -> half results -> exploding hair/reins, erratic physics.
    static const uint32_t kVu0Budget = [] { const char *e = std::getenv("PS2X_VU0_BUDGET"); return (e && *e) ? static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) : 1u << 22; }();
    m_vu0.execute(vu0Code, PS2_VU0_CODE_SIZE,
                  vu0Data, PS2_VU0_DATA_SIZE,
                  m_gs, &m_memory,
                  startPC, 0u, ctx->vu0_itop, kVu0Budget);
    {
        static uint64_t s_calls = 0, s_cut = 0;
        ++s_calls;
        if (m_vu0.state().cycles >= kVu0Budget)
        {
            ++s_cut;
            if (s_cut <= 10 || (s_cut & (s_cut - 1)) == 0)
                std::fprintf(stderr, "[VU0] program 0x%04x cut off after %u cycles, %llu of %llu calls\n", startPC, kVu0Budget,
                             static_cast<unsigned long long>(s_cut), static_cast<unsigned long long>(s_calls));
        }
    }
    copyVu0StateToContext(m_vu0.state(), ctx);
}

void PS2Runtime::vu0StartMicroProgram(uint8_t *rdram, R5900Context *ctx, uint32_t address)
{
    // VCALLMS and VCALLMSR both route here.
    executeVU0Microprogram(rdram, ctx, address);
}

void PS2Runtime::handleSyscall(uint8_t *rdram, R5900Context *ctx)
{
    handleSyscall(rdram, ctx, 0);
}

void PS2Runtime::handleSyscall(uint8_t *rdram, R5900Context *ctx, uint32_t encodedSyscallId)
{
    if (ctx->in_delay_slot)
    {
        throw std::runtime_error("Attempted to execute a syscall inside a branch delay slot! "
                                 "This breaks the atomic basic block model and is structurally unsupported by the emulator.");
    }

    const uint32_t syscallId = (encodedSyscallId != 0u)
                                   ? encodedSyscallId
                                   : getRegU32(ctx, 3); // $v1 / $3 is the EE kernel syscall number

    if (ps2_syscalls::dispatchNumericSyscall(syscallId, rdram, ctx, this))
    {
        return;
    }

    // God help you
    ps2_syscalls::TODO(rdram, ctx, this, encodedSyscallId);
}

void PS2Runtime::handleBreak(uint8_t *rdram, R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_BREAKPOINT);
}

void PS2Runtime::drainCompletedDmacHandlers(uint8_t *rdram)
{
    for (uint32_t cause : m_memory.consumeCompletedDmacCauses())
    {
        ps2_syscalls::dispatchDmacHandlersForCause(rdram, this, cause);
    }
}

void PS2Runtime::handleTrap(uint8_t *rdram, R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_TRAP);
}

void PS2Runtime::handleTLBR(uint8_t *rdram, R5900Context *ctx)
{
    uint32_t vpn = 0;
    uint32_t pfn = 0;
    uint32_t mask = 0;
    bool valid = false;

    const uint32_t index = ctx->cop0_index & 0x3Fu;
    if (!m_memory.tlbRead(index, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    // Preserve low ASID bits in EntryHi.
    ctx->cop0_entryhi = (ctx->cop0_entryhi & 0x00000FFFu) | (vpn & 0xFFFFF000u);
    ctx->cop0_entrylo0 = (ctx->cop0_entrylo0 & ~0x03FFFFC2u) |
                         ((pfn & 0x000FFFFFu) << 6) |
                         (valid ? 0x2u : 0u);
    ctx->cop0_pagemask = mask & 0x01FFE000u;
}

void PS2Runtime::handleTLBWI(uint8_t *rdram, R5900Context *ctx)
{
    const uint32_t index = ctx->cop0_index & 0x3Fu;
    const uint32_t vpn = ctx->cop0_entryhi & 0xFFFFF000u;
    const uint32_t pfn = (ctx->cop0_entrylo0 >> 6) & 0x000FFFFFu;
    const uint32_t mask = ctx->cop0_pagemask & 0x01FFE000u;
    const bool valid = (ctx->cop0_entrylo0 & 0x2u) != 0u;

    if (!m_memory.tlbWrite(index, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
    }
}

void PS2Runtime::handleTLBWR(uint8_t *rdram, R5900Context *ctx)
{
    const uint32_t entryCount = static_cast<uint32_t>(m_memory.tlbEntryCount());
    if (entryCount == 0)
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    const uint32_t wired = std::min(ctx->cop0_wired, entryCount - 1);
    uint32_t random = ctx->cop0_random % entryCount;
    if (random < wired)
    {
        random = wired;
    }

    const uint32_t vpn = ctx->cop0_entryhi & 0xFFFFF000u;
    const uint32_t pfn = (ctx->cop0_entrylo0 >> 6) & 0x000FFFFFu;
    const uint32_t mask = ctx->cop0_pagemask & 0x01FFE000u;
    const bool valid = (ctx->cop0_entrylo0 & 0x2u) != 0u;

    if (!m_memory.tlbWrite(random, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    // Keep COP0 bookkeeping in sync with the selected slot.
    ctx->cop0_index = (ctx->cop0_index & ~0x3Fu) | (random & 0x3Fu);
    ctx->cop0_random = (random <= wired) ? (entryCount - 1) : (random - 1);
}

void PS2Runtime::handleTLBP(uint8_t *rdram, R5900Context *ctx)
{
    const int32_t index = m_memory.tlbProbe(ctx->cop0_entryhi & 0xFFFFF000u);
    if (index >= 0)
    {
        ctx->cop0_index = (ctx->cop0_index & ~0x8000003Fu) |
                          (static_cast<uint32_t>(index) & 0x3Fu);
    }
    else
    {
        // MIPS sets probe failure bit (P) in Index[31].
        ctx->cop0_index |= 0x80000000u;
    }
}

void PS2Runtime::clearLLBit(R5900Context *ctx)
{
    // LL/SC reservation is tracked separately from COP0 Status.
    ctx->llbit = 0;
    ctx->lladdr = 0;
}

uint32_t PS2Runtime::alignGuestHeapValue(uint32_t value, uint32_t alignment)
{
    if (alignment == 0)
    {
        return value;
    }

    const uint32_t mask = alignment - 1u;
    if (value > (std::numeric_limits<uint32_t>::max() - mask))
    {
        return std::numeric_limits<uint32_t>::max();
    }
    return (value + mask) & ~mask;
}

bool PS2Runtime::isGuestHeapAlignmentValid(uint32_t alignment)
{
    return alignment != 0u && (alignment & (alignment - 1u)) == 0u;
}

uint32_t PS2Runtime::normalizeGuestHeapAlignment(uint32_t alignment)
{
    if (!isGuestHeapAlignmentValid(alignment))
    {
        return kGuestHeapDefaultAlignment;
    }
    return std::max(alignment, kGuestHeapDefaultAlignment);
}

uint32_t PS2Runtime::clampGuestHeapBase(uint32_t guestBase) const
{
    uint32_t normalized = guestBase;
    if (normalized >= PS2_RAM_SIZE)
    {
        normalized &= PS2_RAM_MASK;
    }
    const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    return std::min(normalized, hardLimit);
}

uint32_t PS2Runtime::clampGuestHeapLimit(uint32_t guestLimit) const
{
    const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    if (guestLimit == 0u || guestLimit > hardLimit)
    {
        return hardLimit;
    }
    return guestLimit;
}

void PS2Runtime::resetGuestHeapLocked(uint32_t guestBase, uint32_t guestLimit)
{
    uint32_t base = alignGuestHeapValue(clampGuestHeapBase(guestBase), kGuestHeapDefaultAlignment);
    uint32_t limit = clampGuestHeapLimit(guestLimit);
    if (base == 0u)
    {
        const uint32_t fallbackBase = (m_guestHeapSuggestedBase != 0u) ? m_guestHeapSuggestedBase : kGuestHeapDefaultBase;
        base = alignGuestHeapValue(clampGuestHeapBase(fallbackBase), kGuestHeapDefaultAlignment);
    }

    if (limit <= base)
    {
        base = alignGuestHeapValue(clampGuestHeapBase(m_guestHeapSuggestedBase), kGuestHeapDefaultAlignment);
        limit = clampGuestHeapLimit(0u);
    }

    if (limit <= base)
    {
        base = 0u;
        limit = 0u;
    }

    m_guestHeapBlocks.clear();
    if (limit > base)
    {
        m_guestHeapBlocks.push_back({base, limit - base, true});
    }

    m_guestHeapBase = base;
    m_guestHeapEnd = base;
    m_guestHeapLimit = limit;
    m_guestHeapConfigured = true;
}

void PS2Runtime::ensureGuestHeapInitializedLocked()
{
    if (m_guestHeapConfigured)
    {
        return;
    }

    const uint32_t suggested = (m_guestHeapSuggestedBase == 0u) ? kGuestHeapDefaultBase : m_guestHeapSuggestedBase;
    resetGuestHeapLocked(suggested, clampGuestHeapLimit(0u));
}

int32_t PS2Runtime::findGuestHeapBlockIndexLocked(uint32_t guestAddr) const
{
    const uint32_t normalizedAddr = guestAddr & PS2_RAM_MASK;
    for (size_t i = 0; i < m_guestHeapBlocks.size(); ++i)
    {
        const GuestHeapBlock &block = m_guestHeapBlocks[i];
        if (!block.free && block.addr == normalizedAddr)
        {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

uint32_t PS2Runtime::allocateGuestBlockLocked(uint32_t size, uint32_t alignment)
{
    if (size == 0u)
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    if (size > (std::numeric_limits<uint32_t>::max() - (kGuestHeapDefaultAlignment - 1u)))
    {
        return 0u;
    }

    const uint32_t allocSize = alignGuestHeapValue(size, kGuestHeapDefaultAlignment);
    if (allocSize == 0u)
    {
        return 0u;
    }

    for (size_t i = 0; i < m_guestHeapBlocks.size(); ++i)
    {
        const GuestHeapBlock block = m_guestHeapBlocks[i];
        if (!block.free)
        {
            continue;
        }

        const uint64_t blockStart = block.addr;
        const uint64_t blockEnd = blockStart + static_cast<uint64_t>(block.size);
        const uint32_t alignedAddr = alignGuestHeapValue(block.addr, normalizedAlignment);
        if (alignedAddr < block.addr)
        {
            continue;
        }

        const uint64_t alignedStart = alignedAddr;
        if (alignedStart > blockEnd)
        {
            continue;
        }

        const uint64_t allocEnd = alignedStart + static_cast<uint64_t>(allocSize);
        if (allocEnd > blockEnd)
        {
            continue;
        }

        const uint32_t prefixSize = static_cast<uint32_t>(alignedStart - blockStart);
        const uint32_t suffixSize = static_cast<uint32_t>(blockEnd - allocEnd);

        std::vector<GuestHeapBlock> replacement;
        replacement.reserve(3);
        if (prefixSize > 0u)
        {
            replacement.push_back({block.addr, prefixSize, true});
        }
        replacement.push_back({alignedAddr, allocSize, false});
        if (suffixSize > 0u)
        {
            replacement.push_back({static_cast<uint32_t>(allocEnd), suffixSize, true});
        }

        m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i));
        m_guestHeapBlocks.insert(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i),
                                 replacement.begin(),
                                 replacement.end());

        m_guestHeapEnd = std::max(m_guestHeapEnd, static_cast<uint32_t>(allocEnd));
        return alignedAddr;
    }

    return 0u;
}

void PS2Runtime::coalesceGuestHeapLocked()
{
    if (m_guestHeapBlocks.empty())
    {
        return;
    }

    size_t i = 1;
    while (i < m_guestHeapBlocks.size())
    {
        GuestHeapBlock &prev = m_guestHeapBlocks[i - 1];
        GuestHeapBlock &curr = m_guestHeapBlocks[i];
        const uint64_t prevEnd = static_cast<uint64_t>(prev.addr) + static_cast<uint64_t>(prev.size);
        if (prev.free && curr.free && prevEnd == curr.addr)
        {
            prev.size += curr.size;
            m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
}

void PS2Runtime::freeGuestBlockLocked(uint32_t guestAddr)
{
    const int32_t index = findGuestHeapBlockIndexLocked(guestAddr);
    if (index < 0)
    {
        return;
    }

    m_guestHeapBlocks[static_cast<size_t>(index)].free = true;
    coalesceGuestHeapLocked();
}

void PS2Runtime::configureGuestHeap(uint32_t guestBase, uint32_t guestLimit)
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    uint32_t normalizedBase = alignGuestHeapValue(clampGuestHeapBase(guestBase), kGuestHeapDefaultAlignment);
    if (normalizedBase == 0u)
    {
        normalizedBase = (m_guestHeapSuggestedBase != 0u) ? m_guestHeapSuggestedBase : kGuestHeapDefaultBase;
    }
    m_guestHeapSuggestedBase = normalizedBase;
    resetGuestHeapLocked(normalizedBase, guestLimit);
}

uint32_t PS2Runtime::guestMalloc(uint32_t size, uint32_t alignment)
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();
    const uint32_t a = allocateGuestBlockLocked(size, alignment);
    static const bool log = std::getenv("PS2X_HEAPLOG") != nullptr;
    if (log)
    {
        static int n = 0;
        if (n++ < 200)
            std::fprintf(stderr, "[HEAP] guestMalloc(0x%X) -> 0x%08X (Heap 0x%08X..0x%08X)\n", size, a, m_guestHeapBase, m_guestHeapLimit);
    }
    return a;
}

uint32_t PS2Runtime::guestCalloc(uint32_t count, uint32_t size, uint32_t alignment)
{
    if (count == 0u || size == 0u)
    {
        return 0u;
    }
    if (count > (std::numeric_limits<uint32_t>::max() / size))
    {
        return 0u;
    }

    const uint32_t totalSize = count * size;
    const uint32_t guestAddr = guestMalloc(totalSize, alignment);
    if (guestAddr != 0u)
    {
        uint8_t *rdram = m_memory.getRDRAM();
        if (rdram)
        {
            uint32_t physAddr = guestAddr & PS2_RAM_MASK;
            if (physAddr + totalSize <= PS2_RAM_SIZE)
                std::memset(rdram + physAddr, 0, totalSize);
        }
    }

    return guestAddr;
}

uint32_t PS2Runtime::guestRealloc(uint32_t guestAddr, uint32_t newSize, uint32_t alignment)
{
    if (guestAddr == 0u)
    {
        return guestMalloc(newSize, alignment);
    }
    if (newSize == 0u)
    {
        guestFree(guestAddr);
        return 0u;
    }

    if (newSize > (std::numeric_limits<uint32_t>::max() - (kGuestHeapDefaultAlignment - 1u)))
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    const uint32_t requestedSize = alignGuestHeapValue(newSize, kGuestHeapDefaultAlignment);

    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();

    const int32_t index = findGuestHeapBlockIndexLocked(guestAddr);
    if (index < 0)
    {
        return 0u;
    }

    const size_t blockIndex = static_cast<size_t>(index);
    const uint32_t oldAddr = m_guestHeapBlocks[blockIndex].addr;
    const uint32_t oldSize = m_guestHeapBlocks[blockIndex].size;

    if (requestedSize <= oldSize)
    {
        if (requestedSize < oldSize)
        {
            const uint32_t tailAddr = oldAddr + requestedSize;
            const uint32_t tailSize = oldSize - requestedSize;
            m_guestHeapBlocks[blockIndex].size = requestedSize;
            m_guestHeapBlocks.insert(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(blockIndex + 1u),
                                     GuestHeapBlock{tailAddr, tailSize, true});
            coalesceGuestHeapLocked();
        }
        return oldAddr;
    }

    if (blockIndex + 1u < m_guestHeapBlocks.size())
    {
        GuestHeapBlock &next = m_guestHeapBlocks[blockIndex + 1u];
        const uint64_t blockEnd = static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].addr) +
                                  static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].size);
        if (next.free && blockEnd == next.addr)
        {
            const uint64_t combined = static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].size) +
                                      static_cast<uint64_t>(next.size);
            if (combined >= requestedSize)
            {
                const uint32_t extraNeeded = requestedSize - m_guestHeapBlocks[blockIndex].size;
                m_guestHeapBlocks[blockIndex].size = requestedSize;
                if (next.size == extraNeeded)
                {
                    m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(blockIndex + 1u));
                }
                else
                {
                    next.addr += extraNeeded;
                    next.size -= extraNeeded;
                }
                m_guestHeapEnd = std::max(m_guestHeapEnd, oldAddr + requestedSize);
                return oldAddr;
            }
        }
    }

    const uint32_t newAddr = allocateGuestBlockLocked(newSize, normalizedAlignment);
    if (newAddr == 0u)
    {
        return 0u;
    }

    uint8_t *rdram = m_memory.getRDRAM();
    if (rdram)
    {
        const uint32_t copyBytes = std::min(oldSize, newSize);
        uint32_t dstPhys = newAddr & PS2_RAM_MASK;
        uint32_t srcPhys = oldAddr & PS2_RAM_MASK;
        if (dstPhys + copyBytes <= PS2_RAM_SIZE && srcPhys + copyBytes <= PS2_RAM_SIZE)
            std::memmove(rdram + dstPhys, rdram + srcPhys, copyBytes);
    }

    freeGuestBlockLocked(oldAddr);
    return newAddr;
}

void PS2Runtime::guestFree(uint32_t guestAddr)
{
    if (guestAddr == 0u)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();
    freeGuestBlockLocked(guestAddr);
}

uint32_t PS2Runtime::guestHeapBase() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapBase : m_guestHeapSuggestedBase;
}

uint32_t PS2Runtime::guestHeapEnd() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapEnd : m_guestHeapSuggestedBase;
}

uint32_t PS2Runtime::guestHeapLimit() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapLimit : m_guestHeapSuggestedBase;
}

void PS2Runtime::excludeAsyncCallbackStackRange(uint32_t lo, uint32_t hi)
{
    std::lock_guard<std::mutex> lock(m_asyncCallbackStackMutex);
    // Callback stacks grow downwards from m_asyncCallbackStackTop. If the range overlaps, put the upper limit below it.
    // Previously the interrupt/callback stacks sat exactly on the main thread's stack (0x1FE0000..0x2000000):
    // timer handlers overwrote the saved registers of main/loaderLoop -> thread 1 ended at "quit game".
    if (hi > m_asyncCallbackStackFloor && lo < m_asyncCallbackStackTop)
    {
        const uint32_t newTop = lo & ~0xFFFu;
        if (newTop > m_asyncCallbackStackFloor)
        {
            std::fprintf(stderr, "[ps2x] callback stacks moved below the main stack: upper limit 0x%08X -> 0x%08X\n", m_asyncCallbackStackTop, newTop);
            m_asyncCallbackStackTop = newTop;
        }
        else
        {
            std::fprintf(stderr, "[ps2x] WARNING: callback stacks overlap the main stack 0x%08X..0x%08X, no room below\n", lo, hi);
        }
    }
}

uint32_t PS2Runtime::reserveAsyncCallbackStack(uint32_t size, uint32_t alignment)
{
    if (size == 0u)
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    const uint32_t allocSize = alignGuestHeapValue(size, kGuestHeapDefaultAlignment);
    if (allocSize == 0u)
    {
        return 0u;
    }

    std::lock_guard<std::mutex> lock(m_asyncCallbackStackMutex);
    uint32_t top = m_asyncCallbackStackTop;
    if (top > PS2_RAM_SIZE)
    {
        top = PS2_RAM_SIZE;
    }
    top &= ~(kGuestHeapDefaultAlignment - 1u);

    if (top <= allocSize)
    {
        return 0u;
    }

    uint32_t base = top - allocSize;
    base &= ~(normalizedAlignment - 1u);
    if (base < m_asyncCallbackStackFloor || base >= top)
    {
        return 0u;
    }

    m_asyncCallbackStackTop = base;
    return top - 0x10u;
}

uint8_t PS2Runtime::Load8(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read8(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint16_t PS2Runtime::Load16(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read16(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint32_t PS2Runtime::Load32(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read32(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint64_t PS2Runtime::Load64(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read64(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

__m128i PS2Runtime::Load128(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read128(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return _mm_setzero_si128();
    }
}

void PS2Runtime::Store8(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint8_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 1u, value, 0u, "WRITE8", ctx);
    try
    {
        m_memory.write8(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store16(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint16_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 2u, value, 0u, "WRITE16", ctx);
    try
    {
        m_memory.write16(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store32(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint32_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 4u, value, 0u, "WRITE32", ctx);
    try
    {
        m_memory.write32(vaddr, value);
        drainCompletedDmacHandlers(rdram);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store64(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint64_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 8u, value, 0u, "WRITE64", ctx);
    try
    {
        m_memory.write64(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store128(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, __m128i value)
{
    alignas(16) uint64_t _parts[2];
    _mm_storeu_si128(reinterpret_cast<__m128i *>(_parts), value);
    ps2TraceGuestWrite(rdram, vaddr, 16u, _parts[0], _parts[1], "WRITE128", ctx);
    try
    {
        m_memory.write128(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::kickGifDmaChainFromMMIO(uint8_t *rdram,
                                         R5900Context *ctx,
                                         uint32_t dPcrValue,
                                         uint32_t dStatValue,
                                         uint32_t tadr,
                                         uint32_t chcr)
{
    constexpr uint32_t D_PCR = 0x1000E020u;
    constexpr uint32_t D_STAT = 0x1000E010u;
    constexpr uint32_t GIF_TADR = 0x1000A030u;
    constexpr uint32_t GIF_CHCR = 0x1000A000u;

    ps2TraceGuestWrite(rdram, D_PCR, 4u, dPcrValue, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(D_PCR, dPcrValue);
    ps2TraceGuestWrite(rdram, D_STAT, 4u, dStatValue, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(D_STAT, dStatValue);
    ps2TraceGuestWrite(rdram, GIF_TADR, 4u, tadr, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(GIF_TADR, tadr);
    ps2TraceGuestWrite(rdram, GIF_CHCR, 4u, chcr, 0u, "WRITE32", ctx);
    if (m_memory.tryProcessNativeGifImageUploadChain(m_gs, tadr, chcr))
    {
        drainCompletedDmacHandlers(rdram);
        return;
    }
    if (m_memory.tryProcessNativeGifPackedChain(m_gs, tadr, chcr))
    {
        drainCompletedDmacHandlers(rdram);
        return;
    }
    m_memory.writeIORegister(GIF_CHCR, chcr);
    m_memory.processPendingTransfers();
    drainCompletedDmacHandlers(rdram);
}

void PS2Runtime::requestStop()
{
    m_stopRequested.store(true, std::memory_order_relaxed);
    if (m_eeScheduler)
    {
        m_eeScheduler->requestStop();
    }
}

bool PS2Runtime::isStopRequested() const
{
    return m_stopRequested.load(std::memory_order_relaxed);
}

EeScheduler &PS2Runtime::eeScheduler()
{
    return *m_eeScheduler;
}

const EeScheduler &PS2Runtime::eeScheduler() const
{
    return *m_eeScheduler;
}

void PS2Runtime::postEeEvent(EeEvent event)
{
    m_eeScheduler->postEvent(event);
}

// Cycle estimate of the EE (for timers, VSync spacing, time budgets in the game), adjustable at run time:
//   PS2X_EE_LOOP_CYCLES  cycles per backward loop jump in the translated code (default 32)
//   PS2X_EE_CALL_CYCLES  cycles per function transition (default 8)
uint32_t ps2xEeLoopCycles() noexcept
{
    static const uint32_t v = [] { const char *e = std::getenv("PS2X_EE_LOOP_CYCLES"); const unsigned long x = e ? std::strtoul(e, nullptr, 10) : 0ul; return x ? (uint32_t)x : 32u; }();
    return v;
}
uint32_t ps2xEeCallCycles() noexcept
{
    static const uint32_t v = [] { const char *e = std::getenv("PS2X_EE_CALL_CYCLES"); const unsigned long x = e ? std::strtoul(e, nullptr, 10) : 0ul; return x ? (uint32_t)x : 8u; }();
    return v;
}

bool PS2Runtime::ckSlow(uint32_t cycles) noexcept
{
    // 19 Dec 2026 (bisect j5038: first build with micro stutter = pc1233, this fast path; Siberia slow frames 0.1 % -> 5.9 %%):
    // events (timers, interrupts, thread switches) arrived up to a batch late, the game missed its VBlank. Off by default.
    static const bool fast = [] { const char *e = std::getenv("PS2X_CK_FAST"); return e && *e == '1'; }();
    m_ckLoopCycles = ps2xEeLoopCycles(); m_ckCallCycles = ps2xEeCallCycles();
    const uint64_t c = m_ckPend + cycles; m_ckPend = 0;
    const bool due = m_eeScheduler->checkpointDue(static_cast<uint32_t>(std::min<uint64_t>(c, 0xFFFFFFFFull)));
    m_ckLeft = (!due && fast) ? m_eeScheduler->fastBudget() : 0u;
    return due;
}
bool PS2Runtime::eeCheckpointDueSlow(uint32_t cycles) noexcept
{
    const bool due = ckSlow(cycles);
    if (due)
        ++g_dispatchUnwindCount; // generated code returns with ctx->pc at a loop head: an unwind, not a return
    return due;
}

[[noreturn]] void PS2Runtime::eeWaitVSyncTicks(uint32_t ticks, uint32_t resumePc)
{
    const uint64_t currentTick = m_eeScheduler->currentVSyncTick();
    const uint64_t waitTicks = std::max<uint64_t>(1u, ticks);
    m_eeScheduler->waitVSync(currentTick + waitTicks - 1u,
                             0,
                             [resumePc](R5900Context &context)
                             {
                                 context.pc = resumePc;
                             });
}

void PS2Runtime::addEeExitHandler(int threadId, uint32_t function, uint32_t argument)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    m_eeExitHandlers[threadId].push_back({function, argument});
}

std::vector<PS2Runtime::EeExitHandlerRegistration> PS2Runtime::takeEeExitHandlers(int threadId)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    auto it = m_eeExitHandlers.find(threadId);
    if (it == m_eeExitHandlers.end())
    {
        return {};
    }
    auto handlers = std::move(it->second);
    m_eeExitHandlers.erase(it);
    return handlers;
}

void PS2Runtime::removeEeExitHandlers(int threadId)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    m_eeExitHandlers.erase(threadId);
}

bool PS2Runtime::findEeSyscallOverride(uint32_t syscallNumber, uint32_t &handler) const
{
    std::lock_guard lock(m_eeKernelStateMutex);
    const auto it = m_eeSyscallOverrides.find(syscallNumber);
    if (it == m_eeSyscallOverrides.end())
    {
        return false;
    }
    handler = it->second;
    return true;
}

void PS2Runtime::setEeSyscallOverride(uint8_t *rdram, uint32_t syscallNumber, uint32_t handler)
{
    constexpr uint32_t kTableBase = 0x80011F80u & 0x1FFFFFFFu;
    constexpr uint32_t kMirrorLimit = 0x00080000u;
    const int64_t offset = static_cast<int64_t>(static_cast<int32_t>(syscallNumber)) * 4;
    const int64_t address = static_cast<int64_t>(kTableBase) + offset;

    std::lock_guard lock(m_eeKernelStateMutex);
    if (handler == 0u)
    {
        m_eeSyscallOverrides.erase(syscallNumber);
    }
    else
    {
        m_eeSyscallOverrides[syscallNumber] = handler;
    }
    if (!rdram || address < 0 || address + 4 > kMirrorLimit)
    {
        return;
    }
    const uint32_t guestAddress = static_cast<uint32_t>(address);
    std::memcpy(rdram + guestAddress, &handler, sizeof(handler));
    if (handler == 0u)
    {
        m_eeSyscallMirrorAddresses.erase(guestAddress);
    }
    else
    {
        m_eeSyscallMirrorAddresses.insert(guestAddress);
    }
}

void PS2Runtime::initializeEeKernelState(uint8_t *rdram)
{
    if (!rdram)
    {
        return;
    }
    constexpr uint32_t kTableGuestBase = 0x80011F80u;
    constexpr uint32_t kTableBase = kTableGuestBase & 0x1FFFFFFFu;
    constexpr uint32_t kMirrorLimit = 0x00080000u;
    constexpr uint32_t kProbeBase = 0x000002F0u;

    std::lock_guard lock(m_eeKernelStateMutex);
    for (const uint32_t address : m_eeSyscallMirrorAddresses)
    {
        const uint32_t zero = 0u;
        std::memcpy(rdram + address, &zero, sizeof(zero));
    }
    m_eeSyscallMirrorAddresses.clear();
    const uint32_t high = kTableGuestBase >> 16;
    const uint32_t low = kTableGuestBase & 0xFFFFu;
    std::memcpy(rdram + kProbeBase, &high, sizeof(high));
    std::memcpy(rdram + kProbeBase + 8u, &low, sizeof(low));
    m_eeSyscallMirrorAddresses.insert(kProbeBase);
    m_eeSyscallMirrorAddresses.insert(kProbeBase + 8u);

    for (const auto &[syscallNumber, handler] : m_eeSyscallOverrides)
    {
        const int64_t offset = static_cast<int64_t>(static_cast<int32_t>(syscallNumber)) * 4;
        const int64_t address = static_cast<int64_t>(kTableBase) + offset;
        if (address < 0 || address + 4 > kMirrorLimit)
        {
            continue;
        }
        const uint32_t guestAddress = static_cast<uint32_t>(address);
        std::memcpy(rdram + guestAddress, &handler, sizeof(handler));
        m_eeSyscallMirrorAddresses.insert(guestAddress);
    }
}

void PS2Runtime::HandleIntegerOverflow(R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_INTEGER_OVERFLOW);
}

void PS2Runtime::run()
{
    m_stopRequested.store(false, std::memory_order_relaxed);
    ps2_stubs::resetSifState();
    resetIop();
    ps2_stubs::resetAudioStubState();
    ps2_stubs::resetMpegStubState();
    initializeEeKernelState(m_memory.getRDRAM());
    m_cpuContext.r[4] = _mm_setzero_si128();
    m_cpuContext.r[5] = _mm_setzero_si128();
    m_cpuContext.r[29] = _mm_set_epi64x(0, static_cast<int64_t>(PS2_RAM_SIZE - 0x10u));
    m_debugPc.store(m_cpuContext.pc, std::memory_order_relaxed);
    m_debugRa.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[31], 0)), std::memory_order_relaxed);
    m_debugSp.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[29], 0)), std::memory_order_relaxed);
    m_debugGp.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[28], 0)), std::memory_order_relaxed);

    RUNTIME_LOG("Starting execution at address 0x" << std::hex << m_cpuContext.pc << std::dec);

    // A blank image to use as a framebuffer
    Image blank = GenImageColor(FB_WIDTH, FB_HEIGHT, BLANK);
    Texture2D frameTex{};
    if (IsWindowReady())   // the texture needs an OpenGL context
        frameTex = LoadTextureFromImage(blank);
    UnloadImage(blank);

    std::atomic<bool> gameThreadFinished{false};

    std::thread gameThread([&]()
                           {
        ThreadNaming::SetCurrentThreadName("GameThread"); ts2ProfThread("GameThread");
        // EE FPU rounding as in PCSX2 (EmuConfig.Cpu.FPUFPCR -> MXCSR of the EE thread):
        // The EE FPU rounds towards zero in hardware; PCSX2 forces eeRoundMode=3 (chop) for SotC.
        // PS2X_EE_ROUND=chop sets MXCSR.RC=11 for the game thread, "chop_daz" additionally FTZ+DAZ.
        // Default "chop_daz" like the PCSX2 GameDB for SotC (eeRoundMode 3); "aus" = host default
        const char *rmEnv = std::getenv("PS2X_EE_ROUND");
        if (const char *rm = (rmEnv && *rmEnv) ? rmEnv : "chop_daz"; std::strcmp(rm, "aus") != 0)
        {
            unsigned int csr = _mm_getcsr() & ~0x6000u;
            if (std::strncmp(rm, "chop", 4) == 0) csr |= 0x6000u;          // Richtung null
            else if (std::strcmp(rm, "down") == 0) csr |= 0x2000u;
            else if (std::strcmp(rm, "up") == 0) csr |= 0x4000u;
            if (std::strstr(rm, "daz")) csr |= 0x8040u;                    // FTZ + DAZ
            _mm_setcsr(csr);
            std::fprintf(stderr, "[ps2x] EE-Rundung: %s (MXCSR=0x%04X)\n", rm, csr);
        }
        try
        {
            m_eeScheduler->reset(m_memory.getRDRAM(), m_cpuContext);
            m_eeScheduler->run();
            uint32_t pc = m_debugPc.load(std::memory_order_relaxed);
            RUNTIME_LOG("Game thread returned. PC=0x" << std::hex << pc
                      << " RA=0x" << static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[31], 0)) << std::dec << std::endl);
        }
        catch (const std::exception &e)
        {
            std::cerr << "Error during program execution: " << e.what() << std::endl;
        }
        catch (...)
        {
            std::cerr << "Error during program execution: unknown exception" << std::endl;
        }
        gameThreadFinished.store(true, std::memory_order_release); });

    uint64_t tick = 0;
    // Without OpenGL (VM without a graphics driver, remote desktop) InitWindow fails; then there is no host window and
    // WindowShouldClose() reports "close" right away. The game still runs (PCSX2 GS window or the VU1 decode run
    // during setup): only pace the loop instead of drawing.
    const bool ohneHostFenster = !IsWindowReady();
    if (ohneHostFenster)
        std::fprintf(stderr, "[run] no host window (OpenGL not available) - running without\n");
    while (!isStopRequested() && !gameThreadFinished.load(std::memory_order_acquire))
    {
        // Without a host window, or with the PCSX2 GS drawing into its own window (our window is hidden): the old
        // present loop only spun in raylib's frame wait (~12 % of a core in glfwGetTime). Sleep instead.
        static const bool nurGsFenster = [] {
            const char *show = std::getenv("PS2X_SHOW_HOST_WINDOW");
            return ps2xGsBridgeActive() && !(show && *show == '1'); }();
        if (ohneHostFenster || nurGsFenster)
        {
#if defined(__ANDROID__)
            ps2xAndroidPumpe(16);   // activity events (window, gamepad) instead of the raylib loop
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
#endif
            continue;
        }
        PS2_IF_AGRESSIVE_LOGS({
            tick++;
            if ((tick % 120) == 0)
            {
                uint64_t curDma = m_memory.dmaStartCount();
                uint64_t curGif = m_memory.gifCopyCount();
                uint64_t curGs = m_memory.gsWriteCount();
                uint64_t curVif = m_memory.vifWriteCount();
                const GSRegisters &gs = m_memory.gs();
                const uint32_t dbgPc = m_debugPc.load(std::memory_order_relaxed);
                const uint32_t dbgRa = m_debugRa.load(std::memory_order_relaxed);
                const uint32_t dbgSp = m_debugSp.load(std::memory_order_relaxed);
                const uint32_t dbgGp = m_debugGp.load(std::memory_order_relaxed);
                const auto eeSnapshot = m_eeScheduler->snapshot();

                RUNTIME_LOG("[run:tick] tick=" << tick
                                               << " pc=0x" << std::hex << dbgPc
                                               << " ra=0x" << dbgRa
                                               << " sp=0x" << dbgSp
                                               << " gp=0x" << dbgGp
                                               << " dispfb1=0x" << gs.dispfb1
                                               << " display1=0x" << gs.display1
                                               << std::dec
                                               << " activeThreads=" << eeSnapshot.threads.size()
                                               << " dma=" << curDma
                                               << " gif=" << curGif
                                               << " gsw=" << curGs
                                               << " vif=" << curVif
                                               << std::endl);

            }
        });
        uint32_t presentWidth = FB_WIDTH;
        uint32_t presentHeight = DEFAULT_DISPLAY_HEIGHT;
        UploadFrame(frameTex, this, presentWidth, presentHeight);

        BeginDrawing();
        ClearBackground(BLACK);
        const float srcWidth = static_cast<float>(std::max<uint32_t>(1u, presentWidth));
        const float srcHeight = static_cast<float>(std::max<uint32_t>(1u, presentHeight));
        const float screenWidth = static_cast<float>(GetScreenWidth());
        const float screenHeight = static_cast<float>(GetScreenHeight());
        const float scale = std::min(screenWidth / srcWidth, screenHeight / srcHeight);
        const float dstWidth = srcWidth * scale;
        const float dstHeight = srcHeight * scale;
        const Rectangle srcRect{0.0f, 0.0f, srcWidth, srcHeight};
        const Rectangle dstRect{
            (screenWidth - dstWidth) * 0.5f,
            (screenHeight - dstHeight) * 0.5f,
            dstWidth,
            dstHeight};
        DrawTexturePro(frameTex, srcRect, dstRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        if (m_debugUiInitialized && m_debugUiDrawCallback)
        {
            m_debugUiDrawCallback(*this, m_debugUiUserData);
        }
        EndDrawing();

        if (WindowShouldClose())
        {
            RUNTIME_LOG("[run] window close requested, breaking out of loop");
            requestStop();
            break;
        }
    }

    requestStop();
    if (gameThread.joinable())
    {
        gameThread.join();
    }

    if (m_debugUiInitialized && m_debugUiShutdownCallback)
    {
        m_debugUiShutdownCallback(*this, m_debugUiUserData);
        m_debugUiInitialized = false;
    }
    if (IsWindowReady())
    {
        UnloadTexture(frameTex);
        CloseWindow();
    }

    RUNTIME_LOG("[run] exiting loop");
}
