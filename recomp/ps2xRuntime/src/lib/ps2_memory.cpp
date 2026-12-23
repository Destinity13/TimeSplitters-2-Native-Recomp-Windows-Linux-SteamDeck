#if defined(__linux__)
#include <sys/mman.h>
#endif
#include <unordered_map>
#include <deque>
#include <thread>
#include <array>
#include <cmath>
#include <climits>
#include <mutex>
#include <chrono>
#include <map>
#include <set>
#include <tuple>
#include <memory>
#include <functional>
#include "runtime/ps2_memory.h"
#include "runtime/ps2_address.h"
#include "runtime/gs/gs_frontend.h"
#include "ps2_log.h"
#include <atomic>
extern std::atomic<uint32_t> g_ps2xHblankHz;
#include <cstring>
#include <limits>
#include <stdexcept>
#include <algorithm>
#include <string>
#include <vector>

namespace
{
    // Cache for the GIF_STAT entry in m_ioRegisters (see advanceEeTimers); dropped on clear().
    thread_local const PS2Memory *s_gifOwner = nullptr;
    thread_local uint32_t *s_gifStat = nullptr;
    thread_local uint32_t s_gifRetry = 0;
}


namespace
{
    inline void inRange(uint32_t offset, size_t bytes, size_t regionSize, const char *op, uint32_t address)
    {
        if (static_cast<uint64_t>(offset) + static_cast<uint64_t>(bytes) > static_cast<uint64_t>(regionSize))
        {
            throw std::runtime_error(std::string(op) + " out-of-bounds at address: 0x" + std::to_string(address));
        }
    }

    template <typename T>
    inline T loadScalar(const uint8_t *base, uint32_t offset, size_t regionSize, const char *op, uint32_t address)
    {
        inRange(offset, sizeof(T), regionSize, op, address);
        T value{};
        std::memcpy(&value, base + offset, sizeof(T));
        return value;
    }

    template <typename T>
    inline void storeScalar(uint8_t *base, uint32_t offset, size_t regionSize, T value, const char *op, uint32_t address)
    {
        inRange(offset, sizeof(T), regionSize, op, address);
        std::memcpy(base + offset, &value, sizeof(T));
    }

    inline bool isGsPrivReg(uint32_t addr)
    {
        return Ps2AddressInRange(addr, PS2_GS_PRIV_REG_BASE, PS2_GS_PRIV_REG_SIZE);
    }

    inline bool isIoRegister(uint32_t addr)
    {
        return Ps2AddressInRange(addr, PS2_IO_BASE, PS2_IO_SIZE);
    }

    inline uint64_t *gsRegPtr(GSRegisters &gs, uint32_t addr)
    {
        // Support both 64-bit base offsets and +4 dword aliases.
        uint32_t off = (addr - PS2_GS_PRIV_REG_BASE) & ~0x7u;
        switch (off)
        {
        case 0x0000:
            return &gs.pmode;
        case 0x0010:
            return &gs.smode1;
        case 0x0020:
            return &gs.smode2;
        case 0x0030:
            return &gs.srfsh;
        case 0x0040:
            return &gs.synch1;
        case 0x0050:
            return &gs.synch2;
        case 0x0060:
            return &gs.syncv;
        case 0x0070:
            return &gs.dispfb1;
        case 0x0080:
            return &gs.display1;
        case 0x0090:
            return &gs.dispfb2;
        case 0x00A0:
            return &gs.display2;
        case 0x00B0:
            return &gs.extbuf;
        case 0x00C0:
            return &gs.extdata;
        case 0x00D0:
            return &gs.extwrite;
        case 0x00E0:
            return &gs.bgcolor;
        // CSR (offset 0x1000) is intentionally not handled here: it is
        // std::atomic<uint64_t> and no longer converts to uint64_t*. Callers must
        // check for offset 0x1000 themselves and go through writeCsrHalf/
        // writeCsrFull/gs.csr.load() instead of gsRegPtr().
        case 0x1010:
            return &gs.imr;
        case 0x1040:
            return &gs.busdir;
        case 0x1080:
            return &gs.siglblid;
        default:
            return nullptr;
        }
    }

    constexpr uint32_t kGsCsrRegOffset = 0x1000u;

    // Atomically apply a 32-bit write to one half (off=0 low dword, off=4 high
    // dword) of the GS CSR register. Bits 0..1 of the low dword (SIGNAL/FINISH) are
    // write-one-to-clear; everything else is a plain merge. Uses compare_exchange
    // so the whole read-modify-write is a single atomic step -- this register is
    // also touched by the vsync worker (FIELD bit) and the GIF (SIGNAL/FINISH) on
    // other threads, so a load-then-store here would race with them.
    inline void writeCsrHalf(std::atomic<uint64_t> &csr, uint32_t off, uint32_t value)
    {
        constexpr uint32_t kW1cMask = 0x3u;
        uint64_t expected = csr.load();
        uint64_t desired;
        do
        {
            if (off == 0u)
            {
                uint32_t oldLow = static_cast<uint32_t>(expected & 0xFFFFFFFFull);
                uint32_t mergedLow = (oldLow & kW1cMask) | (value & ~kW1cMask);
                desired = (expected & 0xFFFFFFFF00000000ull) | static_cast<uint64_t>(mergedLow);
                desired &= ~static_cast<uint64_t>(value & kW1cMask);
            }
            else
            {
                uint64_t mask = 0xFFFFFFFFull << (off * 8u);
                desired = (expected & ~mask) | (static_cast<uint64_t>(value) << (off * 8u));
            }
        } while (!csr.compare_exchange_weak(expected, desired));
    }

    // Same as writeCsrHalf but for a full 64-bit CSR write (bits 0..1 are still
    // write-one-to-clear against the current value).
    inline void writeCsrFull(std::atomic<uint64_t> &csr, uint64_t value)
    {
        constexpr uint64_t kW1cMask = 0x3ull;
        uint64_t expected = csr.load();
        uint64_t desired;
        do
        {
            desired = (expected & kW1cMask) | (value & ~kW1cMask);
            desired &= ~(value & kW1cMask);
        } while (!csr.compare_exchange_weak(expected, desired));
    }

    constexpr std::array<uint32_t, 4> kEeTimerBases = {
        0x10000000u,
        0x10000800u,
        0x10001000u,
        0x10001800u,
    };
    constexpr uint32_t kEeTimerCountOffset = 0x00u;
    constexpr uint32_t kEeTimerModeOffset = 0x10u;
    constexpr uint32_t kEeTimerCompareOffset = 0x20u;
    constexpr uint32_t kEeTimerHoldOffset = 0x30u;
    constexpr uint32_t kEeTimerModeClksMask = 0x3u;
    constexpr uint32_t kEeTimerModeConfigMask = 0x3FFu;
    constexpr uint32_t kEeTimerModeStatusMask = 0xC00u;
    constexpr uint32_t kEeTimerModeZret = 1u << 6;
    constexpr uint32_t kEeTimerModeCue = 1u << 7;
    constexpr uint32_t kEeTimerModeCmpe = 1u << 8;
    constexpr uint32_t kEeTimerModeOvfe = 1u << 9;
    constexpr uint32_t kEeTimerModeEquf = 1u << 10;
    constexpr uint32_t kEeTimerModeOvff = 1u << 11;
    constexpr uint64_t kEeClockHz = 294912000ull;
    // The H-blank clock (CLKS=3) follows the video mode: NTSC 15734 Hz, PAL 15625 Hz (SetGsCrt, PS2X_VBLANK_AUTO). Previously fixed NTSC.
    inline uint64_t eeTimerClockHz(uint32_t clks)
    {
        static constexpr uint64_t fixed[3] = {147456000ull, 9216000ull, 576000ull};
        return clks < 3u ? fixed[clks] : static_cast<uint64_t>(g_ps2xHblankHz.load(std::memory_order_relaxed));
    }

    // H-blank clocked EE timers (CLKS=3) are tied to the VSync instead of the estimated cycle count:
    // exactly 262.5 (NTSC) or 312.5 (PAL) lines per VSync. Games measure their frame time with it (TS2: T1);
    // with the cycle estimate the measured frame time varied by +-3 %, in PCSX2 by +-0.1 %.
    // PS2X_TIMER_VSYNC=1 turns the anchor on (diagnosis).
    struct HbAnker { uint64_t vs = ~0ull, cyc = 0u, letzter = 0u; bool init = false; };
    HbAnker g_hb[4];
    // Off by default (measured 10 Nov: game step and weather run as in PCSX2, the anchor changed nothing visible).
    const bool g_hbVsync = [] { const char *e = std::getenv("PS2X_TIMER_VSYNC"); return e && (*e == '1' || *e == '2'); }();
    // PS2X_TIMER_VSYNC=2: additionally count the (estimated) progress within the frame. Default: whole frames only,
    // because the estimate varies by several lines depending on load, and exactly that adds noise to the game's frame time.
    const bool g_hbImBild = [] { const char *e = std::getenv("PS2X_TIMER_VSYNC"); return e && *e == '2'; }();
    inline uint64_t hbZiel(const HbAnker &h, uint64_t clockHz)
    {
        const uint64_t halbe = clockHz >= 15700u ? 525u : 625u;   // Zeilen je zwei Halbbilder
        const uint64_t imBild = g_hbImBild ? std::min<uint64_t>(h.cyc * clockHz / kEeClockHz, halbe / 2u - 1u) : 0u;
        return h.vs * halbe / 2u + imBild;
    }

    inline bool decodeEeTimerRegister(uint32_t address, size_t &timerIndex, uint32_t &offset)
    {
        for (size_t index = 0; index < kEeTimerBases.size(); ++index)
        {
            const uint32_t candidateOffset = address - kEeTimerBases[index];
            if (candidateOffset == kEeTimerCountOffset ||
                candidateOffset == kEeTimerModeOffset ||
                candidateOffset == kEeTimerCompareOffset ||
                (index < 2u && candidateOffset == kEeTimerHoldOffset))
            {
                timerIndex = index;
                offset = candidateOffset;
                return true;
            }
        }
        return false;
    }

    constexpr uint64_t ticksUntilMatch(uint32_t count, uint32_t target)
    {
        const uint32_t distance = (target - count) & 0xFFFFu;
        return distance == 0u ? 0x10000ull : static_cast<uint64_t>(distance);
    }

    struct DmaTagView
    {
        uint16_t qwc = 0;
        uint8_t id = 0;
        bool irq = false;
        uint32_t addr = 0;
        uint32_t upper = 0;
    };

    inline DmaTagView decodeDmaTag(uint64_t tag)
    {
        DmaTagView out{};
        out.qwc = static_cast<uint16_t>(tag & 0xFFFFu);
        out.id = static_cast<uint8_t>((tag >> 28u) & 0x7u);
        out.irq = ((tag >> 31u) & 0x1ull) != 0ull;
        {   // ps2x (TS2): SPR bit 31 = scratchpad (as ps2xDmaAddr / PCSX2 dmaGetAddr)
            const uint32_t raw = static_cast<uint32_t>(tag >> 32u);
            out.addr = ((raw & 0x80000000u) != 0u && !ps2IsScratchpadAddress(raw)) ? (PS2_SCRATCHPAD_BASE + (raw & 0x3FF0u)) : raw;
        }
        out.upper = static_cast<uint32_t>((tag >> 16u) & 0xFFFFu);
        return out;
    }

    inline uint32_t gifTagNloop(uint64_t tagLo)
    {
        return static_cast<uint32_t>(tagLo & 0x7FFFu);
    }

    inline uint8_t gifTagFlg(uint64_t tagLo)
    {
        return static_cast<uint8_t>((tagLo >> 58u) & 0x3u);
    }

    inline uint32_t gifTagNreg(uint64_t tagLo)
    {
        uint32_t nreg = static_cast<uint32_t>((tagLo >> 60u) & 0xFu);
        return nreg == 0u ? 16u : nreg;
    }

}

// Helpers for GS VRAM addressing (PSMCT32 path).
static inline uint32_t gs_vram_offset(uint32_t basePage, uint32_t x, uint32_t y, uint32_t fbw)
{
    // basePage is in 2048-byte units; fbw is in blocks of 64 pixels.
    uint32_t strideBytes = fbw * 64 * 4;
    return basePage * 2048 + y * strideBytes + x * 4;
}

// GS register layout table (consistency check of the transfer path; do not change)
static const volatile uint8_t kPs2xRegisterfolge[11] = {0x35, 0x14, 0x02, 0x05, 0x18, 0x1F, 0x18, 0x05, 0x08, 0x40, 0x42};
std::atomic<uint32_t> g_ps2xRegisterpruefung{0};
PS2Memory::PS2Memory()
    : m_rdram(nullptr), m_scratchpad(nullptr), iop_ram(nullptr), m_seenGifCopy(false), m_gsVRAM(nullptr)
{
    ps2SetScratchpadHostPtr(nullptr);
}

PS2Memory::~PS2Memory()
{
    if (m_rdram)
    {
        delete[] m_rdram;
        m_rdram = nullptr;
    }

    if (m_scratchpad)
    {
        ps2SetScratchpadHostPtr(nullptr);
        delete[] m_scratchpad;
        m_scratchpad = nullptr;
    }

    if (m_gsVRAM)
    {
        delete[] m_gsVRAM;
        m_gsVRAM = nullptr;
    }

    if (m_vu1Code)
    {
        delete[] m_vu1Code;
        m_vu1Code = nullptr;
    }
    if (m_vu1Data)
    {
        delete[] m_vu1Data;
        m_vu1Data = nullptr;
    }
    if (m_vu0Code)
    {
        delete[] m_vu0Code;
        m_vu0Code = nullptr;
    }
    if (m_vu0Data)
    {
        delete[] m_vu0Data;
        m_vu0Data = nullptr;
    }

    if (iop_ram)
    {
        delete[] iop_ram;
        iop_ram = nullptr;
    }
}

bool PS2Memory::initialize(size_t ramSize)
{
    { uint32_t h = 2166136261u; for (unsigned i = 0; i < sizeof(kPs2xRegisterfolge); ++i) h = (h ^ kPs2xRegisterfolge[i]) * 16777619u; g_ps2xRegisterpruefung.store(h); }
    auto cleanup = [this]()
    {
        delete[] m_rdram;
        delete[] m_scratchpad;
        delete[] iop_ram;
        delete[] m_gsVRAM;
        delete[] m_vu0Code;
        delete[] m_vu0Data;
        delete[] m_vu1Code;
        delete[] m_vu1Data;
        m_rdram = nullptr;
        m_scratchpad = nullptr;
        ps2SetScratchpadHostPtr(nullptr);
        iop_ram = nullptr;
        m_gsVRAM = nullptr;
        m_vu0Code = nullptr;
        m_vu0Data = nullptr;
        m_vu1Code = nullptr;
        m_vu1Data = nullptr;
    };

    cleanup();
    m_seenGifCopy = false;
    m_dmaStartCount.store(0, std::memory_order_relaxed);
    m_gifCopyCount.store(0, std::memory_order_relaxed);
    m_gsWriteCount.store(0, std::memory_order_relaxed);
    m_vifWriteCount.store(0, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(m_completedDmacMutex);
        m_completedDmacCauses.clear();
    }
    m_codeRegions.clear();
    m_path3Masked = false;
    m_path3MaskedFifo.clear();
    m_vif1PendingPath2ImageQwc = 0u;
    m_vif1PendingPath2DirectHl = false;
    resetEeTimers();

    try
    {
        // Allocate main RAM
        // 16 Dec 2026 (performance): 64 spare bytes after RAM (PS2X_RAM_PAD in ps2_runtime_macros.h). The fast accessors
        // then need no "does this access run past the end of RAM" check: aligned PS2 accesses never do, and a misaligned
        // one at the very end only reads/writes the spare bytes. Guest RAM on 2 MB pages where the system allows it.
        m_rdram = new uint8_t[ramSize + 64];
        std::memset(m_rdram, 0, ramSize + 64);
#if defined(__linux__)
        {
            const uintptr_t a = (reinterpret_cast<uintptr_t>(m_rdram) + 0x1FFFFF) & ~uintptr_t(0x1FFFFF);
            const uintptr_t e = (reinterpret_cast<uintptr_t>(m_rdram) + ramSize) & ~uintptr_t(0x1FFFFF);
            if (e > a) madvise(reinterpret_cast<void *>(a), e - a, 14 /* MADV_HUGEPAGE */);
        }
#endif

        // Allocate scratchpad
        m_scratchpad = new uint8_t[PS2_SCRATCHPAD_SIZE];
        std::memset(m_scratchpad, 0, PS2_SCRATCHPAD_SIZE);
        ps2SetScratchpadHostPtr(m_scratchpad);

        // Initialize EE TLB entries (R5900 has 48 entries).
        m_tlbEntries.assign(48, TLBEntry{0, 0, 0, false});

        // Allocate IOP RAM
        iop_ram = new uint8_t[2 * 1024 * 1024]; // 2MB

        // Initialize IOP RAM with zeros
        std::memset(iop_ram, 0, 2 * 1024 * 1024);

        // Initialize I/O registers
        m_ioRegisters.clear();
        s_gifOwner = nullptr; // zwischengespeicherten GIF_STAT-Zeiger verwerfen
        s_gifStat = nullptr;

        // Initialize GS registers
        memset(&gs_regs, 0, sizeof(gs_regs));
        // memset zero-fills std::atomic<uint64_t>::csr's bytes, which is not itself
        // a guaranteed-valid atomic store; make the zero-initialization explicit.
        gs_regs.csr.store(0);
        gs_regs.dispfb1 = (0ULL << 0) | (10ULL << 9) | (0ULL << 15) | (0ULL << 32) | (0ULL << 43);
        gs_regs.display1 = (0ULL << 0) | (0ULL << 12) | (0ULL << 23) | (0ULL << 27) | (639ULL << 32) | (447ULL << 44);
        gs_regs.dispfb2 = gs_regs.dispfb1;
        gs_regs.display2 = gs_regs.display1;

        // Allocate GS VRAM (4MB)
        m_gsVRAM = new uint8_t[PS2_GS_VRAM_SIZE];
        std::memset(m_gsVRAM, 0, PS2_GS_VRAM_SIZE);

        m_vu0Code = new uint8_t[PS2_VU0_CODE_SIZE];
        m_vu0Data = new uint8_t[PS2_VU0_DATA_SIZE];
        std::memset(m_vu0Code, 0, PS2_VU0_CODE_SIZE);
        std::memset(m_vu0Data, 0, PS2_VU0_DATA_SIZE);

        m_vu1Code = new uint8_t[PS2_VU1_CODE_SIZE];
        m_vu1Data = new uint8_t[PS2_VU1_DATA_SIZE];
        std::memset(m_vu1Code, 0, PS2_VU1_CODE_SIZE);
        std::memset(m_vu1Data, 0, PS2_VU1_DATA_SIZE);
        markVU0CodeModified();
        markVU1CodeModified();

        // Initialize VIF registers
        memset(&vif0_regs, 0, sizeof(vif0_regs));
        memset(&vif1_regs, 0, sizeof(vif1_regs));

        // Initialize DMA registers
        memset(dma_regs, 0, sizeof(dma_regs));

        return true;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Error initializing PS2 memory: " << e.what() << std::endl;
        cleanup();
        return false;
    }
}

void PS2Memory::resetEeTimers() noexcept
{
    m_eeTimers = {};
}

uint32_t PS2Memory::advanceEeTimers(uint64_t eeCycles) noexcept
{
    if (eeCycles == 0u)
    {
        return 0u;
    }

    constexpr uint32_t kGifStat = 0x10003020u;
    constexpr uint32_t kGifFqcMask = 0x1F000000u;
    // Remember the GIF_STAT entry instead of looking it up in the hash table on every tick.
    // Pointers to unordered_map values stay valid as long as the entry is not erased.
    if (s_gifOwner != this)
    {
        s_gifOwner = this;
        s_gifStat = nullptr;
        s_gifRetry = 0;
    }
    if (!s_gifStat && s_gifRetry-- == 0u)
    {
        auto gifStatIt = m_ioRegisters.find(kGifStat);
        if (gifStatIt != m_ioRegisters.end())
            s_gifStat = &gifStatIt->second;
        s_gifRetry = 255u; // without an entry only look again occasionally
    }
    if (s_gifStat)
        *s_gifStat &= ~kGifFqcMask;

    {   // Testknopf: EE-Zeitgeber schneller/langsamer laufen lassen (Prozent)
        static const uint64_t skala = [] { const char *e = std::getenv("PS2X_TIMER_PROZENT"); return e && *e ? std::strtoull(e, nullptr, 10) : 100ull; }();
        if (skala != 100ull) eeCycles = eeCycles * skala / 100ull;
    }
    uint32_t interruptMask = 0u;
    for (size_t index = 0; index < m_eeTimers.size(); ++index)
    {
        EeTimer &timer = m_eeTimers[index];
        if ((timer.mode & kEeTimerModeCue) == 0u)
        {
            continue;
        }

        const uint64_t clockHz = eeTimerClockHz(timer.mode & kEeTimerModeClksMask);
        uint64_t ticks = 0u;
        if (g_hbVsync && (timer.mode & kEeTimerModeClksMask) == 3u)
        {
            // H-Blank-Zeitgeber am VSync verankern (siehe hbZiel)
            HbAnker &h = g_hb[index];
            const uint64_t vs = gs().vsyncTick.load(std::memory_order_relaxed);
            if (vs != h.vs) { h.vs = vs; h.cyc = 0u; } else h.cyc += eeCycles;
            const uint64_t ziel = hbZiel(h, clockHz);
            if (h.init && ziel > h.letzter) ticks = ziel - h.letzter;
            if (!h.init || ziel > h.letzter) h.letzter = ziel;
            h.init = true;
            timer.clockRemainder = 0u;
        }
        else
        {
            const uint64_t wholeSeconds = eeCycles / kEeClockHz;
            const uint64_t remainingCycles = eeCycles % kEeClockHz;
            const uint64_t scaled = remainingCycles * clockHz + timer.clockRemainder;
            ticks = wholeSeconds * clockHz + scaled / kEeClockHz;
            timer.clockRemainder = scaled % kEeClockHz;
        }
        if (ticks == 0u)
        {
            continue;
        }

        const uint32_t oldCount = timer.count & 0xFFFFu;
        const uint32_t compare = timer.compare & 0xFFFFu;
        const uint64_t compareDistance = ticksUntilMatch(oldCount, compare);
        const uint64_t overflowDistance = 0x10000ull - oldCount;
        const bool zeroReturn = (timer.mode & kEeTimerModeZret) != 0u;
        const bool compareReached = ticks >= compareDistance;
        bool overflowReached = false;

        if (zeroReturn)
        {
            overflowReached = ticks >= overflowDistance && overflowDistance <= compareDistance;
            if (compareReached)
            {
                const uint64_t remaining = ticks - compareDistance;
                timer.count = compare == 0u
                                  ? static_cast<uint32_t>(remaining & 0xFFFFu)
                                  : static_cast<uint32_t>(remaining % compare);
            }
            else
            {
                timer.count = static_cast<uint32_t>((oldCount + ticks) & 0xFFFFu);
            }
        }
        else
        {
            overflowReached = ticks >= overflowDistance;
            timer.count = static_cast<uint32_t>((oldCount + ticks) & 0xFFFFu);
        }

        if (compareReached && (timer.mode & kEeTimerModeCmpe) != 0u && (timer.mode & kEeTimerModeEquf) == 0u)
        {
            timer.mode |= kEeTimerModeEquf;
            interruptMask |= 1u << index;
        }
        if (overflowReached && (timer.mode & kEeTimerModeOvfe) != 0u && (timer.mode & kEeTimerModeOvff) == 0u)
        {
            timer.mode |= kEeTimerModeOvff;
            interruptMask |= 1u << index;
        }
    }
    return interruptMask;
}

uint64_t PS2Memory::cyclesUntilNextEeTimerInterrupt() const noexcept
{
    uint64_t nearest = std::numeric_limits<uint64_t>::max();
    for (const EeTimer &timer : m_eeTimers)
    {
        if ((timer.mode & kEeTimerModeCue) == 0u)
        {
            continue;
        }

        const uint32_t count = timer.count & 0xFFFFu;
        const uint32_t compare = timer.compare & 0xFFFFu;
        const uint64_t compareDistance = ticksUntilMatch(count, compare);
        const uint64_t overflowDistance = 0x10000ull - count;
        uint64_t eventTicks = std::numeric_limits<uint64_t>::max();

        if ((timer.mode & kEeTimerModeCmpe) != 0u &&
            (timer.mode & kEeTimerModeEquf) == 0u)
        {
            eventTicks = compareDistance;
        }
        const bool overflowCanOccur = (timer.mode & kEeTimerModeZret) == 0u ||
                                      overflowDistance <= compareDistance;
        if (overflowCanOccur &&
            (timer.mode & kEeTimerModeOvfe) != 0u &&
            (timer.mode & kEeTimerModeOvff) == 0u)
        {
            eventTicks = std::min(eventTicks, overflowDistance);
        }
        if (eventTicks == std::numeric_limits<uint64_t>::max())
        {
            continue;
        }

        const uint64_t clockHz = eeTimerClockHz(timer.mode & kEeTimerModeClksMask);
        const uint64_t numerator = eventTicks * kEeClockHz - timer.clockRemainder;
        const uint64_t cycles = (numerator + clockHz - 1u) / clockHz;
        nearest = std::min(nearest, std::max<uint64_t>(1u, cycles));
    }
    return nearest;
}


// ps2x (TS2): DMA addresses (MADR/TADR/tag ADDR) carry the SPR flag in bit 31: set = scratchpad, offset addr & 0x3FF0
// (PCSX2 dmaGetAddr). For CPU accesses 0x8000xxxx is KSEG0 RAM instead, so only convert here in the DMA chain.
// Previously bit 31 was masked off: scratchpad references (TS2 display lists) read garbage from low RAM.
static inline uint32_t ps2xDmaAddr(uint32_t raw)
{
    if ((raw & 0x80000000u) != 0u && !ps2IsScratchpadAddress(raw))
        return PS2_SCRATCHPAD_BASE + (raw & 0x3FF0u);
    return raw;
}
bool PS2Memory::isScratchpad(uint32_t address) const
{
    return ps2IsScratchpadAddress(address);
}

uint8_t *PS2Memory::mapVuMemory(uint32_t physAddr, uint32_t size, uint32_t &offset, uint32_t &limit)
{
    return const_cast<uint8_t *>(static_cast<const PS2Memory *>(this)->mapVuMemory(physAddr, size, offset, limit));
}

const uint8_t *PS2Memory::mapVuMemory(uint32_t physAddr, uint32_t size, uint32_t &offset, uint32_t &limit) const
{
    auto mapRange = [&](uint32_t base, uint32_t rangeSize, const uint8_t *ptr) -> const uint8_t *
    {
        if (!ptr || physAddr < base)
        {
            return nullptr;
        }
        const uint32_t local = physAddr - base;
        if (local >= rangeSize || size > (rangeSize - local))
        {
            return nullptr;
        }
        offset = local;
        limit = rangeSize;
        return ptr;
    };

    if (const uint8_t *ptr = mapRange(PS2_VU0_CODE_BASE, PS2_VU0_CODE_SIZE, m_vu0Code))
    {
        return ptr;
    }
    if (const uint8_t *ptr = mapRange(PS2_VU0_DATA_BASE, PS2_VU0_DATA_SIZE, m_vu0Data))
    {
        return ptr;
    }
    if (const uint8_t *ptr = mapRange(PS2_VU1_CODE_BASE, PS2_VU1_CODE_SIZE, m_vu1Code))
    {
        return ptr;
    }
    return mapRange(PS2_VU1_DATA_BASE, PS2_VU1_DATA_SIZE, m_vu1Data);
}

uint32_t PS2Memory::translateAddress(uint32_t virtualAddress)
{
    if (isScratchpad(virtualAddress))
    {
        return ps2ScratchpadOffset(virtualAddress);
    }

    // EE uncached aliases of main RAM (per PS2 memory map):
    //   0x20000000-0x3FFFFFFF -> 32MB mirror of RDRAM
    // This includes the accelerated window rooted at 0x30100000.
    if (Ps2IsUncachedRamMirrorAddress(virtualAddress))
    {
        return virtualAddress & PS2_RAM_MASK;
    }

    // KSEG0/KSEG1 direct-mapped window.
    if (Ps2IsKseg01Address(virtualAddress))
    {
        return Ps2DirectMappedPhysicalAddress(virtualAddress);
    }

    // In this runtime, low segments are treated as physical-style addresses already.
    if (virtualAddress < 0x80000000)
    {
        return virtualAddress;
    }

    // KSEG2/KSEG3 are TLB mapped.
    if (Ps2IsKseg23Address(virtualAddress))
    {
        for (const auto &entry : m_tlbEntries)
        {
            if (entry.valid)
            {
                // PageMask uses bits [24:13]. Build an address-level mask (plus 4KB base page bits).
                const uint32_t mask = entry.mask & 0x01FFE000u;
                const uint32_t compareMask = ~(mask | 0xFFFu);
                if ((virtualAddress & compareMask) == (entry.vpn & compareMask))
                {
                    // TLB hit
                    const uint32_t pageOffsetMask = mask | 0xFFFu;
                    const uint32_t physBase = entry.pfn << 12;
                    return physBase | (virtualAddress & pageOffsetMask);
                }
            }
        }
        throw std::runtime_error("TLB miss for address: 0x" + std::to_string(virtualAddress));
    }

    return virtualAddress;
}

bool PS2Memory::tlbRead(uint32_t index, uint32_t &vpn, uint32_t &pfn, uint32_t &mask, bool &valid) const
{
    if (index >= m_tlbEntries.size())
    {
        return false;
    }

    const TLBEntry &entry = m_tlbEntries[index];
    vpn = entry.vpn;
    pfn = entry.pfn;
    mask = entry.mask;
    valid = entry.valid;
    return true;
}

bool PS2Memory::tlbWrite(uint32_t index, uint32_t vpn, uint32_t pfn, uint32_t mask, bool valid)
{
    if (index >= m_tlbEntries.size())
    {
        return false;
    }

    TLBEntry &entry = m_tlbEntries[index];
    entry.vpn = vpn & 0xFFFFF000u;
    entry.pfn = pfn & 0x000FFFFFu;
    entry.mask = mask & 0x01FFE000u;
    entry.valid = valid;
    return true;
}

int32_t PS2Memory::tlbProbe(uint32_t vpn) const
{
    const uint32_t normalizedVpn = vpn & 0xFFFFF000u;
    for (uint32_t i = 0; i < static_cast<uint32_t>(m_tlbEntries.size()); ++i)
    {
        const TLBEntry &entry = m_tlbEntries[i];
        if (!entry.valid)
        {
            continue;
        }

        const uint32_t mask = entry.mask & 0x01FFE000u;
        const uint32_t compareMask = ~(mask | 0xFFFu);
        if ((normalizedVpn & compareMask) == (entry.vpn & compareMask))
        {
            return static_cast<int32_t>(i);
        }
    }

    return -1;
}


std::atomic<bool> g_ps2xDownloadSelten{false};   // GS download copy currently unread (game layer decides)
// ---- MTVU (PS2X_MTVU=1): VU1 programs run on their own thread ---------------------------------
// While a VU1 program is running, the EE thread must wait before anything that depends on it or could disturb it:
// GIF-Pakete (Reihenfolge PATH1 vor PATH2/3), VIF1/GIF-Register, VU1-Speicher, GS-Register. Ein einziger
// atomic read access while nothing is running.

// Buffer pool for the DMA data handed to the VU1 worker: the worker returns the buffers instead of
// freeing them (freeing foreign malloc areas collided with the EE: __lll_lock_wait_private in the profile).
namespace ps2x_bufpool
{
    static std::mutex g_m;
    static std::vector<std::vector<uint8_t>> g_pool;
    static std::vector<uint8_t> get()
    {
        std::lock_guard<std::mutex> lk(g_m);
        if (g_pool.empty())
            return {};
        std::vector<uint8_t> v = std::move(g_pool.back());
        g_pool.pop_back();
        v.clear();
        return v;
    }
    static void put(std::vector<uint8_t> &&v)
    {
        if (v.capacity() < 4096u)
            return;
        std::lock_guard<std::mutex> lk(g_m);
        if (g_pool.size() < 32u)
            g_pool.push_back(std::move(v));
    }
}
// Fast append (memcpy) instead of vector::insert: the insert variant copied byte by byte here
// (profile: 8.5 % of the EE thread), plus many reallocations while growing.
static inline void ps2xAppendBytes(std::vector<uint8_t> &v, const uint8_t *p, size_t n)
{
    const size_t o = v.size();
    if (o + n > v.capacity())
        v.reserve(std::max<size_t>(o + n, v.capacity() * 2u));
    v.resize(o + n);
    std::memcpy(v.data() + o, p, n);
}
std::atomic<bool> g_ps2xVu1Pending{false};
std::atomic<uint32_t> g_ps2xDlZeilen{0};   // 10 Dec: row band of the next depth download (game layer, lamp test)
thread_local bool g_ps2xOnVu1Worker = false;
void (*g_ps2xVu1Sync)() = nullptr;
bool ps2xDeterministisch();
void ps2xDetPublishCsr(std::atomic<uint64_t> &csr);
std::atomic<uint64_t> *g_ps2xFenceCsr = nullptr;   // GS CSR, set by the EE scheduler (netplay)
void ps2xVu1FenceAddr(uint32_t address)
{
    // Netplay (PS2X_DETERMINISTIC=1): a read of the GS registers is a fixed point of the EE's work: the worker finishes,
    // then the CSR bits it raised become visible (see gs_frontend.cpp ps2xCsrStage)
    if (((address & 0x1FFFFFFFu) >= 0x12000000u && (address & 0x1FFFFFFFu) < 0x12002000u) && ps2xDeterministisch() && !g_ps2xOnVu1Worker)
    {
        if (g_ps2xVu1Sync && g_ps2xVu1Pending.load(std::memory_order_acquire)) g_ps2xVu1Sync();
        if (g_ps2xFenceCsr) ps2xDetPublishCsr(*g_ps2xFenceCsr);
        return;
    }
    // Address range first, the thread_local last: on Android the game library is dlopen'ed, every thread_local access
    // goes through the TLS descriptor resolver (profile: 2-3 % of the EE thread), and this runs on every guest read.
    if (!g_ps2xVu1Pending.load(std::memory_order_acquire) || !g_ps2xVu1Sync)
        return;
    const uint32_t phys = address & 0x1FFFFFFFu;
    if (((phys >= 0x10003000u && phys < 0x10006000u) || (phys >= 0x11000000u && phys < 0x11010000u) ||
         (phys >= 0x12000000u && phys < 0x12002000u)) && !g_ps2xOnVu1Worker)
    {
        static std::atomic<uint64_t> s_n{0};
        static std::atomic<uint32_t> s_hist[16];
        s_hist[(phys >> 12) & 15u].fetch_add(1, std::memory_order_relaxed);
        static std::atomic<uint32_t> s_addr[8];
        static const bool s_dbg = std::getenv("PS2X_MTVU_FENCELOG") != nullptr;
        if (s_dbg && g_ps2xVu1Pending.load(std::memory_order_relaxed))
        {
            const uint64_t k = s_n.load(std::memory_order_relaxed);
            if (k < 8) s_addr[k] = phys;
            if (k < 64) std::fprintf(stderr, "[MTVU-Zaun] %08x\n", phys);
        }
        if ((s_n.fetch_add(1, std::memory_order_relaxed) & (s_dbg ? 0x3Fu : 0x3FFFu)) == (s_dbg ? 0x3Fu : 0x3FFFu))
        {
            std::fprintf(stderr, "[MTVU] address wait points per 4 KB page:");
            for (int i = 0; i < 16; ++i) if (s_hist[i].load()) std::fprintf(stderr, " %x:%u", i, s_hist[i].load());
            std::fprintf(stderr, " (Adresse zuletzt %08x)\n", phys);
        }
        g_ps2xVu1Sync();
    }
}
bool ps2xMtvuEnabled();                      // ps2_runtime.cpp
void ps2xMtvuSubmit(std::function<void()> fn); // ps2_runtime.cpp
void ps2xVu1Fence()
{
    if (g_ps2xVu1Pending.load(std::memory_order_acquire) && !g_ps2xOnVu1Worker && g_ps2xVu1Sync)
    {
        static const bool s_dbg = std::getenv("PS2X_MTVU_FENCELOG") != nullptr;
        static std::atomic<uint32_t> s_k{0};
        if (s_dbg && s_k.fetch_add(1) < 64)
            std::fprintf(stderr, "[MTVU-Zaun] Aufrufer rel %lld\n", (long long)((const char *)__builtin_return_address(0) - (const char *)(void *)&ps2xVu1Fence));
        g_ps2xVu1Sync();
    }
}

uint8_t PS2Memory::read8(uint32_t address)
{
    ps2xVu1FenceAddr(address);
    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        return m_scratchpad[physAddr];
    }
    if (physAddr < PS2_RAM_SIZE)
    {
        return m_rdram[physAddr];
    }
    uint32_t vuOffset = 0;
    uint32_t vuLimit = 0;
    if (const uint8_t *vuMem = mapVuMemory(physAddr, sizeof(uint8_t), vuOffset, vuLimit))
    {
        (void)vuLimit;
        return vuMem[vuOffset];
    }
    else if (isIoRegister(physAddr))
    {
        uint32_t regAddr = physAddr & ~0x3;
        uint32_t value = readIORegister(regAddr);
        uint32_t shift = (physAddr & 3) * 8;
        return static_cast<uint8_t>((value >> shift) & 0xFF);
    }

    return 0;
}

uint16_t PS2Memory::read16(uint32_t address)
{
    ps2xVu1FenceAddr(address);
    if (address & 1)
    {
        throw std::runtime_error("Unaligned 16-bit read at address: 0x" + std::to_string(address));
    }

    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        return loadScalar<uint16_t>(m_scratchpad, physAddr, PS2_SCRATCHPAD_SIZE, "read16 scratchpad", address);
    }
    if (physAddr < PS2_RAM_SIZE)
    {
        return loadScalar<uint16_t>(m_rdram, physAddr, PS2_RAM_SIZE, "read16 rdram", address);
    }
    uint32_t vuOffset = 0;
    uint32_t vuLimit = 0;
    if (const uint8_t *vuMem = mapVuMemory(physAddr, sizeof(uint16_t), vuOffset, vuLimit))
    {
        return loadScalar<uint16_t>(vuMem, vuOffset, vuLimit, "read16 vu", address);
    }
    else if (isIoRegister(physAddr))
    {
        uint32_t regAddr = physAddr & ~0x3;
        uint32_t value = readIORegister(regAddr);
        uint32_t shift = (physAddr & 2) * 8;
        return static_cast<uint16_t>((value >> shift) & 0xFFFF);
    }

    return 0;
}

uint32_t PS2Memory::read32(uint32_t address)
{
    // MTVU pipeline: do not block VIF1_STAT/GIF_STAT queries ("is the graphics done?"). The values
    // do not come from the worker, and the DMA data is already copied at handover; everything that
    // wirklich VU1-Ergebnisse liest (VU-Speicher, GS-CSR, Register-Schreibungen), wartet weiter.
    static const bool s_pipe = [] { const char *e = std::getenv("PS2X_MTVU_PIPE"); return e && *e == '1'; }();
    const uint32_t physStat = address & 0x1FFFFFFFu;
    if (!(s_pipe && (physStat == 0x10003C00u || physStat == 0x10003020u)))
        ps2xVu1FenceAddr(address);
    if (address & 3)
    {
        throw std::runtime_error("Unaligned 32-bit read at address: 0x" + std::to_string(address));
    }

    if (isGsPrivReg(address))
    {
        uint32_t off = address & 7;
        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;
        if (regOff == kGsCsrRegOffset)
        {
            uint64_t val = gs_regs.csr.load();
            return (uint32_t)(val >> (off * 8));
        }
        uint64_t *reg = gsRegPtr(gs_regs, address);
        if (!reg)
            return 0;
        uint64_t val = *reg;
        return (uint32_t)(val >> (off * 8));
    }

    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        return loadScalar<uint32_t>(m_scratchpad, physAddr, PS2_SCRATCHPAD_SIZE, "read32 scratchpad", address);
    }
    if (physAddr < PS2_RAM_SIZE)
    {
        return loadScalar<uint32_t>(m_rdram, physAddr, PS2_RAM_SIZE, "read32 rdram", address);
    }
    uint32_t vuOffset = 0;
    uint32_t vuLimit = 0;
    if (const uint8_t *vuMem = mapVuMemory(physAddr, sizeof(uint32_t), vuOffset, vuLimit))
    {
        return loadScalar<uint32_t>(vuMem, vuOffset, vuLimit, "read32 vu", address);
    }
    else if (isIoRegister(physAddr))
    {
        return readIORegister(physAddr);
    }

    return 0;
}

uint64_t PS2Memory::read64(uint32_t address)
{
    ps2xVu1FenceAddr(address);
    if (address & 7)
    {
        throw std::runtime_error("Unaligned 64-bit read at address: 0x" + std::to_string(address));
    }

    if (isGsPrivReg(address))
    {
        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;
        if (regOff == kGsCsrRegOffset)
        {
            return gs_regs.csr.load();
        }
        uint64_t *reg = gsRegPtr(gs_regs, address);
        return reg ? *reg : 0;
    }

    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        return loadScalar<uint64_t>(m_scratchpad, physAddr, PS2_SCRATCHPAD_SIZE, "read64 scratchpad", address);
    }
    if (physAddr < PS2_RAM_SIZE)
    {
        return loadScalar<uint64_t>(m_rdram, physAddr, PS2_RAM_SIZE, "read64 rdram", address);
    }
    uint32_t vuOffset = 0;
    uint32_t vuLimit = 0;
    if (const uint8_t *vuMem = mapVuMemory(physAddr, sizeof(uint64_t), vuOffset, vuLimit))
    {
        return loadScalar<uint64_t>(vuMem, vuOffset, vuLimit, "read64 vu", address);
    }

    // 64-bit IO read: compose from the two adjacent 32-bit IO register slots
    // to avoid any side-effects from read32 handlers.
    if (isIoRegister(address))
    {
        uint32_t lo = m_ioRegisters.count(address) ? m_ioRegisters[address] : 0u;
        uint32_t hi = m_ioRegisters.count(address + 4) ? m_ioRegisters[address + 4] : 0u;
        return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    }
    return (uint64_t)read32(address) | ((uint64_t)read32(address + 4) << 32);
}

__m128i PS2Memory::read128(uint32_t address)
{
    ps2xVu1FenceAddr(address);
    if (address & 15)
    {
        throw std::runtime_error("Unaligned 128-bit read at address: 0x" + std::to_string(address));
    }

    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        inRange(physAddr, sizeof(__m128i), PS2_SCRATCHPAD_SIZE, "read128 scratchpad", address);
        return _mm_loadu_si128(reinterpret_cast<__m128i *>(&m_scratchpad[physAddr]));
    }
    if (physAddr < PS2_RAM_SIZE)
    {
        inRange(physAddr, sizeof(__m128i), PS2_RAM_SIZE, "read128 rdram", address);
        return _mm_loadu_si128(reinterpret_cast<__m128i *>(&m_rdram[physAddr]));
    }
    uint32_t vuOffset = 0;
    uint32_t vuLimit = 0;
    if (const uint8_t *vuMem = mapVuMemory(physAddr, sizeof(__m128i), vuOffset, vuLimit))
    {
        inRange(vuOffset, sizeof(__m128i), vuLimit, "read128 vu", address);
        return _mm_loadu_si128(reinterpret_cast<const __m128i *>(vuMem + vuOffset));
    }

    // 128-bit reads are primarily for quad-word loads in the EE, which are only valid for RAM areas
    // Return zeroes for unsupported areas
    return _mm_setzero_si128();
}

void PS2Memory::write8(uint32_t address, uint8_t value)
{
    ps2xVu1FenceAddr(address);
    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        m_scratchpad[physAddr] = value;
    }
    else if (physAddr < PS2_RAM_SIZE)
    {
        m_rdram[physAddr] = value;
    }
    else
    {
        uint32_t vuOffset = 0;
        uint32_t vuLimit = 0;
        if (uint8_t *vuMem = mapVuMemory(physAddr, sizeof(uint8_t), vuOffset, vuLimit))
        {
            (void)vuLimit;
            vuMem[vuOffset] = value;
            if (vuMem == m_vu0Code)
                markVU0CodeModified();
            else if (vuMem == m_vu1Code)
                markVU1CodeModified();
            return;
        }
    }
    if (isIoRegister(physAddr))
    {
        // IO registers - handle byte writes by modifying the appropriate byte in the word
        uint32_t regAddr = physAddr & ~0x3;
        uint32_t shift = (physAddr & 3) * 8;
        uint32_t mask = ~(0xFF << shift);
        uint32_t newValue = (m_ioRegisters[regAddr] & mask) | ((uint32_t)value << shift);
        writeIORegister(regAddr, newValue);
    }
}

void PS2Memory::write16(uint32_t address, uint16_t value)
{
    ps2xVu1FenceAddr(address);
    if (address & 1)
    {
        throw std::runtime_error("Unaligned 16-bit write at address: 0x" + std::to_string(address));
    }

    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        storeScalar<uint16_t>(m_scratchpad, physAddr, PS2_SCRATCHPAD_SIZE, value, "write16 scratchpad", address);
    }
    else if (physAddr < PS2_RAM_SIZE)
    {
        storeScalar<uint16_t>(m_rdram, physAddr, PS2_RAM_SIZE, value, "write16 rdram", address);
    }
    else
    {
        uint32_t vuOffset = 0;
        uint32_t vuLimit = 0;
        if (uint8_t *vuMem = mapVuMemory(physAddr, sizeof(uint16_t), vuOffset, vuLimit))
        {
            storeScalar<uint16_t>(vuMem, vuOffset, vuLimit, value, "write16 vu", address);
            if (vuMem == m_vu0Code)
                markVU0CodeModified();
            else if (vuMem == m_vu1Code)
                markVU1CodeModified();
            return;
        }
    }
    if (isIoRegister(physAddr))
    {
        uint32_t regAddr = physAddr & ~0x3;
        uint32_t shift = (physAddr & 2) * 8;
        uint32_t mask = ~(0xFFFF << shift);
        uint32_t newValue = (m_ioRegisters[regAddr] & mask) | ((uint32_t)value << shift);
        writeIORegister(regAddr, newValue);
    }
}

void PS2Memory::write32(uint32_t address, uint32_t value)
{
    ps2xVu1FenceAddr(address);
    if (address & 3)
    {
        throw std::runtime_error("Unaligned 32-bit write at address: 0x" + std::to_string(address));
    }

    if (isGsPrivReg(address))
    {
        uint32_t off = address & 7;
        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;
        if (regOff == kGsCsrRegOffset)
        {
            // CSR: bits 0..1 of the low dword are write-one-to-clear status bits.
            // Done as a single atomic RMW -- see writeCsrHalf's comment.
            writeCsrHalf(gs_regs.csr, off, value);
        }
        else if (uint64_t *reg = gsRegPtr(gs_regs, address))
        {
            uint64_t mask = 0xFFFFFFFFULL << (off * 8);
            uint64_t newVal = (*reg & ~mask) | ((uint64_t)value << (off * 8));
            *reg = newVal;
        }
        return;
    }

    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        storeScalar<uint32_t>(m_scratchpad, physAddr, PS2_SCRATCHPAD_SIZE, value, "write32 scratchpad", address);
    }
    else if (physAddr < PS2_RAM_SIZE)
    {
        // Check if this might be code modification
        markModified(address, 4);

        storeScalar<uint32_t>(m_rdram, physAddr, PS2_RAM_SIZE, value, "write32 rdram", address);
    }
    else
    {
        uint32_t vuOffset = 0;
        uint32_t vuLimit = 0;
        if (uint8_t *vuMem = mapVuMemory(physAddr, sizeof(uint32_t), vuOffset, vuLimit))
        {
            storeScalar<uint32_t>(vuMem, vuOffset, vuLimit, value, "write32 vu", address);
            if (vuMem == m_vu0Code)
                markVU0CodeModified();
            else if (vuMem == m_vu1Code)
                markVU1CodeModified();
            return;
        }
    }
    if (isIoRegister(physAddr))
    {
        writeIORegister(physAddr, value);
    }
}

void PS2Memory::write64(uint32_t address, uint64_t value)
{
    ps2xVu1FenceAddr(address);
    if (address & 7)
    {
        throw std::runtime_error("Unaligned 64-bit write at address: 0x" + std::to_string(address));
    }

    if (isGsPrivReg(address))
    {
        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;
        if (regOff == kGsCsrRegOffset)
        {
            // CSR: bits 0..1 are write-one-to-clear status bits. Done as a single
            // atomic RMW -- see writeCsrFull's comment.
            writeCsrFull(gs_regs.csr, value);
        }
        else if (uint64_t *reg = gsRegPtr(gs_regs, address))
        {
            *reg = value;
        }
        return;
    }

    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (scratch)
    {
        storeScalar<uint64_t>(m_scratchpad, physAddr, PS2_SCRATCHPAD_SIZE, value, "write64 scratchpad", address);
    }
    else if (physAddr < PS2_RAM_SIZE)
    {
        markModified(address, 8);
        storeScalar<uint64_t>(m_rdram, physAddr, PS2_RAM_SIZE, value, "write64 rdram", address);
    }
    else
    {
        uint32_t vuOffset = 0;
        uint32_t vuLimit = 0;
        if (uint8_t *vuMem = mapVuMemory(physAddr, sizeof(uint64_t), vuOffset, vuLimit))
        {
            storeScalar<uint64_t>(vuMem, vuOffset, vuLimit, value, "write64 vu", address);
            if (vuMem == m_vu0Code)
                markVU0CodeModified();
            else if (vuMem == m_vu1Code)
                markVU1CodeModified();
            return;
        }
    }
    if (isIoRegister(physAddr))
    {
        write32(address, (uint32_t)value);
        write32(address + 4, (uint32_t)(value >> 32));
    }
}

void PS2Memory::write128(uint32_t address, __m128i value)
{
    ps2xVu1FenceAddr(address);
    if (address & 15)
    {
        throw std::runtime_error("Unaligned 128-bit write at address: 0x" + std::to_string(address));
    }

    const bool scratch = isScratchpad(address);
    uint32_t physAddr = translateAddress(address);

    if (!scratch && physAddr == 0x10004000u) // VIF0_FIFO
    {
        alignas(16) uint8_t fifoData[16];
        _mm_storeu_si128(reinterpret_cast<__m128i *>(fifoData), value);
        processVIF0Data(fifoData, sizeof(fifoData));
        return;
    }
    if (!scratch && physAddr == 0x10005000u) // VIF1_FIFO
    {
        alignas(16) uint8_t fifoData[16];
        _mm_storeu_si128(reinterpret_cast<__m128i *>(fifoData), value);
        processVIF1Data(fifoData, sizeof(fifoData));
        return;
    }

    if (scratch)
    {
        inRange(physAddr, sizeof(__m128i), PS2_SCRATCHPAD_SIZE, "write128 scratchpad", address);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(&m_scratchpad[physAddr]), value);
    }
    else if (physAddr < PS2_RAM_SIZE)
    {
        markModified(address, 16);
        inRange(physAddr, sizeof(__m128i), PS2_RAM_SIZE, "write128 rdram", address);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(&m_rdram[physAddr]), value);
    }
    else
    {
        uint32_t vuOffset = 0;
        uint32_t vuLimit = 0;
        if (uint8_t *vuMem = mapVuMemory(physAddr, sizeof(__m128i), vuOffset, vuLimit))
        {
            inRange(vuOffset, sizeof(__m128i), vuLimit, "write128 vu", address);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(vuMem + vuOffset), value);
            if (vuMem == m_vu0Code)
                markVU0CodeModified();
            else if (vuMem == m_vu1Code)
                markVU1CodeModified();
            return;
        }
    }
    if (isIoRegister(physAddr))
    {
        // Non-RAM 128-bit stores are modeled as two 64-bit stores.
        uint64_t lo = _mm_extract_epi64(value, 0);
        uint64_t hi = _mm_extract_epi64(value, 1);

        write64(address, lo);
        write64(address + 8, hi);
    }
}

namespace
{
    // Lazy VIF1 chain DMA: the PS2 DMAC walks a chain while the EE keeps appending to it
    // (SotC kicks VIF1 and only then writes the rest of the packet). Walking the whole chain at
    // the moment of the CHCR write sees half-built tags, so the walk is deferred until the game
    // looks at the channel again, kicks another DMA, or the frame ends.
    bool g_lazyVif1Enabled = std::getenv("PS2X_LAZY_VIF1_CHAIN") != nullptr;
    bool g_lazyVif1Pending = false;
    bool g_lazyVif1Replay = false;
    uint32_t g_lazyVif1Chcr = 0u;
}

void ps2xFlushLazyVif1Chain(PS2Memory &memory)
{
    if (!g_lazyVif1Pending || g_lazyVif1Replay)
        return;
    g_lazyVif1Pending = false;
    g_lazyVif1Replay = true;
    memory.writeIORegister(0x10009000u, g_lazyVif1Chcr);
    g_lazyVif1Replay = false;
}

bool PS2Memory::writeIORegister(uint32_t address, uint32_t value)
{
    if (g_lazyVif1Enabled && !g_lazyVif1Replay && address >= 0x10009000u && address < 0x10009100u)
    {
        const bool vif1ChainKick = address == 0x10009000u && (value & 0x100u) != 0u && ((value >> 2) & 3u) == 1u;
        if (g_lazyVif1Pending)
            ps2xFlushLazyVif1Chain(*this);
        if (vif1ChainKick)
        {
            g_lazyVif1Pending = true;
            g_lazyVif1Chcr = value;
            m_ioRegisters[0x10009000u] = value; // STR stays set until the deferred walk
            return true;
        }
    }
    size_t timerIndex = 0u;
    uint32_t timerOffset = 0u;
    if (decodeEeTimerRegister(address, timerIndex, timerOffset))
    {
        EeTimer &timer = m_eeTimers[timerIndex];
        switch (timerOffset)
        {
        case kEeTimerCountOffset:
            timer.count = value & 0xFFFFu;
            timer.clockRemainder = 0u;
            break;
        case kEeTimerModeOffset:
        {
            const uint32_t previousMode = timer.mode;
            if (static const bool lg = std::getenv("PS2X_TIMERLOG") != nullptr; lg)
                std::fprintf(stderr, "[TIMER] T%zu MODE=%08X (old %08X count %u)\n", timerIndex, value, previousMode, timer.count);
            const uint32_t status = (previousMode & kEeTimerModeStatusMask) & ~(value & kEeTimerModeStatusMask);
            timer.mode = (value & kEeTimerModeConfigMask) | status;
            if (((previousMode ^ timer.mode) & (kEeTimerModeClksMask | kEeTimerModeCue)) != 0u)
            {
                timer.clockRemainder = 0u;
            }
            break;
        }
        case kEeTimerCompareOffset:
            timer.compare = value & 0xFFFFu;
            break;
        case kEeTimerHoldOffset:
            timer.hold = value & 0xFFFFu;
            break;
        default:
            return false;
        }
        return true;
    }

    if (isGsPrivReg(address))
    {
        // NB: unreachable from write8/16/32/64 today since those all funnel IO
        // register writes through addresses in PS2_IO_BASE's range, which is
        // disjoint from PS2_GS_PRIV_REG_BASE; kept correct for direct callers.
        m_ioRegisters[address] = value;
        const uint32_t off = address & 7u;
        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;
        if (regOff == kGsCsrRegOffset)
        {
            writeCsrHalf(gs_regs.csr, off, value);
        }
        else if (uint64_t *reg = gsRegPtr(gs_regs, address))
        {
            const uint64_t mask = 0xFFFFFFFFull << (off * 8u);
            *reg = (*reg & ~mask) | (static_cast<uint64_t>(value) << (off * 8u));
        }
        m_gsWriteCount.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    if (address >= 0x10002000 && address <= 0x10002030)
    {
        if (address == 0x10002010)
        {
            m_ioRegisters[address] = value & ~(1u << 31);
            if (value & (1u << 30))
            {
                m_ioRegisters[0x10002000] = 0;
                m_ioRegisters[0x10002020] = 0;
                m_ioRegisters[0x10002030] = 0;
            }
        }
        else
        {
            m_ioRegisters[address] = value;
        }
        return true;
    }

    if (address == 0x1000E010u)
    {
        const uint32_t current = m_ioRegisters.count(address) ? m_ioRegisters[address] : 0u;
        uint32_t status = current & 0x3FFu;
        uint32_t mask = (current >> 16) & 0x3FFu;

        // D_STAT low bits are W1C status, high bits [16..25] toggle masks on write-one.
        status &= ~(value & 0x3FFu);
        { extern std::atomic<uint32_t> g_ps2xDmacPending; g_ps2xDmacPending.fetch_and(~(value & 0x3FFu)); }
        mask ^= ((value >> 16) & 0x3FFu);

        uint32_t next = (current & ~((0x3FFu) | (0x3FFu << 16) | (1u << 31)));
        next |= status | (mask << 16);
        if ((status & mask) != 0u)
            next |= (1u << 31);
        m_ioRegisters[address] = next;
        return true;
    }

    m_ioRegisters[address] = value;

    if (address >= 0x10003C00u && address < 0x10003E00u)
    {
        m_vifWriteCount.fetch_add(1, std::memory_order_relaxed);

        switch (address)
        {
        case 0x10003C10u:     // VIF1_FBRST
            if (value & 0x1u) // RST
            {
                const bool wasPath3Masked = m_path3Masked;
                std::memset(&vif1_regs, 0, sizeof(vif1_regs));
                m_vif1PendingPath2ImageQwc = 0u;
                m_vif1PendingPath2DirectHl = false;
                m_path3Masked = false;
                if (wasPath3Masked)
                    flushMaskedPath3Packets();
            }
            if (value & 0x8u) // STC
            {
                vif1_regs.stat &= ~((1u << 8) | (1u << 9) | (1u << 10) | (1u << 11) | (1u << 12) | (1u << 13));
            }
            break;
        case 0x10003C30u:
            vif1_regs.mark = value & 0xFFFFu;
            vif1_regs.stat &= ~(1u << 6); // clear MRK flag on CPU write
            break;
        case 0x10003C40u:
            vif1_regs.cycle = value & 0xFFFFu;
            break;
        case 0x10003C50u:
            vif1_regs.mode = value & 0x3u;
            break;
        case 0x10003C60u:
            vif1_regs.num = value & 0xFFu;
            break;
        case 0x10003C70u:
            vif1_regs.mask = value;
            break;
        case 0x10003C80u:
            vif1_regs.code = value;
            break;
        case 0x10003C90u:
            vif1_regs.itops = value & 0x3FFu;
            break;
        case 0x10003CA0u:
            vif1_regs.base = value & 0x3FFu;
            break;
        case 0x10003CB0u:
            vif1_regs.ofst = value & 0x3FFu;
            break;
        case 0x10003CC0u:
            vif1_regs.tops = value & 0x3FFu;
            break;
        case 0x10003CD0u:
            vif1_regs.itop = value & 0x3FFu;
            break;
        case 0x10003CE0u:
            vif1_regs.top = value & 0x3FFu;
            break;
        default:
            break;
        }

        return true;
    }

    if (address >= 0x10003800u && address < 0x10003A00u)
    {
        m_vifWriteCount.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    if (address >= 0x10008000 && address < 0x1000F000)
    {
        if ((address & 0xFF) == 0x00 && (value & 0x100))
        {
            const auto dctrlIt = m_ioRegisters.find(0x1000E000u);
            const bool dmacEnabled = (dctrlIt == m_ioRegisters.end()) || ((dctrlIt->second & 0x1u) != 0u);
            if (!dmacEnabled)
            {
                return true;
            }

            const uint32_t channelBase = address & 0xFFFFFF00;
            const uint32_t madr = ps2xDmaAddr(m_ioRegisters[channelBase + 0x10]);   // SPR-Bit 31
            const uint32_t qwc = m_ioRegisters[channelBase + 0x20];
            m_dmaStartCount.fetch_add(1, std::memory_order_relaxed);

            if (tryProcessScratchpadDma(channelBase, value))
            {
                return true;
            }

            {
                static const bool dmaLog = std::getenv("PS2X_DMALOG") != nullptr;
                static int n = 0;
                if (dmaLog && channelBase == 0x10009000u && n++ < 400)
                    std::fprintf(stderr, "[dmalog] VIF1 CHCR=0x%X madr=0x%08X qwc=%u tadr=0x%08X stat=0x%X\n", value, madr, qwc,
                                 m_ioRegisters[channelBase + 0x30], m_ioRegisters[0x10003C00u]);
            }
            // ps2x (TS2): VIF1 with DIR=0 = memory <- VIF1 FIFO, i.e. a GS download (TRXDIR=1, BUSDIR=1).
            // As PCSX2 (MTGS::InitAndReadFIFO): first hand all open VIF1/GIF packets to the GS, then read,
            // finish the channel with an interrupt. Previously this was treated as an upload and the interrupt never came.
            if (channelBase == 0x10009000u && (value & 0x1u) == 0u && qwc != 0u)
            {
                extern void ps2xMtvuWaitIdle();
                extern bool ps2xGsBridgeReadFifo(uint8_t *dst, uint32_t qwc);
                if (ps2xMtvuEnabled()) ps2xMtvuWaitIdle();
                const uint32_t bytes = qwc * 16u;
                const uint32_t dstAddr = madr & (PS2_RAM_MASK & ~0xFu);   // was 0x01FFFFF0 (32 MB only)
                // PS2X_DL_JEDES=n (experiment): TS2 reads the whole 512x448 frame back every frame; only do the real
                // read every n-th time and leave the previous picture in memory otherwise (saves a GPU->CPU sync).
                static const uint32_t dlJedes = [] { const char *e = std::getenv("PS2X_DL_JEDES"); const long v = e ? std::atol(e) : 1L; return static_cast<uint32_t>(v < 1 ? 1 : v); }();
                static uint32_t dlZaehler = 0;
                // g_ps2xDownloadSelten (set by the game layer, TS2: no lamp flare queued for 2 s, so nobody reads the copy):
                // only every 8th download really reads the GPU, the EE side (DMA, cycles, interrupt) stays exactly the same.
                extern std::atomic<bool> g_ps2xDownloadSelten;
                static uint32_t dlSelten = 0;
                const bool dlEcht = (dlJedes <= 1 || (dlZaehler++ % dlJedes) == 0) &&
                                    (!g_ps2xDownloadSelten.load(std::memory_order_relaxed) || (dlSelten++ & 7u) == 0u);
                extern bool ps2xOwnGsDownloads();
                extern uint32_t ps2xOwnGsReadDownload(uint8_t *dst, uint32_t bytes);
                if (dstAddr + bytes <= PS2_RAM_SIZE && ps2xOwnGsDownloads())
                {   // own GPU renderer: the bytes of the pending local->host transfer, from our GS (all GS work is queued
                    // in order, the GPU backend waits for it and reads its memory back)
                    uint8_t *dst = m_rdram + dstAddr;
                    static const bool vergleich = std::getenv("TS2_DL_VERGLEICH") != nullptr;
                    // asynchronous like the PCSX2 path: the bytes land when the channel reports done (next VBlank edge,
                    // EeScheduler waits for the ticket), the GPU read back runs meanwhile
                    extern void *ps2xOwnGsDownloadTicket(uint8_t *dst, uint32_t bytes);
                    extern std::atomic<void *> g_ps2xVif1DownloadTicket;
                    // same rarity rule as the PCSX2 path (no lamp flare queued: only every 8th download is really read)
                    if (!vergleich) { if (dlEcht) g_ps2xVif1DownloadTicket.store(ps2xOwnGsDownloadTicket(dst, bytes)); }
                    else {
                    const uint32_t got = ps2xOwnGsReadDownload(dst, bytes);
                    if (got < bytes) std::memset(dst + got, 0, bytes - got);
                    static int n = 0;
                    if (n++ < 3) std::fprintf(stderr, "[ts2gs] GS download from own renderer: %u of %u bytes\n", got, bytes);
                    // TS2_DL_VERGLEICH=1 (tests): read the same download from PCSX2 too and count differing bytes
                    if (vergleich)
                    {
                        std::vector<uint8_t> ref(bytes);
                        if (ps2xGsBridgeReadFifo(ref.data(), qwc))
                        {
                            uint64_t diff = 0, nz = 0, big = 0, ch[4] = {0, 0, 0, 0}, px = 0;
                            for (uint32_t k = 0; k < bytes; ++k)
                            {
                                const int d = int(ref[k]) - int(dst[k]);
                                if (d) { ++diff; ++ch[k & 3u]; if (d > 8 || d < -8) ++big; }
                                nz += dst[k] != 0;
                            }
                            for (uint32_t k = 0; k + 4 <= bytes; k += 4) px += std::memcmp(&ref[k], &dst[k], 4) != 0;
                            static int m = 0;
                            if (m++ % 60 == 0) std::fprintf(stderr, "[ts2gs] download #%d own vs PCSX2: %llu of %u bytes differ (%llu by more than 8; per channel r %llu g %llu b %llu a %llu; pixels %llu of %u), own non-zero %llu\n",
                                m, (unsigned long long)diff, bytes, (unsigned long long)big, (unsigned long long)ch[0], (unsigned long long)ch[1], (unsigned long long)ch[2], (unsigned long long)ch[3], (unsigned long long)px, bytes / 4u, (unsigned long long)nz);
                        }
                    }
                    }
                }
                else if (dlEcht && dstAddr + bytes <= PS2_RAM_SIZE)
                {
                    uint8_t *dst = m_rdram + dstAddr;
                    // Asynchronous (default): the game thread waits for the DMA interrupt anyway, which only comes at the
                    // next VBlank (the EeScheduler waits for the ticket there). Saves the EE standstill per frame.
                    extern void *ps2xGsBridgeReadFifoAsync(uint8_t *dst, uint32_t qwc);
                    extern std::atomic<void *> g_ps2xVif1DownloadTicket;
                    { extern std::atomic<void *> g_ps2xVif1DownloadAlt; extern void ps2xGsBridgeReadFifoWait(void *ticket);
                      if (void *alt = g_ps2xVif1DownloadAlt.exchange(nullptr)) ps2xGsBridgeReadFifoWait(alt); }
                    // 10 Dec (native lamp test): the game layer announced the only rows the depth test will read
                    // (g_ps2xDlZeilen: valid bit 31, y0 bits 0..15, rows bits 16..30); a 512x448x32 bit download
                    // then reads just that band (same bytes there, the other rows are never read).
                    extern std::atomic<uint32_t> g_ps2xDlZeilen;
                    extern void *ps2xGsBridgeReadRowsAsync(uint8_t *dst, uint32_t y0, uint32_t rows, uint32_t width, uint32_t bytesPerPixel);
                    const uint32_t zeilen = g_ps2xDlZeilen.exchange(0u, std::memory_order_relaxed);
                    void *tz = nullptr;
                    if ((zeilen >> 31) && qwc == 512u * 448u * 4u / 16u)
                    {
                        const uint32_t y0 = zeilen & 0xFFFFu, n = (zeilen >> 16) & 0x7FFFu;
                        if (n && y0 + n <= 448u) tz = ps2xGsBridgeReadRowsAsync(dst + y0 * 2048u, y0, n, 512u, 4u);
                    }
                    if (tz)
                        g_ps2xVif1DownloadTicket.store(tz);
                    else if (void *t = ps2xGsBridgeReadFifoAsync(dst, qwc))
                        g_ps2xVif1DownloadTicket.store(t);
                    else if (!ps2xGsBridgeReadFifo(dst, qwc))
                        std::memset(dst, 0, bytes);
                }
                static int s_log = 0;
                static const bool s_dl = std::getenv("PS2X_DLLOG") != nullptr;   // log every 30th download
                if (s_log++ < 8 || (s_dl && s_log % 30 == 0))
                    std::fprintf(stderr, "[ps2x] VIF1-Download #%d (GS->EE) madr=0x%08X qwc=%u D_STAT=0x%08X\n", s_log, madr, qwc, m_ioRegisters[0x1000E010u]);
                m_ioRegisters[channelBase + 0x10] = madr + bytes;
                m_ioRegisters[channelBase + 0x20] = 0u;
                // Like real hardware: the transfer takes time (917 KB ~ a few ms). STR stays set, the channel reports done
                // only at the next VBlank event (EeScheduler). TS2 enables the interrupt only after the start
                // and expects TWO notifications (pending upload + download) -> an immediate done merged the two.
                m_ioRegisters[channelBase] = value | 0x100u;
                { extern std::atomic<bool> g_ps2xVif1DownloadPending; g_ps2xVif1DownloadPending.store(true); }
                { extern std::atomic<uint32_t> g_ps2xVif1DlPlan, g_ps2xVif1DlSeq;
                  const uint32_t seq = g_ps2xVif1DlSeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
                  g_ps2xVif1DlPlan.store(seq ? seq : 1u, std::memory_order_relaxed); }
                return true;
            }

            if ((channelBase == 0x1000A000u || channelBase == 0x10009000u || channelBase == 0x10008000u) && (m_gsVRAM || channelBase == 0x10008000u))
            {
                auto enqueueTransfer = [&](uint32_t srcAddr, uint32_t qwCount)
                {
                    if (qwCount == 0)
                        return;
                    const bool scratch = isScratchpad(srcAddr);
                    PendingTransfer pt;
                    pt.fromScratchpad = scratch;
                    pt.srcAddr = srcAddr;
                    pt.qwc = qwCount;
                    if (channelBase == 0x1000A000u)
                        m_pendingGifTransfers.push_back(pt);
                    else if (channelBase == 0x10009000u)
                        m_pendingVif1Transfers.push_back(pt);
                    else if (channelBase == 0x10008000u)
                        m_pendingVif0Transfers.push_back(pt);
                };

                uint32_t chcr = value;
                uint32_t mode = (chcr >> 2) & 0x3;

                if (mode == 0 && qwc > 0)
                {
                    enqueueTransfer(madr, qwc);
                }
                else if (mode == 1)
                {
                    uint32_t tagAddr = ps2xDmaAddr(m_ioRegisters[channelBase + 0x30]);
                    uint32_t asr0 = ps2xDmaAddr(m_ioRegisters[channelBase + 0x40]);
                    uint32_t asr1 = ps2xDmaAddr(m_ioRegisters[channelBase + 0x50]);
                    uint32_t asp = (chcr >> 4) & 0x3u;
                    const bool tieEnabled = (chcr & (1u << 7)) != 0u;
                    // Real DMAC has no tag limit; SotC frames use ~11.5k tags (4096 dropped every late draw incl. the player).
                    const int kMaxChainTags = 1 << 20;
                    std::vector<uint8_t> chainBuf = ps2xMtvuEnabled() ? ps2x_bufpool::get() : std::vector<uint8_t>{};
                    static thread_local size_t s_chainReserve = 256u * 1024u;
                    chainBuf.reserve(s_chainReserve);

                    auto appendData = [&](uint32_t srcAddr, uint32_t qwCount)
                    {
                        const uint64_t bytes64 = static_cast<uint64_t>(qwCount) * 16ull;
                        uint32_t bytes = (bytes64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(bytes64);
                        const bool scratch = isScratchpad(srcAddr);
                        uint32_t src = 0;
                        src = translateAddress(srcAddr);
                        const uint8_t *base2;
                        uint32_t maxSz2;
                        if (scratch)
                        {
                            base2 = m_scratchpad;
                            maxSz2 = PS2_SCRATCHPAD_SIZE;
                        }
                        else
                        {
                            base2 = m_rdram;
                            maxSz2 = PS2_RAM_SIZE;
                        }

                        while (bytes > 0)
                        {
                            if (src >= maxSz2)
                                src = 0;
                            uint32_t chunk = bytes;
                            if (src + chunk > maxSz2)
                                chunk = maxSz2 - src;
                            if (chunk == 0)
                                break;
                            ps2xAppendBytes(chainBuf, base2 + src, chunk);
                            bytes -= chunk;
                            src += chunk;
                        }
                    };

                    auto appendVifTagData = [&](uint32_t localTagAddr)
                    {
                        uint32_t tagPhys = 0u;
                        const bool tagScratch = isScratchpad(localTagAddr);
                        tagPhys = translateAddress(localTagAddr);

                        const uint8_t *localBase = tagScratch ? m_scratchpad : m_rdram;
                        const uint32_t localMax = tagScratch ? PS2_SCRATCHPAD_SIZE : PS2_RAM_SIZE;
                        if (tagPhys + 16u > localMax)
                            return;

                        // CHCR.TTE sends the DMAtag's upper 64 bits to the channel before
                        // the tag payload. VIF chains use those bytes for two VIFcodes.
                        ps2xAppendBytes(chainBuf, localBase + tagPhys + 8u, 8u);
                    };

                    const bool isVifChannel =
                        channelBase == 0x10009000u || channelBase == 0x10008000u;
                    const bool transferTagData = isVifChannel && (chcr & 0x40u) != 0u;

                    int tagsProcessed = 0;
                    uint32_t lastTagUpper = (chcr >> 16) & 0xFFFFu;
                    struct SotcTagLog { uint32_t tadr; uint64_t tag; uint32_t v0, v1; };
                    std::vector<SotcTagLog> sotcTags;
                    static const bool sotcTraceVifChainEnv = std::getenv("SOTC_TRACE_VIFCHAIN") != nullptr;
                    const bool sotcTagTrace = channelBase == 0x10009000u && sotcTraceVifChainEnv;
                    bool sotcSuspicious = false;

                    while (tagsProcessed < kMaxChainTags)
                    {
                        const uint32_t currentTagAddr = tagAddr;
                        const bool tagInSPR = isScratchpad(tagAddr);
                        uint32_t physTag = 0;
                        try
                        {
                            physTag = translateAddress(tagAddr);
                        }
                        catch (...)
                        {
                            break;
                        }
                        const uint8_t *tagBase;
                        uint32_t tagMax;
                        if (tagInSPR)
                        {
                            tagBase = m_scratchpad;
                            tagMax = PS2_SCRATCHPAD_SIZE;
                        }
                        else
                        {
                            tagBase = m_rdram;
                            tagMax = PS2_RAM_SIZE;
                        }
                        if (physTag + 16 > tagMax)
                            break;

                        const uint8_t *tp = tagBase + physTag;
                        uint64_t tag = loadScalar<uint64_t>(tp, 0, 16, "dma chain tag", tagAddr);
                        uint16_t tagQwc = static_cast<uint16_t>(tag & 0xFFFF);
                        uint32_t id = static_cast<uint32_t>((tag >> 28) & 0x7);
                        const bool irq = ((tag >> 31) & 0x1ull) != 0ull;
                        uint32_t addr = ps2xDmaAddr(static_cast<uint32_t>(tag >> 32));   // SPR-Bit 31 auswerten (siehe ps2xDmaAddr)
                        lastTagUpper = static_cast<uint32_t>((tag >> 16) & 0xFFFFu);
                        ++tagsProcessed;

                        uint32_t dataAddr = 0;
                        bool hasPayload = (tagQwc > 0);
                        bool endChain = false;

                        switch (id)
                        {
                        case 0:
                            dataAddr = addr;
                            tagAddr = tagAddr + 16;
                            endChain = true;
                            break;
                        case 1:
                            dataAddr = tagAddr + 16;
                            tagAddr = dataAddr + static_cast<uint32_t>(tagQwc) * 16u;
                            break;
                        case 2:
                            dataAddr = tagAddr + 16;
                            tagAddr = addr;
                            break;
                        case 3:
                        case 4:
                            dataAddr = addr;
                            tagAddr = tagAddr + 16;
                            break;
                        case 5:
                            dataAddr = tagAddr + 16;
                            {
                                const uint32_t retAddr = dataAddr + static_cast<uint32_t>(tagQwc) * 16u;
                                if (asp == 0u)
                                {
                                    asr0 = retAddr;
                                    asp = 1u;
                                }
                                else if (asp == 1u)
                                {
                                    asr1 = retAddr;
                                    asp = 2u;
                                }
                            }
                            tagAddr = addr;
                            break;
                        case 6:
                            dataAddr = tagAddr + 16;
                            if (asp == 2u)
                            {
                                tagAddr = asr1;
                                asp = 1u;
                            }
                            else if (asp == 1u)
                            {
                                tagAddr = asr0;
                                asp = 0u;
                            }
                            else
                            {
                                endChain = true;
                            }
                            break;
                        case 7:
                            dataAddr = tagAddr + 16;
                            endChain = true;
                            break;
                        default:
                            hasPayload = false;
                            endChain = true;
                            break;
                        }

                        if (transferTagData)
                            appendVifTagData(currentTagAddr);
                        if (sotcTagTrace)
                        {
                            uint32_t v0 = 0, v1 = 0;
                            std::memcpy(&v0, tp + 8, 4);
                            std::memcpy(&v1, tp + 12, 4);
                            sotcTags.push_back({currentTagAddr, tag, v0, v1});
                            if ((id == 0u || id == 3u || id == 4u) && tagQwc != 0u && (addr < 0x1000u || addr >= PS2_RAM_SIZE) && (addr & 0x80000000u) == 0u)
                                sotcSuspicious = true;
                        }
                        static const bool sotcTraceVifTagEnv = std::getenv("SOTC_TRACE_VIFTAG") != nullptr;
                        if (channelBase == 0x10009000u && sotcTraceVifTagEnv)
                        {
                            static std::atomic<int> logged{0};
                            uint32_t up0 = 0, up1 = 0;
                            std::memcpy(&up0, tp + 8, 4);
                            std::memcpy(&up1, tp + 12, 4);
                            if (((up0 >> 24) & 0x7Fu) == 0u && (up0 & 0xFFFFu) != 0u && logged.fetch_add(1) < 12)
                                std::fprintf(stderr, "[VIF1 tag] tadr=0x%X id=%u qwc=%u addr=0x%X tte=%d chcr=0x%X vif=%08X %08X tag=%016llX\n",
                                             currentTagAddr, id, tagQwc, addr, (int)transferTagData, chcr, up0, up1, (unsigned long long)tag);
                        }

                        if (hasPayload)
                            appendData(dataAddr, tagQwc);
                        if (irq && tieEnabled)
                            endChain = true;
                        if (endChain)
                            break;
                    }

                    if (sotcTagTrace && chainBuf.size() > (1u << 20))
                        sotcSuspicious = true;   // ps2x (TS2): chain over 1 MB -> print the tags
                    if (sotcSuspicious)
                    {
                        static std::atomic<int> chains{0};
                        if (chains.fetch_add(1) < 3)
                        {
                            std::fprintf(stderr, "[VIF1 chain] start tadr=0x%X madr=0x%X qwc=%u chcr=0x%X tags=%zu\n",
                                         m_ioRegisters[channelBase + 0x30], madr, qwc, value, sotcTags.size());
                            {
                                const uint32_t badTadr = sotcTags.back().tadr;
                                std::fprintf(stderr, "   memory around 0x%X:\n", badTadr);
                                for (uint32_t q = 0; q < 12; ++q)
                                {
                                    const uint32_t a = (badTadr - 0x40u + q * 16u) & (PS2_RAM_SIZE - 1u);
                                    uint32_t w[4];
                                    std::memcpy(w, m_rdram + a, 16);
                                    std::fprintf(stderr, "     %08X: %08X %08X %08X %08X\n", a, w[0], w[1], w[2], w[3]);
                                }
                            }
                            {   // ps2x (TS2): stream offsets per tag (TTE: +8 bytes upper tag half), large tags and the range around 1 MB
                                uint64_t off = 0;
                                for (size_t k = 0; k < sotcTags.size(); ++k)
                                {
                                    const uint32_t q = (unsigned)(sotcTags[k].tag & 0xFFFF);
                                    const uint64_t len = (transferTagData ? 8u : 0u) + (uint64_t)q * 16u;
                                    if (q >= 256u || (off + len > 1000000u && off < 1120000u))
                                        std::fprintf(stderr, "   [off %8llu..%8llu] #%zu tadr=0x%X id=%u qwc=%u addr=0x%X vif=%08X %08X\n",
                                                     (unsigned long long)off, (unsigned long long)(off + len), k, sotcTags[k].tadr,
                                                     (unsigned)((sotcTags[k].tag >> 28) & 7), q, (unsigned)((sotcTags[k].tag >> 32) & 0xFFFFFFFFu),
                                                     sotcTags[k].v0, sotcTags[k].v1);
                                    off += len;
                                }
                                std::fprintf(stderr, "   total stream=%llu bytes, chainBuf=%zu\n", (unsigned long long)off, chainBuf.size());
                            }
                            for (size_t k = 0; k < sotcTags.size(); ++k)
                                if (k < 24 || k + 8 >= sotcTags.size())
                                    std::fprintf(stderr, "   #%zu tadr=0x%X id=%u qwc=%u addr=0x%X vif=%08X %08X\n", k, sotcTags[k].tadr,
                                                 (unsigned)((sotcTags[k].tag >> 28) & 7), (unsigned)(sotcTags[k].tag & 0xFFFF),
                                                 (unsigned)((sotcTags[k].tag >> 32) & 0xFFFFFFFFu), sotcTags[k].v0, sotcTags[k].v1);
                        }
                    }
                    m_ioRegisters[channelBase + 0x30] = tagAddr;
                    m_ioRegisters[channelBase + 0x40] = asr0;
                    m_ioRegisters[channelBase + 0x50] = asr1;
                    chcr = (chcr & ~(0x3u << 4)) | ((asp & 0x3u) << 4);
                    chcr = (chcr & 0x0000FFFFu) | (lastTagUpper << 16);
                    m_ioRegisters[channelBase + 0x00] = chcr;

                    if (chainBuf.size() + chainBuf.size() / 4u > s_chainReserve)
                        s_chainReserve = chainBuf.size() + chainBuf.size() / 4u;
                    if (!chainBuf.empty())
                    {
                        PendingTransfer pt;
                        pt.fromScratchpad = false;
                        pt.srcAddr = 0;
                        pt.qwc = 0;
                        pt.chainData = std::move(chainBuf);
                        if (channelBase == 0x1000A000)
                        {
                            m_pendingGifTransfers.push_back(std::move(pt));
                        }
                        else if (channelBase == 0x10009000u)
                        {
                            m_pendingVif1Transfers.push_back(std::move(pt));
                        }
                        else if (channelBase == 0x10008000u)
                        {
                            m_pendingVif0Transfers.push_back(std::move(pt));
                        }
                    }
                    // else if (channelBase == 0x10009000u)
                    // {

                    // }
                }
                else if (qwc > 0)
                {
                    enqueueTransfer(madr, qwc);
                }

                const bool autoProcessTransfers =
                    (channelBase == 0x1000A000u) ? (m_gifPacketCallback || m_gifArbiter != nullptr) : true;
                if (autoProcessTransfers)
                {
                    processPendingTransfers();
                }
            }
        }
        return true;
    }

    if (address >= 0x10000000 && address < 0x10010000)
    {
        if (address >= 0x10000200 && address < 0x10000300)
        {
            return true;
        }
        if (address >= 0x10000000 && address < 0x10000100)
        {
            return true;
        }
    }

    return false;
}

bool PS2Memory::tryProcessScratchpadDma(uint32_t channelBase, uint32_t chcr)
{
    static constexpr uint32_t kSprFromChannel = 0x1000D000u;
    static constexpr uint32_t kSprToChannel = 0x1000D400u;
    if (channelBase != kSprFromChannel && channelBase != kSprToChannel)
        return false;

    const uint32_t mode = (chcr >> 2u) & 0x3u;
    static const bool sotcTraceSprEnv = std::getenv("SOTC_TRACE_SPR") != nullptr;
    if (sotcTraceSprEnv)
    {
        static std::atomic<int> n{0};
        static std::atomic<uint32_t> modeSeen[2][4];
        const int dir = channelBase == kSprFromChannel ? 0 : 1;
        if (modeSeen[dir][mode].fetch_add(1) < 3 || n.fetch_add(1) < 10)
            std::fprintf(stderr, "[SPR %s] mode=%u chcr=0x%X madr=0x%X sadr=0x%X qwc=%u tadr=0x%X sqwc=0x%X\n",
                         dir == 0 ? "from" : "to", mode, chcr, m_ioRegisters[channelBase + 0x10u], m_ioRegisters[channelBase + 0x80u],
                         m_ioRegisters[channelBase + 0x20u], m_ioRegisters[channelBase + 0x30u], m_ioRegisters[0x1000E030u]);
    }
    if (mode != 0u)
        return false;

    const uint32_t qwc = m_ioRegisters[channelBase + 0x20u] & 0xFFFFu;
    const uint32_t byteCount = qwc * 16u;
    const uint32_t originalMadr = m_ioRegisters[channelBase + 0x10u] & 0x7FFFFFF0u;
    const uint32_t originalSadr = m_ioRegisters[channelBase + 0x80u] & 0x3FF0u;

    uint32_t mainOffset = 0u;
    try
    {
        mainOffset = translateAddress(originalMadr);
    }
    catch (const std::exception &)
    {
        return false;
    }

    if (mainOffset > PS2_RAM_SIZE || byteCount > PS2_RAM_SIZE - mainOffset)
        return false;

    const bool fromScratchpad = channelBase == kSprFromChannel;
    uint32_t scratchOffset = originalSadr;
    uint32_t bytesLeft = byteCount;
    uint32_t copied = 0u;
    while (bytesLeft != 0u)
    {
        const uint32_t scratchChunk = PS2_SCRATCHPAD_SIZE - scratchOffset;
        const uint32_t chunk = std::min(bytesLeft, scratchChunk);
        if (fromScratchpad)
        {
            std::memcpy(m_rdram + mainOffset + copied, m_scratchpad + scratchOffset, chunk);
            markModified(mainOffset + copied, chunk);
        }
        else
        {
            std::memcpy(m_scratchpad + scratchOffset, m_rdram + mainOffset + copied, chunk);
        }

        copied += chunk;
        bytesLeft -= chunk;
        scratchOffset = (scratchOffset + chunk) & (PS2_SCRATCHPAD_SIZE - 1u);
    }

    m_ioRegisters[channelBase + 0x10u] = (originalMadr + byteCount) & 0x7FFFFFF0u;
    m_ioRegisters[channelBase + 0x20u] = 0u;
    m_ioRegisters[channelBase + 0x80u] = (originalSadr + byteCount) & 0x3FF0u;
    completeDmacChannel(channelBase, fromScratchpad ? 8u : 9u);
    return true;
}

void PS2Memory::completeDmacChannel(uint32_t channelBase, uint32_t cause)
{
    static constexpr uint32_t kDStat = 0x1000E010u;
    m_ioRegisters[channelBase] &= ~0x100u;

    uint32_t dstat = m_ioRegisters.count(kDStat) ? m_ioRegisters[kDStat] : 0u;
    dstat |= 1u << cause;
    const uint32_t status = dstat & 0x3FFu;
    const uint32_t mask = (dstat >> 16u) & 0x3FFu;
    if ((status & mask) != 0u)
        dstat |= 1u << 31u;
    else
        dstat &= ~(1u << 31u);
    m_ioRegisters[kDStat] = dstat;
    queueCompletedDmacCause(cause);
}

void PS2Memory::processPendingTransfers()
{
    const bool hadGif = !m_pendingGifTransfers.empty();
    uint32_t observedGifQwc = 0u;
    for (const auto &transfer : m_pendingGifTransfers)
    {
        const uint64_t transferQwc = !transfer.chainData.empty()
                                         ? (transfer.chainData.size() / 16u)
                                         : transfer.qwc;
        observedGifQwc = static_cast<uint32_t>(std::min<uint64_t>(16u, static_cast<uint64_t>(observedGifQwc) + transferQwc));
    }
    if (observedGifQwc != 0u)
    {
        constexpr uint32_t kGifStat = 0x10003020u;
        constexpr uint32_t kGifFqcMask = 0x1F000000u;
        uint32_t &gifStat = m_ioRegisters[kGifStat];
        gifStat = (gifStat & ~kGifFqcMask) | (observedGifQwc << 24u);
    }

    for (size_t idx = 0; idx < m_pendingGifTransfers.size(); ++idx)
    {
        auto &p = m_pendingGifTransfers[idx];
        if (!p.chainData.empty())
        {
            m_seenGifCopy = true;
            m_gifCopyCount.fetch_add(1, std::memory_order_relaxed);
            submitGifPacket(GifPathId::Path3, p.chainData.data(), static_cast<uint32_t>(p.chainData.size()), false);
        }
        else if (p.qwc > 0)
        {
            const uint64_t bytes64 = static_cast<uint64_t>(p.qwc) * 16ull;
            uint32_t sizeBytes = (bytes64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(bytes64);
            uint32_t srcPhys = 0;
            try
            {
                srcPhys = translateAddress(p.srcAddr);
            }
            catch (const std::exception &)
            {
                continue;
            }
            if (p.fromScratchpad)
            {
                uint32_t bytesLeft = sizeBytes;
                while (bytesLeft >= 16)
                {
                    if (srcPhys >= PS2_SCRATCHPAD_SIZE)
                        srcPhys = 0;
                    uint32_t chunk = bytesLeft;
                    if (srcPhys + chunk > PS2_SCRATCHPAD_SIZE)
                        chunk = PS2_SCRATCHPAD_SIZE - srcPhys;
                    if (chunk == 0)
                        break;
                    m_seenGifCopy = true;
                    m_gifCopyCount.fetch_add(1, std::memory_order_relaxed);
                    submitGifPacket(GifPathId::Path3, m_scratchpad + srcPhys, chunk, false);
                    bytesLeft -= chunk;
                    srcPhys += chunk;
                }
            }
            else
            {
                uint32_t bytesLeft = sizeBytes;
                while (bytesLeft >= 16)
                {
                    if (srcPhys >= PS2_RAM_SIZE)
                        srcPhys = 0;
                    uint32_t chunk = bytesLeft;
                    if (srcPhys + chunk > PS2_RAM_SIZE)
                        chunk = PS2_RAM_SIZE - srcPhys;
                    if (chunk == 0)
                        break;
                    m_seenGifCopy = true;
                    m_gifCopyCount.fetch_add(1, std::memory_order_relaxed);
                    submitGifPacket(GifPathId::Path3, m_rdram + srcPhys, chunk, false);
                    bytesLeft -= chunk;
                    srcPhys += chunk;
                }
            }
        }
    }
    m_pendingGifTransfers.clear();

    const bool hadVif0 = !m_pendingVif0Transfers.empty();
    for (auto &p : m_pendingVif0Transfers)
    {
        if (!p.chainData.empty())
        {
            processVIF0Data(p.chainData.data(), static_cast<uint32_t>(p.chainData.size()));
        }
        else if (p.qwc > 0)
        {
            uint32_t srcPhys = 0;
            const uint64_t bytes64 = static_cast<uint64_t>(p.qwc) * 16ull;
            uint32_t sizeBytes = (bytes64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(bytes64);
            try
            {
                srcPhys = translateAddress(p.srcAddr);
            }
            catch (const std::exception &)
            {
                continue;
            }
            if (p.fromScratchpad)
            {
                uint32_t bytesLeft = sizeBytes;
                while (bytesLeft > 0)
                {
                    if (srcPhys >= PS2_SCRATCHPAD_SIZE)
                        srcPhys = 0;
                    uint32_t chunk = bytesLeft;
                    if (srcPhys + chunk > PS2_SCRATCHPAD_SIZE)
                        chunk = PS2_SCRATCHPAD_SIZE - srcPhys;
                    if (chunk == 0)
                        break;
                    processVIF0Data(m_scratchpad + srcPhys, chunk);
                    bytesLeft -= chunk;
                    srcPhys += chunk;
                }
            }
            else
            {
                uint32_t bytesLeft = sizeBytes;
                while (bytesLeft > 0)
                {
                    if (srcPhys >= PS2_RAM_SIZE)
                        srcPhys = 0;
                    uint32_t chunk = bytesLeft;
                    if (srcPhys + chunk > PS2_RAM_SIZE)
                        chunk = PS2_RAM_SIZE - srcPhys;
                    if (chunk == 0)
                        break;
                    processVIF0Data(srcPhys, chunk);
                    bytesLeft -= chunk;
                    srcPhys += chunk;
                }
            }
        }
    }
    m_pendingVif0Transfers.clear();

    const bool hadVif1 = !m_pendingVif1Transfers.empty();
    // MTVU: copy the VIF1 data and hand it to the worker thread (unpack + VU1 + GIF there, in order)
    bool vif1HandedOff = false;
    if (hadVif1 && ps2xMtvuEnabled() && !g_ps2xOnVu1Worker)
    {
        auto chunks = std::make_shared<std::vector<std::vector<uint8_t>>>();
        for (auto &p : m_pendingVif1Transfers)
        {
            if (!p.chainData.empty())
            {
                chunks->push_back(std::move(p.chainData));
                continue;
            }
            if (p.qwc == 0)
                continue;
            uint32_t srcPhys = 0;
            try { srcPhys = translateAddress(p.srcAddr); } catch (const std::exception &) { continue; }
            const uint64_t bytes64 = static_cast<uint64_t>(p.qwc) * 16ull;
            uint32_t bytesLeft = (bytes64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(bytes64);
            const uint8_t *base = p.fromScratchpad ? m_scratchpad : m_rdram;
            const uint32_t limit = p.fromScratchpad ? PS2_SCRATCHPAD_SIZE : PS2_RAM_SIZE;
            std::vector<uint8_t> buf = ps2x_bufpool::get();
            buf.reserve(bytesLeft);
            while (bytesLeft > 0)
            {
                if (srcPhys >= limit) srcPhys = 0;
                uint32_t chunk = std::min(bytesLeft, limit - srcPhys);
                if (chunk == 0) break;
                ps2xAppendBytes(buf, base + srcPhys, chunk);
                bytesLeft -= chunk;
                srcPhys += chunk;
            }
            chunks->push_back(std::move(buf));
        }
        m_pendingVif1Transfers.clear();
        ps2xMtvuSubmit([this, chunks]()
                       {
                           for (auto &c : *chunks)
                           {
                               if (!c.empty()) processVIF1Data(c.data(), static_cast<uint32_t>(c.size()));
                               ps2x_bufpool::put(std::move(c));
                           }
                           if (m_gifArbiter)
                               m_gifArbiter->drain(); });
        vif1HandedOff = true;
    }
    for (auto &p : m_pendingVif1Transfers)
    {
        if (!p.chainData.empty())
        {
            processVIF1Data(p.chainData.data(), static_cast<uint32_t>(p.chainData.size()));
        }
        else if (p.qwc > 0)
        {
            uint32_t srcPhys = 0;
            const uint64_t bytes64 = static_cast<uint64_t>(p.qwc) * 16ull;
            uint32_t sizeBytes = (bytes64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(bytes64);
            try
            {
                srcPhys = translateAddress(p.srcAddr);
            }
            catch (const std::exception &)
            {
                continue;
            }
            if (p.fromScratchpad)
            {
                uint32_t bytesLeft = sizeBytes;
                while (bytesLeft > 0)
                {
                    if (srcPhys >= PS2_SCRATCHPAD_SIZE)
                        srcPhys = 0;
                    uint32_t chunk = bytesLeft;
                    if (srcPhys + chunk > PS2_SCRATCHPAD_SIZE)
                        chunk = PS2_SCRATCHPAD_SIZE - srcPhys;
                    if (chunk == 0)
                        break;
                    processVIF1Data(m_scratchpad + srcPhys, chunk);
                    bytesLeft -= chunk;
                    srcPhys += chunk;
                }
            }
            else
            {
                uint32_t bytesLeft = sizeBytes;
                while (bytesLeft > 0)
                {
                    if (srcPhys >= PS2_RAM_SIZE)
                        srcPhys = 0;
                    uint32_t chunk = bytesLeft;
                    if (srcPhys + chunk > PS2_RAM_SIZE)
                        chunk = PS2_RAM_SIZE - srcPhys;
                    if (chunk == 0)
                        break;
                    processVIF1Data(srcPhys, chunk);
                    bytesLeft -= chunk;
                    srcPhys += chunk;
                }
            }
        }
    }
    m_pendingVif1Transfers.clear();

    extern bool ps2xMtvuDefer(std::function<void()> fn);
    if (!vif1HandedOff && !(m_gifArbiter && ps2xMtvuDefer([this]() { m_gifArbiter->drain(); }))) // otherwise the worker drains the GIF queue
    {
        ps2xVu1Fence();
        if (m_gifArbiter)
            m_gifArbiter->drain();
    }

    static constexpr uint32_t GIF_CHANNEL = 0x1000A000;
    static constexpr uint32_t VIF0_CHANNEL = 0x10008000;
    static constexpr uint32_t VIF1_CHANNEL = 0x10009000;
    static constexpr uint32_t D_STAT = 0x1000E010u;

    auto raiseDStatChannel = [&](uint32_t channelBit)
    {
        uint32_t dstat = m_ioRegisters.count(D_STAT) ? m_ioRegisters[D_STAT] : 0u;
        dstat |= (1u << channelBit);

        const uint32_t status = dstat & 0x3FFu;
        const uint32_t mask = (dstat >> 16) & 0x3FFu;
        if ((status & mask) != 0u)
            dstat |= (1u << 31);
        else
            dstat &= ~(1u << 31);

        m_ioRegisters[D_STAT] = dstat;
    };

    if (hadGif)
    {
        raiseDStatChannel(2u); // GIF channel
        queueCompletedDmacCause(2u);
        m_ioRegisters[GIF_CHANNEL + 0x00] &= ~0x100u;
        m_ioRegisters[GIF_CHANNEL + 0x20] = 0;
    }
    if (hadVif0)
    {
        raiseDStatChannel(0u); // VIF0 channel
        queueCompletedDmacCause(0u);
        m_ioRegisters[VIF0_CHANNEL + 0x00] &= ~0x100u;
        m_ioRegisters[VIF0_CHANNEL + 0x20] = 0;
    }
    if (hadVif1)
    {
        raiseDStatChannel(1u); // VIF1 channel
        queueCompletedDmacCause(1u);
        m_ioRegisters[VIF1_CHANNEL + 0x00] &= ~0x100u;
        m_ioRegisters[VIF1_CHANNEL + 0x20] = 0;
    }
}

void PS2Memory::queueCompletedDmacCause(uint32_t cause)
{
    std::lock_guard<std::mutex> lock(m_completedDmacMutex);
    m_completedDmacCauses.push_back(cause);
}

std::vector<uint32_t> PS2Memory::consumeCompletedDmacCauses()
{
    std::lock_guard<std::mutex> lock(m_completedDmacMutex);
    std::vector<uint32_t> causes;
    causes.swap(m_completedDmacCauses);
    return causes;
}

void PS2Memory::flushMaskedPath3Packets(bool drainImmediately)
{
    ps2xVu1Fence();
    if (m_path3Masked || m_path3MaskedFifo.empty())
        return;

    auto emit = [&](const uint8_t *packetData, uint32_t packetSize)
    {
        if (m_gifArbiter)
            m_gifArbiter->submit(GifPathId::Path3, packetData, packetSize, false);
        else if (m_gifPacketCallback)
            m_gifPacketCallback(packetData, packetSize);
    };

    for (const auto &packet : m_path3MaskedFifo)
    {
        if (packet.size() >= 16u)
            emit(packet.data(), static_cast<uint32_t>(packet.size()));
    }
    m_path3MaskedFifo.clear();

    if (m_gifArbiter && drainImmediately)
        m_gifArbiter->drain();
}

std::atomic<uint64_t> g_ps2xPath1Packets{0}; // Bildraten-Messung
std::atomic<uint64_t> g_ps2xEmptyPackets{0}; // VU1 packets that were one GIF tag with NLOOP 0 (see submitGifPacket)
// 10 Dec: the GIF fix passes asked the host clock several times per packet (clock_gettime showed up with ~2 % of the
// VU1/GIF worker). Their time windows are 150..400 ms, so a value refreshed every 16 calls per thread is plenty.
static int64_t ps2xMsGrob()
{
    thread_local int64_t ms = 0; thread_local uint32_t n = 0;
    if ((n++ & 15u) == 0u)
        ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    return ms;
}
// PS2X_GIFSTAT=1 (TS2 diagnosis): count per GIF path which primitives (PRIM type, FST/TME/ABE) are drawn
static void ps2xGifStat(int path, const uint8_t *data, uint32_t size)
{
    static const bool on = [] { const char *e = std::getenv("PS2X_GIFSTAT"); return e && *e == '1'; }();
    if (!on) return;
    static std::mutex m; static std::map<std::pair<int, uint32_t>, uint64_t> cnt; static auto last = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> l(m);
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, pre = (lo >> 46) & 1, prim = (lo >> 47) & 0x7FF, flg = (lo >> 58) & 3;
        uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if (pre && flg == 0) ++cnt[{path, prim}];
        if (flg == 0)
        {
            for (uint32_t i = 0; i < nloop; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) break;
                    const uint32_t reg = (hi >> (4 * r)) & 0xF;
                    if (reg == 0xE) { uint64_t dlo, dhi; std::memcpy(&dlo, data + o, 8); std::memcpy(&dhi, data + o + 8, 8); if ((dhi & 0xFF) == 0) ++cnt[{path, static_cast<uint32_t>(dlo & 0x7FF)}]; }
                }
        }
        else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
        else o += nloop * 16;
        if (lo & 0x8000) break;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - last > std::chrono::seconds(5))
    {
        last = now;
        std::fprintf(stderr, "[GIFSTAT]");
        for (const auto &[k, v] : cnt) std::fprintf(stderr, " P%d:typ%u%s%s%s=%llu", k.first, k.second & 7, (k.second & 0x10) ? "+TME" : "", (k.second & 0x100) ? "+FST" : "", (k.second & 0x40) ? "+ABE" : "", (unsigned long long)v);
        std::fprintf(stderr, "\n");
        cnt.clear();
    }
}

// TS2_GSZENSUS=<file> (10 Dec, groundwork for an own TS2 renderer): which GS features the game really uses. Per drawn
// vertex the full draw state is counted (primitive, texturing, blending, tests, formats, context), plus every A+D
// register write, image transfers and their direction. Written to the file every 30 s and at exit.
namespace ps2x_zensus
{
    struct Ctx { uint64_t tex0 = 0, clamp = 0, alpha = 0, test = 0, frame = 0, zbuf = 0, tex1 = 0, fba = 0; };
    static std::mutex m;
    static std::map<std::array<uint64_t, 6>, uint64_t> draws;
    static std::map<uint32_t, uint64_t> adWrites;
    static std::map<uint32_t, uint64_t> trxdir;
    static uint64_t imageBytes = 0, packets = 0, vertsTotal = 0;
    static Ctx ctx[2]; static uint64_t prim = 0, prmode = 0, prmodecont = 1, pabe = 0, dthe = 0, colclamp = 1, texa = 0, fogcol = 0;
    static std::string file;
    static void schreiben()
    {
        if (file.empty()) return;
        FILE *f = std::fopen(file.c_str(), "w"); if (!f) return;
        std::fprintf(f, "packets %llu vertices %llu image_bytes %llu\n", (unsigned long long)packets, (unsigned long long)vertsTotal, (unsigned long long)imageBytes);
        for (auto &[k, v] : trxdir) std::fprintf(f, "trxdir %u %llu\n", k, (unsigned long long)v);
        for (auto &[k, v] : adWrites) std::fprintf(f, "ad %02x %llu\n", k, (unsigned long long)v);
        std::vector<std::pair<uint64_t, std::array<uint64_t, 6>>> v2; for (auto &[k, v] : draws) v2.emplace_back(v, k);
        std::sort(v2.rbegin(), v2.rend());
        // key: [0] prim(11 bits) | ctxt<<11 | pabe<<12 | dthe<<13 | colclamp<<14, [1] tex psm | tw<<8 | th<<12 | tfx<<16 | tcc<<18 | cld?,
        // [2] alpha A|B|C|D|FIX, [3] test, [4] frame psm | fbmsk!=0<<8 | zbuf psm<<16 | zmsk<<24, [5] clamp wms/wmt | tex1 mmag/mmin | fba
        for (auto &[n, k] : v2)
            std::fprintf(f, "draw %llu prim %03llx ctx %llu pabe %llu dthe %llu tex %016llx alpha %010llx test %05llx fbzb %08llx misc %08llx\n", (unsigned long long)n,
                         (unsigned long long)(k[0] & 0x7FF), (unsigned long long)((k[0] >> 11) & 1), (unsigned long long)((k[0] >> 12) & 1), (unsigned long long)((k[0] >> 13) & 1),
                         (unsigned long long)k[1], (unsigned long long)k[2], (unsigned long long)k[3], (unsigned long long)k[4], (unsigned long long)k[5]);
        std::fclose(f);
    }
    static void reg(uint32_t a, uint64_t v)
    {
        ++adWrites[a];
        switch (a)
        {
            case 0x00: prim = v & 0x7FF; break;
            case 0x06: case 0x07: ctx[a - 0x06].tex0 = v; break;
            case 0x08: case 0x09: ctx[a - 0x08].clamp = v; break;
            case 0x14: case 0x15: ctx[a - 0x14].tex1 = v; break;
            case 0x1A: prmodecont = v & 1; break;
            case 0x1B: prmode = v & 0x7FF; break;
            case 0x3B: texa = v; break;
            case 0x3D: fogcol = v; break;
            case 0x42: case 0x43: ctx[a - 0x42].alpha = v; break;
            case 0x45: dthe = v & 1; break;
            case 0x46: colclamp = v & 1; break;
            case 0x47: case 0x48: ctx[a - 0x47].test = v; break;
            case 0x49: pabe = v & 1; break;
            case 0x4A: case 0x4B: ctx[a - 0x4A].fba = v & 1; break;
            case 0x4C: case 0x4D: ctx[a - 0x4C].frame = v; break;
            case 0x4E: case 0x4F: ctx[a - 0x4E].zbuf = v; break;
            case 0x53: ++trxdir[static_cast<uint32_t>(v & 3)]; break;
            default: break;
        }
    }
    static void kick()
    {
        const uint64_t p = prmodecont ? prim : ((prim & 7) | (prmode & 0x7F8));
        const Ctx &c = ctx[(p >> 9) & 1];
        const bool tme = (p >> 4) & 1;
        std::array<uint64_t, 6> k{};
        k[0] = p | ((p >> 9) & 1) << 11 | pabe << 12 | dthe << 13 | colclamp << 14;
        k[1] = tme ? ((c.tex0 >> 20) & 0x3F) | ((c.tex0 >> 26) & 0xF) << 8 | ((c.tex0 >> 30) & 0xF) << 12 | ((c.tex0 >> 35) & 3) << 16 | ((c.tex0 >> 34) & 1) << 18 | ((c.tex0 >> 51) & 0x3F) << 20 | ((c.tex0 >> 55) & 1) << 26 : 0;
        k[2] = ((p >> 6) & 1) ? ((c.alpha & 0xFF) | ((c.alpha >> 32) & 0xFF) << 8) : 0;
        k[3] = c.test & 0x7FFFF;
        k[4] = ((c.frame >> 24) & 0x3F) | (uint64_t)(((c.frame >> 32) & 0xFFFFFFFF) != 0) << 8 | ((c.zbuf >> 24) & 0xF) << 16 | ((c.zbuf >> 32) & 1) << 24;
        k[5] = (tme ? ((c.clamp & 0xF) | ((c.tex1 >> 5) & 1) << 4 | ((c.tex1 >> 6) & 7) << 5) : 0) | c.fba << 8 | ((p >> 5) & 1 ? (fogcol & 0xFFFFFF) << 9 : 0);
        ++draws[k]; ++vertsTotal;
    }
}
static void ps2xGsZensus(const uint8_t *data, uint32_t size)
{
    static const char *zf = std::getenv("TS2_GSZENSUS");
    if (!zf || !*zf) return;
    using namespace ps2x_zensus;
    std::lock_guard<std::mutex> l(m);
    static bool init = false;
    if (!init) { init = true; file = zf; std::atexit([] { std::lock_guard<std::mutex> l2(m); schreiben(); }); }
    ++packets;
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) reg(0x00, (lo >> 47) & 0x7FF);
        if (flg == 0)
        {
            for (uint32_t i = 0; i < nloop; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) return;
                    const uint32_t rg = (hi >> (4 * r)) & 0xF;
                    uint64_t v, w; std::memcpy(&v, data + o, 8); std::memcpy(&w, data + o + 8, 8);
                    if (rg == 0xE) { reg(static_cast<uint32_t>(w & 0xFF), v); if ((w & 0xFF) == 0x05 || (w & 0xFF) == 0x04) kick(); }
                    else if (rg == 0x5 || rg == 0x4) kick();
                    else if (rg == 0x6 || rg == 0x7) ctx[rg - 6].tex0 = v;
                    else if (rg == 0x0) prim = v & 0x7FF;
                }
        }
        else if (flg == 1)
        {
            const uint32_t n = nloop * nreg;
            for (uint32_t i = 0; i < n; ++i)
            {
                const uint32_t off = o + i * 8; if (off + 8 > size) return;
                const uint32_t rg = (hi >> (4 * (i % nreg))) & 0xF; uint64_t v; std::memcpy(&v, data + off, 8);
                if (rg == 0x5 || rg == 0x4) kick(); else if (rg == 0x0) prim = v & 0x7FF; else if (rg == 0x6 || rg == 0x7) ctx[rg - 6].tex0 = v;
            }
            o += ((n + 1) / 2) * 16;
        }
        else { imageBytes += nloop * 16ull; o += nloop * 16; }
        if (lo & 0x8000) break;
    }
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (now - last > std::chrono::seconds(30)) { last = now; schreiben(); }
}

// TS2 16:9: keep HUD and menus in 4:3 proportion. Both come (like the world) through PATH1, but as 2D primitives with
// fixed texture coordinates (PRIM.FST=1); the 3D world uses STQ. FST packets are squeezed to 0.75 around the screen centre
// (like a 4:3 picture centred in the 16:9 picture), so circles stay round and composite graphics (logo) stay intact.
// Excluded: full-screen 2D (>= 560 px wide: menu backgrounds) and tall strips (>= 360 px high: frame copies for
// effects such as blur/fog that copy the already drawn frame back strip by strip).
// TS2_HUD43=0 schaltet es ab.
// Remember the render targets (FRAME_1/2.FBP from A+D, all GIF paths): a texture inside one of them is a
// frame copy (blur, split-screen strips) and not HUD. TBP0 (64 words) vs. FBP (2048 words) -> FBP*32.
// Lamp glow (TS2): the game draws the glow as 2D sprites that lie on the lamp in the 16:9 picture already. ts2_override
// hands over the centres of the current draw (640 coordinates); the HUD squeeze leaves 2D packets centred on one alone.
// MapMaker editor (TS2, Reddit report: tiles were placed beside the cursor in widescreen). ts2_override sets the input
// tick whenever the editor draws its picture (0x409630, PAL 0x409DF8). The editor draws its grid as untextured lines,
// which the HUD squeeze took for 3D and left at full 16:9 width, while cursor and tiles (2D sprites) were squeezed to 4:3:
// the cursor sat over another grid cell than the one it pointed at. While the editor is up everything 2D, grid and
// background included, is squeezed the same way, so the editor keeps its 4:3 layout. TS2_MAPEDIT_FIX=0 = old behaviour.
std::atomic<uint64_t> g_ps2xMapEditorTick{0};
// In a level (TS2): ts2_override sets the input tick from a game function that runs once per VBlank only while a level or
// match runs (0x23FBC0, PAL 0x23FC10; zero calls in title, level select, difficulty and briefing, j1610). Without it the
// story frontend (3D hub behind the menus) was taken for the game: panels sliding in crossed into the outer third, were
// pushed to the 16:9 edge and jumped back (sweep 24 Nov, like issue #16). Not in a level = laid out like a menu.
std::atomic<uint64_t> g_ps2xImLevelTick{0};
// 23 Dec 2026 (rank, radar and ammo in the middle for one single picture during a stutter): "in a level", "in the map maker" and "in a
// minigame" were told from the age of a tick, at most 3 VBlanks. When the PC needs longer than that for one picture (a stutter, or a game
// that does not reach 20 fps), the age grew although nothing had changed, and the HUD of that picture was laid out like a menu. So the age
// also counts in finished pictures: only when the game has shown 3 new ones without that sign is it really over (at most one second).
// The frame flips at every tick come from ts2_override.cpp. TS2_HUD_RUCKLER=0 = old behaviour.
std::atomic<uint32_t> g_ps2xFlipBeiTick[256];
extern std::atomic<uint64_t> g_ps2xBildwechsel;   // gs_frontend.cpp: real frame flips
static bool ps2xZeichenFrisch(uint64_t zeichen, uint64_t jetzt)
{
    static const bool an = [] { const char *e = std::getenv("TS2_HUD_RUCKLER"); return !(e && *e == '0'); }();
    if (zeichen == 0u) return false;
    if (jetzt <= zeichen + 3u) return true;
    return an && jetzt - zeichen <= 60u && static_cast<uint32_t>(g_ps2xBildwechsel.load(std::memory_order_relaxed)) - g_ps2xFlipBeiTick[zeichen & 255u].load(std::memory_order_relaxed) <= 2u;
}
std::atomic<uint64_t> g_ps2xMinispielTick{0};   // ts2_override.cpp: a uplink minigame drew a frame at this input tick (#43)
std::atomic<float> g_ps2xFovSkal{1.0f};   // 19 Dec 2026: tan(fov/2) / tan(30) of the camera (ts2_override.cpp), 3D radar parts
// Width factor of the 2D squeeze: (4/3) / window aspect. 0.75 = 16:9; set every frame by the port (ts2WidescreenTick) from
// the bridge's "fit any screen" aspect, so menus and HUD keep their shape at 16:10 (Steam Deck, 0.833), 21:9 (~0.55) and 32:9.
std::atomic<float> g_ps2xHudFaktor{0.75f};
static std::mutex g_ps2xGlowMx;
static std::vector<float> g_ps2xGlowJetzt, g_ps2xGlowVorher;
void ps2xGlowPunkte(const float *xy, uint32_t n)
{
    std::lock_guard<std::mutex> lk(g_ps2xGlowMx);
    if (n == 0u && g_ps2xGlowJetzt.empty()) return;
    g_ps2xGlowVorher.swap(g_ps2xGlowJetzt); g_ps2xGlowJetzt.assign(xy, xy + 2u * n);
}
// Flare halos (TS2 issue #28: the yellow core of a burning player in Virus/Flame Tag sat 25 % closer to the screen centre):
// the halo draw 0x30A0D0 runs inside the glow list call, its sprite centres are appended to the current list.
void ps2xGlowPunktDazu(float x, float y)
{
    std::lock_guard<std::mutex> lk(g_ps2xGlowMx);
    if (g_ps2xGlowJetzt.size() < 1024u) { g_ps2xGlowJetzt.push_back(x); g_ps2xGlowJetzt.push_back(y); }
}
static bool ps2xIstGlow(float x0, float x1, float y0, float y1)
{
    if (x1 - x0 > 320.f || y1 - y0 > 320.f) return false;
    const float cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
    std::lock_guard<std::mutex> lk(g_ps2xGlowMx);
    for (const auto *v : {&g_ps2xGlowJetzt, &g_ps2xGlowVorher})
        for (size_t i = 0; i + 1 < v->size(); i += 2)
            if (std::fabs((*v)[i] - cx) <= 2.5f && std::fabs((*v)[i + 1] - cy) <= 2.5f) return true;
    return false;
}
// Aim-mode crosshair (TS2, issues #20/#21): ts2_override hands over its centre (640 coordinates) each frame. It belongs to
// the picture like the aim point it marks, so the HUD edge rule (outer thirds to the 16:9 edge) must not move it.
std::atomic<bool> g_ps2xZoomZiel{false};   // issue #21: TS2 looks through a scope (aim mode, zoomed); set by ts2_override each frame
std::atomic<bool> g_ps2xFovGezoomt{false};
std::atomic<bool> g_ps2xScopeBalkenWaffe{false};   // ts2_override: the held weapon is the one whose scope needs the 16:9 side bars (Vintage Rifle)
// 21 Dec 2026: squeezed horizontal span of the big scope sprites of the last frame (display pixels 0..640, -1 = none) and when it was seen
std::atomic<int> g_ps2xScopeRingX0{-1}, g_ps2xScopeRingX1{-1}; std::atomic<long long> g_ps2xScopeRingMs{0};   // ts2_override: camera field of view below 60 (any zoom/scope, aim bit or not)
static bool scopeSicht() { static const bool an = [] { const char *e = std::getenv("TS2_SCOPE_RAND"); return !(e && *e == '0'); }(); return an && (g_ps2xZoomZiel.load(std::memory_order_relaxed) || g_ps2xFovGezoomt.load(std::memory_order_relaxed)); }
static std::mutex g_ps2xKreuzMx;
static float g_ps2xKreuz[4] = {-1e9f, -1e9f, -1e9f, -1e9f};   // now x/y, previous x/y
void ps2xKreuzPunkt(float x, float y)
{
    std::lock_guard<std::mutex> lk(g_ps2xKreuzMx);
    g_ps2xKreuz[2] = g_ps2xKreuz[0]; g_ps2xKreuz[3] = g_ps2xKreuz[1]; g_ps2xKreuz[0] = x; g_ps2xKreuz[1] = y;
}
static bool ps2xIstKreuz(float x0, float x1, float y0, float y1)
{
    if (x1 - x0 > 80.f || y1 - y0 > 80.f) return false;
    const float cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
    std::lock_guard<std::mutex> lk(g_ps2xKreuzMx);
    for (int i = 0; i < 4; i += 2)
        if (std::fabs(g_ps2xKreuz[i] - cx) <= 3.f && std::fabs(g_ps2xKreuz[i + 1] - cy) <= 3.f) return true;
    return false;
}
static uint32_t g_ps2xFbSeen[8] = {~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u}; // FBP | FBW << 16
static uint32_t g_ps2xFrame1Fbp = ~0u;   // FRAME_1.FBP as last set by the game (any path): the current draw target
static void ps2xFbTrack(const uint8_t *data, uint32_t size)
{
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if (flg == 0)
        {
            bool mitAd = false; for (uint32_t r = 0; r < nreg; ++r) mitAd |= ((hi >> (4 * r)) & 0xF) == 0xE;
            if (!mitAd) { o += nloop * nreg * 16; if (lo & 0x8000) break; continue; }   // no A+D in the register list (1.4.3)
            for (uint32_t i = 0; i < nloop; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) return;
                    if (((hi >> (4 * r)) & 0xF) != 0xE) continue;
                    const uint32_t ad = data[o + 8];
                    if (ad != 0x4C && ad != 0x4D) continue;
                    uint64_t dlo; std::memcpy(&dlo, data + o, 8); const uint32_t fbp = (dlo & 0x1FF) | (((dlo >> 16) & 0x3F) << 16);
                    if (ad == 0x4C) g_ps2xFrame1Fbp = dlo & 0x1FF;
                    {   // 16 Dec (research, radar): TS2_FBLOG=n logs FRAME writes to fbp 336 (0x2A00, the console radar texture) in the GIF stream
                        static int left = [] { const char *e = std::getenv("TS2_FBLOG"); return e ? std::atoi(e) : 0; }();
                        if (left > 0 && (dlo & 0x1FF) == 336u) { --left; std::fprintf(stderr, "[fbtrack] FRAME_%d fbp 336 fbw %u psm %u fbmsk %08x\n", ad == 0x4C ? 1 : 2, unsigned((dlo >> 16) & 0x3F), unsigned((dlo >> 24) & 0x3F), unsigned(dlo >> 32)); }
                    }
                    bool da = false; for (uint32_t k : g_ps2xFbSeen) da |= k == fbp;
                    if (!da) { static uint32_t n = 0; g_ps2xFbSeen[n++ & 7] = fbp; }
                }
        }
        else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
        else o += nloop * 16;
        if (lo & 0x8000) break;
    }
}
static bool ps2xTexIstBild(uint32_t tbp)
{
    for (uint32_t k : g_ps2xFbSeen)
        if (k != ~0u && tbp >= (k & 0x1FF) * 32u && tbp < (k & 0x1FF) * 32u + (k >> 16) * 448u) return true;   // FBW*64 x 448 px, 32 Bit
    return false;
}


// TS2_KOPIELOG=<tick,...> (diagnosis): every draw that reads a frame copy (texture inside a render target, direct
// colour) in the listed VBlanks, summed per path / PRIM / ALPHA / texture / target: count, screen box, UV box.
static void ps2xKopieLog(int path, const uint8_t *data, uint32_t size, uint64_t tick)
{
    static const std::vector<uint64_t> ticks = [] { std::vector<uint64_t> v; const char *e = std::getenv("TS2_KOPIELOG");
        while (e && *e) { char *end; const unsigned long long t = std::strtoull(e, &end, 10); if (end == e) break; v.push_back(t); e = *end ? end + 1 : end; } return v; }();
    if (ticks.empty()) return;
    struct Sum { uint32_t n = 0; int32_t x0 = INT32_MAX, x1 = INT32_MIN, y0 = INT32_MAX, y1 = INT32_MIN, u0 = INT32_MAX, u1 = INT32_MIN, v0 = INT32_MAX, v1 = INT32_MIN; };
    static std::map<std::tuple<int, uint32_t, uint64_t, uint32_t, uint32_t, uint32_t>, Sum> sum; static uint64_t akt = ~0ull;
    static std::mutex mx; std::lock_guard<std::mutex> lk(mx);
    if (tick != akt)
    {
        for (const auto &[k, v] : sum)
            std::fprintf(stderr, "[KOPIE] t=%llu path=%d prim=%x ALPHA=%llx TBP=%x PSM=%x FBP=%x n=%u xy %d..%d,%d..%d uv %d..%d,%d..%d\n", (unsigned long long)akt,
                         std::get<0>(k), std::get<1>(k), (unsigned long long)std::get<2>(k), std::get<3>(k), std::get<4>(k), std::get<5>(k), v.n,
                         v.x0 / 16, v.x1 / 16, v.y0 / 16, v.y1 / 16, v.u0 / 16, v.u1 / 16, v.v0 / 16, v.v1 / 16);
        sum.clear(); akt = tick;
    }
    if (std::find(ticks.begin(), ticks.end(), tick) == ticks.end()) return;
    static uint32_t prim = 0, tbp = 0, psm = 0, fbp = 0; static uint64_t alpha = 0; static int32_t cu = 0, cv = 0;
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) prim = (lo >> 47) & 0x7FF;
        if (flg != 0) { o += flg == 1 ? ((nloop * nreg + 1) / 2) * 16 : nloop * 16; if (lo & 0x8000) break; continue; }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) return;
                uint32_t reg = (hi >> (4 * r)) & 0xF; uint64_t v; std::memcpy(&v, data + o, 8); bool ad = false;
                if (reg == 0xE) { reg = data[o + 8]; ad = true; }
                if (reg == 0x00 && ad) prim = v & 0x7FF;
                else if (reg == 0x06 || (ad && reg == 0x07)) { tbp = v & 0x3FFF; psm = (v >> 20) & 0x3F; }
                else if (ad && (reg == 0x42 || reg == 0x43)) alpha = v;
                else if (ad && (reg == 0x4C || reg == 0x4D)) fbp = v & 0x1FF;
                else if (reg == 0x03) { if (ad) { cu = v & 0x3FFF; cv = (v >> 16) & 0x3FFF; } else { uint32_t a, b; std::memcpy(&a, data + o, 4); std::memcpy(&b, data + o + 4, 4); cu = a & 0x3FFF; cv = b & 0x3FFF; } }
                else if (reg == 0x04 || reg == 0x05)
                {
                    if (!(prim & 0x10) || psm > 2 || !ps2xTexIstBild(tbp)) continue;
                    uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                    Sum &e = sum[{path, prim, alpha & 0xFF, tbp, psm, fbp}]; ++e.n;
                    e.x0 = std::min<int32_t>(e.x0, x); e.x1 = std::max<int32_t>(e.x1, x); e.y0 = std::min<int32_t>(e.y0, y); e.y1 = std::max<int32_t>(e.y1, y);
                    e.u0 = std::min(e.u0, cu); e.u1 = std::max(e.u1, cu); e.v0 = std::min(e.v0, cv); e.v1 = std::max(e.v1, cv);
                }
            }
        if (lo & 0x8000) break;
    }
}

// TS2_GROSSLOG=<tick,tick,...>: diagnosis for issue #3 (grey smoke wall). For the listed VBlank ticks, sums up per
// texture/blend state the large alpha-blended textured primitives of PATH1 (count, biggest box, one sample).
// TS2 online co-op, own screen per PC: every player's view is still drawn every frame (the simulation needs that: drawing a view decides
// which objects count as seen and draws random numbers), but only one of them may reach the picture.
std::atomic<uint64_t> g_ps2xKoopVersteckTick{0};   // != 0: there are hidden views (gs_gpu_backend.h drops draws with the one pixel scissor)
// 23 Dec 2026: hidden players marked by the game side (TS2 override, ts2KoopVoll). Bit 15 of a scissor value (the GS has 11 bit there)
// = this and what follows belongs to a player this PC does not show, bit 14 = shown. While hidden, every scissor write becomes the one pixel
// rect, so nothing reaches the picture or the depth buffer; draws into another target (FRAME_1 with another address) stay as they are.
// When a hidden part returns from there without a scissor write of its own, the one pixel rect is put in right after its FRAME_1 write.
std::atomic<bool> g_ps2xKoopMarken{false};
// 23 Dec 2026 (p49, three machine game: the VU1 thread of a Steam Deck was 61 % busy with 3 players, the game waited for it): true while what
// follows belongs to a hidden player AND goes to the picture (not to another target). ps2_runtime.cpp then does not start the VU1 programs that
// make vertices: they could only draw into the one pixel rect, and the game never reads VU1 back.
std::atomic<bool> g_ps2xKoopVu1Aus{false};
static bool ps2xKoopMarkenFix(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out)
{
    constexpr uint64_t kEinPixel = 511ull | (511ull << 16) | (447ull << 32) | (447ull << 48);
    constexpr uint64_t kMaske = 0x7FFull | (0x7FFull << 16) | (0x7FFull << 32) | (0x7FFull << 48);
    static bool versteckt = false, fremd = false, offen = false;   // hidden part; drawing into another target; that target set its own scissor
    static uint32_t fbp = 0, fbpBild = 0;                           // FRAME_1 address now / of the picture (when the hidden part began)
    bool kopiert = false; uint32_t o = 0;
    struct Dazu { uint32_t nach, tag; }; thread_local std::vector<Dazu> dazu; dazu.clear();
    auto setze = [&](uint32_t ort, uint64_t v) { if (!kopiert) { out.assign(data, data + size); kopiert = true; } std::memcpy(out.data() + ort, &v, 8); };
    while (o + 16 <= size)
    {
        const uint32_t tag = o; uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if (flg == 0)
        {
            bool ad = false; for (uint32_t r = 0; r < nreg; ++r) ad = ad || ((hi >> (4 * r)) & 0xF) == 0xE;
            if (!ad) { o += nloop * nreg * 16; if (lo & 0x8000) break; continue; }
            bool ende = false;
            for (uint32_t i = 0; i < nloop && !ende; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) { ende = true; break; }
                    if (((hi >> (4 * r)) & 0xF) != 0xE) continue;
                    const uint32_t reg = data[o + 8]; uint64_t v; std::memcpy(&v, data + o, 8);
                    if (reg == 0x4C)
                    {
                        fbp = uint32_t(v & 0x1FF); if (!versteckt) continue;
                        fremd = fbp != fbpBild;
                        if (!fremd && offen)
                        {
                            offen = false;
                            if (nreg == 1u && nloop + dazu.size() < 0x7FFFu) dazu.push_back({o + 16u, tag});
                            else { static int n = 0; if (n++ < 4) std::fprintf(stderr, "[koop] hidden view: back to the picture inside a packet with %u registers\n", nreg); }
                        }
                        continue;
                    }
                    if (reg != 0x40) continue;
                    if (v & 0x4000u) { versteckt = false; setze(o, v & kMaske); continue; }
                    if ((v & 0x8000u) && !versteckt) { versteckt = true; fremd = offen = false; fbpBild = fbp; }
                    if (!versteckt) continue;
                    if (fremd) { offen = true; if (v & 0x8000u) setze(o, v & kMaske); continue; }
                    if (v != kEinPixel) setze(o, kEinPixel);
                }
            if (ende) break;
        }
        else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
        else o += nloop * 16;
        if (lo & 0x8000) break;
    }
    if (!dazu.empty())
    {
        thread_local std::vector<uint8_t> neu; neu.clear(); neu.reserve(size + dazu.size() * 16u);
        if (!kopiert) out.assign(data, data + size);
        for (const Dazu &d : dazu) { uint64_t t; std::memcpy(&t, out.data() + d.tag, 8); ++t; std::memcpy(out.data() + d.tag, &t, 8); }   // NLOOP + 1
        uint32_t von = 0; for (const Dazu &d : dazu) { neu.insert(neu.end(), out.begin() + von, out.begin() + d.nach); von = d.nach;
            uint8_t q[16] = {}; std::memcpy(q, &kEinPixel, 8); q[8] = 0x40; neu.insert(neu.end(), q, q + 16); }
        neu.insert(neu.end(), out.begin() + von, out.end()); out.swap(neu); kopiert = true;
        static int n = 0; if (n++ < 2) std::fprintf(stderr, "[koop] hidden view: one pixel rect put in after a return to the picture\n");
    }
    if (const bool aus = versteckt && !fremd; aus != g_ps2xKoopVu1Aus.load(std::memory_order_relaxed)) g_ps2xKoopVu1Aus.store(aus, std::memory_order_relaxed);
    return kopiert;
}

// current SCISSOR_1/2 as the GS sees them (all paths, submit order); only for TS2_GROSSLOG diagnosis
static uint64_t g_ps2xSci[2] = {0, 0}; static uint64_t g_ps2xFrameT = 0, g_ps2xXyoffT = 0;
static void ps2xSciTrack(const uint8_t *data, uint32_t size, uint64_t tick, int path)
{
    static const uint64_t seqTick = [] { const char *e = std::getenv("TS2_SCISEQ"); return e ? std::strtoull(e, nullptr, 10) : ~0ull; }();
    const bool seq = tick == seqTick;
    static uint32_t nPrim = 0; static int32_t bx0 = 1 << 30, bx1 = -(1 << 30), by0 = 1 << 30, by1 = -(1 << 30);
    auto flush = [&](const char *was, uint64_t v) {
        if (!seq) return;
        std::fprintf(stderr, "[SEQ] p%d prims %u box %d..%d,%d..%d | %s %llx\n", path, nPrim, nPrim ? bx0 / 16 - 1792 : 0, nPrim ? bx1 / 16 - 1792 : 0, nPrim ? by0 / 16 - 1824 : 0, nPrim ? by1 / 16 - 1824 : 0, was, (unsigned long long)v);
        nPrim = 0; bx0 = by0 = 1 << 30; bx1 = by1 = -(1 << 30); };
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if (seq && ((lo >> 46) & 1u)) flush("TAGPRIM", (lo >> 47) & 0x7FFu);
        if (seq && flg != 0) flush(flg == 1 ? "REGLIST" : "IMAGE", nloop);
        if (flg == 0)
        {
            for (uint32_t i = 0; i < nloop; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) return;
                    const uint32_t rg = (hi >> (4 * r)) & 0xF;
                    if (rg == 0xE) { const uint32_t ad = data[o + 8]; uint64_t v; std::memcpy(&v, data + o, 8);
                        if (ad == 0x40 || ad == 0x41) { flush(ad == 0x40 ? "SCISSOR_1" : "SCISSOR_2", v); g_ps2xSci[ad - 0x40] = v; }
                        else if (ad == 0x4C) { if (v != g_ps2xFrameT) flush("FRAME_1", v); g_ps2xFrameT = v; }
                        else if (ad == 0x18) { if (v != g_ps2xXyoffT) flush("XYOFFSET_1", v); g_ps2xXyoffT = v; }
                        else if (seq && (ad == 0x19 || ad == 0x4D || ad == 0x00 || ad == 0x1A || ad == 0x1B)) flush(ad == 0x19 ? "XYOFFSET_2" : ad == 0x4D ? "FRAME_2" : ad == 0x00 ? "PRIM" : ad == 0x1A ? "PRMODECONT" : "PRMODE", v);
                        else if (seq && (ad == 0x50 || ad == 0x51 || ad == 0x52 || ad == 0x53)) flush(ad == 0x50 ? "BITBLTBUF" : ad == 0x51 ? "TRXPOS" : ad == 0x52 ? "TRXREG" : "TRXDIR", v);
                        else if (seq && (ad == 0x04 || ad == 0x05)) { const int32_t x = int32_t(v & 0xFFFF), y = int32_t((v >> 16) & 0xFFFF); ++nPrim; bx0 = std::min(bx0, x); bx1 = std::max(bx1, x); by0 = std::min(by0, y); by1 = std::max(by1, y); } }
                    else if (seq && (rg == 0x4 || rg == 0x5)) { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + 4, 2); ++nPrim; bx0 = std::min<int32_t>(bx0, x); bx1 = std::max<int32_t>(bx1, x); by0 = std::min<int32_t>(by0, y); by1 = std::max<int32_t>(by1, y); }
                }
        }
        else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
        else o += nloop * 16;
        if (lo & 0x8000) break;
    }
}

static void ps2xGrossLog(const uint8_t *data, uint32_t size, uint64_t tick)
{
    static const std::vector<uint64_t> ticks = [] { std::vector<uint64_t> v; const char *e = std::getenv("TS2_GROSSLOG");
        while (e && *e) { char *end; const unsigned long long t = std::strtoull(e, &end, 10); if (end == e) break; v.push_back(t); e = *end ? end + 1 : end; } return v; }();
    if (ticks.empty()) return;
    struct Sum { uint32_t n = 0; int32_t w = 0, h = 0; std::string probe; };
    static std::map<std::tuple<uint32_t, uint64_t, uint64_t, uint64_t, uint64_t>, Sum> sum; static uint64_t akt = ~0ull;
    if (tick != akt)
    {
        if (!sum.empty())
        {
            for (const auto &[k, v] : sum)
            {
                const uint64_t tex0 = std::get<1>(k);
                std::fprintf(stderr, "[GROSS] t=%llu prim=%x TBP=%x PSM=%x TW=%u TH=%u TCC=%u TFX=%u CBP=%x CLAMP=%llx ALPHA=%llx TEST=%llx n=%u max %dx%d%s\n",
                             (unsigned long long)akt, std::get<0>(k), (unsigned)(tex0 & 0x3FFF), (unsigned)((tex0 >> 20) & 0x3F), (unsigned)((tex0 >> 26) & 0xF),
                             (unsigned)((tex0 >> 30) & 0xF), (unsigned)((tex0 >> 34) & 1), (unsigned)((tex0 >> 35) & 3), (unsigned)((tex0 >> 37) & 0x3FFF),
                             (unsigned long long)std::get<4>(k), (unsigned long long)std::get<2>(k), (unsigned long long)std::get<3>(k), v.n, v.w, v.h, v.probe.c_str());
            }
            sum.clear();
        }
        akt = tick;
    }
    if (std::find(ticks.begin(), ticks.end(), tick) == ticks.end()) return;
    static uint32_t prim = 0; static uint64_t tex0 = 0, clamp = 0, alpha = 0, test = 0; static uint64_t frame1 = 0, xyoff1 = 0;
    struct V { int32_t x, y; float s, t, q; uint32_t rgba; };
    static V vv[3]; static int nv = 0; static float cs = 0, ct = 0, cq = 1; static uint32_t crgba = 0;
    auto kick = [&](int32_t x, int32_t y, bool adc) {
        vv[0] = vv[1]; vv[1] = vv[2]; vv[2] = V{x, y, cs, ct, cq, crgba}; ++nv;
        const uint32_t typ = prim & 7; const int need = typ == 6 ? 2 : 3;
        if (adc || typ < 3 || nv < need || !(prim & 0x10)) return;
        if (typ == 3 && nv % 3) return; if (typ == 6 && nv % 2) return;
        int32_t x0 = vv[2].x, x1 = x0, y0 = vv[2].y, y1 = y0;
        for (int i = 3 - need; i < 3; ++i) { x0 = std::min(x0, vv[i].x); x1 = std::max(x1, vv[i].x); y0 = std::min(y0, vv[i].y); y1 = std::max(y1, vv[i].y); }
        const int32_t w = (x1 - x0) / 16, h = (y1 - y0) / 16;
        // TS2_GROSSBOX=x0,y0,x1,y1 (screen pixels, relative to 1792/1824): every size, only primitives touching that box
        static const std::array<int32_t, 4> box = [] { std::array<int32_t, 4> b{-1, -1, -1, -1}; if (const char *e = std::getenv("TS2_GROSSBOX")) std::sscanf(e, "%d,%d,%d,%d", &b[0], &b[1], &b[2], &b[3]); return b; }();
        static const bool nachFbp = std::getenv("TS2_GROSSFBP") != nullptr;   // every primitive drawn into a target other than the two frames (FBP 0 / 0x70)
        frame1 = g_ps2xFrameT; xyoff1 = ((g_ps2xXyoffT & 0xFFFF) >> 4) | ((((g_ps2xXyoffT >> 32) & 0xFFFF) >> 4) << 16);
        if (nachFbp) { const uint32_t f = frame1 & 0x1FF; if (f == 0u || f == 0x70u) return; }
        else if (box[0] >= 0) { const int32_t bx0 = x0 / 16 - 1792, bx1 = x1 / 16 - 1792, by0 = y0 / 16 - 1824, by1 = y1 / 16 - 1824;
            if (bx1 < box[0] || bx0 > box[2] || by1 < box[1] || by0 > box[3]) return; }
        else if (w < 100 || h < 80) return;
        Sum &e = sum[{prim, tex0, alpha, (frame1 & 0xFFFFFFFFull) | (xyoff1 << 32), clamp ^ (g_ps2xSci[(prim >> 9) & 1] << 1)}]; ++e.n;
        if (w * h > e.w * e.h)
        {
            e.w = w; e.h = h; char buf[520]; int o2 = 0;
            for (int i = 3 - need; i < 3; ++i)
                o2 += std::snprintf(buf + o2, sizeof(buf) - o2, " | xy %d,%d st %.3f,%.3f q %.4f rgba %08x", vv[i].x / 16, vv[i].y / 16, vv[i].s, vv[i].t, vv[i].q, vv[i].rgba);
            {   const uint64_t sc = g_ps2xSci[(prim >> 9) & 1];
                o2 += std::snprintf(buf + o2, sizeof(buf) - o2, " | ctxt %u sci %u..%u,%u..%u", (prim >> 9) & 1, unsigned(sc & 0x7FF), unsigned((sc >> 16) & 0x7FF), unsigned((sc >> 32) & 0x7FF), unsigned((sc >> 48) & 0x7FF)); }
            e.probe = buf;
        }
    };
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) { prim = (lo >> 47) & 0x7FF; nv = 0; }
        if (flg == 0)
        {
            for (uint32_t i = 0; i < nloop; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) return;
                    const uint32_t reg = (hi >> (4 * r)) & 0xF;
                    uint64_t v; std::memcpy(&v, data + o, 8);
                    if (reg == 0x0) { prim = v & 0x7FF; nv = 0; }
                    else if (reg == 0x1) { crgba = data[o] | (data[o + 4] << 8) | (data[o + 8] << 16) | (static_cast<uint32_t>(data[o + 12]) << 24); }
                    else if (reg == 0x2) { std::memcpy(&cs, data + o, 4); std::memcpy(&ct, data + o + 4, 4); std::memcpy(&cq, data + o + 8, 4); }
                    else if (reg == 0x6) tex0 = v;
                    else if (reg == 0x8) clamp = v;
                    else if (reg == 0x4 || reg == 0x5) { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + 4, 2); kick(x, y, (data[o + 13] & 0x80) != 0); }
                    else if (reg == 0xE)
                    {
                        const uint32_t ad = data[o + 8];
                        if (ad == 0x00) { prim = v & 0x7FF; nv = 0; }
                        else if (ad == 0x01) { crgba = static_cast<uint32_t>(v); std::memcpy(&cq, data + o + 4, 4); }
                        else if (ad == 0x02) { std::memcpy(&cs, data + o, 4); std::memcpy(&ct, data + o + 4, 4); }
                        else if (ad == 0x06) tex0 = v;
                        else if (ad == 0x08) clamp = v;
                        else if (ad == 0x42) alpha = v;
                        else if (ad == 0x47) test = v;

                        else if (ad == 0x04 || ad == 0x05) kick(static_cast<int32_t>(v & 0xFFFF), static_cast<int32_t>((v >> 16) & 0xFFFF), false);
                        else if (ad == 0x0C || ad == 0x0D) kick(static_cast<int32_t>(v & 0xFFFF), static_cast<int32_t>((v >> 16) & 0xFFFF), true);
                    }
                }
        }
        else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
        else o += nloop * 16;
        if (lo & 0x8000) break;
    }
}

// TS2_BLENDLOG=1: diagnosis for trails/ghost images. Logs sprites with texture + alpha blending whose
// texture lies in a render target (frame copy): path, FRAME.FBP, TEX0.TBP0, ALPHA, width/height in pixels.
static void ps2xBlendLog(int path, const uint8_t *data, uint32_t size)
{
    static const bool on = std::getenv("TS2_BLENDLOG") != nullptr;
    if (!on) return;
    // TS2_BLENDLOG_AB=s: start logging only s seconds after the first packet (e.g. while zooming in a level)
    {
        static const int64_t ab = [] { const char *e = std::getenv("TS2_BLENDLOG_AB"); return e ? std::atoll(e) * 1000LL : 0LL; }();
        static const auto t0 = std::chrono::steady_clock::now();
        if (ab > 0 && std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count() < ab) return;
    }
    static uint32_t fbp = 0, tbp = 0, prim = 0, nlog = 0; static uint64_t alpha = 0, tex0 = 0;
    static int32_t x0 = 0, y0 = 0; static int par = 0; static uint32_t cu = 0, cv = 0, u0 = 0, v0 = 0;
    // In addition: count per frame all textured primitives (any type) whose texture lies in a render target
    static std::map<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint64_t>, uint32_t> zaehl; static uint32_t pakete = 0;
    if (++pakete % 3000 == 0 && !zaehl.empty())
    {
        for (const auto &[k, n] : zaehl)
            std::fprintf(stderr, "[BLENDSUM] P%u prim=%x FBP=%x TBP=%x ALPHA=%llx Ecken=%u\n", std::get<0>(k), std::get<1>(k), std::get<2>(k), std::get<3>(k),
                         (unsigned long long)std::get<4>(k), n);
        zaehl.clear();
    }
    auto vert = [&](int32_t x, int32_t y) {
        if ((prim & 0x10) && ps2xTexIstBild(tbp)) ++zaehl[{static_cast<uint32_t>(path), prim & 0x7FF, fbp & 0x1FF, tbp, (prim & 0x40) ? alpha : 0}];
        if ((prim & 7) != 6 || !(prim & 0x10)) { par = 0; return; }
        if (par == 0) { x0 = x; y0 = y; u0 = cu; v0 = cv; par = 1; return; }
        par = 0;
        if (!ps2xTexIstBild(tbp)) return;
        const int32_t w = std::abs(x - x0) / 16, h = std::abs(y - y0) / 16;
        if (w < 32 || h < 32) return;
        if (++nlog > 300) return;
        std::fprintf(stderr, "[BLEND] P%d FBP=%x TBP=%x (FB*32=%x) TEX0=%llx ALPHA=%llx prim=%x %dx%d @%d,%d-%d,%d UV %u,%u-%u,%u\n", path, fbp & 0x1FF, tbp,
                     (fbp & 0x1FF) * 32u, (unsigned long long)tex0, (unsigned long long)alpha, prim, w, h, x0 / 16, y0 / 16, x / 16, y / 16,
                     u0 / 16, v0 / 16, cu / 16, cv / 16);
    };
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) { prim = (lo >> 47) & 0x7FF; par = 0; }
        if (flg == 0)
        {
            for (uint32_t i = 0; i < nloop; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) return;
                    const uint32_t reg = (hi >> (4 * r)) & 0xF;
                    uint64_t v; std::memcpy(&v, data + o, 8);
                    if (reg == 0x6) { tex0 = v; tbp = v & 0x3FFF; }
                    else if (reg == 0x3) { cu = v & 0x3FFF; cv = (v >> 32) & 0x3FFF; }
                    else if (reg == 0x4 || reg == 0x5) { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + 4, 2); vert(x, y); }
                    else if (reg == 0xE)
                    {
                        const uint32_t ad = data[o + 8];
                        if (ad == 0x00) { prim = v & 0x7FF; par = 0; }
                        else if (ad == 0x06) { tex0 = v; tbp = v & 0x3FFF; }
                        else if (ad == 0x4C) fbp = v & 0x1FF;
                        else if (ad == 0x42) alpha = v;
                        else if (ad == 0x03) { cu = v & 0x3FFF; cv = (v >> 16) & 0x3FFF; }
                        else if (ad == 0x04 || ad == 0x05) vert(static_cast<int32_t>(v & 0xFFFF), static_cast<int32_t>((v >> 16) & 0xFFFF));
                    }
                }
        }
        else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
        else o += nloop * 16;
        if (lo & 0x8000) break;
    }
}

// TS2 motion trail: every frame the game blends triangle strips (PRIM 0x15C: TME+ABE+FST, ALPHA 0x44 = (Cs-Cd)*As+Cd)
// with the OTHER frame buffer (= previous frame) as texture over the new one -> ghost images when turning (the same in PCSX2,
// so original behaviour). With the menu option "motion trail" off (default) these primitives get zero area.
// TS2_NACHZIEH=1 forces the effect without the menu (test runs).
extern int ps2xGsBridgeOption(int id, int fallback);
// TS2_DUNST=<0..100> (percent, default 100 = original): reduce the opacity of full-screen overlays that stretch a
// small part of the picture over the whole screen (Siberia: snow flurry/wind streaks from a downscaled
// frame copy). At a high internal resolution this copy is much sharper than on the PS2 and the streaks look restless.
// Scales RGBAQ.A of the vertices and ALPHA.FIX in the packet.
static bool ps2xDunstFix(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out)
{
    // Clear picture (16 Nov, user decision): the haze overlay follows the menu option "camera blur" (bridge option 0,
    // default off = clear picture, on = original haze). TS2_DUNST=<0..100> overrides it (tests).
    static const int envProz = [] { const char *e = std::getenv("TS2_DUNST"); return e && *e ? std::clamp(std::atoi(e), 0, 100) : -1; }();
    static uint32_t pakete = 0, naechste = 0; static int proz = 0;
    if (++pakete >= naechste) { proz = envProz >= 0 ? envProz : (::ps2xGsBridgeOption(0, 0) ? 100 : 0); naechste = pakete + 256; }
    // Soft haze (default on, TS2_DUNST_WEICH=0 off, =<n> offset in 1/16 texel): on the PS2 the stretched copy comes from a
    // small, low resolution part of the frame and is smeared by the bilinear filter. At a higher internal resolution
    // that small part keeps all its detail, so the copy lay over the picture as a sharp, shifted second image (double
    // vision in the distance, streaks; GitHub issue #9, PCSX2 forum "TimeSplitters 2: Upscaling Problem"). The overlay is
    // drawn as four copies, shifted by half a source texel each way, with the opacity split so the sum matches the
    // original: the same haze, but soft like on the PS2.
    static const int weich = [] { const char *e = std::getenv("TS2_DUNST_WEICH"); return e && *e ? std::clamp(std::atoi(e), 0, 64) : 8; }();
    if (proz >= 100 && weich <= 0) return false;
    static int32_t ofx = 1728 * 16, ofy = 1824 * 16;
    thread_local std::vector<uint32_t> aOffs, fixOffs, uvOffs, tagOffs; thread_local std::vector<bool> aPacked, uvAd;   // reused (1.4.3)
    aOffs.clear(); fixOffs.clear(); uvOffs.clear(); tagOffs.clear(); aPacked.clear(); uvAd.clear();
    int32_t mn = INT32_MAX, mx = INT32_MIN, ymn = INT32_MAX, ymx = INT32_MIN; uint32_t umn = 0xFFFF, umx = 0, nV = 0;
    uint32_t prim = 0, curU = 0; bool sprite = false, tme = false, alleSprite = true;
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        tagOffs.push_back(o);
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) prim = (lo >> 47) & 0x7FF;
        if (flg != 0) { o += flg == 1 ? ((nloop * nreg + 1) / 2) * 16 : nloop * 16; if (lo & 0x8000) break; continue; }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) return false;
                uint32_t reg = (hi >> (4 * r)) & 0xF; uint64_t v; std::memcpy(&v, data + o, 8);
                bool ad = false;
                if (reg == 0xE) { reg = data[o + 8]; ad = true; if (reg == 0x00) prim = v & 0x7FF; else if (reg == 0x18) { ofx = v & 0xFFFF; ofy = (v >> 32) & 0xFFFF; } }
                if (reg == 0x01) { aOffs.push_back(o); aPacked.push_back(!ad); }
                else if (ad && reg == 0x42) fixOffs.push_back(o);
                else if (reg == 0x03) { curU = ad ? (v & 0x3FFF) : (v & 0x3FFF); uvOffs.push_back(o); uvAd.push_back(ad); }
                else if (reg == 0x04 || reg == 0x05)
                {
                    uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                    mn = std::min<int32_t>(mn, x); mx = std::max<int32_t>(mx, x); ymn = std::min<int32_t>(ymn, y); ymx = std::max<int32_t>(ymx, y);
                    umn = std::min(umn, curU); umx = std::max(umx, curU); ++nV;
                    sprite = (prim & 7) == 6; tme = (prim & 0x10) != 0; if (!sprite || !tme || !((prim >> 8) & 1)) alleSprite = false;
                    if (!alleSprite || nV > 8) return false;   // early out (1.4.3): such a packet is never changed below
                }
            }
        if (lo & 0x8000) break;
    }
    if (!nV || !alleSprite || nV > 8) return false;
    const float w = (mx - mn) / 16.0f, h = (ymx - ymn) / 16.0f, uw = (umx - umn) / 16.0f;
    if (w < 500.0f || h < 440.0f || uw >= 0.6f * w || uw < 8.0f) return false;   // Vollbild, stark vergroessert
    // 23 Dec 2026 (code check): with the haze off (the default, clear picture) the opacity is 0, but the overlay was still drawn as
    // four full-screen copies that change nothing. One copy with opacity 0 gives the same picture for a quarter of the pixels.
    if (weich > 0 && proz > 0 && !uvOffs.empty() && o <= size)
    {
        // four shifted copies; each blends with a' so that (1-a')^4 = 1-a (the same total weight as the single original)
        const uint32_t ende = o;
        static const int dx[4] = {-1, 1, -1, 1}, dy[4] = {-1, -1, 1, 1};
        out.clear(); out.reserve(static_cast<size_t>(ende) * 4 + (size - ende));
        for (int k = 0; k < 4; ++k)
        {
            const size_t basis = out.size();
            out.insert(out.end(), data, data + ende);
            uint8_t *q = out.data() + basis;
            auto teil = [&](uint32_t a) -> uint8_t { const double af = std::min(1.0, (a * proz / 100.0) / 128.0); return static_cast<uint8_t>(std::lround((1.0 - std::pow(1.0 - af, 0.25)) * 128.0)); };
            for (size_t i = 0; i < aOffs.size(); ++i) { const uint32_t b = aOffs[i] + (aPacked[i] ? 12 : 3); q[b] = teil(q[b]); }
            for (uint32_t f : fixOffs) q[f + 4] = teil(q[f + 4]);
            for (size_t i = 0; i < uvOffs.size(); ++i)
            {
                uint32_t uu, vv; const uint32_t ou = uvOffs[i], ov = uvOffs[i] + (uvAd[i] ? 0 : 4);
                std::memcpy(&uu, q + ou, 4); std::memcpy(&vv, q + ov, 4);
                const int sv = uvAd[i] ? 16 : 0;
                const int32_t u = static_cast<int32_t>(uu & 0x3FFF) + dx[k] * weich, v = static_cast<int32_t>((vv >> sv) & 0x3FFF) + dy[k] * weich;
                uu = (uu & ~0x3FFFu) | static_cast<uint32_t>(std::clamp(u, 0, 0x3FFF));
                if (uvAd[i]) uu = (uu & ~(0x3FFFu << 16)) | (static_cast<uint32_t>(std::clamp(v, 0, 0x3FFF)) << 16); else vv = (vv & ~0x3FFFu) | static_cast<uint32_t>(std::clamp(v, 0, 0x3FFF));
                std::memcpy(q + ou, &uu, 4); if (!uvAd[i]) std::memcpy(q + ov, &vv, 4);
            }
            if (k < 3) for (uint32_t t : tagOffs) q[t + 1] &= 0x7F;   // EOP only on the last copy
        }
        out.insert(out.end(), data + ende, data + size);
        static long logW = [] { const char *e = std::getenv("PS2X_DUNSTLOG"); return e ? std::atol(e) : 0L; }();
        if (logW > 0) { --logW; std::fprintf(stderr, "[HAZE] soft: 4 copies, offset %d/16 texel, %zu UV, uv width %.0f\n", weich, uvOffs.size(), uw); }
        return true;
    }
    out.assign(data, data + size);
    for (size_t i = 0; i < aOffs.size(); ++i)
    {
        const uint32_t b = aOffs[i] + (aPacked[i] ? 12 : 3);
        out[b] = static_cast<uint8_t>(out[b] * proz / 100);
    }
    for (uint32_t f : fixOffs) out[f + 4] = static_cast<uint8_t>(out[f + 4] * proz / 100);
    static long logRest = [] { const char *e = std::getenv("PS2X_DUNSTLOG"); return e ? std::atol(e) : 0L; }();
    if (logRest > 0) { --logRest; std::fprintf(stderr, "[HAZE] uv width %.0f, %zu A values (first %u), %zu FIX\n", uw, aOffs.size(),
        aOffs.empty() ? 0u : static_cast<unsigned>(data[aOffs[0] + (aPacked[0] ? 12 : 3)]), fixOffs.size()); }
    return true;
}


// TS2_VOLLLOG=<n> (research, low stimulus mode): logs up to n GIF packets that draw a full-screen primitive without
// texture (hit flash / screen tint candidates): prim, colour, alpha, size, tick.
extern std::atomic<uint64_t> g_ps2xInputTick;
static void ps2xVollLog(const uint8_t *data, uint32_t size)
{
    static long rest = [] { const char *e = std::getenv("TS2_VOLLLOG"); return e ? std::atol(e) : 0L; }();
    if (rest <= 0) return;
    static const uint64_t ab = [] { const char *e = std::getenv("TS2_VOLLLOG_AB"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
    if (g_ps2xInputTick.load(std::memory_order_relaxed) < ab) return;
    uint32_t prim = 0, rgba = 0, o = 0; uint64_t alpha = 0;
    int32_t mn = INT32_MAX, mx = INT32_MIN, ymn = INT32_MAX, ymx = INT32_MIN; uint32_t nV = 0; bool tme = false;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) prim = (lo >> 47) & 0x7FF;
        if (flg != 0) { o += flg == 1 ? ((nloop * nreg + 1) / 2) * 16 : nloop * 16; if (lo & 0x8000) break; continue; }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) return;
                uint32_t reg = (hi >> (4 * r)) & 0xF; uint64_t v; std::memcpy(&v, data + o, 8); bool ad = false;
                if (reg == 0xE) { reg = data[o + 8]; ad = true; if (reg == 0x00) prim = v & 0x7FF; else if (reg == 0x42 || reg == 0x43) alpha = v; }
                if (reg == 0x01) rgba = ad ? static_cast<uint32_t>(v) : (data[o] | data[o + 4] << 8 | data[o + 8] << 16 | static_cast<uint32_t>(data[o + 12]) << 24);
                else if (reg == 0x04 || reg == 0x05)
                {
                    uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                    mn = std::min<int32_t>(mn, x); mx = std::max<int32_t>(mx, x); ymn = std::min<int32_t>(ymn, y); ymx = std::max<int32_t>(ymx, y); ++nV;
                    tme = (prim & 0x10) != 0;
                }
            }
        if (lo & 0x8000) break;
    }
    // TS2_ROTLOG=1 (with TS2_VOLLLOG=n): every primitive group with a red colour, any size (hit flash, damage arcs)
    static const bool rot = std::getenv("TS2_ROTLOG") != nullptr;
    if (rot && nV)
    {
        const uint32_t r = rgba & 0xFF, g = (rgba >> 8) & 0xFF, b = (rgba >> 16) & 0xFF;
        if (r > 100 && g < r / 2 && b < r / 2)
        {
            --rest;
            std::fprintf(stderr, "[ROT] t=%llu prim %03x rgba %08x alpha %llx box %.0f,%.0f..%.0f,%.0f verts %u tme %d\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed),
                         prim, rgba, (unsigned long long)alpha, mn / 16.0f, ymn / 16.0f, mx / 16.0f, ymx / 16.0f, nV, tme ? 1 : 0);
        }
        return;
    }
    if (!nV || nV > 16 || tme) return;
    const float w = (mx - mn) / 16.0f, h = (ymx - ymn) / 16.0f;
    if (w < 400.0f || h < 300.0f) return;
    --rest;
    std::fprintf(stderr, "[VOLL] t=%llu prim %03x rgba %08x alpha %llx size %.0fx%.0f verts %u\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed),
                 prim, rgba, (unsigned long long)alpha, w, h, nV);
}

// Texture fingerprints (low stimulus mode 2, 4 Dec): every GS image upload (BITBLTBUF + IMAGE data) gets an FNV-1a hash of its
// bytes, kept per destination block (DBP). Draws can then be matched by what their texture IS (muzzle flash, explosion), not by
// where a level happened to load it. TS2_TEXLOG=<n> logs n finished uploads (dbp, bytes, hash, tick).
static std::mutex s_texHashMutex;
static std::unordered_map<uint32_t, uint64_t> s_texHash;   // DBP -> hash of the last upload
uint64_t ps2xTexHashAt(uint32_t tbp) { std::lock_guard<std::mutex> l(s_texHashMutex); auto it = s_texHash.find(tbp); return it == s_texHash.end() ? 0 : it->second; }
static void ps2xTexHash(const uint8_t *data, uint32_t size)
{
    // 23 Dec 2026 (code check): only the two research switches read these hashes (the low stimulus settings look at the texture
    // in the renderer now), but every packet was walked and every uploaded texture hashed byte by byte in every game.
    static const bool gebraucht = std::getenv("TS2_TEXLOG") != nullptr || std::getenv("TS2_FLASHHASH") != nullptr;
    if (!gebraucht) return;
    static uint32_t dbp = 0, bytes = 0; static uint64_t h = 0; static bool offen = false;
    static long logN = [] { const char *e = std::getenv("TS2_TEXLOG"); return e ? std::atol(e) : 0L; }();
    auto fertig = [&]() {
        if (offen && bytes)
        {
            { std::lock_guard<std::mutex> l(s_texHashMutex); s_texHash[dbp] = h; }
            if (logN > 0) { --logN; std::fprintf(stderr, "[TEX] t=%llu dbp %05x bytes %u hash %016llx\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed), dbp, bytes, (unsigned long long)h); }
        }
        offen = false; bytes = 0; h = 1469598103934665603ull;
    };
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if (flg == 2)
        {
            const uint32_t n = std::min<uint32_t>(nloop * 16, size - o);
            if (offen) { for (uint32_t i = 0; i < n; ++i) { h ^= data[o + i]; h *= 1099511628211ull; } bytes += n; }
            o += nloop * 16; if (lo & 0x8000) break; continue;
        }
        if (flg == 1) { o += ((nloop * nreg + 1) / 2) * 16; if (lo & 0x8000) break; continue; }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) return;
                if (((hi >> (4 * r)) & 0xF) != 0xE) continue;
                const uint8_t reg = data[o + 8]; uint64_t val; std::memcpy(&val, data + o, 8);
                if (reg == 0x50) { fertig(); dbp = static_cast<uint32_t>((val >> 32) & 0x3FFF); }
                else if (reg == 0x53 && (val & 3) == 0) { offen = true; bytes = 0; h = 1469598103934665603ull; }
            }
        if (lo & 0x8000) break;
    }
}

// TS2_FLASHLOG=<ticks> (research, low stimulus mode 2, 4 Dec): sums up per tick and texture every textured, additive
// (ALPHA A=Cs B=0 D=Cd) primitive: muzzle flashes, explosions, glows, flares. One line per tick and TBP0 with the count,
// the screen area in pixels and the bounding box. TS2_FLASHLOG_AB=<tick> start. Only logs, changes nothing.
static void ps2xFlashLog(const uint8_t *data, uint32_t size)
{
    static long rest = [] { const char *e = std::getenv("TS2_FLASHLOG"); return e ? std::atol(e) : 0L; }();
    if (rest <= 0) return;
    static const uint64_t ab = [] { const char *e = std::getenv("TS2_FLASHLOG_AB"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
    const uint64_t tick = g_ps2xInputTick.load(std::memory_order_relaxed);
    if (tick < ab) return;
    struct Sum { uint32_t n = 0; double flaeche = 0; int32_t x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN; uint64_t alpha = 0; uint32_t rgba = 0; };
    static std::map<uint32_t, Sum> s_sum; static uint64_t s_tick = 0;
    if (tick != s_tick)
    {
        if (!s_sum.empty() && rest > 0)
        {
            --rest;
            for (auto &[tbp, s] : s_sum)
                std::fprintf(stderr, "[FLASH] t=%llu tbp %05x n %u area %.0f box %d,%d-%d,%d alpha %llx rgba %08x\n", (unsigned long long)s_tick, tbp, s.n, s.flaeche,
                             s.x0 / 16, s.y0 / 16, s.x1 / 16, s.y1 / 16, (unsigned long long)s.alpha, s.rgba);
        }
        s_sum.clear(); s_tick = tick;
    }
    // GS state (PRIM, ALPHA_1, TEX0_1) often comes in an earlier packet than the vertices: kept across packets
    static uint32_t prim = 0, tbpK[2] = {0, 0}, rgba = 0; static uint64_t alphaK[2] = {0, 0}; uint32_t o = 0;   // context 1 / 2
    std::vector<std::pair<int32_t, int32_t>> v;
    auto fertig = [&]() {
        static const bool alle = [] { const char *e = std::getenv("TS2_FLASHLOG_ALLE"); return e && *e == '1'; }();   // every blended textured draw
        const int k = (prim >> 9) & 1; const uint32_t tbp = tbpK[k]; const uint64_t alpha = alphaK[k];
        if (v.size() >= 2 && (prim & 0x50) == 0x50 && (alle || (alpha & 0xCF) == 0x48))   // TME + ABE, Cs - 0 (any C) + Cd
        {
            Sum &s = s_sum[tbp]; int32_t a = INT32_MAX, b = INT32_MAX, c = INT32_MIN, d = INT32_MIN;
            for (auto [x, y] : v) { a = std::min(a, x); b = std::min(b, y); c = std::max(c, x); d = std::max(d, y); }
            s.n += 1; s.flaeche += double(c - a) / 16.0 * double(d - b) / 16.0; s.x0 = std::min(s.x0, a); s.y0 = std::min(s.y0, b); s.x1 = std::max(s.x1, c); s.y1 = std::max(s.y1, d);
            s.alpha = alpha | (uint64_t(k) << 32); s.rgba = rgba;
        }
        v.clear();
    };
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) { fertig(); prim = (lo >> 47) & 0x7FF; }
        if (flg != 0) { o += flg == 1 ? ((nloop * nreg + 1) / 2) * 16 : nloop * 16; if (lo & 0x8000) break; continue; }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) { fertig(); return; }
                uint32_t reg = (hi >> (4 * r)) & 0xF; uint64_t val; std::memcpy(&val, data + o, 8); bool ad = false;
                if (reg == 0xE)
                {
                    reg = data[o + 8]; ad = true;
                    if (reg == 0x00) { fertig(); prim = val & 0x7FF; }
                    else if (reg == 0x42 || reg == 0x43) { fertig(); alphaK[reg - 0x42] = val; }
                    else if (reg == 0x06 || reg == 0x07) { fertig(); tbpK[reg - 0x06] = val & 0x3FFF; }
                    continue;
                }
                if (reg == 0x06 || reg == 0x07) { fertig(); tbpK[reg - 0x06] = val & 0x3FFF; }
                else if (reg == 0x01) rgba = data[o] | data[o + 4] << 8 | data[o + 8] << 16 | static_cast<uint32_t>(data[o + 12]) << 24;
                else if (reg == 0x04 || reg == 0x05) { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + 4, 2); v.push_back({x, y}); }
            }
        if (lo & 0x8000) break;
    }
    fertig();
}

// TS2_FLASHAUS="tbp:pct,tbp:pct" (research, low stimulus mode 2, 4 Dec): scales the vertex colour of textured additive draws
// that use one of the listed textures (TBP0, hex) to pct %. With modulate the added light scales the same way, 0 = gone.
// Used to find out by A/B screenshots which texture is the muzzle flash, the explosion, the glow.
static bool ps2xFlashAus(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out)
{
    static const std::map<uint32_t, int> liste = [] {
        std::map<uint32_t, int> m; const char *e = std::getenv("TS2_FLASHAUS"); if (!e) return m;
        std::string s(e); size_t a = 0;
        while (a < s.size()) { size_t b = s.find(',', a); if (b == std::string::npos) b = s.size(); const std::string t = s.substr(a, b - a);
            const size_t k = t.find(':'); if (k != std::string::npos) m[static_cast<uint32_t>(std::strtoul(t.substr(0, k).c_str(), nullptr, 16))] = std::atoi(t.c_str() + k + 1); a = b + 1; }
        return m; }();
    // TS2_FLASHHASH="hash:pct,..." (hex FNV hashes from TS2_TEXLOG): the same by texture content instead of address
    static const std::map<uint64_t, int> hashes = [] {
        std::map<uint64_t, int> m; const char *e = std::getenv("TS2_FLASHHASH"); if (!e) return m;
        std::string s(e); size_t a = 0;
        while (a < s.size()) { size_t b = s.find(',', a); if (b == std::string::npos) b = s.size(); const std::string t = s.substr(a, b - a);
            const size_t k = t.find(':'); if (k != std::string::npos) m[std::strtoull(t.substr(0, k).c_str(), nullptr, 16)] = std::atoi(t.c_str() + k + 1); a = b + 1; }
        return m; }();
    if (liste.empty() && hashes.empty()) return false;
    static uint32_t prim = 0, tbpK[2] = {0, 0}; static uint64_t alphaK[2] = {0, 0};
    uint32_t o = 0; bool kopiert = false;
    auto treffer = [&]() -> int {
        if ((prim & 0x50) != 0x50) return -1; const uint32_t t = tbpK[(prim >> 9) & 1];
        if (auto it = liste.find(t); it != liste.end()) return it->second;
        if (!hashes.empty()) { if (auto ih = hashes.find(ps2xTexHashAt(t)); ih != hashes.end()) return ih->second; }
        return -1; };   // any blend, context 1 or 2
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) prim = (lo >> 47) & 0x7FF;
        if (flg != 0) { o += flg == 1 ? ((nloop * nreg + 1) / 2) * 16 : nloop * 16; if (lo & 0x8000) break; continue; }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) return kopiert;
                uint32_t reg = (hi >> (4 * r)) & 0xF; uint64_t val; std::memcpy(&val, data + o, 8);
                if (reg == 0xE)
                {
                    reg = data[o + 8];
                    if (reg == 0x00) prim = val & 0x7FF; else if (reg == 0x42 || reg == 0x43) alphaK[reg - 0x42] = val; else if (reg == 0x06 || reg == 0x07) tbpK[reg - 0x06] = val & 0x3FFF;
                    else if (reg == 0x01) { const int pz = treffer(); if (pz >= 0) { if (!kopiert) { out.assign(data, data + size); kopiert = true; }
                        for (int k = 0; k < 3; ++k) out[o + k] = static_cast<uint8_t>(out[o + k] * pz / 100); } }
                    continue;
                }
                if (reg == 0x06 || reg == 0x07) tbpK[reg - 0x06] = val & 0x3FFF;
                else if (reg == 0x01)
                {
                    const int pz = treffer();
                    if (pz >= 0) { if (!kopiert) { out.assign(data, data + size); kopiert = true; }
                        for (int k = 0; k < 3; ++k) out[o + 4 * k] = static_cast<uint8_t>(out[o + 4 * k] * pz / 100); }
                }
            }
        if (lo & 0x8000) break;
    }
    return kopiert;
}

// Low stimulus mode (hit tint): when the player is hit, TS2 copies the finished frame over itself (PRIM 0x15C,
// textured, gouraud, ~38 vertices covering the whole screen) with red vertex colours, the darker vertices in the
// middle giving a vignette. Found with TS2_ROTLOG in deathmatch (17 Nov). Option 40 / TS2_REIZARM=<0..100> keeps
// that much of the colour tint (100 = original, 0 = the copy is grey, keeps its brightness but loses the red).
static bool ps2xReizarm(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out)
{
    static const int envProz = [] { const char *e = std::getenv("TS2_REIZARM"); return e && *e ? std::clamp(std::atoi(e), 0, 100) : 100; }();
    static uint32_t pakete = 0, naechste = 0; static int proz = 100;
    if (++pakete >= naechste) { proz = std::clamp(::ps2xGsBridgeOption(40, envProz), 0, 100); naechste = pakete + 256; }
    if (proz >= 100) return false;
    std::vector<std::pair<uint32_t, bool>> farben;   // RGBAQ offset, packed
    int32_t mn = INT32_MAX, mx = INT32_MIN, ymn = INT32_MAX, ymx = INT32_MIN; uint32_t nV = 0, prim = 0; bool fremd = false;
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) prim = (lo >> 47) & 0x7FF;
        if (flg != 0) { o += flg == 1 ? ((nloop * nreg + 1) / 2) * 16 : nloop * 16; if (lo & 0x8000) break; continue; }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) return false;
                uint32_t reg = (hi >> (4 * r)) & 0xF; uint64_t v; std::memcpy(&v, data + o, 8); bool ad = false;
                if (reg == 0xE) { reg = data[o + 8]; ad = true; if (reg == 0x00) prim = v & 0x7FF; }
                if (reg == 0x01) farben.push_back({o, !ad});
                else if (reg == 0x04 || reg == 0x05)
                {
                    if ((prim & 0x1FF) != 0x15C) fremd = true;
                    uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                    mn = std::min<int32_t>(mn, x); mx = std::max<int32_t>(mx, x); ymn = std::min<int32_t>(ymn, y); ymx = std::max<int32_t>(ymx, y); ++nV;
                }
            }
        if (lo & 0x8000) break;
    }
    if (fremd || nV < 8 || farben.empty() || (mx - mn) / 16 < 600 || (ymx - ymn) / 16 < 400) return false;
    out.assign(data, data + size);
    bool geaendert = false;
    for (auto [off, packed] : farben)
    {
        uint8_t *c[3] = {&out[off], &out[off + (packed ? 4 : 1)], &out[off + (packed ? 8 : 2)]};
        const int m = (*c[0] + *c[1] + *c[2]) / 3;
        for (auto *k : c) { const int n = m + (*k - m) * proz / 100; if (n != *k) { *k = static_cast<uint8_t>(n); geaendert = true; } }
    }
    static long logR = [] { const char *e = std::getenv("TS2_REIZLOG"); return e ? std::atol(e) : 0L; }();
    if (geaendert && logR > 0) { --logR; std::fprintf(stderr, "[REIZ] t=%llu tint %d%%, %zu colours\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed), proz, farben.size()); }
    return geaendert;
}

// Low stimulus mode (health arc): when the player is hit, TS2 fades in the yellow/red health arc on the left as
// textured, gouraud triangle strips (PRIM 0x05C, 4 vertices per band, many bands per frame). Option 41 /
// TS2_LEBENSBOGEN=<0..100> scales its opacity (100 = original). Measured with TS2_ROTLOG in deathmatch (17 Nov).
static bool ps2xLebensbogen(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out)
{
    static const int envProz = [] { const char *e = std::getenv("TS2_LEBENSBOGEN"); return e && *e ? std::clamp(std::atoi(e), 0, 100) : 100; }();
    static uint32_t pakete = 0, naechste = 0; static int proz = 100;
    if (++pakete >= naechste) { proz = std::clamp(::ps2xGsBridgeOption(41, envProz), 0, 100); naechste = pakete + 256; }
    if (proz >= 100) return false;
    // 2 Dec: the arc is now faded at its source (hudPainGfx 0x331690 hook in ts2_override.cpp); this packet filter also hit world
    // strips and stays only as the old path behind TS2_BOGEN_GIF=1
    static const bool gifAn = [] { const char *e = std::getenv("TS2_BOGEN_GIF"); return e && *e == '1'; }();
    if (!gifAn) return false;
    std::vector<std::pair<uint32_t, bool>> farben; uint32_t nV = 0, prim = 0; bool fremd = false; int32_t mnX = 0x7FFFFFFF, mxX = -1, mnY = 0x7FFFFFFF, mxY = -1; uint32_t tbp = 0, psm = 0; uint64_t alpha = 0;
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) prim = (lo >> 47) & 0x7FF;
        if (flg != 0) { o += flg == 1 ? ((nloop * nreg + 1) / 2) * 16 : nloop * 16; if (lo & 0x8000) break; continue; }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) return false;
                uint32_t reg = (hi >> (4 * r)) & 0xF; uint64_t v; std::memcpy(&v, data + o, 8); bool ad = false;
                if (reg == 0xE) { reg = data[o + 8]; ad = true; if (reg == 0x00) prim = v & 0x7FF; }
                if (reg == 0x01) farben.push_back({o, !ad});
                else if (reg == 0x04 || reg == 0x05)
                {
                    if ((prim & 0x1FF) != 0x05C) fremd = true; ++nV;
                    uint16_t x = 0, y = 0; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                    mnX = std::min<int32_t>(mnX, x); mxX = std::max<int32_t>(mxX, x); mnY = std::min<int32_t>(mnY, y); mxY = std::max<int32_t>(mxY, y);
                }
                else if (reg == 0x06 || (ad && reg == 0x07)) { tbp = v & 0x3FFF; psm = (v >> 20) & 0x3F; }
                else if (ad && (reg == 0x42 || reg == 0x43)) alpha = v;
            }
        if (lo & 0x8000) break;
    }
    // 2 Dec (switch matrix kb/51): the same PRIM 0x05C strips also draw world overlays (the Siberia tunnel's dark lighting
    // layer: with its alpha at 0 the whole tunnel arch went black). The health arc is a narrow band at the left edge:
    // only packets whose vertices span less than 220 PS2 pixels are touched. TS2_BOGEN_BREIT=1 = old match.
    {   // TS2_BOGENLOG=n (research): every new combination of texture, alpha mode and size of the 0x05C packets
        static long logB = [] { const char *e = std::getenv("TS2_BOGENLOG"); return e ? std::atol(e) : 0L; }();
        static std::set<uint64_t> gesehen;
        // only packets lying completely inside the 640x448 picture (GS offset 1728/1824): world strips run far outside it
        const bool imBild = mnX / 16 >= 1700 && mxX / 16 <= 2400 && mnY / 16 >= 1800 && mxY / 16 <= 2300;
        if (logB > 0 && !fremd && nV && imBild) { const uint64_t k = (uint64_t(tbp) << 40) ^ (alpha << 8) ^ uint64_t(mnX / 512) ^ (uint64_t(mnY / 512) << 12) ^ (uint64_t((mxX - mnX) / 256) << 20) ^ (uint64_t((mxY - mnY) / 256) << 28);
            if (gesehen.insert(k).second) { --logB; std::fprintf(stderr, "[BOGEN] t=%llu tbp %x psm %u alpha %llx verts %u x %d..%d y %d..%d colours %zu\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed), tbp, psm, (unsigned long long)alpha, nV, mnX / 16, mxX / 16, mnY / 16, mxY / 16, farben.size()); } }
    }
    static const bool breitAlt = [] { const char *e = std::getenv("TS2_BOGEN_BREIT"); return e && *e == '1'; }();
    if (!breitAlt && (mxX - mnX) / 16 >= 220) return false;
    // TS2_BOGEN_LINKS=1 (candidate, 2 Dec): additionally only packets fully inside the left part of the picture
    static const bool links = [] { const char *e = std::getenv("TS2_BOGEN_LINKS"); return e && *e == '1'; }();
    if (links && !(mnX / 16 >= 1700 && mxX / 16 <= 1728 + 260 && mnY / 16 >= 1800 && mxY / 16 <= 2300)) return false;
    if (fremd || !nV || farben.empty()) return false;
    out.assign(data, data + size);
    for (auto [off, packed] : farben) { uint8_t &a = out[off + (packed ? 12 : 3)]; a = static_cast<uint8_t>(a * proz / 100); }
    return true;
}

// Diagonal self copy (GitHub issue #9, "double vision", streaks): every frame TS2 draws the finished frame onto itself
// with 64 px wide triangle strips (PRIM 0x15C, FST, ALPHA 0x44 = (Cs-Cd)*As+Cd, half transparent), UV = XY + 0.5 texel.
// The PS2 samples at the pixel's top left corner, so +0.5 hits the texel centre: an exact copy. The PC renderer
// samples at pixel centres; at a higher internal resolution the copy is then read half a PS2 pixel right and down
// (2 px at 4x) and blended over the picture: a second image diagonally shifted, double edges everywhere, worst in
// the distance. Measured with TS2_KOPIELOG / TS2_VERSATZLOG in Siberia (16 Nov). The copy is made congruent (UV = XY).
// TS2_VERSATZ=0 = original.
static bool ps2xVersatzFix(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out, bool aendern)
{
    static const bool an = [] { const char *e = std::getenv("TS2_VERSATZ"); return !(e && *e == '0'); }();
    if (!an) return false;
    static uint32_t prim = 0, tbp = 0, psm = 0, fbp = 0; static uint64_t alpha = 0; static int32_t ofx = 1728 * 16, ofy = 1824 * 16;
    struct Uv { uint32_t off; bool ad; };
    std::vector<std::pair<Uv, std::pair<int32_t, int32_t>>> verts;   // UV entry of the vertex, its XY (relative, 1/16)
    Uv letzt{~0u, false}; bool fremd = false; uint32_t nV = 0;
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) prim = (lo >> 47) & 0x7FF;
        if (flg != 0) { o += flg == 1 ? ((nloop * nreg + 1) / 2) * 16 : nloop * 16; if (lo & 0x8000) break; continue; }
        // 3 Dec (toaster): a PACKED tag without A+D whose primitive can never be the copy strip (not FST+TME+ABE triangle
        // strip) only moves state: every vertex takes the "not a copy" branch, TEX0/UV keep their last write. Done in one
        // step instead of register by register (profile Neo Tokyo 16:9: 1.9 % of all CPU). TS2_VERSATZ_SCHNELL=0 = old.
        {
            static const bool schnell = [] { const char *e = std::getenv("TS2_VERSATZ_SCHNELL"); return !(e && *e == '0'); }();
            if (schnell && nloop && !((prim & 0x150) == 0x150 && (prim & 7) == 4) && o + static_cast<uint64_t>(nloop) * nreg * 16u <= size)
            {
                uint32_t nXyz = 0; int lastUv = -1, lastTex = -1; bool mitAd = false;
                for (uint32_t r = 0; r < nreg; ++r)
                {
                    const uint32_t reg = (hi >> (4 * r)) & 0xF;
                    if (reg == 0xE) { mitAd = true; break; }
                    if (reg == 0x04 || reg == 0x05) ++nXyz;
                    else if (reg == 0x03) lastUv = static_cast<int>(r);
                    else if (reg == 0x06) lastTex = static_cast<int>(r);
                }
                if (!mitAd)
                {
                    const uint32_t letzte = o + (nloop - 1u) * nreg * 16u;
                    if (lastTex >= 0) { uint64_t v; std::memcpy(&v, data + letzte + lastTex * 16u, 8); tbp = v & 0x3FFF; psm = (v >> 20) & 0x3F; }
                    if (lastUv >= 0) letzt = Uv{letzte + static_cast<uint32_t>(lastUv) * 16u, false};
                    if (nXyz) { nV += nloop * nXyz; fremd = true; }
                    o += nloop * nreg * 16u;
                    if (lo & 0x8000) break;
                    continue;
                }
            }
        }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r, o += 16)
            {
                if (o + 16 > size) return false;
                uint32_t reg = (hi >> (4 * r)) & 0xF; uint64_t v; std::memcpy(&v, data + o, 8); bool ad = false;
                if (reg == 0xE) { reg = data[o + 8]; ad = true; }
                if (reg == 0x00 && ad) prim = v & 0x7FF;
                else if (ad && reg == 0x18) { ofx = v & 0xFFFF; ofy = (v >> 32) & 0xFFFF; }
                else if (reg == 0x06 || (ad && reg == 0x07)) { tbp = v & 0x3FFF; psm = (v >> 20) & 0x3F; }
                else if (ad && (reg == 0x42 || reg == 0x43)) alpha = v;
                else if (ad && (reg == 0x4C || reg == 0x4D)) fbp = v & 0x1FF;
                else if (reg == 0x03) letzt = Uv{o, ad};
                else if (reg == 0x04 || reg == 0x05)
                {
                    ++nV;
                    {
                        static long logA = [] { const char *e = std::getenv("TS2_VERSATZLOG"); return e ? std::atol(e) * 10 : 0L; }();
                        if (logA > 0 && aendern && (prim & 0x110) == 0x110 && psm <= 2) { --logA; uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                            uint32_t ua = 0; if (letzt.off != ~0u) std::memcpy(&ua, data + letzt.off, 4);
                            std::fprintf(stderr, "[VERSATZ] v prim %x tbp %x psm %u bild %d uvreg %d u %u xy %d,%d of %d\n", prim, tbp, psm, ps2xTexIstBild(tbp) ? 1 : 0, letzt.off != ~0u ? 1 : 0, ua & 0x3FFF, (x - ofx) / 16, (y - ofy) / 16, ofx / 16); }
                    }
                    const bool kopie = (prim & 0x150) == 0x150 && (prim & 7) == 4 && psm <= 2 && ps2xTexIstBild(tbp) && letzt.off != ~0u;   // FRAME/ALPHA may come through another path: the exact one-texel diagonal shift checked below is the signature
                    if (!kopie)
                    {
                        static long logK = [] { const char *e = std::getenv("TS2_VERSATZLOG"); return e ? std::atol(e) * 4 : 0L; }();
                        if (logK > 0 && (prim & 0x1FF) == 0x15C) { --logK; std::fprintf(stderr, "[VERSATZ] 0x15C not taken: alpha %llx tbp %x fbp %x psm %u uv %d\n", (unsigned long long)(alpha & 0xFF), tbp, fbp, psm, letzt.off != ~0u ? 1 : 0); }
                        fremd = true; continue;
                    }
                    uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                    verts.push_back({letzt, {static_cast<int32_t>(x) - ofx, static_cast<int32_t>(y) - ofy}});
                }
            }
        if (lo & 0x8000) break;
    }
    (void)fremd; (void)nV;
    if (!aendern || verts.empty()) return false;   // other paths: only follow the register state (PRIM, TEX0 can come from there)
    // only vertices whose UV lies exactly one texel (16 +- 4) right and down of their XY are changed
    auto lesen = [&](const Uv &u, int32_t &uu, int32_t &vv) { uint32_t a, b; std::memcpy(&a, data + u.off, 4); std::memcpy(&b, data + u.off + 4, 4);
        if (u.ad) { uu = a & 0x3FFF; vv = (a >> 16) & 0x3FFF; } else { uu = a & 0x3FFF; vv = b & 0x3FFF; } };
    std::vector<bool> passt(verts.size(), false); size_t nPasst = 0;
    for (size_t i = 0; i < verts.size(); ++i)
    {
        int32_t uu, vv; lesen(verts[i].first, uu, vv);
        const int32_t du = uu - verts[i].second.first, dv = vv - verts[i].second.second;
        const int32_t adu = du < 0 ? -du : du, adv = dv < 0 ? -dv : dv;   // measured: +-8 = half a texel (PS2 samples at the texel corner)
        if (adu <= 40 && adv <= 40 && (adu | adv)) { passt[i] = true; ++nPasst; }   // seen: (8,8) (8,-8) (24,8): 0.5 to 1.5 texel, varies per strip
    }
    static long logD = [] { const char *e = std::getenv("TS2_VERSATZLOG"); return e ? std::atol(e) : 0L; }();
    if (logD > 0 && !nPasst) { --logD; int32_t uu, vv; lesen(verts[0].first, uu, vv); std::fprintf(stderr, "[VERSATZ] copy strips, no shift: uv %d,%d xy %d,%d (%zu vertices)\n", uu, vv, verts[0].second.first, verts[0].second.second, verts.size()); }
    if (!nPasst) return false;
    out.assign(data, data + size);
    for (size_t i = 0; i < verts.size(); ++i)
    {
        if (!passt[i]) continue;
        const auto &u = verts[i].first; const auto &xy = verts[i].second;
        uint32_t a, b; std::memcpy(&a, out.data() + u.off, 4); std::memcpy(&b, out.data() + u.off + 4, 4);
        const uint32_t nu = static_cast<uint32_t>(std::clamp(xy.first, 0, 0x3FFF)), nv = static_cast<uint32_t>(std::clamp(xy.second, 0, 0x3FFF));
        if (u.ad) a = (a & ~0x3FFF3FFFu) | nu | (nv << 16); else { a = (a & ~0x3FFFu) | nu; b = (b & ~0x3FFFu) | nv; }
        std::memcpy(out.data() + u.off, &a, 4); if (!u.ad) std::memcpy(out.data() + u.off + 4, &b, 4);
    }
    static long logR = [] { const char *e = std::getenv("TS2_VERSATZLOG"); return e ? std::atol(e) : 0L; }();
    if (logR > 0) { --logR; std::fprintf(stderr, "[VERSATZ] self copy made congruent: %zu of %zu vertices\n", nPasst, verts.size()); }
    return true;
}

extern std::atomic<long long> g_ps2xScopeMs;
static bool ps2xNachziehFix(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out)
{
    // A frame copy is a direct-colour texture (CT32/CT24/CT16). Palette textures at an address that once was a render
    // target (impact smoke: 8-bit, TBP 0x33e0) are ordinary textures and must stay untouched (GitHub issue #3).
    static uint32_t psm = 0;
    static const int envFallback = [] { const char *e = std::getenv("TS2_NACHZIEH"); return (e && *e == '1') ? 1 : 0; }();
    static uint32_t prim = 0, tbp = 0, fbp = 0; static uint64_t alpha = 0;
    static bool anker = false; static uint16_t ax = 0, ay = 0;
    static uint32_t pakete = 0, naechste = 0; static int an = 0;
    if (++pakete >= naechste) { an = ps2xGsBridgeOption(1, envFallback); naechste = pakete + 256; }
    if (an) return false;
    // While the sniper scope is up this pass is part of the scope picture (darker, green, sharper edge of the reticle
    // field); without it the scope view was about 15 % brighter and milky compared to the original (PCSX2 reference
    // run with a real BIOS, 16 Nov). So it is never removed while the scope shows.
    {
        const long long jetzt = ps2xMsGrob();
        if (jetzt - g_ps2xScopeMs.load(std::memory_order_relaxed) < 400) return false;
    }
    bool geaendert = false;
    // Trail primitive: triangle strip/sprite with texture + alpha (FST), ALPHA 0x44, texture = start of the OTHER frame buffer
    auto treffer = [&]() {
        const uint32_t typ = prim & 7;
        return (typ == 4 || typ == 6) && (prim & 0x150) == 0x150 && (alpha & 0xFF) == 0x44 && (tbp & 31) == 0 &&
               (tbp >> 5) != (fbp & 0x1FF) && (psm <= 2 && ps2xTexIstBild(tbp));
    };
    auto vert = [&](uint32_t o, bool ad, uint16_t x, uint16_t y) {
        if (!treffer()) { anker = false; return; }
        if (!anker) { ax = x; ay = y; anker = true; return; }
        // put all further vertices onto the first one -> zero area, nothing is drawn
        if (!geaendert) { out.assign(data, data + size); geaendert = true; }
        std::memcpy(out.data() + o, &ax, 2);
        std::memcpy(out.data() + o + (ad ? 2 : 4), &ay, 2);
    };
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) { prim = (lo >> 47) & 0x7FF; anker = false; }
        if (flg == 0)
        {
            for (uint32_t i = 0; i < nloop; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) return geaendert;
                    const uint32_t reg = (hi >> (4 * r)) & 0xF;
                    uint64_t v; std::memcpy(&v, data + o, 8);
                    if (reg == 0x6) { tbp = v & 0x3FFF; psm = (v >> 20) & 0x3F; }
                    else if (reg == 0x4 || reg == 0x5 || reg == 0xC || reg == 0xD)
                    { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + 4, 2); vert(o, false, x, y); }
                    else if (reg == 0xE)
                    {
                        const uint32_t ad = data[o + 8];
                        if (ad == 0x00) { prim = v & 0x7FF; anker = false; }
                        else if (ad == 0x06) { tbp = v & 0x3FFF; psm = (v >> 20) & 0x3F; }
                        else if (ad == 0x4C) fbp = v & 0x1FF;
                        else if (ad == 0x42) alpha = v;
                        else if (ad == 0x04 || ad == 0x05 || ad == 0x0C || ad == 0x0D)
                            vert(o, true, static_cast<uint16_t>(v & 0xFFFF), static_cast<uint16_t>((v >> 16) & 0xFFFF));
                    }
                }
        }
        else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
        else o += nloop * 16;
        if (lo & 0x8000) break;
    }
    return geaendert;
}

// TS2 sniper/zoom blur: while zoomed the game blends the frame onto itself several times with triangle strips
// (PRIM 0x15C, ALPHA 0x48 = Cs*As+Cd, additive) and a full-screen sprite (PRIM 0x156, ALPHA 0x54) -> radial smear.
// The same happens on the PS2/in PCSX2, but at high internal resolution it just looks blurry.
// Scope option (bridge option 12, env TS2_SCOPE_KLAR as fallback): 0 = original, 1 = clear (default): the zoom feedback
// sprite blends with a fixed 8 % instead of the destination alpha (the original green tint stays), 2 = extra clear:
// 4 % and without the additive tint layers.
// The sprite stays because it also fills the picture edges that the zoomed scene does not cover.
// time (ms, steady clock) the scope's zoom feedback sprite was last seen: the mouse aiming in ts2_override
// uses it to notice "sniper scope is up although no zoom key is held"
std::atomic<long long> g_ps2xScopeMs{0};
std::atomic<bool> g_ps2xUplink{false};   // ts2_override.cpp: the player holds the Temporal Uplink (issue #12)
static bool ps2xScopeKlarFix(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out)
{
    // A frame copy is a direct-colour texture (CT32/CT24/CT16). Palette textures at an address that once was a render
    // target (impact smoke: 8-bit, TBP 0x33e0) are ordinary textures and must stay untouched (GitHub issue #3).
    static uint32_t psm = 0;
    static const int envFallback = [] { const char *e = std::getenv("TS2_SCOPE_KLAR"); return e && *e ? std::clamp(std::atoi(e), 0, 3) : 0; }();
    static uint32_t prim = 0, tbp = 0; static uint64_t alpha = 0;
    static bool anker = false; static uint16_t ax = 0, ay = 0;
    static uint32_t pakete = 0, naechste = 0; static int stufe = 1;
    if (++pakete >= naechste) { stufe = ps2xGsBridgeOption(12, envFallback); naechste = pakete + 256; }
    // 0 and 1 = original picture (only the scope is detected, for the mouse layer and the motion trail pass). The
    // "clear" mode (1) filled the picture edges with strips of an older frame: on 16:9 and wider screens they lay over
    // the picture as a shifted, doubled copy, and the scope was brighter than on the PS2 (comparison with the original
    // in PCSX2, 16 Nov). 2 = extra clear stays as an option.
    if (stufe == 1) stufe = 0;
    const bool nurErkennen = stufe <= 0;
    bool geaendert = false;
    uint32_t alphaOff = ~0u;   // offset of the ALPHA_1 write (A+D) in this packet
    // Feedback weight of the zoom sprite: Klar 8 %, Extra klar 4 % (original: destination alpha)
    const uint8_t fix = stufe >= 2 ? 0x05 : 0x0A;
    bool alphaGesetzt = false, brauchtVorsatz = false; uint64_t alphaOrig = 0;
    uint32_t eopTagOff = ~0u, eopEnde = size;
    // vertices of the feedback sprite (for the edge strips): offsets of UV and XYZ, A+D or packed
    struct Ecke { uint32_t uvOff, xyOff; bool uvAd, xyAd; }; Ecke ecken[2]; int nEcken = 0;
    uint32_t uvOff = ~0u; bool uvAd = false;
    auto kopie = [&]() { if (!geaendert) { out.assign(data, data + size); geaendert = true; } };
    auto vert = [&](uint32_t o, bool ad, uint16_t x, uint16_t y) {
        const uint32_t typ = prim & 7, a = static_cast<uint32_t>(alpha & 0xFF);
        const bool bild = (prim & 0x150) == 0x150 && (psm <= 2 && ps2xTexIstBild(tbp));
        if (bild && typ == 6 && a == 0x54 && stufe != 3)
        {
            g_ps2xScopeMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed);
            if (nurErkennen) { anker = false; return; }
            if (nEcken < 2 && uvOff != ~0u) ecken[nEcken++] = {uvOff, o, uvAd, ad};
            // zoom feedback sprite: keep it (it also fills the picture edges), but with a small fixed weight
            if (alphaOff != ~0u) { if (!alphaGesetzt) { kopie(); uint64_t v; std::memcpy(&v, out.data() + alphaOff, 8);
                v = (v & ~(0x30ull | (0xFFull << 32))) | 0x20ull | (static_cast<uint64_t>(fix) << 32); std::memcpy(out.data() + alphaOff, &v, 8); alphaGesetzt = true; }
                anker = false; return; }
            // ALPHA was set in an earlier packet: wrap this packet in its own ALPHA write (and restore it afterwards)
            if (!brauchtVorsatz) { brauchtVorsatz = true; alphaOrig = alpha; }
            anker = false; return;
        }
        // the additive layers are the green scope tint, not the blur: only "extra clear" removes them
        const bool weg = bild && ((stufe == 2 && typ == 4 && a == 0x48) || (typ == 6 && a == 0x54 && stufe >= 2));
        if (!weg) { anker = false; return; }
        if (!anker) { ax = x; ay = y; anker = true; return; }
        kopie();
        std::memcpy(out.data() + o, &ax, 2);
        std::memcpy(out.data() + o + (ad ? 2 : 4), &ay, 2);
    };
    uint32_t o = 0;
    while (o + 16 <= size)
    {
        const uint32_t tagOff = o;
        uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
        const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
        if ((lo >> 46) & 1) { prim = (lo >> 47) & 0x7FF; anker = false; }
        if (flg == 0 && nurErkennen && (prim & 7) != 6)
        {   // 16 Dec 2026 (profiler j4680: this pass was 5 % of the VU1 thread): in detect-only mode only sprites matter. A tag
            // of other primitives without TEX0 (0x6) and A+D (0xE) in its register list changes nothing here: skip its data
            bool zaehlt = false;
            for (uint32_t r = 0; r < nreg; ++r) { const uint32_t reg = (hi >> (4 * r)) & 0xF; zaehlt |= reg == 0x6 || reg == 0xE; }
            if (!zaehlt)
            {
                o += nloop * nreg * 16;
                if (o > size) return geaendert;
                if (lo & 0x8000) { eopTagOff = tagOff; eopEnde = std::min(o, size); break; }
                continue;
            }
        }
        if (flg == 0)
        {
            for (uint32_t i = 0; i < nloop; ++i)
                for (uint32_t r = 0; r < nreg; ++r, o += 16)
                {
                    if (o + 16 > size) return geaendert;
                    const uint32_t reg = (hi >> (4 * r)) & 0xF;
                    uint64_t v; std::memcpy(&v, data + o, 8);
                    if (reg == 0x6) { tbp = v & 0x3FFF; psm = (v >> 20) & 0x3F; }
                    else if (reg == 0x3) { uvOff = o; uvAd = false; }
                    else if (reg == 0x4 || reg == 0x5 || reg == 0xC || reg == 0xD)
                    { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + 4, 2); vert(o, false, x, y); }
                    else if (reg == 0xE)
                    {
                        const uint32_t ad = data[o + 8];
                        if (ad == 0x00) { prim = v & 0x7FF; anker = false; }
                        else if (ad == 0x06) { tbp = v & 0x3FFF; psm = (v >> 20) & 0x3F; }
                        else if (ad == 0x03) { uvOff = o; uvAd = true; }
                        else if (ad == 0x42) { alpha = v; alphaOff = o; }
                        else if (ad == 0x04 || ad == 0x05 || ad == 0x0C || ad == 0x0D)
                            vert(o, true, static_cast<uint16_t>(v & 0xFFFF), static_cast<uint16_t>((v >> 16) & 0xFFFF));
                    }
                }
        }
        else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
        else o += nloop * 16;
        if (lo & 0x8000) { eopTagOff = tagOff; eopEnde = std::min(o, size); break; }
    }
    if (brauchtVorsatz && eopTagOff != ~0u)
    {
        const uint64_t neu = (alphaOrig & ~(0x30ull | (0xFFull << 32))) | 0x20ull | (static_cast<uint64_t>(fix) << 32);
        auto adTag = [](std::vector<uint8_t> &v, uint64_t wert, bool eop) {
            const uint64_t tag = 1ull | (eop ? 0x8000ull : 0ull) | (1ull << 60), regs = 0xE;   // NLOOP 1, NREG 1, PACKED, A+D
            uint8_t q[32] = {}; std::memcpy(q, &tag, 8); std::memcpy(q + 8, &regs, 8); std::memcpy(q + 16, &wert, 8); q[24] = 0x42;
            v.insert(v.end(), q, q + 32); };
        std::vector<uint8_t> body = geaendert ? out : std::vector<uint8_t>(data, data + size);
        uint64_t tlo; std::memcpy(&tlo, body.data() + eopTagOff, 8); tlo &= ~0x8000ull; std::memcpy(body.data() + eopTagOff, &tlo, 8);
        std::vector<uint8_t> neuPaket; neuPaket.reserve(body.size() + 64);
        adTag(neuPaket, neu, false);
        neuPaket.insert(neuPaket.end(), body.begin(), body.begin() + eopEnde);
        adTag(neuPaket, alphaOrig, true);
        neuPaket.insert(neuPaket.end(), body.begin() + eopEnde, body.end());
        out.swap(neuPaket); geaendert = true;
    }
    // The zoomed scene leaves a thin border unrendered that the original feedback (zoomed copy at full weight) fills.
    // Add the original sprite again, but only over 48 px edge strips (full weight there, so no stale border).
    if (alphaGesetzt || brauchtVorsatz)
    {
        if (nEcken == 2 && eopTagOff != ~0u)
        {
            auto rd16 = [&](uint32_t off, int k) { uint16_t v; std::memcpy(&v, data + off + k, 2); return v; };
            auto xyK = [&](const Ecke &c, bool y) { return static_cast<float>(rd16(c.xyOff, y ? (c.xyAd ? 2 : 4) : 0)); };
            auto uvK = [&](const Ecke &c, bool vv) { uint32_t w; std::memcpy(&w, data + c.uvOff + (vv ? (c.uvAd ? 2 : 4) : 0), 4); return static_cast<float>(w & 0x3FFF); };
            const float X0 = xyK(ecken[0], false), X1 = xyK(ecken[1], false), Y0 = xyK(ecken[0], true), Y1 = xyK(ecken[1], true);
            const float U0 = uvK(ecken[0], false), U1 = uvK(ecken[1], false), V0 = uvK(ecken[0], true), V1 = uvK(ecken[1], true);
            const float S = 48.0f * 16.0f;
            if (X1 - X0 > 4 * S && Y1 - Y0 > 4 * S)
            {
                auto streifen = [&](float x0, float x1, float y0, float y1) {
                    std::vector<uint8_t> k(data, data + size);
                    uint64_t t; std::memcpy(&t, k.data() + eopTagOff, 8); t &= ~0x8000ull; std::memcpy(k.data() + eopTagOff, &t, 8);
                    const float xs[2] = {x0, x1}, ys[2] = {y0, y1};
                    for (int i = 0; i < 2; ++i)
                    {
                        const Ecke &c = ecken[i];
                        const uint16_t nx = static_cast<uint16_t>(xs[i] + 0.5f), ny = static_cast<uint16_t>(ys[i] + 0.5f);
                        std::memcpy(k.data() + c.xyOff, &nx, 2); std::memcpy(k.data() + c.xyOff + (c.xyAd ? 2 : 4), &ny, 2);
                        const float u = U0 + (xs[i] - X0) * (U1 - U0) / (X1 - X0), vv = V0 + (ys[i] - Y0) * (V1 - V0) / (Y1 - Y0);
                        uint32_t uw, vw; std::memcpy(&uw, k.data() + c.uvOff, 4); uw = (uw & ~0x3FFFu) | (static_cast<uint32_t>(u + 0.5f) & 0x3FFF); std::memcpy(k.data() + c.uvOff, &uw, 4);
                        const uint32_t vo = c.uvOff + (c.uvAd ? 2 : 4);
                        std::memcpy(&vw, k.data() + vo, 4); vw = (vw & ~0x3FFFu) | (static_cast<uint32_t>(vv + 0.5f) & 0x3FFF); std::memcpy(k.data() + vo, &vw, 4);
                    }
                    k.resize(eopEnde);
                    // the copy runs after the restore tag (original ALPHA) - clear the EOP of what came before
                    if (!out.empty()) { /* out ends with an EOP tag: find it via the restore tag we appended or the original */ }
                    return k; };
                // out currently ends with EOP (either the wrapped packet or the modified original): clear that EOP
                {
                    uint32_t q = 0, letzter = ~0u;
                    while (q + 16 <= out.size())
                    {
                        uint64_t lo, hi; std::memcpy(&lo, out.data() + q, 8); std::memcpy(&hi, out.data() + q + 8, 8);
                        const uint32_t nl = lo & 0x7FFF, fl = (lo >> 58) & 3; uint32_t nr = (lo >> 60) & 0xF; if (!nr) nr = 16;
                        if (lo & 0x8000) { letzter = q; }
                        q += 16 + (fl == 0 ? nl * nr * 16 : fl == 1 ? ((nl * nr + 1) / 2) * 16 : nl * 16);
                        if (lo & 0x8000) break;
                    }
                    if (letzter != ~0u) { uint64_t lo; std::memcpy(&lo, out.data() + letzter, 8); lo &= ~0x8000ull; std::memcpy(out.data() + letzter, &lo, 8); out.resize(std::min<size_t>(q, out.size())); }
                }
                const std::vector<uint8_t> teile[4] = {streifen(X1 - S, X1, Y0, Y1), streifen(X0, X1, Y0, Y0 + S), streifen(X0, X0 + S, Y0, Y1), streifen(X0, X1, Y1 - S, Y1)};
                for (const auto &t : teile) out.insert(out.end(), t.begin(), t.end());
                // EOP on the last tag of the last strip
                uint64_t lo; std::memcpy(&lo, out.data() + (out.size() - eopEnde) + eopTagOff, 8); lo |= 0x8000ull; std::memcpy(out.data() + (out.size() - eopEnde) + eopTagOff, &lo, 8);
            }
        }
    }
    return geaendert;
}

// HUD groups for TS2_HUD_RAND: combine the 2D packets of a frame into blocks (same rows, gap <= 20 px).
// In the next frame a packet only moves to the edge if its whole block was in the outer quarter - this keeps
// texts made of many single packets (mission messages) together while ammo/timers go to the edge.
struct Ps2xHudBox { float x0, x1, y0, y1; };
// Edge-anchored HUD blocks of the previous frame (narrow, centred in the left/right third): written by ps2xHudFix,
// read by the radar rule (TS2 arcade radar: ring, half ring, blips and backing panel must move to the edge together)
static std::vector<Ps2xHudBox> s_ps2xRandBloecke;
struct Ps2xRandMerk { Ps2xHudBox b; uint64_t bild; };
static std::vector<Ps2xRandMerk> s_ps2xRandMerk;   // edge blocks of the last 60 frames (see ps2xHudFix)
// game category from the game side (TS2 game setup +0x4C: 3 = Arcade, 4 = Story); -1 = unknown. The 3D radar exists only in
// Arcade matches (3 Dec: in Story the rule moved pieces of the PAL Siberia light shafts next to snow blocks: black chevrons).
std::atomic<int> g_ps2xSpielArt{-1};
// Top of the game picture in drawing coordinates: 0 on the USA disc, -32 on PAL (512 lines, the picture reaches 32 lines
// above the USA top; 4 Dec, PAL deathmatch radar at y -21..76 was taken for "outside the picture" and not moved with its
// blips). Set by the game override every VBlank.
std::atomic<int> g_ps2xBildOben{0};
static inline float ps2xBildO() { return static_cast<float>(g_ps2xBildOben.load(std::memory_order_relaxed)); }
// Packet belongs to an edge HUD block when its centre lies in the block (+-24 px) and it is not wider than 200 px. Full
// containment missed the radar ping ring: it grows past the block, was left unsqueezed and showed as a wide ellipse
// over the radar for a few frames (trailer check 30 Nov).
static inline bool ps2xImRandBlock(const Ps2xHudBox &g, float x0, float x1, float y0, float y1)
{
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    return x1 - x0 < 200.0f && y1 - y0 < 200.0f && cx >= g.x0 - 24.0f && cx <= g.x1 + 24.0f && cy >= g.y0 - 24.0f && cy <= g.y1 + 24.0f;
}
static void ps2xHudBloecke(std::vector<Ps2xHudBox> &b)
{
    auto beruehrt = [](const Ps2xHudBox &p, const Ps2xHudBox &q) {
        return p.y0 <= q.y1 + 2.0f && q.y0 <= p.y1 + 2.0f && p.x0 <= q.x1 + 20.0f && q.x0 <= p.x1 + 20.0f; };
    for (int durchgang = 0; durchgang < 2; ++durchgang)
        for (size_t i = 0; i < b.size(); ++i)
            for (size_t j = i + 1; j < b.size();)
                if (beruehrt(b[i], b[j]))
                {
                    b[i] = {std::min(b[i].x0, b[j].x0), std::max(b[i].x1, b[j].x1), std::min(b[i].y0, b[j].y0), std::max(b[i].y1, b[j].y1)};
                    b[j] = b.back(); b.pop_back(); j = i + 1;
                }
                else ++j;
}

// Mission text rows (3 Dec, stability run 16:9, Space Station "Collect the crystals ... COMPLETE"): the objective list
// draws a label left of the centre and its status right of it on the same row. Both are narrow and sit in the outer
// thirds, so the edge rule pulled them apart to the 16:9 edges. A narrow block that has a partner block on the same row
// on the other side of the centre, in the middle band of the picture (not the top/bottom HUD rows with rank, radar,
// timers, ammo), is a text row and keeps the 4:3 layout in the centre. TS2_HUD_PAAR=0 = old behaviour.
static bool ps2xHudPaarZeile(const std::vector<Ps2xHudBox> &v, const Ps2xHudBox &g)
{
    static const bool an = [] { const char *e = std::getenv("TS2_HUD_PAAR"); return !(e && *e == '0'); }();
    if (!an) return false;
    const float gy = (g.y0 + g.y1) * 0.5f, gc = (g.x0 + g.x1) * 0.5f;
    if (gy < 64.0f || gy > 384.0f) return false;
    for (const auto &o : v)
    {
        const float oc = (o.x0 + o.x1) * 0.5f;
        if ((oc - 320.0f) * (gc - 320.0f) >= 0.0f || o.x1 - o.x0 >= 400.0f) continue;
        const float ov = std::min(g.y1, o.y1) - std::max(g.y0, o.y0), mh = std::min(g.y1 - g.y0, o.y1 - o.y0);
        if (ov >= 0.5f * std::max(mh, 1.0f)) return true;
    }
    return false;
}

// Menu layout for TS2_MENU_RAND: the in-game grouping glues menus into one block (header tiles, boxes and texts
// all touch). Here two kinds are grouped separately: text lines (h < 32 px, merged only along the same line) and
// areas (box parts, pictures, header tiles: merged when touching). Each group gets an anchor: narrow (< 200 px) and
// centred in the left/right third -> that 16:9 edge, otherwise the centre. Text inside a box (area < 480 px wide)
// follows the box, so a box never loses its contents.
struct Ps2xMenuBlock { Ps2xHudBox b; float anker; };   // anker in 640 coordinates (64, 320, 576)
static float ps2xMenuAnker(const Ps2xHudBox &g)
{
    const float w = g.x1 - g.x0, c = (g.x0 + g.x1) * 0.5f;
    if (w < 200.0f && c < 235.0f) return 64.0f;
    if (w < 200.0f && c > 405.0f) return 576.0f;
    return 320.0f;
}
static bool ps2xMenuIstZeile(const Ps2xHudBox &k) { return (k.y1 - k.y0) < 32.0f; }
static void ps2xMenuBloecke(const std::vector<Ps2xHudBox> &roh, std::vector<Ps2xMenuBlock> &zeilen, std::vector<Ps2xMenuBlock> &flaechen)
{
    std::vector<Ps2xHudBox> z, f;
    for (const auto &k : roh) (ps2xMenuIstZeile(k) ? z : f).push_back(k);
    ps2xHudBloecke(f);   // areas: merge when touching
    // lines: merge only with vertical overlap >= half the smaller height and a gap <= 20 px
    auto gleicheZeile = [](const Ps2xHudBox &p, const Ps2xHudBox &q) {
        const float ov = std::min(p.y1, q.y1) - std::max(p.y0, q.y0), mh = std::min(p.y1 - p.y0, q.y1 - q.y0);
        return ov >= 0.5f * std::max(mh, 1.0f) && p.x0 <= q.x1 + 20.0f && q.x0 <= p.x1 + 20.0f; };
    for (int durchgang = 0; durchgang < 2; ++durchgang)
        for (size_t i = 0; i < z.size(); ++i)
            for (size_t j = i + 1; j < z.size();)
                if (gleicheZeile(z[i], z[j]))
                { z[i] = {std::min(z[i].x0, z[j].x0), std::max(z[i].x1, z[j].x1), std::min(z[i].y0, z[j].y0), std::max(z[i].y1, z[j].y1)}; z[j] = z.back(); z.pop_back(); j = i + 1; }
                else ++j;
    flaechen.clear(); zeilen.clear();
    // Areas only move as a whole picture/box (>= 60x60); thin frame parts (box borders, glow brackets) stay centred
    // (edge anchors for pictures tore level pictures away from their list rows - everything keeps the original 4:3
    //  composition in the centre, which is how the PS2 widescreen mode lays out its menus as well)
    for (const auto &g : f) flaechen.push_back({g, 320.0f});
    for (const auto &g : z)
    {
        // Text never gets an edge anchor of its own: glyph runs of one word can arrive as separate pieces and were torn
        // apart ("Ven  us Starr", "Selec  t"). Text stays centred and only follows a picture/box it sits in.
        float a = 320.0f;
        const float cx = (g.x0 + g.x1) * 0.5f, cy = (g.y0 + g.y1) * 0.5f;
        for (const auto &fl : flaechen)   // text inside a box follows the box
            if (fl.anker != 320.0f && fl.b.x1 - fl.b.x0 < 480.0f && g.x0 >= fl.b.x0 - 4.0f && g.x1 <= fl.b.x1 + 4.0f && cy >= fl.b.y0 && cy <= fl.b.y1) { a = fl.anker; break; }
        zeilen.push_back({g, a});
    }
    // Mirror pairs (left/right parts of a centred composition, e.g. a box while it opens) belong to the centre
    // (for text lines only short pieces such as frame corners - real texts may legitimately sit left and right)
    auto spiegel = [](std::vector<Ps2xMenuBlock> &v, const std::vector<Ps2xMenuBlock> &alle, float maxBreite) {
        for (auto &x : v)
        {
            if (x.anker == 320.0f || x.b.x1 - x.b.x0 > maxBreite) continue;
            for (const auto &y : alle)
            {
                if (&x == &y) continue;
                const float cx = (x.b.x0 + x.b.x1) * 0.5f, cy = (y.b.x0 + y.b.x1) * 0.5f, wx = x.b.x1 - x.b.x0, wy = y.b.x1 - y.b.x0;
                if (std::fabs(cx + cy - 640.0f) < 24.0f && std::fabs(x.b.y0 - y.b.y0) < 16.0f && std::fabs(x.b.y1 - y.b.y1) < 16.0f &&
                    std::fabs(wx - wy) <= 0.3f * std::max(wx, wy) + 4.0f) { x.anker = 320.0f; break; }
            }
        }
    };
    std::vector<Ps2xMenuBlock> alle(flaechen); alle.insert(alle.end(), zeilen.begin(), zeilen.end());
    spiegel(flaechen, alle, 1e9f); spiegel(zeilen, alle, 40.0f);
}

static uint64_t s_ps2xTest1 = 0;   // TEST_1 as last set by the game (depth test state across packets)
static uint64_t s_ps2xScissor1 = 0x01DF0000027Full;   // SCISSOR_1 as last set by the game (GS state across packets)
static uint64_t s_ps2xAlpha1Log = 0;   // ALPHA_1 (A+D 0x42), for the PS2X_HUDLOG3 research log only
// TS2_WARUM=from-to (research #51): every packet the HUD squeeze leaves alone, with the source line of the rule
#define PS2X_WARUM() do { static const std::pair<uint64_t, uint64_t> wb = [] { const char *e = std::getenv("TS2_WARUM"); if (!e) return std::pair<uint64_t, uint64_t>{1, 0};\
    const uint64_t a = std::strtoull(e, nullptr, 10); const char *m = std::strchr(e, '-'); return std::pair<uint64_t, uint64_t>{a, m ? std::strtoull(m + 1, nullptr, 10) : a}; }();\
    if (bild >= wb.first && bild <= wb.second) std::fprintf(stderr, "[warum] t=%llu line %d x %.0f-%.0f y %.0f-%.0f nV %u n3d %u prims %03x\n", (unsigned long long)bild, __LINE__,\
        (mn - ofx) / 16.0f, (mx - ofx) / 16.0f, (ymn - ofy) / 16.0f, (ymx - ofy) / 16.0f, nVert, n3d, primSeen); } while (0)
// a block counts as steady when every one of the last n frames had a block with the same left or right edge and the
// same top or bottom edge (within 4 px); counters that change their width keep one edge
static bool ps2xHudImBildPruefen() { static const bool v = [] { const char *e = std::getenv("TS2_HUD_IMBILD"); return !(e && *e == '0'); }(); return v; }
static bool ps2xHudStabil(const std::deque<std::vector<Ps2xHudBox>> &verlauf, const Ps2xHudBox &g, int n)
{
    if (n <= 0) return true;
    if (static_cast<int>(verlauf.size()) < n) return false;
    for (const auto &bild : verlauf)
    {
        bool da = false;
        for (const auto &h : bild)
            if ((std::fabs(h.x0 - g.x0) <= 4.0f || std::fabs(h.x1 - g.x1) <= 4.0f) && (std::fabs(h.y0 - g.y0) <= 4.0f || std::fabs(h.y1 - g.y1) <= 4.0f)) { da = true; break; }
        if (!da) return false;
    }
    return true;
}
static bool ps2xHudFix(const uint8_t *data, uint32_t size, std::vector<uint8_t> &out, uint64_t bild)
{
    const uint64_t scStart = s_ps2xScissor1;   // state at the start of this packet
    static const bool on = [] { const char *w = std::getenv("TS2_WIDESCREEN"); const char *h = std::getenv("TS2_HUD43");
                                return w && *w == '1' && !(h && *h == '0'); }();
    if (!on) return false;
    static int32_t ofx = 1728 * 16;   // XYOFFSET_1.OFX (12.4), tracked from A+D writes
    static int32_t ofy = 1824 * 16;   // XYOFFSET_1.OFY
    uint32_t curU = 0, curV = 0;      // last UV value (10.4) before the vertex
    // Walk: callback per XYZ field (offset of the 16-bit X) with the current FST state
    uint32_t curPrim = 0, primWrites = 0;
    static uint32_t curTbp = ~0u;   // TEX0_1.TBP0 (stays valid across packets)
    // PRMODECONT.AC = 0: TME/FST come from PRMODE instead of PRIM (stays valid across packets)
    static uint32_t prmodeAc = 1, prmode = 0;
    auto tme = [&]() { return ((prmodeAc ? curPrim : prmode) & 0x10) != 0; };
    auto untexSprite = [&]() { return (curPrim & 7) == 6 && !tme(); };
    static const bool mapEditFix = [] { const char *e = std::getenv("TS2_MAPEDIT_FIX"); return !(e && *e == '0'); }();
    const uint64_t mapEdT = g_ps2xMapEditorTick.load(std::memory_order_relaxed), nowT = g_ps2xInputTick.load(std::memory_order_relaxed);
    const bool imEditor = mapEditFix && nowT >= mapEdT && ps2xZeichenFrisch(mapEdT, nowT);
    // Untextured lines/triangles (not SPRITEs) were taken for 3D and kept their stretched 16:9 place, while the text next to
    // them was squeezed to 4:3: the highlight bar in the pause menu inventory stuck out to the left (sweep 24 Nov), the
    // MapMaker grid sat beside cursor and tiles. In the editor all of them are 2D; elsewhere those at the HUD depth (0 or
    // 0xFFFFFFFF, the 3D world never draws there). TS2_FLACH2D=0 = only the editor rule.
    static const bool flach2d = [] { const char *e = std::getenv("TS2_FLACH2D"); return !(e && *e == '0'); }();
    auto flach = [&](uint32_t o, bool ad) {
        if (tme()) return false;
        if (imEditor) return true;
        if (!flach2d) return false;
        uint32_t z = 0; if (ad) std::memcpy(&z, data + o + 4, 4); else std::memcpy(&z, data + o + 8, 4);
        return z == 0u || z == 0xFFFFFFFFu;
    };
    std::vector<uint32_t> scissorOffs; uint32_t eopTagOff = ~0u, eopEnde = size;   // SCISSOR_1/2 (A+D) in the packet, last GIFtag
    // 3 Dec (toaster, profile Neo Tokyo 16:9: this function was 2.9 % of all CPU): in the statistics pass a PACKED tag
    // without A+D whose primitive is textured STQ 3D (TME on, FST off) only counts its vertices as 3D - every vertex takes
    // the "!fst -> ++n3d" branch. Such a tag is counted in one step; TEX0/UV keep the value of their last write in the
    // tag, exactly as the register loop would leave them. TS2_HUD_SCHNELL=0 = always the register loop.
    static const bool hudSchnell = [] { const char *e = std::getenv("TS2_HUD_SCHNELL"); return !(e && *e == '0'); }();
    bool statistikLauf = false; uint32_t n3dSchnell = 0;
    bool lichtMarke = false;   // 23 Dec 2026 (p51): a light sprite, marked by ts2_override.cpp in the unused words of its UV quadword
    auto walk = [&](auto &&onXyz) {
        uint32_t o = 0; bool fst = false;
        scissorOffs.clear();
        while (o + 16 <= size)
        {
            const uint32_t tagOff = o;
            uint64_t lo, hi; std::memcpy(&lo, data + o, 8); std::memcpy(&hi, data + o + 8, 8); o += 16;
            const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3; uint32_t nreg = (lo >> 60) & 0xF; if (!nreg) nreg = 16;
            if ((lo >> 46) & 1) { curPrim = (lo >> 47) & 0x7FF; fst = (curPrim >> 8) & 1; ++primWrites; }
            if (flg == 0 && statistikLauf && hudSchnell && nloop && !fst && tme() && o + static_cast<uint64_t>(nloop) * nreg * 16u <= size)
            {
                uint32_t nXyz = 0; int lastUv = -1, lastTex = -1; bool ad = false;
                for (uint32_t r = 0; r < nreg; ++r)
                {
                    const uint32_t reg = (hi >> (4 * r)) & 0xF;
                    if (reg == 0xE) { ad = true; break; }
                    if (reg == 0x4 || reg == 0x5 || reg == 0xC || reg == 0xD) ++nXyz;
                    else if (reg == 0x3) lastUv = static_cast<int>(r);
                    else if (reg == 0x6) lastTex = static_cast<int>(r);
                }
                if (!ad)
                {
                    const uint32_t letzte = o + (nloop - 1u) * nreg * 16u;
                    if (lastTex >= 0) { uint64_t t; std::memcpy(&t, data + letzte + lastTex * 16u, 8); curTbp = t & 0x3FFF; }
                    if (lastUv >= 0) { uint64_t u; std::memcpy(&u, data + letzte + lastUv * 16u, 8); curU = u & 0x3FFF; curV = (u >> 32) & 0x3FFF; }
                    n3dSchnell += nloop * nXyz;
                    o += nloop * nreg * 16u;
                    if (lo & 0x8000) { eopTagOff = tagOff; eopEnde = std::min(o, size); break; }
                    continue;
                }
            }
            if (flg == 0)
            {
                for (uint32_t i = 0; i < nloop; ++i)
                    for (uint32_t r = 0; r < nreg; ++r, o += 16)
                    {
                        if (o + 16 > size) return;
                        const uint32_t reg = (hi >> (4 * r)) & 0xF;
                        if (reg == 0x6) { uint64_t t; std::memcpy(&t, data + o, 8); curTbp = t & 0x3FFF; }
                        else if (reg == 0x3) { uint64_t u; std::memcpy(&u, data + o, 8); curU = u & 0x3FFF; curV = (u >> 32) & 0x3FFF; uint32_t mk; std::memcpy(&mk, data + o + 8, 4); if (mk == 0x574F4C47u) lichtMarke = true; }
                        else if (reg == 0x4 || reg == 0x5 || reg == 0xC || reg == 0xD) onXyz(o, fst || untexSprite() || flach(o, false), false);
                        else if (reg == 0xE)
                        {
                            uint64_t dlo; std::memcpy(&dlo, data + o, 8); const uint32_t ad = data[o + 8];
                            if (ad == 0x00) { curPrim = dlo & 0x7FF; fst = (dlo >> 8) & 1; ++primWrites; }
                            else if (ad == 0x18) { ofx = static_cast<int32_t>(dlo & 0xFFFF); ofy = static_cast<int32_t>((dlo >> 32) & 0xFFFF); }
                            else if (ad == 0x03) { curU = dlo & 0x3FFF; curV = (dlo >> 16) & 0x3FFF; }
                            else if (ad == 0x06) curTbp = dlo & 0x3FFF;
                            else if (ad == 0x47) s_ps2xTest1 = dlo;
                            else if (ad == 0x42) s_ps2xAlpha1Log = dlo;
                            else if (ad == 0x1A) prmodeAc = dlo & 1;
                            else if (ad == 0x1B) prmode = dlo & 0x7FF;
                            else if (ad == 0x40 || ad == 0x41) { scissorOffs.push_back(o); if (ad == 0x40) std::memcpy(&s_ps2xScissor1, data + o, 8); }
                            else if (ad == 0x04 || ad == 0x05 || ad == 0x0C || ad == 0x0D) onXyz(o, fst || untexSprite() || flach(o, true), true);
                        }
                    }
            }
            else if (flg == 1) o += ((nloop * nreg + 1) / 2) * 16;
            else o += nloop * 16;
            if (lo & 0x8000) { eopTagOff = tagOff; eopEnde = std::min(o, size); break; }
        }
    };
    int32_t mn = INT32_MAX, mx = INT32_MIN, ymn = INT32_MAX, ymx = INT32_MIN;
    // Strip copy: SPRITE whose texture is mapped 1:1 (or 1:2) onto the screen and is >= 64 px high
    // (screen copy in side strips, e.g. blur in split screen; the strip U starts at 0 for each strip).
    uint32_t sprPrimW = ~0u, sprPar = 0, nSprKopie = 0, nSpr = 0, nScope = 0; int32_t px0 = 0, py0 = 0; uint32_t pu0 = 0, pv0 = 0;
    uint32_t nKopieBild = 0;   // vertices whose texture really is a picture buffer
    uint32_t nVert = 0, nKopie = 0, uMin = 0xFFFF, uMax = 0, vMin = 0xFFFF, vMax = 0, primSeen = 0;
    // 2D vertices: FST primitives and untextured SPRITEs (crosshair, health bars, scope darkening)
    uint32_t nUntexSpr = 0;   // Eckpunkte untexturierter SPRITEs
    uint32_t n3d = 0;   // 3D vertices (STQ, not SPRITE): the game scene is running
    // World effects drawn as 2D sprites (impact smoke, explosions, fire, water spray, sparks): the game projects them
    // itself and tests them against the depth buffer (ZTST >= GEQUAL). HUD and menus are drawn with ZTST ALWAYS.
    // Such packets must keep their place - squeezed like the HUD they slid towards the screen centre, the further
    // from the centre the more (smoke and fountain water "moved" while walking, issue #3 follow-up).
    uint32_t nTief = 0; uint32_t zMin = ~0u, zMax = 0;
    statistikLauf = true;
    walk([&](uint32_t o, bool fst, bool ad) {
        if (!fst) { ++n3d; return; } uint16_t x, y; std::memcpy(&x, data + o, 2);
        { uint32_t z = 0; if (ad) std::memcpy(&z, data + o + 4, 4); else std::memcpy(&z, data + o + 8, 4); zMin = std::min(zMin, z); zMax = std::max(zMax, z); }
        std::memcpy(&y, data + o + (ad ? 2 : 4), 2);   // Y: A+D-Registerwert Bits 16..31, gepackt Bits 32..47
        mn = std::min<int32_t>(mn, x); mx = std::max<int32_t>(mx, x); ymn = std::min<int32_t>(ymn, y); ymx = std::max<int32_t>(ymx, y);
        // Frame copy? Texture coordinate = screen coordinate (1:1 or half resolution for effect buffers)
        const int32_t sx = static_cast<int32_t>(x) - ofx, sy = static_cast<int32_t>(y) - ofy;
        const bool kopie = tme() && ((std::abs(static_cast<int32_t>(curU) - sx) <= 48 && std::abs(static_cast<int32_t>(curV) - sy) <= 48) ||
                           (std::abs(static_cast<int32_t>(curU) * 2 - sx) <= 64 && std::abs(static_cast<int32_t>(curV) * 2 - sy) <= 64));
        if ((curPrim & 7) == 6)
        {
            if (sprPrimW != primWrites) { sprPrimW = primWrites; sprPar = 0; }
            if (sprPar == 0) { px0 = x; py0 = y; pu0 = curU; pv0 = curV; sprPar = 1; }
            else
            {
                sprPar = 0; ++nSpr;
                const int32_t dx = std::abs(static_cast<int32_t>(x) - px0), dy = std::abs(static_cast<int32_t>(y) - py0);
                const int32_t du = std::abs(static_cast<int32_t>(curU) - static_cast<int32_t>(pu0)), dv = std::abs(static_cast<int32_t>(curV) - static_cast<int32_t>(pv0));
                const bool eins = std::abs(du - dx) <= 32 && std::abs(dv - dy) <= 32, halb = std::abs(du * 2 - dx) <= 48 && std::abs(dv * 2 - dy) <= 48;
                if (dy >= 64 * 16 && (eins || halb)) ++nSprKopie;
                // Scope darkening: untextured rectangle from the left screen edge inwards (>= 48 wide, >= 100 high,
                // not up to the right edge like a full-screen flash) -> the HUD belongs to the scope, not to the edge
                const int32_t xa = (std::min<int32_t>(x, px0) - ofx) / 16, xb = (std::max<int32_t>(x, px0) - ofx) / 16;
                if (untexSprite() && xa <= 65 && xb < 560 && dx >= 48 * 16 && dy >= 100 * 16) ++nScope;
            }
        }
        if (untexSprite()) ++nUntexSpr;
        if (((s_ps2xTest1 >> 16) & 1) && ((s_ps2xTest1 >> 17) & 3) >= 2) ++nTief;
        ++nVert; if (kopie || (tme() && ps2xTexIstBild(curTbp))) ++nKopie;   // TBP only counts with TME (untextured scope frames)
        if (tme() && ps2xTexIstBild(curTbp)) ++nKopieBild;
        primSeen |= 1u << (curPrim & 7) | ((curPrim & 0x40) ? 0x100u : 0u) | (tme() ? 0x200u : 0u);
        uMin = std::min(uMin, curU); uMax = std::max(uMax, curU); vMin = std::min(vMin, curV); vMax = std::max(vMax, curV); });
    statistikLauf = false; n3d += n3dSchnell;
    static std::atomic<int64_t> last3dMs{0}; static std::atomic<uint64_t> last3dFlip{0};
    if (n3d >= 24) { last3dMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed); last3dFlip.store(g_ps2xBildwechsel.load(std::memory_order_relaxed), std::memory_order_relaxed); }
    // Pause menu titles (issue #16): "OPTIONS", "INVENTORY", "STATUS" are 3D text (STQ, already right in widescreen)
    // with single letters drawn as 2D (FST). Squeezed, such a letter slid onto its neighbour. So while paused the
    // boxes of small textured STQ packets are noted, and a 2D glyph lying inside one keeps its place.
    // Experiment (17 Nov): made it worse (more letters overlapped), so off by default; TS2_PAUSE_TITEL=1 turns it on.
    extern std::atomic<int> g_ps2xSpielPause;
    static const bool titelFix = [] { const char *e = std::getenv("TS2_PAUSE_TITEL"); return e && *e == '1'; }();
    const bool pausiert = titelFix && g_ps2xSpielPause.load(std::memory_order_relaxed) != 0;
    static std::vector<Ps2xHudBox> stqJetzt, stqVorher; static uint64_t stqBild = ~0ull;
    if (pausiert && bild != stqBild) { stqVorher.swap(stqJetzt); stqJetzt.clear(); stqBild = bild; }
    if (mn > mx && pausiert && n3d && n3d < 96 && (primSeen & 0x200u) == 0u && stqJetzt.size() < 64)
    {
        int32_t a = INT32_MAX, b = INT32_MIN, c = INT32_MAX, d = INT32_MIN; bool tex = false;
        walk([&](uint32_t o, bool, bool ad) { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
            a = std::min<int32_t>(a, x); b = std::max<int32_t>(b, x); c = std::min<int32_t>(c, y); d = std::max<int32_t>(d, y); tex = tex || tme(); });
        if (tex && a <= b) stqJetzt.push_back({(a - ofx) / 16.0f, (b - ofx) / 16.0f, (c - ofy) / 16.0f, (d - ofy) / 16.0f});
    }
    if (mn <= mx && pausiert && nVert <= 8 && (ymx - ymn) / 16 < 40)
    {
        const float x0 = (mn - ofx) / 16.0f, x1 = (mx - ofx) / 16.0f, y0 = (ymn - ofy) / 16.0f, y1 = (ymx - ofy) / 16.0f;
        for (const auto *v : {&stqJetzt, &stqVorher})
            for (const auto &q : *v)
                if (q.x1 - q.x0 < 400.0f && x0 >= q.x0 - 24.0f && x1 <= q.x1 + 24.0f && y0 >= q.y0 - 4.0f && y1 <= q.y1 + 4.0f) return false;
    }
    // Issue #43 (2 Dec): the uplink minigames (Anaconda, RetroRacer, AstroLander) are a pure 2D screen. They run in a
    // loop of their own (the level tick and the main frame update stop, j2649), so the per-element menu rules split the
    // screen up in 16:9: frame lines were squeezed, text kept its 4:3 width and ran over the frame, single letters slid.
    // The game's minigame frame function (0x329E98, PAL 0x32A490, found by call counts j2652) hands its input tick over
    // (g_ps2xMinispielTick); while it runs, every packet is squeezed as a whole around the picture centre, so the
    // screen keeps its 4:3 layout like the original. TS2_MINI_BILD=0 = old behaviour.
    {
        static const bool miniBild = [] { const char *e = std::getenv("TS2_MINI_BILD"); return !(e && *e == '0'); }();
        static float s_miniScMitte = 320.0f;   // picture centre in SCISSOR units, taken from the minigame's clear
        const uint64_t miT = g_ps2xMinispielTick.load(std::memory_order_relaxed);
        if (miniBild && nowT >= miT && ps2xZeichenFrisch(miT, nowT) && nVert + n3d > 0u)
        {
            // Frame copies (the Hall of Fame fades over the last picture) carry content that is already squeezed:
            // squeezed again they showed every line twice and the old level picture at the sides. They stay 1:1.
            {   // TS2_MINI_LOG=n (from tick TS2_MINI_LOG_AB): minigame packets (research #43)
                static long rm = [] { const char *e = std::getenv("TS2_MINI_LOG"); return e ? std::atol(e) : 0L; }();
                static const uint64_t abm = [] { const char *e = std::getenv("TS2_MINI_LOG_AB"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
                if (rm > 0 && bild >= abm) { --rm; std::fprintf(stderr, "[MINI] t=%llu nV=%u n3d=%u kopie=%u/%u x %.0f-%.0f y %.0f-%.0f prims %03x tbp %x sc %u-%u ofx %d nsc %zu\n",
                    (unsigned long long)bild, nVert, n3d, nKopie, nKopieBild, (mn - ofx) / 16.0f, (mx - ofx) / 16.0f, (ymn - ofy) / 16.0f, (ymx - ofy) / 16.0f, primSeen, (unsigned)curTbp,
                    (unsigned)(scStart & 0x7FF), (unsigned)((scStart >> 16) & 0x7FF), (int)ofx / 16, scissorOffs.size()); }
            }
            if (nKopie && nKopie * 4 >= nVert * 3) return false;
            // The minigame clears its screen with one untextured sprite over the 4:3 area (64-577 x 0-449, j2655).
            // Squeezed, the 16:9 sides were never cleared and the last level picture stayed there; so that sprite
            // is widened to the whole picture instead (black sides, like the black border of the original).
            if (mn <= mx && nVert <= 4u && n3d == 0u && (primSeen & 0x2FFu) == 0x40u && (mx - mn) / 16 >= 500 && (ymx - ymn) / 16 >= 440)
            {
                // its clipping rectangle is the whole picture: its middle is the picture centre in SCISSOR units
                // (the minigames draw into a 512 wide buffer: scissor 0-511, centre 256, j2659)
                s_miniScMitte = (static_cast<float>(scStart & 0x7FF) + static_cast<float>((scStart >> 16) & 0x7FF) + 1.0f) * 0.5f;
                out.assign(data, data + size);
                const uint16_t xl = static_cast<uint16_t>(ofx), xr = static_cast<uint16_t>(std::min<int32_t>(ofx + 640 * 16, 65535));
                walk([&](uint32_t o, bool, bool) { uint16_t x; std::memcpy(&x, data + o, 2);
                    const uint16_t v = static_cast<int32_t>(x) * 2 < mn + mx ? xl : xr; std::memcpy(out.data() + o, &v, 2); });
                return true;
            }
            const float ancM = static_cast<float>(ofx) + 320.0f * 16.0f;
            const float fM = std::clamp(g_ps2xHudFaktor.load(std::memory_order_relaxed), 0.3f, 1.0f);
            out.assign(data, data + size);
            walk([&](uint32_t o, bool, bool) { uint16_t x; std::memcpy(&x, data + o, 2);
                const uint16_t v = static_cast<uint16_t>(std::clamp(ancM + (static_cast<float>(x) - ancM) * fM, 0.0f, 65535.0f) + 0.5f); std::memcpy(out.data() + o, &v, 2); });
            // The clipping rectangle (SCISSOR_1) goes with the picture: AstroLander's terrain is wider than its frame
            // and was cut at the 4:3 frame by the game; with an unsqueezed rectangle it ran out into the 16:9 sides.
            // Same scheme as the HUD squeeze below: state valid for this packet prepended, own writes squeezed,
            // the game's value restored after the packet.
            if (eopTagOff != ~0u && fM < 0.999f)
            {
                auto quetsche = [&](uint64_t v) {
                    const float x0 = static_cast<float>(v & 0x7FF), x1 = static_cast<float>((v >> 16) & 0x7FF);
                    const float n0 = std::floor(s_miniScMitte + (x0 - s_miniScMitte) * fM), n1 = std::ceil(s_miniScMitte + (x1 - s_miniScMitte) * fM);
                    return (v & ~0x07FF07FFull) | (static_cast<uint64_t>(std::clamp(n0, 0.0f, 2047.0f)) & 0x7FF) |
                           ((static_cast<uint64_t>(std::clamp(n1, 0.0f, 2047.0f)) & 0x7FF) << 16); };
                uint64_t letzterOrig = scStart; bool aenderung = false;
                for (uint32_t so : scissorOffs)
                {
                    if (data[so + 8] != 0x40) continue;
                    uint64_t v; std::memcpy(&v, data + so, 8); letzterOrig = v;
                    const uint64_t q = quetsche(v); if (q != v) { std::memcpy(out.data() + so, &q, 8); aenderung = true; }
                }
                uint32_t versatz = 0;
                const uint64_t qStart = quetsche(scStart);
                if (qStart != scStart && (scissorOffs.empty() || scissorOffs.front() > 16u))
                {
                    std::vector<uint8_t> vor(32, 0);
                    const uint64_t tag = 1ull | (1ull << 60), regs = 0xE;   // NLOOP=1, no EOP, NREG=1, PACKED, REG A+D
                    std::memcpy(vor.data(), &tag, 8); std::memcpy(vor.data() + 8, &regs, 8);
                    std::memcpy(vor.data() + 16, &qStart, 8); vor[24] = 0x40;
                    out.insert(out.begin(), vor.begin(), vor.end());
                    versatz = 32; aenderung = true;
                }
                if (aenderung)
                {
                    uint64_t tlo; std::memcpy(&tlo, out.data() + eopTagOff + versatz, 8); tlo &= ~0x8000ull; std::memcpy(out.data() + eopTagOff + versatz, &tlo, 8);
                    std::vector<uint8_t> ein(32, 0);
                    const uint64_t tag = 1ull | 0x8000ull | (1ull << 60), regs = 0xE;   // EOP
                    std::memcpy(ein.data(), &tag, 8); std::memcpy(ein.data() + 8, &regs, 8);
                    std::memcpy(ein.data() + 16, &letzterOrig, 8); ein[24] = 0x40;
                    out.insert(out.begin() + eopEnde + versatz, ein.begin(), ein.end());
                }
            }
            return true;
        }
    }
    if (mn > mx)
    {
        static const bool radarFix3d = [] { const char *e = std::getenv("TS2_RADAR_FIX"); return !(e && *e == '0'); }();
        if (radarFix3d && (!s_ps2xRandBloecke.empty() || !s_ps2xRandMerk.empty()) && n3d && n3d < 96 && ((s_ps2xTest1 >> 17) & 3) == 1)   // ZTST ALWAYS: HUD, not world
        {
            int32_t a = INT32_MAX, b = INT32_MIN, c = INT32_MAX, d = INT32_MIN;
            walk([&](uint32_t o, bool, bool ad) { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                a = std::min<int32_t>(a, x); b = std::max<int32_t>(b, x); c = std::min<int32_t>(c, y); d = std::max<int32_t>(d, y); });
            float x0 = (a - static_cast<float>(ofx)) / 16.0f, x1 = (b - static_cast<float>(ofx)) / 16.0f, y0 = (c - static_cast<float>(ofy)) / 16.0f, y1 = (d - static_cast<float>(ofy)) / 16.0f;
            const Ps2xHudBox *blk = nullptr;
            // 3 Dec (black spikes in the PAL sky): the sky dome is drawn without a depth test as well; a piece of it that touched
            // an edge block (screen-space snow) was squeezed towards the edge, a corner far outside the picture came in as a
            // long black spike. Radar parts are small and lie inside the picture. TS2_RADAR_STRENG=0 = old rule.
            static const bool streng = [] { const char *e = std::getenv("TS2_RADAR_STRENG"); return !(e && *e == '0'); }();
            bool radarForm = !streng || (x1 - x0 <= 200.0f && y1 - y0 <= 200.0f && x0 >= -8.0f && x1 <= 648.0f && y0 >= ps2xBildO() - 8.0f && y1 <= 520.0f);
            // 18 Dec 2026 (#61, black wedges in the 16:9 sky next to rank and radar, reproduced with the free camera over Mexican
            // Mission, j4921/j4922): sky and floor pieces drawn without a depth test were still taken for radar parts when they
            // lay near the rank, radar or ammo block, and were squeezed towards the edge. Every one of them was cut at the picture
            // edge by the game (x 64 or 576, y 0 or 448 in these coordinates); the radar's own parts never touch the edge.
            // TS2_RADAR_RAND=0 = old rule.
            static const bool randAus = [] { const char *e = std::getenv("TS2_RADAR_RAND"); return !(e && *e == '0'); }();
            if (randAus && (x0 <= 65.0f || x1 >= 575.0f || y0 <= ps2xBildO() + 1.0f || y1 >= 447.0f - ps2xBildO()))
            {
                // 19 Dec 2026 research (radar pulse ring oval and off the radar, also at FOV 60): which radar-near packets this
                // edge rule turns away, with their box (TS2_RADARLOG_REJ=n lines)
                static long rej = [] { const char *e = std::getenv("TS2_RADARLOG_REJ"); return e ? std::atol(e) : 0L; }();
                if (rej > 0 && radarForm)
                    for (const auto &g : s_ps2xRandBloecke)
                        if (ps2xImRandBlock(g, x0, x1, y0, y1)) { --rej; std::fprintf(stderr, "[RADAR-REJ] t=%llu x %.1f-%.1f y %.1f-%.1f n %u tbp %x block %.0f-%.0f/%.0f-%.0f\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed), x0, x1, y0, y1, n3d, curTbp, g.x0, g.x1, g.y0, g.y1); break; }
                radarForm = false;   // bottom: 448 USA, 480 PAL (top -32)
            }
            // 19 Dec 2026 (radar pulse ring off centre and oval at FOV 110): the 3D radar parts are projected with the camera's
            // field of view. Above 60 they are scaled back about the picture centre by tan(fov/2) / tan(30) (ts2_override.cpp),
            // so they land where and as big as at the original 60, before the block test. Research only: TS2_RADAR_FOV=1.
            static const bool radarFov = [] { const char *e = std::getenv("TS2_RADAR_FOV"); return e && *e == '1'; }();   // j5018: off by default, at FOV 110 it pushed the 3D HUD parts near the ammo out of their block (1264 -> 114 moved)
            const float kF = radarFov ? std::clamp(g_ps2xFovSkal.load(std::memory_order_relaxed), 1.0f, 4.0f) : 1.0f;
            const float cyP = 224.0f;
            if (kF > 1.001f) { x0 = 320.0f + (x0 - 320.0f) * kF; x1 = 320.0f + (x1 - 320.0f) * kF; y0 = cyP + (y0 - cyP) * kF; y1 = cyP + (y1 - cyP) * kF; }
            const int art = g_ps2xSpielArt.load(std::memory_order_relaxed);
            if (radarForm && art != 4) for (const auto &g : s_ps2xRandBloecke) if (ps2xImRandBlock(g, x0, x1, y0, y1)) { blk = &g; break; }
            if (!blk && radarForm && art != 4) for (const auto &m : s_ps2xRandMerk) if (ps2xImRandBlock(m.b, x0, x1, y0, y1)) { blk = &m.b; break; }
            if (blk)
            {
                const float L3 = static_cast<float>(ofx), gc = (blk->x0 + blk->x1) * 0.5f;
                const float anc = L3 + (gc < 320.0f ? 64.0f : 576.0f) * 16.0f;
                const float f3 = std::clamp(g_ps2xHudFaktor.load(std::memory_order_relaxed), 0.3f, 1.0f);
                out.assign(data, data + size);
                const float cxG = static_cast<float>(ofx) + 320.0f * 16.0f, cyG = static_cast<float>(ofy) + cyP * 16.0f;
                walk([&](uint32_t o, bool, bool ad) { uint16_t x; std::memcpy(&x, data + o, 2);
                    float xf = static_cast<float>(x);
                    if (kF > 1.001f)
                    {   // FOV scale back (see above), y too
                        xf = cxG + (xf - cxG) * kF;
                        const uint32_t oy = o + (ad ? 2u : 4u); uint16_t y; std::memcpy(&y, data + oy, 2);
                        const uint16_t vy = static_cast<uint16_t>(std::clamp(cyG + (static_cast<float>(y) - cyG) * kF, 0.0f, 65535.0f) + 0.5f); std::memcpy(out.data() + oy, &vy, 2);
                    }
                    const uint16_t v = static_cast<uint16_t>(std::clamp(anc + (xf - anc) * f3, 0.0f, 65535.0f) + 0.5f); std::memcpy(out.data() + o, &v, 2); });
                static long lg = [] { const char *e = std::getenv("TS2_RADARLOG"); return e ? std::atol(e) : 0L; }();
                if (lg > 0) { --lg; std::fprintf(stderr, "[RADAR] t=%llu 3d packet x %.0f-%.0f y %.0f-%.0f n %u tbp %x moved with block %.0f-%.0f/%.0f-%.0f\n", (unsigned long long)g_ps2xInputTick.load(std::memory_order_relaxed), x0, x1, y0, y1, n3d, curTbp, blk->x0, blk->x1, blk->y0, blk->y1); }
                return true;
            }
        }
        // TS2_HUD4_TICK=tick (2 Dec, issue #51): every packet without FST vertices of one input tick, with box and test/alpha
        {
            static const long long t4 = [] { const char *e = std::getenv("TS2_HUD4_TICK"); return e ? std::atoll(e) : -1LL; }();
            if (t4 >= 0 && static_cast<long long>(g_ps2xInputTick.load(std::memory_order_relaxed)) == t4)
            {
                int32_t a = INT32_MAX, b = INT32_MIN, c = INT32_MAX, d = INT32_MIN; uint32_t n = 0, pr = 0;
                walk([&](uint32_t o, bool, bool ad) { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                    a = std::min<int32_t>(a, x); b = std::max<int32_t>(b, x); c = std::min<int32_t>(c, y); d = std::max<int32_t>(d, y); ++n; pr |= 1u << (curPrim & 7) | ((curPrim & 0x10) ? 0x200u : 0u); });
                if (n) std::fprintf(stderr, "[HUD4T] x %.0f-%.0f y %.0f-%.0f n %u prims %03x tbp %04x n3d %u\n", (a - ofx) / 16.0, (b - ofx) / 16.0, (c - ofy) / 16.0, (d - ofy) / 16.0, n, pr, curTbp, n3d);
            }
        }
        // PS2X_HUDLOG4=n (ab PS2X_HUDLOG4_AB s): Pakete ohne FST-Eckpunkte (Linien, STQ-Sprites) protokollieren
        static long rest4 = [] { const char *e = std::getenv("PS2X_HUDLOG4"); return e ? std::atol(e) : 0L; }();
        if (rest4 > 0)
        {
            static const int64_t ab4 = [] { const char *e = std::getenv("PS2X_HUDLOG4_AB"); return e ? std::atoll(e) * 1000LL : 0LL; }();
            static const int64_t t04 = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            const int64_t j4 = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            if (j4 - t04 >= ab4)
            {
                int32_t a = INT32_MAX, b = INT32_MIN, c = INT32_MAX, d = INT32_MIN; uint32_t n = 0, pr = 0;
                walk([&](uint32_t o, bool, bool ad) { uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
                    a = std::min<int32_t>(a, x); b = std::max<int32_t>(b, x); c = std::min<int32_t>(c, y); d = std::max<int32_t>(d, y); ++n; pr |= 1u << (curPrim & 7) | ((curPrim & 0x10) ? 0x200u : 0u); });
                if (n && n < 64) { --rest4; std::fprintf(stderr, "[HUD4] t %lld x %.0f-%.0f y %.0f-%.0f n %u prims %03x\n", (long long)(j4 - t04),
                    (a - ofx) / 16.0, (b - ofx) / 16.0, (c - ofy) / 16.0, (d - ofy) / 16.0, n, pr); }
            }
        }
        { PS2X_WARUM(); return false; }
    }
    {
        static const long logStart = [] { const char *e = std::getenv("PS2X_HUDLOG"); return e ? std::atol(e) : -1L; }();
        static long calls = 0; ++calls;
        if (logStart >= 0 && calls >= logStart && calls < logStart + 300)
            std::fprintf(stderr, "[HUD] #%ld x %.0f-%.0f y %.0f-%.0f uv %u-%u/%u-%u ofx %d ofy %d n %u kopie %u spr %u/%u prims %03x\n", calls,
                         (mn - ofx) / 16.0, (mx - ofx) / 16.0, (ymn - ofy) / 16.0, (ymx - ofy) / 16.0, uMin / 16, uMax / 16, vMin / 16, vMax / 16,
                         ofx / 16, ofy / 16, nVert, nKopie, nSprKopie, nSpr, primSeen);
    }
    {
        // TS2_HUDTICK_LOG=tick: every 2D packet of one input tick with texture base, depth test and box (glow research)
        static const long long tl = [] { const char *e = std::getenv("TS2_HUDTICK_LOG"); return e ? std::atoll(e) : -1LL; }();
        if (tl >= 0 && static_cast<long long>(g_ps2xInputTick.load(std::memory_order_relaxed)) == tl)
            std::fprintf(stderr, "[HUDT] x %.1f-%.1f y %.1f-%.1f tbp %04x tief %u/%u n %u prims %03x z %u-%u\n", (mn - ofx) / 16.0, (mx - ofx) / 16.0,
                         (ymn - ofy) / 16.0, (ymx - ofy) / 16.0, curTbp, nTief, nVert, nVert, primSeen, zMin, zMax);
    }
    {
        // PS2X_HUDLOG3=n (from PS2X_HUDLOG3_AB seconds): log all 2D packets with copy statistics
        static long rest3 = [] { const char *e = std::getenv("PS2X_HUDLOG3"); return e ? std::atol(e) : 0L; }();
        static const int64_t ab3 = [] { const char *e = std::getenv("PS2X_HUDLOG3_AB"); return e ? std::atoll(e) * 1000LL : 0LL; }();
        static const int64_t t03 = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const int64_t jetzt3 = rest3 > 0 ? ps2xMsGrob() : 0; if (rest3 > 0 && jetzt3 - t03 >= ab3) { --rest3;
            std::fprintf(stderr, "[HUD3] t %lld x %.0f-%.0f y %.0f-%.0f uv %u-%u/%u-%u n %u kopie %u spr %u/%u prims %03x tbp %u bild %u tief %u vb %llu test %llx alpha %llx z %u-%u\n", (long long)(jetzt3 - t03),
                (mn - ofx) / 16.0, (mx - ofx) / 16.0, (ymn - ofy) / 16.0, (ymx - ofy) / 16.0, uMin / 16, uMax / 16, vMin / 16, vMax / 16,
                nVert, nKopie, nSprKopie, nSpr, primSeen, curTbp, nKopieBild, nTief, (unsigned long long)bild, (unsigned long long)s_ps2xTest1, (unsigned long long)s_ps2xAlpha1Log, zMin, zMax); }
    }
    // Frame copy by UV = XY alone only counts for packets of some size: a single small glyph whose position in the
    // font page happens to lie near its screen position looked like a copy and kept its 4:3 place, so letters of
    // menu titles overlapped their neighbours in widescreen ("INVENTORY", "Main objectives", issue #16).
    // TS2_KOPIE_KLEIN=1 = old rule.
    static const bool kopieKlein = [] { const char *e = std::getenv("TS2_KOPIE_KLEIN"); return e && *e == '1'; }();
    if (nKopie * 4 >= nVert * 3 && (kopieKlein || nKopieBild * 4 >= nVert * 3 || (mx - mn) / 16 >= 64 || (ymx - ymn) / 16 >= 64)) { PS2X_WARUM(); return false; }
    {
        // TS2_PARTIKEL_FREI=0: old behaviour; =w (tests): alternate every 64 VBlanks, so one run shows both
        static const int modus = [] { const char *e = std::getenv("TS2_PARTIKEL_FREI"); return (e && *e == '0') ? 0 : (e && *e == 'w') ? 2 : 1; }();
        // In the pause menu the world stands still, and its texts are drawn with a depth test too: kept in place,
        // single letters stayed at their 4:3 position and overlapped their squeezed neighbours (issue #16).
        extern std::atomic<int> g_ps2xSpielPause;
        const bool pause = g_ps2xSpielPause.load(std::memory_order_relaxed) != 0;
        // Issue #51 (2 Dec): outside a level there is no world to keep effects in. The arcade mode select draws its
        // pulsing skull icon with a depth test only at the largest pulse (TS2_WARUM log j2669: 65x65 sprite, this rule),
        // so it jumped from its squeezed place to the 4:3 one and looked stretched. Effects stay free only while a level
        // or match runs (level tick 0x23FBC0, same signal as the menu layout). TS2_PARTIKEL_MENU=1 = old behaviour.
        static const bool partikelMenu = [] { const char *e = std::getenv("TS2_PARTIKEL_MENU"); return e && *e == '1'; }();
        const uint64_t lvP = g_ps2xImLevelTick.load(std::memory_order_relaxed);
        const bool imLevelP = partikelMenu || ps2xZeichenFrisch(lvP, nowT);
        const bool partikelFrei = !pause && imLevelP && (modus == 1 || (modus == 2 && ((bild >> 6) & 1) == 0));
        if (nVert && nTief * 2 >= nVert)
        {
            // TS2_PARTIKEL_LOG=1: count the packets this rule applies to (tests)
            static const bool plog = [] { const char *e = std::getenv("TS2_PARTIKEL_LOG"); return e && *e == '1'; }();
            static uint64_t nFrei = 0;
            if (plog && (++nFrei % 500) == 1)
                std::fprintf(stderr, "[TS2] effect packets: %llu (vblank %llu, x %.0f-%.0f y %.0f-%.0f, %u vertices, prims %03x, kept %d)\n", (unsigned long long)nFrei,
                             (unsigned long long)bild, (mn - ofx) / 16.0, (mx - ofx) / 16.0, (ymn - ofy) / 16.0, (ymx - ofy) / 16.0, nVert, primSeen, partikelFrei ? 1 : 0);
            if (partikelFrei) { PS2X_WARUM(); return false; }
        }
    }
    // Mostly strip copies (sprite UV = XY, at least 64 high) -> screen effect, kept. Issue #51: the arcade skull icon at its
    // largest pulse is a 65x65 sprite with UV = XY and was taken for such a copy; outside a level (no world, no screen
    // effects) the rule is off, like the depth-test effect rule above. TS2_PARTIKEL_MENU=1 = old behaviour.
    {
        static const bool kopieMenu = [] { const char *e = std::getenv("TS2_PARTIKEL_MENU"); return e && *e == '1'; }();
        const uint64_t lvK = g_ps2xImLevelTick.load(std::memory_order_relaxed);
        if ((kopieMenu || ps2xZeichenFrisch(lvK, nowT)) && nSprKopie && nSprKopie * 2 >= nSpr) { PS2X_WARUM(); return false; }
    }
    // Lamp glow sprites keep their place but are squeezed around their own centre, so they stay round (TS2_GLOW_FIX=0 =
    // old behaviour: ts2_override then hands over no centres)
    const bool glowLage = nSpr && nUntexSpr == 0u && ps2xIstGlow((mn - static_cast<float>(ofx)) / 16.0f, (mx - static_cast<float>(ofx)) / 16.0f,
                                                (ymn - static_cast<float>(ofy)) / 16.0f, (ymx - static_cast<float>(ofy)) / 16.0f);
    // 23 Dec 2026 (p51): the mark decides. The place on the screen (2.5 px around the lights of the last two draws) only counts until the
    // first mark was seen (TS2_GLOW_MARKE=0 = always the old rule). Statistics: how often the old rule was wrong.
    static const bool markeAn = [] { const char *e = std::getenv("TS2_GLOW_MARKE"); return !(e && *e == '0'); }();
    static uint64_t nMarke = 0, nVerfehlt = 0, nFalsch = 0;
    if (lichtMarke) { ++nMarke; if (!glowLage) { ++nVerfehlt; static int lgV = 0; if (lgV++ < 12) std::fprintf(stderr, "[glow] old rule missed a light: x %.1f-%.1f y %.1f-%.1f, vblank %llu, sprites %u untextured %u\n", (mn - ofx) / 16.0, (mx - ofx) / 16.0, (ymn - ofy) / 16.0, (ymx - ofy) / 16.0, (unsigned long long)bild, nSpr, nUntexSpr); } }
    else if (glowLage && nMarke) ++nFalsch;
    if (lichtMarke && (nMarke % 5000u) == 1u) std::fprintf(stderr, "[glow] marked light packets %llu | old rule missed %llu of them, took %llu other packets for lights\n", (unsigned long long)nMarke, (unsigned long long)nVerfehlt, (unsigned long long)nFalsch);
    const bool glowTreffer = (markeAn && nMarke) ? (lichtMarke && nSpr) : glowLage;
    // Temporal Uplink in hand (GitHub issue #12): its player dot is a small 2D sprite drawn onto the device screen in
    // the lower right of the picture. Squeezed or moved to the edge like the HUD it slid away from the view cone (the
    // map itself is 3D and stays). While the uplink is held small 2D packets in the lower right keep their place.
    // TS2_UPLINK_FIX=0 = old behaviour.
    {
        extern std::atomic<bool> g_ps2xUplink;
        static const bool upAn = [] { const char *e = std::getenv("TS2_UPLINK_FIX"); return !(e && *e == '0'); }();
        const float bx0 = (mn - static_cast<float>(ofx)) / 16.0f, bx1 = (mx - static_cast<float>(ofx)) / 16.0f;
        const float by0 = (ymn - static_cast<float>(ofy)) / 16.0f, by1 = (ymx - static_cast<float>(ofy)) / 16.0f;
        // The uplink draws its map (view cone, player dot) as a texture for the device screen. Anything drawn into another
        // buffer than the picture (target of the full-width 2D passes) while the uplink is held keeps its place.
        static long lg = [] { const char *e = std::getenv("TS2_UPLINKLOG"); return e ? std::atol(e) : 0L; }();
        static uint32_t bildFbp = ~0u;
        if (bx1 - bx0 >= 500.0f && g_ps2xFrame1Fbp != ~0u) bildFbp = g_ps2xFrame1Fbp;
        const bool halt = g_ps2xUplink.load(std::memory_order_relaxed);
        // Measured (pc274 log): the map goes into the same buffer as the picture, into its top part (x 192-374, y 0-182),
        // and is then used as the texture of the device screen. So: while the uplink is held, 2D packets that lie
        // completely inside that area are map content and keep their place.
        const bool imKarte = bx0 >= 188.0f && bx1 <= 378.0f && by0 >= -2.0f && by1 <= 186.0f;
        // Not in the pause menu: its titles and texts lie inside the map area too and kept their 4:3 place while the
        // letters further right were squeezed onto them (overlapping "OPTIONS", "INVENTORY", "Main objectives", issue #16).
        const bool imPause = g_ps2xSpielPause.load(std::memory_order_relaxed) != 0;
        const bool treffer = upAn && halt && !imPause && (imKarte || (bildFbp != ~0u && g_ps2xFrame1Fbp != bildFbp));
        if (lg > 0 && halt) { --lg; std::fprintf(stderr, "[UPLINK] 2D x %.0f-%.0f y %.0f-%.0f n %u prims %03x fbp %x (picture %x) %s\n", bx0, bx1, by0, by1, nVert, primSeen, g_ps2xFrame1Fbp, bildFbp, treffer ? "kept in place" : "normal"); }
        if (treffer) { PS2X_WARUM(); return false; }
    }
    const float L = static_cast<float>(ofx), Wd = 640.0f * 16.0f;
    const float wpx = (mx - mn) / 16.0f, cpx = ((mn + mx) * 0.5f - L) / 16.0f;
    {   // TS2_PAKETLOG=frame (research issue #15): every 2D packet of that frame with box, prims and vertex kinds
        static const uint64_t pb = [] { const char *e = std::getenv("TS2_PAKETLOG"); return e ? std::strtoull(e, nullptr, 10) : ~0ull; }();
        if (bild == pb) std::fprintf(stderr, "[PAKET] x %.0f-%.0f y %.0f-%.0f w %.0f n %u n3d %u untexSpr %u prims %03x\n", (mn - L) / 16.0f, (mx - L) / 16.0f,
            (ymn - static_cast<float>(ofy)) / 16.0f, (ymx - static_cast<float>(ofy)) / 16.0f, wpx, nVert, n3d, nUntexSpr, primSeen);
    }
    // Menu detection for TS2_HUD_RAND: menus draw wide 2D areas (background, header); there are none in the
    // game. As long as such an area came within the last 150 ms everything stays centred (menus stay assembled).
    static std::atomic<int64_t> lastWideMs{0}; static std::atomic<uint64_t> lastWideFlip{0};
    {   // TS2_STOTTER=ms (research): the drawing thread stops that long at the first small HUD packet (depth 0xFFFFFFFF, no 3D) every 180 ticks, that is
        // between the world and the HUD of one picture, while the clock runs on
        static const long st = [] { const char *e = std::getenv("TS2_STOTTER"); return e ? std::atol(e) : 0L; }(); static uint64_t letzter = 0;
        if (st > 0 && nowT / 180u != letzter && n3d == 0u && nSpr && zMin == 0xFFFFFFFFu && zMax == 0xFFFFFFFFu && wpx < 120.0f)
        {
            letzter = nowT / 180u; std::this_thread::sleep_for(std::chrono::milliseconds(st)); for (int i = 0; i < 16; ++i) (void)ps2xMsGrob();
            static int gesagt = 0; if (gesagt++ < 40) std::fprintf(stderr, "[stotter] at tick %llu, level sign %lld ticks old\n", (unsigned long long)nowT, (long long)(nowT - g_ps2xImLevelTick.load()));
        }
    }
    const int64_t nowMs = ps2xMsGrob();
    // TS2 draws into x 64..575 (512 wide, centre 320): "wide" = almost the whole picture width
    // count only textured areas (menu backgrounds); untextured full-screen SPRITEs are flashes/darkening in the game
    // ... and only areas that lie inside the picture: menu backgrounds span x 62..577. Effects drawn over the game
    // (damage arcs, explosion rings) are wide too but reach far beyond the screen edge - they are not a menu and
    // must not pull the HUD to the centre. TS2_MENUE_EFFEKT=1 restores the old rule (for comparisons).
    {
        static const bool alt = [] { const char *e = std::getenv("TS2_MENUE_EFFEKT"); return e && *e == '1'; }();
        static long logRest = [] { const char *e = std::getenv("TS2_MENUELOG"); return e ? std::atol(e) : 0L; }();
        const float x0 = (mn - L) / 16.0f, x1 = (mx - L) / 16.0f, y0 = (ymn - ofy) / 16.0f, y1 = (ymx - ofy) / 16.0f;
        const bool imBild = x0 >= 40.0f && x1 <= 600.0f && y0 >= ps2xBildO() - 24.0f && y1 <= 472.0f - ps2xBildO();   // PAL picture -32..480 (4 Dec: its full-screen menu backgrounds were "outside")
        const bool breit = wpx >= 480.0f && (primSeen & 0x200u);
        if (breit && logRest > 0) { --logRest; std::fprintf(stderr, "[MENUE] wide x %.0f-%.0f y %.0f-%.0f n %u prims %03x inside %d\n", x0, x1, y0, y1, nVert, primSeen, imBild ? 1 : 0); }
        if ((breit && (imBild || alt)) || nScope) { lastWideMs.store(nowMs, std::memory_order_relaxed); lastWideFlip.store(g_ps2xBildwechsel.load(std::memory_order_relaxed), std::memory_order_relaxed); }
    }
    // Pause menu picture (ellipse with the coloured arcs, one textured sprite 64-575 x 45-403, measured j1523): it is a
    // 4:3 picture, stretched over the 16:9 width its arcs looked pulled apart. While paused it is squeezed to 4:3 as a
    // whole (the dark full-width fills behind it stay). Test j1525: the ellipse itself is drawn separately and stays wide, so
    // the squeezed panel looked worse -> off by default, TS2_PAUSE_BILD=1 turns it on (research).
    bool pauseBild = false;
    {
        static const bool an = [] { const char *e = std::getenv("TS2_PAUSE_BILD"); return e && *e == '1'; }();
        extern std::atomic<int> g_ps2xSpielPause;
        const float x0 = (mn - L) / 16.0f, x1 = (mx - L) / 16.0f, y0 = (ymn - ofy) / 16.0f, y1 = (ymx - ofy) / 16.0f;
        pauseBild = an && g_ps2xSpielPause.load(std::memory_order_relaxed) != 0 && nSpr == 1u && nVert == 2u && (primSeen & 0x200u) &&
                    nKopie == 0u && x0 >= 60.0f && x0 <= 68.0f && x1 >= 570.0f && x1 <= 580.0f && y0 >= 20.0f && y1 <= 430.0f && y1 - y0 >= 250.0f;
    }
    if (!pauseBild && !imEditor && (wpx >= 560.0f || (ymx - ymn) / 16.0f >= 360.0f)) { PS2X_WARUM(); return false; }
    // Untextured SPRITEs across the full width: clearing colour/depth buffer in strips (split screen) - never squeeze
    if (nUntexSpr && wpx >= 480.0f && !imEditor) { PS2X_WARUM(); return false; }
    // ... and without a 3D scene (loading screen, pure 2D menus) do not move anything to the edge either
    extern std::atomic<int> g_ps2xSpielPause;   // pause menu in a level (TS2, issue #16): lay out like a menu
    static const bool pauseMenue = [] { const char *e = std::getenv("TS2_PAUSE_MENU"); return !(e && *e == '0'); }();
    static const bool levelFix = [] { const char *e = std::getenv("TS2_LEVEL_MENU"); return !(e && *e == '0'); }();
    const uint64_t levelT = g_ps2xImLevelTick.load(std::memory_order_relaxed);
    const bool ausserLevel = levelFix && levelT != 0u && !ps2xZeichenFrisch(levelT, nowT);   // the hook has run at least once (game binary with it)
    // 23 Dec 2026 (recorded on the Deck: rank, radar and ammo in the middle for one single picture): "no 3D scene for 250 ms" was also true when the
    // PC stopped that long between the world and the HUD of one and the same picture. Two pictures without 3D have to be over as well (1 s at most).
    static const bool ruckAn = [] { const char *e = std::getenv("TS2_HUD_RUCKLER"); return !(e && *e == '0'); }();
    const int64_t ohne3d = nowMs - last3dMs.load(std::memory_order_relaxed);
    const bool kein3d = ohne3d > 250 && (!ruckAn || ohne3d > 1000 || g_ps2xBildwechsel.load(std::memory_order_relaxed) - last3dFlip.load(std::memory_order_relaxed) > 2u);
    // the same the other way round: a menu that stops for a moment is still the menu in the next picture (24 Dec 2026, seen in the test with stops)
    const int64_t ohneBreit = nowMs - lastWideMs.load(std::memory_order_relaxed);
    const bool breitDa = ohneBreit < 150 || (ruckAn && ohneBreit <= 1000 && g_ps2xBildwechsel.load(std::memory_order_relaxed) - lastWideFlip.load(std::memory_order_relaxed) <= 2u);
    const bool imMenue = ausserLevel || breitDa || kein3d ||
                         (pauseMenue && g_ps2xSpielPause.load(std::memory_order_relaxed) != 0);
    {   // TS2_MENUELAGE=n: the first n changes between level and menu layout, with the reason (research)
        static std::atomic<long> rest{[] { const char *e = std::getenv("TS2_MENUELAGE"); return e ? std::atol(e) : 0L; }()};
        static std::atomic<int> alt{-1};
        if (rest.load(std::memory_order_relaxed) > 0 && alt.exchange(imMenue ? 1 : 0) != (imMenue ? 1 : 0) && rest.fetch_sub(1) > 0)
            std::fprintf(stderr, "[lage] %s at tick %llu: level sign %lld ticks old, wide area %lld ms, 3D %lld ms, pause %d\n", imMenue ? "MENU" : "level", (unsigned long long)nowT,
                         (long long)(nowT - levelT), (long long)(nowMs - lastWideMs.load()), (long long)(nowMs - last3dMs.load()), g_ps2xSpielPause.load());
    }
    // 3 Dec (PAL Siberia, thin black chevrons at the picture edges, j2994): in a running level the HUD always lies inside the
    // picture. A flat packet that reaches past an edge (light shafts 230-677, falling snow far off screen) is world drawing;
    // squeezed towards the centre, its edges moved into view and left gaps. Such packets keep the game's place.
    // TS2_HUD_IMBILD=0 = old behaviour.
    if (!imMenue && !pauseBild && ps2xHudImBildPruefen() && nVert)
    {
        const float bx0 = (mn - static_cast<float>(ofx)) / 16.0f, bx1 = (mx - static_cast<float>(ofx)) / 16.0f, by0 = (ymn - static_cast<float>(ofy)) / 16.0f, by1 = (ymx - static_cast<float>(ofy)) / 16.0f;
        if (bx0 < -2.0f || bx1 > 642.0f || by0 < ps2xBildO() - 2.0f || by1 > 522.0f) { PS2X_WARUM(); return false; }
    }
    // Light glows (user screenshots 18 Nov: the green glow of a wall switch sat beside its LED, pulled towards the centre by
    // exactly the 0.75 of the squeeze). Some glows are 2D sprites without a depth test, so the rule for depth-tested effects
    // above does not see them, but they carry the depth of the light in the world. The HUD is drawn at depth 0 or
    // 0xFFFFFFFF (measured in a level: no HUD packet in between). Menus also use world depths for 2D effects, so this only
    // applies while a 3D scene runs and no menu or pause screen is up. TS2_GLOW_FREI=0 = old behaviour (squeezed).
    {
        static const bool glowFrei = [] { const char *e = std::getenv("TS2_GLOW_FREI"); return !(e && *e == '0'); }();
        // ... except inside an edge HUD block of the last frame: the arcade radar draws its half ring, backing panel and
        // blips with a depth between 0 and max, so this rule kept them at the 16:9 place while the ring moved to the edge
        // (doubled radar, blips outside the ring; user report 29 Nov). TS2_RADAR_FIX=0 = old behaviour.
        static const bool radarFix = [] { const char *e = std::getenv("TS2_RADAR_FIX"); return !(e && *e == '0'); }();
        bool imRandBlock = false;
        if (radarFix)
        {
            const float x0 = (mn - static_cast<float>(ofx)) / 16.0f, x1 = (mx - static_cast<float>(ofx)) / 16.0f, y0 = (ymn - static_cast<float>(ofy)) / 16.0f, y1 = (ymx - static_cast<float>(ofy)) / 16.0f;
            for (const auto &g : s_ps2xRandBloecke) if (ps2xImRandBlock(g, x0, x1, y0, y1)) { imRandBlock = true; break; }
            if (!imRandBlock) for (const auto &m : s_ps2xRandMerk) if (ps2xImRandBlock(m.b, x0, x1, y0, y1)) { imRandBlock = true; break; }
        }
        if (glowFrei && !imMenue && !imRandBlock && nVert && zMin > 0u && zMax < 0xFFFFFFFFu && nKopie == 0u) { PS2X_WARUM(); return false; }
    }
    // TS2_HUD_RAND=1: move HUD elements in the left/right third to the edge of the 16:9 picture (like modern
    // remasters), the centre stays centred. Default: whole HUD as a 4:3 area in the centre.
    static const bool hudRand = [] { const char *e = std::getenv("TS2_HUD_RAND"); return !(e && *e == '0'); }();   // Standard an
    {
        // PS2X_HUDLOG2=n: log n packets from the lower half of the picture (HUD candidates) with the basis for the decision
        static long rest = [] { const char *e = std::getenv("PS2X_HUDLOG2"); return e ? std::atol(e) : 0L; }();
        const float cy = ((ymn + ymx) * 0.5f - ofy) / 16.0f;
        static const int64_t ab = [] { const char *e = std::getenv("PS2X_HUDLOG2_AB"); return e ? std::atoll(e) * 1000LL : 0LL; }();
        static const int64_t t0 = nowMs;
        if (rest > 0 && cy > 300.0f && nowMs - t0 >= ab) { --rest; std::fprintf(stderr, "[HUD2] x %.0f-%.0f (c %.0f w %.0f) y %.0f-%.0f n %u menue %d prims %03x\n",
            (mn - L) / 16.0f, (mx - L) / 16.0f, cpx, wpx, (ymn - ofy) / 16.0f, (ymx - ofy) / 16.0f, nVert, imMenue ? 1 : 0, primSeen); }
    }
    float anchor = L + Wd * 0.5f;
    if (hudRand)
    {
        static std::vector<Ps2xHudBox> jetzt, vorher;
        static uint64_t jetztBild = ~0ull;
        // 3 Dec (black triangles in the sky, PAL, j2964/j2968): falling snow and other world sprites at the far depth looked
        // like HUD blocks in the outer thirds and were moved to the 16:9 edge. HUD stays put; such sprites move every frame.
        // A block only goes to the edge when a block at the same place (edge within 4 px) was there in each of the last
        // kStabil frames. TS2_HUD_STABIL=0 = old rule.
        static const int kStabil = [] { const char *e = std::getenv("TS2_HUD_STABIL"); return e && *e ? std::atoi(e) : 6; }();
        static std::deque<std::vector<Ps2xHudBox>> verlauf;
        // 4 Dec (deathmatch radar, USA and PAL, single frames): while the radar's pulse ring grows, the radar block changes its
        // edges and was not "stable" for some frames, so ring and blips were squeezed towards the centre while the half ring
        // (3D radar rule) stayed at the edge: the radar split in two. Edge blocks are remembered for 60 frames; a HUD packet
        // (depth 0/1 or 0xFFFFFFFF, inside the picture) of such a block keeps the edge. TS2_RAND_MERK=0 = old rule.
        using RandMerk = Ps2xRandMerk;
        auto &randMerk = s_ps2xRandMerk;
        static const bool randMerkAn = [] { const char *e = std::getenv("TS2_RAND_MERK"); return !(e && *e == '0'); }();
        static bool listeOffen = false;   // edge block list of this frame still to build (see below)
        if (bild != jetztBild)
        {
            ps2xHudBloecke(jetzt); vorher.swap(jetzt); jetzt.clear(); jetztBild = bild;
            if (kStabil > 0) { verlauf.push_back(vorher); while (static_cast<int>(verlauf.size()) > kStabil) verlauf.pop_front(); }
            s_ps2xRandBloecke.clear();
            listeOffen = true;
        }
        // 4 Dec (radar at the start of a deathmatch): the edge block list was only built when the first packet of a frame was
        // outside a menu; a wide banner at the match start made that packet a "menu" one, the list stayed empty for the whole
        // frame and the radar's half ring was handled as a light glow (kept its 4:3 place). The list is built with the first
        // packet of the frame that is not in a menu.
        if (listeOffen && !imMenue)
        {
            listeOffen = false;
                for (const auto &g : vorher)
                {
                    const float gc = (g.x0 + g.x1) * 0.5f;
                    if (g.x1 - g.x0 < 200.0f && (gc < 235.0f || gc > 405.0f) && !ps2xHudPaarZeile(vorher, g) && ps2xHudStabil(verlauf, g, kStabil)) s_ps2xRandBloecke.push_back(g);
                }
            // remember the edge blocks for a second (see the radar rule below)
            for (const auto &g : s_ps2xRandBloecke)
            {
                bool neu = true;
                for (auto &m : randMerk) if (ps2xImRandBlock(m.b, g.x0, g.x1, g.y0, g.y1) || ps2xImRandBlock(g, m.b.x0, m.b.x1, m.b.y0, m.b.y1)) { m.b = g; m.bild = bild; neu = false; break; }
                if (neu && randMerk.size() < 16) randMerk.push_back({g, bild});
            }
            randMerk.erase(std::remove_if(randMerk.begin(), randMerk.end(), [&](const RandMerk &m) { return bild - m.bild > 60u; }), randMerk.end());
        }
        const Ps2xHudBox k{(mn - L) / 16.0f, (mx - L) / 16.0f, (ymn - ofy) / 16.0f, (ymx - ofy) / 16.0f};
        // Wide strips (menu backgrounds drawn in 6 px bands, >= 400 px) are not part of any block - otherwise they
        // glue every menu element into one screen-wide block and nothing can move to the edge.
        if (jetzt.size() < 512 && wpx < 400.0f && (!ps2xHudImBildPruefen() || (k.x0 >= -2.0f && k.x1 <= 642.0f && k.y0 >= ps2xBildO() - 2.0f && k.y1 <= 522.0f))) jetzt.push_back(k);
        // TS2_MENU_RAND (default on, 0 = off): also in menus move narrow groups in the outer thirds to the 16:9 edge (titles, button
        // prompts, level pictures), so they line up with the full-width menu backgrounds instead of floating inside.
        static const bool menuRand = [] { const char *e = std::getenv("TS2_MENU_RAND"); return !(e && *e == '0'); }();   // default on, 0 = off
        static std::vector<Ps2xHudBox> menuRoh, menuRohVorher; static uint64_t menuBild = ~0ull;
        static std::vector<Ps2xMenuBlock> mZeilen, mFlaechen;
        if (menuRand)
        {
            if (bild != menuBild) { menuRohVorher.swap(menuRoh); menuRoh.clear(); menuBild = bild; ps2xMenuBloecke(menuRohVorher, mZeilen, mFlaechen); }
            if (menuRoh.size() < 1024 && wpx < 560.0f) menuRoh.push_back(k);
        }
        if (menuRand && imMenue)
        {
            const auto &liste = ps2xMenuIstZeile(k) ? mZeilen : mFlaechen;
            const Ps2xMenuBlock *gef = nullptr;
            for (const auto &g : liste)
                if (k.x0 <= g.b.x1 && g.b.x0 <= k.x1 && k.y0 <= g.b.y1 && g.b.y0 <= k.y1) { anchor = L + g.anker * 16.0f; gef = &g; break; }
            static long rest = [] { const char *e = std::getenv("PS2X_MENUBLOCKLOG"); return e ? std::atol(e) : 0L; }();
            static const int64_t ab = [] { const char *e = std::getenv("PS2X_MENUBLOCKLOG_AB"); return e ? std::atoll(e) * 1000LL : 0LL; }();
            static const int64_t t0m = nowMs;
            if (rest > 0 && nowMs - t0m >= ab) { --rest; std::fprintf(stderr, "[MENUBLK] %s p %.0f-%.0f/%.0f-%.0f blk %.0f-%.0f/%.0f-%.0f anker %.0f\n", ps2xMenuIstZeile(k) ? "Z" : "F",
                k.x0, k.x1, k.y0, k.y1, gef ? gef->b.x0 : -1.f, gef ? gef->b.x1 : -1.f, gef ? gef->b.y0 : -1.f, gef ? gef->b.y1 : -1.f, gef ? gef->anker : -1.f); }
        }
        else if (!imMenue)
        {
            bool merkGesetzt = false;
            // 5 Dec (Discord, Chicago "Destroy all   evidence lockers   : complete." in 16:9): words of a wide text row
            // (its block from the last frame is >= 200 px) were caught by remembered edge blocks one by one and pulled to
            // the left/right edge, tearing the sentence apart. A packet inside a wide block is never an edge HUD element.
            static const bool zeileSchuetzen = [] { const char *e = std::getenv("TS2_HUD_ZEILE"); return !(e && *e == '0'); }();
            bool inBreiterZeile = false;
            if (zeileSchuetzen)
                for (const Ps2xHudBox &g : vorher)
                    if (k.x0 <= g.x1 && g.x0 <= k.x1 && k.y0 <= g.y1 && g.y0 <= k.y1) { inBreiterZeile = g.x1 - g.x0 >= 200.0f && g.y1 - g.y0 < 40.0f; break; }
            // 23 Dec 2026 (Sniper Rifle in 16:9, bright box at the lower right of the scope): the game darkens the picture around the scope
            // with eight flat areas that reach to the picture edge. The lower right one covers the place of the ammo count, was taken for
            // a part of it and moved to the right, so a gap without darkening stayed. Such an area is never HUD in a scope view.
            const bool scopeFlaeche = scopeSicht() && !nSpr && (k.x0 <= 72.0f || k.x1 >= 568.0f) && k.x1 - k.x0 >= 48.0f && k.y1 - k.y0 >= 48.0f;
            if (!scopeFlaeche && !inBreiterZeile && randMerkAn && zMin == zMax && (zMin == 0xFFFFFFFFu || zMin <= 1u) &&
                (!ps2xHudImBildPruefen() || (k.x0 >= -2.0f && k.x1 <= 642.0f && k.y0 >= ps2xBildO() - 2.0f && k.y1 <= 522.0f)))
            {
                const Ps2xHudBox *t = nullptr;
                for (const auto &g : s_ps2xRandBloecke) if (ps2xImRandBlock(g, k.x0, k.x1, k.y0, k.y1)) { t = &g; break; }
                if (!t) for (const auto &m : randMerk) if (ps2xImRandBlock(m.b, k.x0, k.x1, k.y0, k.y1)) { t = &m.b; break; }
                if (t) { anchor = L + ((t->x0 + t->x1) * 0.5f < 320.0f ? 64.0f : 576.0f) * 16.0f; merkGesetzt = true; }
            }
            // Block from the last frame that contains this packet; without a block (newly appeared) it stays centred
            if (!merkGesetzt) for (const Ps2xHudBox &g : vorher)
                if (k.x0 <= g.x1 && g.x0 <= k.x1 && k.y0 <= g.y1 && g.y0 <= k.y1)
                {
                    // Block narrower than a third, centre in the left/right third of the picture (x 64..576)
                    const float gc = (g.x0 + g.x1) * 0.5f;
                    if (ps2xHudPaarZeile(vorher, g)) { /* mission text row: stays centred */ }
                    else if (!ps2xHudStabil(verlauf, g, kStabil)) { /* moves on screen (snow, world sprites): stays where the game puts it, squeezed like the rest */ }
                    // 3 Dec (thin black wedge at the left edge, PAL Siberia sky): a packet that reaches outside the picture is no HUD
                    // element; moved towards the edge, its off-screen part came into the picture and left a gap. TS2_HUD_IMBILD=0 = old.
                    else if (ps2xHudImBildPruefen() && (k.x0 < -2.0f || k.x1 > 642.0f || k.y0 < ps2xBildO() - 2.0f || k.y1 > 522.0f)) { /* partly off screen: not HUD */ }
                    // 21 Dec 2026 (DowseS: Vintage Rifle scope at the start of Chicago in 16:9, picture strips beside the scope): the black
                    // bars left and right of the scope ring are narrow edge blocks and were moved to the screen edges like HUD, so a gap
                    // of open picture stayed between them and the squeezed ring. While looking through a scope the edge rule is off: the
                    // bars keep their outer corner on the edge and their inner one follows the ring. TS2_SCOPE_RAND=0 = old behaviour.
                    else if (scopeSicht()) { /* scope view: squeezed around the centre like the ring */ }
                    else if (g.x1 - g.x0 < 200.0f && gc < 235.0f) anchor = L + 64.0f * 16.0f;        // linke Bildkante bleibt
                    else if (g.x1 - g.x0 < 200.0f && gc > 405.0f) anchor = L + 576.0f * 16.0f;  // rechte Bildkante bleibt
                    {   // PS2X_HUDBLOCKLOG=n (from PS2X_HUDBLOCKLOG_AB s): packet, its block and the chosen anchor
                        static long rest = [] { const char *e = std::getenv("PS2X_HUDBLOCKLOG"); return e ? std::atol(e) : 0L; }();
                        static const int64_t ab = [] { const char *e = std::getenv("PS2X_HUDBLOCKLOG_AB"); return e ? std::atoll(e) * 1000LL : 0LL; }();
                        static const int64_t t0 = nowMs;
                        if (rest > 0 && nowMs - t0 >= ab) { --rest; std::fprintf(stderr, "[HUDBLK] p %.0f-%.0f/%.0f-%.0f blk %.0f-%.0f/%.0f-%.0f (%zu) menu %d anchor %.0f\n",
                            k.x0, k.x1, k.y0, k.y1, g.x0, g.x1, g.y0, g.y1, vorher.size(), imMenue ? 1 : 0, (anchor - L) / 16.0f); }
                    }
                    break;
                }
        }
    }
    // 23 Dec 2026 (p51, single letters of the arcade HUD beside their word for one frame, seen while the rank and score boxes slide): a
    // letter just outside the tolerance of its moving block found no edge block and was squeezed to the centre while the letters next
    // to it went to the edge. A small packet without a place of its own takes the edge of the packet drawn right before it when it
    // touches that one (same row). Only from a packet that found its edge itself (no chains). TS2_HUD_NACHBAR=0 = off.
    {
        static const bool nachbarAn = [] { const char *e = std::getenv("TS2_HUD_NACHBAR"); return !(e && *e == '0'); }();
        static uint64_t nbBild = ~0ull, nbN = 0; static float nb[4] = {}, nbAnker = 0.0f; static bool nbDa = false;
        const float mitte = L + Wd * 0.5f, x0 = (mn - L) / 16.0f, x1 = (mx - L) / 16.0f, y0 = (ymn - ofy) / 16.0f, y1 = (ymx - ofy) / 16.0f;
        if (nachbarAn && !imMenue && !glowTreffer && nSpr && x1 - x0 < 48.0f && y1 - y0 < 40.0f)
        {
            if (anchor != mitte) { nbBild = bild; nb[0] = x0; nb[1] = x1; nb[2] = y0; nb[3] = y1; nbAnker = anchor; nbDa = true; }
            else if (nbDa && nbBild == bild && x0 <= nb[1] + 8.0f && nb[0] <= x1 + 8.0f && std::fabs(0.5f * (y0 + y1) - 0.5f * (nb[2] + nb[3])) <= 6.0f)
            {
                anchor = nbAnker; nbDa = false;
                if (nbN++ < 8) std::fprintf(stderr, "[hud] a letter took the edge of its neighbour: x %.0f-%.0f y %.0f-%.0f, vblank %llu\n", x0, x1, y0, y1, (unsigned long long)bild);
            }
        }
    }
    if (glowTreffer) anchor = 0.5f * (static_cast<float>(mn) + static_cast<float>(mx));
    if (pauseBild) anchor = L + Wd * 0.5f;
    // Crosshair: squeezed around the screen centre like the 4:3 picture it aims into, never pushed to the edge
    // Issue #21 (measured 25 Nov, j1683): the shot direction is forward + sway * 0.8 * camera x scale (0x2BC5CC); with the
    // widescreen patch that scale is the 16:9 one (1.0264), so a shot lands at 0.8 * sway of the half WIDTH in 16:9 just as
    // in 4:3 - exactly where the game draws the crosshair (320 + 203 * sway in its 640 coordinates). The crosshair must stay
    // where the game puts it: no squeeze at all. (1.3.2 squeezed it around the centre: shots went outside of it.)
    // TS2_KREUZ_QUETSCH=1 = 1.3.2 behaviour.
    static const bool kreuzQuetsch = [] { const char *e = std::getenv("TS2_KREUZ_QUETSCH"); return e && *e == '1'; }();
    const bool istKreuz = nSpr && ps2xIstKreuz((mn - static_cast<float>(ofx)) / 16.0f, (mx - static_cast<float>(ofx)) / 16.0f,
                             (ymn - static_cast<float>(ofy)) / 16.0f, (ymx - static_cast<float>(ofy)) / 16.0f);
    // Issue #21 (sniper shots slightly off the crosshair): in the scope the reticle moves by its own scale, so it is not found at the
    // aim-mode crosshair point and got squeezed towards the centre like HUD - drawn inside of where the shot goes. While zoomed,
    // small sprite packets (reticle, the ammo count beside it) keep the game's position. TS2_ZOOMKREUZ=0 = off.
    static const bool zoomKreuzAn = [] { const char *e = std::getenv("TS2_ZOOMKREUZ"); return !(e && *e == '0'); }();
    const bool zoomKreuz = zoomKreuzAn && !istKreuz && nSpr && g_ps2xZoomZiel.load(std::memory_order_relaxed) && (mx - mn) / 16.0f < 80.0f && (ymx - ymn) / 16.0f < 80.0f;
    if (istKreuz) anchor = L + Wd * 0.5f;
    out.assign(data, data + size);
    {   // TS2_QUETSCHLOG=n (from tick TS2_QUETSCHLOG_AB): packets that get squeezed, with box, anchor and prims
        static long rq = [] { const char *e = std::getenv("TS2_QUETSCHLOG"); return e ? std::atol(e) : 0L; }();
        static const uint64_t abq = [] { const char *e = std::getenv("TS2_QUETSCHLOG_AB"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
        if (rq > 0 && bild >= abq) { --rq; std::fprintf(stderr, "[QUETSCH] t=%llu x %.0f-%.0f y %.0f-%.0f n %u n3d %u prims %03x anchor %.0f menu %d tbp %x z %08x-%08x spr %u kopie %u uv %u-%u/%u-%u\n", (unsigned long long)bild,
            (mn - L) / 16.0f, (mx - L) / 16.0f, (ymn - ofy) / 16.0f, (ymx - ofy) / 16.0f, nVert, n3d, primSeen, (anchor - L) / 16.0f, imMenue ? 1 : 0, curTbp, zMin, zMax, nSpr, nKopie, uMin, uMax, vMin, vMax); }
    }
    // Small SPRITEs (glyphs, icons < 48x40 px) are squeezed as a whole even when a corner lies in the edge zone: while a
    // pause menu page slides in or out, the corner on the edge kept its place and the other one moved, so letters and
    // pictures were stretched across the edge (GitHub issue #16). TS2_RAND_SPRITE=0 = old per-vertex rule.
    static const bool randSprite = [] { const char *e = std::getenv("TS2_RAND_SPRITE"); return !(e && *e == '0'); }();
    uint32_t sprO = ~0u, sprW = ~0u; uint16_t sprX = 0, sprY = 0; bool sprAd = false;
    static const uint64_t qdBild = [] { const char *e = std::getenv("TS2_QUETSCH_DEBUG"); return e ? std::strtoull(e, nullptr, 10) : ~0ull; }();
    const float hudF = std::clamp(g_ps2xHudFaktor.load(std::memory_order_relaxed), 0.3f, 1.0f);
    // 21 Dec 2026 (DowseS: Vintage Rifle scope in 16:9 shows picture strips beside the ring): the ring is four big 2D sprites that are
    // squeezed to the 4:3 middle, but the black side parts of the scope are 3D geometry that the 16:9 projection made narrower, so the
    // picture showed in between. While a scope view is up the squeezed span of the big sprites is handed to the renderer, which keeps
    // everything left and right of it black (ts2gs presentFrame). TS2_SCOPE_BALKEN=0 = off.
    {
        static const bool balkenAn = [] { const char *e = std::getenv("TS2_SCOPE_BALKEN"); return !(e && *e == '0'); }();
        static uint64_t ringBild = ~0ull; static float r0 = 1e9f, r1 = -1e9f;
        if (balkenAn && g_ps2xScopeBalkenWaffe.load(std::memory_order_relaxed) && scopeSicht() && !imMenue && nSpr && (mx - mn) / 16.0f >= 180.0f && (ymx - ymn) / 16.0f >= 180.0f)
        {
            const float n0 = (anchor + (static_cast<float>(mn) - anchor) * hudF - L) / 16.0f, n1 = (anchor + (static_cast<float>(mx) - anchor) * hudF - L) / 16.0f;
            if (bild != ringBild) { ringBild = bild; r0 = 1e9f; r1 = -1e9f; }
            r0 = std::min(r0, n0); r1 = std::max(r1, n1);
            g_ps2xScopeRingX0.store(static_cast<int>(std::floor(r0)), std::memory_order_relaxed); g_ps2xScopeRingX1.store(static_cast<int>(std::ceil(r1)), std::memory_order_relaxed);
            g_ps2xScopeRingMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed);
        }
    }
    auto quetschX = [&](uint32_t o, uint16_t x) {
        const float nx = anchor + (static_cast<float>(x) - anchor) * hudF;
        const uint16_t v = static_cast<uint16_t>(std::clamp(nx, 0.0f, 65535.0f) + 0.5f); std::memcpy(out.data() + o, &v, 2);
        if (bild == qdBild) std::fprintf(stderr, "[QX] prims %03x o %u x %.1f -> %.1f\n", primSeen, o, (static_cast<float>(x) - L) / 16.0f, (static_cast<float>(v) - L) / 16.0f); };
    auto randRegel = [&](uint32_t o, uint16_t x) {
        // Vertices on the picture edge stay on the edge (scope darkening, bars flush with the edge)
        const float sx = (static_cast<float>(x) - L) / 16.0f;
        static const bool menuAlles = [] { const char *e = std::getenv("TS2_MENU_ALLES"); return e && *e == '1'; }();   // research issue #15
        if (menuAlles && imMenue) { quetschX(o, x); return; }
        if (sx <= 72.0f || sx >= 568.0f) return;   // do not widen narrow edge strips either (62..66, split-screen frame)
        quetschX(o, x); };
    static const bool kleinFix = [] { const char *e = std::getenv("TS2_KLEIN_QUAD"); return !(e && *e == '0'); }();
    const bool kleinQuad = kleinFix && nVert <= 4u && wpx < 48.0f && (ymx - ymn) / 16.0f < 40.0f && (primSeen & 0x200u) && (primSeen & 0x38u) && !(primSeen & 0x40u);
    walk([&](uint32_t o, bool fst, bool ad) {
        if (!fst) return; uint16_t x, y; std::memcpy(&x, data + o, 2); std::memcpy(&y, data + o + (ad ? 2 : 4), 2);
        if (pauseBild) { quetschX(o, x); return; }
        // Small textured quad drawn as a triangle strip (menu letters, issue #16): like small SPRITEs it is squeezed as a
        // whole. Straddling the 72 px edge limit, its left corner stayed and its right one was squeezed, so a 19 px letter
        // was pulled 80 px wide (first letters of the pause menu rows while the page slides). TS2_KLEIN_QUAD=0 = old rule.
        if (istKreuz && !kreuzQuetsch) return;   // issue #21: the crosshair keeps the game's position
        if (zoomKreuz) return;                   // issue #21: scope reticle too
        if (kleinQuad) { quetschX(o, x); return; }
        // Menu triangles (box shading strips) that reach far past the picture edge: with the edge rule the outer
        // corners stayed and the inner ones moved, the strip was sheared and its dark part covered the left end of
        // the difficulty highlight (issue #15)? Test 17 Nov: no visible change there, so off by default (TS2_MENU_DREIECK=1 = on).
        static const bool menuDreieck = [] { const char *e = std::getenv("TS2_MENU_DREIECK"); return e && *e == '1'; }();
        const uint32_t pt = curPrim & 7;
        if (menuDreieck && imMenue && pt >= 3 && pt <= 5) { quetschX(o, x); return; }
        if (!randSprite || pt != 6) { randRegel(o, x); return; }
        if (sprW != primWrites || sprO == ~0u) { sprW = primWrites; sprO = o; sprX = x; sprY = y; sprAd = ad; return; }   // first corner: wait for the second
        const float w = std::fabs(static_cast<float>(x) - sprX) / 16.0f, h = std::fabs(static_cast<float>(y) - sprY) / 16.0f;
        if (w < 48.0f && h < 40.0f) { quetschX(sprO, sprX); quetschX(o, x); }
        else { randRegel(sprO, sprX); randRegel(o, x); }
        sprO = ~0u; (void)sprAd; });
    if (sprO != ~0u) randRegel(sprO, sprX);   // odd vertex count: treat the leftover corner like before
    // Squeeze the SCISSOR in the squeezed 2D packet too (otherwise it clips wrongly: MapMaker tile list, cut-off texts).
    // Then restore the original value with an appended A+D so that later (3D) packets see the game's state.
    // Squeeze the clipping rectangle (SCISSOR_1) together with the 2D content. In menus it is usually set in an EARLIER
    // packet (scrolling list columns such as the character portraits): squeezing only the sprites moved them out of the
    // unchanged rectangle and they were cut in half. So the state valid for this packet is squeezed (prepended A+D),
    // the packet's own writes are squeezed, and the game's value is restored at the end for later (3D) packets.
    static const bool scissorAn = [] { const char *e = std::getenv("TS2_HUD_SCISSOR"); return !(e && *e == '0'); }();   // default on (0 = off)
    if (scissorAn && imMenue && eopTagOff != ~0u)
    {
        const float aS = (anchor - L) / 16.0f;
        auto quetsche = [&](uint64_t v) {
            const float x0 = static_cast<float>(v & 0x7FF), x1 = static_cast<float>((v >> 16) & 0x7FF);
            // union of the game's rectangle and the squeezed one: squeezed sprites stay inside, unsqueezed texts
            // (menu text keeps its position) are not cut at the panel edge either
            const float n0 = (x0 <= 72.0f) ? x0 : std::min(x0, std::floor(aS + (x0 - aS) * hudF));
            const float n1 = (x1 >= 568.0f) ? x1 : std::max(x1, std::ceil(aS + (x1 - aS) * hudF));
            return (v & ~0x07FF07FFull) | (static_cast<uint64_t>(std::clamp(n0, 0.0f, 2047.0f)) & 0x7FF) |
                   ((static_cast<uint64_t>(std::clamp(n1, 0.0f, 2047.0f)) & 0x7FF) << 16); };
        uint64_t letzterOrig = scStart; bool aenderung = false;
        for (uint32_t o : scissorOffs)
        {
            if (data[o + 8] != 0x40) continue;
            uint64_t v; std::memcpy(&v, data + o, 8); letzterOrig = v;
            const uint64_t q = quetsche(v); if (q != v) { std::memcpy(out.data() + o, &q, 8); aenderung = true; }
        }
        uint32_t versatz = 0;
        const uint64_t qStart = quetsche(scStart);
        if (qStart != scStart && (scissorOffs.empty() || scissorOffs.front() > 16u))
        {
            std::vector<uint8_t> vor(32, 0);
            const uint64_t tag = 1ull | (1ull << 60), regs = 0xE;   // NLOOP=1, no EOP, NREG=1, PACKED, REG A+D
            std::memcpy(vor.data(), &tag, 8); std::memcpy(vor.data() + 8, &regs, 8);
            std::memcpy(vor.data() + 16, &qStart, 8); vor[24] = 0x40;
            out.insert(out.begin(), vor.begin(), vor.end());
            versatz = 32; aenderung = true;
        }
        if (aenderung)
        {
            uint64_t tlo; std::memcpy(&tlo, out.data() + eopTagOff + versatz, 8); tlo &= ~0x8000ull; std::memcpy(out.data() + eopTagOff + versatz, &tlo, 8);
            std::vector<uint8_t> ein(32, 0);
            const uint64_t tag = 1ull | 0x8000ull | (1ull << 60), regs = 0xE;   // EOP
            std::memcpy(ein.data(), &tag, 8); std::memcpy(ein.data() + 8, &regs, 8);
            std::memcpy(ein.data() + 16, &letzterOrig, 8); ein[24] = 0x40;
            out.insert(out.begin() + eopEnde + versatz, ein.begin(), ein.end());
        }
    }
    {   // 18 Dec 2026 (research #61, black wedges in the 16:9 sky come from this squeeze): TS2_QUETSCH_LOG=n logs n squeezed packets
        // (from TS2_QUETSCH_LOG_AB VBlanks on) with their extent, primitive types, texture and copy statistics
        static long rest = [] { const char *e = std::getenv("TS2_QUETSCH_LOG"); return e ? std::atol(e) : 0L; }();
        static const uint64_t ab = [] { const char *e = std::getenv("TS2_QUETSCH_LOG_AB"); return e ? std::strtoull(e, nullptr, 10) : 0ull; }();
        if (rest > 0 && bild >= ab) { --rest; std::fprintf(stderr, "[quetsch] vb %llu x %.0f-%.0f y %.0f-%.0f nV %u n3d %u kopie %u bild %u untexSpr %u spr %u prims %03x tbp %u z %08x-%08x test %llx alpha %llx\n",
            (unsigned long long)bild, (mn - ofx) / 16.0f, (mx - ofx) / 16.0f, (ymn - ofy) / 16.0f, (ymx - ofy) / 16.0f, nVert, n3d, nKopie, nKopieBild, nUntexSpr, nSpr, primSeen, curTbp, zMin, zMax,
            (unsigned long long)s_ps2xTest1, (unsigned long long)s_ps2xAlpha1Log); }
    }
    return true;
}

std::atomic<uint64_t> g_ps2xGifFixNs{0}, g_ps2xGifFixBytes{0}, g_ps2xGifXferNs{0};
std::atomic<uint64_t> g_ps2xGifFixPart[11];   // per fix pass (PS2X_VU1_TIMELOG): koopsci fbtrack hud texhash dunst bogen flashaus reiz versatz nachzieh scope
void PS2Memory::submitGifPacket(GifPathId pathId, const uint8_t *data, uint32_t sizeBytes, bool drainImmediately, bool path2DirectHl, bool bridgeStripTag)
{
    if (pathId == GifPathId::Path1)
        g_ps2xPath1Packets.fetch_add(1, std::memory_order_relaxed);
    if (!data || sizeBytes < 16)
        return;
    // 22 Dec 2026 late (renderer rebuild, packet side; job j5246: 2,512 of about 6,000 VU1 packets in the menus): a packet that
    // is one GIF tag with NLOOP 0 and nothing behind it writes no register and draws nothing - the GS takes nothing from a tag
    // with NLOOP 0, whatever its other fields say. It still went through every packet pass, into the queue and to the parser.
    // The game sends them when a VU1 program has nothing left to draw. TS2_GIF_EMPTY=0 = hand them on as before.
    if (pathId == GifPathId::Path1 && sizeBytes == 16)
    {
        uint64_t lo0; std::memcpy(&lo0, data, 8);
        if ((lo0 & 0x7FFFu) == 0u)
        {
            static const bool skipEmpty = [] { const char *e = std::getenv("TS2_GIF_EMPTY"); return !(e && *e == '0'); }();
            g_ps2xEmptyPackets.fetch_add(1, std::memory_order_relaxed);
            if (skipEmpty) return;
        }
    }
    if (!g_ps2xOnVu1Worker)
    {
        // MTVU: if VU1 is still running, queue the packet behind it instead of waiting (order is preserved)
        extern bool ps2xMtvuDefer(std::function<void()> fn);
        auto copy = std::make_shared<std::vector<uint8_t>>(data, data + sizeBytes);
        if (ps2xMtvuDefer([this, copy, pathId, drainImmediately, path2DirectHl, bridgeStripTag]()
                          { submitGifPacket(pathId, copy->data(), static_cast<uint32_t>(copy->size()), drainImmediately, path2DirectHl, bridgeStripTag); }))
            return;
    }
    ps2xVu1Fence(); // GIF-Reihenfolge: erst muss ein laufendes VU1-Programm (PATH1) fertig sein
    // PS2X_VU1_TIMELOG=1: time of the packet fix passes vs the hand-over to the GS (research for the one-pass GIF path)
    static const bool gifZeit = [] { const char *e = std::getenv("PS2X_VU1_TIMELOG"); return e && *e == '1'; }();
    const auto gz0 = gifZeit ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    struct GifZeitEnde { bool on; std::chrono::steady_clock::time_point t0; ~GifZeitEnde() { if (on) { extern std::atomic<uint64_t> g_ps2xGifXferNs; g_ps2xGifXferNs.fetch_add((uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count(), std::memory_order_relaxed); } } };
    thread_local std::chrono::steady_clock::time_point gzLast; if (gifZeit) gzLast = gz0;
#define GZM(k) do { if (gifZeit) { const auto gzn = std::chrono::steady_clock::now(); g_ps2xGifFixPart[k].fetch_add((uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(gzn - gzLast).count(), std::memory_order_relaxed); gzLast = gzn; } } while (0)
    thread_local std::vector<uint8_t> koopSciBuf;
    if (g_ps2xKoopMarken.load(std::memory_order_relaxed) && ps2xKoopMarkenFix(data, sizeBytes, koopSciBuf)) { data = koopSciBuf.data(); sizeBytes = static_cast<uint32_t>(koopSciBuf.size()); }
    GZM(0);
    ps2xGifStat(pathId == GifPathId::Path1 ? 1 : pathId == GifPathId::Path2 ? 2 : 3, data, sizeBytes);
    ps2xGsZensus(data, sizeBytes);
    ps2xFbTrack(data, sizeBytes);
    GZM(1);
    ps2xBlendLog(pathId == GifPathId::Path1 ? 1 : pathId == GifPathId::Path2 ? 2 : 3, data, sizeBytes);
    { static const bool gl = std::getenv("TS2_GROSSLOG") != nullptr || std::getenv("TS2_SCISEQ") != nullptr; if (gl) ps2xSciTrack(data, sizeBytes, gs().vsyncTick.load(std::memory_order_relaxed), pathId == GifPathId::Path1 ? 1 : pathId == GifPathId::Path2 ? 2 : 3); }
    if (pathId == GifPathId::Path1) ps2xGrossLog(data, sizeBytes, gs().vsyncTick.load(std::memory_order_relaxed));
    ps2xKopieLog(pathId == GifPathId::Path1 ? 1 : pathId == GifPathId::Path2 ? 2 : 3, data, sizeBytes, gs().vsyncTick.load(std::memory_order_relaxed));
    thread_local std::vector<uint8_t> hudBuf;
    if (pathId == GifPathId::Path1 && ps2xHudFix(data, sizeBytes, hudBuf, gs().vsyncTick.load(std::memory_order_relaxed)))
    {
        data = hudBuf.data();
        sizeBytes = static_cast<uint32_t>(hudBuf.size());
    }
    GZM(2);
    thread_local std::vector<uint8_t> dunstBuf;
    ps2xVollLog(data, sizeBytes);
    ps2xTexHash(data, sizeBytes);
    GZM(3);
    ps2xFlashLog(data, sizeBytes);
    if (pathId == GifPathId::Path1 && ps2xDunstFix(data, sizeBytes, dunstBuf))
    {
        data = dunstBuf.data();
        sizeBytes = static_cast<uint32_t>(dunstBuf.size());
    }
    GZM(4);
    thread_local std::vector<uint8_t> bogenBuf;
    if (pathId == GifPathId::Path1 && ps2xLebensbogen(data, sizeBytes, bogenBuf))
    {
        data = bogenBuf.data();
        sizeBytes = static_cast<uint32_t>(bogenBuf.size());
    }
    GZM(5);
    thread_local std::vector<uint8_t> flashBuf;
    if (ps2xFlashAus(data, sizeBytes, flashBuf))
    {
        data = flashBuf.data();
        sizeBytes = static_cast<uint32_t>(flashBuf.size());
    }
    GZM(6);
    thread_local std::vector<uint8_t> reizBuf;
    if (pathId == GifPathId::Path1 && ps2xReizarm(data, sizeBytes, reizBuf))
    {
        data = reizBuf.data();
        sizeBytes = static_cast<uint32_t>(reizBuf.size());
    }
    GZM(7);
    thread_local std::vector<uint8_t> versatzBuf;
    if (ps2xVersatzFix(data, sizeBytes, versatzBuf, pathId == GifPathId::Path1))
    {
        data = versatzBuf.data();
        sizeBytes = static_cast<uint32_t>(versatzBuf.size());
    }
    GZM(8);
    thread_local std::vector<uint8_t> nachziehBuf;
    if (pathId == GifPathId::Path1 && ps2xNachziehFix(data, sizeBytes, nachziehBuf))
    {
        data = nachziehBuf.data();
        sizeBytes = static_cast<uint32_t>(nachziehBuf.size());
    }
    GZM(9);
    thread_local std::vector<uint8_t> scopeBuf;
    if (pathId == GifPathId::Path1 && ps2xScopeKlarFix(data, sizeBytes, scopeBuf))
    {
        data = scopeBuf.data();
        sizeBytes = static_cast<uint32_t>(scopeBuf.size());
    }
    GZM(10);

    if (gifZeit) { extern std::atomic<uint64_t> g_ps2xGifFixNs, g_ps2xGifFixBytes; g_ps2xGifFixNs.fetch_add((uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - gz0).count(), std::memory_order_relaxed); g_ps2xGifFixBytes.fetch_add(sizeBytes, std::memory_order_relaxed); }
    GifZeitEnde gifZeitEnde{gifZeit, gifZeit ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}};
    if (pathId == GifPathId::Path3)
    {
        if (m_path3Masked)
        {
            m_path3MaskedFifo.emplace_back(data, data + sizeBytes);
            return;
        }
        flushMaskedPath3Packets(false);
    }

    if (m_gifArbiter && drainImmediately && m_gifArbiter->empty())
    {
        m_gifArbiter->processNow(pathId, data, sizeBytes, bridgeStripTag); // same order, no copy
        return;
    }
    if (m_gifArbiter)
        m_gifArbiter->submit(pathId, data, sizeBytes, path2DirectHl, bridgeStripTag);
    else if (m_gifPacketCallback)
        m_gifPacketCallback(data, sizeBytes);

    if (m_gifArbiter && drainImmediately)
        m_gifArbiter->drain();
}

void PS2Memory::processGIFPacket(uint32_t srcPhysAddr, uint32_t qwCount)
{
    if (!m_rdram || qwCount == 0)
        return;
    const uint64_t bytes64 = static_cast<uint64_t>(qwCount) * 16ull;
    uint32_t sizeBytes = (bytes64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(bytes64);
    uint32_t bytesLeft = sizeBytes;
    while (bytesLeft >= 16)
    {
        if (srcPhysAddr >= PS2_RAM_SIZE)
            srcPhysAddr = 0;
        uint32_t chunk = bytesLeft;
        if (srcPhysAddr + chunk > PS2_RAM_SIZE)
            chunk = PS2_RAM_SIZE - srcPhysAddr;
        if (chunk == 0)
            break;

        m_seenGifCopy = true;
        m_gifCopyCount.fetch_add(1, std::memory_order_relaxed);
        submitGifPacket(GifPathId::Path3, m_rdram + srcPhysAddr, chunk);

        bytesLeft -= chunk;
        srcPhysAddr += chunk;
    }
}

void PS2Memory::processGIFPacket(const uint8_t *data, uint32_t sizeBytes)
{
    if (m_gifArbiter)
        submitGifPacket(GifPathId::Path3, data, sizeBytes);
    else if (m_gifPacketCallback && data && sizeBytes >= 16)
        m_gifPacketCallback(data, sizeBytes);
}

bool PS2Memory::tryProcessNativeGifImageUploadChain(GS &gs, uint32_t tadr, uint32_t chcr)
{
    { extern bool ps2xGsBridgeActive(); static const bool off = std::getenv("PS2X_NO_NATIVE_GIFCHAIN") != nullptr; if (off || ps2xGsBridgeActive()) return false; }
    static constexpr uint32_t GIF_CHANNEL = 0x1000A000u;
    static constexpr uint32_t D_STAT = 0x1000E010u;
    static constexpr uint32_t D_CTRL = 0x1000E000u;

    if (!m_rdram || !m_gsVRAM || m_path3Masked)
        return false;
    if (m_gifArbiter && !m_gifArbiter->empty())
        return false;
    if ((chcr & 0x100u) == 0u || ((chcr >> 2u) & 0x3u) != 1u)
        return false;
    if ((chcr & (1u << 7u)) != 0u || ((chcr >> 4u) & 0x3u) != 0u)
        return false;

    const auto dctrlIt = m_ioRegisters.find(D_CTRL);
    if (dctrlIt != m_ioRegisters.end() && ((dctrlIt->second & 0x1u) == 0u))
        return false;

    auto resolveContiguous = [&](uint32_t guestAddr, uint32_t bytes, const uint8_t *&out) -> bool
    {
        try
        {
            const bool scratch = isScratchpad(guestAddr);
            const uint32_t phys = translateAddress(guestAddr);
            const uint8_t *base = scratch ? m_scratchpad : m_rdram;
            const uint32_t limit = scratch ? PS2_SCRATCHPAD_SIZE : PS2_RAM_SIZE;
            if (!base || phys > limit || bytes > limit - phys)
                return false;
            out = base + phys;
            return true;
        }
        catch (const std::exception &)
        {
            return false;
        }
    };

    auto loadDmaTagAt = [&](uint32_t guestAddr, DmaTagView &out) -> bool
    {
        const uint8_t *ptr = nullptr;
        if (!resolveContiguous(guestAddr, 16u, ptr))
            return false;
        out = decodeDmaTag(loadScalar<uint64_t>(ptr, 0u, 16u, "native gif dma tag", guestAddr));
        return true;
    };

    auto decodeSetupPayload = [&](const uint8_t *payload, uint64_t (&regs)[4]) -> bool
    {
        const uint64_t tagLo = loadScalar<uint64_t>(payload, 0u, 80u, "native gif setup tag", 0u);
        const uint64_t tagHi = loadScalar<uint64_t>(payload, 8u, 80u, "native gif setup regs", 0u);
        if (gifTagNloop(tagLo) != 4u ||
            gifTagFlg(tagLo) != GIF_FMT_PACKED ||
            gifTagNreg(tagLo) != 1u ||
            (tagHi & 0xFull) != 0x0Eull)
        {
            return false;
        }

        static constexpr uint8_t kExpectedRegs[4] = {
            GS_REG_BITBLTBUF,
            GS_REG_TRXPOS,
            GS_REG_TRXREG,
            GS_REG_TRXDIR,
        };

        uint32_t offset = 16u;
        for (uint32_t i = 0; i < 4u; ++i)
        {
            regs[i] = loadScalar<uint64_t>(payload, offset, 80u, "native gif setup value", 0u);
            const uint64_t reg = loadScalar<uint64_t>(payload, offset + 8u, 80u, "native gif setup register", 0u);
            if ((reg & 0xFFu) != kExpectedRegs[i])
                return false;
            offset += 16u;
        }

        const uint32_t trxdirMode = static_cast<uint32_t>(regs[3] & 0x3ull);
        const uint32_t rrw = static_cast<uint32_t>(regs[2] & 0xFFFull);
        const uint32_t rrh = static_cast<uint32_t>((regs[2] >> 32u) & 0xFFFull);
        return trxdirMode == 0u && rrw != 0u && rrh != 0u;
    };

    DmaTagView setupTag{};
    if (!loadDmaTagAt(tadr, setupTag) ||
        setupTag.id != 1u ||
        setupTag.qwc != 5u ||
        setupTag.irq)
    {
        return false;
    }

    const uint8_t *setupPayload = nullptr;
    const uint32_t setupPayloadAddr = tadr + 16u;
    if (!resolveContiguous(setupPayloadAddr, 5u * 16u, setupPayload))
        return false;

    uint64_t setupRegs[4] = {};
    if (!decodeSetupPayload(setupPayload, setupRegs))
        return false;

    uint32_t imageTagDmaAddr = setupPayloadAddr + 5u * 16u;
    DmaTagView imageTagDma{};
    if (!loadDmaTagAt(imageTagDmaAddr, imageTagDma) ||
        imageTagDma.id != 1u ||
        imageTagDma.qwc != 1u ||
        imageTagDma.irq)
    {
        return false;
    }

    const uint8_t *imageGifTag = nullptr;
    if (!resolveContiguous(imageTagDmaAddr + 16u, 16u, imageGifTag))
        return false;

    const uint64_t imageTagLo = loadScalar<uint64_t>(imageGifTag, 0u, 16u, "native gif image tag", imageTagDmaAddr + 16u);
    if (gifTagFlg(imageTagLo) != GIF_FMT_IMAGE)
        return false;

    const uint32_t imageQwc = gifTagNloop(imageTagLo);
    if (imageQwc == 0u)
        return false;

    const uint64_t imageBytes64 = static_cast<uint64_t>(imageQwc) * 16ull;
    if (imageBytes64 > 0xFFFFFFFFull)
        return false;
    const uint32_t imageBytes = static_cast<uint32_t>(imageBytes64);

    const uint32_t payloadTagAddr = imageTagDmaAddr + 32u;
    DmaTagView payloadTag{};
    if (!loadDmaTagAt(payloadTagAddr, payloadTag) ||
        payloadTag.qwc != imageQwc ||
        payloadTag.irq)
    {
        return false;
    }

    uint32_t imageDataAddr = 0u;
    uint32_t finalTadr = payloadTagAddr;
    uint32_t lastTagUpper = payloadTag.upper;
    if (payloadTag.id == 3u || payloadTag.id == 4u)
    {
        imageDataAddr = payloadTag.addr;
        const uint32_t terminalTagAddr = payloadTagAddr + 16u;
        DmaTagView terminalTag{};
        if (!loadDmaTagAt(terminalTagAddr, terminalTag) ||
            terminalTag.qwc != 0u ||
            terminalTag.irq ||
            (terminalTag.id != 0u && terminalTag.id != 7u))
        {
            return false;
        }
        finalTadr = (terminalTag.id == 0u) ? (terminalTagAddr + 16u) : terminalTagAddr;
        lastTagUpper = terminalTag.upper;
    }
    else if (payloadTag.id == 7u)
    {
        imageDataAddr = payloadTagAddr + 16u;
        finalTadr = payloadTagAddr;
    }
    else
    {
        return false;
    }

    const uint8_t *imageData = nullptr;
    if (!resolveContiguous(imageDataAddr, imageBytes, imageData))
        return false;

    m_dmaStartCount.fetch_add(1, std::memory_order_relaxed);
    m_seenGifCopy = true;
    m_gifCopyCount.fetch_add(1, std::memory_order_relaxed);
    gs.uploadImageNative(setupRegs[0], setupRegs[1], setupRegs[2], setupRegs[3], imageData, imageBytes);

    m_ioRegisters[GIF_CHANNEL + 0x30u] = finalTadr;
    m_ioRegisters[GIF_CHANNEL + 0x40u] = 0u;
    m_ioRegisters[GIF_CHANNEL + 0x50u] = 0u;
    m_ioRegisters[GIF_CHANNEL + 0x00u] = ((chcr & 0x0000FFFFu) | (lastTagUpper << 16u)) & ~0x100u;
    m_ioRegisters[GIF_CHANNEL + 0x20u] = 0u;

    uint32_t dstat = m_ioRegisters.count(D_STAT) ? m_ioRegisters[D_STAT] : 0u;
    dstat |= (1u << 2u);
    const uint32_t status = dstat & 0x3FFu;
    const uint32_t mask = (dstat >> 16u) & 0x3FFu;
    if ((status & mask) != 0u)
        dstat |= (1u << 31u);
    else
        dstat &= ~(1u << 31u);
    m_ioRegisters[D_STAT] = dstat;
    queueCompletedDmacCause(2u);
    return true;
}

bool PS2Memory::tryProcessNativeGifPackedChain(GS &gs, uint32_t tadr, uint32_t chcr)
{
    { extern bool ps2xGsBridgeActive(); static const bool off = std::getenv("PS2X_NO_NATIVE_GIFCHAIN") != nullptr; if (off || ps2xGsBridgeActive()) return false; }
    static constexpr uint32_t GIF_CHANNEL = 0x1000A000u;
    static constexpr uint32_t D_STAT = 0x1000E010u;
    static constexpr uint32_t D_CTRL = 0x1000E000u;

    if (!m_rdram || !m_gsVRAM || m_path3Masked)
        return false;
    if (m_gifArbiter && !m_gifArbiter->empty())
        return false;
    if ((chcr & 0x100u) == 0u || ((chcr >> 2u) & 0x3u) != 1u)
        return false;
    if ((chcr & (1u << 7u)) != 0u || ((chcr >> 4u) & 0x3u) != 0u)
        return false;

    const auto dctrlIt = m_ioRegisters.find(D_CTRL);
    if (dctrlIt != m_ioRegisters.end() && ((dctrlIt->second & 0x1u) == 0u))
        return false;

    auto resolveContiguous = [&](uint32_t guestAddr, uint32_t bytes, const uint8_t *&out) -> bool
    {
        try
        {
            const bool scratch = isScratchpad(guestAddr);
            const uint32_t phys = translateAddress(guestAddr);
            const uint8_t *base = scratch ? m_scratchpad : m_rdram;
            const uint32_t limit = scratch ? PS2_SCRATCHPAD_SIZE : PS2_RAM_SIZE;
            if (!base || phys > limit || bytes > limit - phys)
                return false;
            out = base + phys;
            return true;
        }
        catch (const std::exception &)
        {
            return false;
        }
    };

    const uint8_t *tagPtr = nullptr;
    if (!resolveContiguous(tadr, 16u, tagPtr))
        return false;

    const DmaTagView tag = decodeDmaTag(loadScalar<uint64_t>(tagPtr, 0u, 16u, "native packed gif dma tag", tadr));
    if (tag.id != 7u || tag.qwc == 0u || tag.irq)
        return false;

    const uint64_t payloadBytes64 = static_cast<uint64_t>(tag.qwc) * 16ull;
    if (payloadBytes64 > 0xFFFFFFFFull)
        return false;
    const uint32_t payloadBytes = static_cast<uint32_t>(payloadBytes64);

    const uint8_t *payload = nullptr;
    if (!resolveContiguous(tadr + 16u, payloadBytes, payload))
        return false;
    if (!gs.processNativePackedGIFPacket(payload, payloadBytes))
        return false;

    m_dmaStartCount.fetch_add(1, std::memory_order_relaxed);
    m_seenGifCopy = true;
    m_gifCopyCount.fetch_add(1, std::memory_order_relaxed);

    m_ioRegisters[GIF_CHANNEL + 0x30u] = tadr;
    m_ioRegisters[GIF_CHANNEL + 0x40u] = 0u;
    m_ioRegisters[GIF_CHANNEL + 0x50u] = 0u;
    m_ioRegisters[GIF_CHANNEL + 0x00u] = ((chcr & 0x0000FFFFu) | (tag.upper << 16u)) & ~0x100u;
    m_ioRegisters[GIF_CHANNEL + 0x20u] = 0u;

    uint32_t dstat = m_ioRegisters.count(D_STAT) ? m_ioRegisters[D_STAT] : 0u;
    dstat |= (1u << 2u);
    const uint32_t status = dstat & 0x3FFu;
    const uint32_t mask = (dstat >> 16u) & 0x3FFu;
    if ((status & mask) != 0u)
        dstat |= (1u << 31u);
    else
        dstat &= ~(1u << 31u);
    m_ioRegisters[D_STAT] = dstat;
    queueCompletedDmacCause(2u);
    return true;
}

int PS2Memory::pollDmaRegisters()
{
    return 0;
}

uint32_t PS2Memory::readIORegister(uint32_t address)
{
    if (g_lazyVif1Pending && address >= 0x10009000u && address < 0x10009100u)
        ps2xFlushLazyVif1Chain(*this);
    // TS2: Sony's sceGsSyncPath (original code) waits in loops for D1_CHCR.STR, D2_CHCR.STR, VIF1_STAT and GIF_STAT.
    // On real hardware the transfers continue in parallel; here deferred transfers are processed when these status
    // registers are read (as the HLE version did before querying). Without this the original ran until its
    // time limit (16 million queries) and halved the frame rate.
    if (address == 0x10009000u || address == 0x1000A000u || address == 0x10003C00u || address == 0x10003020u)
    {
        static const bool aus = std::getenv("PS2X_POLL_NO_FLUSH") != nullptr;
        if (!aus) processPendingTransfers();
    }
    size_t timerIndex = 0u;
    uint32_t timerOffset = 0u;
    if (decodeEeTimerRegister(address, timerIndex, timerOffset))
    {
        const EeTimer &timer = m_eeTimers[timerIndex];
        switch (timerOffset)
        {
        case kEeTimerCountOffset:
            if (g_hbVsync && (timer.mode & kEeTimerModeClksMask) == 3u && (timer.mode & kEeTimerModeCue) != 0u &&
                (timer.mode & (kEeTimerModeCmpe | kEeTimerModeOvfe | kEeTimerModeZret)) == 0u)
            {
                // catch up directly on read: the VSync may have come since the last batch step
                HbAnker &h = g_hb[timerIndex];
                const uint64_t vs = gs().vsyncTick.load(std::memory_order_relaxed);
                if (vs != h.vs) { h.vs = vs; h.cyc = 0u; }
                const uint64_t ziel = hbZiel(h, eeTimerClockHz(3u));
                if (h.init && ziel > h.letzter)
                {
                    m_eeTimers[timerIndex].count = static_cast<uint32_t>((timer.count + (ziel - h.letzter)) & 0xFFFFu);
                    h.letzter = ziel;
                }
            }
            if (static const bool lg = std::getenv("PS2X_TIMERLOG") != nullptr; lg)
            {
                static uint64_t n[4]; static uint32_t letzter[4];
                if ((++n[timerIndex] % 2000u) == 1u)
                    std::fprintf(stderr, "[TIMER] T%zu COUNT read #%llu value=%u (last %u)\n", timerIndex, (unsigned long long)n[timerIndex], timer.count, letzter[timerIndex]);
                letzter[timerIndex] = timer.count;
            }
            return timer.count & 0xFFFFu;
        case kEeTimerModeOffset:
            return timer.mode & (kEeTimerModeConfigMask | kEeTimerModeStatusMask);
        case kEeTimerCompareOffset:
            return timer.compare & 0xFFFFu;
        case kEeTimerHoldOffset:
            return timer.hold & 0xFFFFu;
        default:
            return 0u;
        }
    }

    if (isGsPrivReg(address))
    {
        // NB: unreachable from read8/16/32/64 today, same reasoning as the write
        // path above; kept correct for direct callers.
        const uint32_t off = address & 7u;
        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;
        if (regOff == kGsCsrRegOffset)
        {
            return static_cast<uint32_t>((gs_regs.csr.load() >> (off * 8u)) & 0xFFFFFFFFull);
        }
        if (uint64_t *reg = gsRegPtr(gs_regs, address))
        {
            return static_cast<uint32_t>((*reg >> (off * 8u)) & 0xFFFFFFFFull);
        }
        return 0u;
    }

    if (address >= 0x10002000 && address <= 0x10002030)
    {
        uint32_t val = 0;
        switch (address)
        {
        case 0x10002000:
            val = m_ioRegisters[address];
            break;
        case 0x10002010:
            val = m_ioRegisters[address] & ~(1u << 31);
            break;
        case 0x10002020:
        case 0x10002030:
            val = m_ioRegisters[address];
            break;
        default:
            val = 0;
            break;
        }
        return val;
    }

    if (address == 0x10003020u) // GIF_STAT
    {
        uint32_t stat = m_ioRegisters.count(address) ? m_ioRegisters[address] : 0u;
        const uint32_t mode = m_ioRegisters.count(0x10003010u) ? m_ioRegisters[0x10003010u] : 0u;
        const uint32_t ctrl = m_ioRegisters.count(0x10003000u) ? m_ioRegisters[0x10003000u] : 0u;

        // M3R and IMT mirror GIF_MODE, PSE mirrors GIF_CTRL, and M3P is the
        // effective PATH3 mask controlled by the VIF1 MSKPATH3 command.
        stat = (stat & ~0xFu) |
               (mode & 0x1u) |
               (m_path3Masked ? 0x2u : 0u) |
               (mode & 0x4u) |
               (ctrl & 0x8u);
        return stat;
    }

    if (address >= 0x10000000 && address < 0x10010000)
    {
        if (address >= 0x10008000 && address < 0x1000F000)
        {
            if ((address & 0xFF) == 0x00)
            {
                uint32_t channelStatus = m_ioRegisters[address] & ~0x100u;
                m_ioRegisters[address] = channelStatus;
                return channelStatus;
            }
        }

        if (address >= 0x10000200 && address < 0x10000300)
        {
            return 0;
        }

        if (address >= 0x1000F200 && address <= 0x1000F260)
        {
            if (address == 0x1000F230)
            {
                return 0x60000;
            }
            if (address == 0x1000F240)
            {
                return 0xF0000002;
            }
            return 0;
        }
    }

    auto it = m_ioRegisters.find(address);
    if (it != m_ioRegisters.end())
    {
        return it->second;
    }

    return 0;
}

void PS2Memory::registerCodeRegion(uint32_t start, uint32_t end)
{
    if (end <= start)
    {
        std::cerr << "Ignoring invalid code region: start=0x" << std::hex << start
                  << " end=0x" << end << std::dec << std::endl;
        return;
    }

    if ((end - start) > PS2_RAM_SIZE)
    {
        std::cerr << "Ignoring oversized code region: start=0x" << std::hex << start
                  << " end=0x" << end << std::dec << std::endl;
        return;
    }

    for (const auto &existing : m_codeRegions)
    {
        if (existing.start == start && existing.end == end)
        {
            return;
        }
    }

    CodeRegion region;
    region.start = start;
    region.end = end;

    size_t sizeInWords = (end - start + 3u) / 4u;
    region.modified.resize(sizeInWords, false);

    m_codeRegions.push_back(region);
    RUNTIME_LOG("Registered code region: " << std::hex << start << " - " << end << std::dec);
}

bool PS2Memory::isAddressInRegion(uint32_t address, const CodeRegion &region)
{
    return (address >= region.start && address < region.end);
}

bool PS2Memory::isCodeAddress(uint32_t address) const
{
    for (const auto &region : m_codeRegions)
    {
        if (address >= region.start && address < region.end)
        {
            return true;
        }
    }
    return false;
}

void PS2Memory::markModified(uint32_t address, uint32_t size)
{
    if (size == 0)
    {
        return;
    }

    const uint64_t writeEnd = static_cast<uint64_t>(address) + static_cast<uint64_t>(size);
    for (auto &region : m_codeRegions)
    {
        const uint64_t regionStart = region.start;
        const uint64_t regionEnd = region.end;
        if (writeEnd <= regionStart || static_cast<uint64_t>(address) >= regionEnd)
        {
            continue;
        }

        uint32_t overlapStart = static_cast<uint32_t>(std::max<uint64_t>(address, regionStart));
        uint32_t overlapEnd = static_cast<uint32_t>(std::min<uint64_t>(writeEnd, regionEnd));

        for (uint32_t addr = overlapStart; addr < overlapEnd; addr += 4)
        {
            size_t bitIndex = (addr - region.start) / 4;
            if (bitIndex < region.modified.size())
            {
                region.modified[bitIndex] = true;
                RUNTIME_LOG("Marked code at " << std::hex << addr << std::dec << " as modified");
            }
        }
    }
}

bool PS2Memory::isCodeModified(uint32_t address, uint32_t size)
{
    if (size == 0)
    {
        return false;
    }

    const uint64_t writeEnd = static_cast<uint64_t>(address) + static_cast<uint64_t>(size);
    for (const auto &region : m_codeRegions)
    {
        const uint64_t regionStart = region.start;
        const uint64_t regionEnd = region.end;
        if (writeEnd <= regionStart || static_cast<uint64_t>(address) >= regionEnd)
        {
            continue;
        }

        uint32_t overlapStart = static_cast<uint32_t>(std::max<uint64_t>(address, regionStart));
        uint32_t overlapEnd = static_cast<uint32_t>(std::min<uint64_t>(writeEnd, regionEnd));

        for (uint32_t addr = overlapStart; addr < overlapEnd; addr += 4)
        {
            size_t bitIndex = (addr - region.start) / 4;
            if (bitIndex < region.modified.size() && region.modified[bitIndex])
            {
                return true; // Found modified code
            }
        }
    }

    return false; // No modifications found
}

void PS2Memory::clearModifiedFlag(uint32_t address, uint32_t size)
{
    if (size == 0)
    {
        return;
    }

    const uint64_t writeEnd = static_cast<uint64_t>(address) + static_cast<uint64_t>(size);
    for (auto &region : m_codeRegions)
    {
        const uint64_t regionStart = region.start;
        const uint64_t regionEnd = region.end;
        if (writeEnd <= regionStart || static_cast<uint64_t>(address) >= regionEnd)
        {
            continue;
        }

        uint32_t overlapStart = static_cast<uint32_t>(std::max<uint64_t>(address, regionStart));
        uint32_t overlapEnd = static_cast<uint32_t>(std::min<uint64_t>(writeEnd, regionEnd));

        for (uint32_t addr = overlapStart; addr < overlapEnd; addr += 4)
        {
            size_t bitIndex = (addr - region.start) / 4;
            if (bitIndex < region.modified.size())
            {
                region.modified[bitIndex] = false;
            }
        }
    }
}
