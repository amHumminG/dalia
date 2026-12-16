#include "Resampler.hpp"
#include "core/Compiler.hpp"

namespace dalia {

	static inline float HermiteInterpolate(float frac, float xm1, float x0, float x1, float x2) {
		float c0 = x0;
		float c1 = 0.5f * (x1 - xm1);
		float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
		float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
		return ((c3 * frac + c2) * frac + c1) * frac + c0;
	}

	void ProcessResampler(
		ResamplerState& state,
		const float* DALIA_RESTRICT sourceData,
		uint32_t maxSourceFrames,
		uint32_t channels,
		float* DALIA_RESTRICT outBuffer,
		uint32_t maxOutputFrames,
		float phaseIncrement,
		uint32_t& outFramesGenerated,
		uint32_t& outFramesConsumed) {

		outFramesGenerated = 0;
		outFramesConsumed  = 0;
		float frac         = state.fractionalPhase;

		while (outFramesGenerated < maxOutputFrames) {
			// Shift new source samples into the 4-point window as needed
			while (frac >= 1.0f && outFramesConsumed < maxSourceFrames) {
				const float* srcFrame = sourceData + (outFramesConsumed * channels);
				for (uint32_t c = 0; c < channels; c++) {
					float* w = state.window[c];
					w[0]     = w[1];
					w[1]     = w[2];
					w[2]     = w[3];
					w[3]     = srcFrame[c];
				}
				frac -= 1.0f;
				outFramesConsumed++;
			}

			// Need the caller to wrap or supply the next chunk before we can interpolate
			if (frac >= 1.0f) break;

			float* outFrame = outBuffer + (outFramesGenerated * channels);
			for (uint32_t c = 0; c < channels; c++) {
				const float* w = state.window[c];
				outFrame[c]    = HermiteInterpolate(frac, w[0], w[1], w[2], w[3]);
			}

			outFramesGenerated++;
			frac += phaseIncrement;
		}

		state.fractionalPhase = frac;
	}
}
