#pragma once

#include "AudioDeviceHandle.h" // Audio::FDeviceId

class UWorld;
class USoundMix;
class USoundSubmix;

// Stateless helpers for audio state that is bound once through a world (a pushed sound mix, a
// submix effect chain override, a submix output volume): free functions only.
//
// A world-context audio call lands on the world's own audio device, or on the main device while the
// world has none (UWorld::GetAudioDevice). A world can be given its device after it exists: in PIE the
// play world gets its own device in UGameViewportClient::Init, after the game instance, its
// subsystems and the world's subsystems have initialized. A binding made that early lands on the main
// device, and every later call reaches the PIE device, where the binding does not exist (#1956). So a
// binding keys on the device id, rebinds when it changes, and is undone on the device it was made on.
namespace AcUtil
{
	// No audio device: no world, or a world that plays no audio (bAllowAudioPlayback false), whose
	// world-context audio calls are dropped.
	inline constexpr Audio::FDeviceId AcNoAudioDevice = static_cast<Audio::FDeviceId>(INDEX_NONE);

	// The device a world-context audio call for World reaches right now.
	Audio::FDeviceId AcGetWorldAudioDeviceId(const UWorld* World);

	// Undo a binding on the device it was made on, which may no longer be the world's. Each is a no-op
	// when that device no longer exists.
	void AcPopSoundMixModifier(Audio::FDeviceId DeviceId, USoundMix* SoundMix);
	void AcClearSubmixEffectChainOverride(Audio::FDeviceId DeviceId, USoundSubmix* Submix);
}
