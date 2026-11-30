#pragma once

#include "dalia/Result.hpp"
#include "dalia/Playback.hpp"
#include "dalia/Sound.hpp"
#include "dalia/Effect.hpp"

#include "core/Types.hpp"
#include "core/StateSyncPool.hpp"

#include "nodes/Voice.hpp"
#include "nodes/Listener.hpp"
#include "nodes/Bus.hpp"
#include "mixer/nodes/effects/Biquad.hpp"
#include "mixer/nodes/effects/FdnReverb.hpp"

#include <unordered_map>
#include <vector>

namespace dalia {

	class AsyncMessageBus;
	class AssetController;
	class IoController;
	struct AsyncMixerEvent;
	struct AsyncLoadEvent;

	struct MixControllerConfig {
		CoordinateSystem coordinateSystem = CoordinateSystem::LeftHanded;
		uint32_t voiceCapacity            = 64;
		uint32_t listenerCapacity         = 1;
		uint32_t busCapacity              = 32;
		uint32_t biquadCapacity           = 16;
		uint32_t fdnReverbCapacity		  = 16;
	};

	/// @brief Represents a playback instance waiting for an asset to be loaded before it can start playing.
	struct PendingPlayback {
		PlaybackHandle playback;
		uint64_t assetRawId = INVALID_RAW_ID;
	};

	class MixController {
	public:
		explicit MixController(const MixControllerConfig& config);
		~MixController();

		Result Initialize(
			AsyncMessageBus* asyncMessageBus,
			AssetController* assetController,
			IoController* ioController
			);
		void Shutdown();

		/// @brief Syncs dirty mirror parameters with their mixer counterparts.
		void SyncPools();

		// === Mix Settings API ===
		void SetGlobalDopplerFactor(float globalDopplerFactor);

		// === Playback API ===
		Result CreatePlayback(PlaybackHandle& playback, SoundHandle sound, PlaybackExitCallback exitCallback);

		Result RoutePlayback(PlaybackHandle playback, const char* bus);
		Result PlayPlayback(PlaybackHandle playback);
		Result PausePlayback(PlaybackHandle playback);
		Result StopPlayback(PlaybackHandle playback);
		void StopPlaybacksForSound(SoundHandle sound);
		Result SeekPlayback(PlaybackHandle playback, double timeInSeconds);

		Result SetPlaybackVolumeDb(PlaybackHandle playback, float volumeDb);
		Result SetPlaybackRate(PlaybackHandle playback, float rate);
		Result SetPlaybackStereoPan(PlaybackHandle playback, float stereoPan);
		Result SetPlaybackLooping(PlaybackHandle playback, bool looping);
		Result SetPlaybackSpatial(PlaybackHandle playback, bool spatial);

		Result SetPlaybackPosition(PlaybackHandle playback, math::Vector3 position);
		Result SetPlaybackVelocity(PlaybackHandle playback, math::Vector3 velocity);
		Result SetPlaybackDistanceMode(PlaybackHandle playback, DistanceMode distanceMode);
		Result SetPlaybackAttenuationCurve(PlaybackHandle playback, AttenuationCurve curve);
		Result SetPlaybackMinMaxDistance(PlaybackHandle playback, float minDistance, float maxDistance);
		Result SetPlaybackUseDoppler(PlaybackHandle playback, bool useDoppler);
		Result SetPlaybackDopplerFactor(PlaybackHandle playback, float dopplerFactor);
		Result SetPlaybackListenerMask(PlaybackHandle playback, ListenerMask listenerMask);

		// === Listener API ===
		Result SetListenerActive(uint32_t listenerIndex, bool active);
		Result SetListenerPosition(uint32_t listenerIndex, math::Vector3 position);
		Result SetListenerVelocity(uint32_t listenerIndex, math::Vector3 velocity);
		Result SetListenerDistanceProbePosition(uint32_t listenerIndex, math::Vector3 position);
		Result SetListenerOrientation(uint32_t listenerIndex, math::Vector3 forward, math::Vector3 up);
		Result SetListener3DAttributes(uint32_t listenerIndex,
			math::Vector3 position, math::Vector3 distanceProbePosition,
			math::Vector3 forward, math::Vector3 up, math::Vector3 velocity
			);

		// === Bus API ===
		Result CreateBus(const char* bus, const char* parentBus = "Master");
		Result DestroyBus(const char* bus);
		Result RouteBus(const char* bus, const char* parentBus);

		Result SetBusVolumeDb(const char* bus, float volumeDb);

		// === Effect API ===
		template <typename TParams>
			requires requires(TParams p) { p.Sanitize(); }
		Result CreateEffect(EffectHandle& effect, const TParams& params);
		Result DestroyEffect(EffectHandle effect);

		Result AttachEffect(EffectHandle effect, const char* bus, uint32_t effectSlot);
		Result DetachEffect(EffectHandle effect);

		template <typename TParams>
			requires requires(TParams p) { p.Sanitize(); }
		Result SetEffectParams(EffectHandle effect, const TParams& params);

		// === DSP Pool Accessors ===
		[[nodiscard]] StateSyncPool<Voice, VoiceMirror, VoiceParams>& GetVoicePool();
		[[nodiscard]] StateSyncPool<Listener, ListenerMirror, ListenerParams>& GetListenerPool();
		[[nodiscard]] StateSyncPool<Bus, BusMirror, BusParams>& GetBusPool();
		[[nodiscard]] StateSyncPool<Biquad, BiquadMirror, BiquadParams>& GetBiquadPool();
		[[nodiscard]] StateSyncPool<FdnReverb, FdnReverbMirror, FdnReverbParams>& GetFdnReverbPool();

	private:
		template <typename TParams>
		friend struct EffectTraits;

		// --- Lifecycle Helpers ---
		void HandleVoiceStoppedEvent(const AsyncMixerEvent& ev);
		void HandleSoundLoadedEvent(const AsyncLoadEvent& ev);
		void HandleSoundLoadFailedEvent(const AsyncLoadEvent& ev);
		Result PrepareDeferredVoice(PlaybackHandle playback, SoundHandle sound);
		void ResetAndFreeVoice(uint32_t vIndex);

		// --- Internal Validation & Lookup ---

		/// @brief Validates a playback handle.
		/// @param playback The handle to the playback instance.
		/// @return Dalia result code. Result::Ok if valid.
		Result Validate(PlaybackHandle playback);

		/// @brief Validates a listener index.
		/// @param listenerIndex The index of the listener instance.
		/// @return Dalia result code. Result::Ok if valid.
		Result Validate(uint32_t listenerIndex);

		/// @brief Validates a bus identifier.
		/// @param busIdentifier The identifier of the bus instance.
		/// @return Dalia result code. Result::Ok if valid.
		Result Validate(const char* busIdentifier);

		/// @brief Validates a effect handle.
		/// @param effect The handle to the effect instance.
		/// @return Dalia result code. Result::Ok if valid.
		Result Validate(EffectHandle effect);

		/// @brief Retrieves the index of a bus instance based on its identifier.
		/// @param busIdentifier The identifier of the bus instance.
		/// @param index The index to be populated.
		/// @return Dalia result code. Result::InvalidBus if the identifier does not match a valid bus instance.
		Result GetBusIndex(const char* busIdentifier, uint32_t& index);

		/// @brief Frees an effect from its pool. This function performs a bounds check but it doesn't perform any
		/// generation check.
		/// @param effect The handle to the effect instance.
		/// @return Dalia result code. Result::Ok if the effect was successfully freed.
		Result FreeEffectFromPool(EffectHandle effect);

		/// @brief Detaches an effect from its bus and updates both bus and effect states.
		/// @param effect The handle to the effect instance.
		/// @param fadeOut Determines whether or not the effect should fade out before getting detached by the mixer.
		/// @return Dalia result code. Result::Ok if the effect was successfully detached or if it was already detached.
		Result DetachEffectFromBus(EffectHandle effect, EffectMirror& eMirror,  bool fadeOut);

		/// @brief
		/// @param busIndex
		/// @param candidateParentBusIndex
		/// @return
		bool WouldCreateBusCycle(uint32_t busIndex, uint32_t candidateParentBusIndex) const;

		/// @brief Primitive for modifying the state of a voice. Handles all validation checks.
		/// @tparam TFunc The type of the callable task.
		/// @param playback The handle to the playback instance representing the voice.
		/// @param fn Modification task taking (VoiceMirror& vMirror, uint32_t vIndex). Should return a dalia::Result.
		/// @return Dalia result code.
		template <typename TFunc>
		Result ModifyVoice(PlaybackHandle playback, TFunc&& fn);

		/// @brief Convenience wrapper for modifying the DSP parameters of a voice. Automatically flags the parameters
		/// as dirty.
		/// @tparam TFunc The type of the callable task.
		/// @param playback The handle to the playback instance representing the voice.
		/// @param fn Modification task taking (VoiceParams& params).
		/// @return Dalia result code.
		template <typename TFunc>
		Result ModifyVoiceParams(PlaybackHandle playback, TFunc&& fn);

		/// @brief Primitive for modifying the state of a listener. Handles all validation checks.
		/// @tparam TFunc The type of the callable task.
		/// @param listenerIndex The index of the listener instance.
		/// @param fn Modification task taking (ListenerMirror& lMirror, uint32_t lIndex). Should return a dalia::Result.
		/// @return Dalia result code.
		template <typename TFunc>
		Result ModifyListener(uint32_t listenerIndex, TFunc&& fn);

		/// @brief Convenience wrapper for modifying the DSP parameters of a listener. Automatically flags the parameters
		/// as dirty.
		/// @tparam TFunc The type of the callable task.
		/// @param listenerIndex The index of the listener instance.
		/// @param fn Modification task taking (ListenerParams& params).
		/// @return Dalia result code.
		template <typename TFunc>
		Result ModifyListenerParams(uint32_t listenerIndex, TFunc&& fn);

		/// @brief Primitive for modifying the state of a bus. Handles all validation checks.
		/// @tparam TFunc The type of the callable task.
		/// @param identifier The identifier of the bus instance.
		/// @param fn Modification task taking (BusMirror& bMirror, uint32_t bIndex). Should return a dalia::Result.
		/// @return Dalia result code.
		template <typename TFunc>
		Result ModifyBus(const char* identifier, TFunc&& fn);

		/// @brief Convenience wrapper for modifying the DSP parameters of a bus. Automatically flags the parameters
		/// as dirty.
		/// @tparam TFunc The type of the callable task.
		/// @param identifier The identifier of the bus instance.
		/// @param fn Modification task taking (BusParams& params).
		/// @return Dalia result code.
		template <typename TFunc>
		Result ModifyBusParams(const char* identifier, TFunc&& fn);

		/// @brief Primitive for modifying the state of an effect. Handles all validation checks.
		/// @tparam TParams The parameter struct defining the effect type.
		/// @tparam TFunc The type of the callable task.
		/// @param effect The handle to the effect instance.
		/// @param fn Modification task taking (EffectMirror& eMirror, uint32_t eIndex). Should return a dalia::Result.
		/// @return Dalia result code.
		template <typename TParams, typename TFunc>
		Result ModifyEffect(EffectHandle effect, TFunc&& fn);

		/// @brief Runtime dispatcher for effect modification. Handles all validation checks.
		/// @tparam TFunc The parameter struct defining the effect type.
		/// @param effect The handle to the effect instance.
		/// @param fn Modification task taking (auto& eMirror, uint32_t eIndex). Should return a dalia::Result.
		/// @return Dalia result code.
		template <typename TFunc>
		Result ModifyEffect(EffectHandle effect, TFunc&& fn);

		/// @brief Convenience wrapper for modifying the DSP parameters of an effect. Automatically flags the parameters
		/// as dirty.
		/// @tparam TParams The parameter struct defining the effect type.
		/// @tparam TFunc The type of the callable task.
		/// @param effect The handle to the effect instance.
		/// @param fn Modification task taking (TParams& params).
		/// @return Dalia result code.
		template <typename TParams, typename TFunc>
		Result ModifyEffectParams(EffectHandle effect, TFunc&& fn);

		bool m_initialized                 = false;
		AsyncMessageBus* m_asyncMessageBus = nullptr;
		AssetController* m_assetController = nullptr;
		IoController* m_ioController       = nullptr;

		CoordinateSystem m_coordinateSystem = CoordinateSystem::LeftHanded;

		StateSyncPool<Voice, VoiceMirror, VoiceParams> m_voices;
		StateSyncPool<Listener, ListenerMirror, ListenerParams> m_listeners;
		StateSyncPool<Bus, BusMirror, BusParams> m_buses;
		std::unordered_map<BusID, uint32_t> m_busMap;

		StateSyncPool<Biquad, BiquadMirror, BiquadParams> m_biquads;
		StateSyncPool<FdnReverb, FdnReverbMirror, FdnReverbParams> m_fdnReverbs;

		std::vector<PendingPlayback> m_pendingPlaybacks;
	};
}

#include "MixController.inl"
