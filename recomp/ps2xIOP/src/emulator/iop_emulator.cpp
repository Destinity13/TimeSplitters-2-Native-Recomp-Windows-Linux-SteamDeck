#include <cstdio>
#include <cstdlib>
#include <cstdlib>
#include <cstring>
#include "ps2x/iop/spu_bridge.h"
#include "iop_emulator.h"
#include "imports/iop_cdvd.h"
#include "core/iop_cpu.h"
#include "imports/iop_heaplib.h"
#include "imports/iop_imports.h"
#include "imports/iop_intrman.h"
#include "imports/iop_ioman.h"
#include "core/iop_kernel.h"
#include "imports/iop_loadcore.h"
#include "core/iop_memory.h"
#include "services/iop_module_loader.h"
#include "services/iop_rpc.h"
#include "imports/iop_stdio.h"
#include "imports/iop_sysclib.h"
#include "imports/iop_sysmem.h"
#include "imports/iop_timrman.h"
#include "imports/iop_vblank.h"
#include "iop_emulator_const.h"
#include "iop_native.h"
#include <vector>

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <span>
#include <sstream>
#include <utility>

extern "C" { volatile uint32_t g_ts2IopPc = 0; }

namespace ps2x::iop::native
{
    IopNativeRegistry &registry() { static IopNativeRegistry r; return r; }
}

namespace ps2x::iop::detail
{
    namespace
    {
        constexpr uint32_t kRamSize = IopMemory::RamSize;
        constexpr uint32_t kKernelHeapBase = IopMemory::HeapBase;
        constexpr uint32_t kKernelHeapLimit = IopMemory::HeapLimit;
        constexpr uint32_t kCallStackBase = kKernelHeapLimit;
        constexpr uint32_t kCallStackLimit = 0x001FFF00u;
        constexpr uint32_t kCallStackSize = 0x2000u;
        constexpr uint32_t kCallStackCapacity = (kCallStackLimit - kCallStackBase) / kCallStackSize;
        constexpr uint64_t kCdvdCompletionCycles = 128u;

        uint32_t physicalAddress(uint32_t address)
        {
            return IopMemory::physicalAddress(address);
        }

        int32_t sign16(uint32_t value)
        {
            return static_cast<int16_t>(value & 0xFFFFu);
        }

        bool iequals(std::string_view lhs, std::string_view rhs)
        {
            if (lhs.size() != rhs.size())
                return false;
            for (size_t i = 0; i < lhs.size(); ++i)
            {
                if (std::tolower(static_cast<unsigned char>(lhs[i])) !=
                    std::tolower(static_cast<unsigned char>(rhs[i])))
                    return false;
            }
            return true;
        }

    }

    class IopEmulator::Impl final : public IopGuestExecutor
    {
    public:
        using CpuState = IopCpuState;

        struct Module
        {
            int id = 0;
            std::string path;
            std::string name;
            uint32_t base = 0;
            uint32_t size = 0;
            uint32_t entry = 0;
            uint32_t gp = 0;
            bool resident = false;
        };

        struct GuestCallback
        {
            uint32_t function = 0;
            uint32_t gp = 0;
        };

        struct ScheduledGuestCallback
        {
            uint32_t function = 0u;
            uint32_t gp = 0u;
            uint32_t argument = 0u;
        };

        explicit Impl(IopHost &hostRef)
            : host(hostRef),
              sysmem(host, memory),
              kernel(memory),
              cdvd(host, memory, kernel),
              vblank(kernel),
              rpc(host, memory, kernel),
              sysclib(memory),
              stdio(host, memory),
              heaplib(memory),
              intrman(memory),
              timrman(),
              ioman(memory),
              cpuCore(memory),
              imports(memory),
              loadcore(memory, imports)
        {
            reset();
        }

        void reset()
        {
            memory.reset();
            kernel.reset();
            modules.clear();
            imports.reset();
            rpc.reset();
            cdvd.reset();
            intrman.reset();
            timrman.reset();
            ioman.reset();
            pendingDmaInterrupts.clear();
            nextDmaDue = UINT64_MAX;
            pendingGuestCallbacks.clear();
            nextModuleId = 1;
            moduleCursor = kModuleLoadBase;
            totalCycles = 0;
            totalInstructions = 0;
            eeCycleCarry = 0;
            eeLockedTarget = 0;
            eeLockedInit = false;
            activeCpu = nullptr;
            lastError.clear();
            servicingDmaInterrupts = false;
            servicingGuestCallbacks = false;
            callDepth = 0u;
            secrMcCommandHandler = {};
            secrMcDevIdHandler = {};
            checkKelfPathCallback = {};
        }

        uint8_t read8(uint32_t address) const
        {
            return memory.read8(address);
        }

        uint16_t read16(uint32_t address) const
        {
            return memory.read16(address);
        }

        uint32_t read32(uint32_t address) const
        {
            return memory.read32(address);
        }

        void write8(uint32_t address, uint8_t value)
        {
            memory.write8(address, value);
            schedulePendingDma();
        }

        void write16(uint32_t address, uint16_t value)
        {
            memory.write16(address, value);
            schedulePendingDma();
        }

        void write32(uint32_t address, uint32_t value)
        {
            memory.write32(address, value);
            schedulePendingDma();
        }

        void schedulePendingDma()
        {
            // Runs after every IOP instruction. The braces were missing: the cache refresh below ran each instruction
            // (a std::map walk) although only a new DMA start changes the map here. Same result, braces added.
            if (!memory.dmaStartPending())
                return;
            if (const auto dma = memory.takeDmaStart())
            {
                pendingDmaInterrupts[dma->irq] = totalCycles + dma->delayCycles;
                nextDmaDue = UINT64_MAX;
                for (const auto &[pirq, pcycle] : pendingDmaInterrupts)
                    nextDmaDue = std::min(nextDmaDue, pcycle);
            }
        }

        bool readRam(uint32_t address, void *destination, size_t size) const
        {
            return memory.readRam(address, destination, size);
        }

        bool writeRam(uint32_t address, const void *source, size_t size)
        {
            return memory.writeRam(address, source, size);
        }

        bool zeroRam(uint32_t address, size_t size)
        {
            return memory.zeroRam(address, size);
        }

        bool isHardwareAddress(uint32_t phys) const
        {
            return memory.isHardwareAddress(phys);
        }

        uint32_t allocate(uint32_t size, uint32_t alignment = 16u, std::optional<uint32_t> fixed = std::nullopt)
        {
            return memory.allocate(size, alignment, fixed);
        }

        bool freeAllocation(uint32_t address)
        {
            return memory.freeAllocation(address);
        }

        void log(LogLevel level, std::string_view text)
        {
            host.log(level, text);
        }

        bool checkInterrupt(CpuState &cpu)
        {
            const uint32_t status = cpu.cop0[12];
            if ((status & 1u) == 0u)
                return false;
            if ((status & 0x2u) != 0u)
                return false;
            const bool pending = memory.interruptControl() != 0u && (memory.interruptStatus() & memory.interruptMask()) != 0u;
            if (!pending)
                return false;
            cpu.cop0[13] |= 0x400u;
            cpuCore.raiseException(cpu, 0u, cpu.pc, false);
            return true;
        }

        enum class ImportDisposition
        {
            Handled,
            JumpToGuest,
            Missing,
        };

        ImportDisposition dispatchImport(const IopImportCall &call, CpuState &cpu)
        {
            const uint32_t a0 = cpu.gpr[4];
            auto setV0 = [&](uint32_t value)
            {
                cpu.gpr[2] = value;
            };

            if (iequals(call.library, "sysmem") && sysmem.dispatchImport(call.ordinal, cpu))
                return ImportDisposition::Handled;

            if (iequals(call.library, "cdvdman") && cdvd.dispatchImport(call.ordinal, cpu))
            {
                if (const auto callback = cdvd.takeCompletionCallback())
                {
                    pendingGuestCallbacks.emplace(
                        totalCycles + kCdvdCompletionCycles,
                        ScheduledGuestCallback{
                            callback->address,
                            callback->gp,
                            callback->reason,
                        });
                }
                return ImportDisposition::Handled;
            }

            if (iequals(call.library, "loadcore") && loadcore.dispatchImport(call.ordinal, cpu))
                return ImportDisposition::Handled;

            if (iequals(call.library, "thbase") || iequals(call.library, "threadman"))
            {
                return kernel.dispatchThreadImport(call.ordinal, cpu, totalCycles)
                           ? ImportDisposition::Handled
                           : ImportDisposition::Missing;
            }
            if (iequals(call.library, "thsemap"))
            {
                return kernel.dispatchSemaphoreImport(call.ordinal, cpu)
                           ? ImportDisposition::Handled
                           : ImportDisposition::Missing;
            }
            if (iequals(call.library, "thevent"))
            {
                return kernel.dispatchEventImport(call.ordinal, cpu)
                           ? ImportDisposition::Handled
                           : ImportDisposition::Missing;
            }
            if (iequals(call.library, "sifcmd"))
            {
                return rpc.dispatchSifCmdImport(call.ordinal, cpu)
                           ? ImportDisposition::Handled
                           : ImportDisposition::Missing;
            }
            if (iequals(call.library, "intrman") && intrman.dispatchImport(call.ordinal, cpu, *this))
                return ImportDisposition::Handled;
            if (iequals(call.library, "secrman"))
            {
                switch (call.ordinal)
                {
                case 4: // SecrSetMcCommandHandler
                    secrMcCommandHandler = {a0, cpu.gpr[28]};
                    setV0(0);
                    return ImportDisposition::Handled;
                case 5: // SecrSetMcDevIDHandler
                    secrMcDevIdHandler = {a0, cpu.gpr[28]};
                    setV0(0);
                    return ImportDisposition::Handled;
                default:
                    break;
                }
            }
            if (iequals(call.library, "modload") && call.ordinal == 13u)
            {
                checkKelfPathCallback = {a0, cpu.gpr[28]};
                setV0(0);
                return ImportDisposition::Handled;
            }
            if (iequals(call.library, "ioman") && ioman.dispatchImport(call.ordinal, cpu, *this))
                return ImportDisposition::Handled;
            if (iequals(call.library, "sifman"))
            {
                return rpc.dispatchSifManImport(call.ordinal, cpu)
                           ? ImportDisposition::Handled
                           : ImportDisposition::Missing;
            }
            if (iequals(call.library, "vblank") && vblank.dispatchImport(call.ordinal, cpu, totalCycles))
                return ImportDisposition::Handled;
            if (iequals(call.library, "timrman") && timrman.dispatchImport(call.ordinal, cpu, totalCycles))
                return ImportDisposition::Handled;
            if (iequals(call.library, "dmacman"))
            {
                setV0(0);
                return ImportDisposition::Handled;
            }
            if (iequals(call.library, "stdio") && stdio.dispatchImport(call.ordinal, cpu))
                return ImportDisposition::Handled;
            if (iequals(call.library, "sysclib"))
            {
                return sysclib.dispatchImport(call.ordinal, cpu)
                           ? ImportDisposition::Handled
                           : ImportDisposition::Missing;
            }
            if (iequals(call.library, "heaplib") && heaplib.dispatchImport(call.ordinal, cpu))
                return ImportDisposition::Handled;

            const uint32_t target = imports.resolve(call.library, call.ordinal, call.version);
            if (target != 0u)
            {
                cpu.pc = target;
                cpu.branchPending = false;
                return ImportDisposition::JumpToGuest;
            }

            std::ostringstream out;
            out << "[IOP] unhandled import " << call.library << ':' << call.ordinal
                << " version=0x" << std::hex << call.version << " pc=0x" << cpu.pc;
            log(LogLevel::Warning, out.str());
            setV0(0);
            return ImportDisposition::Missing;
        }

        bool step(CpuState &cpu)
        {
            if (cpu.stopped)
                return false;
            if (cpu.pc == kThreadReturnSentinel || cpu.pc == kCallReturnSentinel)
            {
                cpu.stopped = true;
                return false;
            }
            const uint32_t physPc = physicalAddress(cpu.pc);
            if (physPc >= kRamSize)
            {
                std::ostringstream out;
                out << "[IOP] execution outside RAM pc=0x" << std::hex << cpu.pc;
                log(LogLevel::Error, out.str());
                cpu.stopped = true;
                return false;
            }
            if (checkInterrupt(cpu))
                return true;

            // Import stubs start with "jr ra" (0x03E00008); look at the word inline before the out of line decode
            // (asked for every IOP instruction). Same result: decode returns nothing for any other word.
            uint32_t word = 0u;
            if ((physPc & 3u) == 0u)
                std::memcpy(&word, memory.ram().data() + physPc, sizeof(word));
            if (((physPc & 3u) != 0u || word == 0x03E00008u))
            if (const auto import = imports.decode(cpu.pc))
            {
                const ImportDisposition disposition = dispatchImport(*import, cpu);
                ++totalInstructions;
                ++totalCycles;
                if (disposition == ImportDisposition::JumpToGuest)
                    return true;
                cpu.pc = cpu.gpr[31];
                cpu.branchPending = false;
                return !cpu.stopped;
            }

            if (!nativeInterpretNext && !cpu.branchPending && !nativeBereiche.empty() && (physPc & 3u) == 0u)
                if (const native::IopNativeFn fn = nativeSuche(cpu.pc))
                {
                    native::IopNativeCtx x{cpu, memory, 128u};
                    g_spuIopCycle = totalCycles;
                    g_ts2IopPc = cpu.pc;
                    static const bool diff = [] { const char *e = std::getenv("PS2X_IOP_NATIVE_DIFF"); return e && *e == '1'; }();
                    static IopCpuState vor; static IopMemLog mlog;   // only used with PS2X_IOP_NATIVE_DIFF=1 (one IOP thread)
                    if (diff) { vor = cpu; mlog.e.clear(); mlog.pos = 0; mlog.replay = false; mlog.mismatch = false; memory.setLog(&mlog); }
                    const uint32_t n = fn(x);
                    if (diff)
                    {   // check: undo the native run's RAM writes, run the interpreter the same number of instructions with the
                        // recorded hardware accesses replayed, compare registers, branch/load state and every memory access
                        memory.setLog(nullptr);
                        if (n != 0u)
                        {
                            const IopCpuState nat = cpu;
                            memory.logUndo(mlog);
                            cpu = vor; mlog.replay = true; mlog.pos = 0; memory.setLog(&mlog);
                            for (uint32_t i = 0; i < n && !cpu.exception; ++i) cpuCore.executeInstruction(cpu);
                            memory.setLog(nullptr);
                            bool gleich = !mlog.mismatch && mlog.pos == mlog.e.size() && !cpu.exception && cpu.pc == nat.pc && cpu.hi == nat.hi && cpu.lo == nat.lo
                                          && cpu.pendingLoad == nat.pendingLoad && (!cpu.pendingLoad || (cpu.pendingLoadReg == nat.pendingLoadReg && cpu.pendingLoadValue == nat.pendingLoadValue))
                                          && cpu.branchPending == nat.branchPending && (!cpu.branchPending || cpu.branchTarget == nat.branchTarget);
                            for (int g = 1; g < 32; ++g) if (cpu.gpr[g] != nat.gpr[g]) gleich = false;
                            static uint64_t calls = 0, bad = 0; ++calls;
                            if (!gleich && bad++ < 40)
                            {
                                std::fprintf(stderr, "[IOP native DIFF] entry 0x%x n=%u pc %x/%x mem %d (%zu/%zu) exc %d pend %d/%d %x/%x %x/%x br %d/%d", vor.pc, n, nat.pc, cpu.pc, mlog.mismatch ? 1 : 0, mlog.pos, mlog.e.size(), cpu.exception ? 1 : 0,
                                             nat.pendingLoad ? 1 : 0, cpu.pendingLoad ? 1 : 0, nat.pendingLoadReg, cpu.pendingLoadReg, nat.pendingLoadValue, cpu.pendingLoadValue, nat.branchPending ? 1 : 0, cpu.branchPending ? 1 : 0);
                                for (int g = 1; g < 32; ++g) if (cpu.gpr[g] != nat.gpr[g]) std::fprintf(stderr, " r%d %x/%x", g, nat.gpr[g], cpu.gpr[g]);
                                std::fprintf(stderr, "\n");
                            }
                            if ((calls & 0xFFFFFu) == 0u) std::fprintf(stderr, "[IOP native DIFF] %llu native runs checked, %llu different\n", (unsigned long long)calls, (unsigned long long)bad);
                            cpu.exception = false;
                        }
                    }
                    if (n != 0u)
                    {
                        totalInstructions += n;
                        totalCycles += n;
                        nativeInstr += n; ++nativeCalls;
                        schedulePendingDma();
                        nativeInterpretNext = x.interpNext;
                        return !cpu.stopped;
                    }
                }
            {   // PS2X_IOPSTAT=1: share of IOP instructions run natively, and where the interpreter still runs
                static const bool st = std::getenv("PS2X_IOPSTAT") != nullptr;
                if (st)
                {
                    static std::map<uint32_t, uint64_t> hist; static uint64_t interp = 0, grund[4] = {0, 0, 0, 0}, naechste = 1u << 24;
                    ++interp; ++hist[cpu.pc & ~0xFFu];
                    ++grund[nativeInterpretNext ? 0 : cpu.branchPending ? 1 : (physPc & 3u) ? 2 : 3];
                    if (totalInstructions >= naechste)
                    {
                        naechste = totalInstructions + (1u << 24);
                        std::vector<std::pair<uint64_t, uint32_t>> v; for (auto &kv : hist) v.emplace_back(kv.second, kv.first);
                        std::sort(v.rbegin(), v.rend());
                        std::fprintf(stderr, "[iopstat] instr %llu native %llu (%.1f %%) interpreted %llu (after-native %llu, delay slot %llu, odd %llu, no native entry %llu) top:",
                                     (unsigned long long)totalInstructions, (unsigned long long)nativeInstr, 100.0 * nativeInstr / std::max<uint64_t>(1, totalInstructions),
                                     (unsigned long long)interp, (unsigned long long)grund[0], (unsigned long long)grund[1], (unsigned long long)grund[2], (unsigned long long)grund[3]);
                        for (size_t i = 0; i < v.size() && i < 12; ++i) std::fprintf(stderr, " %06x:%llu", v[i].second, (unsigned long long)v[i].first);
                        std::fprintf(stderr, "\n");
                    }
                }
            }
            nativeInterpretNext = false;
            g_spuIopCycle = totalCycles;
            g_ts2IopPc = cpu.pc;   // profiler (PS2X_PROFIL): which IOP code runs when a sample hits the interpreter
            const bool running = cpuCore.executeInstruction(cpu);
            schedulePendingDma();
            ++totalInstructions;
            ++totalCycles;
            return running;
        }

        uint32_t runCpu(CpuState &cpu, uint32_t instructionBudget)
        {
            CpuState *previous = activeCpu;
            activeCpu = &cpu;
            const uint64_t start = totalInstructions;
            uint64_t spuMark = start;
            while (!cpu.stopped && !cpu.yielded && totalInstructions - start < instructionBudget)
            {
                if (!step(cpu))
                    break;
                // Keep the SPU2 running during an ongoing call too (RPC server, callback): libsd actively waits there
                // for the end of the DMA (sceSdVoiceTransStatus). Without this the end never arrived, the next
                // sceSdVoiceTrans found the channel busy and the sound bank parts were lost (no gunshot sounds).
                if (totalInstructions - spuMark >= 128u)
                {
                    spuMark += 128u * ((totalInstructions - spuMark) / 128u);
                    serviceSpu();
                }
                if (!servicingDmaInterrupts && !pendingDmaInterrupts.empty())
                    servicePendingDmaInterrupts();
                if (!servicingGuestCallbacks && !pendingGuestCallbacks.empty())
                    servicePendingGuestCallbacks();
            }
            activeCpu = previous;
            return static_cast<uint32_t>(totalInstructions - start);
        }

        uint32_t callFunction(uint32_t address,
                              uint32_t a0,
                              uint32_t a1,
                              uint32_t a2,
                              uint32_t a3,
                              uint32_t gp,
                              uint32_t budget = kMaxCallInstructions)
        {
            struct CallDepthGuard
            {
                uint32_t &depth;
                ~CallDepthGuard() { --depth; }
            };

            const uint32_t depth = callDepth++;
            const CallDepthGuard depthGuard{callDepth};
            CpuState cpu{};
            cpu.pc = address;
            cpu.gpr[4] = a0;
            cpu.gpr[5] = a1;
            cpu.gpr[6] = a2;
            cpu.gpr[7] = a3;
            cpu.gpr[28] = gp;
            if (depth < kCallStackCapacity)
            {
                const uint32_t stackTop = kCallStackLimit - depth * kCallStackSize;
                cpu.gpr[29] = stackTop - 32u;
            }
            else if (activeCpu && activeCpu->gpr[29] > kCallStackBase + kStackGuardBytes)
            {
                // Extremely deep re-entrancy borrows unused space below the
                // suspended caller's live frame. Stack growth remains away
                // from the caller, so its saved registers stay intact.
                cpu.gpr[29] = (activeCpu->gpr[29] - kStackGuardBytes) & ~15u;
            }
            else
            {
                cpu.gpr[29] = kCallStackBase - 32u;
            }
            cpu.gpr[31] = kCallReturnSentinel;
            runCpu(cpu, budget);
            return cpu.gpr[2];
        }

        uint32_t executeGuestFunction(uint32_t address,
                                      uint32_t a0,
                                      uint32_t a1,
                                      uint32_t a2,
                                      uint32_t a3,
                                      uint32_t gp) override
        {
            return callFunction(address, a0, a1, a2, a3, gp);
        }

        uint32_t executeGuestFunctionWithBudget(uint32_t address,
                                                uint32_t a0,
                                                uint32_t a1,
                                                uint32_t a2,
                                                uint32_t a3,
                                                uint32_t gp,
                                                uint32_t instructionBudget) override
        {
            return callFunction(address, a0, a1, a2, a3, gp, instructionBudget);
        }

        // Not that good to use exception handling for control flow but will do for now
        void servicePendingDmaInterrupts()
        {
            if (servicingDmaInterrupts || pendingDmaInterrupts.empty() || totalCycles < nextDmaDue)
                return;

            servicingDmaInterrupts = true;

            std::vector<int> completed;
            for (auto it = pendingDmaInterrupts.begin(); it != pendingDmaInterrupts.end();)
            {
                if (it->second > totalCycles)
                {
                    ++it;
                    continue;
                }
                completed.push_back(it->first);
                it = pendingDmaInterrupts.erase(it);
            }
            nextDmaDue = UINT64_MAX;
            for (const auto &[pirq, pcycle] : pendingDmaInterrupts)
                nextDmaDue = std::min(nextDmaDue, pcycle);
            try
            {
                for (const int irq : completed)
                    (void)intrman.dispatchInterrupt(irq, *this);
            }
            catch (...)
            {
                servicingDmaInterrupts = false;
                throw;
            }
            servicingDmaInterrupts = false;
        }

        void servicePendingGuestCallbacks()
        {
            if (servicingGuestCallbacks || pendingGuestCallbacks.empty())
                return;

            std::vector<ScheduledGuestCallback> callbacks;
            for (auto it = pendingGuestCallbacks.begin(); it != pendingGuestCallbacks.end();)
            {
                if (it->first > totalCycles)
                    break;
                callbacks.push_back(it->second);
                it = pendingGuestCallbacks.erase(it);
            }
            if (callbacks.empty())
                return;

            servicingGuestCallbacks = true;
            try
            {
                for (const ScheduledGuestCallback &callback : callbacks)
                {
                    if (callback.function != 0u)
                    {
                        (void)callFunction(callback.function,
                                           callback.argument,
                                           0u,
                                           0u,
                                           0u,
                                           callback.gp,
                                           100000u);
                    }
                }
            }
            catch (...)
            {
                servicingGuestCallbacks = false;
                throw;
            }
            servicingGuestCallbacks = false;
        }

        // ps2x: real SPU2 - let it mix sound regularly and pass its interrupts to the IOP
        static constexpr uint64_t kSpuSliceCycles = 768u; // ~ 1 output sample (48 kHz) at 36.864 MHz
        uint64_t lastSpuAsync = 0;
        bool servicingSpu = false;
        // returns true when an SPU2 interrupt was dispatched (a thread may have become ready)
        bool serviceSpu()
        {
            if (!g_spuBridge.async || servicingSpu)
                return false;
            g_spuIopCycle = totalCycles;
            if (totalCycles - lastSpuAsync >= kSpuSliceCycles)
            {
                g_spuBridge.async(static_cast<unsigned int>(totalCycles));
                lastSpuAsync = totalCycles;
            }
            const unsigned int m = g_spuBridge.takeIrqs ? g_spuBridge.takeIrqs() : 0u;
            if (!m)
                return false;
            servicingSpu = true;
            try
            {
                if ((m & 2u) && !memory.consumeSpuDmaIgnore(0)) { memory.finishSpuDma(0); (void)intrman.dispatchInterrupt(0x24, *this); }
                if ((m & 4u) && !memory.consumeSpuDmaIgnore(1)) { memory.finishSpuDma(1); (void)intrman.dispatchInterrupt(0x28, *this); }
                if (m & 1u) (void)intrman.dispatchInterrupt(9, *this);
            }
            catch (...)
            {
                servicingSpu = false;
                throw;
            }
            servicingSpu = false;
            return true;
        }

        void runCycles(uint64_t cycles) noexcept
        {
            static const bool sprung = [] { const char *e = std::getenv("TS2_IOP_SPRUNG"); return !(e && *e == '0'); }();
            if (sprung && idleValid && runDepth == 0 && totalCycles + cycles <= idleUntil)
            {
                totalCycles += cycles;
                return;
            }
            idleValid = false;
            ++runDepth;
            try
            {
                const uint64_t target = totalCycles + cycles;
                while (totalCycles < target)
                {
                    idleValid = false;
                    serviceSpu();
                    servicePendingDmaInterrupts();
                    servicePendingGuestCallbacks();
                    timrman.serviceDue(totalCycles, *this);
                    IopThread *next = kernel.beginNextReady(totalCycles);
                    if (!next)
                    {
                        uint64_t nextWake = kernel.nextWakeCycle(UINT64_MAX);   // uncapped: the idle jump needs the real next event (min(target, ...) below as before)
                        nextWake = std::min(nextWake, nextDmaDue);
                        if (!pendingGuestCallbacks.empty())
                            nextWake = std::min(nextWake, pendingGuestCallbacks.begin()->first);
                        nextWake = timrman.nextEventCycle(nextWake);
                        // Idle IOP (all threads waiting): until the next thread wake, DMA, callback or timer event nothing
                        // but the SPU2 can change state, so step the SPU2 from output sample to output sample (every 768
                        // cycles, exactly as before and as PCSX2) without re-running the whole scheduler round for each
                        // sample. An SPU2 interrupt can ready a thread -> back to the full round at once.
                        // Profile pc838: the scheduler rounds while idle were ~3.5 % of all CPU time. TS2_IOP_LEERLAUF=0 = old.
                        static const bool leerlauf = [] { const char *e = std::getenv("TS2_IOP_LEERLAUF"); return !(e && *e == '0'); }();
                        if (leerlauf && g_spuBridge.async && !servicingSpu)
                        {
                            const uint64_t grenze = std::min(target, nextWake);
                            bool irq = false;
                            while (!irq && lastSpuAsync + kSpuSliceCycles < grenze)
                            {
                                totalCycles = std::max(totalCycles + 1u, lastSpuAsync + kSpuSliceCycles);
                                irq = serviceSpu();
                            }
                            if (irq)
                                continue;   // full round now: the interrupt may have readied a thread
                        }
                        if (g_spuBridge.async)
                            nextWake = std::min(nextWake, lastSpuAsync + kSpuSliceCycles);
                        totalCycles = std::max(totalCycles + 1u, std::min(target, nextWake));
                        if (sprung && runDepth == 1 && totalCycles == target && nextWake >= target)
                        {
                            idleUntil = nextWake;
                            idleValid = true;
                        }
                        continue;
                    }
                    const uint64_t before = totalCycles;
                    runCpu(next->cpu, static_cast<uint32_t>(std::min<uint64_t>(kDefaultSlice, target - totalCycles)));
                    kernel.endTimeslice(*next, kThreadReturnSentinel);
                    if (totalCycles == before)
                        ++totalCycles;
                }
            }
            catch (...)
            {
                // Runtime scheduling must never throw through EeScheduler::accountCycles().
                idleValid = false;
            }
            --runDepth;
        }

        ModuleLoadResult loadImage(std::string path, std::span<const uint8_t> image, const void *arguments, uint32_t argumentSize)
        {
            ModuleLoadResult result{true, -1, -1};
            const IopImageLoadResult loaded = IopModuleLoader::load(image, memory, moduleCursor);
            moduleCursor = loaded.nextModuleCursor;
            if (!loaded)
            {
                if (loaded.error == IopImageLoadError::InvalidElf)
                    log(LogLevel::Error, "[IOP] rejected invalid/non-MIPS IRX ELF");
                else if (loaded.error == IopImageLoadError::ArenaExhausted)
                    log(LogLevel::Error, "[IOP] module arena exhausted");
                return result;
            }
            if (!loaded.relocationsComplete)
                log(LogLevel::Warning, "[IOP] one or more IRX relocations were unsupported");

            Module module;
            module.id = nextModuleId++;
            module.path = std::move(path);
            const size_t slash = module.path.find_last_of("/\\:");
            module.name = slash == std::string::npos ? module.path : module.path.substr(slash + 1u);
            module.base = loaded.base;
            module.size = loaded.size;
            module.entry = loaded.entry;
            module.gp = loaded.gp;
            // PS2X_IOP_DUMP=<dir> (9 Dec, native IOP translation): the loaded, relocated module image as it sits in IOP RAM
            // (<name>_<base>.bin) plus one index line "name base size entry gp", input for tools/iop_rec.py
            if (const char *dd = std::getenv("PS2X_IOP_DUMP"); dd && *dd && module.base + module.size <= kRamSize)
            {
                char nm[64]; std::snprintf(nm, sizeof nm, "%s_%06x.bin", module.name.c_str(), module.base);
                for (char *q = nm; *q; ++q) if (*q == '/' || *q == '\\' || *q == ':' || *q == ';') *q = '_';
                if (FILE *f = std::fopen((std::string(dd) + "/" + nm).c_str(), "wb")) { std::fwrite(memory.ram().data() + module.base, 1, module.size, f); std::fclose(f); }
                if (FILE *f = std::fopen((std::string(dd) + "/index.txt").c_str(), "a")) { std::fprintf(f, "%s %06x %x %06x %06x\n", nm, module.base, module.size, module.entry, module.gp); std::fclose(f); }
            }

            nativeAnmelden(module);

            uint32_t args = 0u;
            if (arguments && argumentSize)
            {
                args = allocate(argumentSize + 1u, 16u);
                if (args)
                {
                    writeRam(args, arguments, argumentSize);
                    write8(args + argumentSize, 0u);
                }
            }
            const uint32_t startResult = callFunction(module.entry, argumentSize, args, 0u, 0u, module.gp);
            if (args)
                freeAllocation(args);
            module.resident = startResult == 0u || startResult == 2u;
            result.moduleId = module.id;
            result.startResult = static_cast<int32_t>(startResult);
            modules[module.id] = std::move(module);

            std::ostringstream out;
            out << "[IOP] loaded IRX id=" << result.moduleId
                << " entry=0x" << std::hex << modules[result.moduleId].entry
                << " base=0x" << modules[result.moduleId].base
                << " start=" << std::dec << result.startResult;
            log(LogLevel::Info, out.str());
            return result;
        }

        ModuleLoadResult loadModule(std::string_view path, const void *arguments, uint32_t argumentSize)
        {
            std::vector<uint8_t> image;
            if (!IopModuleLoader::readWholeHostFile(host, path, image))
            {
                log(LogLevel::Warning, std::string("[IOP] failed to open IRX '") + std::string(path) + "'");
                return {true, -1, -1};
            }
            return loadImage(std::string(path), image, arguments, argumentSize);
        }

        ModuleLoadResult loadModuleBuffer(uint32_t guestAddress, const void *arguments, uint32_t argumentSize)
        {
            std::vector<uint8_t> image;
            if (!IopModuleLoader::readElfFromGuest(host, guestAddress, image))
                return {true, -1, -1};
            std::ostringstream tag;
            tag << "buffer@0x" << std::hex << guestAddress;
            return loadImage(tag.str(), image, arguments, argumentSize);
        }

        bool stopModule(int32_t moduleId, int32_t *result)
        {
            auto it = modules.find(moduleId);
            if (it == modules.end())
                return false;
            // A removable IRX normally exposes a stop entry through module metadata. We do not guess it; terminate owned execution and release the image cleanly.
            kernel.terminateThreadsInRange(it->second.base, it->second.size);
            std::erase_if(nativeBereiche, [&](const NativeBereich &b) { return b.base == it->second.base; });
            rpc.removeServersInRange(it->second.base, it->second.size);
            imports.eraseRange(it->second.base, it->second.size);
            modules.erase(it);
            kernel.cleanupDeadThreads();
            if (result)
                *result = 0;
            return true;
        }

        IopHost &host;
        IopMemory memory;
        IopSysmem sysmem;
        IopKernel kernel;
        IopCdvd cdvd;
        IopVblank vblank;
        IopRpcBridge rpc;
        IopSysclib sysclib;
        IopStdio stdio;
        IopHeaplib heaplib;
        IopIntrman intrman;
        IopTimrman timrman;
        IopIoman ioman;
        IopCpuCore cpuCore;
        IopImportRegistry imports;
        IopLoadcore loadcore;
        std::map<int, Module> modules;
        std::map<int, uint64_t> pendingDmaInterrupts;
        uint64_t nextDmaDue = UINT64_MAX; // earliest completion in pendingDmaInterrupts (cache)
        std::multimap<uint64_t, ScheduledGuestCallback> pendingGuestCallbacks;
        uint32_t nextModuleId = 1;
        uint32_t moduleCursor = kModuleLoadBase;
        uint64_t totalCycles = 0;
        uint64_t totalInstructions = 0;
        // Idle jump (10 Dec): once a run found the IOP idle up to idleUntil (no thread ready, next thread wake / DMA /
        // callback / timer / SPU2 tick not before it) and nothing outside touched the IOP since, the next runs up to
        // that cycle do exactly what the full round would do: only move the clock. Any call from outside clears it.
        uint64_t idleUntil = 0;
        bool idleValid = false;
        int runDepth = 0;
        // Native IOP code (iop_native.h): per active module a dense table guest pc -> native function
        struct NativeBereich { uint32_t base, size; std::vector<native::IopNativeFn> fn; };
        std::vector<NativeBereich> nativeBereiche;
        bool nativeInterpretNext = false;
        uint64_t nativeInstr = 0, nativeCalls = 0;
        static bool nativeAn() { static const bool an = [] { const char *e = std::getenv("PS2X_IOP_NATIVE"); return !(e && *e == '0'); }(); return an; }
        void nativeAnmelden(const Module &mo)
        {
            const auto &reg = native::registry();
            if (!nativeAn() || !reg.modules || mo.base + mo.size > kRamSize) return;
            uint64_t h = 0xcbf29ce484222325ull;
            const uint8_t *p = memory.ram().data() + mo.base;
            for (uint32_t i = 0; i < mo.size; ++i) { h ^= p[i]; h *= 0x100000001b3ull; }
            for (size_t i = 0; i < reg.count; ++i)
            {
                const auto &m = reg.modules[i];
                if (m.base != mo.base || m.size != mo.size || m.hash != h) continue;
                NativeBereich b{mo.base, mo.size, std::vector<native::IopNativeFn>(mo.size / 4u, nullptr)};
                for (size_t k = 0; k < m.count; ++k) if (m.entries[k].pc >= mo.base && m.entries[k].pc < mo.base + mo.size) b.fn[(m.entries[k].pc - mo.base) >> 2] = m.entries[k].fn;
                nativeBereiche.push_back(std::move(b));
                std::fprintf(stderr, "[IOP] native code active for %s (base 0x%x, %zu entries)\n", mo.name.c_str(), mo.base, m.count);
                return;
            }
            if (reg.count) std::fprintf(stderr, "[IOP] no native code for %s (base 0x%x size 0x%x hash %016llx): interpreted\n", mo.name.c_str(), mo.base, mo.size, (unsigned long long)h);
        }
        native::IopNativeFn nativeSuche(uint32_t pc) const
        {
            const uint32_t phys = pc & 0x1FFFFFFFu;
            for (const auto &b : nativeBereiche) if (phys - b.base < b.size) return b.fn[(phys - b.base) >> 2];
            return nullptr;
        }
        uint64_t eeCycleCarry = 0;
        // IOP clock locked to the EE (PCSX2: IOP = EE / 8, always). Synchronous IOP work (RPC servers, callbacks,
        // callFunction) also advances totalCycles; with a relative target that time was never paid back and the IOP
        // clock, and with it the SPU2 output, ran ~0.7 % ahead of the EE: 806 instead of 801 samples per NTSC frame,
        // sounds in long cutscenes came earlier and earlier against the picture. The target is now absolute: IOP time
        // spent in a synchronous call is repaid from the following EE slices. PS2X_IOP_LOCK=0 = old behaviour.
        uint64_t eeLockedTarget = 0;
        bool eeLockedInit = false;
        CpuState *activeCpu = nullptr;
        std::string lastError;
        bool servicingDmaInterrupts = false;
        bool servicingGuestCallbacks = false;
        uint32_t callDepth = 0u;
        GuestCallback secrMcCommandHandler;
        GuestCallback secrMcDevIdHandler;
        GuestCallback checkKelfPathCallback;
    };

    IopEmulator::IopEmulator(IopHost &host)
        : m_impl(std::make_unique<Impl>(host))
    {
    }

    IopEmulator::~IopEmulator() = default;

    void IopEmulator::reset()
    {
        m_impl->idleValid = false;
        m_impl->reset();
    }

    ModuleLoadResult IopEmulator::loadModule(std::string_view path, const void *arguments, uint32_t argumentSize)
    {
        m_impl->idleValid = false;
        return m_impl->loadModule(path, arguments, argumentSize);
    }

    ModuleLoadResult IopEmulator::loadModuleBuffer(uint32_t guestAddress, const void *arguments, uint32_t argumentSize)
    {
        m_impl->idleValid = false;
        return m_impl->loadModuleBuffer(guestAddress, arguments, argumentSize);
    }

    bool IopEmulator::stopModule(int32_t moduleId, int32_t *result)
    {
        m_impl->idleValid = false;
        return m_impl->stopModule(moduleId, result);
    }

    void IopEmulator::runEeCycles(uint64_t eeCycles) noexcept
    {
        const uint64_t total = m_impl->eeCycleCarry + eeCycles;
        const uint64_t iopCycles = total / 8u;
        m_impl->eeCycleCarry = total % 8u;
        static const bool lockOn = [] { const char *e = std::getenv("PS2X_IOP_LOCK"); return !(e && *e == '0'); }();
        if (!lockOn)
        {
            if (iopCycles)
                m_impl->runCycles(iopCycles);
            return;
        }
        auto &im = *m_impl;
        if (!im.eeLockedInit) { im.eeLockedTarget = im.totalCycles; im.eeLockedInit = true; }
        im.eeLockedTarget += iopCycles;
        // a debt larger than two frames (loading, long synchronous calls) is not repaid any more: the IOP must not stall
        constexpr uint64_t kMaxDebt = 2u * 614400u;
        if (im.totalCycles > im.eeLockedTarget + kMaxDebt)
            im.eeLockedTarget = im.totalCycles - kMaxDebt;
        if (im.eeLockedTarget > im.totalCycles)
            im.runCycles(im.eeLockedTarget - im.totalCycles);
    }

    RpcResult IopEmulator::handleRpc(const RpcRequest &request)
    {
        m_impl->idleValid = false;
        return m_impl->rpc.handleRpc(request, *m_impl);
    }

    bool IopEmulator::hasRpcServer(uint32_t sid) const noexcept
    {
        return m_impl->rpc.hasServer(sid);
    }

    void IopEmulator::onSifTransfer(const SifTransfer &transfer)
    {
        m_impl->idleValid = false;
        m_impl->rpc.onSifTransfer(transfer);
    }

    uint32_t IopEmulator::allocateMemory(uint32_t size, uint32_t alignment)
    {
        m_impl->idleValid = false;
        return m_impl->memory.allocate(size, alignment);
    }

    bool IopEmulator::freeMemory(uint32_t address)
    {
        m_impl->idleValid = false;
        return m_impl->memory.freeAllocation(address);
    }

    bool IopEmulator::readMemory(uint32_t address, void *destination, size_t size) const
    {
        return isMemoryRange(address, size) &&
               m_impl->memory.readRam(address, destination, size);
    }

    bool IopEmulator::writeMemory(uint32_t address, const void *source, size_t size)
    {
        m_impl->idleValid = false;
        return isMemoryRange(address, size) &&
               m_impl->memory.writeRam(address, source, size);
    }

    bool IopEmulator::zeroMemory(uint32_t address, size_t size)
    {
        m_impl->idleValid = false;
        return isMemoryRange(address, size) &&
               m_impl->memory.zeroRam(address, size);
    }

    bool IopEmulator::isMemoryRange(uint32_t address, size_t size) const
    {
        const bool physicalSegment = address < IopMemory::RamSize;
        const bool cachedSegment = address >= 0x80000000u && address < 0x80200000u;
        const bool uncachedSegment = address >= 0xA0000000u && address < 0xA0200000u;
        if (!physicalSegment && !cachedSegment && !uncachedSegment)
            return false;
        const uint32_t physical = IopMemory::physicalAddress(address);
        return physical <= IopMemory::RamSize && size <= IopMemory::RamSize - physical;
    }

    uint64_t IopEmulator::cycles() const noexcept
    {
        return m_impl->totalCycles;
    }

    uint64_t IopEmulator::instructions() const noexcept
    {
        return m_impl->totalInstructions;
    }

    uint32_t IopEmulator::loadedModuleCount() const noexcept
    {
        return static_cast<uint32_t>(m_impl->modules.size());
    }

    uint32_t IopEmulator::threadCount() const noexcept
    {
        return static_cast<uint32_t>(m_impl->kernel.threadCount());
    }

    uint32_t IopEmulator::rpcServerCount() const noexcept
    {
        return static_cast<uint32_t>(m_impl->rpc.serverCount());
    }

}
