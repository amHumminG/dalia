#include "core/Cpu.hpp"

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
	#include <xmmintrin.h>
#elif defined(_M_ARM64)
	#include <cfloat>
#endif

namespace dalia {

	#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)

	static constexpr unsigned int FTZ_DAZ_MASK = 0x8040u; // Bit 15 (FTZ) | Bit 6 (DAZ)

	ScopedNoDenormals::ScopedNoDenormals() noexcept {
		const unsigned int prev = _mm_getcsr();
		m_prevState             = static_cast<uint64_t>(prev);
		_mm_setcsr(prev | FTZ_DAZ_MASK);
	}

	ScopedNoDenormals::~ScopedNoDenormals() noexcept {
		_mm_setcsr(static_cast<unsigned int>(m_prevState));
	}

	#elif defined(__aarch64__)

	static constexpr uint64_t FZ_BIT = 1ULL << 24; // FPCR Flush-to-Zero

	ScopedNoDenormals::ScopedNoDenormals() noexcept {
		uint64_t prev = 0;
		__asm__ __volatile__("mrs %0, fpcr" : "=r"(prev));
		m_prevState = prev;
		__asm__ __volatile__("msr fpcr, %0" : : "r"(prev | FZ_BIT));
	}

	ScopedNoDenormals::~ScopedNoDenormals() noexcept {
		__asm__ __volatile__("msr fpcr, %0" : : "r"(m_prevState));
	}

	#elif defined(_M_ARM64)

	ScopedNoDenormals::ScopedNoDenormals() noexcept {
		unsigned int prev = 0;
		_controlfp_s(&prev, _DN_FLUSH, _MCW_DN);
		m_prevState = static_cast<uint64_t>(prev);
	}

	ScopedNoDenormals::~ScopedNoDenormals() noexcept {
		unsigned int unused = 0;
		_controlfp_s(&unused, static_cast<unsigned int>(m_prevState), _MCW_DN);
	}

	#else

	ScopedNoDenormals::ScopedNoDenormals() noexcept  = default;
	ScopedNoDenormals::~ScopedNoDenormals() noexcept = default;

	#endif

}
