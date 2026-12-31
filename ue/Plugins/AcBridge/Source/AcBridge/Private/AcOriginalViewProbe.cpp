// Development-only ADR 0022 P0 probes. No player-facing Original View state
// or persistent setting is implemented in this phase.

#include "AcOriginalViewProbe.h"
#include "AcBridgeLog.h"

#include "ActiveSound.h"
#include "AudioDevice.h"
#include "AudioDeviceHandle.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioThread.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "ISubmixBufferListener.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"
#include "Sound/AudioBus.h"
#include "Sound/AudioOutputTarget.h"
#include "Sound/AudioSettings.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundSourceBus.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundSubmixSend.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

#if !UE_BUILD_SHIPPING
namespace
{
	constexpr float AudioSilenceThreshold = 1.0e-6f;
	constexpr uint64 MinCertificationBuffers = 128;
	// SoundMix changes cross the game/audio-thread command boundary. Permit a
	// bounded prefix while the command lands, then require uninterrupted silence.
	constexpr uint64 MaxMuteTransitionBuffers = 32;

	enum class EAudioProbeState : uint8
	{
		Stopped,
		Observing,
		Muted,
		Restored,
	};

	const TCHAR* AudioProbeStateName(const EAudioProbeState State)
	{
		switch (State)
		{
		case EAudioProbeState::Stopped:
			return TEXT("stopped");
		case EAudioProbeState::Observing:
			return TEXT("observing");
		case EAudioProbeState::Muted:
			return TEXT("muted");
		case EAudioProbeState::Restored:
			return TEXT("restored");
		default:
			return TEXT("unknown");
		}
	}

	struct FAudioBufferStats
	{
		uint64 Buffers = 0;
		uint64 Samples = 0;
		uint64 NonSilentBuffers = 0;
		uint64 LateNonSilentBuffers = 0;
		uint64 TrailingSilentBuffers = 0;
		uint64 TrailingNonSilentBuffers = 0;
		uint64 NonFiniteSamples = 0;
		uint64 DroppedCallbacks = 0;
		float LastPeak = 0.0f;
		float MaxPeak = 0.0f;
		double LastRms = 0.0;
	};

	// The callback receives the final main-submix buffer after the SoundMix class
	// gain, so a silent result certifies the measured master route itself.
	class FOriginalViewSubmixListener final : public ISubmixBufferListener
	{
	public:
		virtual void OnNewSubmixBuffer(const USoundSubmix*, float* AudioData,
			int32 NumSamples, int32, const int32, double) override
		{
			float Peak = 0.0f;
			double SumSquares = 0.0;
			uint64 NonFinite = 0;
			for (int32 Index = 0; Index < NumSamples; ++Index)
			{
				const float Sample = AudioData[Index];
				if (!FMath::IsFinite(Sample))
				{
					NonFinite++;
					continue;
				}
				Peak = FMath::Max(Peak, FMath::Abs(Sample));
				SumSquares += static_cast<double>(Sample) * static_cast<double>(Sample);
			}

			// Never make the realtime mixer wait for the game-thread status/reset
			// path. A dropped callback invalidates certification instead.
			if (!Mutex.TryLock())
			{
				DroppedCallbacks.fetch_add(1, std::memory_order_relaxed);
				return;
			}
			Stats.Buffers++;
			Stats.Samples += static_cast<uint64>(FMath::Max(NumSamples, 0));
			Stats.NonFiniteSamples += NonFinite;
			Stats.LastPeak = Peak;
			Stats.MaxPeak = FMath::Max(Stats.MaxPeak, Peak);
			Stats.LastRms = NumSamples > 0
				? FMath::Sqrt(SumSquares / static_cast<double>(NumSamples)) : 0.0;
			if (Peak <= AudioSilenceThreshold && NonFinite == 0)
			{
				Stats.TrailingSilentBuffers++;
				Stats.TrailingNonSilentBuffers = 0;
			}
			else
			{
				if (Stats.TrailingSilentBuffers > 0)
				{
					Stats.LateNonSilentBuffers++;
				}
				Stats.NonSilentBuffers++;
				Stats.TrailingNonSilentBuffers++;
				Stats.TrailingSilentBuffers = 0;
			}
			Mutex.Unlock();
		}

		virtual bool IsRenderingAudio() const override
		{
			return true;
		}

		virtual const FString& GetListenerName() const override
		{
			return Name;
		}

		void Reset()
		{
			FScopeLock Lock(&Mutex);
			Stats = {};
			DroppedCallbacks.store(0, std::memory_order_relaxed);
		}

		FAudioBufferStats Snapshot() const
		{
			FScopeLock Lock(&Mutex);
			FAudioBufferStats Copy = Stats;
			Copy.DroppedCallbacks = DroppedCallbacks.load(std::memory_order_relaxed);
			return Copy;
		}

	private:
		const FString Name = TEXT("AcOriginalViewAudioProbe");
		mutable FCriticalSection Mutex;
		FAudioBufferStats Stats;
		std::atomic<uint64> DroppedCallbacks{0};
	};

	struct FAudioRouteAudit
	{
		int32 LoadedClasses = 0;
		int32 CoherentLoadedClasses = 0;
		int32 WorldComponents = 0;
		int32 PlayingComponents = 0;
		int32 CoveredActiveSounds = 0;
		int32 LoadedSubmixes = 0;
		int32 LoadedSoundfieldSubmixes = 0;
		int32 LoadedEndpointSubmixes = 0;
		int32 LoadedSoundfieldEndpointSubmixes = 0;
		int32 LoadedAudioBuses = 0;
		int32 LoadedSourceBuses = 0;
		int32 ActiveSounds = 0;
		int32 ExplicitSubmixSends = 0;
		int32 AttenuationSubmixSends = 0;
		int32 AudioVolumeSubmixSends = 0;
		TArray<FString> UncoveredActiveSounds;
		TArray<FString> EndpointRoutes;
		TArray<FString> UnownedRoutes;

		bool IsSafe() const
		{
			return LoadedClasses == CoherentLoadedClasses &&
				UncoveredActiveSounds.IsEmpty() && EndpointRoutes.IsEmpty() &&
				UnownedRoutes.IsEmpty() && LoadedAudioBuses == 0 && LoadedSourceBuses == 0;
		}
	};

	struct FEffectiveSubmixRoute
	{
		USoundSubmixBase* Submix = nullptr;
		bool bRegistered = false;
	};

	struct FActiveSoundRoute
	{
		FString Label;
		uint64 ComponentId = 0;
		USoundClass* SoundClass = nullptr;
		FEffectiveSubmixRoute BaseSubmix;
		TArray<FEffectiveSubmixRoute> ExplicitSubmixSends;
		TArray<FEffectiveSubmixRoute> AttenuationSubmixSends;
		TArray<FEffectiveSubmixRoute> AudioVolumeSubmixSends;
		int32 BusSends = 0;
		bool bEnableBaseSubmix = false;
		bool bEnableSubmixSends = false;
		bool bEnableBusSends = false;
		bool bUsesAudioLink = false;
	};

	struct FDeviceRouteCapture
	{
		TArray<FActiveSoundRoute> ActiveRoutes;
	};

	struct FNamedSubmixRouteCapture
	{
		FString OwnerPath;
		USoundSubmixBase* Submix = nullptr;
		bool bRegistered = false;
	};

	TSharedPtr<FOriginalViewSubmixListener, ESPMode::ThreadSafe> GAudioProbeListener;
	FAudioDeviceHandle GAudioProbeDevice;
	TWeakObjectPtr<UWorld> GAudioProbeWorld;
	TStrongObjectPtr<USoundSubmix> GAudioProbeMainSubmix;
	TArray<TStrongObjectPtr<USoundClass>> GAudioProbeMutedClasses;
	USoundMix* GAudioProbeMix = nullptr;
	EAudioProbeState GAudioProbeState = EAudioProbeState::Stopped;
	FDelegateHandle GAudioProbeWorldCleanupHandle;
	FDelegateHandle GAudioProbePreExitHandle;
	TWeakObjectPtr<UObject> GAudioProbeEditorSettings;
	bool GAudioProbeChangedBackgroundAudio = false;
	bool GAudioProbePreviousBackgroundAudio = false;
	bool GAudioProbeChangedAppVolume = false;
	float GAudioProbePreviousAppVolume = 1.0f;

	void RestoreProbeBackgroundAudio()
	{
#if WITH_EDITOR
		if (GAudioProbeChangedBackgroundAudio)
		{
			if (UObject* Settings = GAudioProbeEditorSettings.Get())
			{
				if (FBoolProperty* Property = FindFProperty<FBoolProperty>(
					Settings->GetClass(), TEXT("bAllowBackgroundAudio")))
				{
					Property->SetPropertyValue_InContainer(
						Settings, GAudioProbePreviousBackgroundAudio);
				}
			}
		}
#endif
		if (GAudioProbeChangedAppVolume)
		{
			FApp::SetVolumeMultiplier(GAudioProbePreviousAppVolume);
		}
		GAudioProbeEditorSettings.Reset();
		GAudioProbeChangedBackgroundAudio = false;
		GAudioProbePreviousBackgroundAudio = false;
		GAudioProbeChangedAppVolume = false;
		GAudioProbePreviousAppVolume = 1.0f;
	}

	bool EnableProbeBackgroundAudio()
	{
#if WITH_EDITOR
		UClass* SettingsClass = FindObject<UClass>(
			nullptr, TEXT("/Script/UnrealEd.LevelEditorMiscSettings"));
		UObject* Settings = SettingsClass ? SettingsClass->GetDefaultObject() : nullptr;
		FBoolProperty* Property = Settings
			? FindFProperty<FBoolProperty>(SettingsClass, TEXT("bAllowBackgroundAudio")) : nullptr;
		if (!Property)
		{
			return false;
		}

		GAudioProbeEditorSettings = Settings;
		GAudioProbePreviousBackgroundAudio = Property->GetPropertyValue_InContainer(Settings);
		GAudioProbeChangedBackgroundAudio = !GAudioProbePreviousBackgroundAudio;
		if (GAudioProbeChangedBackgroundAudio)
		{
			Property->SetPropertyValue_InContainer(Settings, true);
		}
		// The editor applies this same PIE value on its next tick. Set it now so
		// an MCP-driven, unfocused certification does not record a false silence.
		GAudioProbePreviousAppVolume = FApp::GetVolumeMultiplier();
		GAudioProbeChangedAppVolume = !FMath::IsNearlyEqual(GAudioProbePreviousAppVolume, 1.0f);
		if (GAudioProbeChangedAppVolume)
		{
			FApp::SetVolumeMultiplier(1.0f);
		}
		return GAudioProbeChangedBackgroundAudio;
#else
		return false;
#endif
	}

	bool IsSoundClassTreeCoherent(const USoundClass* SoundClass)
	{
		TSet<const USoundClass*> Visited;
		for (const USoundClass* Current = SoundClass; Current != nullptr;
			Current = Current->ParentClass)
		{
			if (Visited.Contains(Current))
			{
				return false;
			}
			Visited.Add(Current);
			if (Current->ParentClass &&
				!Current->ParentClass->ChildClasses.Contains(Current))
			{
				return false;
			}
		}
		return true;
	}

	bool HasProbeMuteOverride(const USoundClass* SoundClass)
	{
		for (const TStrongObjectPtr<USoundClass>& MutedClass : GAudioProbeMutedClasses)
		{
			if (MutedClass.Get() == SoundClass)
			{
				return true;
			}
		}
		return false;
	}

	template <typename TObjectType>
	bool IsAuditableObject(const TObjectType* Object)
	{
		return Object != nullptr && !Object->HasAnyFlags(RF_ClassDefaultObject);
	}

	bool SubmixReachesMain(const USoundSubmixBase* Route, const USoundSubmix* Main,
		const USoundSubmixBase* BaseDefault, const Audio::FDeviceId DeviceId)
	{
		TSet<const USoundSubmixBase*> Visited;
		const USoundSubmixBase* Current = Route ? Route : BaseDefault;
		if (Current == nullptr)
		{
			Current = Main;
		}
		while (Current != nullptr && !Visited.Contains(Current))
		{
			if (Current == Main)
			{
				return true;
			}
			Visited.Add(Current);
			const USoundSubmixWithParentBase* WithParent =
				Cast<USoundSubmixWithParentBase>(Current);
			if (!WithParent)
			{
				return false;
			}
			Current = WithParent->GetParent(DeviceId).Get();
			if (Current == nullptr)
			{
				// Match FMixerDevice::RebuildSubmixLinks: dynamic submixes do
				// not auto-connect, while ordinary parentless submixes route to
				// BaseDefault (or Master) and BaseDefault itself routes to Master.
				if (WithParent->IsDynamic(true))
				{
					return false;
				}
				Current = WithParent == BaseDefault
					? Main : (BaseDefault ? BaseDefault : Main);
			}
		}
		return false;
	}

	FAudioRouteAudit AuditAudioRoutes(UWorld* World)
	{
		FAudioRouteAudit Audit;
		FAudioDeviceHandle DeviceHandle = World ? World->GetAudioDevice() : FAudioDeviceHandle{};
		if (!DeviceHandle.IsValid())
		{
			Audit.UnownedRoutes.Add(TEXT("no_audio_device"));
			return Audit;
		}
		FAudioDevice* AudioDevice = DeviceHandle.GetAudioDevice();
		if (!AudioDevice->bAudioMixerModuleLoaded)
		{
			Audit.UnownedRoutes.Add(TEXT("audio_mixer_not_loaded"));
			return Audit;
		}
		Audio::FMixerDevice* MixerDevice =
			FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(World);
		if (!MixerDevice)
		{
			Audit.UnownedRoutes.Add(TEXT("mixer_device_unavailable"));
			return Audit;
		}
		USoundSubmix* Main = &AudioDevice->GetMainSubmixObject();
		const Audio::FDeviceId DeviceId = DeviceHandle.GetDeviceID();
		USoundSubmixBase* BaseDefault = Main;
		const UAudioSettings* AudioSettings = GetDefault<UAudioSettings>();
		if (AudioSettings->BaseDefaultSubmix.IsValid())
		{
			BaseDefault = Cast<USoundSubmixBase>(
				AudioSettings->BaseDefaultSubmix.ResolveObject());
			if (!BaseDefault)
			{
				Audit.UnownedRoutes.Add(TEXT("base_default_unresolved"));
			}
		}
		const FAudioDevice::FAudioSpatializationInterfaceInfo Spatialization =
			AudioDevice->GetCurrentSpatializationPluginInterfaceInfo();
		if (Spatialization.IsValid() && Spatialization.bSpatializationIsExternalSend &&
			!Spatialization.bReturnsToSubmixGraph)
		{
			Audit.EndpointRoutes.Add(FString::Printf(TEXT("external_spatialization:%s"),
				*Spatialization.PluginName.ToString()));
		}
		TSet<USoundClass*> AuditedSoundClasses;
		TArray<TSharedRef<FNamedSubmixRouteCapture, ESPMode::ThreadSafe>> ClassRouteCaptures;
		for (TObjectIterator<USoundClass> It; It; ++It)
		{
			if (!IsAuditableObject(*It))
			{
				continue;
			}
			Audit.LoadedClasses++;
			AuditedSoundClasses.Add(*It);
			if (IsSoundClassTreeCoherent(*It))
			{
				Audit.CoherentLoadedClasses++;
			}
			else
			{
				Audit.UnownedRoutes.Add(FString::Printf(TEXT("sound_class:%s"),
					*It->GetPathName()));
			}
			if (GAudioProbeState == EAudioProbeState::Muted &&
				!HasProbeMuteOverride(*It))
			{
				Audit.UnownedRoutes.Add(FString::Printf(
					TEXT("muted_class_override_missing:%s"), *It->GetPathName()));
			}
			const FSoundClassProperties& Properties = It->Properties;
			if (Properties.OutputTarget != EAudioOutputTarget::Speaker)
			{
				Audit.UnownedRoutes.Add(FString::Printf(TEXT("output_target:%s:%d"),
					*It->GetPathName(), static_cast<int32>(Properties.OutputTarget.GetValue())));
			}
			if (Properties.DefaultSubmix)
			{
				TSharedRef<FNamedSubmixRouteCapture, ESPMode::ThreadSafe> Capture =
					MakeShared<FNamedSubmixRouteCapture, ESPMode::ThreadSafe>();
				Capture->OwnerPath = It->GetPathName();
				Capture->Submix = Properties.DefaultSubmix;
				ClassRouteCaptures.Add(Capture);
				FAudioThread::RunCommandOnAudioThread([Capture, MixerDevice]()
				{
					Capture->bRegistered =
						MixerDevice->GetSubmixInstance(Capture->Submix).IsValid();
				});
			}
		}

		TSet<uint64> ExpectedActiveComponentIds;
		for (TObjectIterator<UAudioComponent> It; It; ++It)
		{
			UAudioComponent* Component = *It;
			if (!IsAuditableObject(Component) || Component->GetWorld() != World || Component->GetSound() == nullptr)
			{
				continue;
			}
			Audit.WorldComponents++;
			if (Component->IsPlaying())
			{
				Audit.PlayingComponents++;
				ExpectedActiveComponentIds.Add(Component->GetAudioComponentID());
			}
			else
			{
				// PendingSubmixSends/PendingBusSends are private and are consumed
				// only when playback starts. Reject an inactive component instead
				// of claiming that its future dynamic route was inspected.
				Audit.UnownedRoutes.Add(FString::Printf(TEXT("inactive_component_unverifiable:%s"),
					*Component->GetPathName()));
				continue;
			}
		}

		TSharedRef<FDeviceRouteCapture, ESPMode::ThreadSafe> DeviceRoutes =
			MakeShared<FDeviceRouteCapture, ESPMode::ThreadSafe>();
		FAudioThread::RunCommandOnAudioThread(
			[DeviceRoutes, AudioDevice, MixerDevice]()
			{
				for (FActiveSound* ActiveSoundPtr : AudioDevice->GetActiveSounds())
				{
					if (!ActiveSoundPtr)
					{
						continue;
					}
					FActiveSound& ActiveSound = *ActiveSoundPtr;
					FActiveSoundRoute& Route = DeviceRoutes->ActiveRoutes.AddDefaulted_GetRef();
					Route.ComponentId = ActiveSound.GetAudioComponentID();
					USoundBase* Sound = ActiveSound.GetSound();
					Route.Label = FString::Printf(TEXT("%s:play_order=%u:sound=%s"),
						*ActiveSound.GetAudioComponentName(), ActiveSound.GetPlayOrder(),
						Sound ? *Sound->GetPathName() : TEXT("null"));
					Route.SoundClass = ActiveSound.GetSoundClass();
					auto CaptureSubmix = [MixerDevice](USoundSubmixBase* Submix)
					{
						return FEffectiveSubmixRoute{
							Submix, Submix == nullptr ||
								MixerDevice->GetSubmixInstance(Submix).IsValid()};
					};
					Route.BaseSubmix = CaptureSubmix(ActiveSound.GetSoundSubmix());
					Route.bEnableBaseSubmix = ActiveSound.bHasActiveMainSubmixOutputOverride
						? ActiveSound.bEnableMainSubmixOutputOverride
						: (Sound && Sound->bEnableBaseSubmix);
					Route.bEnableSubmixSends = ActiveSound.bHasActiveSubmixSendRoutingOverride
						? ActiveSound.bEnableSubmixSendRoutingOverride
						: (Sound && Sound->bEnableSubmixSends);
					Route.bEnableBusSends = ActiveSound.bHasActiveBusSendRoutingOverride
						? ActiveSound.bEnableBusSendRoutingOverride
						: (Sound && Sound->bEnableBusSends);
					TArray<FSoundSubmixSendInfo> Sends;
					ActiveSound.GetSoundSubmixSends(Sends);
					for (const FSoundSubmixSendInfo& Send : Sends)
					{
						Route.ExplicitSubmixSends.Add(CaptureSubmix(Send.SoundSubmix));
					}
					if (ActiveSound.bHasAttenuationSettings &&
						ActiveSound.AttenuationSettings.bEnableSubmixSends)
					{
						for (const FAttenuationSubmixSendSettings& Send :
							ActiveSound.AttenuationSettings.SubmixSendSettings)
						{
							Route.AttenuationSubmixSends.Add(
								CaptureSubmix(Send.SoundSubmix));
						}
					}
					for (const FAudioVolumeSubmixSendSettings& VolumeSends :
						ActiveSound.AudioVolumeSubmixSendSettings)
					{
						for (const FSoundSubmixSendInfo& Send : VolumeSends.SubmixSends)
						{
							Route.AudioVolumeSubmixSends.Add(
								CaptureSubmix(Send.SoundSubmix));
						}
					}
					Route.bUsesAudioLink = ActiveSound.bHasAttenuationSettings &&
						(ActiveSound.AttenuationSettings.bEnableSendToAudioLink ||
							ActiveSound.AttenuationSettings.AudioLinkSettingsOverride != nullptr);
					for (int32 Type = 0; Type < static_cast<int32>(EBusSendType::Count); ++Type)
					{
						TArray<FSoundSourceBusSendInfo> BusSends;
						ActiveSound.GetBusSends(static_cast<EBusSendType>(Type), BusSends);
						Route.BusSends += BusSends.Num();
					}
				}
			});
		{
			FAudioCommandFence RouteFence;
			RouteFence.BeginFence();
			RouteFence.Wait(true);
		}
		for (const TSharedRef<FNamedSubmixRouteCapture, ESPMode::ThreadSafe>& Capture :
			ClassRouteCaptures)
		{
			if (!Capture->bRegistered ||
				!SubmixReachesMain(Capture->Submix, Main, BaseDefault, DeviceId))
			{
				Audit.UnownedRoutes.Add(FString::Printf(TEXT("class_submix:%s:%s:registered=%s"),
					*Capture->OwnerPath, *Capture->Submix->GetPathName(),
					Capture->bRegistered ? TEXT("true") : TEXT("false")));
			}
		}
		TSet<uint64> SeenComponentIds;
		for (const FActiveSoundRoute& Route : DeviceRoutes->ActiveRoutes)
		{
			Audit.ActiveSounds++;
			Audit.ExplicitSubmixSends += Route.ExplicitSubmixSends.Num();
			Audit.AttenuationSubmixSends += Route.AttenuationSubmixSends.Num();
			Audit.AudioVolumeSubmixSends += Route.AudioVolumeSubmixSends.Num();
			if (Route.ComponentId != 0)
			{
				SeenComponentIds.Add(Route.ComponentId);
			}
			if (AuditedSoundClasses.Contains(Route.SoundClass) &&
				IsSoundClassTreeCoherent(Route.SoundClass))
			{
				Audit.CoveredActiveSounds++;
			}
			else
			{
				Audit.UncoveredActiveSounds.Add(FString::Printf(TEXT("%s:%s"),
					*Route.Label, Route.SoundClass
						? *Route.SoundClass->GetPathName() : TEXT("null")));
			}
			if (!Route.bEnableBaseSubmix || !Route.BaseSubmix.bRegistered ||
				!SubmixReachesMain(Route.BaseSubmix.Submix, Main, BaseDefault, DeviceId))
			{
				Audit.UnownedRoutes.Add(FString::Printf(TEXT("active_base_submix:%s"),
					*Route.Label));
			}
			auto AuditSends = [&](const TArray<FEffectiveSubmixRoute>& Sends,
				const TCHAR* Family)
			{
				for (const FEffectiveSubmixRoute& Send : Sends)
				{
					if (!Send.bRegistered ||
						!SubmixReachesMain(Send.Submix, Main, BaseDefault, DeviceId))
					{
						Audit.UnownedRoutes.Add(FString::Printf(
							TEXT("active_%s_send:%s:%s:registered=%s"), Family,
							*Route.Label, Send.Submix
								? *Send.Submix->GetPathName() : TEXT("null"),
							Send.bRegistered ? TEXT("true") : TEXT("false")));
					}
				}
			};
			if (Route.bEnableSubmixSends)
			{
				AuditSends(Route.ExplicitSubmixSends, TEXT("explicit_submix"));
				AuditSends(Route.AudioVolumeSubmixSends, TEXT("audio_volume_submix"));
			}
			// Attenuation sends are independent of SoundBase's submix-send flag.
			AuditSends(Route.AttenuationSubmixSends, TEXT("attenuation_submix"));
			if (Route.bUsesAudioLink)
			{
				Audit.EndpointRoutes.Add(FString::Printf(TEXT("active_audio_link:%s"),
					*Route.Label));
			}
			if (Route.BusSends > 0)
			{
				Audit.UnownedRoutes.Add(FString::Printf(
					TEXT("active_bus_send:%s:%d:enabled=%s"), *Route.Label,
					Route.BusSends, Route.bEnableBusSends ? TEXT("true") : TEXT("false")));
			}
		}
		for (const uint64 ComponentId : ExpectedActiveComponentIds)
		{
			if (!SeenComponentIds.Contains(ComponentId))
			{
				Audit.UnownedRoutes.Add(FString::Printf(TEXT("active_sound_missing:%llu"),
					static_cast<unsigned long long>(ComponentId)));
			}
		}

		for (TObjectIterator<USoundSubmix> It; It; ++It)
		{
			if (IsAuditableObject(*It))
			{
				Audit.LoadedSubmixes++;
				if (It->bSendToAudioLink)
				{
					Audit.EndpointRoutes.Add(FString::Printf(
						TEXT("submix_audio_link:%s"), *It->GetPathName()));
				}
			}
		}
		for (TObjectIterator<USoundfieldSubmix> It; It; ++It)
		{
			if (IsAuditableObject(*It))
			{
				Audit.LoadedSoundfieldSubmixes++;
			}
		}
		for (TObjectIterator<UEndpointSubmix> It; It; ++It)
		{
			if (IsAuditableObject(*It))
			{
				Audit.LoadedEndpointSubmixes++;
				Audit.EndpointRoutes.Add(It->GetPathName());
			}
		}
		for (TObjectIterator<USoundfieldEndpointSubmix> It; It; ++It)
		{
			if (IsAuditableObject(*It))
			{
				Audit.LoadedSoundfieldEndpointSubmixes++;
				Audit.EndpointRoutes.Add(It->GetPathName());
			}
		}
		for (TObjectIterator<UAudioBus> It; It; ++It)
		{
			if (IsAuditableObject(*It))
			{
				Audit.LoadedAudioBuses++;
			}
		}
		for (TObjectIterator<USoundSourceBus> It; It; ++It)
		{
			if (IsAuditableObject(*It))
			{
				Audit.LoadedSourceBuses++;
			}
		}
		return Audit;
	}

	void LogAudioProbeStatus(UWorld* World, USoundClass* Root)
	{
		const FAudioRouteAudit Audit = AuditAudioRoutes(World);
		const FAudioBufferStats Stats = GAudioProbeListener
			? GAudioProbeListener->Snapshot() : FAudioBufferStats{};
		const bool BaselineReady = GAudioProbeState == EAudioProbeState::Observing &&
			Stats.Buffers >= MinCertificationBuffers &&
			Stats.TrailingNonSilentBuffers >= MinCertificationBuffers &&
			Stats.LastPeak > AudioSilenceThreshold && Stats.NonFiniteSamples == 0 &&
			Stats.DroppedCallbacks == 0;
		const bool MutedReady = GAudioProbeState == EAudioProbeState::Muted &&
			Stats.Buffers >= MinCertificationBuffers &&
			Stats.TrailingSilentBuffers >= MinCertificationBuffers &&
			Stats.NonSilentBuffers <= MaxMuteTransitionBuffers &&
			Stats.LateNonSilentBuffers == 0 &&
			Stats.LastPeak <= AudioSilenceThreshold && Stats.NonFiniteSamples == 0 &&
			Stats.DroppedCallbacks == 0;
		const bool RestoredReady = GAudioProbeState == EAudioProbeState::Restored &&
			Stats.Buffers >= MinCertificationBuffers &&
			Stats.TrailingNonSilentBuffers >= MinCertificationBuffers &&
			Stats.LastPeak > AudioSilenceThreshold && Stats.NonFiniteSamples == 0 &&
			Stats.DroppedCallbacks == 0;
		const bool Certifiable = Audit.IsSafe() && (BaselineReady || MutedReady || RestoredReady);

		UE_LOG(LogAcCamera, Display,
			TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE state=%s route_safe=%s certifiable=%s root=%s main=%s loaded_classes=%d coherent_loaded_classes=%d world_components=%d playing_components=%d active_sounds=%d explicit_submix_sends=%d attenuation_submix_sends=%d audio_volume_submix_sends=%d covered_active_sounds=%d uncovered_active_sounds=%d unowned_routes=%d loaded_submixes=%d loaded_soundfield_submixes=%d loaded_endpoint_submixes=%d loaded_soundfield_endpoint_submixes=%d loaded_audio_buses=%d loaded_source_buses=%d buffers=%llu samples=%llu non_silent_buffers=%llu late_non_silent_buffers=%llu trailing_silent_buffers=%llu trailing_non_silent_buffers=%llu non_finite_samples=%llu dropped_callbacks=%llu last_peak=%.9g max_peak=%.9g last_rms=%.9g app_has_focus=%s app_volume=%.9g background_audio_override=%s persisted=false"),
			AudioProbeStateName(GAudioProbeState), Audit.IsSafe() ? TEXT("true") : TEXT("false"),
			Certifiable ? TEXT("true") : TEXT("false"), Root ? *Root->GetPathName() : TEXT("null"),
			GAudioProbeMainSubmix.IsValid() ? *GAudioProbeMainSubmix->GetPathName() : TEXT("null"),
			Audit.LoadedClasses, Audit.CoherentLoadedClasses, Audit.WorldComponents,
			Audit.PlayingComponents, Audit.ActiveSounds, Audit.ExplicitSubmixSends,
			Audit.AttenuationSubmixSends, Audit.AudioVolumeSubmixSends,
			Audit.CoveredActiveSounds,
			Audit.UncoveredActiveSounds.Num(),
			Audit.UnownedRoutes.Num(),
			Audit.LoadedSubmixes, Audit.LoadedSoundfieldSubmixes,
			Audit.LoadedEndpointSubmixes, Audit.LoadedSoundfieldEndpointSubmixes,
			Audit.LoadedAudioBuses, Audit.LoadedSourceBuses,
			static_cast<unsigned long long>(Stats.Buffers),
			static_cast<unsigned long long>(Stats.Samples),
			static_cast<unsigned long long>(Stats.NonSilentBuffers),
			static_cast<unsigned long long>(Stats.LateNonSilentBuffers),
			static_cast<unsigned long long>(Stats.TrailingSilentBuffers),
			static_cast<unsigned long long>(Stats.TrailingNonSilentBuffers),
			static_cast<unsigned long long>(Stats.NonFiniteSamples),
			static_cast<unsigned long long>(Stats.DroppedCallbacks),
			Stats.LastPeak, Stats.MaxPeak, Stats.LastRms,
			FApp::HasFocus() ? TEXT("true") : TEXT("false"), FApp::GetVolumeMultiplier(),
			GAudioProbeChangedBackgroundAudio ? TEXT("true") : TEXT("false"));

		for (const FString& Entry : Audit.UncoveredActiveSounds)
		{
			UE_LOG(LogAcCamera, Error,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE uncovered_active_sound=%s"), *Entry);
		}
		for (const FString& Entry : Audit.EndpointRoutes)
		{
			UE_LOG(LogAcCamera, Error, TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE unsupported_endpoint=%s"), *Entry);
		}
		for (const FString& Entry : Audit.UnownedRoutes)
		{
			UE_LOG(LogAcCamera, Error, TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE unowned_route=%s"), *Entry);
		}
	}

	void StopAudioProbe()
	{
		bool RestoredSoundMix = false;
		bool QueuedAudioCleanup = false;
		const bool HadAudioResources = GAudioProbeMix != nullptr || GAudioProbeListener.IsValid();
		const bool RestoredBackgroundAudio = GAudioProbeChangedBackgroundAudio;
		const bool RestoredAppVolume = GAudioProbeChangedAppVolume;
		FAudioDevice* AudioDevice = GAudioProbeDevice.IsValid()
			? GAudioProbeDevice.GetAudioDevice() : nullptr;
		if (AudioDevice)
		{
			if (GAudioProbeMix && GAudioProbeState == EAudioProbeState::Muted)
			{
				for (const TStrongObjectPtr<USoundClass>& MutedClass :
					GAudioProbeMutedClasses)
				{
					if (USoundClass* SoundClass = MutedClass.Get())
					{
						AudioDevice->ClearSoundMixClassOverride(
							GAudioProbeMix, SoundClass, 0.0f);
					}
				}
				AudioDevice->PopSoundMixModifier(GAudioProbeMix);
				RestoredSoundMix = true;
				QueuedAudioCleanup = true;
			}
			if (USoundSubmix* MainSubmix = GAudioProbeMainSubmix.Get())
			{
				if (GAudioProbeListener)
				{
					AudioDevice->UnregisterSubmixBufferListener(
						GAudioProbeListener.ToSharedRef(), *MainSubmix);
					QueuedAudioCleanup = true;
				}
			}
		}
		const bool AudioCommandFenced = QueuedAudioCleanup || HadAudioResources;
		if (AudioCommandFenced)
		{
			// Clear/pop and listener unregister all enter FAudioThread's command
			// queue. A mixer rendering flush does not drain that queue. Fence it
			// before releasing either UObject or listener storage so teardown
			// cannot leave a raw mix pointer or callback vtable behind.
			FAudioCommandFence CleanupFence;
			CleanupFence.BeginFence();
			CleanupFence.Wait(true);
		}
		if (GAudioProbeMix)
		{
			GAudioProbeMix->RemoveFromRoot();
			GAudioProbeMix = nullptr;
		}
		GAudioProbeListener.Reset();
		GAudioProbeDevice.Reset();
		GAudioProbeWorld.Reset();
		GAudioProbeMainSubmix.Reset();
		GAudioProbeMutedClasses.Reset();
		GAudioProbeState = EAudioProbeState::Stopped;
		if (GAudioProbeWorldCleanupHandle.IsValid())
		{
			FWorldDelegates::OnWorldCleanup.Remove(GAudioProbeWorldCleanupHandle);
			GAudioProbeWorldCleanupHandle.Reset();
		}
		if (GAudioProbePreExitHandle.IsValid())
		{
			FCoreDelegates::OnEnginePreExit.Remove(GAudioProbePreExitHandle);
			GAudioProbePreExitHandle.Reset();
		}
		RestoreProbeBackgroundAudio();
		UE_LOG(LogAcCamera, Display,
			TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE state=stopped restored_sound_mix=%s cleanup_queued=%s audio_command_fenced=%s restored_background_audio=%s restored_app_volume=%s persisted=false"),
			RestoredSoundMix ? TEXT("true") : TEXT("false"),
			QueuedAudioCleanup ? TEXT("true") : TEXT("false"),
			AudioCommandFenced ? TEXT("true") : TEXT("false"),
			RestoredBackgroundAudio ? TEXT("true") : TEXT("false"),
			RestoredAppVolume ? TEXT("true") : TEXT("false"));
	}

	void OnAudioProbeWorldCleanup(UWorld* World, bool, bool)
	{
		if (GAudioProbeWorld.Get() == World)
		{
			StopAudioProbe();
		}
	}

	void StartAudioProbe(UWorld* World, USoundClass* Root)
	{
		StopAudioProbe();
		FAudioDeviceHandle AudioDeviceHandle = World->GetAudioDevice();
		if (!AudioDeviceHandle.IsValid())
		{
			UE_LOG(LogAcCamera, Error,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=no_audio_device"));
			return;
		}
		FAudioDevice* AudioDevice = AudioDeviceHandle.GetAudioDevice();
		FAudioRouteAudit Audit = AuditAudioRoutes(World);
		if (!Audit.IsSafe())
		{
			UE_LOG(LogAcCamera, Error,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=unsafe_routes endpoints=%d uncovered_active_sounds=%d unowned_routes=%d audio_buses=%d source_buses=%d"),
				Audit.EndpointRoutes.Num(), Audit.UncoveredActiveSounds.Num(),
				Audit.UnownedRoutes.Num(), Audit.LoadedAudioBuses, Audit.LoadedSourceBuses);
			return;
		}

		USoundSubmix& MainSubmix = AudioDevice->GetMainSubmixObject();
		GAudioProbeMix = NewObject<USoundMix>(GetTransientPackage(),
			TEXT("AcOriginalViewProbeMix"), RF_Transient);
		if (!GAudioProbeMix)
		{
			UE_LOG(LogAcCamera, Error,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=no_transient_sound_mix"));
			return;
		}
		GAudioProbeMix->AddToRoot();
		GAudioProbeListener = MakeShared<FOriginalViewSubmixListener, ESPMode::ThreadSafe>();
		GAudioProbeDevice = MoveTemp(AudioDeviceHandle);
		GAudioProbeWorld = World;
		GAudioProbeMainSubmix = TStrongObjectPtr<USoundSubmix>(&MainSubmix);
		GAudioProbeState = EAudioProbeState::Observing;
		const bool BackgroundAudioOverride = EnableProbeBackgroundAudio();
		GAudioProbeWorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddStatic(
			&OnAudioProbeWorldCleanup);
		GAudioProbePreExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(
			&StopAudioProbe);
		AudioDevice->RegisterSubmixBufferListener(GAudioProbeListener.ToSharedRef(), MainSubmix);
		UE_LOG(LogAcCamera, Display,
			TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE transition=started background_audio_override=%s persisted=false"),
			BackgroundAudioOverride ? TEXT("true") : TEXT("false"));
		LogAudioProbeStatus(World, Root);
	}

	void RunAudioProbe(const TArray<FString>& Args, UWorld* World)
	{
		if (World == nullptr || Args.Num() != 1)
		{
			UE_LOG(LogAcCamera, Error,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE usage: ac.originalview.AudioProbe start|status|mute|restore|stop"));
			return;
		}

		USoundClass* Root = GetDefault<UAudioSettings>()->GetDefaultSoundClass();
		if (Root == nullptr)
		{
			UE_LOG(LogAcCamera, Error,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=no_default_sound_class"));
			return;
		}

		const FString& Action = Args[0];
		if (Action.Equals(TEXT("start"), ESearchCase::IgnoreCase))
		{
			StartAudioProbe(World, Root);
			return;
		}
		if (Action.Equals(TEXT("stop"), ESearchCase::IgnoreCase))
		{
			StopAudioProbe();
			return;
		}
		if (Action.Equals(TEXT("status"), ESearchCase::IgnoreCase))
		{
			if (GAudioProbeState != EAudioProbeState::Stopped && GAudioProbeWorld.Get() != World)
			{
				UE_LOG(LogAcCamera, Error,
					TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=world_mismatch action=status"));
				return;
			}
			LogAudioProbeStatus(World, Root);
			return;
		}
		if (!GAudioProbeListener || !GAudioProbeMix || !GAudioProbeDevice.IsValid() ||
			GAudioProbeWorld.Get() != World ||
			!GAudioProbeMainSubmix.IsValid())
		{
			UE_LOG(LogAcCamera, Error,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=not_started action=%s"), *Action);
			return;
		}

		if (Action.Equals(TEXT("mute"), ESearchCase::IgnoreCase))
		{
			if (GAudioProbeState != EAudioProbeState::Observing &&
				GAudioProbeState != EAudioProbeState::Restored)
			{
				UE_LOG(LogAcCamera, Error,
					TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=invalid_mute_state state=%s"),
					AudioProbeStateName(GAudioProbeState));
				return;
			}
			const FAudioRouteAudit Audit = AuditAudioRoutes(World);
			const FAudioBufferStats Baseline = GAudioProbeListener->Snapshot();
			if (!Audit.IsSafe())
			{
				UE_LOG(LogAcCamera, Error,
					TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=unsafe_routes action=mute endpoints=%d uncovered_active_sounds=%d unowned_routes=%d audio_buses=%d source_buses=%d"),
					Audit.EndpointRoutes.Num(), Audit.UncoveredActiveSounds.Num(),
					Audit.UnownedRoutes.Num(), Audit.LoadedAudioBuses, Audit.LoadedSourceBuses);
				return;
			}
			if (Baseline.Buffers < MinCertificationBuffers ||
				Baseline.TrailingNonSilentBuffers < MinCertificationBuffers ||
				Baseline.LastPeak <= AudioSilenceThreshold || Baseline.NonFiniteSamples != 0 ||
				Baseline.DroppedCallbacks != 0)
			{
				UE_LOG(LogAcCamera, Error,
					TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=baseline_not_certifiable buffers=%llu trailing_non_silent_buffers=%llu non_finite_samples=%llu dropped_callbacks=%llu"),
					static_cast<unsigned long long>(Baseline.Buffers),
					static_cast<unsigned long long>(Baseline.TrailingNonSilentBuffers),
					static_cast<unsigned long long>(Baseline.NonFiniteSamples),
					static_cast<unsigned long long>(Baseline.DroppedCallbacks));
				return;
			}
			GAudioProbeListener->Reset();
			FAudioDevice* AudioDevice = GAudioProbeDevice.GetAudioDevice();
			int32 OverriddenClasses = 0;
			for (TObjectIterator<USoundClass> It; It; ++It)
			{
				if (!IsAuditableObject(*It))
				{
					continue;
				}
				USoundClass* SoundClass = *It;
				if (!HasProbeMuteOverride(SoundClass))
				{
					GAudioProbeMutedClasses.Emplace(SoundClass);
				}
				AudioDevice->SetSoundMixClassOverride(
					GAudioProbeMix, SoundClass, 0.0f, 1.0f, 0.0f, true);
				OverriddenClasses++;
			}
			AudioDevice->PushSoundMixModifier(GAudioProbeMix);
			GAudioProbeState = EAudioProbeState::Muted;
			UE_LOG(LogAcCamera, Display,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE transition=muted sound_mix_gain=0 overridden_classes=%d persisted=false"),
				OverriddenClasses);
			return;
		}

		if (Action.Equals(TEXT("restore"), ESearchCase::IgnoreCase))
		{
			if (GAudioProbeState != EAudioProbeState::Muted)
			{
				UE_LOG(LogAcCamera, Error,
					TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=not_muted action=restore state=%s"),
					AudioProbeStateName(GAudioProbeState));
				return;
			}
			GAudioProbeListener->Reset();
			FAudioDevice* AudioDevice = GAudioProbeDevice.GetAudioDevice();
			for (const TStrongObjectPtr<USoundClass>& MutedClass :
				GAudioProbeMutedClasses)
			{
				if (USoundClass* SoundClass = MutedClass.Get())
				{
					AudioDevice->ClearSoundMixClassOverride(
						GAudioProbeMix, SoundClass, 0.0f);
				}
			}
			AudioDevice->PopSoundMixModifier(GAudioProbeMix);
			FAudioCommandFence RestoreFence;
			RestoreFence.BeginFence();
			RestoreFence.Wait(true);
			GAudioProbeMutedClasses.Reset();
			GAudioProbeState = EAudioProbeState::Restored;
			UE_LOG(LogAcCamera, Display,
				TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE transition=restored sound_mix_removed=true persisted=false"));
			return;
		}

		UE_LOG(LogAcCamera, Error,
			TEXT("AC_ORIGINAL_VIEW_AUDIO_PROBE error=invalid_action action=%s"), *Action);
	}

	FAutoConsoleCommandWithWorldAndArgs GOriginalViewAudioProbeCommand(
		TEXT("ac.originalview.AudioProbe"),
		TEXT("Development-only ADR 0022 P0 master-output probe: start|status|mute|restore|stop."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunAudioProbe));
}

namespace AcOriginalViewProbe
{
	void Shutdown()
	{
		StopAudioProbe();
	}
}
#endif // !UE_BUILD_SHIPPING
