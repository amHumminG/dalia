#pragma once

#include "core/Compiler.hpp"

#include <cstdint>

struct PeakLimiter {
	float envelope    = 0.0f;
	float currentGain = 1.0f;

	float attackCoeff  = 0.0f;
	float releaseCoeff = 0.0f;
	float threshold    = 0.9f;

	void Initialize(float sampleRate, float attackMs = 2.0f, float releaseMs = 50.0f);

	void ProcessBuffer(float* DALIA_RESTRICT buffer, uint32_t frameCount, uint32_t channels);
};
