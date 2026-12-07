#if WITH_EDITOR

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcBugSnapshot.h"
#include "AcLegacyViewDomain.h"
#include "AcLightingController.h"
#include "AcPresentationFrameDomain.h"
#include "AcUiModel.h"
#include "AcRetailUiDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "MattekarGameViewportClient.h"
#include "Templates/UniquePtr.h"

extern "C" const char GAcCursorCertSourceCommit[];
static constexpr uint32 OriginalViewSweepStockWorldView = 0x1000049Au;

#if WITH_DEV_AUTOMATION_TESTS
static void DescribeOriginalViewPurity(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLegacyViewDomain* View = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const UMattekarGameViewportClient* Viewport = World ? Cast<UMattekarGameViewportClient>(World->GetGameViewport()) : nullptr;
	if (!View || View->GetMode() != EAcLegacyViewMode::Original || !Viewport)
	{
		Output.Log(TEXT("AC_OV_PURITY unavailable"));
		return;
	}
	TArray<FString> Unexpected = Viewport->FindVisibleMattekarWidgets();
	if (!Viewport->bDisableWorldRendering)
	{
		Unexpected.Add(TEXT("Unreal world rendering"));
	}
	View->AppendUnexpectedWorldAssets(Unexpected);
	for (const FString& Source : Unexpected)
	{
		Output.Logf(TEXT("AC_OV_PURITY_SOURCE %s"), *Source);
	}
	Output.Logf(TEXT("AC_OV_PURITY %s source=%s"), Unexpected.IsEmpty() ? TEXT("pass") : TEXT("fail"), View->GetSourceKind());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice OriginalViewPurityCommand(
	TEXT("ac.OriginalView.Purity"),
	TEXT("Audit visible world and UI producers in Original View."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DescribeOriginalViewPurity));
#endif

static void DescribeSweepRooms(const UAcBridgeSubsystem& Subsystem, FOutputDevice& Output)
{
	const UAcLegacyViewDomain* LegacyView = Subsystem.GetDomain<UAcLegacyViewDomain>();
	uint32 ViewerCell = 0;
	TArray<uint32> VisibleCells;
	TArray<uint32> DrawnCells;
	if (LegacyView && LegacyView->CopyOriginalViewRoomVisibility(ViewerCell, VisibleCells, DrawnCells))
	{
		for (const uint32 Cell : VisibleCells)
		{
			Output.Logf(TEXT("AC_OV_SWEEP_ADMITTED %08X"), Cell);
		}
		for (const uint32 Cell : DrawnCells)
		{
			Output.Logf(TEXT("AC_OV_SWEEP_DRAWN_CELL %08X"), Cell);
		}
	}
}

static void DescribeSweepEnvironment(const FAcBridgeReader& Reader, const UAcBridgeSubsystem& Subsystem,
	FOutputDevice& Output)
{
	const TUniquePtr<AcBridgeFrame> Source = MakeUnique<AcBridgeFrame>();
	if (!Reader.ReadFrame(*Source))
	{
		return;
	}
	const AcLighting& Lighting = Source->header.lighting;
	Output.Logf(TEXT("AC_OV_SWEEP_LIGHT frame=%llu flags=%u time=%.6f sun_dir=%.9g,%.9g,%.9g sun=%08X ambient=%08X ambient_source=%08X ambient_level=%.9g"),
		Source->header.frame_index, Lighting.flags, Lighting.game_time,
		Lighting.sun_direction.x, Lighting.sun_direction.y, Lighting.sun_direction.z,
		Lighting.sun_color, Lighting.ambient_color, Lighting.ambient_source_color, Lighting.ambient_level);
	const AcWeather& Weather = Source->weather;
	Output.Logf(TEXT("AC_OV_SWEEP_WEATHER frame=%llu flags=%u group=%u kind=%u epoch=%u rain=%.9g cloud=%.9g wind=%.9g,%.9g fog=%.9g,%.9g,%08X sky_flags=%u phase=%.9g bodies=%u"),
		Source->header.frame_index, Weather.flags, Weather.day_group_index, Weather.kind, Weather.weather_epoch,
		Weather.rain_intensity, Weather.cloud_coverage, Weather.wind_x, Weather.wind_y,
		Weather.fog_near, Weather.fog_far, Weather.fog_color,
		Source->sky.flags, Source->sky.day_fraction, Source->sky.body_count);
	Output.Logf(TEXT("AC_OV_SWEEP_EXPOSURE dungeon=%d night_blend=%.9g reference_ev=%.9g time_ev=%.9g weather_ev=%.9g room_range_ev=%.9g room_bias_ev=%.9g"),
		UAcLightingController::IsPlayerInDungeon(), UAcLightingController::GetNightBlend(),
		UAcLightingController::GetEffectiveExposureEV(), UAcLightingController::GetTimeOfDayExposureOffsetEV(),
		UAcLightingController::GetWeatherExposureOffsetEV(), UAcLightingController::GetRoomExposureRangeEV(),
		UAcLightingController::GetRoomExposureBiasEV());
	if (const UAcSurfaceResponseDomain* Surface = Subsystem.GetDomain<UAcSurfaceResponseDomain>())
	{
		const FAcEnvironmentPresentationState& State = Surface->GetEnvironmentPresentationState();
		Output.Logf(TEXT("AC_OV_SWEEP_SURFACE frame=%llu time=%.6f rain=%.9g wetness=%.9g valid=%d weather_valid=%d coverage_valid=%d wetness_valid=%d exposure=%.9g wind=%.9g,%.9g"),
			State.SourceFrameSerial, State.WeatherClockSeconds, State.RainIntensity, State.Wetness,
			State.bValid, State.bWeatherValid, State.bCoverageValid, State.bWetnessValid,
			State.ExteriorExposure, State.SurfaceWind.X, State.SurfaceWind.Y);
	}
}

static void DescribeOriginalViewSweep(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
{
	Output.Logf(TEXT("AC_OV_SWEEP_BUILD %s"), UTF8_TO_TCHAR(GAcCursorCertSourceCommit));
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcPresentationFrameDomain* Frames = Subsystem ? Subsystem->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Frames ? Frames->GetPresentationFrame() : nullptr;
	const FAcAnimatedObjectPresentationFrameV1* Player = Frame ? Frame->FindObject(Frame->PlayerGuid) : nullptr;
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	if (!Frame || !Frame->bInWorld || !Player || !Reader)
	{
		return;
	}
	const AcObject& Object = Player->Object;
	Output.Logf(TEXT("AC_OV_SWEEP backend=%s frame=%llu"), Reader->IsNative() ? TEXT("native") : TEXT("retail"),
		Frame->SourceFrameIndex);
	Output.Logf(TEXT("AC_OV_SWEEP_POSE %s"), *AcBugSnapshot::FormatTeleloc(Object.cell_id,
		Object.origin.x, Object.origin.y, Object.origin.z,
		Object.rotation.w, Object.rotation.x, Object.rotation.y, Object.rotation.z));
	DescribeSweepEnvironment(*Reader, *Subsystem, Output);
	DescribeSweepRooms(*Subsystem, Output);
	uint32 DoorId = 0;
	if (Args.Num() == 1 && LexTryParseString(DoorId, *Args[0]))
	{
		if (const FAcAnimatedObjectPresentationFrameV1* Door = Frame->FindObject(DoorId);
			Door && (Door->Object.flags & AC_OBJ_IS_DOOR) != 0)
		{
			Output.Logf(TEXT("AC_OV_SWEEP_DOOR %u %u %.4f %.4f"), Door->Object.setup_id,
				Door->Object.playback_anim_id, Door->Object.playback_frame, Door->Object.playback_framerate);
		}
	}
	for (const FAcAnimatedObjectPresentationFrameV1& Row : Frame->Objects)
	{
		const AcObject& Other = Row.Object;
		if ((Other.flags & AC_OBJ_IS_PLAYER) != 0 && Other.object_id != Object.object_id &&
			(Other.cell_id >> 16) == (Object.cell_id >> 16) &&
			FVector(Other.origin.x - Object.origin.x, Other.origin.y - Object.origin.y,
				Other.origin.z - Object.origin.z).SizeSquared() < 1.0)
		{
			Output.Log(TEXT("AC_OV_SWEEP_OVERLAP"));
			break;
		}
	}
	if (const UAcRetailUiDomain* Host = Subsystem->GetDomain<UAcRetailUiDomain>(); Host && Host->IsHosting())
	{
		Output.Log(TEXT("AC_OV_SWEEP_HOST ready"));
		for (const uint32 Id : Host->GetVisibleWindowIdsForDiagnostics())
		{
			Output.Logf(TEXT("AC_OV_SWEEP_HOST %08X"), Id);
		}
		FIntRect Toolbar;
		if (Host->FindWindowBox(AcRetailUiWindow::Toolbar, Toolbar))
		{
			Output.Logf(TEXT("AC_OV_SWEEP_TOOLBAR %d %d %d"), Toolbar.Min.X, Toolbar.Min.Y, Toolbar.Width());
		}
	}
	if (!Reader->IsNative())
	{
		uint32 Sequence = 0;
		FAcRetailUiLayoutSnapshot Layout;
		if (Reader->ReadRetailUiLayout(Sequence, Layout) && Layout.bValid)
		{
			for (const FAcRetailUiWindowState& Window : Layout.Windows)
			{
				// The stock layout includes its 3D view alongside the gameplay windows.
				if (Window.bHasLiveVisible && Window.ElementId != OriginalViewSweepStockWorldView)
				{
					Output.Logf(TEXT("AC_OV_SWEEP_STOCK %08X %d"), Window.ElementId, Window.bLiveVisible ? 1 : 0);
				}
				if (Window.ElementId == AcRetailUiWindow::Toolbar && Window.bHasPosition)
				{
					Output.Logf(TEXT("AC_OV_SWEEP_TOOLBAR %d %d %d"), Window.X, Window.Y, Window.bHasSize ? Window.Width : 310);
				}
			}
		}
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice OriginalViewSweepCommand(
	TEXT("ac.OriginalView.SweepState"),
	TEXT("Report the player's pose and live gameplay-window visibility for the Original View capture sweep."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DescribeOriginalViewSweep));

static constexpr uint32 SweepCreatureClass = 192; // Drudge Prowler
static constexpr uint32 SweepCorpseClass = 21; // ACE's corpse class

static bool IsNearbySweepObject(const AcObject& Object, const AcObject& Player)
{
	return (Object.flags & AC_OBJ_NODRAW) == 0 && (Object.cell_id >> 16) == (Player.cell_id >> 16)
		&& FVector(Object.origin.x - Player.origin.x, Object.origin.y - Player.origin.y,
			Object.origin.z - Player.origin.z).SizeSquared() < FMath::Square(5.0);
}

static bool IsSweepCreature(const AcObject& Object)
{
	return Object.weenie_class_id == SweepCreatureClass && (Object.flags & AC_OBJ_IS_CREATURE) != 0;
}

static void RunSweepCreature(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
{
	UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcPresentationFrameDomain* Frames = Subsystem ? Subsystem->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Frames ? Frames->GetPresentationFrame() : nullptr;
	const FAcAnimatedObjectPresentationFrameV1* Player = Frame ? Frame->FindObject(Frame->PlayerGuid) : nullptr;
	UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (!Frame || !Frame->bInWorld || !Player || !Model)
	{
		Output.Log(TEXT("REFUSED no live sweep character"));
		return;
	}
	const FAcUiSelection& Selection = Model->GetSelection();
	const int64 Selected = Selection.bValid ? Selection.SelectedIid : 0;
	if (Args.IsEmpty())
	{
		Output.Logf(TEXT("AC_OV_SWEEP_SELECTED %lld"), Selected);
		for (const FAcAnimatedObjectPresentationFrameV1& Row : Frame->Objects)
		{
			if (!IsNearbySweepObject(Row.Object, Player->Object))
			{
				continue;
			}
			if (IsSweepCreature(Row.Object))
			{
				Output.Logf(TEXT("AC_OV_SWEEP_CREATURE %u"), Row.Object.object_id);
			}
			else if (Row.Object.weenie_class_id == SweepCorpseClass)
			{
				Output.Logf(TEXT("AC_OV_SWEEP_CORPSE %u"), Row.Object.object_id);
			}
		}
		return;
	}
	if (Args.Num() == 1 && Args[0] == TEXT("spawn"))
	{
		Output.Log(Subsystem->RequestChatCommand(FString::Printf(TEXT("@create %u"), SweepCreatureClass))
			? TEXT("OK") : TEXT("REFUSED creature spawn"));
		return;
	}

	uint32 ObjectId = 0;
	const FAcAnimatedObjectPresentationFrameV1* Target =
		Args.Num() == 2 && LexTryParseString(ObjectId, *Args[1]) ? Frame->FindObject(ObjectId) : nullptr;
	if (!Target || !IsSweepCreature(Target->Object) || !IsNearbySweepObject(Target->Object, Player->Object))
	{
		Output.Log(TEXT("REFUSED no nearby sweep creature"));
		return;
	}
	if (Args[0] == TEXT("select"))
	{
		Model->Select(ObjectId);
		Output.Log(TEXT("OK"));
		return;
	}
	Output.Log(Args[0] == TEXT("smite") && Selected == ObjectId && Subsystem->RequestChatCommand(TEXT("@smite"))
		? TEXT("OK") : TEXT("REFUSED target must still be selected"));
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice OriginalViewSweepCreatureCommand(
	TEXT("ac.OriginalView.SweepCreature"),
	TEXT("Developer sweep fixture: list nearby training creatures, spawn, select <id>, or smite <selected id>."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunSweepCreature));

#endif
