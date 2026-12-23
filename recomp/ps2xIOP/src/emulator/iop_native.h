// Native IOP code (9 Dec 2026): the game's IRX modules translated to C++ by tools/iop_rec.py from the images the IOP
// emulator loads (PS2X_IOP_DUMP). A module only runs natively when name, base, size and the FNV-1a hash of its image at
// load time match the translation; everything else stays on the interpreter (core/iop_cpu.cpp, the reference).
#pragma once
#include <cstddef>
#include <cstdint>
#include "core/iop_cpu.h"
#include "core/iop_memory.h"

namespace ps2x::iop::native
{
    struct IopNativeCtx
    {
        detail::IopCpuState &cpu;
        detail::IopMemory &mem;
        uint32_t budget;          // stop at the next taken jump after this many instructions
        bool interpNext = false;  // the instruction at cpu.pc has to run on the interpreter (exception, COP0, ...)
    };
    using IopNativeFn = uint32_t (*)(IopNativeCtx &);   // returns the number of guest instructions run (0 = none)
    struct IopNativeEntry { uint32_t pc; IopNativeFn fn; };
    struct IopNativeModule { const char *name; uint32_t base, size; uint64_t hash; const IopNativeEntry *entries; size_t count; };
    // set by the generated file (static initializer in the game build); empty without it
    struct IopNativeRegistry { const IopNativeModule *modules = nullptr; size_t count = 0; };
    IopNativeRegistry &registry();
}
