// SIMD for the runtime (4 Dec 2026, Android port): x86 keeps the real SSE/AVX intrinsics; arm64 (Android, ARM Linux) gets
// the same _mm_* calls on NEON through sse2neon (MIT, DLTcollab, copied next to this file).
#pragma once
#if defined(__aarch64__) || defined(_M_ARM64)
#include "sse2neon.h"
#else
#include <immintrin.h>
#endif
