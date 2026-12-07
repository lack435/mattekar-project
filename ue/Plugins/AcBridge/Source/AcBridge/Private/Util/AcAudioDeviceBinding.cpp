#include "Util/AcAudioDeviceBinding.h"

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

static FAudioDevice* AcFindAudioDevice(Audio::FDeviceId DeviceId)
{
	if (DeviceId == AcUtil::AcNoAudioDevice || GEngine == nullptr)
	{
		return nullptr;
	}
	FAudioDeviceManager* AudioManager = GEngine->GetAudioDeviceManager();
	return AudioManager != nullptr ? AudioManager->GetAudioDeviceRaw(DeviceId) : nullptr;
}

Audio::FDeviceId AcUtil::AcGetWorldAudioDeviceId(const UWorld* World)
{
	if (World == nullptr || !World->bAllowAudioPlayback)
	{
		return AcNoAudioDevice;
	}
	const FAudioDevice* Device = World->GetAudioDeviceRaw();
	return Device != nullptr ? Device->DeviceID : AcNoAudioDevice;
}

void AcUtil::AcPopSoundMixModifier(Audio::FDeviceId DeviceId, USoundMix* SoundMix)
{
	if (FAudioDevice* Device = AcFindAudioDevice(DeviceId))
	{
		Device->PopSoundMixModifier(SoundMix);
	}
}

void AcUtil::AcClearSubmixEffectChainOverride(Audio::FDeviceId DeviceId, USoundSubmix* Submix)
{
	// Every device is an audio mixer device; UAudioMixerBlueprintLibrary makes the same cast.
	if (FAudioDevice* Device = AcFindAudioDevice(DeviceId))
	{
		static_cast<Audio::FMixerDevice*>(Device)->ClearSubmixEffectChainOverride(Submix, 0.0f);
	}
}
