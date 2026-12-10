#include "mixer/nodes/effects/FdnReverb.hpp"

#include "core/Profiler.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <numeric>
#include <random>

namespace dalia {

	namespace {
		constexpr float INV_SQRT_8 = static_cast<float>(std::numbers::sqrt2) * 0.25f;
	}

	// --- Matrix Operations ---

	void FdnReverb::HadamardInPlace(std::array<float, TANK_CHANNELS>& data) {
		static_assert(std::has_single_bit(TANK_CHANNELS), "TANK_CHANNELS must be power of 2");

		for (size_t h = 1; h < TANK_CHANNELS; h <<= 1) {
			for (size_t i = 0; i < TANK_CHANNELS; i += h * 2) {
				for (size_t j = i; j < i + h; j++) {
					const float a = data[j];
					const float b = data[j + h];
					data[j]       = a + b;
					data[j + h]   = a - b;
				}
			}
		}

		for (float& x : data) x *= INV_SQRT_8;
	}

	void FdnReverb::HouseholderInPlace(std::array<float, TANK_CHANNELS>& data) {
		float sum = 0.0f;
		for (float x : data) sum += x;

		constexpr float FACTOR = 2.0f / static_cast<float>(TANK_CHANNELS);
		const float offset     = sum * FACTOR;
		for (float& x : data) x -= offset;
	}

	// --- Diffuser ---

	uint32_t FdnReverb::DiffusionStage::PlanLayout(
	    float sampleRate, float delayRangeMs, uint32_t seed, uint32_t arenaOffset) {
		std::mt19937 rng(seed);
		const float rangeSamples   = delayRangeMs * 0.001f * sampleRate;
		const float minBaseSamples = std::max(1.0f / REVERB_ROOM_SIZE_MIN, 1.0f);

		for (size_t c = 0; c < TANK_CHANNELS; c++) {
			const float low  = rangeSamples * static_cast<float>(c) / static_cast<float>(TANK_CHANNELS);
			const float high = rangeSamples * static_cast<float>(c + 1) / static_cast<float>(TANK_CHANNELS);
			std::uniform_real_distribution<float> distribution(low, std::max(low, high));

			// Guarantees baseSamples[c] * roomSize >= 1.0f across all valid roomSize values
			baseSamples[c] = std::max(distribution(rng), minBaseSamples);

			const uint32_t minLen = static_cast<uint32_t>(std::ceil(baseSamples[c] * REVERB_ROOM_SIZE_MAX)) + 2u;
			const uint32_t bufLen = std::bit_ceil(std::max(minLen, 4u));

			delays[c].offset     = arenaOffset;
			delays[c].mask       = bufLen - 1u;
			delays[c].writeIndex = 0;
			arenaOffset += bufLen;
		}

		std::iota(permutation.begin(), permutation.end(), uint8_t{0});
		std::ranges::shuffle(permutation, rng);

		for (size_t c = 0; c < TANK_CHANNELS; c++) polarity[c] = (c % 2 == 0) ? 1.0f : -1.0f;
		std::ranges::shuffle(polarity, rng);

		return arenaOffset;
	}

	void FdnReverb::DiffusionStage::UpdateStaticDelays(float roomSize) {
		for (size_t c = 0; c < TANK_CHANNELS; c++) {
			const float d      = baseSamples[c] * roomSize;
			staticIntDelays[c] = static_cast<uint32_t>(d);
			staticFracs[c]     = d - static_cast<float>(staticIntDelays[c]);
		}
	}

	void FdnReverb::DiffusionStage::ProcessStatic(float* arena, std::array<float, TANK_CHANNELS>& data) {
		std::array<float, TANK_CHANNELS> delayed{};
		for (size_t c = 0; c < TANK_CHANNELS; c++) {
			delayed[c] = delays[c].ReadPrecomputed(arena, staticIntDelays[c], staticFracs[c]);
			delays[c].Write(arena, data[c]);
		}

		for (size_t c = 0; c < TANK_CHANNELS; c++) data[c] = delayed[permutation[c]] * polarity[c];
		HadamardInPlace(data);
	}

	void FdnReverb::DiffusionStage::ProcessDynamic(
	    float* arena, std::array<float, TANK_CHANNELS>& data, float roomSize) {
		std::array<float, TANK_CHANNELS> delayed{};
		for (size_t c = 0; c < TANK_CHANNELS; c++) {
			delayed[c] = delays[c].ReadInterpolated(arena, baseSamples[c] * roomSize);
			delays[c].Write(arena, data[c]);
		}

		for (size_t c = 0; c < TANK_CHANNELS; c++) data[c] = delayed[permutation[c]] * polarity[c];
		HadamardInPlace(data);
	}

	// --- FDN Reverb ---

	void FdnReverbParams::Sanitize() {
		decayTimeSeconds = std::clamp(decayTimeSeconds, REVERB_DECAY_TIME_SECONDS_MIN, REVERB_DECAY_TIME_SECONDS_MAX);
		roomSize         = std::clamp(roomSize, REVERB_ROOM_SIZE_MIN, REVERB_ROOM_SIZE_MAX);
		dampingHz        = std::clamp(dampingHz, REVERB_DAMPING_FREQUENCY_MIN, REVERB_DAMPING_FREQUENCY_MAX);
		preDelayMs       = std::clamp(preDelayMs, REVERB_PRE_DELAY_MILLISECONDS_MIN, REVERB_PRE_DELAY_MILLISECONDS_MAX);
		wetMix           = std::clamp(wetMix, MIX_MIN, MIX_MAX);
		dryMix           = std::clamp(dryMix, MIX_MIN, MIX_MAX);
		lowCutHz         = std::clamp(lowCutHz, REVERB_LOW_CUT_FREQUENCY_MIN, REVERB_LOW_CUT_FREQUENCY_MAX);
		modulation       = std::clamp(modulation, REVERB_MODULATION_MIN, REVERB_MODULATION_MAX);
	}

	void FdnReverb::Prepare(float sampleRate) {
		m_sampleRate = sampleRate;

		uint32_t arenaOffset = 0;

		// 1. Pre-delay layout (per input channel, executed before upmixing)
		const uint32_t maxPreMin =
		    static_cast<uint32_t>(std::ceil(REVERB_PRE_DELAY_MILLISECONDS_MAX * 0.001f * m_sampleRate)) + 1u;
		const uint32_t preBufLen = std::bit_ceil(std::max(maxPreMin, 4u));
		for (auto& pre : m_preDelays) {
			pre.offset     = arenaOffset;
			pre.mask       = preBufLen - 1u;
			pre.writeIndex = 0;
			arenaOffset += preBufLen;
		}

		// 2. Diffuser layout
		for (size_t s = 0; s < DIFFUSION_STAGES; ++s) {
			arenaOffset = m_diffusers[s].PlanLayout(
			    m_sampleRate, DIFFUSION_STAGE_MS[s], 0xDA11A001u + static_cast<uint32_t>(s), arenaOffset);
		}

		// 3. Feedback tank layout
		const float baseSamples   = TANK_MIN_DELAY_MS * 0.001f * m_sampleRate;
		const float maxModSamples = MAX_MOD_DEPTH_MS * 0.001f * m_sampleRate;

		for (size_t c = 0; c < TANK_CHANNELS; c++) {
			const float exponent = static_cast<float>(c) / static_cast<float>(TANK_CHANNELS);
			m_tankBaseSamples[c] = std::max(baseSamples * std::pow(2.0f, exponent), 1.0f);

			const uint32_t minLen =
			    static_cast<uint32_t>(std::ceil(m_tankBaseSamples[c] * REVERB_ROOM_SIZE_MAX + maxModSamples)) + 2u;
			const uint32_t bufLen = std::bit_ceil(std::max(minLen, 4u));

			m_tankDelays[c].offset     = arenaOffset;
			m_tankDelays[c].mask       = bufLen - 1u;
			m_tankDelays[c].writeIndex = 0;
			arenaOffset += bufLen;

			// Parabolic LFO phase in [-1, 1)
			m_lfoPhaseInc[c] = 2.0f * LFO_RATES_HZ[c] / m_sampleRate;
		}

		// Single contiguous allocation for all delay lines
		m_arena.assign(arenaOffset, 0.0f);

		Flush();
		SetParams(m_params);
		m_currentRoomSize = m_params.roomSize;
		m_cachedRoomSize  = -1.0f;
	}

	void FdnReverb::SetParams(const FdnReverbParams& params) {
		m_params = params;
		if (m_arena.empty()) return;

		m_preDelaySamples =
		    std::min(static_cast<uint32_t>(params.preDelayMs * 0.001f * m_sampleRate), m_preDelays[0].mask);
		m_modDepthSamples = params.modulation * MAX_MOD_DEPTH_MS * 0.001f * m_sampleRate;

		const float t60 = std::max(params.decayTimeSeconds, 0.05f);
		for (size_t c = 0; c < TANK_CHANNELS; c++) {
			if (params.freeze) {
				m_feedbackGains[c] = 1.0f;
			}
			else {
				const float delaySec = (m_tankBaseSamples[c] * params.roomSize) / m_sampleRate;
				m_feedbackGains[c]   = std::pow(10.0f, (-3.0f * delaySec) / t60);
			}
		}

		const float dampFc = std::clamp(m_params.dampingHz, 100.0f, m_sampleRate * 0.45f);
		m_dampingCoeff     = std::exp(-2.0f * std::numbers::pi_v<float> * dampFc / m_sampleRate);

		const float lowCutFc = std::clamp(params.lowCutHz, 10.0f, m_sampleRate * 0.25f);
		m_lowCutCoeff        = std::exp(-2.0f * std::numbers::pi_v<float> * lowCutFc / m_sampleRate);
	}

	void FdnReverb::Process(float* __restrict buffer, uint32_t frameCount, uint32_t channels) {
		DALIA_PROFILE_SCOPE_N("Process");

		if (m_arena.empty() || channels == 0) return;

		float* __restrict arena = m_arena.data();

		// Hoist hot scalars into registers
		const bool freeze                = m_params.freeze;
		const float targetRoomSize       = m_params.roomSize;
		const float dryMix               = m_params.dryMix;
		const float wetMix               = m_params.wetMix;
		const float dampCoeff            = m_dampingCoeff;
		const float oneMinusDamp         = 1.0f - dampCoeff;
		const float lowCutCoeff          = m_lowCutCoeff;
		const float oneMinusLowCut       = 1.0f - lowCutCoeff;
		const float modDepth             = m_modDepthSamples;
		const uint32_t preDelaySamples   = m_preDelaySamples;
		constexpr float LOW_CUT_STRENGTH = 0.35f;

		bool roomSizeSettled = std::abs(targetRoomSize - m_currentRoomSize) < 1e-5f;
		if (roomSizeSettled) {
			m_currentRoomSize = targetRoomSize;
			if (m_cachedRoomSize != m_currentRoomSize) {
				for (auto& d : m_diffusers) d.UpdateStaticDelays(m_currentRoomSize);
				m_cachedRoomSize = m_currentRoomSize;
			}
		}

		const uint32_t activeCh = std::min(channels, static_cast<uint32_t>(CHANNELS_MAX));

		for (uint32_t f = 0; f < frameCount; f++) {
			float* frame = buffer + (f * channels);

			std::array<float, TANK_CHANNELS> diffused{};
			if (!freeze) {
				// 1. Pre-delay on input channels ONLY (1-2 ch instead of 8), then upmix to 8 tank channels
				if (channels == CHANNELS_STEREO) {
					float inL = frame[0];
					float inR = frame[1];
					if (preDelaySamples > 0) {
						const float outL = m_preDelays[0].ReadAt(arena, preDelaySamples);
						const float outR = m_preDelays[1].ReadAt(arena, preDelaySamples);
						m_preDelays[0].Write(arena, inL);
						m_preDelays[1].Write(arena, inR);
						inL = outL;
						inR = outR;
					}
					inL *= 0.5f;
					inR *= 0.5f;
					for (size_t c = 0; c < TANK_CHANNELS; c += 2) {
						diffused[c]     = inL;
						diffused[c + 1] = inR;
					}
				}
				else if (channels == CHANNELS_MONO) {
					float in = frame[0];
					if (preDelaySamples > 0) {
						const float out = m_preDelays[0].ReadAt(arena, preDelaySamples);
						m_preDelays[0].Write(arena, in);
						in = out;
					}
					diffused.fill(in * 0.5f);
				}
				else {
					std::array<float, CHANNELS_MAX> preIn{};
					if (preDelaySamples > 0) {
						for (uint32_t c = 0; c < activeCh; c++) {
							preIn[c] = m_preDelays[c].ReadAt(arena, preDelaySamples);
							m_preDelays[c].Write(arena, frame[c]);
						}
					}
					else {
						for (uint32_t c = 0; c < activeCh; c++) preIn[c] = frame[c];
					}
					for (size_t c = 0; c < TANK_CHANNELS; c++) diffused[c] = preIn[c % activeCh] * 0.5f;
				}

				// 2. 4-stage Hadamard diffuser
				if (roomSizeSettled) {
					for (size_t s = 0; s < DIFFUSION_STAGES; s++) m_diffusers[s].ProcessStatic(arena, diffused);
				}
				else {
					m_currentRoomSize += 0.0005f * (targetRoomSize - m_currentRoomSize);
					for (size_t s = 0; s < DIFFUSION_STAGES; s++) {
						m_diffusers[s].ProcessDynamic(arena, diffused, m_currentRoomSize);
					}
				}
			}

			// 3. Feedback tank (parabolic LFO, damping, low-shelf, T60 gain)
			std::array<float, TANK_CHANNELS> tankOut{};
			std::array<float, TANK_CHANNELS> mixed{};
			const float curRoomSize = m_currentRoomSize;

			for (size_t c = 0; c < TANK_CHANNELS; c++) {
				float modOffset = 0.0f;
				if (modDepth > 0.0f) {
					const float p = m_lfoPhase[c];
					modOffset     = (4.0f * p * (1.0f - std::abs(p))) * modDepth;
					float nextP   = p + m_lfoPhaseInc[c];
					if (nextP >= 1.0f) nextP -= 2.0f;
					m_lfoPhase[c] = nextP;
				}

				const float delaySamples = std::max((m_tankBaseSamples[c] * curRoomSize) + modOffset, 1.0f);
				float sample             = m_tankDelays[c].ReadInterpolated(arena, delaySamples);

				if (!freeze) {
					sample            = oneMinusDamp * sample + dampCoeff * m_dampingState[c];
					m_dampingState[c] = sample;

					m_lowCutState[c] = oneMinusLowCut * sample + lowCutCoeff * m_lowCutState[c];
					sample -= m_lowCutState[c] * LOW_CUT_STRENGTH;
				}

				tankOut[c] = sample;
				mixed[c]   = sample * m_feedbackGains[c];
			}

			// 4. Householder feedback matrix + write back
			HouseholderInPlace(mixed);
			for (size_t c = 0; c < TANK_CHANNELS; c++) m_tankDelays[c].Write(arena, diffused[c] + mixed[c]);

			// 5. Downmix
			if (channels == CHANNELS_STEREO) {
				const float wetL = (tankOut[0] + tankOut[2] + tankOut[4] + tankOut[6]) * 0.5f;
				const float wetR = (tankOut[1] + tankOut[3] + tankOut[5] + tankOut[7]) * 0.5f;
				frame[0]         = frame[0] * dryMix + wetL * wetMix;
				frame[1]         = frame[1] * dryMix + wetR * wetMix;
			}
			else if (channels == CHANNELS_MONO) {
				float sum = 0.0f;
				for (float x : tankOut) sum += x;
				frame[0] = frame[0] * dryMix + (sum * INV_SQRT_8) * wetMix;
			}
			else {
				for (uint32_t c = 0; c < channels; c++) {
					frame[c] = frame[c] * dryMix + tankOut[c % TANK_CHANNELS] * wetMix;
				}
			}
		}
	}

	void FdnReverb::Flush() {
		std::fill(m_arena.begin(), m_arena.end(), 0.0f);

		for (auto& pre : m_preDelays) pre.writeIndex = 0;
		for (auto& diffuser : m_diffusers) {
			for (auto& d : diffuser.delays) d.writeIndex = 0;
		}
		for (size_t c = 0; c < TANK_CHANNELS; c++) {
			m_tankDelays[c].writeIndex = 0;
			m_lfoPhase[c]              = -1.0f + 2.0f * (static_cast<float>(c) / static_cast<float>(TANK_CHANNELS));
		}

		m_dampingState.fill(0.0f);
		m_lowCutState.fill(0.0f);
	}

	void FdnReverb::Reset() {
		gen++;

		Flush();
		SetParams(FdnReverbParams{});
		m_currentRoomSize = m_params.roomSize;
		m_cachedRoomSize  = -1.0f;
	}

}
