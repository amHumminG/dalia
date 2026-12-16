#pragma once

#include "core/Constants.hpp"

#include <cstdint>

namespace dalia {
	struct ResamplerState {
		// Starts at 3.0f so the first 3 source frames shift into [x0, x1, x2] before generating output
		float fractionalPhase         = 3.0f;
		float window[CHANNELS_MAX][4] = {}; // Per channel: [0]=xm1, [1]=x0, [2]=x1, [3]=x2
	};

	void ProcessResampler(
		ResamplerState& state,
		const float* sourceData,
		uint32_t maxSourceFrames,
		uint32_t channels,
		float* outBuffer,
		uint32_t maxOutputFrames,
		float phaseIncrement,
		uint32_t& outFramesGenerated,
		uint32_t& sourceFramesConsumed
	);
}
