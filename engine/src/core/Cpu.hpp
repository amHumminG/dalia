#pragma once

/// @file Compiler.hpp
/// @brief Hardware/architecture states & features

#include <cstdint>

namespace dalia {

	/// @brief Enables hardware Flush-to-Zero (FTZ) and Denormals-Are-Zero (DAZ) for the current scope.
	struct ScopedNoDenormals {
		ScopedNoDenormals() noexcept;
		~ScopedNoDenormals() noexcept;

		ScopedNoDenormals(const ScopedNoDenormals&)            = delete;
		ScopedNoDenormals& operator=(const ScopedNoDenormals&) = delete;
		ScopedNoDenormals(ScopedNoDenormals&&)                 = delete;
		ScopedNoDenormals& operator=(ScopedNoDenormals&&)      = delete;

	private:
		uint64_t m_prevState = 0;
	};

}
