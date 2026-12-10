#pragma once

#include "core/Constants.hpp"
#include "dalia/Effect.hpp"
#include "mixer/nodes/Effect.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace dalia {

	struct FdnReverb {
	public:
		static constexpr size_t TANK_CHANNELS    = 8; // Must be power of 2
		static constexpr size_t DIFFUSION_STAGES = 4;

		static constexpr std::array<float, DIFFUSION_STAGES> DIFFUSION_STAGE_MS = {7.0f, 15.0f, 31.0f, 63.0f};
		static constexpr float TANK_MIN_DELAY_MS                                = 45.0f;

		static constexpr float MAX_MOD_DEPTH_MS = 1.5f;
		static constexpr std::array<float, TANK_CHANNELS> LFO_RATES_HZ{
		    0.23f, 0.29f, 0.37f, 0.43f, 0.51f, 0.59f, 0.67f, 0.73f};

		uint32_t gen = NO_GENERATION;

		void SetParams(const FdnReverbParams& params);
		void Prepare(float sampleRate);
		void Process(float* __restrict buffer, uint32_t frameCount, uint32_t channels);
		void Flush();
		void Reset();

	private:
		struct DelayLine {
			uint32_t offset     = 0;
			uint32_t mask       = 0;
			uint32_t writeIndex = 0;

			float ReadAt(const float* arena, uint32_t intDelay) const {
				return arena[offset + ((writeIndex - intDelay) & mask)];
			}

			float ReadPrecomputed(const float* arena, uint32_t intDelay, float frac) const {
				const float* buf    = arena + offset;
				const uint32_t idx0 = (writeIndex - intDelay) & mask;
				const uint32_t idx1 = (idx0 - 1u) & mask;
				return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
			}

			float ReadInterpolated(const float* arena, float delaySamples) const {
				const uint32_t intDelay = static_cast<uint32_t>(delaySamples);
				const float frac        = delaySamples - static_cast<float>(intDelay);
				return ReadPrecomputed(arena, intDelay, frac);
			}

			void Write(float* arena, float sample) {
				arena[offset + writeIndex] = sample;
				writeIndex                 = (writeIndex + 1u) & mask;
			}
		};

		struct DiffusionStage {
			std::array<DelayLine, TANK_CHANNELS> delays{};
			std::array<float, TANK_CHANNELS> baseSamples{};
			std::array<uint32_t, TANK_CHANNELS> staticIntDelays{};
			std::array<float, TANK_CHANNELS> staticFracs{};
			std::array<uint8_t, TANK_CHANNELS> permutation{};
			std::array<float, TANK_CHANNELS> polarity{};

			uint32_t PlanLayout(float sampleRate, float delayRangeMs, uint32_t seed, uint32_t arenaOffset);
			void UpdateStaticDelays(float roomSize);
			void ProcessStatic(float* arena, std::array<float, TANK_CHANNELS>& data);
			void ProcessDynamic(float* arena, std::array<float, TANK_CHANNELS>& data, float roomSize);
		};

		static void HadamardInPlace(std::array<float, TANK_CHANNELS>& data);
		static void HouseholderInPlace(std::array<float, TANK_CHANNELS>& data);

		float m_sampleRate = 48000.0f;
		FdnReverbParams m_params{};

		std::vector<float> m_arena;

		std::array<DelayLine, CHANNELS_MAX> m_preDelays{};
		uint32_t m_preDelaySamples = 0;

		std::array<DiffusionStage, DIFFUSION_STAGES> m_diffusers{};

		std::array<DelayLine, TANK_CHANNELS> m_tankDelays{};
		std::array<float, TANK_CHANNELS> m_feedbackGains{};
		std::array<float, TANK_CHANNELS> m_dampingState{};
		std::array<float, TANK_CHANNELS> m_lowCutState{};
		float m_dampingCoeff = 0.0f;
		float m_lowCutCoeff  = 0.0f;

		std::array<float, TANK_CHANNELS> m_tankBaseSamples{};
		std::array<float, TANK_CHANNELS> m_lfoPhase{};
		std::array<float, TANK_CHANNELS> m_lfoPhaseInc{};
		float m_modDepthSamples = 0.0f;
		float m_currentRoomSize = 0.6f;
		float m_cachedRoomSize  = -1.0f;
	};

	struct FdnReverbMirror : EffectMirror {
		FdnReverbParams params{};

		void Reset() {
			ResetBase();
			params = FdnReverbParams{};
		}
	};

}
