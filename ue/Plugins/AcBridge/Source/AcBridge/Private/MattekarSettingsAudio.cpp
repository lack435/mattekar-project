#include "MattekarSettingsSubsystem.h"
#include "MattekarSettingsSubsystemInternal.h"
#include "AcAudioAccessibilityEffect.h"
#include "AudioDeviceManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "MattekarPlayerSettings.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundSubmix.h"
#include "Util/AcAudioDeviceBinding.h"

bool UMattekarSettingsSubsystem::EnsureAudioRouting()
{
	bool bAppliedMixValues = false;
	if (EffectsSoundClass == nullptr)
	{
		// ADR 0025 P3: prefer the AUTHORED Mattekar Effects sound class. A loaded USoundClass asset
		// runs USoundClass::PostLoad (which registers it with every audio device), and it is the
		// durable PARENT of the ADR 0025 bus graph -- every bus, Music and OriginalView included, is
		// authored with ParentClass = this, so its volume (MattekarEffectsVolume, shown to the player
		// as Master Volume, #2811) governs them all. The SetSoundMixClassOverride below targets it.
		EffectsSoundClass = LoadObject<USoundClass>(nullptr,
			TEXT("/Game/Mattekar/Audio/SC_AcMattekarEffects.SC_AcMattekarEffects"));
		if (EffectsSoundClass == nullptr)
		{
			// Fallback (fresh checkout / audio-bus generator not run): the pre-P3 transient class,
			// preserving ADR 0021 behavior.
			EffectsSoundClass = NewObject<USoundClass>(this, TEXT("MattekarEffectsSoundClass"));
		}
		// Register with the audio device regardless of load path (rv-19824-17): a transient NewObject
		// never runs USoundClass::PostLoad (device registration), and an authored asset LoadObject'd
		// in the SAME session as the generator also skips PostLoad -- an unregistered class cannot
		// resolve a SoundMix override. RegisterSoundClass is idempotent.
		if (EffectsSoundClass != nullptr && GEngine != nullptr)
		{
			if (FAudioDeviceManager* AudioManager = GEngine->GetAudioDeviceManager())
			{
				AudioManager->RegisterSoundClass(EffectsSoundClass);
			}
		}
	}
	if (EffectsSoundMix == nullptr)
	{
		EffectsSoundMix = NewObject<USoundMix>(this, TEXT("MattekarEffectsSoundMix"));
	}
	if (!bAudioRoutingAssetsResolved)
	{
		// These cooked assets cannot appear later in a running process. Resolve every path once so
		// a missing asset logs/behaves as missing without retrying LoadObject from the core ticker.
		static const TCHAR* const BusNames[] = {
			TEXT("World"), TEXT("Ambience"), TEXT("Weather"), TEXT("Interface"), TEXT("Music")};
		for (const TCHAR* BusName : BusNames)
		{
			const FName Bus(BusName);
			const FString Path = FString::Printf(
				TEXT("/Game/Mattekar/Audio/SC_Ac%s.SC_Ac%s"), BusName, BusName);
			if (USoundClass* SoundClass = LoadObject<USoundClass>(nullptr, *Path))
			{
				AudioBusSoundClasses.Add(Bus, SoundClass);
				if (GEngine != nullptr)
				{
					if (FAudioDeviceManager* AudioManager = GEngine->GetAudioDeviceManager())
					{
						AudioManager->RegisterSoundClass(SoundClass);
					}
				}
			}
		}
		static const TCHAR* const RootSubmixNames[] = {
			TEXT("MattekarEffects"), TEXT("Music"), TEXT("OriginalView")};
		for (const TCHAR* RootName : RootSubmixNames)
		{
			const FString Path = FString::Printf(
				TEXT("/Game/Mattekar/Audio/SMX_Ac%s.SMX_Ac%s"), RootName, RootName);
			if (USoundSubmix* Submix = LoadObject<USoundSubmix>(nullptr, *Path))
			{
				AccessibilitySubmixes.Add(Submix);
				if (GEngine != nullptr)
				{
					if (FAudioDeviceManager* AudioManager = GEngine->GetAudioDeviceManager())
					{
						AudioManager->RegisterSoundSubmix(Submix);
					}
				}
			}
		}
		bAudioRoutingAssetsResolved = true;
	}
	if (AudioAccessibilityPreset == nullptr)
	{
		AudioAccessibilityPreset = NewObject<UAcAudioAccessibilityPreset>(
			this, TEXT("MattekarAudioAccessibilityPreset"));
	}
	// The mix and the accessibility chain live on an audio device, not a world, and a world can
	// change device after this first binds (in PIE the play world gets its own device only after
	// the game instance initializes, #1956): rebind whenever either moves.
	UWorld* CurrentWorld = GetWorld();
	const Audio::FDeviceId CurrentDevice = AcUtil::AcGetWorldAudioDeviceId(CurrentWorld);
	bool bRebound = false;
	if (AudioWorld.Get() != CurrentWorld || AudioDeviceId != CurrentDevice)
	{
		ReleaseAudioBindings();
		AudioWorld = CurrentWorld;
		AudioDeviceId = CurrentDevice;
		bRebound = true;
	}
	if (!bAudioMixPushed && AudioDeviceId != AcUtil::AcNoAudioDevice)
	{
		UGameplayStatics::PushSoundMixModifier(CurrentWorld, EffectsSoundMix);
		bAudioMixPushed = true;
		bRebound = true;
	}
	if (!bAudioAccessibilityBound && AudioDeviceId != AcUtil::AcNoAudioDevice &&
		AudioAccessibilityPreset != nullptr)
	{
		TArray<USoundEffectSubmixPreset*> Chain = {AudioAccessibilityPreset};
		for (USoundSubmix* Submix : AccessibilitySubmixes)
		{
			if (Submix != nullptr)
			{
				UAudioMixerBlueprintLibrary::SetSubmixEffectChainOverride(
					CurrentWorld, Submix, Chain, 0.05f);
				bAudioAccessibilityBound = true;
			}
		}
	}
	if (bRebound && bAudioMixPushed)
	{
		ApplyAudioMixValues();
		bAppliedMixValues = true;
	}
	return bAppliedMixValues;
}

void UMattekarSettingsSubsystem::ReleaseAudioBindings()
{
	// Undo each binding on the device it was made on: the world may already report another one.
	if (bAudioMixPushed && EffectsSoundMix != nullptr)
	{
		AcUtil::AcPopSoundMixModifier(AudioDeviceId, EffectsSoundMix);
	}
	if (bAudioAccessibilityBound)
	{
		for (USoundSubmix* Submix : AccessibilitySubmixes)
		{
			if (Submix != nullptr)
			{
				AcUtil::AcClearSubmixEffectChainOverride(AudioDeviceId, Submix);
			}
		}
	}
	bAudioMixPushed = false;
	bAudioAccessibilityBound = false;
	AudioWorld.Reset();
	AudioDeviceId = AcUtil::AcNoAudioDevice;
}

void UMattekarSettingsSubsystem::ApplyAudioMixValues()
{
	UWorld* World = GetWorld();
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	if (World == nullptr || EffectsSoundMix == nullptr || EffectsSoundClass == nullptr)
	{
		return;
	}
	UGameplayStatics::SetSoundMixClassOverride(World, EffectsSoundMix,
		EffectsSoundClass, Settings->GetMattekarEffectsVolume(), 1.0f, 0.05f, true);
	struct FBusVolume
	{
		const TCHAR* Name;
		float Volume;
	};
	const FBusVolume Volumes[] = {
		{TEXT("World"), Settings->GetWorldVolume()},
		{TEXT("Ambience"), Settings->GetAmbienceVolume()},
		{TEXT("Weather"), Settings->GetWeatherVolume()},
		{TEXT("Interface"), Settings->GetInterfaceVolume()},
		{TEXT("Music"), Settings->GetMusicVolume()}};
	for (const FBusVolume& Bus : Volumes)
	{
		if (const TObjectPtr<USoundClass>* SoundClass = AudioBusSoundClasses.Find(Bus.Name))
		{
			UGameplayStatics::SetSoundMixClassOverride(World, EffectsSoundMix,
				*SoundClass, Bus.Volume, 1.0f, 0.05f, true);
		}
	}
	if (AudioAccessibilityPreset != nullptr)
	{
		const bool bMonoDownmix = Settings->GetMonoDownmix();
		const bool bReducedDynamics = Settings->GetReducedDynamics();
		if (!bAudioAccessibilitySettingsApplied || bAppliedMonoDownmix != bMonoDownmix ||
			bAppliedReducedDynamics != bReducedDynamics)
		{
			FAcAudioAccessibilitySettings Accessibility;
			Accessibility.bMonoDownmix = bMonoDownmix;
			Accessibility.bReducedDynamics = bReducedDynamics;
			AudioAccessibilityPreset->SetSettings(Accessibility);
			bAppliedMonoDownmix = bMonoDownmix;
			bAppliedReducedDynamics = bReducedDynamics;
			bAudioAccessibilitySettingsApplied = true;
		}
	}
}

USoundClass* UMattekarSettingsSubsystem::GetMattekarEffectsSoundClass()
{
	EnsureAudioRouting();
	return EffectsSoundClass;
}
