#include "AcCharacterSceneDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcCharacterLookDomain.h"
#include "AcCharacterSceneClearing.h"
#include "AcCharacterSceneFigure.h"
#include "AcCharacterSceneFraming.h"
#include "AcCharacterSceneGestures.h"
#include "AcCharacterSceneGrounds.h"
#include "AcCharacterSceneLights.h"
#include "AcCharacterScenePipelines.h"
#include "AcCharacterScenePlaces.h"
#include "AcCharacterSceneSpots.h"
#include "AcCharacterSceneWorldLights.h"
#include "AcCharacterScreenPresence.h"
#include "AcCharacterScreenStyle.h"
#include "AcFarTerrainDomain.h"
#include "AcFrameContext.h"
#include "AcGroundWindow.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLastPlayedLook.h"
#include "AcLobbyStore.h"
#include "AcRegionalScenery.h"
#include "AcUiPresentation.h"
#include "AcUploadedMeshComponent.h"
#include "AcUpscalerPolicy.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Set.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"
#include "Util/AcPlacePipelines.h"

static const TCHAR* const LampShadowNames[] = {
	TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"),
	TEXT("r.Shadow.Virtual.SMRT.SamplesPerRayLocal"),
	TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"),
};

static TArray<FString> ReadLampShadows()
{
	TArray<FString> Values;
	for (const TCHAR* Name : LampShadowNames)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		Values.Add(Variable ? FString::Printf(TEXT("%s by %u"), *Variable->GetString(),
			static_cast<uint32>(Variable->GetFlags() & ECVF_SetByMask)) : FString());
	}
	return Values;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneFeetOnPavingTest,
	"Mattekar.UI.PreWorld.CharacterScene.FeetStandOnThePaving",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneFeetOnPavingTest::RunTest(const FString&)
{
	// The left sole is thinner than the right one.
	const FVector Soles[] = {FVector(-15.0, 0.0, 501.0), FVector(-15.0, 20.0, 501.0), FVector(15.0, 0.0, 502.5), FVector(15.0, 20.0, 502.5)};
	const auto Lay = [](double Left, double Right)
	{
		return [Left, Right](const FVector& Point, double& OutTop)
		{
			OutTop = Point.X < 0.0 ? Left : Right;
			return true;
		};
	};
	TestEqual(TEXT("off the road it stands on the ground"),
		AcCharacterSceneSpots::FindRiseUnder(Soles, [](const FVector&, double&) { return false; }), 0.0);
	TestEqual(TEXT("on level stones the lower sole rests half a centimetre in them"),
		AcCharacterSceneSpots::FindRiseUnder(Soles, Lay(504.0, 504.0)), 2.5);
	TestEqual(TEXT("a higher stone under the other foot carries that one"),
		AcCharacterSceneSpots::FindRiseUnder(Soles, Lay(502.0, 505.0)), 2.0);
	TestEqual(TEXT("one stone under a toe is enough"), AcCharacterSceneSpots::FindRiseUnder(Soles, [](const FVector& Point, double& OutTop)
		{
			OutTop = 505.0;
			return Point.X < 0.0 && Point.Y > 10.0;
		}), 3.5);
	TestEqual(TEXT("stones that hide next to nothing of it do not lift it"), AcCharacterSceneSpots::FindRiseUnder(Soles, Lay(501.4, 501.4)), 0.0);
	TestEqual(TEXT("stones below the soles do not pull it down"), AcCharacterSceneSpots::FindRiseUnder(Soles, Lay(500.5, 500.5)), 0.0);
	return true;
}

// #10206: side-on with a bow both feet are on one side of the body, and each still has its own shadow.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneFeetApartTest,
	"Mattekar.UI.PreWorld.CharacterScene.FeetAreToldApartInAnyStance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneFeetApartTest::RunTest(const FString&)
{
	// A person's hips, then each leg's ankle and toe.
	const FVector AtRest[] = {FVector(0.0, 0.0, 95.0), FVector(-8.0, 8.0, 9.0), FVector(-9.0, -3.0, 2.0),
		FVector(8.0, 8.0, 9.0), FVector(9.0, -3.0, 2.0)};
	const FAcCharacterSceneFeet AtEase = AcCharacterSceneSpots::FindFeet(AtRest, AtRest);
	TestEqual(TEXT("at ease the left foot"), AtEase.Left, FVector(-8.5, 2.5, 5.5));
	TestEqual(TEXT("and the right one"), AtEase.Right, FVector(8.5, 2.5, 5.5));
	TestEqual(TEXT("and the middle of both"), AtEase.Middle, FVector(0.0, 2.5, 5.5));
	const FVector SideOn[] = {FVector(0.0, 0.0, 90.0), FVector(4.0, -30.0, 8.0), FVector(-6.0, -34.0, 2.0),
		FVector(6.0, 28.0, 8.0), FVector(-4.0, 32.0, 2.0)};
	const FAcCharacterSceneFeet Drawn = AcCharacterSceneSpots::FindFeet(SideOn, AtRest);
	TestEqual(TEXT("side-on the left foot"), Drawn.Left, FVector(-1.0, -32.0, 5.0));
	TestEqual(TEXT("and the right one"), Drawn.Right, FVector(1.0, 30.0, 5.0));
	const FVector OneRaised[] = {FVector(0.0, 0.0, 90.0), FVector(-8.0, 8.0, 40.0), FVector(-9.0, -3.0, 33.0),
		FVector(8.0, 8.0, 9.0), FVector(9.0, -3.0, 2.0)};
	TestEqual(TEXT("a raised foot does not count"), AcCharacterSceneSpots::FindFeet(OneRaised, AtRest).Middle, AtEase.Right);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneExitTest,
	"Mattekar.UI.PreWorld.CharacterScene.EveryExitRestores",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneExitTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture;
	UAcBridgeSubsystem* Bridge = NewObject<UAcBridgeSubsystem>(Fixture.World);
	const TArray<FString> Before = ReadLampShadows();
	const auto Draw = [this, &Fixture, &Before](UAcCharacterSceneDomain& Scene)
	{
		FAcFrameContextV2 Session;
		Session.World = Fixture.World;
		bool bReleased = false;
		Scene.Show(1);
		const FAcFrameContextV2* Frame = Scene.BeginFrame(Session, bReleased);
		TestTrue(TEXT("a shown scene has a frame of its own"), Frame && Frame->bCharacterScene && Scene.GetFrame());
		TestTrue(TEXT("and its small ground window"), AcGroundWindow::IsScene());
		TestTrue(TEXT("and its lamp shadows"), ReadLampShadows() != Before);
		TestTrue(TEXT("and no generated frames"), AcUpscalerPolicy::IsFrameGenerationSuspendedForTests());
	};
	const auto Check = [this, &Before](const TCHAR* Exit, const UAcCharacterSceneDomain& Scene)
	{
		TestTrue(FString::Printf(TEXT("%s: the lamp shadows are as they were"), Exit), ReadLampShadows() == Before);
		TestFalse(FString::Printf(TEXT("%s: the ground window is the player's"), Exit), AcGroundWindow::IsScene());
		TestNull(FString::Printf(TEXT("%s: no frame is left"), Exit), Scene.GetFrame());
		TestFalse(FString::Printf(TEXT("%s: frame generation is the player's"), Exit), AcUpscalerPolicy::IsFrameGenerationSuspendedForTests());
	};
	const auto Tick = [&Fixture](UAcCharacterSceneDomain& Scene, bool bInWorld)
	{
		FAcFrameContextV2 Session;
		Session.World = Fixture.World;
		Session.bInWorld = bInWorld;
		bool bReleased = false;
		return !Scene.BeginFrame(Session, bReleased) && bReleased;
	};
	ON_SCOPE_EXIT
	{
		AcGroundWindow::ClearScene();
	};

	UAcCharacterSceneDomain* Scene = NewObject<UAcCharacterSceneDomain>(Bridge);
	Scene->Initialize(*Bridge);
	Draw(*Scene);
	TestTrue(TEXT("entering the world ends the scene"), Tick(*Scene, true));
	Check(TEXT("enter world"), *Scene);

	// Off, a log out to the server list, another account's list and Original View all hide it.
	Draw(*Scene);
	Scene->Hide();
	TestTrue(TEXT("hiding ends the scene on the next frame"), Tick(*Scene, false));
	Check(TEXT("hidden"), *Scene);

	Draw(*Scene);
	FAcFrameContextV2 Waiting;
	Waiting.World = Fixture.World;
	{
		FAcConsoleVariableOverride Switch;
		ON_SCOPE_EXIT { Switch.Restore(); };
		Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
		Scene->TickDomain(Waiting, 0.0f);
	}
	TestTrue(TEXT("other pipelines wait for the place"), FAcOtherPipelinesHold::IsHeld());
	Scene->OnBridgeLost();
	TestFalse(TEXT("lost connection: they no longer do"), FAcOtherPipelinesHold::IsHeld());
	Check(TEXT("lost connection"), *Scene);

	Draw(*Scene);
	Scene->Deinitialize();
	Check(TEXT("play ended"), *Scene);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneShowLookTest,
	"Mattekar.UI.PreWorld.CharacterScene.CreateStandsInItsHeritage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneShowLookTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture;
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT
	{
		Switch.Restore();
		AcGroundWindow::ClearScene();
	};
	UAcCharacterSceneDomain* Scene = NewObject<UAcCharacterSceneDomain>(NewObject<UAcBridgeSubsystem>(Fixture.World));
	Scene->Initialize(*Scene->GetTypedOuter<UAcBridgeSubsystem>());
	FAcFrameContextV2 Session;
	Session.World = Fixture.World;
	bool bReleased = false;

	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	Scene->ShowLook(2, 1, FAcComposedLook(), FAcCharacterSceneStance());
	TestNull(TEXT("switched off, create asks for nothing"), Scene->BeginFrame(Session, bReleased));

	Switch.Restore();
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	Scene->ShowLook(2, 1, FAcComposedLook(), FAcCharacterSceneStance());
	const FAcFrameContextV2* Frame = Scene->BeginFrame(Session, bReleased);
	TestTrue(TEXT("switched on, the town asked for is drawn"),
		Frame && Frame->PresentationFrame().PlayerLandblock == AcCharacterSceneSpots::Find(2).Landblock);
	Scene->Deinitialize();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneUnknownTest,
	"Mattekar.UI.PreWorld.CharacterScene.UnknownStandsCloaked",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneUnknownTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture;
	UAcBridgeSubsystem* Bridge = NewObject<UAcBridgeSubsystem>(Fixture.World);
	UAcCharacterSceneFigure* Figure = NewObject<UAcCharacterSceneFigure>(Bridge);
	const FTransform Place(FRotator(0.0, 40.0, 0.0), FVector(100.0, 200.0, 300.0));
	const auto Stand = [&Fixture, Bridge, Figure, &Place](TOptional<FAcComposedLook> Look, int64 Key)
	{
		Figure->SetLook(MoveTemp(Look), FAcCharacterSceneStance(), Key);
		// It waits for its pipelines, and no longer than any figure.
		const double Until = FPlatformTime::Seconds() + 20.0;
		do
		{
			Figure->Update(*Fixture.World, *Bridge, Place, FVector::ZeroVector, 0.0, false, true);
			FPlatformProcess::Sleep(0.005f);
		} while (!Figure->IsWhole() && FPlatformTime::Seconds() < Until);
	};
	const auto FindActors = [Figure]
	{
		TArray<const AActor*> Actors;
		Figure->AppendActors(Actors);
		return Actors;
	};
	FAcComposedLook Unknown;
	Unknown.bUnknown = true;
	Stand(Unknown, 5);
	const TArray<const AActor*> Standing = FindActors();
	if (!TestTrue(TEXT("with none of the game's bodies loaded it stands"), Figure->IsShown() && Standing.Num() == 1))
	{
		return false;
	}
	const UStaticMeshComponent* Cloak = Standing[0]->FindComponentByClass<UStaticMeshComponent>();
	TestTrue(TEXT("in view"), !Standing[0]->IsHidden() && Standing[0]->GetActorLocation().Equals(Place.GetLocation()));
	const FBox Box = Cloak && Cloak->GetStaticMesh() ? Cloak->GetStaticMesh()->GetBoundingBox() : FBox(ForceInit);
	TestTrue(TEXT("on the ground, taller than a human and no giant"),
		FMath::IsNearlyZero(Box.Min.Z, 0.1) && Box.Max.Z > 185.0 && Box.Max.Z < 210.0);
	const UMaterialInterface* Solid = Cloak ? Cloak->GetMaterial(0) : nullptr;
	TestTrue(TEXT("solid, so that no fire behind it draws over it"), Solid && !IsTranslucentBlendMode(*Solid));
	Figure->SetCustomDepth(false);
	TestTrue(TEXT("its light edge does not go with the veil"), Cloak && Cloak->bRenderCustomDepth);

	Stand(Unknown, 6);
	int32 Seen = 0;
	for (const AActor* Actor : FindActors())
	{
		Seen += Actor->IsHidden() ? 0 : 1;
	}
	TestEqual(TEXT("another unknown one takes its place alone"), Seen, 1);
	Stand(TOptional<FAcComposedLook>(), 0);
	TestFalse(TEXT("it leaves"), Figure->IsShown());
	for (const AActor* Actor : FindActors())
	{
		TestTrue(TEXT("and nothing of it stays in view"), Actor->IsHidden());
	}
	Figure->Clear();
	TestEqual(TEXT("nor anywhere, once the scene ends"), FindActors().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneMeteringTest,
	"Mattekar.UI.PreWorld.CharacterScene.DarkSkinTakesMoreLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneMeteringTest::RunTest(const FString&)
{
	const auto Meter = [](uint32 Skin, uint32 Clothes, float CloseUp = 0.0f)
	{
		FAcComposedLook Look;
		AcPalette& Palette = Look.Body.Palettes.AddZeroed_GetRef();
		Palette.num_colors = AC_PALETTE_MAX_COLORS;
		for (uint32 Index = 0; Index < Palette.num_colors; ++Index)
		{
			Palette.colors[Index] = Index < 192u ? Skin : Clothes;
		}
		return UAcCharacterSceneLights::MeterFigure(Look, CloseUp);
	};
	const float Pale = Meter(0xFFE0C8B0u, 0xFF000000u);
	const float Dark = Meter(0xFF503828u, 0xFF000000u);
	TestTrue(TEXT("dark skin takes more light than pale"), Dark > 1.0f && Pale < 1.0f);
	TestEqual(TEXT("clothes do not count"), Meter(0xFF503828u, 0xFFFFFFFFu), Dark);
	TestTrue(TEXT("up close only pale skin takes less"), Meter(0xFFE0C8B0u, 0u, 1.0f) < 1.0f);
	TestEqual(TEXT("up close dark skin takes the plain light"), Meter(0xFF503828u, 0u, 1.0f), 1.0f);
	TestTrue(TEXT("black skin has a most"), Meter(0xFF000000u, 0u) < 3.0f);
	TestEqual(TEXT("a body without a palette takes the plain light"), UAcCharacterSceneLights::MeterFigure(FAcComposedLook(), 0.0f), 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneNearestTest,
	"Mattekar.UI.PreWorld.CharacterScene.PlacesNearestFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneNearestTest::RunTest(const FString&)
{
	const TArray<uint32> Near = AcCharacterSceneSpots::ListNearest(7, false);
	TestEqual(TEXT("every heritage has its place"), Near.Num(), 13);
	for (const uint32 Heritage : Near)
	{
		TestEqual(FString::Printf(TEXT("heritage %u's own"), Heritage), AcCharacterSceneSpots::Find(Heritage).Heritage, Heritage);
	}
	TestTrue(TEXT("the chosen one, then the next down, then the one above"), Near[0] == 7u && Near[1] == 8u && Near[2] == 6u);
	const TArray<uint32> Towns = AcCharacterSceneSpots::ListNearest(9, true);
	TestTrue(TEXT("with a town to choose, the towns come next"), Towns[0] == 9u && Towns[1] == 4u && Towns[4] == 1u && Towns[5] == 10u);
	TestTrue(TEXT("a starting town is its people's place"), AcCharacterSceneSpots::FindTown(TEXT("Yaraq")) == 2u &&
		AcCharacterSceneSpots::FindTown(TEXT("Sanamar")) == 4u);
	TestEqual(TEXT("a town with no place of its own"), AcCharacterSceneSpots::FindTown(TEXT("Rithwic")), 0u);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterScreenPresenceTest,
	"Mattekar.UI.PreWorld.CharacterScene.ScreensChangeOverWithNoFlash",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterScreenPresenceTest::RunTest(const FString&)
{
	static constexpr float Frame = 1.0f / 60.0f;
	FAcCharacterScreenPresence Select;
	FAcCharacterScreenPresence Create;
	Select.Show(true, false);
	Select.Tick(0.1f);
	TestTrue(TEXT("a screen with nobody to wait for comes at once, its shade with it"),
		Select.GetInterfaceShare() > 0.0f && Select.GetShadeShare() == Select.GetInterfaceShare());
	Select.Tick(1.0f);

	Select.SetLeaving(true);
	Select.Tick(1.0f);
	TestTrue(TEXT("a slow frame leaves some of the way out to see"), Select.GetInterfaceShare() > 0.5f && !Select.HasLeft());
	for (int32 Tick = 0; Tick < 10; ++Tick)
	{
		Select.Tick(Frame);
	}
	TestTrue(TEXT("the interface leaves"), Select.HasLeft() && Select.GetInterfaceShare() == 0.0f);
	TestEqual(TEXT("and the shade stays"), Select.GetShadeShare(), 1.0f);

	// The light the two shades let through at the foot of the view.
	const auto Through = [&Select, &Create]()
	{
		return (1.0f - 0.88f * Select.GetShadeShare()) * (1.0f - 0.7f * Create.GetShadeShare());
	};
	Select.Show(false, true);
	Create.Show(true, true);
	Create.SetHeld(true);
	float Before = Through();
	bool bNoFlash = true;
	for (int32 Tick = 0; Tick < 40; ++Tick)
	{
		Select.Tick(Frame);
		Create.Tick(Frame);
		const float Now = Through();
		bNoFlash &= FMath::Abs(Now - Before) < 0.03f && Now > 0.1f && Now < 0.3f + UE_KINDA_SMALL_NUMBER;
		Before = Now;
	}
	TestTrue(TEXT("one shade becomes the other smoothly, never lighter than the lighter one"), bNoFlash);
	TestTrue(TEXT("which ends alone"), Select.GetShadeShare() == 0.0f && Create.GetShadeShare() == 1.0f);
	TestTrue(TEXT("the new interface waits for the figure before it"), Create.GetInterfaceShare() == 0.0f && Create.IsWaiting());
	Create.Tick(0.4f);
	Create.Tick(0.1f);
	TestTrue(TEXT("but never for long"), Create.GetInterfaceShare() > 0.0f && !Create.IsWaiting());

	Create.Show(false, true);
	Create.Tick(0.1f);
	const float Partly = Create.GetShadeShare();
	Create.Show(true, true);
	TestTrue(TEXT("turned back midway, the shade goes on from where it is"), FMath::IsNearlyEqual(Create.GetShadeShare(), Partly, UE_KINDA_SMALL_NUMBER));
	Create.Show(false, false);
	TestEqual(TEXT("with no scene behind them a screen goes at once"), Create.GetShadeShare(), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterScreenWordsTest,
	"Mattekar.UI.PreWorld.CharacterScene.PassagesReadTidily",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterScreenWordsTest::RunTest(const FString&)
{
	const auto Tidy = [](const TCHAR* Passage) { return AcCharacterScreenStyle::TidyWords(Passage); };
	TestEqual(TEXT("a people's name reads as one"), Tidy(TEXT("The SHO are a people.")), FString(TEXT("The Sho are a people.")));
	TestEqual(TEXT("with its apostrophe"), Tidy(TEXT("the GHARU'NDIM are")), FString(TEXT("the Gharu'ndim are")));
	TestEqual(TEXT("one space after a sentence, and paragraphs kept"), Tidy(TEXT("GEAR KNIGHTS.  While\n\nThe")),
		FString(TEXT("Gear Knights. While\n\nThe")));
	TestEqual(TEXT("a king's numeral stays"), Tidy(TEXT("King Varicci II, XIII XP, MCM")),
		FString(TEXT("King Varicci II, XIII XP, MCM")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneFieldBehindTest,
	"Mattekar.UI.PreWorld.CharacterScene.SnowFallsBehindTheFigure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneFieldBehindTest::RunTest(const FString&)
{
	const FVector Figure(1200.0, -300.0, 80.0);
	for (const double Yaw : {0.0, 45.0, 109.5, 193.0, -87.0})
	{
		const FVector Middle = AcCharacterSceneSpots::FindFieldBehind(Figure, Yaw, 2600.0);
		double Nearest = TNumericLimits<double>::Max();
		for (const FVector& Corner : {FVector(1.0, 1.0, 0.0), FVector(1.0, -1.0, 0.0), FVector(-1.0, 1.0, 0.0), FVector(-1.0, -1.0, 0.0)})
		{
			Nearest = FMath::Min(Nearest, (Middle + Corner * 2600.0 - Figure) | FRotator(0.0, Yaw, 0.0).Vector());
		}
		TestTrue(FString::Printf(TEXT("yaw %.0f: the nearest flake is behind the figure (%.0f cm)"), Yaw, Nearest),
			Nearest > 200.0 && Nearest < 600.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneGestureTest,
	"Mattekar.UI.PreWorld.CharacterScene.GesturesComeAndGoSoftly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneGestureTest::RunTest(const FString&)
{
	for (const double Length : {0.2, 1.0, 5.0})
	{
		TestEqual(TEXT("nothing of it at the start"), FAcCharacterSceneGestures::FindWeight(0.0, Length), 0.0f);
		TestEqual(TEXT("all of it in the middle"), FAcCharacterSceneGestures::FindWeight(0.5 * Length, Length), 1.0f);
		TestEqual(TEXT("nothing at the end"), FAcCharacterSceneGestures::FindWeight(Length, Length), 0.0f);
		TestEqual(TEXT("nor after it"), FAcCharacterSceneGestures::FindWeight(Length + 1.0, Length), 0.0f);
	}
	TestEqual(TEXT("one without a length never shows"), FAcCharacterSceneGestures::FindWeight(0.0, 0.0), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneStanceTest,
	"Mattekar.UI.PreWorld.CharacterScene.StancesChangeAtEase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneStanceTest::RunTest(const FString&)
{
	constexpr uint32 Bow = 0x800000E8u;
	constexpr uint32 Sword = 0x8000003Eu;
	constexpr double Length = 1.0;
	FAcStanceWay Way;
	Way.Go(0u, Length, 0.25);
	TestEqual(TEXT("nothing asked for: at ease"), Way.Style, 0u);
	Way.Go(Bow, Length, 0.75);
	TestTrue(TEXT("on its way to the bow"), Way.Style == Bow && Way.Seconds == 0.75);
	Way.Go(Sword, Length, 0.25);
	TestTrue(TEXT("another is asked for: back the way it came"), Way.Style == Bow && Way.Seconds == 0.5);
	Way.Go(Bow, Length, 0.25);
	TestTrue(TEXT("the first again: on from where it is"), Way.Style == Bow && Way.Seconds == 0.75);
	Way.Go(Bow, Length, 5.0);
	TestEqual(TEXT("no further than the stand"), Way.Seconds, Length);
	Way.Go(Sword, Length, 5.0);
	TestTrue(TEXT("at ease before it takes up another"), Way.Style == 0u && Way.Seconds == 0.0);
	Way.Go(Sword, Length, 0.25);
	TestTrue(TEXT("then that one, from its start"), Way.Style == Sword && Way.Seconds == 0.25);

	Way = FAcStanceWay();
	const auto Ask = [&Way, Length](uint32 Wanted, uint32 Goal)
	{
		Way.Ask(Wanted, Goal, Length);
		return Way.bHurries;
	};
	TestFalse(TEXT("taken up at its own pace"), Ask(Bow, Bow));
	Way.Go(Bow, Length, Length);
	TestFalse(TEXT("put down at its own pace"), Ask(0u, Sword));
	Way.Go(0u, Length, 0.25);
	TestFalse(TEXT("still, while nothing else is asked for"), Ask(0u, Sword));
	TestTrue(TEXT("another pick on the way out: hurry"), Ask(0u, Bow));
	Way.Go(0u, Length, Length);
	TestFalse(TEXT("the last pick at its own pace again"), Ask(Bow, Bow));
	Way.Go(Bow, Length, 0.5);
	TestTrue(TEXT("another pick on the way in: hurry back"), Ask(0u, Sword));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneWindowTest,
	"Mattekar.UI.PreWorld.CharacterScene.NextTownStreamsToo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneWindowTest::RunTest(const FString&)
{
	ON_SCOPE_EXIT
	{
		AcGroundWindow::ClearScene();
	};
	const auto Visit = [](uint32 Center)
	{
		TSet<uint32> Blocks;
		AcGroundWindow::ForEachLandblock(Center, [&Blocks](uint32 Block, int32) { Blocks.Add(Block); });
		return Blocks;
	};
	const uint32 Holtburg = AcCharacterSceneSpots::Find(1).Landblock;
	const uint32 Yaraq = AcCharacterSceneSpots::Find(2).Landblock;
	TestEqual(TEXT("a heritage with no place of its own stands in Holtburg"),
		static_cast<uint32>(AcCharacterSceneSpots::Find(99).Landblock), Holtburg);
	using FPlace = AcGroundWindow::FScenePlace;
	AcGroundWindow::SetScene(1, {FPlace{Holtburg}});
	TestEqual(TEXT("one town: its own window"), Visit(Holtburg).Num(), 9);
	TestFalse(TEXT("the next town's grass is not wanted yet"), AcGroundWindow::IsNear(Yaraq, Holtburg, 2));
	const uint32 Revision = AcGroundWindow::GetSceneRevision();
	AcGroundWindow::SetScene(1, {FPlace{Holtburg}, FPlace{Yaraq}});
	TestTrue(TEXT("both towns keep their grass"),
		AcGroundWindow::IsNear(Holtburg, Holtburg, 2) && AcGroundWindow::IsNear(Yaraq + 2, Holtburg, 2));
	TestEqual(TEXT("a road is as far as its nearest town"), AcGroundWindow::DistanceTo(Yaraq + 2, Holtburg), 2);
	TestFalse(TEXT("within reach only"), AcGroundWindow::IsNear(Yaraq + 3, Holtburg, 2));
	const TSet<uint32> Both = Visit(Holtburg);
	TestEqual(TEXT("a switch: both windows"), Both.Num(), 18);
	TestTrue(TEXT("the next town's middle is in it"), Both.Contains(Yaraq));
	TestTrue(TEXT("and the streamer looks again"), AcGroundWindow::GetSceneRevision() != Revision);
	return true;
}

// A wide place of a scene beside a narrow one: far terrain that ends inside the wide window still goes on past the
// narrow one, and a radius asked for goes for every place, its ground prepared ahead too.
static bool CheckPlacesOfTwoWidths(FAutomationTestBase& Test)
{
	IConsoleVariable* FarRadius = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.FarTerrainRadius"));
	IConsoleVariable* AskedRadius = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.CharacterScene.Radius"));
	if (!Test.TestNotNull(TEXT("the far radius setting"), FarRadius) || !Test.TestNotNull(TEXT("the scene radius setting"), AskedRadius))
	{
		return false;
	}
	const int32 SavedFar = FarRadius->GetInt();
	const int32 SavedAsked = AskedRadius->GetInt();
	ON_SCOPE_EXIT
	{
		FarRadius->Set(SavedFar, ECVF_SetByCode);
		AskedRadius->Set(SavedAsked, ECVF_SetByCode);
	};
	FAcCharacterSceneGrounds::FPlanInput Plan;
	Plan.SceneRadius = 5;
	const TArray<const FAcCharacterSceneSpot*> Wanted = {&AcCharacterSceneSpots::Find(5)};
	Plan.WantedPlaces = Wanted;
	FarRadius->Set(3, ECVF_SetByCode);
	AskedRadius->Set(-1, ECVF_SetByCode);
	Test.TestTrue(TEXT("the narrow place has far terrain"), AcGroundWindow::HasFarGround());
	Test.TestEqual(TEXT("ground is prepared as far as its place needs"), FAcCharacterSceneGrounds::PlanAreas(Plan)[0].Radius, 1);
	AskedRadius->Set(5, ECVF_SetByCode);
	Test.TestFalse(TEXT("none past two wide ones"), AcGroundWindow::HasFarGround());
	Test.TestEqual(TEXT("or as far as is asked for"), FAcCharacterSceneGrounds::PlanAreas(Plan)[0].Radius, 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneViewTest,
	"Mattekar.UI.PreWorld.CharacterScene.OnlyWhatTheCameraSees",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneViewTest::RunTest(const FString&)
{
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcGroundWindow::ClearScene();
		AcUiPresentation::SetTextScaleOverride(PriorScale);
	};
	AcGroundWindow::ClearScene();
	TestTrue(TEXT("the player's window keeps every block"), AcGroundWindow::WantsLandblock(0x1010));
	TestTrue(TEXT("in the world everything may show"), AcGroundWindow::MayShow(FBox(FVector::ZeroVector, FVector(100.0)), {}));
	TestTrue(TEXT("and room"), AcGroundWindow::WantsRoom(0x1010, FVector2D(5.0, 5.0)));

	// The middle of block 0x1010, the camera looking east (+X). North is -Y in Unreal, the low byte in a landblock.
	const auto Place = [](double Yaw)
	{
		return AcGroundWindow::FScenePlace{0x1010, FVector(16.5 * 19200.0, -16.5 * 19200.0, 0.0), Yaw};
	};
	AcGroundWindow::SetScene(1, {Place(0.0)});
	TestTrue(TEXT("its own block"), AcGroundWindow::WantsLandblock(0x1010));
	for (const uint32 Seen : {0x1110u, 0x1111u, 0x110Fu})
	{
		TestTrue(FString::Printf(TEXT("0x%04X is ahead"), Seen), AcGroundWindow::WantsLandblock(Seen));
	}
	for (const uint32 Hidden : {0x0F10u, 0x0F11u, 0x0F0Fu})
	{
		TestFalse(FString::Printf(TEXT("0x%04X is behind"), Hidden), AcGroundWindow::WantsLandblock(Hidden));
	}
	TestTrue(TEXT("a room ahead"), AcGroundWindow::WantsRoom(0x1010, FVector2D(150.0, 96.0)));
	TestFalse(TEXT("a room behind"), AcGroundWindow::WantsRoom(0x1010, FVector2D(20.0, 96.0)));
	TestFalse(TEXT("a room far to the side"), AcGroundWindow::WantsRoom(0x1010, FVector2D(100.0, 185.0)));

	// What the place waits for before it shows (#9989): metres ahead of the figure and to its south, 10 m high and wide.
	const auto MayShow = [&Place](double Ahead, double South, const TArray<FVector>& Suns)
	{
		const FVector Foot = Place(0.0).FigureCm + FVector(Ahead, South, 0.0) * 100.0;
		return AcGroundWindow::MayShow(FBox(Foot - FVector(500.0, 500.0, 0.0), Foot + FVector(500.0, 500.0, 1000.0)), Suns);
	};
	const FVector East45 = FVector(1.0, 0.0, -1.0).GetSafeNormal();
	TestTrue(TEXT("a house ahead shows"), MayShow(100.0, 0.0, {East45}));
	TestTrue(TEXT("one far ahead too"), MayShow(1500.0, 0.0, {}));
	TestTrue(TEXT("one near the figure, behind the camera"), MayShow(-44.0, 0.0, {}));
	TestFalse(TEXT("one farther behind does not"), MayShow(-60.0, 0.0, {}));
	TestTrue(TEXT("but for its shadow, which falls ahead"), MayShow(-60.0, 0.0, {FVector(3.0, 0.0, -1.0).GetSafeNormal()}));
	TestFalse(TEXT("away from the view it does not"), MayShow(-60.0, 0.0, {-FVector(3.0, 0.0, 1.0).GetSafeNormal()}));
	TestTrue(TEXT("of two lights one is enough"),
		MayShow(-60.0, 0.0, {-FVector(3.0, 0.0, 1.0).GetSafeNormal(), FVector(3.0, 0.0, -1.0).GetSafeNormal()}));
	// A post 60 m behind the figure, and a lamp 70 m behind it.
	const auto MayShowByLamp = [&Place](double ReachMetres)
	{
		const FVector Figure = Place(0.0).FigureCm;
		const FVector Post = Figure - FVector(6000.0, 0.0, 0.0);
		return AcGroundWindow::MayShow(FBox(Post - 50.0, Post + 50.0), {},
			{FSphere(Figure - FVector(7000.0, 0.0, 0.0), ReachMetres * 100.0)});
	};
	TestTrue(TEXT("a lamp that lights the view throws its shadow there"), MayShowByLamp(80.0));
	TestFalse(TEXT("one that does not reach the view does not"), MayShowByLamp(20.0));

	// Looking north, what was to the side is ahead.
	AcGroundWindow::SetScene(1, {Place(-90.0)});
	TestTrue(TEXT("looking north, the north block"), AcGroundWindow::WantsLandblock(0x1011));
	TestFalse(TEXT("and not the south one"), AcGroundWindow::WantsLandblock(0x100F));
	TestTrue(TEXT("and the room to the north"), AcGroundWindow::WantsRoom(0x1010, FVector2D(100.0, 185.0)));

	// A second place ten blocks east that also looks east. Its west side lies in the first one's far view, and neither
	// place streams it for that: it is behind the second and too far from the first.
	AcGroundWindow::FScenePlace East = Place(0.0);
	East.Landblock = 0x1A10;
	East.FigureCm.X += 10.0 * 19200.0;
	AcGroundWindow::SetScene(1, {Place(0.0), East});
	TestFalse(TEXT("behind one place, far off in another's view"), AcGroundWindow::WantsLandblock(0x1910));
	TestFalse(TEXT("nor its rooms"), AcGroundWindow::WantsRoom(0x1910, FVector2D(20.0, 96.0)));
	TestTrue(TEXT("each keeps what is ahead of it"),
		AcGroundWindow::WantsLandblock(0x1110) && AcGroundWindow::WantsLandblock(0x1B10));

	// With a wide window the far blocks bring their buildings and trees, but no furnished rooms.
	AcGroundWindow::SetScene(5, {Place(0.0)});
	TestTrue(TEXT("the skyline five blocks off"), AcGroundWindow::WantsLandblock(0x1510));
	TestTrue(TEXT("a room 200 m ahead"), AcGroundWindow::WantsRoom(0x1110, FVector2D(104.0, 96.0)));
	TestFalse(TEXT("a room 400 m ahead"), AcGroundWindow::WantsRoom(0x1210, FVector2D(112.0, 96.0)));

	// A place that a wall closes in keeps its narrow window beside one that sees far.
	AcGroundWindow::FScenePlace Walled = East;
	Walled.MostRadius = 1;
	AcGroundWindow::SetScene(5, {Place(0.0), Walled});
	TSet<uint32> Streamed;
	AcGroundWindow::ForEachLandblock(0x1010, [&Streamed](uint32 Block, int32) { Streamed.Add(Block); });
	TestTrue(TEXT("both windows are streamed"), Streamed.Contains(0x1510) && Streamed.Contains(0x1B10));
	TestFalse(TEXT("the walled one no wider"), Streamed.Contains(0x1C10) || AcGroundWindow::WantsLandblock(0x1C10));
	if (!CheckPlacesOfTwoWidths(*this))
	{
		return false;
	}

	constexpr int64 GiB = 1024LL * 1024 * 1024;
	TestEqual(TEXT("a PC with room draws the skyline"), AcGroundWindow::ChooseSceneRadius(-1, 12 * GiB, 32 * GiB), 5);
	TestEqual(TEXT("an 8 GB card draws less of it"), AcGroundWindow::ChooseSceneRadius(-1, 8 * GiB, 32 * GiB), 3);
	TestEqual(TEXT("so does a PC with 16 GB"), AcGroundWindow::ChooseSceneRadius(-1, 12 * GiB, 16 * GiB), 3);
	TestEqual(TEXT("what is asked for goes first"), AcGroundWindow::ChooseSceneRadius(1, 12 * GiB, 32 * GiB), 1);

	using namespace AcCharacterSceneFraming;
	// Whatever covers the screen and however wide it is, nothing past a place's half view may be in the picture.
	AcUiPresentation::SetTextScaleOverride(1.5f);
	for (const double AspectRatio : {4.0 / 3.0, 16.0 / 9.0, 21.5 / 9.0, 32.0 / 9.0})
	{
		// How far off the middle character select's panel moves the figure, over half the view's height.
		double Beside = 0.0;
		for (const double Height : {720.0, 1080.0})
		{
			const FVector2D Size(Height * AspectRatio, Height);
			const double Centre = AcCharacterScreenStyle::FindColumns(Size, FVector2D::ZeroVector).Centre;
			Beside = FMath::Max(Beside, FMath::Abs(0.5 * Size.X - Centre) / (0.5 * Height));
		}
		for (uint32 Heritage = 1; Heritage <= 13; ++Heritage)
		{
			const FAcCharacterSceneSpot& Spot = AcCharacterSceneSpots::Find(Heritage);
			const AcGroundWindow::FScenePlace ScenePlace = AcCharacterSceneSpots::FindScenePlace(Spot, AspectRatio);
			const double Kept = ScenePlace.HalfView;
			double Widest = 0.0;
			double Farthest = 0.0;
			AcGroundWindow::SetScene(1, {ScenePlace});
			const TArray<FAcCharacterSceneClearing> Clearings = AcCharacterSceneClearing::FindIn(Spot.Landblock);
			if (!TestEqual(TEXT("a place has one clearing"), Clearings.Num(), 1))
			{
				continue;
			}
			const FAcCharacterSceneClearing& Clearing = Clearings[0];
			float MostPlants = 0.0f;
			bool bSeesAll = true;
			for (const FVector2f& Covered : {FVector2f::ZeroVector, FVector2f(0.2f, 0.3f), FVector2f(0.3f, 0.45f)})
			{
				// The smallest and the largest body, from the whole figure to its face. An Olthoi is never over its model's size.
				// Holtburg stands in for a place that a world has lost, so any people may stand there.
				for (const double Size : {0.6, 1.0, Heritage < 12 ? 1.3 : 1.0})
				{
					const uint32 Body = Heritage == 1 && Size == 1.0 ? 13u : Heritage;
					for (float Closeness = FullFigure; Closeness <= Face + 0.01f; Closeness += 0.1f)
					{
						// As far off as it is while it comes to the place; it ends nearer, through the same lens.
						FAcCharacterSceneFrame Frame = FindFrame(Spot, Body, Size, FindShares(Closeness), Covered);
						Frame.Step(MostSteps);
						const FAcCharacterSceneView View = FindView(Frame);
						Farthest = FMath::Max(Farthest, View.Distance);
						Widest = FMath::Max(Widest, FMath::RadiansToDegrees(FMath::Atan(FindHalfHeight(View) * AspectRatio)));
						// The camera steps to the figure's side by as much, to either one.
						const FVector2D Aside = Clearing.Ahead.GetRotated(90.0) * (FindHalfHeight(View) * Beside);
						for (const double Side : {-1.0, 1.0})
						{
							const FVector2D Eye = Clearing.Figure + (Aside * Side - Clearing.Ahead) * View.Distance;
							MostPlants = FMath::Max(MostPlants, Clearing.FindShare(Eye));
							// What stands at either edge of the picture is streamed, from right before the camera on.
							const FVector2D FromFigure = Eye - Clearing.Figure;
							for (const double Edge : {-1.0, 1.0})
							{
								const FVector2D Along = Clearing.Ahead +
									Clearing.Ahead.GetRotated(90.0) * (Edge * FindHalfHeight(View) * AspectRatio);
								for (const double Way : {1.0, 500.0, 20000.0})
								{
									const FVector2D Seen = FVector2D(ScenePlace.FigureCm) + FromFigure + Along * Way;
									bSeesAll &= AcGroundWindow::MaySee(FBox2D(Seen - 0.5, Seen + 0.5));
								}
							}
						}
					}
				}
			}
			TestTrue(FString::Printf(TEXT("place %u at %.2f sees %.1f degrees to a side, keeps %.1f"), Heritage, AspectRatio, Widest, Kept),
				Kept > Widest);
			TestTrue(FString::Printf(TEXT("place %u keeps plants from all %.0f cm to its camera"), Heritage, Farthest),
				ScenePlace.ClearCm > Farthest);
			TestTrue(FString::Printf(TEXT("place %u at %.2f streams all that its camera sees"), Heritage, AspectRatio), bSeesAll);
			TestEqual(FString::Printf(TEXT("place %u at %.2f has no plants where its camera stands"), Heritage, AspectRatio),
				MostPlants, 0.0f);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterScenePlacesTest,
	"Mattekar.UI.PreWorld.CharacterScene.PlacesMadeReadyAhead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterScenePlacesTest::RunTest(const FString&)
{
	const FAcCharacterSceneSpot* Holtburg = &AcCharacterSceneSpots::Find(1);
	const FAcCharacterSceneSpot* Yaraq = &AcCharacterSceneSpots::Find(2);
	const FAcCharacterSceneSpot* Shoushi = &AcCharacterSceneSpots::Find(3);
	const FAcCharacterSceneSpot* Sanamar = &AcCharacterSceneSpots::Find(4);
	FAcCharacterScenePlaces Places;
	Places.Show(Holtburg);
	TestFalse(TEXT("nothing wanted, nothing made ready"), Places.StartAhead());
	// Two characters of one heritage, or a heritage that stands in another's town, ask for a place once.
	Places.Want({Holtburg, Yaraq, Yaraq, Shoushi, Sanamar});
	TestTrue(TEXT("the first wanted that does not stand"), Places.StartAhead() && Places.GetAll().Last() == Yaraq);
	TestFalse(TEXT("one at a time"), Places.StartAhead());
	Places.FinishAhead();

	TestTrue(TEXT("a place made ready stands"), Places.IsStanding(Yaraq));
	Places.GoTo(Yaraq, true);
	TestTrue(TEXT("it is shown, and the one left is kept"),
		Places.GetShown() == Yaraq && Places.GetAll().Num() == 2 && Places.GetAll()[1] == Holtburg);

	Places.StartAhead();
	Places.GoTo(Sanamar, true);
	TestTrue(TEXT("a choice that does not stand stops the one building ahead"),
		!Places.IsBuildingAhead() && !Places.GetAll().Contains(Shoushi));
	Places.GoTo(Yaraq, false);
	TestFalse(TEXT("left before it was whole, it is not kept"), Places.IsStanding(Sanamar));
	TestTrue(TEXT("back again: ahead goes on"), Places.StartAhead() && Places.GetAll().Last() == Shoushi);
	Places.FinishAhead();

	TestTrue(TEXT("short of memory, the one wanted least goes"),
		Places.DropLast() && !Places.GetAll().Contains(Shoushi) && Places.GetAll().Contains(Holtburg));
	Places.Want({Sanamar});
	TestEqual(TEXT("another list lets go of what it does not want"), Places.GetAll().Num(), 1);

	// The creator's list: only the nearest is made ready unasked, and one visited stays however far off it is.
	Places.Show(Holtburg);
	Places.Want({Holtburg, Yaraq, Shoushi, Sanamar}, 2);
	Places.GoTo(Sanamar, true);
	Places.GoTo(Holtburg, true);
	TestTrue(TEXT("the one visited is kept"), Places.IsStanding(Sanamar));
	TestTrue(TEXT("the nearest is made ready"), Places.StartAhead() && Places.GetAll().Last() == Yaraq);
	Places.FinishAhead();
	TestFalse(TEXT("and no more"), Places.StartAhead());

	Places.Show(Holtburg);
	Places.Want({Holtburg, Yaraq, Shoushi, Sanamar}, 2);
	Places.StartAhead();
	Places.Want({Yaraq, Holtburg, Shoushi, Sanamar}, 2);
	TestTrue(TEXT("a new order goes on with one still among the first"), Places.IsBuildingAhead());
	Places.Want({Holtburg, Shoushi, Sanamar, Yaraq}, 2);
	TestFalse(TEXT("and stops one that is not"), Places.IsBuildingAhead());
	TestTrue(TEXT("for the one that is"), Places.StartAhead() && Places.GetAll().Last() == Shoushi);

	// The pointer on a choice: its place comes before the others, however far down the list.
	Places.Show(Holtburg);
	Places.Want({Holtburg, Yaraq, Shoushi, Sanamar}, 2);
	Places.StartAhead();
	Places.PointAt(Sanamar, 10.0);
	TestFalse(TEXT("a pointer on its way over a choice begins nothing"), Places.FindPointedToBuild(10.05) != nullptr);
	TestTrue(TEXT("one that stays begins its place"), Places.FindPointedToBuild(10.3) == Sanamar);
	Places.BuildNext(Sanamar);
	TestEqual(TEXT("and the one begun for later gives way"), Places.GetAll().Num(), 2);
	TestTrue(TEXT("once"), Places.FindPointedToBuild(10.4) == nullptr);
	Places.PointAt(nullptr, 10.5);
	TestTrue(TEXT("it is finished though the pointer leaves"), Places.IsBuilding(Sanamar) && !Places.FindPointedToBuild(11.0));
	Places.FinishAhead();
	Places.PointAt(Sanamar, 12.0);
	TestTrue(TEXT("nothing to begin for one that stands"), Places.FindPointedToBuild(13.0) == nullptr);
	Places.PointAt(Holtburg, 14.0);
	TestTrue(TEXT("nor for the one shown"), Places.FindPointedToBuild(15.0) == nullptr);

	Places.Show(Holtburg);
	Places.StartAhead();
	Places.GoTo(Yaraq, false);
	TestTrue(TEXT("shown while it is built, the unbuilt one given up"),
		Places.GetShown() == Yaraq && Places.GetAll().Num() == 1);
	Places.GoTo(Holtburg, true);
	TestTrue(TEXT("one that stood is kept"), Places.IsStanding(Yaraq) && !Places.IsStanding(Holtburg));

	// A town chosen while the figure stands in another: built out of sight, and gone to once it stands.
	Places.Show(Holtburg);
	Places.Want({Sanamar, Shoushi, Holtburg, Yaraq}, 2);
	Places.StartAhead();
	Places.BuildNext(Sanamar);
	TestTrue(TEXT("the one chosen is built, and the figure stays where it is"),
		Places.IsBuilding(Sanamar) && Places.GetShown() == Holtburg && Places.GetAll().Num() == 2);
	Places.BuildNext(Shoushi);
	TestTrue(TEXT("another chosen meanwhile takes its place"),
		Places.IsBuilding(Shoushi) && !Places.IsStanding(Sanamar) && Places.GetAll().Num() == 2);
	Places.FinishAhead();
	TestTrue(TEXT("ready, it stands"), Places.IsStanding(Shoushi) && Places.GetShown() == Holtburg);
	Places.GoTo(Shoushi, true);
	TestTrue(TEXT("and is gone to at once"), Places.GetShown() == Shoushi && Places.IsStanding(Holtburg));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterScenePlaceGoesDarkTest,
	"Mattekar.UI.PreWorld.CharacterScene.PlaceLeftGoesDarkAtOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterScenePlaceGoesDarkTest::RunTest(const FString&)
{
	const FAcCharacterSceneSpot* Holtburg = &AcCharacterSceneSpots::Find(1);
	const FAcCharacterSceneSpot* Yaraq = &AcCharacterSceneSpots::Find(2);
	const FAcCharacterSceneSpot* Shoushi = &AcCharacterSceneSpots::Find(3);
	FAcCharacterScenePlaces Places;
	Places.Show(Holtburg);
	Places.Want({Holtburg, Yaraq, Shoushi});
	Places.BuildNext(Yaraq);
	Places.FinishAhead();
	TestFalse(TEXT("the place shown stays lit"), Places.GoesDarkFor(Holtburg, 0.0));
	TestFalse(TEXT("one that stands is gone to without the dark"), Places.GoesDarkFor(Yaraq, 0.0));

	double Veil = 0.0;
	const auto Pass = [&Places, &Veil](const FAcCharacterSceneSpot* Asked, int32 Frames)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Veil = FAcCharacterScenePlaces::AdvanceVeil(Veil, Places.GoesDarkFor(Asked, Veil), 1.0 / 60.0);
		}
	};
	Pass(Shoushi, 6);
	TestTrue(TEXT("one still to be built: a tenth of a second shows it"), FMath::SmoothStep(0.0, 1.0, Veil) > 0.15);
	Pass(Shoushi, 30);
	TestEqual(TEXT("and then the figure stands in the dark"), Veil, 1.0);
	Places.BuildNext(Shoushi);
	Places.FinishAhead();
	Pass(Shoushi, 30);
	TestEqual(TEXT("built, but its figure not dressed: the place left does not come back"), Veil, 1.0);
	Pass(Yaraq, 30);
	TestEqual(TEXT("nor for another choice"), Veil, 1.0);
	Pass(Holtburg, 120);
	TestEqual(TEXT("chosen again, it comes up"), Veil, 0.0);

	TestFalse(TEXT("one choice is answered at once"), FAcCharacterScenePlaces::MayBeInPassing(0.0, 10.0, 10.0));
	TestTrue(TEXT("one close after another waits for a third"), FAcCharacterScenePlaces::MayBeInPassing(10.0, 10.2, 10.3));
	TestFalse(TEXT("and comes when none does"), FAcCharacterScenePlaces::MayBeInPassing(10.0, 10.2, 10.5));

	for (uint32 Heritage = 1; Heritage <= 13; ++Heritage)
	{
		TestFalse(FString::Printf(TEXT("heritage %u's place has a name"), Heritage),
			FAcCharacterScenePlaces::FindName(AcCharacterSceneSpots::Find(Heritage)).IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterScenePipelinesTest,
	"Mattekar.UI.PreWorld.CharacterScene.WaitsForPipelines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterScenePipelinesTest::RunTest(const FString&)
{
	// How many frames in a row, from Seconds on, until it says the place can be drawn; at most 20.
	const auto CountFrames = [](FAcCharacterScenePipelines& Pipelines, uint32 Pending, double Seconds)
	{
		int32 Frames = 1;
		while (!Pipelines.Update(Pending, true, Seconds + Frames * 0.016) && Frames < 20)
		{
			++Frames;
		}
		return Frames;
	};
	FAcCharacterScenePipelines Pipelines;
	TestFalse(TEXT("nothing compiles, but the place is not up"), Pipelines.Update(0, false, 1.0));
	const int32 Quiet = CountFrames(Pipelines, 0, 1.0);
	TestTrue(TEXT("a few quiet frames are enough"), Quiet > 1 && Quiet < 10);

	Pipelines.Update(0, false, 2.0);
	Pipelines.Update(0, true, 2.0);
	Pipelines.Update(0, true, 2.1);
	TestFalse(TEXT("the ground's are asked for late"), Pipelines.Update(300, true, 2.2));
	TestFalse(TEXT("half a minute on a new driver cache"), Pipelines.Update(1, true, 32.0));
	TestEqual(TEXT("quiet again from the start"), CountFrames(Pipelines, 0, 32.0), Quiet);

	Pipelines.Restart();
	TestEqual(TEXT("another place built beside it has quiet frames of its own"), CountFrames(Pipelines, 0, 40.0), Quiet);
	Pipelines.Update(0, false, 40.0);
	TestFalse(TEXT("another place"), Pipelines.Update(5, true, 41.0));
	AddExpectedMessage(TEXT("pipelines still compiling"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestTrue(TEXT("a driver that never finishes does not hide it for ever"), Pipelines.Update(5, true, 200.0));
	TestTrue(TEXT("and it says so once"), Pipelines.Update(5, true, 201.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOtherPipelinesHoldTest,
	"Mattekar.UI.PreWorld.CharacterScene.HoldsOtherPipelines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOtherPipelinesHoldTest::RunTest(const FString&)
{
	const auto GetThreshold = []
	{
		const IConsoleVariable* Threshold = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PSOPrecaching.TaskPriorityThreshold"));
		return Threshold ? Threshold->GetInt() : -1;
	};
	const int32 Before = GetThreshold();
	TestTrue(TEXT("the engine still has the threshold"), Before >= 0);
	const auto GetShadowFrames = []
	{
		const IConsoleVariable* Frames = IConsoleManager::Get().FindConsoleVariable(
			TEXT("r.Shadow.Virtual.Cache.FramesStaticThreshold"));
		return Frames ? Frames->GetInt() : -1;
	};
	const int32 ShadowFramesBefore = GetShadowFrames();
	TestTrue(TEXT("and the frames until new ground is in the static shadows"), ShadowFramesBefore > 4);
	{
		FAcOtherPipelinesHold Hold;
		Hold.Update(true, false, 100.0);
		TestTrue(TEXT("held while a place is awaited"), FAcOtherPipelinesHold::IsHeld() && GetThreshold() == 2);
		TestTrue(TEXT("whose ground gets its shadow before it shows"), GetShadowFrames() < 4);
		Hold.Update(false, false, 120.0);
		TestTrue(TEXT("as before once it stands"), !FAcOtherPipelinesHold::IsHeld() && GetThreshold() == Before);
		TestEqual(TEXT("the shadows too"), GetShadowFrames(), ShadowFramesBefore);
		Hold.Update(true, false, 130.0);
		TestTrue(TEXT("the next place holds them too"), FAcOtherPipelinesHold::IsHeld() && GetThreshold() == 2);
		Hold.Update(false, false, 131.0);
		TestTrue(TEXT("until it is given up"), !FAcOtherPipelinesHold::IsHeld() && GetThreshold() == Before);

		Hold.Update(false, true, 140.0);
		TestTrue(TEXT("held on the way in"), FAcOtherPipelinesHold::IsHeld());
		TestEqual(TEXT("which has shadows of its own"), GetShadowFrames(), ShadowFramesBefore);
		Hold.Update(false, false, 141.0);
		TestTrue(TEXT("and until portal space has drawn"), FAcOtherPipelinesHold::IsHeld());
		Hold.Update(false, false, 145.0);
		TestFalse(TEXT("then not"), FAcOtherPipelinesHold::IsHeld());

		Hold.Update(false, true, 150.0);
		Hold.Update(false, true, 170.0);
		TestFalse(TEXT("an entry nobody answers does not hold it for ever"), FAcOtherPipelinesHold::IsHeld());
	}
	{
		FAcOtherPipelinesHold Hold;
		Hold.Update(true, false, 200.0);
		Hold.Update(true, false, 300.0);
		TestFalse(TEXT("nor does a place that never stands"), FAcOtherPipelinesHold::IsHeld());
		Hold.Update(true, false, 310.0);
		TestFalse(TEXT("however long it is waited for"), FAcOtherPipelinesHold::IsHeld());
		Hold.Update(false, false, 311.0);
		Hold.Update(true, false, 312.0);
		TestTrue(TEXT("though the next one does"), FAcOtherPipelinesHold::IsHeld());
	}
	{
		FAcOtherPipelinesHold Hold;
		Hold.Update(true, false, 400.0);
	}
	TestTrue(TEXT("nor a scene that ends"), !FAcOtherPipelinesHold::IsHeld() && GetThreshold() == Before);
	TestEqual(TEXT("with its shadows"), GetShadowFrames(), ShadowFramesBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneOtherGroundTest,
	"Mattekar.UI.PreWorld.CharacterScene.OtherPlacesGroundIsNotSeen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneOtherGroundTest::RunTest(const FString&)
{
	// Caul, kept ready, stood over the horizon of Yaraq.
	const uint32 Yaraq = AcCharacterSceneSpots::Find(2).Landblock;
	const uint32 Caul = AcCharacterSceneSpots::Find(5).Landblock;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UAcFarTerrainDomain* FarGround = NewObject<UAcFarTerrainDomain>();
	const auto AddGround = [&](uint32 Landblock)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Ground = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Ground);
		Streamer->State().TerrainActors.Add(Landblock, Actor);
		return Ground;
	};
	const auto AddTile = [FarGround](uint32 Landblock)
	{
		UAcUploadedMeshComponent* Tile = NewObject<UAcUploadedMeshComponent>(FarGround);
		FarGround->TileMeshes.Add(FIntPoint(((Landblock >> 8) & 0xFF) / 8, (Landblock & 0xFF) / 8), Tile);
		return Tile;
	};
	AddGround(Yaraq);
	const UPrimitiveComponent* OtherGround = AddGround(Caul);
	AddTile(Yaraq);
	// The tile the far edge runs through is still this place's.
	AddTile(Yaraq + 24);
	const UPrimitiveComponent* OtherTile = AddTile(Caul);
	TArray<TWeakObjectPtr<UPrimitiveComponent>> Hidden;
	Streamer->AppendTerrainBeyond(Yaraq, 24, Hidden);
	TestTrue(TEXT("only the other place's ground"), Hidden.Num() == 1 && Hidden[0].Get() == OtherGround);
	Hidden.Reset();
	FarGround->AppendTilesBeyond(Yaraq, 24, Hidden);
	TestTrue(TEXT("only the other place's far land"), Hidden.Num() == 1 && Hidden[0].Get() == OtherTile);
	Streamer->State().TerrainActors.Reset();
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneGroundsTest,
	"Mattekar.UI.PreWorld.CharacterScene.GroundsKnownBeforeTheyStand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneGroundsTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const UAcRegionalScenerySubsystem* Scenery = World->GetSubsystem<UAcRegionalScenerySubsystem>();
	if (!TestNotNull(TEXT("the regions have an owner"), Scenery))
	{
		return false;
	}
	const auto FindAround = [Scenery](uint32 Heritage, bool bOnlyInView = false)
	{
		const FSoftObjectPath Native(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/"
			"MI_AcSurfaceTerrain_Common_Ultra.MI_AcSurfaceTerrain_Common_Ultra"));
		const FAcCharacterSceneSpot& Spot = AcCharacterSceneSpots::Find(Heritage);
		const AcGroundWindow::FScenePlace Place = AcCharacterSceneSpots::FindScenePlace(Spot);
		const int32 East = static_cast<int32>(Spot.Landblock >> 8);
		const int32 North = static_cast<int32>(Spot.Landblock & 0xFFu);
		TArray<FString> Names;
		for (int32 X = East - 1; X <= East + 1; ++X)
		{
			for (int32 Y = North - 1; Y <= North + 1; ++Y)
			{
				if (bOnlyInView && !AcGroundWindow::MaySeeBlocks(Place, X, Y, X, Y))
				{
					continue;
				}
				if (const FSoftObjectPath Ground = Scenery->FindGround(static_cast<uint32>((X << 8) | Y), Native); Ground.IsValid())
				{
					Names.AddUnique(Ground.GetAssetName());
				}
			}
		}
		Names.Sort();
		return FString::Join(Names, TEXT(" "));
	};
	// As a cold tour of the creator compiled them (#9793), and with behind-camera blocks skipped (#9798).
	TestEqual(TEXT("Holtburg, by the marsh"), FindAround(1), FString(TEXT("MI_WetlandMarsh_Common_Ultra")));
	TestEqual(TEXT("Yaraq, a coast under mountains"), FindAround(2),
		FString(TEXT("MI_BarrenMountains_Common_Ultra MI_DesertCoast_Common_Ultra MI_DesertCoastBarren_Common_Ultra")));
	TestEqual(TEXT("Shoushi has the game's own ground"), FindAround(3), FString());
	TestEqual(TEXT("Lugian 3x3 includes behind-camera tundra paint"), FindAround(8, false),
		FString(TEXT("MI_TundraPaint_Common_Ultra MI_TundraTerrain_Common_Ultra")));
	TestEqual(TEXT("Lugian visible ground skips behind-camera tundra paint"), FindAround(8, true),
		FString(TEXT("MI_TundraTerrain_Common_Ultra")));

	// What comes first (#9798, #9989).
	{
		using FArea = FAcCharacterSceneGrounds::FArea;
		const auto At = [](uint32 Heritage) { return &AcCharacterSceneSpots::Find(Heritage); };
		const auto ListBlocks = [](const TArray<FArea>& Areas)
		{
			TArray<uint32> Blocks;
			for (const FArea& Area : Areas)
			{
				Blocks.Add(Area.Landblock);
			}
			return Blocks;
		};
		const TArray<const FAcCharacterSceneSpot*> Wanted = {At(3), At(2)};
		const TArray<const FAcCharacterSceneSpot*> Others = {At(1), At(2), At(3), At(4), At(5)};
		FAcCharacterSceneGrounds::FPlanInput Plan;
		Plan.SceneRadius = 1;
		Plan.EntryRadius = 8;
		Plan.OtherPlaces = Others;
		TestTrue(TEXT("a new player's are the creator's places in order"), ListBlocks(FAcCharacterSceneGrounds::PlanAreas(Plan)) ==
			TArray<uint32>{At(1)->Landblock, At(2)->Landblock, At(3)->Landblock, At(4)->Landblock, At(5)->Landblock});
		Plan.EntryLandblock = 0x7C62u;
		Plan.WantedPlaces = Wanted;
		Plan.PointedPlace = At(5);
		const TArray<FArea> Areas = FAcCharacterSceneGrounds::PlanAreas(Plan);
		if (TestTrue(TEXT("where they enter, what they point at, their characters' places, the rest, each once"), ListBlocks(Areas) ==
			TArray<uint32>{0x7C62u, At(5)->Landblock, At(3)->Landblock, At(2)->Landblock, At(1)->Landblock, At(4)->Landblock}))
		{
			TestEqual(TEXT("the entry uses the player's radius"), Areas[0].Radius, 8);
			TestFalse(TEXT("and looks to all sides"), Areas[0].View.IsSet());
			TestTrue(TEXT("a place only to where its camera looks"), Areas[1].View.IsSet());
			Plan.AspectRatio = 32.0 / 9.0;
			TestTrue(TEXT("a wide screen looks for grounds farther to the sides"),
				FAcCharacterSceneGrounds::PlanAreas(Plan)[1].View->HalfView > Areas[1].View->HalfView);
		}
		Plan.AwaitedPlace = At(4);
		TestTrue(TEXT("a place waited for goes alone"), ListBlocks(FAcCharacterSceneGrounds::PlanAreas(Plan)) ==
			TArray<uint32>{At(4)->Landblock});
		Plan.bUsesOtherDats = true;
		TestTrue(TEXT("server with its own DATs gets no requests"), FAcCharacterSceneGrounds::PlanAreas(Plan).IsEmpty());
	}
	// DAT directory equivalence for default-folder and custom-folder servers (#9798).
	{
		TestFalse(TEXT("default server on matching scene DAT folder is allowed"),
			FAcCharacterSceneGrounds::UsesOtherDatDirectory(TEXT("C:/Turbine/Asheron's Call"), TEXT("C:\\Turbine\\Asheron's Call\\")));
		TestTrue(TEXT("default server after returning from another DAT folder is suppressed"),
			FAcCharacterSceneGrounds::UsesOtherDatDirectory(TEXT("C:/CustomServer/Dats"), TEXT("C:/Turbine/Asheron's Call")));
		TestTrue(TEXT("unresolved target DAT folder is suppressed"),
			FAcCharacterSceneGrounds::UsesOtherDatDirectory(TEXT("C:/Turbine/Asheron's Call"), FString()));
		TestTrue(TEXT("unresolved scene DAT folder is suppressed"),
			FAcCharacterSceneGrounds::UsesOtherDatDirectory(FString(), TEXT("C:/Turbine/Asheron's Call")));
	}
	// Switching from a played account to an unplayed account invalidates immediately during settle (#9798).
	{
		FAcLobbyState Lobby;
		FAcLobbyServer Server;
		Server.Id = TEXT("srv-1");
		Server.Host = TEXT("127.0.0.1");
		Server.Port = 9000;
		Lobby.Servers.Add(Server);
		FAcLobbyAccount Played;
		Played.Id = TEXT("acc-played");
		Played.UserName = TEXT("PlayedUser");
		FAcLobbyAccount Fresh;
		Fresh.Id = TEXT("acc-fresh");
		Fresh.UserName = TEXT("FreshUser");
		Lobby.Accounts.Add(Played);
		Lobby.Accounts.Add(Fresh);
		Lobby.LastServerId = Server.Id;
		Lobby.LastAccountId = Played.Id;

		FAcLastPlayedLookFinder Finder;
		TestFalse(TEXT("finder is not current before first answer"), Finder.IsCurrent());
		// Empty DAT directory resolves synchronously with no history, marking the initial selection current.
		Finder.Follow(Lobby, []() { return FString(); }, 1.0);
		TestTrue(TEXT("finder becomes current once initial choice settles"), Finder.IsCurrent());

		// Switching to another account immediately makes the previous selection non-current while settling.
		Lobby.LastAccountId = Fresh.Id;
		Finder.Follow(Lobby, []() { return FString(); }, 1.1);
		TestFalse(TEXT("switching accounts invalidates previous server-list plan during settle"), Finder.IsCurrent());

		// Once settled, the new choice becomes current again.
		Finder.Follow(Lobby, []() { return FString(); }, 1.1 + FAcLastPlayedLookFinder::SettleSeconds + 0.1);
		TestTrue(TEXT("finder is current again once switched account settles"), Finder.IsCurrent());
		TestNull(TEXT("unplayed account has no last-played look"), Finder.Get());
	}
	// A ground still loading for an area no longer planned is given up, so it can be asked for again (#9798).
	{
		const FSoftObjectPath GroundPath(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/"
			"MI_AcSurfaceTerrain_Common_Ultra.MI_AcSurfaceTerrain_Common_Ultra"));
		const FAcCharacterSceneGrounds::FArea Entry{0x7C62u, 8};
		const FAcCharacterSceneGrounds::FArea Other{0x7D64u, 1};
		FAcCharacterSceneGrounds Grounds;
		Grounds.Begin({GroundPath, true}, Entry);
		Grounds.CancelLoads({Other, Entry});
		TestTrue(TEXT("a plan in another order keeps it"), Grounds.Jobs.Num() == 1 && Grounds.Asked.Contains(GroundPath));
		Grounds.CancelLoads({Other});
		TestTrue(TEXT("a plan without its area gives it up"), Grounds.Jobs.IsEmpty() && !Grounds.Asked.Contains(GroundPath));

		UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
		UStaticMeshComponent* Surface = NewObject<UStaticMeshComponent>(World->SpawnActor<AActor>());
		Grounds.Begin({GroundPath, true}, Entry);
		Grounds.Update(*Streamer, *Scenery, Surface, {}, FAcCharacterSceneGrounds::EPace::SideBySide);
		TestTrue(TEXT("and so does an empty plan"), Grounds.Jobs.IsEmpty() && !Grounds.Asked.Contains(GroundPath));
		// What the player waits for does not queue behind what compiles for later (#9989).
		Grounds.Begin({GroundPath, true}, Entry);
		TestTrue(TEXT("a place waited for always has room"), Grounds.HasRoom(FAcCharacterSceneGrounds::EPace::Awaited));
		Grounds.CancelLoads();

		// They leave threads for a place asked for, and for entering the world.
		int32 Begun = 0;
		TestTrue(TEXT("one at a time, the first has room"), Grounds.HasRoom(FAcCharacterSceneGrounds::EPace::OneAtATime));
		while (Grounds.HasRoom(FAcCharacterSceneGrounds::EPace::SideBySide) && Begun < 1000)
		{
			Grounds.Begin({GroundPath, true}, Entry);
			++Begun;
			TestFalse(TEXT("one at a time, the next has none"), Grounds.HasRoom(FAcCharacterSceneGrounds::EPace::OneAtATime));
		}
		TestTrue(TEXT("only so many at once"), Begun >= 1 && Begun <= FPlatformMisc::NumberOfCoresIncludingHyperthreads() / 2 + 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneWorldLightsAndCustomDepthTest,
	"Mattekar.UI.PreWorld.CharacterScene.WorldLightsAndCustomDepth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneWorldLightsAndCustomDepthTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	// A5: Receive and SetCustomDepth update bRenderCustomDepth cleanly.
	AActor* FigureActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* FigureMesh = NewObject<UStaticMeshComponent>(FigureActor);
	FigureActor->SetRootComponent(FigureMesh);
	FigureMesh->RegisterComponent();
	UAcCharacterSceneLights::Receive(*FigureActor, true);
	TestTrue(TEXT("figure writes custom depth while veil is up"), FigureMesh->bRenderCustomDepth);
	UAcCharacterSceneLights::SetCustomDepth(*FigureActor, false);
	TestFalse(TEXT("figure clears custom depth once veil is gone"), FigureMesh->bRenderCustomDepth);
	UAcCharacterSceneLights::SetCustomDepth(*FigureActor, true);
	TestTrue(TEXT("figure re-enables custom depth when veil returns"), FigureMesh->bRenderCustomDepth);

	// A3: Frustum culling and clean restoration of world local lights.
	ACameraActor* Camera = World->SpawnActor<ACameraActor>();
	Camera->SetActorLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
	Camera->GetCameraComponent()->SetFieldOfView(40.0f);

	const auto SpawnPoint = [World](const FVector& Location, float Radius, bool bShadow, bool bPreHidden = false)
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Owner);
		Owner->SetRootComponent(Light);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetAttenuationRadius(Radius);
		Light->SetCastShadows(bShadow);
		Light->SetHiddenInGame(bPreHidden);
		Light->SetWorldLocation(Location);
		Light->RegisterComponent();
		return Light;
	};

	UPointLightComponent* Ahead = SpawnPoint(FVector(1500.0, 0.0, 0.0), 800.0f, true);
	UPointLightComponent* Behind = SpawnPoint(FVector(-1500.0, 0.0, 0.0), 800.0f, true);
	UPointLightComponent* FarSide = SpawnPoint(FVector(1500.0, 4000.0, 0.0), 500.0f, true);
	UPointLightComponent* TouchingEdge = SpawnPoint(FVector(1500.0, 900.0, 0.0), 800.0f, true);
	UPointLightComponent* UnshadowedBehind = SpawnPoint(FVector(-1500.0, 0.0, 0.0), 800.0f, false);
	UPointLightComponent* AlreadyHidden = SpawnPoint(FVector(-2000.0, 0.0, 0.0), 500.0f, true, /*bPreHidden=*/true);
	UPointLightComponent* RigOwned = SpawnPoint(FVector(-1500.0, 0.0, 0.0), 800.0f, true);

	FAcCharacterSceneWorldLights Culler;
	TArray<const AActor*> Ignored = {FigureActor};
	Culler.Update(*World, *Camera, RigOwned->GetOwner(), Ignored, 1.0, /*bForce=*/true);

	TestFalse(TEXT("light ahead stays visible"), Ahead->bHiddenInGame);
	TestTrue(TEXT("light behind camera is suppressed"), Behind->bHiddenInGame);
	TestTrue(TEXT("light outside side frustum beyond radius is suppressed"), FarSide->bHiddenInGame);
	TestFalse(TEXT("light whose sphere overlaps frustum stays visible"), TouchingEdge->bHiddenInGame);
	TestFalse(TEXT("unshadowed light is never suppressed"), UnshadowedBehind->bHiddenInGame);
	TestTrue(TEXT("pre-hidden light stays hidden"), AlreadyHidden->bHiddenInGame);
	TestFalse(TEXT("rig-owned light is never suppressed"), RigOwned->bHiddenInGame);
	TestEqual(TEXT("exactly two shadowed world lights were suppressed"), Culler.GetSuppressedCount(), 2);

	// Turning the camera around restores the previously behind light and suppresses the one now behind.
	Camera->SetActorLocationAndRotation(FVector::ZeroVector, FRotator(0.0, 180.0, 0.0));
	Culler.Update(*World, *Camera, RigOwned->GetOwner(), Ignored, 1.1, /*bForce=*/false);
	TestFalse(TEXT("turning toward Behind restores it"), Behind->bHiddenInGame);
	TestTrue(TEXT("Ahead is now behind and suppressed"), Ahead->bHiddenInGame);
	TestFalse(TEXT("unshadowed light remains untouched after camera turn"), UnshadowedBehind->bHiddenInGame);

	// A suppressed light that stops casting shadows is released immediately.
	Ahead->SetCastShadows(false);
	Culler.Update(*World, *Camera, RigOwned->GetOwner(), Ignored, 2.0, /*bForce=*/true);
	TestFalse(TEXT("suppressed light released when CastShadows turns off"), Ahead->bHiddenInGame);
	Ahead->SetCastShadows(true);

	// Restore brings back every suppressed light while leaving pre-hidden lights untouched.
	Culler.Restore();
	TestFalse(TEXT("Restore unhides Ahead"), Ahead->bHiddenInGame);
	TestFalse(TEXT("Restore unhides Behind"), Behind->bHiddenInGame);
	TestFalse(TEXT("Restore unhides FarSide"), FarSide->bHiddenInGame);
	TestTrue(TEXT("Restore preserves pre-hidden light"), AlreadyHidden->bHiddenInGame);
	TestEqual(TEXT("Restore empties suppressed set"), Culler.GetSuppressedCount(), 0);

	// A3 doorway / occlusion geometry: build an opaque room with an open doorway facing the camera.
	// A lamp tucked behind the front wall beside the doorway illuminates the visible interior back wall and MUST stay.
	// A lamp inside a completely sealed opaque box with no opening is suppressed.
	if (UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")))
	{
		Camera->SetActorLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
		Camera->GetCameraComponent()->SetFieldOfView(40.0f);
		const auto SpawnSlab = [World, CubeMesh](const FVector& Location, const FVector& Scale, bool bVisible = true)
		{
			AActor* WallActor = World->SpawnActor<AActor>();
			UStaticMeshComponent* Wall = NewObject<UStaticMeshComponent>(WallActor);
			WallActor->SetRootComponent(Wall);
			Wall->SetStaticMesh(CubeMesh);
			Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
			Wall->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
			Wall->SetVisibility(bVisible);
			Wall->SetWorldLocation(Location);
			Wall->SetWorldScale3D(Scale);
			Wall->RegisterComponent();
			return Wall;
		};

		// Distant room at X = 5000..5600: front wall has a 200 cm doorway centered at Y = 0, Z = 0,
		// left/right front pillars block direct sight to a side lamp at (5200, -350, 0) while the back wall at X = 5600
		// is visible straight through the doorway and within the side lamp's 800 cm reach.
		SpawnSlab(FVector(5000.0, -500.0, 0.0), FVector(0.5, 8.0, 6.0));
		SpawnSlab(FVector(5000.0, 500.0, 0.0), FVector(0.5, 8.0, 6.0));
		SpawnSlab(FVector(5600.0, 0.0, 0.0), FVector(0.5, 18.0, 6.0));
		SpawnSlab(FVector(5300.0, 0.0, 325.0), FVector(6.5, 18.0, 0.5));
		SpawnSlab(FVector(5300.0, 0.0, -325.0), FVector(6.5, 18.0, 0.5));
		UPointLightComponent* DoorwaySideLamp = SpawnPoint(FVector(5200.0, -350.0, 0.0), 800.0f, true);

		// Completely sealed opaque box at X = 3000, Y = 400 (all 6 faces closed around the lamp).
		SpawnSlab(FVector(2800.0, 400.0, 0.0), FVector(0.5, 5.0, 5.0));
		SpawnSlab(FVector(3200.0, 400.0, 0.0), FVector(0.5, 5.0, 5.0));
		SpawnSlab(FVector(3000.0, 150.0, 0.0), FVector(4.5, 0.5, 5.0));
		SpawnSlab(FVector(3000.0, 650.0, 0.0), FVector(4.5, 0.5, 5.0));
		SpawnSlab(FVector(3000.0, 400.0, 250.0), FVector(4.5, 5.5, 0.5));
		SpawnSlab(FVector(3000.0, 400.0, -250.0), FVector(4.5, 5.5, 0.5));
		UPointLightComponent* SealedRoomLamp = SpawnPoint(FVector(3000.0, 400.0, 0.0), 600.0f, true);

		// Hidden proxy wall (not rendered) in front of a lamp must never suppress it.
		SpawnSlab(FVector(2000.0, -400.0, 0.0), FVector(0.5, 6.0, 6.0), /*bVisible=*/false);
		UPointLightComponent* BehindHiddenProxy = SpawnPoint(FVector(2300.0, -400.0, 0.0), 200.0f, true);

		Culler.Update(*World, *Camera, RigOwned->GetOwner(), Ignored, 3.0, /*bForce=*/true);
		TestFalse(TEXT("lamp tucked beside doorway lighting visible interior wall stays visible"),
			DoorwaySideLamp->bHiddenInGame);
		TestTrue(TEXT("lamp inside completely sealed opaque box is suppressed"),
			SealedRoomLamp->bHiddenInGame);
		TestFalse(TEXT("invisible proxy mesh never suppresses a lamp behind it"),
			BehindHiddenProxy->bHiddenInGame);

		// Stationary light whose attenuation radius grows into the frustum is re-evaluated on periodic rescan.
		FarSide->SetAttenuationRadius(5000.0f);
		Culler.Update(*World, *Camera, RigOwned->GetOwner(), Ignored, 4.0, /*bForce=*/false);
		TestFalse(TEXT("radius expansion invalidates cached suppression without camera motion"),
			FarSide->bHiddenInGame);

		// Stationary spotlight behind the front doorway pillar: suppressed while aimed away from the visible back wall,
		// then restored on periodic rescan once rotated toward the visible wall (without moving the camera).
		AActor* SpotOwner = World->SpawnActor<AActor>();
		USpotLightComponent* DoorwaySpot = NewObject<USpotLightComponent>(SpotOwner);
		SpotOwner->SetRootComponent(DoorwaySpot);
		DoorwaySpot->SetMobility(EComponentMobility::Movable);
		DoorwaySpot->SetAttenuationRadius(900.0f);
		DoorwaySpot->SetOuterConeAngle(30.0f);
		DoorwaySpot->SetCastShadows(true);
		DoorwaySpot->SetWorldLocationAndRotation(FVector(5200.0, -350.0, 0.0), FRotator(0.0, -135.0, 0.0));
		DoorwaySpot->RegisterComponent();
		Culler.Update(*World, *Camera, RigOwned->GetOwner(), Ignored, 5.0, /*bForce=*/false);
		TestTrue(TEXT("spotlight aimed away into sealed corner is suppressed"), DoorwaySpot->bHiddenInGame);
		DoorwaySpot->SetWorldRotation(FRotator(0.0, 45.0, 0.0));
		Culler.Update(*World, *Camera, RigOwned->GetOwner(), Ignored, 6.0, /*bForce=*/false);
		TestFalse(TEXT("rotating spotlight toward visible doorway wall restores it without camera motion"),
			DoorwaySpot->bHiddenInGame);

		// Disabling ac.CharacterScene.CullWorldLights restores suppressed lights via SyncEnabled even when Update skips.
		if (IConsoleVariable* CullVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.CharacterScene.CullWorldLights")))
		{
			const int32 SavedCull = CullVar->GetInt();
			ON_SCOPE_EXIT { CullVar->Set(SavedCull, ECVF_SetByCode); };
			TestTrue(TEXT("sealed room lamp is suppressed before CVar disable"), SealedRoomLamp->bHiddenInGame);
			CullVar->Set(0, ECVF_SetByCode);
			Culler.SyncEnabled();
			TestFalse(TEXT("SyncEnabled restores suppressed lamp when culling CVar is disabled"),
				SealedRoomLamp->bHiddenInGame);
			TestEqual(TEXT("SyncEnabled empties suppressed set"), Culler.GetSuppressedCount(), 0);
		}
		Culler.Restore();
	}

	// A2: Tier-aware lamp shadow sample counts preserve 4 samples/ray while scaling rays by ShadowQuality.
	const TCHAR* Rays = nullptr;
	const TCHAR* Samples = nullptr;
	const TCHAR* Bias = nullptr;
	FAcCharacterSceneLampShadows::ResolveForTier(3, Rays, Samples, Bias);
	TestEqual(TEXT("Ultra rays"), FString(Rays), FString(TEXT("8")));
	TestEqual(TEXT("Ultra samples"), FString(Samples), FString(TEXT("4")));
	TestEqual(TEXT("Ultra lod bias"), FString(Bias), FString(TEXT("0")));
	FAcCharacterSceneLampShadows::ResolveForTier(2, Rays, Samples, Bias);
	TestEqual(TEXT("High rays"), FString(Rays), FString(TEXT("6")));
	TestEqual(TEXT("High samples"), FString(Samples), FString(TEXT("4")));
	FAcCharacterSceneLampShadows::ResolveForTier(1, Rays, Samples, Bias);
	TestEqual(TEXT("Medium rays"), FString(Rays), FString(TEXT("4")));
	TestEqual(TEXT("Medium samples"), FString(Samples), FString(TEXT("4")));

	// #10179: a place comes in with coarser lamp shadows only where the page pool is small for the pixels drawn.
	TestEqual(TEXT("1080p fits High's pool"), FAcCharacterSceneLampShadows::FindCoarseness(1920.0 * 1080.0, 2048), 0.0f);
	const float High = FAcCharacterSceneLampShadows::FindCoarseness(3840.0 * 2160.0, 2048);
	TestTrue(TEXT("2160p does not"), High > 1.0f && High < 2.0f);
	TestEqual(TEXT("half the pool is one step coarser"),
		FAcCharacterSceneLampShadows::FindCoarseness(3840.0 * 2160.0, 1024), High + 1.0f, 0.001f);
	TestEqual(TEXT("no view and no pool ask for nothing odd"), FAcCharacterSceneLampShadows::FindCoarseness(0.0, 0), 0.0f);
	return true;
}

#endif
