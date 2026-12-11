#include "AcSceneExposure.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSettingsModel.h"
#include "MattekarPlayerSettings.h"
#include "Engine/Scene.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/Package.h"

#include <limits>

namespace
{
	struct FExposureTestCVar
	{
		IConsoleVariable* Variable = nullptr;
		FString SavedValue;
		EConsoleVariableFlags SavedFlags = ECVF_Default;

		FExposureTestCVar(const TCHAR* Name, float Value)
		{
			Variable = IConsoleManager::Get().FindConsoleVariable(Name);
			check(Variable);
			SavedValue = Variable->GetString();
			SavedFlags = Variable->GetFlags();
			Variable->Set(Value, ECVF_SetByConsole);
		}

		~FExposureTestCVar()
		{
			// Writing the saved value back at console priority would leave a console layer that
			// outranks the night mode's game-override values for the rest of the editor session.
			if ((SavedFlags & ECVF_SetByMask) == ECVF_SetByConsole)
			{
				Variable->Set(*SavedValue, ECVF_SetByConsole);
			}
			else
			{
				Variable->Unset(ECVF_SetByConsole);
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSceneExposurePolicyTest,
	"Mattekar.Lighting.Exposure.WorldPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneExposurePolicyTest::RunTest(const FString&)
{
	FExposureTestCVar Range(TEXT("ac.AutoExposureRangeEV"), 2.0f);
	FExposureTestCVar Bias(TEXT("ac.AutoExposureBias"), -0.5f);
	FExposureTestCVar Darken(TEXT("ac.AutoExposureDarkenEV"), 4.0f);
	FExposureTestCVar Extended(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"), 1.0f);
	FPostProcessSettings Settings;
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, -0.25f, 0.0f);
	TestEqual(TEXT("automatic uses histogram"), Settings.AutoExposureMethod.GetValue(), AEM_Histogram);
	TestNearlyEqual(TEXT("dark bound follows manual reference"), Settings.AutoExposureMinBrightness, 3.6f);
	TestNearlyEqual(TEXT("bright bound follows manual reference"), Settings.AutoExposureMaxBrightness, 7.6f);
	TestNearlyEqual(TEXT("weather remains an additive effect"), Settings.AutoExposureBias, -0.75f);
	TestFalse(TEXT("automatic avoids physical camera exposure"), Settings.AutoExposureApplyPhysicalCameraExposure);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -6.2f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("night moves the bounds"), Settings.AutoExposureMinBrightness, 4.2f);
	TestNearlyEqual(TEXT("night does not double-apply the manual bias"), Settings.AutoExposureBias, -0.5f);
	AcSceneExposure::ApplyWorld(Settings, false, EAcExposureZone::Surface, -6.2f, 0.5f, 0.0f);
	TestEqual(TEXT("off restores manual"), Settings.AutoExposureMethod.GetValue(), AEM_Manual);
	TestNearlyEqual(TEXT("off retains the original weather composition"), Settings.AutoExposureBias, -5.7f);
	IConsoleManager::Get().FindConsoleVariable(TEXT("ac.AutoExposureRangeEV"))->Set(-1.0f, ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("invalid negative range collapses to fixed reference"),
		Settings.AutoExposureMinBrightness, Settings.AutoExposureMaxBrightness);
	Extended.Variable->Set(0.0f, ECVF_SetByConsole);
	Range.Variable->Set(2.0f, ECVF_SetByConsole);
	FExposureTestCVar Lens(TEXT("r.EyeAdaptation.LensAttenuation"), 0.5f);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("legacy luminance mode ignores lens attenuation"),
		Settings.AutoExposureMinBrightness, FMath::Exp2(3.6f));
	TestNearlyEqual(TEXT("legacy bright bound uses luminance units"),
		Settings.AutoExposureMaxBrightness, FMath::Exp2(7.6f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSceneExposureArrivalTest,
	"Mattekar.Lighting.Exposure.ArrivalPreservesAdaptation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSceneExposureArrivalTest::RunTest(const FString&)
{
	FExposureTestCVar Bias(TEXT("ac.AutoExposureBias"), -0.5f);
	FPostProcessSettings Settings;
	Settings.bOverride_AutoExposureMethod = true;
	Settings.AutoExposureMethod = AEM_Manual;
	AcSceneExposure::ApplyArrival(Settings, true, EAcExposureZone::Surface, -5.6f, -0.25f, 0.0f, 1.0f);
	TestFalse(TEXT("arrival never replaces the world's exposure method"), Settings.bOverride_AutoExposureMethod);
	TestFalse(TEXT("arrival inherits physical exposure policy"), Settings.bOverride_AutoExposureApplyPhysicalCameraExposure);
	TestTrue(TEXT("arrival adds a camera bias"), Settings.bOverride_AutoExposureBias);
	TestNearlyEqual(TEXT("automatic pulse is relative to automatic compensation"), Settings.AutoExposureBias, 0.25f);
	AcSceneExposure::ApplyArrival(Settings, false, EAcExposureZone::Surface, -5.6f, -0.25f, 0.0f, 1.0f);
	TestNearlyEqual(TEXT("manual pulse retains original behavior"), Settings.AutoExposureBias, -4.85f);
	AcSceneExposure::ApplyArrival(Settings, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f, 0.0f);
	TestFalse(TEXT("finished pulse releases the camera bias"), Settings.bOverride_AutoExposureBias);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonExposureTest,
	"Mattekar.Lighting.Exposure.DungeonOverrides",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonExposureTest::RunTest(const FString&)
{
	FExposureTestCVar Range(TEXT("ac.AutoExposureRangeEV"), 2.0f);
	FExposureTestCVar Bias(TEXT("ac.AutoExposureBias"), -0.5f);
	FExposureTestCVar DungeonRange(TEXT("ac.DungeonAutoExposureRangeEV"), -1.0f);
	FExposureTestCVar DungeonBias(TEXT("ac.DungeonAutoExposureBias"), 999.0f);
	FExposureTestCVar DungeonDarken(TEXT("ac.DungeonAutoExposureDarkenEV"), -99.0f);
	FExposureTestCVar Extended(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"), 1.0f);
	FPostProcessSettings Settings;
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Dungeon, -5.6f, -0.25f, 0.0f);
	TestNearlyEqual(TEXT("inherit-sentinel dungeon bias follows global plus weather"), Settings.AutoExposureBias, -0.75f);
	TestNearlyEqual(TEXT("inherit-sentinel dungeon range follows global"), Settings.AutoExposureMinBrightness, 3.6f);
	DungeonBias.Variable->Set(-1.0f, ECVF_SetByConsole);
	DungeonRange.Variable->Set(3.0f, ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Dungeon, -5.6f, -0.25f, 0.0f);
	TestNearlyEqual(TEXT("negative dungeon bias is a real override"), Settings.AutoExposureBias, -1.25f);
	TestNearlyEqual(TEXT("dungeon dark bound uses its range"), Settings.AutoExposureMinBrightness, 2.6f);
	TestNearlyEqual(TEXT("dungeon bright bound uses its range"), Settings.AutoExposureMaxBrightness, 8.6f);
	AcSceneExposure::ApplyArrival(Settings, true, EAcExposureZone::Dungeon, -5.6f, -0.25f, 0.0f, 1.0f);
	TestNearlyEqual(TEXT("arrival uses the dungeon bias plus weather and pulse"), Settings.AutoExposureBias, -0.25f);
	AcSceneExposure::ApplyArrival(Settings, true, EAcExposureZone::Dungeon, -5.6f, -0.25f, 0.0f, 0.0f);
	TestFalse(TEXT("dungeon arrival releases camera override"), Settings.bOverride_AutoExposureBias);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, -0.25f, 0.0f);
	TestNearlyEqual(TEXT("leaving dungeon restores global bias"), Settings.AutoExposureBias, -0.75f);
	TestNearlyEqual(TEXT("leaving dungeon restores global range"), Settings.AutoExposureMinBrightness, 3.6f);
	AcSceneExposure::ApplyWorld(Settings, false, EAcExposureZone::Dungeon, -5.6f, -0.25f, 0.0f);
	TestEqual(TEXT("manual dungeon still uses manual metering"), Settings.AutoExposureMethod.GetValue(), AEM_Manual);
	TestNearlyEqual(TEXT("manual dungeon ignores automatic bias"), Settings.AutoExposureBias, -5.85f);
	AcSceneExposure::ApplyArrival(Settings, false, EAcExposureZone::Dungeon, -5.6f, -0.25f, 0.0f, 1.0f);
	TestNearlyEqual(TEXT("manual arrival ignores dungeon automatic bias"), Settings.AutoExposureBias, -4.85f);
	DungeonBias.Variable->Set(-10.0f, ECVF_SetByConsole);
	DungeonRange.Variable->Set(8.0f, ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("dungeon bias retains safe clamp"), Settings.AutoExposureBias, -4.0f);
	TestNearlyEqual(TEXT("dungeon range retains safe clamp"), Settings.AutoExposureMinBrightness, 1.6f);
	DungeonRange.Variable->Set(0.0f, ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("zero dungeon range is fixed exposure, not inheritance"),
		Settings.AutoExposureMinBrightness, Settings.AutoExposureMaxBrightness);
	DungeonBias.Variable->Set(std::numeric_limits<float>::quiet_NaN(), ECVF_SetByConsole);
	DungeonRange.Variable->Set(std::numeric_limits<float>::quiet_NaN(), ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("invalid dungeon bias falls back to the interior default"), Settings.AutoExposureBias, 0.0f);
	TestNearlyEqual(TEXT("invalid dungeon range falls back to the interior default"),
		Settings.AutoExposureMinBrightness, 3.1f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSurfaceExposureTest,
	"Mattekar.Lighting.Exposure.SurfaceBrightensOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSurfaceExposureTest::RunTest(const FString&)
{
	// The shipped surface policy: the meter may brighten a dark view (an interior) but a bright
	// view stays on the manual reference; dungeons keep symmetric bounds.
	FExposureTestCVar Range(TEXT("ac.AutoExposureRangeEV"), 2.0f);
	FExposureTestCVar Darken(TEXT("ac.AutoExposureDarkenEV"), 0.0f);
	FExposureTestCVar Bias(TEXT("ac.AutoExposureBias"), 0.5f);
	FExposureTestCVar DungeonRange(TEXT("ac.DungeonAutoExposureRangeEV"), 2.0f);
	FExposureTestCVar DungeonDarken(TEXT("ac.DungeonAutoExposureDarkenEV"), -99.0f);
	FExposureTestCVar Extended(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"), 1.0f);
	FPostProcessSettings Settings;
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("surface may brighten a dark view"), Settings.AutoExposureMinBrightness, 3.6f);
	TestNearlyEqual(TEXT("surface never darkens below the reference"), Settings.AutoExposureMaxBrightness, 5.6f);
	TestNearlyEqual(TEXT("surface compensation"), Settings.AutoExposureBias, 0.5f);
	Darken.Variable->Set(1.0f, ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("darken dial opens the bright bound"), Settings.AutoExposureMaxBrightness, 6.6f);
	Darken.Variable->Set(4.0f, ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("darken never exceeds the range"), Settings.AutoExposureMaxBrightness, 7.6f);
	Darken.Variable->Set(std::numeric_limits<float>::quiet_NaN(), ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("invalid darken falls back to 0"), Settings.AutoExposureMaxBrightness, 5.6f);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("dungeon dark bound"), Settings.AutoExposureMinBrightness, 3.6f);
	TestNearlyEqual(TEXT("dungeon keeps its symmetric bright bound"), Settings.AutoExposureMaxBrightness, 7.6f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBuildingExposureTest,
	"Mattekar.Lighting.Exposure.BuildingBrightensFurther",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBuildingExposureTest::RunTest(const FString&)
{
	// #3098: an overcast day can use the outdoors' whole brightening range, so a building interior
	// gets extra headroom on its dark bound. The compensation is untouched, so nothing steps at the
	// door, and the headroom closes on exit no faster than the eye adapts (UE clamps the adapted
	// exposure to the bounds, so a jump would pop the view darker).
	FExposureTestCVar Range(TEXT("ac.AutoExposureRangeEV"), 1.0f);
	FExposureTestCVar Darken(TEXT("ac.AutoExposureDarkenEV"), 0.0f);
	FExposureTestCVar Bias(TEXT("ac.AutoExposureBias"), -0.5f);
	FExposureTestCVar SpeedUp(TEXT("ac.AutoExposureSpeedUp"), 3.0f);
	FExposureTestCVar BuildingRange(TEXT("ac.BuildingAutoExposureRangeEV"), 2.5f);
	FExposureTestCVar Extended(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"), 1.0f);
	const float Lift = AcSceneExposure::StepBuildingLift(0.0f, true, 0.016f);
	TestNearlyEqual(TEXT("entering opens the building's headroom at once"), Lift, 1.5f);
	const float Night = AcSceneExposure::TimeOfDayBias(0.0f, 1.0f);
	FPostProcessSettings Outdoors;
	FPostProcessSettings Building;
	AcSceneExposure::ApplyWorld(Outdoors, true, EAcExposureZone::Surface, -5.6f, -0.25f, Night);
	AcSceneExposure::ApplyWorld(Building, true, EAcExposureZone::Surface, -5.6f, -0.25f, Night, 0.0f, Lift);
	TestNearlyEqual(TEXT("outdoors brightens one stop"), Outdoors.AutoExposureMinBrightness, 4.6f);
	TestNearlyEqual(TEXT("a building brightens further"), Building.AutoExposureMinBrightness, 3.1f);
	TestNearlyEqual(TEXT("a building never darkens below the reference"), Building.AutoExposureMaxBrightness, 5.6f);
	TestNearlyEqual(TEXT("a building keeps the outdoor compensation, clock terms included"),
		Building.AutoExposureBias, Outdoors.AutoExposureBias);
	// The lift widens the dark bound only: the darkening dial keeps the outdoors' limit.
	Darken.Variable->Set(2.0f, ECVF_SetByConsole);
	AcSceneExposure::ApplyWorld(Building, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f, 0.0f, Lift);
	TestNearlyEqual(TEXT("darkening stays capped by the outdoor range"), Building.AutoExposureMaxBrightness, 6.6f);
	Darken.Variable->Set(0.0f, ECVF_SetByConsole);
	FPostProcessSettings Dungeon;
	AcSceneExposure::ApplyWorld(Dungeon, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f, 0.0f, Lift);
	FPostProcessSettings PlainDungeon;
	AcSceneExposure::ApplyWorld(PlainDungeon, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("dungeons ignore the lift"), Dungeon.AutoExposureMinBrightness, PlainDungeon.AutoExposureMinBrightness);
	// Leaving closes at the eye's brightening speed, never in one step.
	TestNearlyEqual(TEXT("leaving closes at SpeedUp"), AcSceneExposure::StepBuildingLift(Lift, false, 0.1f), 1.2f);
	TestNearlyEqual(TEXT("and reaches the outdoor bound"), AcSceneExposure::StepBuildingLift(Lift, false, 1.0f), 0.0f);
	TestNearlyEqual(TEXT("re-entering mid-ramp opens it again"), AcSceneExposure::StepBuildingLift(0.4f, true, 0.1f), 1.5f);
	BuildingRange.Variable->Set(-1.0f, ECVF_SetByConsole);
	TestNearlyEqual(TEXT("-1 follows the outdoors"), AcSceneExposure::StepBuildingLift(0.0f, true, 0.1f), 0.0f);
	BuildingRange.Variable->Set(0.5f, ECVF_SetByConsole);
	TestNearlyEqual(TEXT("a range below the outdoors' adds nothing"), AcSceneExposure::StepBuildingLift(0.0f, true, 0.1f), 0.0f);
	BuildingRange.Variable->Set(std::numeric_limits<float>::quiet_NaN(), ECVF_SetByConsole);
	TestNearlyEqual(TEXT("an invalid range falls back to 2.5"), AcSceneExposure::StepBuildingLift(0.0f, true, 0.1f), 1.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRoomExposureTest,
	"Mattekar.Lighting.Exposure.RoomProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRoomExposureTest::RunTest(const FString&)
{
	// #3356: a bright dungeon room narrows its meter so its flames keep their heat, while the dark
	// rooms beyond keep the dungeon's whole range. The profile eases at the door: a narrowing bound
	// never overtakes the adapted exposure, and the compensation moves at the eye's speeds.
	FExposureTestCVar DungeonRange(TEXT("ac.DungeonAutoExposureRangeEV"), 2.5f);
	FExposureTestCVar DungeonBias(TEXT("ac.DungeonAutoExposureBias"), -1.0f);
	FExposureTestCVar SpeedUp(TEXT("ac.AutoExposureSpeedUp"), 3.0f);
	FExposureTestCVar SpeedDown(TEXT("ac.AutoExposureSpeedDown"), 1.0f);
	FExposureTestCVar Extended(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"), 1.0f);
	using AcSceneExposure::FRoomOffset;
	const FRoomOffset None;
	const FRoomOffset Unset = AcSceneExposure::StepRoomExposure(None, EAcExposureZone::Dungeon, {}, {}, 1.0f);
	TestTrue(TEXT("a room with no profile asks for no offset"), Unset.RangeEV == 0.0f && Unset.BiasEV == 0.0f);
	// Entering a +/-0.5 stop room from the dungeon's 2.5: the range narrows at the slower speed.
	FRoomOffset Room = AcSceneExposure::StepRoomExposure(None, EAcExposureZone::Dungeon, 0.5f, {}, 0.5f);
	TestNearlyEqual(TEXT("a narrower range closes at the slower adaptation speed"), Room.RangeEV, -0.5f);
	Room = AcSceneExposure::StepRoomExposure(Room, EAcExposureZone::Dungeon, 0.5f, {}, 5.0f);
	TestNearlyEqual(TEXT("and settles on the room's range"), Room.RangeEV, -2.0f);
	FPostProcessSettings Bright;
	AcSceneExposure::ApplyWorld(Bright, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f, 0.0f, 0.0f, Room);
	TestNearlyEqual(TEXT("the room's dark bound is half a stop out"), Bright.AutoExposureMinBrightness, 5.1f);
	TestNearlyEqual(TEXT("the room's bright bound is half a stop out"), Bright.AutoExposureMaxBrightness, 6.1f);
	TestNearlyEqual(TEXT("a range-only profile keeps the dungeon's compensation"), Bright.AutoExposureBias, -1.0f);
	// Leaving: the wider dungeon range opens at once (a widening bound cuts nothing).
	TestNearlyEqual(TEXT("leaving reopens the dungeon's range at once"),
		AcSceneExposure::StepRoomExposure(Room, EAcExposureZone::Dungeon, {}, {}, 0.016f).RangeEV, 0.0f);
	// A compensation brightens at SpeedUp and darkens at SpeedDown.
	FRoomOffset Lifted = AcSceneExposure::StepRoomExposure(None, EAcExposureZone::Dungeon, {}, 0.5f, 0.1f);
	TestNearlyEqual(TEXT("a brighter compensation rises at SpeedUp"), Lifted.BiasEV, 0.3f);
	Lifted = AcSceneExposure::StepRoomExposure(Lifted, EAcExposureZone::Dungeon, {}, 0.5f, 1.0f);
	TestNearlyEqual(TEXT("to the room's bias over the dungeon's"), Lifted.BiasEV, 1.5f);
	TestNearlyEqual(TEXT("and falls back at SpeedDown"),
		AcSceneExposure::StepRoomExposure(Lifted, EAcExposureZone::Dungeon, {}, {}, 0.5f).BiasEV, 1.0f);
	FPostProcessSettings Compensated;
	AcSceneExposure::ApplyWorld(Compensated, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f, 0.0f, 0.0f, Lifted);
	TestNearlyEqual(TEXT("the room's compensation replaces the dungeon's"), Compensated.AutoExposureBias, 0.5f);
	AcSceneExposure::ApplyWorld(Compensated, false, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f, 0.0f, 0.0f, Lifted);
	TestNearlyEqual(TEXT("manual exposure is the player's: no room compensation"), Compensated.AutoExposureBias, -5.6f);
	AcSceneExposure::ApplyArrival(Compensated, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f, 1.0f, 0.0f, Lifted);
	TestNearlyEqual(TEXT("an arrival composes the room's compensation"), Compensated.AutoExposureBias, 1.5f);
	// The surface asks for none, and ignores an offset still easing out.
	TestNearlyEqual(TEXT("the surface asks for no offset"),
		AcSceneExposure::StepRoomExposure(None, EAcExposureZone::Surface, 0.5f, 0.5f, 1.0f).RangeEV, 0.0f);
	FPostProcessSettings Surface;
	FPostProcessSettings PlainSurface;
	AcSceneExposure::ApplyWorld(Surface, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f, 0.0f, 0.0f, Lifted);
	AcSceneExposure::ApplyWorld(PlainSurface, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("the surface ignores a room offset"), Surface.AutoExposureBias, PlainSurface.AutoExposureBias);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailDungeonGradeTest,
	"Mattekar.Lighting.Exposure.RetailDungeonGrade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailDungeonGradeTest::RunTest(const FString&)
{
	FExposureTestCVar Toe(TEXT("ac.DungeonFilmToe"), 0.40f);
	const float World = AcSceneExposure::WorldFilmToe;
	const float Step = AcSceneExposure::StepFilmToe(World, /*bRetailDungeon*/ true, 0.1f);
	TestTrue(TEXT("entering a dungeon eases the toe rather than stepping it"), Step < World && Step > 0.40f);
	TestNearlyEqual(TEXT("it settles on the dungeon's toe"), AcSceneExposure::StepFilmToe(World, true, 10.0f), 0.40f);
	TestNearlyEqual(TEXT("leaving eases it back to the world's"), AcSceneExposure::StepFilmToe(0.40f, false, 10.0f), World);
	TestEqual(TEXT("the world keeps its toe"), AcSceneExposure::StepFilmToe(World, false, 0.1f), World);
	TestNearlyEqual(TEXT("an unusable toe recovers to the world's"),
		AcSceneExposure::StepFilmToe(std::numeric_limits<float>::quiet_NaN(), false, 0.1f), World);
	{
		FExposureTestCVar DungeonHue(TEXT("ac.DungeonFilmHuePreserve"), 1.0f);
		FExposureTestCVar WorldHue(TEXT("ac.WorldFilmHuePreserve"), 0.0f);
		const float Entering = AcSceneExposure::StepFilmHuePreserve(0.0f, /*bRetailDungeon*/ true, 0.1f);
		TestTrue(TEXT("hue preservation eases in with the dungeon's toe"), Entering > 0.0f && Entering < 1.0f);
		TestNearlyEqual(TEXT("and settles full"), AcSceneExposure::StepFilmHuePreserve(0.0f, true, 10.0f), 1.0f);
		{
			FExposureTestCVar PartHue(TEXT("ac.DungeonFilmHuePreserve"), 0.5f);
			TestNearlyEqual(TEXT("or on a part-way amount"), AcSceneExposure::StepFilmHuePreserve(0.0f, true, 10.0f), 0.5f);
		}
		TestNearlyEqual(TEXT("leaving returns to the world's per-channel curve"),
			AcSceneExposure::StepFilmHuePreserve(1.0f, false, 10.0f), 0.0f);
	}
	{
		FExposureTestCVar WorldToe(TEXT("ac.WorldFilmToe"), 0.45f);
		TestNearlyEqual(TEXT("outside a dungeon the toe follows ac.WorldFilmToe"),
			AcSceneExposure::StepFilmToe(World, false, 10.0f), 0.45f);
	}

	// The dungeon meter may lift a dark room its whole range while holding a bright one near the reference.
	FExposureTestCVar Extended(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"), 1.0f);
	FExposureTestCVar DungeonRange(TEXT("ac.DungeonAutoExposureRangeEV"), 4.0f);
	FPostProcessSettings Follow;
	FPostProcessSettings Capped;
	{
		FExposureTestCVar Darken(TEXT("ac.DungeonAutoExposureDarkenEV"), -99.0f);
		AcSceneExposure::ApplyWorld(Follow, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);
	}
	{
		FExposureTestCVar Darken(TEXT("ac.DungeonAutoExposureDarkenEV"), -1.5f);
		AcSceneExposure::ApplyWorld(Capped, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);
	}
	TestNearlyEqual(TEXT("the darken cap leaves the lift alone"), Capped.AutoExposureMinBrightness, Follow.AutoExposureMinBrightness);
	TestNearlyEqual(TEXT("and stops the meter 1.5 stops short of the reference"),
		Follow.AutoExposureMaxBrightness - Capped.AutoExposureMaxBrightness, 5.5f);

	const AcSceneExposure::FRoomOffset None;
	const AcSceneExposure::FRoomOffset Eased = AcSceneExposure::StepRoomExposure(None, EAcExposureZone::Dungeon, {}, {}, 0.01f, -0.25f);
	TestTrue(TEXT("a dungeon's extra compensation eases in"), Eased.BiasEV < 0.0f && Eased.BiasEV > -0.25f);
	TestNearlyEqual(TEXT("and settles"), AcSceneExposure::StepRoomExposure(None, EAcExposureZone::Dungeon, {}, {}, 5.0f, -0.25f).BiasEV, -0.25f);
	TestEqual(TEXT("the surface takes none"), AcSceneExposure::StepRoomExposure(None, EAcExposureZone::Surface, {}, {}, 5.0f, -0.25f).BiasEV, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCellExposureTest,
	"Mattekar.Lighting.Exposure.SettledCell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCellExposureTest::RunTest(const FString&)
{
	// #3450: the slot editor shows a clicked cell's exposure as the meter settles on it, each value
	// marked as the room's or inherited; it must match what ApplyWorld meters once the room has eased in.
	FExposureTestCVar SurfaceRange(TEXT("ac.AutoExposureRangeEV"), 1.0f);
	FExposureTestCVar Darken(TEXT("ac.AutoExposureDarkenEV"), 0.0f);
	FExposureTestCVar BuildingRange(TEXT("ac.BuildingAutoExposureRangeEV"), 2.5f);
	FExposureTestCVar SurfaceBias(TEXT("ac.AutoExposureBias"), -0.5f);
	FExposureTestCVar DungeonRange(TEXT("ac.DungeonAutoExposureRangeEV"), 2.5f);
	FExposureTestCVar DungeonBias(TEXT("ac.DungeonAutoExposureBias"), 0.0f);
	FExposureTestCVar DungeonDarkenDefault(TEXT("ac.DungeonAutoExposureDarkenEV"), 0.5f);
	FExposureTestCVar Extended(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"), 1.0f);
	using AcSceneExposure::FCellExposure;
	const FCellExposure Plain = AcSceneExposure::SettledCellExposure(EAcExposureZone::Dungeon, {}, {});
	TestTrue(TEXT("an unprofiled dungeon cell inherits both values"), !Plain.bRoomRange && !Plain.bRoomBias);
	TestNearlyEqual(TEXT("the dungeon's brighten range"), Plain.BrightenEV, 2.5f);
	TestNearlyEqual(TEXT("the dungeon's darken cap"), Plain.DarkenEV, 0.5f);
	TestNearlyEqual(TEXT("the dungeon's compensation"), Plain.BiasEV, 0.0f);
	// The Academy greeter: a range override, its compensation inherited.
	const FCellExposure Greeter = AcSceneExposure::SettledCellExposure(EAcExposureZone::Dungeon, 0.5f, {});
	TestTrue(TEXT("the greeter overrides its range only"), Greeter.bRoomRange && !Greeter.bRoomBias);
	TestNearlyEqual(TEXT("to half a stop"), Greeter.BrightenEV, 0.5f);
	TestNearlyEqual(TEXT("and keeps the dungeon's compensation"), Greeter.BiasEV, 0.0f);
	AcSceneExposure::FRoomOffset Settled;
	for (int32 Step = 0; Step < 100; ++Step)
	{
		Settled = AcSceneExposure::StepRoomExposure(Settled, EAcExposureZone::Dungeon, 0.5f, 0.25f, 0.1f);
	}
	const FCellExposure Profiled = AcSceneExposure::SettledCellExposure(EAcExposureZone::Dungeon, 0.5f, 0.25f);
	FPostProcessSettings Room;
	AcSceneExposure::ApplyWorld(Room, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f, 0.0f, 0.0f, Settled);
	TestNearlyEqual(TEXT("the shown dark bound is the metered one"), Room.AutoExposureMinBrightness, 5.6f - Profiled.BrightenEV);
	TestNearlyEqual(TEXT("the shown bright bound is the metered one"), Room.AutoExposureMaxBrightness, 5.6f + Profiled.DarkenEV);
	TestNearlyEqual(TEXT("the shown compensation is the metered one"), Room.AutoExposureBias, Profiled.BiasEV);
	{
		// Under retail lighting the meter's darkening cap and extra compensation show as metered too.
		FExposureTestCVar DungeonDarken(TEXT("ac.DungeonAutoExposureDarkenEV"), -1.5f);
		AcSceneExposure::FRoomOffset Retail;
		for (int32 Step = 0; Step < 100; ++Step)
		{
			Retail = AcSceneExposure::StepRoomExposure(Retail, EAcExposureZone::Dungeon, {}, {}, 0.1f, -0.5f);
		}
		const FCellExposure Shown = AcSceneExposure::SettledCellExposure(EAcExposureZone::Dungeon, {}, {}, -0.5f);
		FPostProcessSettings Metered;
		AcSceneExposure::ApplyWorld(Metered, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f, 0.0f, 0.0f, Retail);
		TestNearlyEqual(TEXT("the shown capped bound is the metered one"), Metered.AutoExposureMaxBrightness, 5.6f + Shown.DarkenEV);
		TestNearlyEqual(TEXT("and the shown retail compensation"), Metered.AutoExposureBias, Shown.BiasEV);
	}
	const FCellExposure Wild = AcSceneExposure::SettledCellExposure(EAcExposureZone::Dungeon,
		std::numeric_limits<float>::quiet_NaN(), 9.0f);
	TestTrue(TEXT("a non-finite range inherits"), !Wild.bRoomRange && FMath::IsNearlyEqual(Wild.BrightenEV, 2.5f));
	TestNearlyEqual(TEXT("an out-of-range compensation clamps as the meter does"), Wild.BiasEV, 4.0f);
	// A building interior takes no room profile: the surface's compensation and the building's headroom.
	const FCellExposure Building = AcSceneExposure::SettledCellExposure(EAcExposureZone::Surface, 0.5f, 0.5f);
	TestTrue(TEXT("a building cell ignores a room profile"), !Building.bRoomRange && !Building.bRoomBias);
	FPostProcessSettings Interior;
	AcSceneExposure::ApplyWorld(Interior, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f, 0.0f,
		AcSceneExposure::StepBuildingLift(0.0f, true, 1.0f));
	TestNearlyEqual(TEXT("a building brightens by its own headroom"), Building.BrightenEV, 2.5f);
	TestNearlyEqual(TEXT("as metered"), Interior.AutoExposureMinBrightness, 5.6f - Building.BrightenEV);
	TestNearlyEqual(TEXT("and darkens as the outdoors"), Interior.AutoExposureMaxBrightness, 5.6f + Building.DarkenEV);
	TestNearlyEqual(TEXT("with the surface compensation"), Interior.AutoExposureBias, Building.BiasEV);
	BuildingRange.Variable->Set(-1.0f, ECVF_SetByConsole);
	TestNearlyEqual(TEXT("a building following the outdoors brightens by their range"),
		AcSceneExposure::SettledCellExposure(EAcExposureZone::Surface, {}, {}).BrightenEV, 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDaylightExposureTest,
	"Mattekar.Lighting.Exposure.DaylightBoost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDaylightExposureTest::RunTest(const FString&)
{
	FExposureTestCVar Boost(TEXT("ac.AutoExposureDaylightBoostEV"), 0.4f);
	FExposureTestCVar NightOffset(TEXT("ac.AutoExposureNightOffsetEV"), 0.0f);
	FExposureTestCVar Bias(TEXT("ac.AutoExposureBias"), -0.5f);
	FExposureTestCVar DungeonBias(TEXT("ac.DungeonAutoExposureBias"), -1.0f);
	TestNearlyEqual(TEXT("night has no daylight lift"), AcSceneExposure::TimeOfDayBias(-0.2f, 1.0f), 0.0f);
	TestNearlyEqual(TEXT("low morning sun retains baseline"), AcSceneExposure::TimeOfDayBias(0.5f, 0.0f), 0.0f);
	TestNearlyEqual(TEXT("high sun eases toward noon"), AcSceneExposure::TimeOfDayBias(0.75f, 0.0f), 0.2f);
	const float Noon = AcSceneExposure::TimeOfDayBias(1.0f, 0.0f);
	TestNearlyEqual(TEXT("noon reaches the dial value"), Noon, 0.4f);
	TestNearlyEqual(TEXT("invalid sun height leaves baseline"),
		AcSceneExposure::TimeOfDayBias(std::numeric_limits<float>::quiet_NaN(), 0.0f), 0.0f);
	FPostProcessSettings Settings;
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -5.6f, -0.25f, Noon);
	TestNearlyEqual(TEXT("daylight and storm offsets compose"), Settings.AutoExposureBias, -0.35f);
	AcSceneExposure::ApplyArrival(Settings, true, EAcExposureZone::Surface, -5.6f, -0.25f, Noon, 1.0f);
	TestNearlyEqual(TEXT("arrival retains daylight lift"), Settings.AutoExposureBias, 0.65f);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, Noon);
	TestNearlyEqual(TEXT("dungeon ignores daylight lift"), Settings.AutoExposureBias, -1.0f);
	AcSceneExposure::ApplyArrival(Settings, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, Noon, 1.0f);
	TestNearlyEqual(TEXT("dungeon arrival ignores daylight lift"), Settings.AutoExposureBias, 0.0f);
	AcSceneExposure::ApplyWorld(Settings, false, EAcExposureZone::Surface, -5.6f, -0.25f, Noon);
	TestNearlyEqual(TEXT("manual mode ignores daylight lift"), Settings.AutoExposureBias, -5.85f);
	AcSceneExposure::ApplyArrival(Settings, false, EAcExposureZone::Surface, -5.6f, -0.25f, Noon, 1.0f);
	TestNearlyEqual(TEXT("manual arrival ignores daylight lift"), Settings.AutoExposureBias, -4.85f);
	Boost.Variable->Set(0.0f, ECVF_SetByConsole);
	TestNearlyEqual(TEXT("zero disables the curve"), AcSceneExposure::TimeOfDayBias(1.0f, 0.0f), 0.0f);
	Boost.Variable->Set(8.0f, ECVF_SetByConsole);
	TestNearlyEqual(TEXT("boost retains tuning bound"), AcSceneExposure::TimeOfDayBias(1.0f, 0.0f), 2.0f);
	Boost.Variable->Set(std::numeric_limits<float>::quiet_NaN(), ECVF_SetByConsole);
	TestNearlyEqual(TEXT("invalid boost disables the curve"), AcSceneExposure::TimeOfDayBias(1.0f, 0.0f), 0.0f);
	Boost.Variable->Set(0.4f, ECVF_SetByConsole);
	NightOffset.Variable->Set(-1.5f, ECVF_SetByConsole);
	TestNearlyEqual(TEXT("night offset leaves noon unchanged"), AcSceneExposure::TimeOfDayBias(1.0f, 0.0f), Noon);
	TestNearlyEqual(TEXT("night offset fades through dusk"), AcSceneExposure::TimeOfDayBias(0.0f, 0.5f), -0.75f);
	const float Night = AcSceneExposure::TimeOfDayBias(0.0f, 1.0f);
	TestNearlyEqual(TEXT("full night reaches the offset"), Night, -1.5f);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Surface, -6.2f, -0.25f, Night);
	TestNearlyEqual(TEXT("night and weather offsets compose"), Settings.AutoExposureBias, -2.25f);
	AcSceneExposure::ApplyArrival(Settings, true, EAcExposureZone::Surface, -6.2f, -0.25f, Night, 1.0f);
	TestNearlyEqual(TEXT("arrival retains night offset"), Settings.AutoExposureBias, -1.25f);
	AcSceneExposure::ApplyWorld(Settings, true, EAcExposureZone::Dungeon, -6.2f, 0.0f, Night);
	TestNearlyEqual(TEXT("night offset leaves dungeon unchanged"), Settings.AutoExposureBias, -1.0f);
	AcSceneExposure::ApplyWorld(Settings, false, EAcExposureZone::Surface, -6.2f, 0.0f, Night);
	TestNearlyEqual(TEXT("night offset leaves manual unchanged"), Settings.AutoExposureBias, -6.2f);
	TestNearlyEqual(TEXT("invalid night blend leaves baseline"),
		AcSceneExposure::TimeOfDayBias(0.0f, std::numeric_limits<float>::quiet_NaN()), 0.0f);
	NightOffset.Variable->Set(-8.0f, ECVF_SetByConsole);
	TestNearlyEqual(TEXT("night offset retains tuning bound"), AcSceneExposure::TimeOfDayBias(0.0f, 1.0f), -4.0f);
	NightOffset.Variable->Set(std::numeric_limits<float>::quiet_NaN(), ECVF_SetByConsole);
	TestNearlyEqual(TEXT("invalid night offset falls back to the default"), AcSceneExposure::TimeOfDayBias(0.0f, 1.0f), -0.3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNightBloomTest,
	"Mattekar.Lighting.Exposure.NightBloom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNightBloomTest::RunTest(const FString&)
{
	using AcSceneExposure::NightBloom;
	const AcSceneExposure::FBloom Day = NightBloom(0.675f, 10.0f, 1.0f, 0.0f);
	TestNearlyEqual(TEXT("day keeps its intensity"), Day.Intensity, 0.675f);
	TestTrue(TEXT("day bloom is physically based"), Day.Threshold < 0.0f);
	const AcSceneExposure::FBloom Night = NightBloom(0.675f, 10.0f, 1.0f, 1.0f);
	TestNearlyEqual(TEXT("full night reaches the night intensity"), Night.Intensity, 10.0f);
	TestNearlyEqual(TEXT("full night uses the night threshold"), Night.Threshold, 1.0f);
	const AcSceneExposure::FBloom Before = NightBloom(0.675f, 10.0f, 1.0f, 0.2499f);
	const AcSceneExposure::FBloom After = NightBloom(0.675f, 10.0f, 1.0f, 0.2501f);
	TestTrue(TEXT("handover switches the threshold on"), Before.Threshold < 0.0f && After.Threshold == 1.0f);
	TestTrue(TEXT("no intensity step at the handover"),
		Before.Intensity < 0.01f && After.Intensity < 0.01f);
	TestTrue(TEXT("intensity never steps backwards past the handover"),
		NightBloom(0.675f, 10.0f, 1.0f, 0.5f).Intensity > After.Intensity);
	const AcSceneExposure::FBloom Physical = NightBloom(0.675f, 1.6f, -1.0f, 0.5f);
	TestNearlyEqual(TEXT("negative threshold keeps the plain blend"), Physical.Intensity, 1.1375f);
	TestTrue(TEXT("negative threshold stays physically based"), Physical.Threshold < 0.0f);
	TestNearlyEqual(TEXT("negative night intensity follows the day"),
		NightBloom(0.675f, -1.0f, 1.0f, 1.0f).Intensity, 0.675f);
	const AcSceneExposure::FBloom Invalid = NightBloom(0.675f, 10.0f, 1.0f, std::numeric_limits<float>::quiet_NaN());
	TestNearlyEqual(TEXT("invalid blend is day"), Invalid.Intensity, 0.675f);
	TestTrue(TEXT("invalid blend has no threshold"), Invalid.Threshold < 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNightShadowGradeTest,
	"Mattekar.Lighting.Exposure.NightShadowGrade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNightShadowGradeTest::RunTest(const FString&)
{
	FPostProcessSettings Day;
	AcSceneExposure::ApplyNightShadowGrade(Day, EAcExposureZone::Surface, 0.0f, 1.0f, 1.08f, 0.04f, 0.80f);
	TestNearlyEqual(TEXT("day shadow gamma stays neutral"), static_cast<float>(Day.ColorGammaShadows.X), 1.0f);
	TestNearlyEqual(TEXT("day local exposure shadow stays neutral"), Day.LocalExposureShadowContrastScale, 1.0f);

	FPostProcessSettings Night;
	AcSceneExposure::ApplyNightShadowGrade(Night, EAcExposureZone::Surface, 1.0f, 1.0f, 1.08f, 0.04f, 0.80f);
	TestTrue(TEXT("night enables shadow gamma override"), Night.bOverride_ColorGammaShadows != 0);
	TestNearlyEqual(TEXT("night shadow gamma reaches target"), static_cast<float>(Night.ColorGammaShadows.X), 1.08f);
	TestNearlyEqual(TEXT("night shadow max reaches target"), Night.ColorCorrectionShadowsMax, 0.04f);
	TestNearlyEqual(TEXT("night local exposure shadow reaches target"), Night.LocalExposureShadowContrastScale, 0.80f);

	FPostProcessSettings Dusk;
	AcSceneExposure::ApplyNightShadowGrade(Dusk, EAcExposureZone::Surface, 0.5f, 1.0f, 1.08f, 0.04f, 0.80f);
	TestNearlyEqual(TEXT("dusk blends shadow gamma halfway"), static_cast<float>(Dusk.ColorGammaShadows.X), 1.04f);
	TestNearlyEqual(TEXT("dusk blends local exposure shadow halfway"), Dusk.LocalExposureShadowContrastScale, 0.90f);

	FPostProcessSettings Building;
	AcSceneExposure::ApplyNightShadowGrade(Building, EAcExposureZone::Surface, 1.0f, 0.0f, 1.08f, 0.04f, 0.80f);
	TestNearlyEqual(TEXT("building interior ignores night shadow gamma"), static_cast<float>(Building.ColorGammaShadows.X), 1.0f);
	TestNearlyEqual(TEXT("building interior ignores night local exposure shadow"), Building.LocalExposureShadowContrastScale, 1.0f);

	FPostProcessSettings Dungeon;
	AcSceneExposure::ApplyNightShadowGrade(Dungeon, EAcExposureZone::Dungeon, 1.0f, 1.0f, 1.08f, 0.04f, 0.80f);
	TestNearlyEqual(TEXT("dungeon ignores night shadow gamma"), static_cast<float>(Dungeon.ColorGammaShadows.X), 1.0f);
	TestNearlyEqual(TEXT("dungeon ignores night local exposure shadow"), Dungeon.LocalExposureShadowContrastScale, 1.0f);

	// Outdoor/building weight snaps on the first frame and dungeons, and ramps across building doorways.
	TestNearlyEqual(TEXT("first frame outdoors snaps to 1"),
		AcSceneExposure::StepOutdoorShadowGradeWeight(-1.0f, EAcExposureZone::Surface, false, 0.016f, 1.5f), 1.0f);
	TestNearlyEqual(TEXT("first frame in building snaps to 0"),
		AcSceneExposure::StepOutdoorShadowGradeWeight(-1.0f, EAcExposureZone::Surface, true, 0.016f, 1.5f), 0.0f);
	TestNearlyEqual(TEXT("entering a building ramps halfway in half the blend time"),
		AcSceneExposure::StepOutdoorShadowGradeWeight(1.0f, EAcExposureZone::Surface, true, 0.75f, 1.5f), 0.5f);
	TestNearlyEqual(TEXT("leaving a building ramps back up"),
		AcSceneExposure::StepOutdoorShadowGradeWeight(0.0f, EAcExposureZone::Surface, false, 0.75f, 1.5f), 0.5f);
	const float DungeonWeight = AcSceneExposure::StepOutdoorShadowGradeWeight(
		1.0f, EAcExposureZone::Dungeon, false, 0.016f, 1.5f);
	TestTrue(TEXT("dungeon resets outdoor weight to snap sentinel"), DungeonWeight < 0.0f);
	TestNearlyEqual(TEXT("exiting a dungeon outdoors snaps immediately to 1"),
		AcSceneExposure::StepOutdoorShadowGradeWeight(DungeonWeight, EAcExposureZone::Surface, false, 0.016f, 1.5f), 1.0f);
	TestNearlyEqual(TEXT("exiting a dungeon into a building snaps immediately to 0"),
		AcSceneExposure::StepOutdoorShadowGradeWeight(DungeonWeight, EAcExposureZone::Surface, true, 0.016f, 1.5f), 0.0f);
	FPostProcessSettings SentinelGrade;
	AcSceneExposure::ApplyNightShadowGrade(SentinelGrade, EAcExposureZone::Surface, 1.0f, DungeonWeight, 1.08f, 0.04f, 0.80f);
	TestNearlyEqual(TEXT("negative sentinel weight applies neutral gamma"),
		static_cast<float>(SentinelGrade.ColorGammaShadows.X), 1.0f);
	TestNearlyEqual(TEXT("negative sentinel weight applies neutral local exposure"),
		SentinelGrade.LocalExposureShadowContrastScale, 1.0f);

	const float NaN = std::numeric_limits<float>::quiet_NaN();
	FPostProcessSettings Invalid;
	AcSceneExposure::ApplyNightShadowGrade(Invalid, EAcExposureZone::Surface, NaN, NaN, NaN, NaN, NaN);
	TestNearlyEqual(TEXT("invalid inputs fall back to neutral gamma"), static_cast<float>(Invalid.ColorGammaShadows.X), 1.0f);
	TestNearlyEqual(TEXT("invalid inputs fall back to neutral local exposure"), Invalid.LocalExposureShadowContrastScale, 1.0f);
	TestTrue(TEXT("invalid shadow max stays finite"), FMath::IsFinite(Invalid.ColorCorrectionShadowsMax));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonShadowGradeTest,
	"Mattekar.Lighting.Exposure.DungeonShadowGrade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonShadowGradeTest::RunTest(const FString&)
{
	FPostProcessSettings Moody;
	AcSceneExposure::ApplyDungeonShadowGrade(Moody, 1.0f, 0.09f, 1.0f);
	TestTrue(TEXT("Moody enables shadow gamma override"), Moody.bOverride_ColorGammaShadows != 0);
	TestNearlyEqual(TEXT("Moody shadow gamma stays neutral"), static_cast<float>(Moody.ColorGammaShadows.X), 1.0f);
	TestNearlyEqual(TEXT("Moody shadow max stays neutral"), Moody.ColorCorrectionShadowsMax, 0.09f);
	TestNearlyEqual(TEXT("Moody local exposure shadow stays neutral"), Moody.LocalExposureShadowContrastScale, 1.0f);

	FPostProcessSettings Bright;
	AcSceneExposure::ApplyDungeonShadowGrade(Bright, 1.08f, 0.08f, 0.80f);
	TestNearlyEqual(TEXT("Bright shadow gamma reaches target"), static_cast<float>(Bright.ColorGammaShadows.X), 1.08f);
	TestNearlyEqual(TEXT("Bright shadow max reaches target"), Bright.ColorCorrectionShadowsMax, 0.08f);
	TestNearlyEqual(TEXT("Bright local exposure shadow reaches target"), Bright.LocalExposureShadowContrastScale, 0.80f);

	FPostProcessSettings Clamped;
	AcSceneExposure::ApplyDungeonShadowGrade(Clamped, 9.0f, 0.0f, 0.01f);
	TestNearlyEqual(TEXT("gamma clamps to upper bound"), static_cast<float>(Clamped.ColorGammaShadows.X), 4.0f);
	TestNearlyEqual(TEXT("shadow max clamps to lower bound"), Clamped.ColorCorrectionShadowsMax, 0.005f);
	TestNearlyEqual(TEXT("local exposure clamps to lower bound"), Clamped.LocalExposureShadowContrastScale, 0.1f);

	const float NaN = std::numeric_limits<float>::quiet_NaN();
	FPostProcessSettings Invalid;
	AcSceneExposure::ApplyDungeonShadowGrade(Invalid, NaN, NaN, NaN);
	TestNearlyEqual(TEXT("invalid inputs fall back to neutral gamma"), static_cast<float>(Invalid.ColorGammaShadows.X), 1.0f);
	TestNearlyEqual(TEXT("invalid inputs fall back to neutral shadow max"), Invalid.ColorCorrectionShadowsMax, 0.09f);
	TestNearlyEqual(TEXT("invalid inputs fall back to neutral local exposure"), Invalid.LocalExposureShadowContrastScale, 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAutoExposureSettingsTest,
	"Mattekar.Settings.AutoExposure.TransactionAndPersistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAutoExposureSettingsTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestTrue(TEXT("default is enabled"), Settings->GetAutoExposureEnabled());
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().bAutoExposureEnabled = false;
	Model->RefreshDirty();
	TestTrue(TEXT("toggle marks draft dirty"), Model->IsDirty());
	Model->RestoreDraft();
	TestTrue(TEXT("cancel restores committed preference"), Model->GetDraft().bAutoExposureEnabled);
	Model->EditDraft().bAutoExposureEnabled = false;
	Model->GetDraft().ApplyTo(*Settings);
	TestFalse(TEXT("apply reaches the runtime preference"), Settings->GetAutoExposureEnabled());
	Settings->ApplyNamedPresentationProfile(EMattekarPresentationProfile::Classic);
	TestFalse(TEXT("presentation profile does not overwrite the preference"), Settings->GetAutoExposureEnabled());

	// Use the same UObject config serialization as CommitCurrentPair, in an isolated
	// temporary cache. Neither the player's settings nor their files are modified.
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("AutoExposureTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestFalse(TEXT("disabled preference round-trips"), Settings->GetAutoExposureEnabled());
	Settings->ResetPlayerFacingDefaults();
	Cache.SetFile(Filename, &Empty);
	Settings->LoadConfig(Load);
	TestTrue(TEXT("older config without the key uses the enabled default"), Settings->GetAutoExposureEnabled());
	Model->SetDefaultsDraft();
	TestTrue(TEXT("Reset to defaults enables adaptation"), Model->GetDraft().bAutoExposureEnabled);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectBlindMeterTest,
	"Mattekar.Lighting.Exposure.DungeonMeterIgnoresEffects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectBlindMeterTest::RunTest(const FString&)
{
	IConsoleVariable* IgnoreMaterials = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AutoExposure.IgnoreMaterials"));
	if (!TestNotNull(TEXT("the engine's illuminance metering cvar exists"), IgnoreMaterials))
	{
		return false;
	}
	// A value typed at the console would win over the hold; set it aside for the test.
	const bool bHadConsoleLayer = (IgnoreMaterials->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	const FString ConsoleValue = IgnoreMaterials->GetString();
	if (bHadConsoleLayer)
	{
		IgnoreMaterials->Unset(ECVF_SetByConsole);
	}
	// Two stand-in owners, as two PIE worlds' lighting controllers would be; only their addresses matter.
	const UObject& WorldA = *GetTransientPackage();
	const UObject& WorldB = *UObject::StaticClass();
	AcSceneExposure::ApplyEffectBlindMeter(WorldA, EAcExposureZone::Surface);
	AcSceneExposure::ApplyEffectBlindMeter(WorldB, EAcExposureZone::Surface);
	const bool bBefore = IgnoreMaterials->GetBool();
	const int32 BeforeSetBy = IgnoreMaterials->GetFlags() & ECVF_SetByMask;

	AcSceneExposure::ApplyEffectBlindMeter(WorldA, EAcExposureZone::Dungeon);
	TestTrue(TEXT("a dungeon meters the opaque lighting, not the effects"), IgnoreMaterials->GetBool());
	AcSceneExposure::ApplyEffectBlindMeter(WorldA, EAcExposureZone::Surface);
	TestEqual(TEXT("the surface gets the engine's metering back"), IgnoreMaterials->GetBool(), bBefore);
	TestEqual(TEXT("the release restores the priority, not just the value"),
		IgnoreMaterials->GetFlags() & ECVF_SetByMask, BeforeSetBy);

	AcSceneExposure::ApplyEffectBlindMeter(WorldA, EAcExposureZone::Dungeon);
	AcSceneExposure::ApplyEffectBlindMeter(WorldB, EAcExposureZone::Dungeon);
	AcSceneExposure::ApplyEffectBlindMeter(WorldA, EAcExposureZone::Surface);
	TestTrue(TEXT("one world leaving its dungeon leaves another world's hold"), IgnoreMaterials->GetBool());
	AcSceneExposure::ApplyEffectBlindMeter(WorldB, EAcExposureZone::Surface);
	TestEqual(TEXT("the last world leaving gives the cvar back"), IgnoreMaterials->GetBool(), bBefore);

	if (bHadConsoleLayer)
	{
		IgnoreMaterials->Set(*ConsoleValue, ECVF_SetByConsole);
	}
	return true;
}

#endif
