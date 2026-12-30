#include <memory>
#ifdef __linux__
#include <sched.h>
#endif
#include <thread>
#include "ps2_callring.h"
#include <cstdlib>
#include <cstdlib>
#include <csetjmp>
// Android (5 Dec 2026, level profile j3180): bionic's setjmp/longjmp save and restore the signal mask, a sigprocmask
// syscall on every callGuest (3.6 % of the game thread). glibc's setjmp does not. _setjmp/_longjmp skip the mask.
#if defined(__ANDROID__)
#define PS2X_SETJMP(b) _setjmp(b)
#define PS2X_LONGJMP(b, v) _longjmp(b, v)
#else
#define PS2X_SETJMP(b) setjmp(b)
#define PS2X_LONGJMP(b, v) std::longjmp(b, v)
#endif
#include <atomic>
std::atomic<uint64_t> g_eeThrowCount[8];
int g_ps2xHostRuf = 0;   // see transferIfRequested (11 Dec 2026)
uint64_t g_ps2xHostRufSeit = 0;   // see checkpointDue (24 Dec 2026)
#include <cstdio>
#include <thread>
#include "runtime/ee_scheduler.h"

#include "ps2_log.h"
#include "ps2_runtime_macros.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <limits>
#include <stdexcept>
uint32_t ps2xEeCallCycles() noexcept;

R5900Context *g_ps2xCurCtx = nullptr;
std::atomic<uint32_t> g_ps2xVblankUs{0};
std::atomic<uint32_t> g_ps2xVblankAutoUs{0};   // 19 Dec 2026: the game's own rate from SetGsCrt (PS2X_VBLANK_AUTO), for the host sync
std::atomic<uint32_t> g_ps2xHblankHz{15734}; // NTSC default, SetGsCrt sets PAL to 15625
bool ps2xGsBridgeTurbo();   // gs_frontend.cpp (F10 turbo, TS2_JUMP fast-forward)

namespace
{
    constexpr int KE_OK = 0;
    constexpr int KE_ERROR = -1;
    constexpr int KE_ILLEGAL_PRIORITY = -403;
    constexpr int KE_ILLEGAL_THID = -406;
    constexpr int KE_UNKNOWN_THID = -407;
    constexpr int KE_UNKNOWN_SEMID = -408;
    constexpr int KE_UNKNOWN_EVFID = -409;
    constexpr int KE_DORMANT = -413;
    constexpr int KE_NOT_DORMANT = -414;
    constexpr int KE_NOT_SUSPEND = -415;
    constexpr int KE_NOT_WAIT = -416;
    constexpr int KE_RELEASE_WAIT = -418;
    constexpr int KE_SEMA_ZERO = -419;
    constexpr int KE_SEMA_OVF = -420;
    constexpr int KE_EVF_COND = -421;
    constexpr int KE_WAIT_DELETE = -425;

    constexpr uint32_t WEF_OR = 0x01u;
    constexpr uint32_t WEF_CLEAR = 0x10u;
    constexpr uint32_t WEF_CLEAR_ALL = 0x20u;
    // PS2X_VBLANK_HZ=50 (PAL) / 60 (NTSC, default): refresh rate of the emulated VBlank.
    // PAL titles like SotC SCES-53326 run at 50 Hz on real hardware/PCSX2.
    inline uint32_t vblankPeriodUs()
    {
        static const uint32_t us = [] {
            const char *e = std::getenv("PS2X_VBLANK_HZ");
            const double hz = (e && *e) ? std::atof(e) : 0.0;
            return (hz >= 20.0 && hz <= 240.0) ? static_cast<uint32_t>(1000000.0 / hz + 0.5) : 16667u;
        }();
        // PS2X_VBLANK_AUTO=1: the game chooses through SetGsCrt (PAL 50 Hz / NTSC 60 Hz, e.g. the SotC options menu)
        const uint32_t dyn = g_ps2xVblankUs.load(std::memory_order_relaxed);
        return dyn ? dyn : us;
    }
#define kVBlankPeriod std::chrono::microseconds(vblankPeriodUs())
    // turbo (F10, PS2X_NO_PACING, fast-forward of a TS2_JUMP replay): no waiting for the host clock at all
    inline bool ps2xNoPacingNow()
    {
        static const bool env = [] { const char *e = std::getenv("PS2X_NO_PACING"); return e && *e && *e != '0'; }();
        return env || ps2xGsBridgeTurbo();
    }
    constexpr auto kVBlankDuration = std::chrono::microseconds(500);
    constexpr uint64_t kAlarmTickMicroseconds = 64u;
    constexpr uint32_t kDebugPublishDispatchInterval = 4096u;

    constexpr uint64_t microsecondsToEeCycles(uint64_t microseconds)
    {
        return (microseconds * EeScheduler::kEeClockHz + 999999ull) / 1000000ull;
    }

    std::chrono::nanoseconds eeCyclesToHostDuration(uint64_t cycles)
    {
        constexpr uint64_t kNanosecondsPerSecond = 1000000000ull;
        const uint64_t wholeSeconds = cycles / EeScheduler::kEeClockHz;
        const uint64_t remainingCycles = cycles % EeScheduler::kEeClockHz;
        const uint64_t remainingNanoseconds = (remainingCycles * kNanosecondsPerSecond + EeScheduler::kEeClockHz - 1u) / EeScheduler::kEeClockHz;
        return std::chrono::seconds(wholeSeconds) + std::chrono::nanoseconds(remainingNanoseconds);
    }

#define kVBlankPeriodCycles microsecondsToEeCycles(vblankPeriodUs())
    constexpr uint64_t kVBlankDurationCycles = microsecondsToEeCycles(500u);
    constexpr uint64_t kAlarmTickCycles = microsecondsToEeCycles(kAlarmTickMicroseconds);

    template <typename Map>
    int allocatePositiveId(int &nextId, const Map &objects)
    {
        const int first = std::max(1, nextId);
        int candidate = first;
        do
        {
            if (!objects.contains(candidate))
            {
                nextId = (candidate == std::numeric_limits<int>::max()) ? 1 : candidate + 1;
                return candidate;
            }
            candidate = (candidate == std::numeric_limits<int>::max()) ? 1 : candidate + 1;
        } while (candidate != first);
        return 0;
    }
}

EeScheduler::EeScheduler(PS2Runtime &runtime)
    : m_runtime(runtime)
{
}

EeScheduler::~EeScheduler()
{
    requestStop();
}

void EeScheduler::reset(uint8_t *rdram, const R5900Context &mainContext)
{
    m_executorThread = std::this_thread::get_id();
    m_rdram = rdram;
    m_readyQueues = {};
    m_threads.clear();
    m_semaphores.clear();
    m_eventFlags.clear();
    m_alarms.clear();
    m_intcHandlers.clear();
    m_dmacHandlers.clear();
    m_nextThreadId = kFirstThreadId;
    m_nextInvocationThreadId = -1;
    m_nextSemaphoreId = 1;
    m_nextEventFlagId = 1;
    m_nextAlarmId = 1;
    m_nextIntcHandlerId = 1;
    m_nextDmacHandlerId = 1;
    m_intcHeadOrder = 0;
    m_intcTailOrder = 1000;
    m_dmacHeadOrder = 0;
    m_dmacTailOrder = 1000;
    m_enabledIntcMask = 0xFFFFFFFFu;
    m_enabledDmacMask = 0xFFFFFFFFu;
    m_currentThreadId = 0;
    m_rescheduleRequested = false;
    m_timeSliceExpired = false;
    m_insideInterrupt = false;
    m_pendingEeTimerInterrupts = 0u;
    m_eeCycle = 0u;
    m_sliceEndCycle = kDefaultTimeSliceCycles;
    m_stopRequested.store(false, std::memory_order_release);
    m_checkpointPending.store(false, std::memory_order_release);
    m_debugPublishCountdown = 0u;
    {
        std::lock_guard lock(m_eventMutex);
        m_events.clear();
        m_deadlines.clear();
        m_pendingInvocations.clear();
    }
    m_eventSequence = 0;
    m_invocationSequence = 0;
    m_vsyncTick = 0;
    m_vsyncFlagAddress = 0;
    m_vsyncTickAddress = 0;
    m_gsVSyncCallback = 0;
    m_gsVSyncCallbackGp = 0;
    m_gsVSyncCallbackSp = 0;
    m_runtime.memory().gs().vsyncTick.store(0u, std::memory_order_release);
    { extern std::atomic<uint64_t> *g_ps2xFenceCsr; g_ps2xFenceCsr = &m_runtime.memory().gs().csr; }   // netplay (ps2_memory.cpp)
    m_runtime.memory().resetEeTimers();

    GuestThread main{};
    main.id = kMainThreadId;
    main.context = mainContext;
    main.entry = mainContext.pc;
    // $sp is live execution state, not the stable initial stack descriptor
    // returned by ReferThreadStatus. SetupThread records that metadata.
    main.stack = 0u;
    main.gp = getRegU32(&mainContext, 28);
    main.initialPriority = 0;
    main.currentPriority = 0;
    main.status = EeThreadStatus::Ready;
    m_threads.emplace(main.id, std::move(main));
    m_readyQueues[0].push_back(kMainThreadId);
    scheduleEvent(m_eeCycle + kVBlankPeriodCycles,
                  std::chrono::steady_clock::now() + kVBlankPeriod,
                  EeEvent{EeEventType::VBlankStart, 0, 0});
    publishSnapshot();
}

void EeScheduler::run()
{
    assertExecutor();
    m_running.store(true, std::memory_order_release);

    while (!m_stopRequested.load(std::memory_order_acquire))
    {
        processPendingEvents();
        if (m_stopRequested.load(std::memory_order_acquire))
        {
            break;
        }

        if (m_currentThreadId == 0)
        {
            GuestThread *next = selectReady();
            if (!next && m_pendingInvocations.empty())
            {
                copyMainContextToRuntime();
                publishIdleDebugContext();
                publishSnapshot();
                waitForEvent();
                continue;
            }
            if (next)
            {
                makeRunning(*next);
            }
            else
            {
                GuestThread *owner = &acquireInvocationThread();
                GuestInvocation invocation = std::move(m_pendingInvocations.front());
                m_pendingInvocations.pop_front();
                owner->status = EeThreadStatus::Running;
                m_currentThreadId = owner->id;
                renewTimeSlice();
                if (getRegU32(&invocation.context, 29) == 0u)
                {
                    SET_GPR_U32(&invocation.context, 29, invocationStackTop());
                }
                owner->invocations.push_back(std::move(invocation));
            }
        }

        GuestThread *running = currentThread();
        assert(running != nullptr);
        if (running->resumeCompletion)
        {
            auto completion = std::move(running->resumeCompletion);
            running->resumeCompletion = {};
            try
            {
                completion(running->activeContext());
            }
            catch (const EeDispatcherTransfer &)
            {
            }
            if (m_currentThreadId == 0)
            {
                continue;
            }
        }
        R5900Context &context = running->activeContext();
        if (m_debugPublishCountdown == 0u)
        {
            copyMainContextToRuntime();
            publishSnapshot();
            m_debugPublishCountdown = kDebugPublishDispatchInterval - 1u;
        }
        else
        {
            --m_debugPublishCountdown;
        }

        publishDebugContext(context);
        g_ps2xCurCtx = &context; // for diagnostic hooks (guest PC on floating-point special cases)

        if (context.pc == 0u)
        {
            if (!running->invocations.empty())
            {
                GuestInvocation completed = std::move(running->invocations.back());
                running->invocations.pop_back();
                if (completed.onComplete)
                {
                    try
                    {
                        completed.onComplete(completed.context, running->activeContext());
                    }
                    catch (const EeDispatcherTransfer &)
                    {
                    }
                }
                continue;
            }
            {
                // Thread -1 (callback/interrupt context) ends like this many times per second in normal play: it filled the
                // play.log (~12000 lines per session) and cost log I/O. Real threads are always logged, -1 only at first.
                static std::atomic<unsigned> s_minusEins{0};
                if (running->id >= 0 || s_minusEins.fetch_add(1, std::memory_order_relaxed) < 3u)
                    std::fprintf(stderr, "[EE] thread %d ends (pc=0): ra=0x%08X sp=0x%08X v0=0x%08X a0=0x%08X\n", running->id,
                                 getRegU32(&context, 31), getRegU32(&context, 29), getRegU32(&context, 2), getRegU32(&context, 4));
            }
            if (std::getenv("PS2X_CALLRING"))
            {
                const uint32_t end = g_ps2xCallRingPos.load();
                for (uint32_t k = (end > 4096u ? end - 4096u : 0u); k < end; ++k)
                {
                    const PS2CallRingEntry &e = g_ps2xCallRing[k & 4095u];
                    if (e.ctx == &context) std::fprintf(stderr, "  [ring] 0x%08X -> 0x%08X sp=0x%08X\n", e.from, e.to, e.sp);
                }
            }
            makeDormant(*running);
            m_currentThreadId = 0;
            copyMainContextToRuntime();
            publishIdleDebugContext();
            publishSnapshot();
            continue;
        }

        if (!m_pendingInvocations.empty() && running->invocations.empty())
        {
            GuestInvocation invocation = std::move(m_pendingInvocations.front());
            m_pendingInvocations.pop_front();
            if (getRegU32(&invocation.context, 29) == 0u)
            {
                SET_GPR_U32(&invocation.context, 29, invocationStackTop());
            }
            running->invocations.push_back(std::move(invocation));
            continue;
        }

        if (!m_runtime.hasFunction(context.pc))
        {
            if (!running->invocations.empty())
            {
                context.pc = 0u;
            }
            else
            {
                m_runtime.reportMissingFunction(m_rdram,
                                                &context,
                                                context.pc,
                                                context.pc,
                                                PS2Runtime::GuestBranchKind::DirectJump,
                                                "EE scheduler");
                if (std::getenv("PS2X_CALLRING"))
                {   // research (11 Dec): the stack around sp at the bad jump
                    const uint32_t sp = getRegU32(&context, 29);
                    for (uint32_t a = (sp - 0x100u) & ~0xFu; a < sp + 0x200u; a += 16u)
                    {
                        uint32_t w[4]; std::memcpy(w, m_rdram + (a & 0x1FFFFF0u), 16);
                        std::fprintf(stderr, "  [stack] %08X: %08X %08X %08X %08X\n", a, w[0], w[1], w[2], w[3]);
                    }
                }
                if (std::getenv("PS2X_CALLRING"))
                {   // research (11 Dec, match-end hang): the calls of this thread before it jumped to a bad address
                    const uint32_t end = g_ps2xCallRingPos.load();
                    for (uint32_t k = (end > 4096u ? end - 4096u : 0u); k < end; ++k)
                    {
                        const PS2CallRingEntry &e = g_ps2xCallRing[k & 4095u];
                        if (e.ctx == &context) std::fprintf(stderr, "  [ring] 0x%08X -> 0x%08X sp=0x%08X\n", e.from, e.to, e.sp);
                    }
                }
                makeDormant(*running);
                m_currentThreadId = 0;
            }
            continue;
        }
        PS2Runtime::RecompiledFunction function = m_runtime.lookupFunction(context.pc);
        if (context.in_delay_slot)
        {
            static int delayReports = 0;
            if (delayReports < 50)
            {
                ++delayReports;
                std::fprintf(stderr, "[EE sched] resuming thread %d inside a delay slot: pc=0x%08X branch_pc=0x%08X sp=0x%08X ra=0x%08X\n",
                             running->id, context.pc, context.branch_pc, getRegU32(&context, 29), getRegU32(&context, 31));
            }
        }

        if (checkpointDue(ps2xEeCallCycles()))
        {
            continue;
        }

        try
        {
            m_insideInterrupt = !running->invocations.empty() && running->invocations.back().kind == GuestInvocationKind::Interrupt;
            m_guestExecuting.store(true, std::memory_order_release);
            // Return through longjmp (thread switch) or normally: treat both the same here. Previously an exception
            // was thrown here "for uniformity" - that cost the expensive unwinder on every switch.
            (void)callGuest(function, context);
            m_guestExecuting.store(false, std::memory_order_release);
            m_insideInterrupt = false;
        }
        catch (const EeDispatcherTransfer &)
        {
            m_guestExecuting.store(false, std::memory_order_release);
            m_insideInterrupt = false;
        }
        catch (...)
        {
            m_guestExecuting.store(false, std::memory_order_release);
            m_running.store(false, std::memory_order_release);
            publishSnapshot();
            throw;
        }

        processPendingEvents();
        if (m_rescheduleRequested && m_currentThreadId != 0)
        {
            GuestThread *preempted = currentThread();
            assert(preempted != nullptr);
            enqueueReady(*preempted, !m_timeSliceExpired);
            m_currentThreadId = 0;
            m_rescheduleRequested = false;
            m_timeSliceExpired = false;
        }
    }

    m_guestExecuting.store(false, std::memory_order_release);
    m_running.store(false, std::memory_order_release);
    copyMainContextToRuntime();
    publishSnapshot();
}

void EeScheduler::requestStop()
{
    m_stopRequested.store(true, std::memory_order_release);
    m_checkpointPending.store(true, std::memory_order_release);
    m_eventCv.notify_all();
}

void EeScheduler::postEvent(EeEvent event)
{
    if (event.type == EeEventType::Stop)
    {
        requestStop();
        return;
    }

    {
        std::lock_guard lock(m_eventMutex);
        m_events.push_back(event);
        m_checkpointPending.store(true, std::memory_order_release);
    }
    m_eventCv.notify_one();
}

extern std::atomic<uint32_t> g_ps2xVif1DlPlan, g_ps2xVif1DlSeq;   // PS2X_DL_ZYKLEN, defined further down
static uint64_t ps2xDlZyklen();

bool EeScheduler::checkpointDue(uint32_t cycles) noexcept
{
    accountCycles(cycles);

    // 24 Dec 2026 (game froze while joining an online match): a checkpoint makes every game function on the way return
    // half-way, the rest runs later. Inside a hook's own game call that left the call undone, and a hook that draws after the
    // game's function (loading picture) then used the stack the unfinished function still needed. So while such a hook works
    // no checkpoint is reported, the pending event waits for the next one. Limit 0.1 s of game time, for loops that wait.
    if (__builtin_expect(g_ps2xHostRuf > 0, 0) && !m_stopRequested.load(std::memory_order_acquire))
    {
        if (g_ps2xHostRufSeit == 0u) g_ps2xHostRufSeit = m_eeCycle + 1u;
        if (m_eeCycle < g_ps2xHostRufSeit + 29'491'200u) return false;
    }

    if (m_checkpointPending.load(std::memory_order_acquire) ||
        m_stopRequested.load(std::memory_order_acquire))
    {
        return true;
    }

    const uint64_t nextEventCycle = m_nextDeadlineCycle.load(std::memory_order_acquire);
    if (nextEventCycle != 0u && m_eeCycle >= nextEventCycle)
    {
        m_checkpointPending.store(true, std::memory_order_release);
        return true;
    }

    if (m_eeCycle < m_sliceEndCycle)
    {
        return false;
    }

    const GuestThread *running = currentThread();
    if (running != nullptr && hasReadyAtOrAbovePriority(running->currentPriority))
    {
        m_rescheduleRequested = true;
        m_timeSliceExpired = true;
        return true;
    }

    renewTimeSlice();
    return false;
}

uint64_t EeScheduler::fastBudget() const noexcept
{
    if (m_checkpointPending.load(std::memory_order_relaxed) || m_stopRequested.load(std::memory_order_relaxed)) return 0u;
    static const uint64_t batch = [] { const char *e = std::getenv("PS2X_EE_BATCH"); return e && *e ? std::strtoull(e, nullptr, 10) : 128ull; }();
    uint64_t b = batch > m_batchCycles ? batch - m_batchCycles : 0u;
    const uint64_t d = m_nextDeadlineCycle.load(std::memory_order_relaxed);
    if (d != 0u) b = std::min<uint64_t>(b, d > m_eeCycle ? d - m_eeCycle : 0u);
    b = std::min<uint64_t>(b, m_sliceEndCycle > m_eeCycle ? m_sliceEndCycle - m_eeCycle : 0u);
    return b;
}

static thread_local bool t_ps2xTaktRoh = false;   // idle skip up to a deadline: count unscaled (PS2X_EE_TAKT)
void EeScheduler::accountCycles(uint32_t cycles) noexcept
{
    // 18 Dec 2026 (matches drop to every second frame, "drawn 125 of 250", also with PCSX2's GS: the game's frame takes more
    // EE cycles than one VBlank holds, as on a real PS2): like PCSX2's "EE Cycle Rate" overclock (PCSX2 forum: "the game locks
    // itself to 30 when things get messy, 130 % helps a lot"), PS2X_EE_TAKT=<percent> counts fewer cycles per block, so more
    // game work fits into a VBlank. 100 = PS2 timing. The remainder is carried, so the rate is exact over time.
    static const uint64_t taktProzent = [] { const char *e = std::getenv("PS2X_EE_TAKT"); const long v = e && *e ? std::atol(e) : 100L; return static_cast<uint64_t>(v < 50 ? 50 : (v > 400 ? 400 : v)); }();
    uint64_t elapsed = std::max<uint64_t>(1u, cycles);
    if (taktProzent != 100u && !t_ps2xTaktRoh)
    {
        static thread_local uint64_t rest = 0;
        const uint64_t z = elapsed * 100u + rest;
        elapsed = z / taktProzent; rest = z % taktProzent;
        if (elapsed == 0u) return;
    }
    m_eeCycle += elapsed;
    // Catch up EE timers and IOP in batches instead of at every basic block (an IOP scheduler pass per call was expensive).
    // Hoechstens PS2X_EE_BATCH EE-Takte (Standard 128, ~0,4 us PS2-Zeit) Verzug.
    static const uint64_t batch = [] { const char *e = std::getenv("PS2X_EE_BATCH"); return e && *e ? std::strtoull(e, nullptr, 10) : 128ull; }();
    m_batchCycles += elapsed;
    if (m_batchCycles < batch)
        return;
    if (const uint32_t plan = g_ps2xVif1DlPlan.load(std::memory_order_relaxed); plan != 0u && ps2xDlZyklen() != 0u)
    {
        g_ps2xVif1DlPlan.store(0u, std::memory_order_relaxed);
        const uint64_t z = ps2xDlZyklen();
        scheduleEvent(m_eeCycle + z, std::chrono::steady_clock::now() + eeCyclesToHostDuration(z), EeEvent{EeEventType::Dmac, 0x9000u, plan});
    }
    const uint64_t step = m_batchCycles;
    m_batchCycles = 0;
    m_pendingEeTimerInterrupts |= m_runtime.memory().advanceEeTimers(step);
    m_runtime.advanceIopEeCycles(step);
    if (m_pendingEeTimerInterrupts != 0u)
    {
        m_checkpointPending.store(true, std::memory_order_release);
    }
}

bool EeScheduler::isExecutingGuest() const noexcept
{
    return m_guestExecuting.load(std::memory_order_acquire);
}

void EeScheduler::setupCurrentThread(uint32_t stack, uint32_t stackSize, uint32_t gp)
{
    assertExecutor();
    GuestThread *target = currentThread();
    if (!target)
    {
        return;
    }

    target->stack = stack;
    target->stackSize = stackSize;
    target->gp = gp;
    publishSnapshot();
}

int EeScheduler::createThread(const EeThreadCreateParams &params)
{
    assertExecutor();
    if (params.priority < 1 || params.priority >= kPriorityCount)
    {
        return KE_ILLEGAL_PRIORITY;
    }

    const int id = allocateThreadId();
    if (id == 0)
    {
        return KE_ERROR;
    }

    GuestThread thread{};
    thread.id = id;
    thread.entry = params.entry;
    thread.stack = params.stack;
    thread.stackSize = params.stackSize;
    thread.gp = params.gp;
    thread.attr = params.attr;
    thread.option = params.option;
    thread.initialPriority = params.priority;
    thread.currentPriority = params.priority;
    thread.status = EeThreadStatus::Dormant;
    m_threads.emplace(id, std::move(thread));
    publishSnapshot();
    return id;
}

int EeScheduler::deleteThread(int id, uint32_t &ownedStack)
{
    assertExecutor();
    ownedStack = 0;
    if (id <= kMainThreadId)
    {
        return KE_ILLEGAL_THID;
    }
    auto it = m_threads.find(id);
    if (it == m_threads.end())
    {
        return KE_UNKNOWN_THID;
    }
    if (it->second.status != EeThreadStatus::Dormant)
    {
        return KE_NOT_DORMANT;
    }
    if (it->second.ownsStack)
    {
        ownedStack = it->second.stack;
    }
    m_threads.erase(it);
    // Free the callback stacks of the deleted thread (otherwise they keep growing into game data on every restart)
    for (auto st = m_invocationStackTops.begin(); st != m_invocationStackTops.end();)
    {
        if (static_cast<int>(st->first >> 32u) == id)
        {
            m_freeInvocationStackTops.push_back(st->second);
            st = m_invocationStackTops.erase(st);
        }
        else
        {
            ++st;
        }
    }
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::startThread(int id, uint32_t arg, const R5900Context &caller, bool interruptSafe)
{
    assertExecutor();
    GuestThread *target = thread(id);
    if (!target)
    {
        return KE_UNKNOWN_THID;
    }
    if (target->status != EeThreadStatus::Dormant)
    {
        return KE_NOT_DORMANT;
    }

    target->context = R5900Context{};
    // VF0 is hardwired to (0,0,0,1) on the VU; R5900Context's constructor zeroes it, so every thread
    // other than the boot thread used to see vf0.w == 0 (breaks e.g. 1-x*x via vsub from vf0).
    target->context.vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
    target->context.vu0_r = _mm_castsi128_ps(_mm_set1_epi32(0x3F800000));
    target->context.pc = target->entry;
    target->arg = arg;
    target->suspendCount = 0;
    target->wakeupCount = 0;
    target->wait = {};
    SET_GPR_U32(&target->context, 4, arg);
    SET_GPR_U32(&target->context, 28, target->gp != 0u ? target->gp : getRegU32(&caller, 28));
    const uint32_t stackTop = target->stack != 0u
                                  ? (target->stack + target->stackSize) & ~0xFu
                                  : getRegU32(&caller, 29);
    SET_GPR_U32(&target->context, 29, stackTop);
    SET_GPR_U32(&target->context, 31, 0u);
    enqueueReady(*target);
    requestPreemptionIfHigher(*target, interruptSafe);
    publishSnapshot();
    return KE_OK;
}

[[noreturn]] void EeScheduler::exitCurrent(bool deleteThreadRecord)
{
    assertExecutor();
    GuestThread *exiting = currentThread();
    assert(exiting != nullptr);
    const int id = exiting->id;
    const uint32_t ownedStack = deleteThreadRecord && exiting->ownsStack ? exiting->stack : 0u;
    makeDormant(*exiting);
    m_currentThreadId = 0;
    if (deleteThreadRecord && id != kMainThreadId)
    {
        m_threads.erase(id);
    }
    if (ownedStack != 0u)
    {
        m_runtime.guestFree(ownedStack);
    }
    publishSnapshot();
    g_eeThrowCount[0].fetch_add(1, std::memory_order_relaxed);
    throw EeDispatcherTransfer{};
}

int EeScheduler::terminateThread(int id, uint32_t &ownedStack, bool interruptSafe)
{
    assertExecutor();
    ownedStack = 0;
    if (id == 0 || id == m_currentThreadId)
    {
        return KE_ILLEGAL_THID;
    }
    GuestThread *target = thread(id);
    if (!target)
    {
        return KE_UNKNOWN_THID;
    }
    if (target->status == EeThreadStatus::Dormant)
    {
        return KE_DORMANT;
    }
    if (target->ownsStack)
    {
        ownedStack = target->stack;
        target->ownsStack = false;
    }
    makeDormant(*target);
    (void)interruptSafe;
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::suspendThread(int id, bool interruptSafe)
{
    assertExecutor();
    if (id == 0)
    {
        id = m_currentThreadId;
    }
    GuestThread *target = thread(id);
    if (!target)
    {
        return KE_UNKNOWN_THID;
    }
    if (target->status == EeThreadStatus::Dormant)
    {
        return KE_DORMANT;
    }

    ++target->suspendCount;
    switch (target->status)
    {
    case EeThreadStatus::Running:
        target->status = EeThreadStatus::Suspended;
        m_currentThreadId = 0;
        m_rescheduleRequested = true;
        break;
    case EeThreadStatus::Ready:
        removeReady(*target);
        target->status = EeThreadStatus::Suspended;
        break;
    case EeThreadStatus::Waiting:
        target->status = EeThreadStatus::WaitingSuspended;
        break;
    case EeThreadStatus::WaitingSuspended:
    case EeThreadStatus::Suspended:
        break;
    case EeThreadStatus::Dormant:
        break;
    }
    if (interruptSafe && m_insideInterrupt)
    {
        m_rescheduleRequested = true;
    }
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::resumeThread(int id, bool interruptSafe)
{
    assertExecutor();
    if (id == 0)
    {
        return KE_ILLEGAL_THID;
    }
    GuestThread *target = thread(id);
    if (!target)
    {
        return KE_UNKNOWN_THID;
    }
    if (target->suspendCount == 0)
    {
        return KE_NOT_SUSPEND;
    }
    --target->suspendCount;
    if (target->suspendCount != 0)
    {
        return KE_OK;
    }
    if (target->status == EeThreadStatus::WaitingSuspended)
    {
        target->status = EeThreadStatus::Waiting;
    }
    else if (target->status == EeThreadStatus::Suspended)
    {
        enqueueReady(*target);
        requestPreemptionIfHigher(*target, interruptSafe);
    }
    publishSnapshot();
    return KE_OK;
}

void EeScheduler::sleepCurrent()
{
    assertExecutor();
    GuestThread *self = currentThread();
    assert(self != nullptr);
    if (self->wakeupCount != 0u)
    {
        --self->wakeupCount;
        setReturnS32(&self->activeContext(), KE_OK);
        return;
    }
    blockCurrent(EeWaitState{EeWaitReason::Sleep, std::monostate{}});
}

int EeScheduler::wakeupThread(int id, bool interruptSafe)
{
    assertExecutor();
    if (id == 0 || id == m_currentThreadId)
    {
        return KE_ILLEGAL_THID;
    }
    GuestThread *target = thread(id);
    if (!target)
    {
        return KE_UNKNOWN_THID;
    }
    if (target->status == EeThreadStatus::Dormant)
    {
        return KE_DORMANT;
    }
    if ((target->status == EeThreadStatus::Waiting || target->status == EeThreadStatus::WaitingSuspended) &&
        target->wait.reason == EeWaitReason::Sleep)
    {
        makeReady(*target, KE_OK, interruptSafe);
    }
    else
    {
        ++target->wakeupCount;
    }
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::cancelWakeup(int id)
{
    assertExecutor();
    if (id == 0)
    {
        id = m_currentThreadId;
    }
    GuestThread *target = thread(id);
    if (!target)
    {
        return KE_UNKNOWN_THID;
    }
    const int old = static_cast<int>(target->wakeupCount);
    target->wakeupCount = 0;
    publishSnapshot();
    return old;
}

int EeScheduler::changePriority(int id, int priority, bool interruptSafe, int &oldPriority)
{
    assertExecutor();
    if (priority < 1 || priority >= kPriorityCount)
    {
        return KE_ILLEGAL_PRIORITY;
    }
    if (id == 0)
    {
        id = m_currentThreadId;
    }
    GuestThread *target = thread(id);
    if (!target)
    {
        return KE_UNKNOWN_THID;
    }
    oldPriority = target->currentPriority;
    if (target->status == EeThreadStatus::Ready)
    {
        removeReady(*target);
        target->currentPriority = priority;
        enqueueReady(*target);
        requestPreemptionIfHigher(*target, interruptSafe);
    }
    else
    {
        target->currentPriority = priority;
        if (target->status == EeThreadStatus::Running)
        {
            for (int p = 0; p < target->currentPriority; ++p)
            {
                if (!m_readyQueues[p].empty())
                {
                    m_rescheduleRequested = true;
                    break;
                }
            }
        }
    }
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::rotateReadyQueue(int priority, bool interruptSafe)
{
    assertExecutor();
    if (priority == 0)
    {
        const GuestThread *self = currentThread();
        priority = self ? self->currentPriority : 0;
    }
    if (priority < 0 || priority >= kPriorityCount)
    {
        return KE_ILLEGAL_PRIORITY;
    }

    GuestThread *self = currentThread();
    if (self && self->currentPriority == priority)
    {
        enqueueReady(*self);
        m_currentThreadId = 0;
        m_rescheduleRequested = true;
    }
    else
    {
        auto &queue = m_readyQueues[priority];
        if (queue.size() > 1u)
        {
            const int head = queue.front();
            queue.pop_front();
            queue.push_back(head);
        }
    }
    (void)interruptSafe;
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::releaseWait(int id, bool interruptSafe)
{
    assertExecutor();
    if (id == 0)
    {
        return KE_ILLEGAL_THID;
    }
    GuestThread *target = thread(id);
    if (!target)
    {
        return KE_UNKNOWN_THID;
    }
    if (target->status != EeThreadStatus::Waiting && target->status != EeThreadStatus::WaitingSuspended)
    {
        return KE_NOT_WAIT;
    }
    removeFromWaitObject(*target);
    makeReady(*target, KE_RELEASE_WAIT, interruptSafe);
    publishSnapshot();
    return KE_OK;
}

bool EeScheduler::callGuest(void (*fn)(uint8_t *, R5900Context *, PS2Runtime *), R5900Context &context)
{
    std::jmp_buf jb;
    void *const prev = m_dispatchJmp;
    if (PS2X_SETJMP(jb) != 0)
    {
        m_dispatchJmp = prev;
        g_ps2xHostRuf = 0;   // a longjmp skipped the hooks' guards
        return false;
    }
    m_dispatchJmp = &jb;
    fn(m_rdram, &context, &m_runtime);
    m_dispatchJmp = prev;
    return true;
}

void EeScheduler::transferToDispatcher()
{
    static const bool useThrow = std::getenv("PS2X_EE_THROW") != nullptr;
    if (m_dispatchJmp && !useThrow)
        PS2X_LONGJMP(*static_cast<std::jmp_buf *>(m_dispatchJmp), 1);
    throw EeDispatcherTransfer{};
}

// 11 Dec 2026 (match-end hang): a hook that calls game functions from C++ (menu drawing, lobby items) with a made-up
// return address must not be preempted inside them: the thread switch unwinds the hook's C++ frames and later resumes
// the game function, which then returns to the made-up address with the hook's stack (thread 3 died at 0x8 / 0xF900).
// While g_ps2xHostRuf > 0 a requested switch waits until the hook is done (the next syscall after it switches).

void EeScheduler::transferIfRequested(bool interruptSafe)
{
    assertExecutor();
    if (interruptSafe || m_insideInterrupt || !m_rescheduleRequested)
    {
        return;
    }
    if (g_ps2xHostRuf > 0)
    {
        g_eeThrowCount[5].fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (m_currentThreadId != 0)
    {
        GuestThread *self = currentThread();
        assert(self != nullptr);
        enqueueReady(*self, true);
        m_currentThreadId = 0;
    }
    m_rescheduleRequested = false;
    m_timeSliceExpired = false;
    publishSnapshot();
    g_eeThrowCount[1].fetch_add(1, std::memory_order_relaxed);
    transferToDispatcher();
}

int EeScheduler::createSemaphore(int initCount, int maxCount, uint32_t attr, uint32_t option)
{
    assertExecutor();
    if (maxCount <= 0 || initCount < 0 || initCount > maxCount)
    {
        return KE_ERROR;
    }
    const int id = allocatePositiveId(m_nextSemaphoreId, m_semaphores);
    if (id == 0)
    {
        return KE_ERROR;
    }
    EeSemaphore semaphore{};
    semaphore.id = id;
    semaphore.count = initCount;
    semaphore.maxCount = maxCount;
    semaphore.initCount = initCount;
    semaphore.attr = attr;
    semaphore.option = option;
    m_semaphores.emplace(id, std::move(semaphore));
    publishSnapshot();
    return id;
}

int EeScheduler::deleteSemaphore(int id, bool interruptSafe)
{
    assertExecutor();
    auto it = m_semaphores.find(id);
    if (it == m_semaphores.end())
    {
        return KE_UNKNOWN_SEMID;
    }
    std::deque<int> waiters = std::move(it->second.waiters);
    m_semaphores.erase(it);
    for (const int threadId : waiters)
    {
        if (GuestThread *waiter = thread(threadId))
        {
            makeReady(*waiter, KE_WAIT_DELETE, interruptSafe);
        }
    }
    publishSnapshot();
    return id;
}

int EeScheduler::signalSemaphore(int id, bool interruptSafe)
{
    assertExecutor();
    EeSemaphore *object = semaphore(id);
    if (!object)
    {
        return KE_UNKNOWN_SEMID;
    }
    if (!object->waiters.empty())
    {
        const int waiterId = object->waiters.front();
        object->waiters.pop_front();
        GuestThread *waiter = thread(waiterId);
        assert(waiter != nullptr);
        makeReady(*waiter, id, interruptSafe);
        publishSnapshot();
        return id;
    }
    if (object->count == object->maxCount)
    {
        return KE_SEMA_OVF;
    }
    ++object->count;
    publishSnapshot();
    return id;
}

int EeScheduler::pollSemaphore(int id)
{
    assertExecutor();
    EeSemaphore *object = semaphore(id);
    if (!object)
    {
        return KE_UNKNOWN_SEMID;
    }
    if (object->count == 0)
    {
        return KE_SEMA_ZERO;
    }
    --object->count;
    publishSnapshot();
    return id;
}

void EeScheduler::waitSemaphore(int id)
{
    assertExecutor();
    EeSemaphore *object = semaphore(id);
    if (!object)
    {
        GuestThread *self = currentThread();
        assert(self != nullptr);
        setReturnS32(&self->activeContext(), KE_UNKNOWN_SEMID);
        return;
    }
    if (object->count != 0)
    {
        --object->count;
        GuestThread *self = currentThread();
        assert(self != nullptr);
        setReturnS32(&self->activeContext(), id);
        publishSnapshot();
        return;
    }
    GuestThread *self = currentThread();
    assert(self != nullptr);
    object->waiters.push_back(self->id);
    blockCurrent(EeWaitState{EeWaitReason::Semaphore, EeSemaphoreWait{id}});
}

int EeScheduler::createEventFlag(uint32_t initialBits, uint32_t attr, uint32_t option)
{
    assertExecutor();
    const int id = allocatePositiveId(m_nextEventFlagId, m_eventFlags);
    if (id == 0)
    {
        return KE_ERROR;
    }
    EeEventFlag flag{};
    flag.id = id;
    flag.attr = attr;
    flag.option = option;
    flag.initBits = initialBits;
    flag.bits = initialBits;
    m_eventFlags.emplace(id, std::move(flag));
    publishSnapshot();
    return id;
}

int EeScheduler::deleteEventFlag(int id, bool interruptSafe)
{
    assertExecutor();
    auto it = m_eventFlags.find(id);
    if (it == m_eventFlags.end())
    {
        return KE_UNKNOWN_EVFID;
    }
    std::deque<int> waiters = std::move(it->second.waiters);
    m_eventFlags.erase(it);
    for (const int threadId : waiters)
    {
        if (GuestThread *waiter = thread(threadId))
        {
            makeReady(*waiter, KE_WAIT_DELETE, interruptSafe);
        }
    }
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::setEventFlag(int id, uint32_t bits, bool interruptSafe)
{
    assertExecutor();
    EeEventFlag *flag = eventFlag(id);
    if (!flag)
    {
        return KE_UNKNOWN_EVFID;
    }
    flag->bits |= bits;
    finishEventWaiters(*flag, interruptSafe);
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::clearEventFlag(int id, uint32_t mask)
{
    assertExecutor();
    EeEventFlag *flag = eventFlag(id);
    if (!flag)
    {
        return KE_UNKNOWN_EVFID;
    }
    flag->bits &= mask;
    publishSnapshot();
    return KE_OK;
}

int EeScheduler::pollEventFlag(int id, uint32_t bits, uint32_t mode, uint32_t &observedBits)
{
    assertExecutor();
    EeEventFlag *flag = eventFlag(id);
    if (!flag)
    {
        return KE_UNKNOWN_EVFID;
    }
    if (!eventCondition(flag->bits, bits, mode))
    {
        return KE_EVF_COND;
    }
    observedBits = flag->bits;
    if ((mode & WEF_CLEAR_ALL) != 0u)
    {
        flag->bits = 0;
    }
    else if ((mode & WEF_CLEAR) != 0u)
    {
        flag->bits &= ~bits;
    }
    publishSnapshot();
    return KE_OK;
}

void EeScheduler::waitEventFlag(int id, uint32_t bits, uint32_t mode, uint32_t resultAddress)
{
    assertExecutor();
    EeEventFlag *flag = eventFlag(id);
    GuestThread *self = currentThread();
    assert(self != nullptr);
    if (!flag)
    {
        setReturnS32(&self->activeContext(), KE_UNKNOWN_EVFID);
        return;
    }
    if (eventCondition(flag->bits, bits, mode))
    {
        const uint32_t observed = flag->bits;
        writeGuestU32(resultAddress, observed);
        if ((mode & WEF_CLEAR_ALL) != 0u)
        {
            flag->bits = 0;
        }
        else if ((mode & WEF_CLEAR) != 0u)
        {
            flag->bits &= ~bits;
        }
        setReturnS32(&self->activeContext(), KE_OK);
        publishSnapshot();
        return;
    }
    flag->waiters.push_back(self->id);
    blockCurrent(EeWaitState{EeWaitReason::EventFlag,
                             EeEventFlagWait{id, bits, mode, resultAddress}});
}

int EeScheduler::setAlarm(uint16_t ticks,
                          uint32_t handler,
                          uint32_t argument,
                          uint32_t gp,
                          uint32_t sp)
{
    assertExecutor();
    if (handler == 0u || !m_runtime.hasFunction(handler))
    {
        return KE_ERROR;
    }
    const int id = allocatePositiveId(m_nextAlarmId, m_alarms);
    if (id == 0)
    {
        return KE_ERROR;
    }
    m_alarms.emplace(id, EeAlarm{id, ticks, handler, argument, gp, sp});
    const uint64_t tickCount = ticks == 0u ? 1u : static_cast<uint64_t>(ticks);
    scheduleEvent(m_eeCycle + tickCount * kAlarmTickCycles,
                  std::chrono::steady_clock::now() + std::chrono::microseconds(tickCount * kAlarmTickMicroseconds),
                  EeEvent{EeEventType::Alarm, static_cast<uint32_t>(id), 0});
    return id;
}

int EeScheduler::cancelAlarm(int id)
{
    assertExecutor();
    if (m_alarms.erase(id) == 0u)
    {
        return KE_ERROR;
    }
    {
        std::lock_guard lock(m_eventMutex);
        std::erase_if(m_deadlines, [id](const ScheduledEvent &scheduled)
                      { return scheduled.event.type == EeEventType::Alarm &&
                               scheduled.event.id == static_cast<uint32_t>(id); });
        updateNextDeadline();
    }
    return KE_OK;
}

void EeScheduler::queueInvocation(GuestInvocation invocation)
{
    assertExecutor();
    invocation.sequence = ++m_invocationSequence;
    m_pendingInvocations.push_back(std::move(invocation));
    m_checkpointPending.store(true, std::memory_order_release);
}

[[noreturn]] void EeScheduler::invokeCurrent(GuestInvocation invocation)
{
    assertExecutor();
    GuestThread *owner = currentThread();
    assert(owner != nullptr);
    if (getRegU32(&invocation.context, 29) == 0u)
    {
        SET_GPR_U32(&invocation.context, 29, invocationStackTop());
    }
    invocation.sequence = ++m_invocationSequence;
    owner->invocations.push_back(std::move(invocation));
    publishSnapshot();
    g_eeThrowCount[2].fetch_add(1, std::memory_order_relaxed);
    throw EeDispatcherTransfer{};
}

[[noreturn]] void EeScheduler::invokeCurrentSequence(std::vector<GuestInvocation> invocations)
{
    assertExecutor();
    GuestThread *owner = currentThread();
    assert(owner != nullptr);
    assert(!invocations.empty());
    for (auto it = invocations.rbegin(); it != invocations.rend(); ++it)
    {
        if (getRegU32(&it->context, 29) == 0u)
        {
            SET_GPR_U32(&it->context, 29, invocationStackTop());
        }
        it->sequence = ++m_invocationSequence;
        owner->invocations.push_back(std::move(*it));
    }
    publishSnapshot();
    g_eeThrowCount[3].fetch_add(1, std::memory_order_relaxed);
    throw EeDispatcherTransfer{};
}

bool EeScheduler::hasInvocation(GuestInvocationKind kind, uint64_t tag) const
{
    const GuestThread *owner = currentThread();
    if (!owner)
    {
        return false;
    }
    return std::any_of(owner->invocations.begin(), owner->invocations.end(),
                       [kind, tag](const GuestInvocation &invocation)
                       {
                           return invocation.kind == kind && invocation.tag == tag;
                       });
}

uint32_t EeScheduler::invocationStackTop()
{
    assertExecutor();
    const GuestThread *owner = currentThread();
    if (!owner)
    {
        throw std::logic_error("EE invocation stack requested without a current guest context");
    }
    const size_t depth = owner ? owner->invocations.size() : 0u;
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(owner->id)) << 32u) |
                         static_cast<uint32_t>(depth);
    const auto existing = m_invocationStackTops.find(key);
    if (existing != m_invocationStackTops.end())
    {
        return existing->second;
    }
    constexpr uint32_t kInvocationStackSize = 0x4000u;
    if (!m_freeInvocationStackTops.empty())
    {
        const uint32_t reused = m_freeInvocationStackTops.back();
        m_freeInvocationStackTops.pop_back();
        m_invocationStackTops.emplace(key, reused);
        return reused;
    }
    const uint32_t top = m_runtime.reserveAsyncCallbackStack(kInvocationStackSize, 16u);
    if (top == 0u)
    {
        throw std::runtime_error("EE invocation stack space exhausted");
    }
    m_invocationStackTops.emplace(key, top);
    return top;
}

int EeScheduler::addIrqHandler(bool dmac,
                               uint32_t cause,
                               uint32_t handler,
                               bool append,
                               uint32_t argument,
                               uint32_t gp,
                               uint32_t sp)
{
    assertExecutor();
    auto &handlers = dmac ? m_dmacHandlers : m_intcHandlers;
    int &nextId = dmac ? m_nextDmacHandlerId : m_nextIntcHandlerId;
    const int id = allocatePositiveId(nextId, handlers);
    if (id == 0)
    {
        return KE_ERROR;
    }
    int &head = dmac ? m_dmacHeadOrder : m_intcHeadOrder;
    int &tail = dmac ? m_dmacTailOrder : m_intcTailOrder;
    handlers.emplace(id,
                     EeIrqHandler{id,
                                  cause,
                                  handler,
                                  argument,
                                  gp,
                                  sp,
                                  true,
                                  append ? ++tail : --head});
    return id;
}

int EeScheduler::removeIrqHandler(bool dmac, uint32_t cause, int id)
{
    assertExecutor();
    auto &handlers = dmac ? m_dmacHandlers : m_intcHandlers;
    auto it = handlers.find(id);
    if (it != handlers.end() && it->second.cause == cause)
    {
        handlers.erase(it);
    }
    return KE_OK;
}

int EeScheduler::setIrqHandlerEnabled(bool dmac, int id, bool enabled)
{
    assertExecutor();
    auto &handlers = dmac ? m_dmacHandlers : m_intcHandlers;
    auto it = handlers.find(id);
    if (it != handlers.end())
    {
        it->second.enabled = enabled;
    }
    return KE_OK;
}

// ps2x (TS2): DMAC channels that finished while their interrupt was masked. On real hardware the
// CIS bit in D_STAT stays set and fires as soon as EnableDmac sets the mask (TS2 starts a GS download and only
// calls EnableDmac(1) afterwards). Writing 1 to D_STAT (acknowledge) clears the marker (ps2_memory.cpp).
std::atomic<uint32_t> g_ps2xDmacPending{0};
std::atomic<bool> g_ps2xVif1DownloadPending{false};   // GS download in progress (ps2_memory.cpp), done at the next VBlank event



// ps2x (TS2): delayed done notification of a VIF1 GS download (see ps2_memory.cpp)
std::atomic<void *> g_ps2xVif1DownloadTicket{nullptr};   // asynchronous GS download (ps2_memory.cpp), wait for it here
std::atomic<void *> g_ps2xVif1DownloadAlt{nullptr};   // PS2X_DL_SPAET: previous download still on its way, waited for before the next
// PS2X_DL_ZYKLEN=<EE cycles> (9 Dec): a VIF1 GS download reports done after this many EE cycles (like a real transfer,
// PCSX2 finishes it right away) instead of at the next VBlank edge; 0 = old behaviour (done at the next VBlank edge). ps2_memory.cpp raises the plan flag
// with a sequence number, accountCycles() turns it into a scheduler event.
std::atomic<uint32_t> g_ps2xVif1DlPlan{0}, g_ps2xVif1DlSeq{0};
// Default 300000 cycles (~1 ms, PCSX2 finishes the read at once): Chicago 63/21/48/40/53 slow frames per 10 s -> 0 (j3752).
static uint64_t ps2xDlZyklen() { static const uint64_t z = [] { const char *e = std::getenv("PS2X_DL_ZYKLEN"); return e && *e ? std::strtoull(e, nullptr, 10) : 300000ull; }(); return z; }
void ps2xGsBridgeReadFifoWait(void *ticket);
static void ps2xFinishVif1Download(PS2Runtime &rt, EeScheduler &ee)
{
    if (!g_ps2xVif1DownloadPending.exchange(false)) return;
    if (void *t = g_ps2xVif1DownloadTicket.exchange(nullptr))
    {
        // PS2X_DL_SPAET=1 (test, 9 Dec): do not hold the game thread until the GPU has finished the frame; the channel
        // reports done now and the copy lands a moment later (TS2: lamp occlusion one frame late). The ticket is waited
        // for before the next download (ps2_memory.cpp), by then the GPU is long done.
        static const bool spaet = [] { const char *e = std::getenv("PS2X_DL_SPAET"); return e && *e == '1'; }();
        extern std::atomic<void *> g_ps2xVif1DownloadAlt;
        if (spaet) { if (void *alt = g_ps2xVif1DownloadAlt.exchange(t)) ps2xGsBridgeReadFifoWait(alt); }
        else ps2xGsBridgeReadFifoWait(t);   // the data must be in EE RAM before the channel reports done
    }
    {
        static const bool s_dl = std::getenv("PS2X_DLLOG") != nullptr;
        static int n = 0;
        if (s_dl && ++n % 30 == 0) std::fprintf(stderr, "[ps2x] VIF1 download done #%d pending=0x%X\n", n, g_ps2xDmacPending.load());
    }
    rt.memory().completeDmacChannel(0x10009000u, 1u);
    for (uint32_t c : rt.memory().consumeCompletedDmacCauses()) ee.dispatchIrq(true, c);
}
int EeScheduler::setIrqCauseEnabled(bool dmac, uint32_t cause, bool enabled)
{
    assertExecutor();
    bool deliverPending = false;
    if (cause < 32u)
    {
        uint32_t &mask = dmac ? m_enabledDmacMask : m_enabledIntcMask;
        if (enabled)
        {
            deliverPending = dmac && (mask & (1u << cause)) == 0u &&
                             (g_ps2xDmacPending.fetch_and(~(1u << cause)) & (1u << cause)) != 0u;
            mask |= 1u << cause;
        }
        else
        {
            mask &= ~(1u << cause);
        }
    }
    if (deliverPending)
        dispatchIrq(true, cause);
    return KE_OK;
}

void EeScheduler::dispatchIrq(bool dmac, uint32_t cause)
{
    assertExecutor();
    const uint32_t mask = dmac ? m_enabledDmacMask : m_enabledIntcMask;
    if (cause < 32u && (mask & (1u << cause)) == 0u)
    {
        if (dmac && cause < 10u)
            g_ps2xDmacPending.fetch_or(1u << cause);   // remember until EnableDmac or acknowledge (see above)
        return;
    }
    const auto &handlers = dmac ? m_dmacHandlers : m_intcHandlers;
    std::vector<EeIrqHandler> matching;
    for (const auto &[id, handler] : handlers)
    {
        (void)id;
        if (handler.enabled && handler.cause == cause && handler.handler != 0u &&
            m_runtime.hasFunction(handler.handler))
        {
            matching.push_back(handler);
        }
    }
    std::sort(matching.begin(), matching.end(), [](const EeIrqHandler &left, const EeIrqHandler &right)
              { return left.order < right.order; });
    for (const EeIrqHandler &handler : matching)
    {
        GuestInvocation invocation{};
        invocation.kind = GuestInvocationKind::Interrupt;
        invocation.context.pc = handler.handler;
        SET_GPR_U32(&invocation.context, 4, cause);
        SET_GPR_U32(&invocation.context, 5, handler.argument);
        SET_GPR_U32(&invocation.context, 28, handler.gp);
        SET_GPR_U32(&invocation.context, 29, 0u);
        SET_GPR_U32(&invocation.context, 31, 0u);
        queueInvocation(std::move(invocation));
    }
}

void EeScheduler::setVSyncFlag(uint32_t flagAddress, uint32_t tickAddress)
{
    assertExecutor();
    m_vsyncFlagAddress = flagAddress;
    m_vsyncTickAddress = tickAddress;
    writeGuestU32(flagAddress, 0u);
    if (tickAddress != 0u)
    {
        const uint32_t physical = tickAddress & 0x1FFFFFFFu;
        if (m_rdram && physical <= PS2_RAM_SIZE - sizeof(uint64_t))
        {
            const uint64_t zero = 0u;
            std::memcpy(m_rdram + physical, &zero, sizeof(zero));
        }
    }
}

uint64_t EeScheduler::currentVSyncTick() const noexcept
{
    return m_vsyncTick;
}

uint32_t EeScheduler::setGsVSyncCallback(uint32_t callback, uint32_t gp, uint32_t sp)
{
    assertExecutor();
    (void)sp;
    const uint32_t previous = m_gsVSyncCallback;
    m_gsVSyncCallback = callback;
    m_gsVSyncCallbackGp = gp;
    m_gsVSyncCallbackSp = 0u;
    return previous;
}

[[noreturn]] void EeScheduler::waitVSync(uint64_t afterTick, int fixedResult, std::function<void(R5900Context &)> completion)
{
    blockCurrent(EeWaitState{
        EeWaitReason::VSync,
        EeVSyncWait{afterTick, fixedResult},
        std::move(completion)});
}

void EeScheduler::completeVSync(uint64_t tick)
{
    assertExecutor();
    std::vector<int> completed;
    for (const auto &[id, candidate] : m_threads)
    {
        if ((candidate.status == EeThreadStatus::Waiting || candidate.status == EeThreadStatus::WaitingSuspended) &&
            candidate.wait.reason == EeWaitReason::VSync &&
            std::get<EeVSyncWait>(candidate.wait.payload).afterTick < tick)
        {
            completed.push_back(id);
        }
    }
    std::sort(completed.begin(), completed.end());
    static const bool sotcTraceVsyncEnv = std::getenv("SOTC_TRACE_VSYNC") != nullptr;
    if (sotcTraceVsyncEnv && (tick % 300u) == 0u)
    {
        std::fprintf(stderr, "[vsync] tick=%llu completed=%zu threads:", (unsigned long long)tick, completed.size());
        for (const auto &[id, candidate] : m_threads)
            std::fprintf(stderr, " %d:st%d/r%d", id, (int)candidate.status, (int)candidate.wait.reason);
        std::fprintf(stderr, "\n");
    }
    for (const int id : completed)
    {
        GuestThread *waiter = thread(id);
        assert(waiter != nullptr);
        const EeVSyncWait wait = std::get<EeVSyncWait>(waiter->wait.payload);
        const int result = wait.fixedResult >= 0
                               ? wait.fixedResult
                               : static_cast<int>((tick - 1u) & 1u);
        makeReady(*waiter, result, false);
    }
    publishSnapshot();
}

void EeScheduler::completeExternalWait(uint32_t type, uint64_t token, int result)
{
    assertExecutor();
    std::vector<int> completed;
    for (const auto &[id, candidate] : m_threads)
    {
        if ((candidate.status != EeThreadStatus::Waiting && candidate.status != EeThreadStatus::WaitingSuspended) ||
            (candidate.wait.reason != EeWaitReason::External &&
             candidate.wait.reason != EeWaitReason::Mpeg))
        {
            continue;
        }
        const auto &external = std::get<EeExternalWait>(candidate.wait.payload);
        if (external.type == type && external.token == token)
        {
            completed.push_back(id);
        }
    }
    std::sort(completed.begin(), completed.end());
    for (const int id : completed)
    {
        GuestThread *waiter = thread(id);
        assert(waiter != nullptr);
        makeReady(*waiter, result, false);
    }
    publishSnapshot();
}

[[noreturn]] void EeScheduler::waitExternal(EeWaitReason reason,
                                            uint32_t type,
                                            uint64_t token,
                                            std::function<void(R5900Context &)> completion)
{
    EeWaitState wait{reason, EeExternalWait{type, token}, std::move(completion)};
    blockCurrent(std::move(wait));
}

GuestThread *EeScheduler::thread(int id)
{
    auto it = m_threads.find(id);
    return it == m_threads.end() ? nullptr : &it->second;
}

const GuestThread *EeScheduler::thread(int id) const
{
    auto it = m_threads.find(id);
    return it == m_threads.end() ? nullptr : &it->second;
}

EeSemaphore *EeScheduler::semaphore(int id)
{
    auto it = m_semaphores.find(id);
    return it == m_semaphores.end() ? nullptr : &it->second;
}

const EeSemaphore *EeScheduler::semaphore(int id) const
{
    auto it = m_semaphores.find(id);
    return it == m_semaphores.end() ? nullptr : &it->second;
}

EeEventFlag *EeScheduler::eventFlag(int id)
{
    auto it = m_eventFlags.find(id);
    return it == m_eventFlags.end() ? nullptr : &it->second;
}

const EeEventFlag *EeScheduler::eventFlag(int id) const
{
    auto it = m_eventFlags.find(id);
    return it == m_eventFlags.end() ? nullptr : &it->second;
}

GuestThread *EeScheduler::currentThread()
{
    return thread(m_currentThreadId);
}

const GuestThread *EeScheduler::currentThread() const
{
    return thread(m_currentThreadId);
}

int EeScheduler::currentThreadId() const noexcept
{
    return m_currentThreadId;
}

R5900Context *EeScheduler::currentContext()
{
    GuestThread *self = currentThread();
    return self ? &self->activeContext() : nullptr;
}

uint8_t *EeScheduler::rdram() const noexcept
{
    return m_rdram;
}

void EeScheduler::bindMainContextForSyscall(R5900Context &ctx, uint8_t *rdram)
{
    if (m_executorThread == std::thread::id{})
    {
        reset(rdram, ctx);
        GuestThread *main = selectReady();
        assert(main != nullptr);
        makeRunning(*main);
        return;
    }
    assertExecutor();
    m_rdram = rdram;
    if (m_currentThreadId == 0)
    {
        GuestThread *main = thread(kMainThreadId);
        assert(main != nullptr);
        assert(main->status == EeThreadStatus::Ready);
        removeReady(*main);
        makeRunning(*main);
    }
}

EeKernelSnapshot EeScheduler::snapshot() const
{
    std::lock_guard lock(m_snapshotMutex);
    return m_snapshot;
}

void EeScheduler::publishSnapshot()
{
    // The snapshot only feeds debug views and watchdogs, but it is rebuilt on every semaphore
    // signal and guest branch dispatch (~8% of run time). Rebuild it at most every 1M EE cycles.
    static thread_local uint64_t lastPublishedCycle = 0;
    static const bool alwaysPublish = std::getenv("PS2X_EXACT_SNAPSHOT") != nullptr;
    if (!alwaysPublish && m_eeCycle - lastPublishedCycle < 1000000u && m_eeCycle >= lastPublishedCycle)
        return;
    lastPublishedCycle = m_eeCycle;
    EeKernelSnapshot next{};
    next.sequence = ++m_snapshotSequence;
    next.eeCycle = m_eeCycle;
    next.sliceEndCycle = m_sliceEndCycle;
    next.nextEventCycle = m_nextDeadlineCycle.load(std::memory_order_acquire);
    next.runningThreadId = m_currentThreadId;
    next.threads.reserve(m_threads.size());
    for (const auto &[id, item] : m_threads)
    {
        if (id < 0)
        {
            continue;
        }
        EeThreadSnapshot snapshot{};
        snapshot.id = id;
        const R5900Context &context = item.activeContext();
        snapshot.pc = context.pc;
        snapshot.ra = getRegU32(&context, 31);
        snapshot.sp = getRegU32(&context, 29);
        snapshot.contextGp = getRegU32(&context, 28);
        snapshot.entry = item.entry;
        snapshot.stack = item.stack;
        snapshot.stackSize = item.stackSize;
        snapshot.gp = item.gp;
        snapshot.initialPriority = item.initialPriority;
        snapshot.currentPriority = item.currentPriority;
        snapshot.status = item.status;
        snapshot.waitReason = item.wait.reason;
        snapshot.waitId = waitObjectId(item.wait);
        snapshot.suspendCount = item.suspendCount;
        snapshot.wakeupCount = item.wakeupCount;
        snapshot.invocationDepth = static_cast<uint32_t>(item.invocations.size());
        next.threads.push_back(snapshot);
    }
    std::sort(next.threads.begin(), next.threads.end(), [](const auto &left, const auto &right)
              { return left.id < right.id; });
    next.semaphores.reserve(m_semaphores.size());
    for (const auto &[id, item] : m_semaphores)
    {
        next.semaphores.push_back(EeSemaphoreSnapshot{id,
                                                      item.count,
                                                      item.maxCount,
                                                      static_cast<uint32_t>(item.waiters.size())});
    }
    std::sort(next.semaphores.begin(), next.semaphores.end(), [](const auto &left, const auto &right)
              { return left.id < right.id; });
    next.eventFlags.reserve(m_eventFlags.size());
    for (const auto &[id, item] : m_eventFlags)
    {
        next.eventFlags.push_back(EeEventFlagSnapshot{id,
                                                      item.bits,
                                                      item.initBits,
                                                      item.attr,
                                                      static_cast<uint32_t>(item.waiters.size())});
    }
    std::sort(next.eventFlags.begin(), next.eventFlags.end(), [](const auto &left, const auto &right)
              { return left.id < right.id; });
    {
        std::lock_guard lock(m_snapshotMutex);
        m_snapshot = std::move(next);
    }
}

void EeScheduler::assertExecutor() const
{
    assert(m_executorThread == std::this_thread::get_id());
}

int EeScheduler::allocateThreadId()
{
    for (int attempts = 0; attempts <= kLastThreadId - kFirstThreadId; ++attempts)
    {
        const int candidate = m_nextThreadId;
        m_nextThreadId = candidate == kLastThreadId ? kFirstThreadId : candidate + 1;
        if (!m_threads.contains(candidate))
        {
            return candidate;
        }
    }
    return 0;
}

GuestThread &EeScheduler::acquireInvocationThread()
{
    for (auto &[id, candidate] : m_threads)
    {
        if (id < 0 && candidate.status == EeThreadStatus::Dormant && candidate.invocations.empty())
        {
            return candidate;
        }
    }

    GuestThread dispatcher{};
    dispatcher.id = m_nextInvocationThreadId--;
    dispatcher.initialPriority = 0;
    dispatcher.currentPriority = 0;
    dispatcher.status = EeThreadStatus::Dormant;
    return m_threads.emplace(dispatcher.id, std::move(dispatcher)).first->second;
}

void EeScheduler::enqueueReady(GuestThread &item, bool front)
{
    assert(item.currentPriority >= 0 && item.currentPriority < kPriorityCount);
    item.status = EeThreadStatus::Ready;
    auto &queue = m_readyQueues[item.currentPriority];
    if (front)
    {
        queue.push_front(item.id);
    }
    else
    {
        queue.push_back(item.id);
    }
}

void EeScheduler::removeReady(GuestThread &item)
{
    if (item.status != EeThreadStatus::Ready)
    {
        return;
    }
    auto &queue = m_readyQueues[item.currentPriority];
    auto it = std::find(queue.begin(), queue.end(), item.id);
    assert(it != queue.end());
    queue.erase(it);
}

GuestThread *EeScheduler::selectReady()
{
    for (auto &queue : m_readyQueues)
    {
        if (queue.empty())
        {
            continue;
        }
        const int id = queue.front();
        queue.pop_front();
        GuestThread *selected = thread(id);
        assert(selected != nullptr);
        assert(selected->status == EeThreadStatus::Ready);
        return selected;
    }
    return nullptr;
}

void EeScheduler::makeRunning(GuestThread &item)
{
    assert(m_currentThreadId == 0);
    assert(item.status == EeThreadStatus::Ready);
    item.status = EeThreadStatus::Running;
    m_currentThreadId = item.id;
    renewTimeSlice();
}

void EeScheduler::makeDormant(GuestThread &item)
{
    removeReady(item);
    removeFromWaitObject(item);
    item.status = EeThreadStatus::Dormant;
    item.wait = {};
    item.resumeCompletion = {};
    item.suspendCount = 0;
    item.wakeupCount = 0;
    item.invocations.clear();
}

void EeScheduler::removeFromWaitObject(GuestThread &item)
{
    const int id = item.id;
    if (item.wait.reason == EeWaitReason::Semaphore)
    {
        const int objectId = std::get<EeSemaphoreWait>(item.wait.payload).id;
        if (EeSemaphore *object = semaphore(objectId))
        {
            auto it = std::find(object->waiters.begin(), object->waiters.end(), id);
            if (it != object->waiters.end())
            {
                object->waiters.erase(it);
            }
        }
    }
    else if (item.wait.reason == EeWaitReason::EventFlag)
    {
        const int objectId = std::get<EeEventFlagWait>(item.wait.payload).id;
        if (EeEventFlag *object = eventFlag(objectId))
        {
            auto it = std::find(object->waiters.begin(), object->waiters.end(), id);
            if (it != object->waiters.end())
            {
                object->waiters.erase(it);
            }
        }
    }
    item.wait = {};
}

void EeScheduler::blockCurrent(EeWaitState wait)
{
    GuestThread *self = currentThread();
    assert(self != nullptr);
    if (g_ps2xHostRuf > 0)
    {   // a real wait inside a hook's game call cannot be deferred: report it (the hook's frames are lost)
        static int n = 0;
        if (n++ < 10) std::fprintf(stderr, "[EE] thread %d waits inside a hook call (pc=0x%08X ra=0x%08X)\n", self->id, self->context.pc, getRegU32(&self->context, 31));
        g_ps2xHostRuf = 0;
    }
    self->wait = std::move(wait);
    self->status = self->suspendCount == 0 ? EeThreadStatus::Waiting : EeThreadStatus::WaitingSuspended;
    m_currentThreadId = 0;
    publishSnapshot();
    g_eeThrowCount[4].fetch_add(1, std::memory_order_relaxed);
    transferToDispatcher();
}

void EeScheduler::makeReady(GuestThread &item, int result, bool interruptSafe)
{
    auto completion = std::move(item.wait.completion);
    item.wait = {};
    setReturnS32(&item.activeContext(), result);
    item.resumeCompletion = std::move(completion);
    if (item.suspendCount != 0)
    {
        item.status = EeThreadStatus::Suspended;
        return;
    }
    enqueueReady(item);
    requestPreemptionIfHigher(item, interruptSafe);
}

void EeScheduler::requestPreemptionIfHigher(const GuestThread &readyThread, bool interruptSafe)
{
    const GuestThread *running = currentThread();
    if (!running || readyThread.currentPriority >= running->currentPriority)
    {
        return;
    }
    m_rescheduleRequested = true;
    if (interruptSafe || m_insideInterrupt)
    {
        m_checkpointPending.store(true, std::memory_order_release);
    }
}

void EeScheduler::applyPendingPreemption()
{
    if (!m_rescheduleRequested)
    {
        return;
    }
    if (m_currentThreadId == 0)
    {
        m_rescheduleRequested = false;
        m_timeSliceExpired = false;
        return;
    }
    GuestThread *self = currentThread();
    assert(self != nullptr);
    enqueueReady(*self, !m_timeSliceExpired);
    m_currentThreadId = 0;
    m_rescheduleRequested = false;
    m_timeSliceExpired = false;
}

// GS interrupt (INTC cause 0): the GS raises it while CSR.SIGNAL/FINISH/HSINT/VSINT is set
// and the matching IMR mask bit (SIGMSK=8, FINISHMSK=9, HSMSK=10, VSMSK=11) is clear. The game
// acknowledges by writing 1 to the CSR bit (write-one-to-clear). Edge-triggered here: an event
// is raised once per newly set, unmasked bit.
void EeScheduler::pollGsInterrupt()
{
    assertExecutor();
    auto &gs = m_runtime.memory().gs();
    const uint64_t pending = gs.csr.load(std::memory_order_acquire) & 0xFull;
    const uint64_t masked = (gs.imr >> 8) & 0xFull;
    const uint64_t active = pending & ~masked;
    // The GS interrupt line is the OR of the unmasked CSR bits. Raise INTC 0 whenever a bit becomes
    // active, including when the game unmasks a bit that is still pending (it may have masked it in
    // IMR instead of acknowledging it in CSR).
    const uint64_t newlyActive = active & ~m_gsIrqReported;
    m_gsIrqReported = active;
    if (newlyActive != 0u)
    {
        static const bool sl = std::getenv("PS2X_SIGLOG") != nullptr; static int n = 0;
        if (sl && n < 400) { ++n; std::fprintf(stderr, "[SIG] GS-IRQ bits=%llx imr=%llx tick=%llu\n", (unsigned long long)newlyActive, (unsigned long long)gs.imr, (unsigned long long)m_vsyncTick); }
        dispatchIrq(false, 0u);
    }
}

void EeScheduler::processPendingEvents()
{
    assertExecutor();
    processDueDeadlines();
    pollGsInterrupt();
    const uint32_t timerInterrupts = m_pendingEeTimerInterrupts;
    m_pendingEeTimerInterrupts = 0u;
    for (uint32_t timer = 0u; timer < 4u; ++timer)
    {
        if ((timerInterrupts & (1u << timer)) != 0u)
        {
            dispatchIrq(false, 9u + timer);
        }
    }
    // 16 Dec: reused per nesting depth (a std::deque allocates even when empty; an event may run guest code that comes back here)
    static thread_local std::deque<EeEvent> pool[4]; static thread_local int depth = 0;
    std::unique_ptr<std::deque<EeEvent>> own;
    if (depth >= 4) own = std::make_unique<std::deque<EeEvent>>();
    std::deque<EeEvent> &pending = depth < 4 ? pool[depth] : *own;
    struct Depth { int &d; Depth(int &x) : d(x) { ++d; } ~Depth() { --d; } } depthGuard(depth);
    pending.clear();
    {
        std::lock_guard lock(m_eventMutex);
        pending.swap(m_events);
    }
    for (const EeEvent &event : pending)
    {
        processEvent(event);
    }
    pending.clear();

    {
        std::lock_guard lock(m_eventMutex);
        const uint64_t nextEventCycle = m_nextDeadlineCycle.load(std::memory_order_acquire);
        const bool cycleEventDue = nextEventCycle != 0u && m_eeCycle >= nextEventCycle;
        const bool pendingWork = !m_events.empty() || cycleEventDue || m_stopRequested.load(std::memory_order_acquire);
        m_checkpointPending.store(pendingWork, std::memory_order_release);
    }
    applyPendingPreemption();
}

void EeScheduler::processDueDeadlines()
{
    // 16 Dec 2026 (profiler: the game thread took the event lock and read the clock at every checkpoint): nothing is due
    // before m_nextDeadlineCycle (kept up to date under the lock by every add/erase), so skip lock and clock until then.
    // PS2X_SCHED_FAST=0 = always look as before
    static const bool fast = [] { const char *e = std::getenv("PS2X_SCHED_FAST"); return !(e && *e == '0'); }();
    if (fast)
    {
        const uint64_t nd = m_nextDeadlineCycle.load(std::memory_order_acquire);
        if (nd == 0u || m_eeCycle < nd) return;
    }
    for (;;)
    {
        std::vector<ScheduledEvent> due;
        std::chrono::steady_clock::time_point pacingDeadline{};
        {
            std::unique_lock lock(m_eventMutex);
            const auto now = std::chrono::steady_clock::now();
            for (const ScheduledEvent &item : m_deadlines)
            {
                if (item.deadlineCycle <= m_eeCycle &&
                    (pacingDeadline == std::chrono::steady_clock::time_point{} ||
                     item.hostDeadline < pacingDeadline))
                {
                    pacingDeadline = item.hostDeadline;
                }
            }

            if (pacingDeadline == std::chrono::steady_clock::time_point{})
            {
                updateNextDeadline();
                return;
            }

            const bool noPacing = ps2xNoPacingNow();   // F10 = Turbo
            if (noPacing)
                pacingDeadline = now;

            if (now < pacingDeadline)
            {
                // As PCSX2's frame limiter: sleep off all but the last millisecond, then spin to the exact deadline (sleeps
                // overshoot by up to a millisecond even with timeBeginPeriod(1); uneven frame spacing = judder while turning).
                // PS2X_TAKT_SPIN=0 = sleep the whole way as before.
                static const bool spin = [] { const char *e = std::getenv("PS2X_TAKT_SPIN"); return !(e && *e == '0'); }();
                // 9 Dec: on Linux the timed wait is precise to well under 0.1 ms (hrtimers), so only the last 300 us are spun
                // (the 1 ms spin was ~6 % of a core every frame, the clock reads in the profile). Windows keeps 1 ms.
                // PS2X_TAKT_SPIN_US=<us> overrides.
                static const std::chrono::microseconds spinRest = [] {
                    const char *e = std::getenv("PS2X_TAKT_SPIN_US");
                    if (e && *e) return std::chrono::microseconds(std::strtol(e, nullptr, 10));
#ifdef __linux__
                    return std::chrono::microseconds(300);
#else
                    return std::chrono::microseconds(1000);
#endif
                }();
                const auto schlafBis = spin ? pacingDeadline - spinRest : pacingDeadline;
                if (now < schlafBis)
                    m_eventCv.wait_until(lock, schlafBis, [this]()
                                         { return !m_events.empty() ||
                                                  m_stopRequested.load(std::memory_order_acquire); });
                if (!m_events.empty() || m_stopRequested.load(std::memory_order_acquire))
                {
                    updateNextDeadline();
                    return;
                }
                if (spin)
                {
                    lock.unlock();
                    // Few cores (weak PCs, Steam Deck under load): the spin must not take the core away from the GS/VU1
                    // threads that still have work for this frame (profile pc838: ~3 % of all CPU time was this loop's
                    // clock reads). Yield in the loop then: the deadline is still hit to a few microseconds.
                    // PS2X_TAKT_YIELD=1 always, =0 never.
                    static const bool nachgeben = [] {
                        const char *e = std::getenv("PS2X_TAKT_YIELD");
                        if (e && *e) return *e == '1';
                        unsigned kerne = std::thread::hardware_concurrency();
#ifdef __linux__
                        cpu_set_t set; CPU_ZERO(&set);
                        if (sched_getaffinity(0, sizeof(set), &set) == 0) kerne = static_cast<unsigned>(CPU_COUNT(&set));
#endif
                        return kerne != 0u && kerne <= 4u;
                    }();
                    while (std::chrono::steady_clock::now() < pacingDeadline && !m_stopRequested.load(std::memory_order_acquire))
                    {
                        if (nachgeben) std::this_thread::yield();
                    }
                    lock.lock();
                    if (!m_events.empty() || m_stopRequested.load(std::memory_order_acquire))
                    {
                        updateNextDeadline();
                        return;
                    }
                }
            }

            const auto pacedNow = std::chrono::steady_clock::now();
            auto firstFuture = std::partition(m_deadlines.begin(), m_deadlines.end(),
                                              [this, pacedNow, noPacing](const ScheduledEvent &item)
                                              { return item.deadlineCycle <= m_eeCycle &&
                                                       (noPacing || item.hostDeadline <= pacedNow); });
            due.insert(due.end(),
                       std::make_move_iterator(m_deadlines.begin()),
                       std::make_move_iterator(firstFuture));
            m_deadlines.erase(m_deadlines.begin(), firstFuture);
            updateNextDeadline();
        }

        std::sort(due.begin(), due.end(), [](const ScheduledEvent &left, const ScheduledEvent &right)
                  {
                      if (left.deadlineCycle != right.deadlineCycle)
                      {
                          return left.deadlineCycle < right.deadlineCycle;
                      }
                      if (left.event.type != right.event.type)
                      {
                          return left.event.type < right.event.type;
                      }
                      if (left.event.id != right.event.id)
                      {
                          return left.event.id < right.event.id;
                      }
                      return left.sequence < right.sequence; });

        if (due.empty())
        {
            return;
        }

        for (ScheduledEvent &scheduled : due)
        {
            if (scheduled.event.type == EeEventType::VBlankStart)
            {
                // Catch-up limit: a late VBlank keeps its schedule only while it is at most one frame late (absorbs timer
                // jitter, keeps the long-term rate exact). Before, up to 250 ms were caught up by running the next frames back
                // to back: on slower PCs every hitch was followed by a burst of fast motion ("slows down and speeds up",
                // RecompLauncher and Reddit reports). Further behind, the pacing restarts from now, like PCSX2.
                // PS2X_AUFHOLEN_MS=n sets the limit (250 = old behaviour).
                static const long aufholMs = [] { const char *e = std::getenv("PS2X_AUFHOLEN_MS"); return (e && *e) ? std::atol(e) : -1L; }();
                const auto grenze = aufholMs >= 0 ? std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::milliseconds(aufholMs))
                                                  : std::chrono::duration_cast<std::chrono::steady_clock::duration>(kVBlankPeriod);
                auto base = scheduled.hostDeadline;
                {   // PS2X_BREMSE="n:ms" (test runs): every n-th VBlank the host stalls ms milliseconds, like a slow PC's heavy frame
                    static const std::pair<long, long> br = [] { long n = 0, ms = 0; const char *e = std::getenv("PS2X_BREMSE");
                        if (e && std::sscanf(e, "%ld:%ld", &n, &ms) == 2 && n > 0 && ms > 0) return std::make_pair(n, ms); return std::make_pair(0L, 0L); }();
                    if (br.first > 0 && (m_vsyncTick % static_cast<uint64_t>(br.first)) == 0u) std::this_thread::sleep_for(std::chrono::milliseconds(br.second));
                }
                const auto nowHost = std::chrono::steady_clock::now();
                {   // PS2X_TAKTLOG=1: spacing of the VBlanks on the host clock, a histogram every 600 frames (pacing research)
                    static const bool taktLog = [] { const char *e = std::getenv("PS2X_TAKTLOG"); return e && *e == '1'; }();
                    if (taktLog)
                    {
                        static auto vor = nowHost; static uint32_t h[5] = {}, n = 0, aufgeholt = 0;
                        const double ms = std::chrono::duration<double, std::milli>(nowHost - vor).count(); vor = nowHost;
                        ++h[ms < 8.0 ? 0 : ms < 14.0 ? 1 : ms < 20.0 ? 2 : ms < 34.0 ? 3 : 4];
                        if (nowHost - base > std::chrono::milliseconds(2)) ++aufgeholt;
                        if (++n == 600) { std::fprintf(stderr, "[takt] vblank %llu: <8ms %u  8-14 %u  14-20 %u  20-34 %u  >34 %u  late %u\n",
                                                        (unsigned long long)m_vsyncTick, h[0], h[1], h[2], h[3], h[4], aufgeholt);
                                          n = 0; aufgeholt = 0; for (auto &x : h) x = 0; }
                    }
                }
                // As PCSX2's frame limiter (VMManager::Internal::Throttle, "prevents fast forward zoomies"): a VBlank that is
                // a whole frame or more late moves the schedule on by whole frames, so the pacing keeps its grid and no frames
                // are rushed out to catch up. Less than a frame late: stays on schedule. PS2X_AUFHOLEN_MS=250 = old behaviour.
                if (m_pacingRebase || ps2xNoPacingNow())
                {
                    base = nowHost;
                    m_pacingRebase = false;
                }
                else if (aufholMs >= 0)
                {
                    if (nowHost - base > grenze) base = nowHost;
                }
                else if (nowHost - base >= grenze)
                {
                    const auto periode = grenze;
                    base += ((nowHost - base) / periode) * periode;
                }
                scheduleEvent(scheduled.deadlineCycle + kVBlankDurationCycles,
                              base + kVBlankDuration,
                              EeEvent{EeEventType::VBlankEnd, 0, m_vsyncTick + 1u});
                scheduleEvent(scheduled.deadlineCycle + kVBlankPeriodCycles,
                              base + kVBlankPeriod,
                              EeEvent{EeEventType::VBlankStart, 0, 0});
            }
            processEvent(scheduled.event);
        }
    }
}

void (*g_ps2xVblankHookEe)(uint64_t) = nullptr;   // set by the game override (deterministic mode / netplay)
void ps2xFlushLazyVif1Chain(PS2Memory &memory);

void EeScheduler::processEvent(const EeEvent &event)
{
    switch (event.type)
    {
    case EeEventType::Stop:
        requestStop();
        break;
    case EeEventType::VBlankStart:
        ps2xFlushLazyVif1Chain(m_runtime.memory());
        ++m_vsyncTick;
        m_runtime.memory().gs().vsyncTick.store(m_vsyncTick, std::memory_order_release);
        { extern std::atomic<uint64_t> g_ps2xDetVsync; g_ps2xDetVsync.store(m_vsyncTick, std::memory_order_release); }   // netplay clock (System.cpp)
        { extern void (*g_ps2xVblankHookEe)(uint64_t); if (g_ps2xVblankHookEe) g_ps2xVblankHookEe(m_vsyncTick); }   // per-VBlank work of the game override on the EE thread (netplay)
        if ((m_vsyncTick & 1u) != 0u)
        {
            m_runtime.memory().gs().csr.fetch_or(0x2000ull, std::memory_order_acq_rel);
        }
        else
        {
            m_runtime.memory().gs().csr.fetch_and(~0x2000ull, std::memory_order_acq_rel);
        }
        m_runtime.memory().gs().csr.fetch_or(0x8ull, std::memory_order_acq_rel); // CSR.VSINT
        {
            // Measure the game frame rate (PS2X_FPSLOG): counter of the game loop (IOS scheduler, 0x1DC9EC) per 250 VBlanks
            static const bool fpsLog = std::getenv("PS2X_FPSLOG") != nullptr;
            static uint32_t s_vs = 0, s_last = 0, s_drawn = 0;
            extern std::atomic<uint64_t> g_ps2xPath1Packets;
            static uint64_t s_lastPk = 0;
            if (fpsLog)
            {
                const uint64_t pk = g_ps2xPath1Packets.load(std::memory_order_relaxed);
                if (pk - s_lastPk > 50u) ++s_drawn; // in diesem VBlank-Abschnitt wurde gezeichnet
                s_lastPk = pk;
            }
            if (fpsLog && m_rdram && ++s_vs == 250u)
            {
                std::fprintf(stderr, "[drawn] %u of 250 VBlanks\n", s_drawn);
                s_drawn = 0;
                uint32_t cnt = 0; std::memcpy(&cnt, m_rdram + 0x1DC9ECu, 4);
                uint32_t ivs = 0; std::memcpy(&ivs, m_rdram + 0x1DC9E4u, 4);
                std::fprintf(stderr, "[Spielbilder] %u je 250 VBlanks (IVSync=%u)\n", cnt - s_last, ivs);
                s_last = cnt; s_vs = 0;
            }
        }
        { extern void ps2xMtvuFrameFence(); ps2xMtvuFrameFence(); }
        {
            // Game menu open: pause the game (sound, logic, graphics) until it is closed
            extern bool ps2xGsBridgeMenuOpen();
            // online co-op (TS2_NETPLAY): the other PC keeps playing, so the menu must not stop this one (lockstep)
            static const bool s_netplay = [] { const char *e = std::getenv("TS2_NETPLAY"); return e && *e; }();
            if (!s_netplay && ps2xGsBridgeMenuOpen())
            {
                while (ps2xGsBridgeMenuOpen() && !m_stopRequested.load(std::memory_order_acquire))
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                m_pacingRebase = true;
            }
        }
        {
            static auto s_last = std::chrono::steady_clock::now();
            const auto now = std::chrono::steady_clock::now();
            if (std::getenv("PS2X_THROW_STATS") && now - s_last > std::chrono::seconds(5))
            {
                s_last = now;
                std::fprintf(stderr, "[EE-Wechsel] Ausnahmen je Stelle:");
                for (int i = 0; i < 8; ++i) std::fprintf(stderr, " %llu", (unsigned long long)g_eeThrowCount[i].load());
                std::fprintf(stderr, "\n");
            }
        } // MTVU: only finish the frame once VU1 is done
        { extern void ps2xGsBridgeVsync(GSRegisters &); extern bool ps2xGsBridgeActive();
          if (ps2xGsBridgeActive()) ps2xGsBridgeVsync(m_runtime.memory().gs()); }
        writeGuestU32(m_vsyncFlagAddress, 1u);
        if (m_vsyncTickAddress != 0u)
        {
            const uint32_t physical = m_vsyncTickAddress & 0x1FFFFFFFu;
            if (m_rdram && physical <= PS2_RAM_SIZE - sizeof(uint64_t))
            {
                std::memcpy(m_rdram + physical, &m_vsyncTick, sizeof(m_vsyncTick));
            }
        }
        m_vsyncFlagAddress = 0u;
        m_vsyncTickAddress = 0u;
        completeVSync(m_vsyncTick);
        if (m_gsVSyncCallback != 0u && m_runtime.hasFunction(m_gsVSyncCallback))
        {
            GuestInvocation invocation{};
            invocation.kind = GuestInvocationKind::GsCallback;
            invocation.context.pc = m_gsVSyncCallback;
            SET_GPR_U32(&invocation.context, 4, static_cast<uint32_t>(m_vsyncTick));
            SET_GPR_U32(&invocation.context, 28, m_gsVSyncCallbackGp);
            SET_GPR_U32(&invocation.context, 29, m_gsVSyncCallbackSp);
            SET_GPR_U32(&invocation.context, 31, 0u);
            queueInvocation(std::move(invocation));
        }
        dispatchIrq(false, 2u);
        ps2xFinishVif1Download(m_runtime, *this);
        break;
    case EeEventType::ExternalWake:
        completeExternalWait(event.id, event.value, KE_OK);
        break;
    case EeEventType::VBlankEnd:
        dispatchIrq(false, 3u);
        ps2xFinishVif1Download(m_runtime, *this);
        break;
    case EeEventType::Dmac:
        if (event.id == 0x9000u && event.value == g_ps2xVif1DlSeq.load(std::memory_order_relaxed))
            ps2xFinishVif1Download(m_runtime, *this);   // PS2X_DL_ZYKLEN: transfer time is over
        break;
    case EeEventType::Alarm:
    {
        auto it = m_alarms.find(static_cast<int>(event.id));
        if (it == m_alarms.end())
        {
            break;
        }
        const EeAlarm alarm = it->second;
        m_alarms.erase(it);
        GuestInvocation invocation{};
        invocation.kind = GuestInvocationKind::Alarm;
        invocation.context.pc = alarm.handler;
        SET_GPR_U32(&invocation.context, 4, static_cast<uint32_t>(alarm.id));
        SET_GPR_U32(&invocation.context, 5, static_cast<uint32_t>(alarm.ticks));
        SET_GPR_U32(&invocation.context, 6, alarm.argument);
        SET_GPR_U32(&invocation.context, 28, alarm.gp);
        SET_GPR_U32(&invocation.context, 29, 0u);
        SET_GPR_U32(&invocation.context, 31, 0u);
        queueInvocation(std::move(invocation));
        break;
    }
    }
}

void EeScheduler::finishEventWaiters(EeEventFlag &flag, bool interruptSafe)
{
    for (auto it = flag.waiters.begin(); it != flag.waiters.end();)
    {
        GuestThread *waiter = thread(*it);
        assert(waiter != nullptr);
        const EeEventFlagWait wait = std::get<EeEventFlagWait>(waiter->wait.payload);
        if (!eventCondition(flag.bits, wait.bits, wait.mode))
        {
            ++it;
            continue;
        }
        const uint32_t observed = flag.bits;
        writeGuestU32(wait.resultAddress, observed);
        if ((wait.mode & WEF_CLEAR_ALL) != 0u)
        {
            flag.bits = 0;
        }
        else if ((wait.mode & WEF_CLEAR) != 0u)
        {
            flag.bits &= ~wait.bits;
        }
        it = flag.waiters.erase(it);
        makeReady(*waiter, KE_OK, interruptSafe);
    }
}

bool EeScheduler::eventCondition(uint32_t current, uint32_t requested, uint32_t mode)
{
    return (mode & WEF_OR) != 0u ? (current & requested) != 0u
                                 : (current & requested) == requested;
}

int EeScheduler::waitObjectId(const EeWaitState &wait)
{
    switch (wait.reason)
    {
    case EeWaitReason::Semaphore:
        return std::get<EeSemaphoreWait>(wait.payload).id;
    case EeWaitReason::EventFlag:
        return std::get<EeEventFlagWait>(wait.payload).id;
    default:
        return 0;
    }
}

void EeScheduler::writeGuestU32(uint32_t address, uint32_t value)
{
    if (address == 0u)
    {
        return;
    }
    const uint32_t physical = address & 0x1FFFFFFFu;
    if (!m_rdram || physical > PS2_RAM_SIZE - sizeof(value))
    {
        return;
    }
    std::memcpy(m_rdram + physical, &value, sizeof(value));
}

extern void (*g_ps2xVu1Sync)();
extern std::atomic<bool> g_ps2xVu1Pending;
bool ps2xDeterministisch();   // Syscalls/System.cpp (netplay)
void EeScheduler::waitForEvent()
{
    // Netplay (PS2X_DETERMINISTIC=1): before the EE idles, the VU1 worker finishes everything it was given. Its GS SIGNAL /
    // FINISH then count as raised at this exact point of the EE's work instead of whenever the worker thread got there,
    // which depended on the speed of the PC (j1789: one game frame more on a slow PC). Then they are handled first.
    if (ps2xDeterministisch())
    {
        if (g_ps2xVu1Sync && g_ps2xVu1Pending.load(std::memory_order_acquire)) g_ps2xVu1Sync();
        { extern void ps2xDetPublishCsr(std::atomic<uint64_t> &csr); ps2xDetPublishCsr(m_runtime.memory().gs().csr); }
        std::lock_guard lk(m_eventMutex);
        if (!m_events.empty()) return;
        const auto &gs = m_runtime.memory().gs();
        const uint64_t active = (gs.csr.load(std::memory_order_acquire) & 0xFull) & ~((gs.imr >> 8) & 0xFull);
        if ((active & ~m_gsIrqReported) != 0u) return;   // a GS interrupt became due: let processPendingEvents raise it
    }
    std::unique_lock lock(m_eventMutex);
    if (!m_events.empty() || m_stopRequested.load(std::memory_order_acquire))
    {
        return;
    }
    const uint64_t timerCycles = m_runtime.memory().cyclesUntilNextEeTimerInterrupt();
    const bool hasTimerDeadline = timerCycles != std::numeric_limits<uint64_t>::max();
    if (m_deadlines.empty() && !hasTimerDeadline)
    {
        m_eventCv.wait(lock, [this]()
                       { return !m_events.empty() || m_stopRequested.load(std::memory_order_acquire); });
        return;
    }

    uint64_t deadlineCycle = 0u;
    auto hostDeadline = std::chrono::steady_clock::time_point::max();
    if (!m_deadlines.empty())
    {
        const auto next = std::min_element(m_deadlines.begin(), m_deadlines.end(),
                                           [](const ScheduledEvent &left, const ScheduledEvent &right)
                                           {
                                               if (left.deadlineCycle != right.deadlineCycle)
                                               {
                                                   return left.deadlineCycle < right.deadlineCycle;
                                               }
                                               return left.sequence < right.sequence;
                                           });
        deadlineCycle = next->deadlineCycle;
        hostDeadline = next->hostDeadline;
    }
    if (hasTimerDeadline)
    {
        const auto timerHostDeadline = std::chrono::steady_clock::now() + eeCyclesToHostDuration(timerCycles);
        if (timerHostDeadline < hostDeadline)
        {
            deadlineCycle = m_eeCycle + timerCycles;
            hostDeadline = timerHostDeadline;
        }
    }

    if (ps2xNoPacingNow()) hostDeadline = std::chrono::steady_clock::now();   // turbo: skip idle time instead of sleeping
    const bool signaled = m_eventCv.wait_until(lock, hostDeadline, [this]()
                                               { return !m_events.empty() ||
                                                        m_stopRequested.load(std::memory_order_acquire); });
    if (!signaled)
    {
        const uint64_t elapsed = deadlineCycle > m_eeCycle ? deadlineCycle - m_eeCycle : 0u;
        lock.unlock();
        uint64_t remaining = elapsed;
        while (remaining > 0u)
        {
            const uint32_t step = static_cast<uint32_t>(std::min<uint64_t>(remaining, std::numeric_limits<uint32_t>::max()));
            t_ps2xTaktRoh = true; accountCycles(step); t_ps2xTaktRoh = false;
            remaining -= step;
        }
        m_checkpointPending.store(true, std::memory_order_release);
    }
}

void EeScheduler::scheduleEvent(uint64_t deadlineCycle,
                                std::chrono::steady_clock::time_point hostDeadline,
                                EeEvent event)
{
    {
        std::lock_guard lock(m_eventMutex);
        m_deadlines.push_back(ScheduledEvent{deadlineCycle, hostDeadline, event, ++m_eventSequence});
        updateNextDeadline();
    }
    m_eventCv.notify_one();
}

void EeScheduler::updateNextDeadline()
{
    if (m_deadlines.empty())
    {
        m_nextDeadlineCycle.store(0u, std::memory_order_release);
        return;
    }
    const auto it = std::min_element(m_deadlines.begin(), m_deadlines.end(),
                                     [](const ScheduledEvent &left, const ScheduledEvent &right)
                                     {
                                         if (left.deadlineCycle != right.deadlineCycle)
                                         {
                                             return left.deadlineCycle < right.deadlineCycle;
                                         }
                                         return left.sequence < right.sequence;
                                     });
    m_nextDeadlineCycle.store(it->deadlineCycle, std::memory_order_release);
}

bool EeScheduler::hasReadyAtOrAbovePriority(int priority) const
{
    const int last = std::clamp(priority, 0, kPriorityCount - 1);
    for (int p = 0; p <= last; ++p)
    {
        if (!m_readyQueues[static_cast<size_t>(p)].empty())
        {
            return true;
        }
    }
    return false;
}

void EeScheduler::renewTimeSlice()
{
    m_sliceEndCycle = m_eeCycle + kDefaultTimeSliceCycles;
    m_timeSliceExpired = false;
}

void EeScheduler::copyMainContextToRuntime()
{
    const GuestThread *main = thread(kMainThreadId);
    if (main)
    {
        m_runtime.m_cpuContext = main->context;
    }
}

void EeScheduler::publishDebugContext(const R5900Context &context)
{
    m_runtime.m_debugPc.store(context.pc, std::memory_order_relaxed);
    m_runtime.m_debugRa.store(getRegU32(&context, 31), std::memory_order_relaxed);
    m_runtime.m_debugSp.store(getRegU32(&context, 29), std::memory_order_relaxed);
    m_runtime.m_debugGp.store(getRegU32(&context, 28), std::memory_order_relaxed);
}

void EeScheduler::publishIdleDebugContext()
{
    // Temporary IRQ/RPC/alarm invocations deliberately return to PC=0. Once
    // the scheduler is idle, show a real EE thread context instead of leaving
    // the debugger pinned to that completed dispatcher frame.
    const GuestThread *selected = thread(kMainThreadId);
    if (!selected)
    {
        for (const auto &[id, candidate] : m_threads)
        {
            if (id > 0 && candidate.status != EeThreadStatus::Dormant)
            {
                selected = &candidate;
                break;
            }
        }
    }

    if (selected)
    {
        publishDebugContext(selected->activeContext());
    }
}
