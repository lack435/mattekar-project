#include "AcRadarDomain.h"

#include "AcBridgeInput.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"
#include "MattekarPlayerSettings.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcRadar.h"
#include "AcRadarAcui.h"
#include "AcWorldStreamer.h"
#include "AcRetailUiDomain.h"
#include "AcFrameContext.h" // FAcFrameContextV2 -- Ctx.bInWorld; own the include (unity-blob independence)
#include "AcUiModel.h"
#include "AcPresentationFrame.h"
#include "Blueprint/UserWidget.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"

/** Turns the Remote Arrow on or off (Settings > Controls' Toggle Remote Arrow; unbound by default). */
static const FName RemoteArrowToggleAction(TEXT("ui.remote_arrow_toggle"));

static TAutoConsoleVariable<int32> CVarRadar(
	TEXT("ac.Radar"), 1,
	TEXT("Show the native semantic radar. 0 disables it."),
	ECVF_Default);

void UAcRadarDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Input = Owner.GetInputSource();
	ResolvedRadarClass = nullptr;
	bRadarClassResolved = false;
}

void UAcRadarDomain::Deinitialize()
{
	TeardownRadar();
	ResolvedRadarClass = nullptr;
	bRadarClassResolved = false;
	Subsystem = nullptr;
	Input = nullptr;
}

void UAcRadarDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// The Toggle Remote Arrow key is taken every frame, so a press out of world does not wait for the next login.
	const bool bToggleRemoteArrow = Input && Input->ConsumeActionPressed(RemoteArrowToggleAction);
	if (CVarRadar.GetValueOnGameThread() == 0)
	{
		TeardownRadar();
		return;
	}
	if (!Ctx.bInWorld)
	{
		return;
	}
	TickNavigation(Ctx);
	EnsureRadar();
	if (bToggleRemoteArrow && RadarWidget != nullptr)
	{
		RadarWidget->ToggleRemoteArrow();
	}
	if (RadarWidget != nullptr)
	{
		const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
		const bool bValid = Model != nullptr && Model->GetRadar().bValid;
		RadarWidget->SetRadarVisible(bValid);
		// Original View draws retail's radar with the player's DAT art (#5142) on its retail UI host (#5387).
		const UAcLegacyViewDomain* LegacyView = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
		const bool bRetail = LegacyView && LegacyView->IsRetailUiHosted();
		RadarWidget->SetRetailUiHost(bRetail ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr);
		RadarWidget->SetOriginalViewAppearance(bRetail ? LegacyView->GetNativeUiPreviewAppearance() : nullptr);
		RadarWidget->TickHostedRetailRadar(bValid);
	}
}

void UAcRadarDomain::OnBridgeLost()
{
	TeardownRadar();
}

bool UAcRadarDomain::IsRadarVisible() const
{
	return RadarWidget != nullptr && RadarWidget->GetVisibility() != ESlateVisibility::Collapsed;
}

bool UAcRadarDomain::IsRemoteArrowOn() const
{
	return RadarWidget != nullptr && RadarWidget->IsRemoteArrowShown();
}

bool UAcRadarDomain::IsRetailRadarShown() const
{
	return IsRadarVisible() && RadarWidget->IsRetailWindowShown();
}

FString UAcRadarDomain::GetResolvedRadarClassPath() const
{
	return ResolvedRadarClass ? ResolvedRadarClass->GetPathName() : FString();
}

void UAcRadarDomain::EnsureRadar()
{
	if (RadarWidget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	RadarWidget = CreateWidget<UAcRadarWidget>(World, ResolveRadarClass());
	if (RadarWidget != nullptr)
	{
		RadarWidget->SetRadarDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, RadarWidget);
	}
}

TSubclassOf<UAcRadarWidget> UAcRadarDomain::ResolveRadarClass()
{
	if (bRadarClassResolved)
	{
		return ResolvedRadarClass;
	}
	bRadarClassResolved = true;
	ResolvedRadarClass = UAcRadarWidget::StaticClass();
	if (!RadarWidgetClass.IsNull())
	{
		if (UClass* LoadedClass = RadarWidgetClass.LoadSynchronous();
			LoadedClass != nullptr && LoadedClass->IsChildOf(UAcRadarWidget::StaticClass()))
		{
			ResolvedRadarClass = LoadedClass;
		}
	}
	return ResolvedRadarClass;
}

void UAcRadarDomain::TeardownRadar()
{
	if (RadarWidget != nullptr)
	{
		RadarWidget->RemoveFromParent();
		RadarWidget = nullptr;
	}
}

void UAcRadarDomain::SetDestination(const AcCompassNavigation::FDestination& InDestination)
{
	if (InDestination == Destination)
	{
		return;
	}
	Destination = InDestination;
	Guidance = AcCompassNavigation::Evaluate(PlayerPlace, HeadingDegrees, Destination);
	// #8743: saved per character, as the Radar panel's option (cleared: the option goes).
	if (UAcUiWindowManager* WindowManager = Subsystem ? UAcUiWindowManager::Get(Subsystem->GetWorld()) : nullptr)
	{
		WindowManager->RecordPanelOption(TEXT("Radar"), TEXT("destination"), AcCompassNavigation::Encode(Destination));
	}
}

void UAcRadarDomain::SyncSavedCompass()
{
	UAcUiWindowManager* WindowManager = Subsystem ? UAcUiWindowManager::Get(Subsystem->GetWorld()) : nullptr;
	if (!WindowManager || !WindowManager->GetLayoutProfiles().IsActive() ||
		WindowManager->GetLayoutGeneration() == DestinationLayoutGeneration)
	{
		return;
	}
	DestinationLayoutGeneration = WindowManager->GetLayoutGeneration();
	FString Saved;
	WindowManager->GetPanelOption(TEXT("Radar"), TEXT("destination"), Saved);
	AcCompassNavigation::Decode(Saved, Destination);
	Saved.Reset();
	WindowManager->GetPanelOption(TEXT("Radar"), TEXT("zoom"), Saved);
	ZoomMeters = AcCompassView::DecodeZoom(Saved);
	Saved.Reset();
	WindowManager->GetPanelOption(TEXT("Radar"), TEXT("ring"), Saved);
	RingDiameter = AcCompassView::DecodeRing(Saved);
}

void UAcRadarDomain::DiscardCompassRing()
{
	FString Saved;
	if (UAcUiWindowManager* WindowManager = Subsystem ? UAcUiWindowManager::Get(Subsystem->GetWorld()) : nullptr)
	{
		WindowManager->GetPanelOption(TEXT("Radar"), TEXT("ring"), Saved);
	}
	RingDiameter = AcCompassView::DecodeRing(Saved);
}

void UAcRadarDomain::SetCompassRing(float Diameter, bool bSave)
{
	RingDiameter = AcCompassView::DecodeRing(AcCompassView::EncodeRing(Diameter));
	if (!bSave)
	{
		return;
	}
	if (UAcUiWindowManager* WindowManager = Subsystem ? UAcUiWindowManager::Get(Subsystem->GetWorld()) : nullptr)
	{
		WindowManager->RecordPanelOption(TEXT("Radar"), TEXT("ring"), AcCompassView::EncodeRing(RingDiameter));
	}
}

void UAcRadarDomain::StepCompassZoom(int32 Notches)
{
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (Notches == 0 || !Model || !Model->GetRadar().bValid)
	{
		return;
	}
	const double Current = ZoomMeters > 0.0 ? ZoomMeters : 2.0 * Model->GetRadar().Range;
	const double Stepped = AcCompassView::StepZoom(Current, Notches);
	if (Stepped == Current)
	{
		return;
	}
	ZoomMeters = Stepped;
	UpdateCompassView();
	if (UAcUiWindowManager* WindowManager = Subsystem ? UAcUiWindowManager::Get(Subsystem->GetWorld()) : nullptr)
	{
		WindowManager->RecordPanelOption(TEXT("Radar"), TEXT("zoom"), AcCompassView::EncodeZoom(ZoomMeters));
	}
}

void UAcRadarDomain::UpdateCompassView()
{
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (!Model)
	{
		CompassView = AcCompassView::FView();
		return;
	}
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	AcCompassView::Make(Model->GetRadar(), ZoomMeters,
		!Settings || Settings->GetRotateCompassWithCharacter(), CompassView, TargetMarkIids);
	// The native session adds the contacts past the game's range out to the zoom, or Find Target's detection range
	// when that is further (the retail client cannot).
	UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	if (FAcNativeSession* Session = Lobby ? Lobby->FindNativeInWorldSession() : nullptr)
	{
		Session->SetCompassRadarRange(FMath::Max(static_cast<float>(ZoomMeters * 0.5), WatchRangeMeters));
	}
}

void UAcRadarDomain::SetFindTargetMarks(TArray<int64>&& Iids, const float InWatchRangeMeters)
{
	TargetMarkIids = MoveTemp(Iids);
	WatchRangeMeters = FMath::Max(0.0f, InWatchRangeMeters);
}

void UAcRadarDomain::TickNavigation(const FAcFrameContextV2& Ctx)
{
	SyncSavedCompass();
	// An incoherent frame carries the previous cell's pose: keep the last place until a coherent one comes.
	const FWorldPresentationContextV1& World = Ctx.WorldPresentation();
	if (World.bCoherent)
	{
		AcCompassNavigation::FPlaceSignals Signals;
		Signals.bHavePlayerLandblock = World.bHavePlayerLandblock;
		Signals.bHavePlayerPose = World.bHavePlayerPose;
		Signals.bInEnvCell = World.bInEnvCell;
		Signals.bSuppressOverworld = World.bSuppressOverworld;
		Signals.bEnclosedInteriorKnown = World.bEnclosedInteriorKnown;
		Signals.PlayerLandblock = World.PlayerLandblock;
		Signals.LocalMeters = FVector2D(World.PlayerAcLocalOrigin.X, World.PlayerAcLocalOrigin.Y);
		PlayerPlace = AcCompassNavigation::MakePlayerPlace(Signals);
	}
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (Model && Model->GetRadar().bValid)
	{
		HeadingDegrees = Model->GetRadar().HeadingDegrees;
	}
	Guidance = AcCompassNavigation::Evaluate(PlayerPlace, HeadingDegrees, Destination);
	UpdateCompassView();
	UpdateCompassLand();
}

void UAcRadarDomain::UpdateCompassLand()
{
	CompassLand = AcCompassLand::FLandView();
	CompassLand.Terrain = &CompassTerrain;
	// The land is ACUI's (a theme with a vector Compass ring); a dungeon draws its own outline instead.
	if (!RadarWidget || !AcRadarAcui::IsActive() || !PlayerPlace.bCoordinatesKnown)
	{
		CompassTerrain.Reset();
		return;
	}
	CompassLand.bShow = true;
	CompassLand.WorldMeters = FVector2D(
		static_cast<double>((PlayerPlace.Landblock >> 8) & 0xFFu) * AcCompassLand::LandblockMeters + PlayerPlace.LocalMeters.X,
		static_cast<double>(PlayerPlace.Landblock & 0xFFu) * AcCompassLand::LandblockMeters + PlayerPlace.LocalMeters.Y);
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	CompassLand.bImpassable = !Settings || Settings->GetCompassImpassableTerrain();
	CompassLand.bContours = !Settings || Settings->GetCompassContourLines();
	const UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!Streamer || (!CompassLand.bImpassable && !CompassLand.bContours))
	{
		CompassTerrain.Reset();
		return;
	}
	// Every block the disc reaches (CompassView.Radar.Range is its radius), with height lines spaced for its width.
	const double Across = 2.0 * FMath::Max(CompassView.Radar.Range, 1.0f);
	CompassTerrain.Update(CompassLand.WorldMeters, 0.5 * Across, AcCompassLand::ContourSpacingMeters(Across),
		[Streamer](uint32 Landblock, int32 X, int32 Y, float& OutHeightCm, uint8& OutType)
		{
			return Streamer->GetTerrainVertex(Landblock, X, Y, OutHeightCm, OutType);
		},
		[Streamer](uint32 Landblock) { return Streamer->GetTerrainSourceStamp(Landblock); });
}
