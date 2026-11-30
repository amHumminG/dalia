#include "mixer/MixController.hpp"

#include "asset/AssetController.hpp"
#include "platform/DeviceController.hpp"
#include "io/IoController.hpp"
#include "core/Assert.hpp"
#include "core/Profiler.hpp"

#include <algorithm>

namespace dalia {

	MixController::MixController(const MixControllerConfig& config)
	    : m_coordinateSystem(config.coordinateSystem), m_voices(config.voiceCapacity),
	      m_listeners(config.listenerCapacity), m_buses(config.busCapacity), m_biquads(config.biquadCapacity),
	      m_fdnReverbs(config.fdnReverbCapacity) {

		m_busMap.reserve(config.busCapacity);
	}

	MixController::~MixController() {
		Shutdown();
	}

	Result MixController::Initialize(
	    AsyncMessageBus* asyncMessageBus, AssetController* assetController, IoController* ioController) {
		DALIA_PROFILE_SCOPE_N("MixController::Initialize");

		m_asyncMessageBus = asyncMessageBus;
		m_assetController = assetController;
		m_ioController    = ioController;

		// Initialize master bus at index 0
		uint32_t masterIndex; // Temporary
		m_buses.Allocate(masterIndex);
		assert(masterIndex == MASTER_BUS_INDEX && "Master bus was not allocated at index 0.");
		m_buses.GetMirror(MASTER_BUS_INDEX).refCount = 1;
		m_buses.Get(MASTER_BUS_INDEX).isActive       = true;
		constexpr BusID masterId("Master");
		m_busMap[masterId] = MASTER_BUS_INDEX;

		// Initialize listener 0 to be active
		m_listeners.Get(0).params.isActive       = true;
		m_listeners.GetMirror(0).params.isActive = true;

		// Subscribe to mixer events
		m_asyncMessageBus->SubscribeToMixerEvent(
		    AsyncMixerEvent::Type::VoiceStopped, [this](const AsyncMixerEvent& ev) { HandleVoiceStoppedEvent(ev); });

		// Subscribe to load events
		m_asyncMessageBus->SubscribeToLoadEvent(
		    AsyncLoadEvent::Type::SoundLoaded, [this](const AsyncLoadEvent& ev) { HandleSoundLoadedEvent(ev); });
		m_asyncMessageBus->SubscribeToLoadEvent(AsyncLoadEvent::Type::SoundLoadFailed,
		    [this](const AsyncLoadEvent& ev) { HandleSoundLoadFailedEvent(ev); });

		m_initialized = true;
		return Result::Ok;
	}

	void MixController::Shutdown() {
		DALIA_PROFILE_SCOPE_N("MixController::Shutdown");

		if (!m_initialized) return;

		// Unsubscribe from mixer events
		m_asyncMessageBus->UnsubscribeFromMixerEvent(AsyncMixerEvent::Type::VoiceStopped);

		// Unsubscribe from load events
		m_asyncMessageBus->UnsubscribeFromLoadEvent(AsyncLoadEvent::Type::SoundLoaded);
		m_asyncMessageBus->UnsubscribeFromLoadEvent(AsyncLoadEvent::Type::SoundLoadFailed);

		m_asyncMessageBus = nullptr;
		m_assetController = nullptr;
		m_ioController    = nullptr;

		m_initialized = false;
	}

	void MixController::SyncPools() {
		DALIA_ASSERT(m_initialized, "MixController used before initialized.");
		DALIA_PROFILE_SCOPE_N("MixController::SyncPools");

		m_voices.Sync();
		m_listeners.Sync();
		m_buses.Sync();
		m_biquads.Sync();
		m_fdnReverbs.Sync();
	}

	void MixController::SetGlobalDopplerFactor(float globalDopplerFactor) {
		DALIA_ASSERT(m_initialized, "MixController used before initialized.");
		DALIA_PROFILE_SCOPE_N("MixController::SetGlobalDopplerFactor");

		float clampedGlobalDopplerFactor = std::clamp(globalDopplerFactor, DOPPLER_FACTOR_MIN, DOPPLER_FACTOR_MAX);
		m_asyncMessageBus->PublishMixerCommand(AsyncMixerCommand::SetGlobalDopplerFactor(clampedGlobalDopplerFactor));
	}

	StateSyncPool<Voice, VoiceMirror, VoiceParams>& MixController::GetVoicePool() {
		DALIA_ASSERT(m_initialized, "MixController used before initialized.");

		return m_voices;
	}

	StateSyncPool<Listener, ListenerMirror, ListenerParams>& MixController::GetListenerPool() {
		DALIA_ASSERT(m_initialized, "MixController used before initialized.");

		return m_listeners;
	}

	StateSyncPool<Bus, BusMirror, BusParams>& MixController::GetBusPool() {
		DALIA_ASSERT(m_initialized, "MixController used before initialized.");

		return m_buses;
	}

	StateSyncPool<Biquad, BiquadMirror, BiquadParams>& MixController::GetBiquadPool() {
		DALIA_ASSERT(m_initialized, "MixController used before initialized.");

		return m_biquads;
	}

	StateSyncPool<FdnReverb, FdnReverbMirror, FdnReverbParams>& MixController::GetFdnReverbPool() {
		DALIA_ASSERT(m_initialized, "MixController used before initialized.");

		return m_fdnReverbs;
	}

	Result MixController::Validate(PlaybackHandle playback) {
		return ModifyVoice(playback, [](const VoiceMirror&, uint32_t) { return Result::Ok; });
	}

	Result MixController::Validate(uint32_t listenerIndex) {
		return ModifyListener(listenerIndex, [](const ListenerMirror&, uint32_t) { return Result::Ok; });
	}

	Result MixController::Validate(const char* busIdentifier) {
		return ModifyBus(busIdentifier, [](const BusMirror&, uint32_t) { return Result::Ok; });
	}

	Result MixController::Validate(EffectHandle effect) {
		return ModifyEffect(effect, [](const EffectMirror&, uint32_t) { return Result::Ok; });
	}

	Result MixController::GetBusIndex(const char* busIdentifier, uint32_t& index) {
		if (!busIdentifier) return Result::InvalidBus;

		const BusID bId(busIdentifier);
		auto it = m_busMap.find(bId);
		if (it == m_busMap.end()) return Result::InvalidBus;

		index = it->second;
		return Result::Ok;
	}

	Result MixController::FreeEffectFromPool(EffectHandle effect) {
		uint32_t eIndex = effect.GetIndex();
		switch (effect.GetType()) {
			case EffectType::Biquad:
				if (eIndex >= m_biquads.Capacity()) return Result::InvalidHandle;
				m_biquads.Free(eIndex);
				DALIA_LOG_DEBUG(
				    LOG_CTX_API, "Destroyed biquad effect (index: %u, gen: %u).", eIndex, effect.GetGeneration());
				return Result::Ok;
			case EffectType::FdnReverb:
				if (eIndex >= m_fdnReverbs.Capacity()) return Result::InvalidHandle;
				m_fdnReverbs.Free(eIndex);
				DALIA_LOG_DEBUG(
				    LOG_CTX_API, "Destroyed fdn reverb effect (index: %u, gen: %u).", eIndex, effect.GetGeneration());
				return Result::Ok;
			default:
				return Result::InvalidHandle;
		}
	}

	Result MixController::DetachEffectFromBus(EffectHandle effect, EffectMirror& eMirror, bool fadeOut) {
		if (!eMirror.IsAttached()) return Result::Ok;

		uint32_t bIndex = eMirror.busIndex;
		uint32_t slot   = eMirror.effectSlot;

		// Send detach command to mixer
		auto cmd = fadeOut
			? AsyncMixerCommand::FadeDetachEffect(effect.GetIndex(), eMirror.gen, effect.GetType(), bIndex, slot)
			: AsyncMixerCommand::ForceDetachEffect(effect.GetIndex(), eMirror.gen, effect.GetType(), bIndex, slot);
		m_asyncMessageBus->PublishMixerCommand(cmd);

		// Update bus mirror
		BusMirror& bMirror = m_buses.GetMirror(bIndex);
		if (bMirror.effectSlots[slot] == effect) {
			bMirror.effectSlots[slot] = INVALID_EFFECT_HANDLE;
		}

		// Update effect mirror
		eMirror.busIndex   = NO_INDEX;
		eMirror.effectSlot = NO_INDEX;

		DALIA_LOG_DEBUG(LOG_CTX_API, "Detached effect (index: %u, gen: %u).", effect.GetIndex(), eMirror.gen);

		return Result::Ok;
	}

	bool MixController::WouldCreateBusCycle(uint32_t busIndex, uint32_t candidateParentBusIndex) const {
		uint32_t currentAncestor = candidateParentBusIndex;
		while (currentAncestor != NO_PARENT) {
			if (currentAncestor == busIndex) return true;
			currentAncestor = m_buses.GetMirror(currentAncestor).parentBusIndex;
		}
		return false;
	}

	void MixController::HandleVoiceStoppedEvent(const AsyncMixerEvent& ev) {
		uint32_t vIndex = ev.data.voice.index;
		uint32_t vGen   = ev.data.voice.gen;
		if (vIndex >= m_voices.Capacity()) return;

		VoiceMirror& vMirror = m_voices.GetMirror(vIndex);
		if (vMirror.gen != vGen) return;

		PlaybackExitCallback exitCallback = std::move(vMirror.onStopCallback);

		ResetAndFreeVoice(vIndex);

		// Invoke registered callback
		exitCallback(PlaybackHandle::Create(vIndex, vGen), ev.data.voice.exitCondition);
	}

	void MixController::HandleSoundLoadedEvent(const AsyncLoadEvent& ev) {
		SoundHandle sound = SoundHandle::FromRawId(ev.assetRawId);

		// Notify asset controller
		m_assetController->FinalizeAsyncSoundLoad(sound, ev.formatInfo);

		// Wake up deferred playbacks waiting on the sound
		for (auto it = m_pendingPlaybacks.begin(); it != m_pendingPlaybacks.end();) {
			if (it->assetRawId != ev.assetRawId) {
				++it;
				continue;
			}

			PlaybackHandle pb = it->playback;
			it                = m_pendingPlaybacks.erase(it);

			uint32_t vIndex = pb.GetIndex();
			if (m_voices.GetMirror(vIndex).gen != pb.GetGeneration()) continue;

			if (PrepareDeferredVoice(pb, sound) != Result::Ok) ResetAndFreeVoice(vIndex);
		}

		// Invoke registered load callback
		m_assetController->InvokeLoadCallback(ev.requestId, ev.result);
	}

	void MixController::HandleSoundLoadFailedEvent(const AsyncLoadEvent& ev) {
		SoundHandle sound = SoundHandle::FromRawId(ev.assetRawId);

		// Notify asset controller
		m_assetController->FailSoundLoad(sound);

		// Abort deferred playbacks waiting on the sound
		for (auto it = m_pendingPlaybacks.begin(); it != m_pendingPlaybacks.end();) {
			if (it->assetRawId != ev.assetRawId) {
				++it;
				continue;
			}

			PlaybackHandle pb = it->playback;
			it                = m_pendingPlaybacks.erase(it);

			uint32_t vIndex = pb.GetIndex();
			if (m_voices.GetMirror(vIndex).gen == pb.GetGeneration()) ResetAndFreeVoice(vIndex);
		}

		// Invoke registered load callback
		m_assetController->InvokeLoadCallback(ev.requestId, ev.result);
	}

	Result MixController::PrepareDeferredVoice(PlaybackHandle playback, SoundHandle sound) {
		uint32_t vIndex      = playback.GetIndex();
		VoiceMirror& vMirror = m_voices.GetMirror(vIndex);

		SoundDescriptor soundDesc{};
		Result res = m_assetController->GetSoundDescriptor(sound, soundDesc);
		if (res != Result::Ok || soundDesc.loadState != LoadState::Loaded) {
			DALIA_LOG_ERR(LOG_CTX_CORE, "Failed to prepare deferred playback instance.");
			return Result::StateCorrupted;
		}

		if (soundDesc.soundType == SoundType::Resident) {
			m_asyncMessageBus->PublishMixerCommand(AsyncMixerCommand::PrepareVoiceResident(vIndex, vMirror.gen,
			    soundDesc.pcmData, soundDesc.totalFrames, soundDesc.channels, soundDesc.sampleRate));
		}
		else if (sound.GetType() == SoundType::Stream) {
			uint32_t sIndex  = NO_INDEX;
			uint32_t sGen    = NO_GENERATION;
			Result streamRes = m_ioController->AllocateAndPrepareStream(soundDesc.filepath, sIndex, sGen);
			if (streamRes != Result::Ok) return streamRes;

			m_asyncMessageBus->PublishMixerCommand(AsyncMixerCommand::PrepareVoiceStreaming(
			    vIndex, vMirror.gen, sIndex, sGen, soundDesc.channels, soundDesc.sampleRate));
		}

		vMirror.totalFrames = soundDesc.totalFrames;
		vMirror.channels    = soundDesc.channels;
		vMirror.sampleRate  = soundDesc.sampleRate;
		vMirror.pendingLoad = false;

		if (vMirror.initialSeekTarget > 0.0) {
			auto targetFrame = static_cast<uint32_t>(vMirror.initialSeekTarget * vMirror.sampleRate);
			if (targetFrame < vMirror.totalFrames) {
				m_asyncMessageBus->PublishMixerCommand(AsyncMixerCommand::SeekVoice(vIndex, vMirror.gen, targetFrame));
			}
		}

		if (vMirror.state == VoiceState::Playing) {
			m_asyncMessageBus->PublishMixerCommand(AsyncMixerCommand::PlayVoice(vIndex, vMirror.gen));
		}

		return Result::Ok;
	}

	void MixController::ResetAndFreeVoice(uint32_t vIndex) {
		VoiceMirror& vMirror = m_voices.GetMirror(vIndex);
		uint64_t assetRawId  = vMirror.assetRawId;

		vMirror.Reset();
		m_voices.Free(vIndex);

		if (m_assetController && assetRawId != INVALID_RAW_ID) {
			m_assetController->ReleaseSound(SoundHandle::FromRawId(assetRawId));
		}
	}
}
