#include "AcHudVisibility.h"

#include "AcBridgeSubsystem.h"
#include "AcCinematicCameraDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcPreWorldDomain.h"
#include "AcTeleportGate.h"

#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"

EVisibility AcHudVisibility::FromPresentation(bool bHasHud, bool bShowHud, EAcLegacyViewMode Mode)
{
	if ((bHasHud && !bShowHud) || Mode == EAcLegacyViewMode::Original)
	{
		return EVisibility::Collapsed;
	}
	// Keep the complete Modern presentation until the Original frame is installed,
	// but exclude every child from Slate's synthetic hover and tooltip queries.
	return Mode == EAcLegacyViewMode::WaitingForFreshFrame
		? EVisibility::HitTestInvisible
		: EVisibility::SelfHitTestInvisible;
}

EVisibility AcHudVisibility::ForWorld(UWorld* World, bool bComesInWithWorld)
{
	const APlayerController* PlayerController = World != nullptr
		? World->GetFirstPlayerController() : nullptr;
	const AHUD* Hud = PlayerController != nullptr ? PlayerController->GetHUD() : nullptr;
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLegacyViewDomain* Legacy = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const EAcLegacyViewMode Mode = Legacy ? Legacy->GetHudPresentationMode() : EAcLegacyViewMode::Remastered;
	if (bComesInWithWorld && GetShare(World) <= 0.0f)
	{
		return EVisibility::Collapsed;
	}
	return FromPresentation(Hud != nullptr, Hud == nullptr || Hud->bShowHUD, Mode);
}

float AcHudVisibility::GetShare(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcTeleportGate* Portal = Bridge ? Bridge->GetTeleportGate() : nullptr;
	return Portal ? Portal->GetHudShare() : 1.0f;
}

float AcHudVisibility::GetPluginShare(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcTeleportGate* Portal = Bridge ? Bridge->GetTeleportGate() : nullptr;
	return Portal ? Portal->GetPluginShare() : 1.0f;
}

bool AcHudVisibility::IsCleanFeedActive(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcCinematicCameraDomain* Cinematic = Bridge ? Bridge->GetDomain<UAcCinematicCameraDomain>() : nullptr;
	return Cinematic && Cinematic->IsCleanFeedActive();
}

bool AcHudVisibility::IsEffectivelyVisible(
	bool bWidgetVisible, bool bHasHud, bool bShowHud, EAcLegacyViewMode Mode)
{
	return bWidgetVisible &&
		FromPresentation(bHasHud, bShowHud, Mode) != EVisibility::Collapsed;
}

bool AcHudVisibility::IsEffectivelyVisibleForWorld(bool bWidgetVisible, UWorld* World)
{
	return bWidgetVisible && ForWorld(World) != EVisibility::Collapsed;
}

bool AcHudVisibility::IsOriginalViewPresented(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLegacyViewDomain* Legacy = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const UAcPreWorldDomain* PreWorld = Bridge ? Bridge->GetPreWorldDomain() : nullptr;
	return (Legacy && Legacy->GetHudPresentationMode() == EAcLegacyViewMode::Original) ||
		(PreWorld && PreWorld->IsRetailScreenPresented());
}
