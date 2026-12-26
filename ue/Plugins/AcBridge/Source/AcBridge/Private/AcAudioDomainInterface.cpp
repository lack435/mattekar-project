// AcAudioDomainInterface.cpp -- native UI interface-sound cues for UAcAudioDomain, split out of
// AcAudioDomain.cpp to shrink that translation unit. These are the SAME UAcAudioDomain members,
// defined out-of-line in their own TU (no behavior change, no header change). Covers the frozen
// cue->DID map (GetInterfaceSoundDid), the interface-wave prewarm, PlayInterfaceSound + its deferred
// queue flush, and BindInterfaceControls (+ the generic button/slider handlers) that wires generic
// press/release cues across a widget tree, or on one kit control as it is built.

#include "AcAudioDomain.h"
#include "Kit/AcUiKitChrome.h"

#include "AcBridgeSubsystem.h" // Subsystem->GetWorld
#include "AcBridgeLog.h"

#include "Sound/SoundWave.h"
#include "Sound/SoundClass.h"
#include "Components/Button.h"
#include "Components/Slider.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/World.h"
#include "ac_bridge_protocol.h"

namespace
{
	constexpr int32 kMaxDeferredInterfaceCues = 32;
}

uint32 UAcAudioDomain::GetInterfaceSoundDid(EAcInterfaceSoundCue Cue)
{
	switch (Cue)
	{
	case EAcInterfaceSoundCue::TeleportEnter: return 0x0a000246u;
	case EAcInterfaceSoundCue::TeleportExit: return 0x0a000245u;
	case EAcInterfaceSoundCue::DialogQuery: return 0x0a00008fu;
	case EAcInterfaceSoundCue::GeneralError: return 0x0a00008eu;
	case EAcInterfaceSoundCue::TransientMessage: return 0x0a0003b2u;
	case EAcInterfaceSoundCue::InventoryPickup: return 0x0a0003aeu;
	case EAcInterfaceSoundCue::InventoryDrop: return 0x0a0003b0u;
	case EAcInterfaceSoundCue::InventoryInvalidDrop: return 0x0a0003b2u;
	case EAcInterfaceSoundCue::ButtonPress: return 0x0a0003b3u;
	case EAcInterfaceSoundCue::SliderRelease: return 0x0a0003b3u;
	default: return 0u;
	}
}

void UAcAudioDomain::PrewarmInterfaceWaves()
{
	bInterfacePrewarmFailed = GetBusClass(FName(TEXT("Interface"))) == nullptr;
	TSet<uint32> Dids;
	for (uint8 Value = 0; Value < static_cast<uint8>(EAcInterfaceSoundCue::Count); ++Value)
	{
		Dids.Add(GetInterfaceSoundDid(static_cast<EAcInterfaceSoundCue>(Value)));
	}
	for (const uint32 Did : Dids)
	{
		ResolveSound(Did);
		if (MissingDids.Contains(static_cast<int32>(Did)))
		{
			bInterfacePrewarmFailed = true;
		}
	}
}

bool UAcAudioDomain::PlayInterfaceSound(EAcInterfaceSoundCue Cue)
{
	if (GetPresentationTarget() == EAcAudioPresentation::OriginalView &&
		(Cue == EAcInterfaceSoundCue::TeleportEnter || Cue == EAcInterfaceSoundCue::TeleportExit))
	{
		return PlayNativeOriginalViewInterfaceSound(Cue);
	}
	const uint32 Did = GetInterfaceSoundDid(Cue);
	UWorld* const World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (GetPresentationTarget() == EAcAudioPresentation::OriginalView ||
		Did == 0u || bInterfacePrewarmFailed || !bOwnershipLatched || !World)
	{
		++InterfaceRejected;
		return false;
	}
	if (Ownership == EOwnership::Direct)
	{
		// P5F direct emission owns the complete presentation. Native Mattekar cues must not queue for
		// a later burst when REPLAY returns.
		++InterfaceRejected;
		return false;
	}
	if (Ownership != EOwnership::Active && Ownership != EOwnership::DirectPending && !bNativeInterface)
	{
		// Native UI has no client-side counterpart to remain audible during the one-way REPLAY
		// handshake. Preserve a bounded trigger window and render it once ownership arms.
		if (DeferredInterfaceCues.Num() < kMaxDeferredInterfaceCues)
		{
			DeferredInterfaceCues.Add(Cue);
			return true;
		}
		++InterfaceRejected;
		return false;
	}
	USoundWave* const Wave = ResolveSound(Did);
	USoundClass* const Bus = GetBusClass(FName(TEXT("Interface")));
	if (Wave == nullptr && PendingLoads.Contains(static_cast<int32>(Did)))
	{
		// The catalog is prewarmed during domain initialization, but a very fast
		// ownership arm can beat async residency. Preserve the authored trigger and
		// replay it as soon as the callback makes the Wave available.
		if (DeferredInterfaceCues.Num() < kMaxDeferredInterfaceCues)
		{
			DeferredInterfaceCues.Add(Cue);
			return true;
		}
	}
	if (Wave == nullptr || Bus == nullptr)
	{
		++InterfaceRejected;
		return false;
	}
	const ESpawnResult Result = SpawnBusVoice(
		World, Wave, Bus, FName(TEXT("Interface")), EBusVoiceMix::Flat, FVector::ZeroVector, 1.0f,
		FindRemasteredLoudnessTrim(Did), true);
	FAcSoundVoice Voice{};
	Voice.Flags = AC_SOUND_INTERFACE | AC_SOUND_FROM_CENTER;
	Voice.SoundId = Did;
	RecordVoice(Voice, Result == ESpawnResult::Played ? EVoiceDisposition::CenterPlayed
		: Result == ESpawnResult::PolicyCulled ? EVoiceDisposition::CenterPolicyCulled
		: EVoiceDisposition::CenterDeviceDeclined);
	if (Result == ESpawnResult::Played)
	{
		++InterfaceRendered;
		return true;
	}
	++InterfaceRejected;
	if (Result == ESpawnResult::PolicyCulled)
	{
		++PolicyDropped;
	}
	else
	{
		++DeviceDropped;
	}
	return false;
}

void UAcAudioDomain::DropPreWorldInterfaceSounds(bool bInWorld)
{
	if (bInWorld && !bInterfaceWasInWorld)
	{
		DeferredInterfaceCues.RemoveAll([](EAcInterfaceSoundCue Cue) { return Cue != EAcInterfaceSoundCue::TeleportEnter; });
	}
	bInterfaceWasInWorld = bInWorld;
}

void UAcAudioDomain::FlushDeferredInterfaceSounds()
{
	if (DeferredInterfaceCues.IsEmpty() ||
		(Ownership != EOwnership::Active && Ownership != EOwnership::DirectPending && !bNativeInterface))
	{
		return;
	}
	TArray<EAcInterfaceSoundCue> Pending = MoveTemp(DeferredInterfaceCues);
	DeferredInterfaceCues.Reset();
	for (const EAcInterfaceSoundCue Cue : Pending)
	{
		PlayInterfaceSound(Cue);
	}
}

void UAcAudioDomain::BindInterfaceControls(UUserWidget* Widget)
{
	if (Widget == nullptr || Widget->WidgetTree == nullptr)
	{
		return;
	}
	// A composite's own controls (a window frame's close control and tabs, a tab strip's tabs)
	// are outside the tree; the kit's walk reaches them (IAcUiKitChrome). The pre-world shares it.
	AcUiKitChrome::ForEachWidgetAndKitControl(*Widget->WidgetTree, [this](UWidget& Candidate) { BindInterfaceControl(Candidate); });
}

void UAcAudioDomain::BindInterfaceControl(UWidget& Control)
{
	if (UButton* Button = Cast<UButton>(&Control))
	{
		Button->OnPressed.AddUniqueDynamic(this, &UAcAudioDomain::HandleInterfaceButtonPressed);
	}
	if (USlider* Slider = Cast<USlider>(&Control))
	{
		Slider->OnMouseCaptureEnd.AddUniqueDynamic(this, &UAcAudioDomain::HandleInterfaceSliderReleased);
		Slider->OnControllerCaptureEnd.AddUniqueDynamic(this, &UAcAudioDomain::HandleInterfaceSliderReleased);
	}
}

void UAcAudioDomain::BindInterfaceControlInWorld(UWidget& Control)
{
	// UWidget::GetWorld follows the outer chain, so a composite's own control (outer: the
	// composite) reaches its panel's world too. No world (a transient or designer-preview widget)
	// or no bridge binds nothing, as the panel walk did.
	if (Control.IsTemplate() || Control.IsDesignTime())
	{
		return;
	}
	if (UAcAudioDomain* Audio = FindInterfaceAudio(Control))
	{
		Audio->BindInterfaceControl(Control);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
static TWeakObjectPtr<UAcAudioDomain> GAcInterfaceAudioForTesting;

void UAcAudioDomain::SetInterfaceAudioForTesting(UAcAudioDomain* Domain)
{
	GAcInterfaceAudioForTesting = Domain;
}
#endif

UAcAudioDomain* UAcAudioDomain::FindInterfaceAudio(const UObject& WorldContext)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (UAcAudioDomain* Override = GAcInterfaceAudioForTesting.Get())
	{
		return Override;
	}
#endif
	UWorld* const World = WorldContext.GetWorld();
	if (!World)
	{
		return nullptr;
	}
	UAcBridgeSubsystem* const Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	return Bridge ? Bridge->GetDomain<UAcAudioDomain>() : nullptr;
}

void UAcAudioDomain::HandleInterfaceButtonPressed()
{
	PlayInterfaceSound(EAcInterfaceSoundCue::ButtonPress);
}

void UAcAudioDomain::HandleInterfaceSliderReleased()
{
	PlayInterfaceSound(EAcInterfaceSoundCue::SliderRelease);
}

bool UAcAudioDomain::PlayInterfaceAlert(USoundWave* Wave, const float Volume)
{
	UWorld* const World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	// Only while Mattekar renders the presentation; an alert is never held for later (find_target.md "Alerts").
	if (GetPresentationTarget() == EAcAudioPresentation::OriginalView || bInterfacePrewarmFailed ||
		!bOwnershipLatched || !World || (Ownership != EOwnership::Active && Ownership != EOwnership::DirectPending))
	{
		++InterfaceRejected;
		return false;
	}
	// The default chime: retail's dialog query bell, prewarmed with the other interface waves.
	const uint32 ChimeDid = GetInterfaceSoundDid(EAcInterfaceSoundCue::DialogQuery);
	USoundWave* const Played = Wave ? Wave : ResolveSound(ChimeDid);
	USoundClass* const Bus = GetBusClass(FName(TEXT("Interface")));
	if (!Played || !Bus)
	{
		++InterfaceRejected;
		return false;
	}
	const float Trim = Wave ? 1.0f : FindRemasteredLoudnessTrim(ChimeDid);
	const ESpawnResult Result = SpawnBusVoice(World, Played, Bus, FName(TEXT("Interface")), EBusVoiceMix::Flat,
		FVector::ZeroVector, 1.0f, FMath::Clamp(Volume, 0.0f, 1.0f) * Trim, true);
	if (Result == ESpawnResult::Played)
	{
		++InterfaceRendered;
		return true;
	}
	++InterfaceRejected;
	if (Result == ESpawnResult::PolicyCulled)
	{
		++PolicyDropped;
	}
	else
	{
		++DeviceDropped;
	}
	return false;
}
