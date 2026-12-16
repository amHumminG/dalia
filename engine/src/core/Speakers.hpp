#pragma once

#include "core/Math.hpp"

namespace dalia {

	enum class SpeakerLayout : uint8_t {
		Mono		= 0,
		Stereo		= 1,
		Surround51	= 2,
		Surround71	= 3
	};

	struct VirtualSpeaker {
		math::Vector3 direction;
		uint32_t channelIndex;
	};
}
