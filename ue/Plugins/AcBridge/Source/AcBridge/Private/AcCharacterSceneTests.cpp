#include "AcCharacterSceneDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcCharacterLookDomain.h"
#include "AcCharacterSceneFigure.h"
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
#include "AcUploadedMeshComponent.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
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
	};
	const auto Check = [this, &Before](const TCHAR* Exit, const UAcCharacterSceneDomain& Scene)
	{
		TestTrue(FString::Printf(TEXT("%s: the lamp shadows are as they were"), Exit), ReadLampShadows() == Before);
		TestFalse(FString::Printf(TEXT("%s: the ground window is the player's"), Exit), AcGroundWindow::IsScene());
		TestNull(FString::Printf(TEXT("%s: no frame is left"), Exit), Scene.GetFrame());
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
	Scene->OnBridgeLost();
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneCloseUpTest,
	"Mattekar.UI.PreWorld.CharacterScene.CloseUpKeepsTheHeadInView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneCloseUpTest::RunTest(const FString&)
{
	const FAcCharacterSceneSpot& Spot = AcCharacterSceneSpots::Find(1);
	const FAcCharacterSceneView Whole = AcCharacterSceneSpots::FindView(Spot, 1, 0.0);
	TestEqual(TEXT("not close: the spot's own distance"), Whole.Distance, Spot.CameraDistance, 0.01);
	TestEqual(TEXT("and height"), Whole.Height, Spot.CameraHeight, 0.01);
	const auto Check = [this, &Spot](uint32 Heritage, float Covered)
	{
		const FAcCharacterSceneView Near = AcCharacterSceneSpots::FindView(Spot, Heritage, 1.0, FVector2f(0.0f, Covered));
		TestEqual(TEXT("up close the camera is level with the face, whatever covers the feet"), Near.Pitch, 0.0, 0.01);
		double Last = MAX_dbl;
		for (int32 Step = 0; Step <= 10; ++Step)
		{
			const FAcCharacterSceneView View = AcCharacterSceneSpots::FindView(Spot, Heritage, 0.1 * Step, FVector2f(0.0f, Covered));
			TestTrue(TEXT("the camera only comes nearer"), View.Distance < Last);
			Last = View.Distance;
			const double Middle = View.Height + FMath::Tan(FMath::DegreesToRadians(View.Pitch)) * View.Distance;
			TestTrue(FString::Printf(TEXT("heritage %u's face is in the view at %d of 10"), Heritage, Step),
				FMath::Abs(Near.Height - Middle) < AcCharacterSceneSpots::FindHalfHeight(View) * View.Distance);
		}
	};
	for (const uint32 Heritage : {0u, 1u, 6u, 12u, 13u})
	{
		Check(Heritage, 0.0f);
	}
	Check(1u, 0.3f);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneFootCoverTest,
	"Mattekar.UI.PreWorld.CharacterScene.FeetStandOverTheName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneFootCoverTest::RunTest(const FString&)
{
	// How far down the view something Height centimetres over the feet is.
	const auto FindDown = [](const FAcCharacterSceneView& View, double Height)
	{
		const double Under = FMath::Atan((View.Height - Height) / View.Distance) + FMath::DegreesToRadians(View.Pitch);
		return 0.5 + 0.5 * FMath::Tan(Under) / AcCharacterSceneSpots::FindHalfHeight(View);
	};
	for (const uint32 Heritage : AcCharacterSceneSpots::ListNearest(1, false))
	{
		// Character select at the usual text size: the server's name over the figure leaves the spot's own framing alone.
		const FAcCharacterSceneView Usual =
			AcCharacterSceneSpots::FindView(AcCharacterSceneSpots::Find(Heritage), Heritage, 0.0, FVector2f(0.0f, 0.213f));
		const FAcCharacterSceneView Named =
			AcCharacterSceneSpots::FindView(AcCharacterSceneSpots::Find(Heritage), Heritage, 0.0, FVector2f(0.023f, 0.213f));
		TestTrue(FString::Printf(TEXT("heritage %u stands as its spot has it (%.1f, %.2f; %.1f, %.2f)"), Heritage,
			Usual.Distance, Usual.Pitch, Named.Distance, Named.Pitch),
			FMath::IsNearlyEqual(Usual.Distance, Named.Distance, 0.001) && FMath::IsNearlyEqual(Usual.Pitch, Named.Pitch, 0.001) &&
			FMath::IsNearlyEqual(Usual.FieldOfView, Named.FieldOfView, 0.001));
		for (const float Covered : {0.0f, 0.2f, 0.3f, 0.4f, 0.55f})
		{
			const FAcCharacterSceneView View =
				AcCharacterSceneSpots::FindView(AcCharacterSceneSpots::Find(Heritage), Heritage, 0.0, FVector2f(0.0f, Covered));
			TestTrue(FString::Printf(TEXT("heritage %u's feet are over a cover of %.1f"), Heritage, Covered),
				FindDown(View, 0.0) <= 1.0 - FMath::Min(Covered, 0.45f) + 0.001);
			TestTrue(FString::Printf(TEXT("and the head is in the view (%.2f)"), FindDown(View, 185.0)), FindDown(View, 185.0) > 0.07);
			const FAcCharacterSceneView Barely = AcCharacterSceneSpots::FindView(
				AcCharacterSceneSpots::Find(Heritage), Heritage, 0.0, FVector2f(0.0001f, FMath::Min(Covered, 0.45f)));
			TestTrue(TEXT("the camera goes over to the creator's framing without a jump"),
				FMath::Abs(Barely.Distance / View.Distance - 1.0) < 0.005 && FMath::Abs(Barely.Pitch - View.Pitch) < 0.05);
			// Under the creator's line of steps, high hair and all: those who stand taller too.
			const double Tall = 198.0 * (Heritage == 13u ? 2.0 : Heritage == 12u ? 1.45 : 1.0);
			for (const float Line : {0.09f, 0.14f, 0.3f})
			{
				const FAcCharacterSceneView Under = AcCharacterSceneSpots::FindView(
					AcCharacterSceneSpots::Find(Heritage), Heritage, 0.0, FVector2f(Line, Covered));
				TestTrue(FString::Printf(TEXT("heritage %u's head is under a line at %.2f (%.3f)"), Heritage, Line, FindDown(Under, Tall)),
					FindDown(Under, Tall) >= Line);
				TestTrue(TEXT("and its feet still over the cover"), FindDown(Under, 0.0) <= 1.0 - Covered + 0.005);
			}
		}
	}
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneViewTest,
	"Mattekar.UI.PreWorld.CharacterScene.OnlyWhatTheCameraSees",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneViewTest::RunTest(const FString&)
{
	ON_SCOPE_EXIT
	{
		AcGroundWindow::ClearScene();
	};
	AcGroundWindow::ClearScene();
	TestTrue(TEXT("the player's window keeps every block"), AcGroundWindow::WantsPlacements(0x1010));
	TestTrue(TEXT("and room"), AcGroundWindow::WantsRoom(0x1010, FVector2D(5.0, 5.0)));

	// The middle of block 0x1010, the camera looking east (+X). North is -Y in Unreal, the low byte in a landblock.
	const auto Place = [](double Yaw)
	{
		return AcGroundWindow::FScenePlace{0x1010, FVector(16.5 * 19200.0, -16.5 * 19200.0, 0.0), Yaw};
	};
	AcGroundWindow::SetScene(1, {Place(0.0)});
	TestTrue(TEXT("its own block"), AcGroundWindow::WantsPlacements(0x1010));
	for (const uint32 Seen : {0x1110u, 0x1111u, 0x110Fu})
	{
		TestTrue(FString::Printf(TEXT("0x%04X is ahead"), Seen), AcGroundWindow::WantsPlacements(Seen));
	}
	for (const uint32 Hidden : {0x0F10u, 0x0F11u, 0x0F0Fu})
	{
		TestFalse(FString::Printf(TEXT("0x%04X is behind"), Hidden), AcGroundWindow::WantsPlacements(Hidden));
	}
	TestTrue(TEXT("a room ahead"), AcGroundWindow::WantsRoom(0x1010, FVector2D(150.0, 96.0)));
	TestFalse(TEXT("a room behind"), AcGroundWindow::WantsRoom(0x1010, FVector2D(20.0, 96.0)));
	TestFalse(TEXT("a room far to the side"), AcGroundWindow::WantsRoom(0x1010, FVector2D(100.0, 185.0)));

	// Looking north, what was to the side is ahead.
	AcGroundWindow::SetScene(1, {Place(-90.0)});
	TestTrue(TEXT("looking north, the north block"), AcGroundWindow::WantsPlacements(0x1011));
	TestFalse(TEXT("and not the south one"), AcGroundWindow::WantsPlacements(0x100F));
	TestTrue(TEXT("and the room to the north"), AcGroundWindow::WantsRoom(0x1010, FVector2D(100.0, 185.0)));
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
	{
		FAcOtherPipelinesHold Hold;
		Hold.Update(true, false, 100.0);
		TestTrue(TEXT("held while the first place builds"), FAcOtherPipelinesHold::IsHeld() && GetThreshold() == 2);
		Hold.Update(false, false, 120.0);
		TestTrue(TEXT("as before once it stands"), !FAcOtherPipelinesHold::IsHeld() && GetThreshold() == Before);
		Hold.Update(true, false, 130.0);
		TestFalse(TEXT("the next place holds nothing back"), FAcOtherPipelinesHold::IsHeld());

		Hold.Update(false, true, 140.0);
		TestTrue(TEXT("held on the way in"), FAcOtherPipelinesHold::IsHeld());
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
	}
	{
		FAcOtherPipelinesHold Hold;
		Hold.Update(true, false, 400.0);
	}
	TestTrue(TEXT("nor a scene that ends"), !FAcOtherPipelinesHold::IsHeld() && GetThreshold() == Before);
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

	// Server-list and no-history planning (#9798).
	{
		FAcCharacterSceneGrounds::FPlanInput Fresh;
		Fresh.ShownHeritage = 1u;
		Fresh.SceneRadius = 1;
		Fresh.EntryRadius = 8;
		Fresh.bBeforeList = true;
		const TArray<FAcCharacterSceneGrounds::FArea> Areas = FAcCharacterSceneGrounds::PlanAreas(Fresh);
		TestTrue(TEXT("no history plans starting towns and creator places"), Areas.Num() >= 11);
		if (Areas.Num() >= 6)
		{
			TestEqual(TEXT("first starting town is Holtburg"), Areas[0].Landblock, static_cast<uint32>(AcCharacterSceneSpots::Find(1).Landblock));
			TestEqual(TEXT("second starting town is Yaraq"), Areas[1].Landblock, static_cast<uint32>(AcCharacterSceneSpots::Find(2).Landblock));
			TestEqual(TEXT("third starting town is Shoushi"), Areas[2].Landblock, static_cast<uint32>(AcCharacterSceneSpots::Find(3).Landblock));
			TestEqual(TEXT("fourth starting town is Sanamar"), Areas[3].Landblock, static_cast<uint32>(AcCharacterSceneSpots::Find(4).Landblock));
			TestEqual(TEXT("first creator place after towns is Umbraen"), Areas[4].Landblock, static_cast<uint32>(AcCharacterSceneSpots::Find(5).Landblock));
			TestEqual(TEXT("next creator place is Gear Knight"), Areas[5].Landblock, static_cast<uint32>(AcCharacterSceneSpots::Find(6).Landblock));
		}
		for (const FAcCharacterSceneGrounds::FArea& Area : Areas)
		{
			TestEqual(TEXT("no-history requests stay at medium priority"), Area.Priority, EPSOPrecachePriority::Medium);
			TestEqual(TEXT("no-history requests use scene radius"), Area.Radius, 1);
		}
	}
	{
		const FAcCharacterSceneSpot* Holtburg = &AcCharacterSceneSpots::Find(1);
		const TArray<const FAcCharacterSceneSpot*> Wanted = {Holtburg};
		FAcCharacterSceneGrounds::FPlanInput Returning;
		Returning.EntryLandblock = 0x7C62u;
		Returning.EntryRadius = 8;
		Returning.ShownHeritage = 1u;
		Returning.SceneRadius = 1;
		Returning.WantedPlaces = Wanted;
		Returning.bBeforeList = true;
		const TArray<FAcCharacterSceneGrounds::FArea> OnList = FAcCharacterSceneGrounds::PlanAreas(Returning);
		TestEqual(TEXT("returning player on server list plans entry plus wanted"), OnList.Num(), 2);
		if (OnList.Num() == 2)
		{
			TestEqual(TEXT("entry landblock comes first"), OnList[0].Landblock, 0x7C62u);
			TestEqual(TEXT("entry uses player radius"), OnList[0].Radius, 8);
			TestFalse(TEXT("entry scans all directions without camera frustum filter"), OnList[0].View.IsSet());
			TestEqual(TEXT("server list keeps entry at medium priority"), OnList[0].Priority, EPSOPrecachePriority::Medium);
			TestEqual(TEXT("wanted place follows at medium priority"), OnList[1].Priority, EPSOPrecachePriority::Medium);
			TestTrue(TEXT("scene place carries its camera view to skip behind-camera grounds"), OnList[1].View.IsSet());
		}
		Returning.bBeforeList = false;
		const TArray<FAcCharacterSceneGrounds::FArea> AtSelect = FAcCharacterSceneGrounds::PlanAreas(Returning);
		if (TestEqual(TEXT("character select plans entry plus wanted"), AtSelect.Num(), 2))
		{
			TestEqual(TEXT("character select raises entry to high priority"), AtSelect[0].Priority, EPSOPrecachePriority::High);
		}
		Returning.bBeforeList = true;
		Returning.bUsesOtherDats = true;
		TestTrue(TEXT("server with its own DATs gets no requests"), FAcCharacterSceneGrounds::PlanAreas(Returning).IsEmpty());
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
	// Switching from a played account to an unplayed account invalidates immediately during settle and
	// clears prior wanted places so the starting-town fallback applies (#9798).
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

		// Once settled, the new choice becomes current again and clearing prior wanted places restores
		// the starting-town fallback.
		Finder.Follow(Lobby, []() { return FString(); }, 1.1 + FAcLastPlayedLookFinder::SettleSeconds + 0.1);
		TestTrue(TEXT("finder is current again once switched account settles"), Finder.IsCurrent());
		TestNull(TEXT("unplayed account has no last-played look"), Finder.Get());

		FAcCharacterScenePlaces Places;
		Places.Show(&AcCharacterSceneSpots::Find(1));
		Places.Want({&AcCharacterSceneSpots::Find(2)}, 2);
		TestEqual(TEXT("prior session left wanted places"), Places.GetWanted().Num(), 1);
		Places.Want({}, 2);
		FAcCharacterSceneGrounds::FPlanInput AfterSwitch;
		AfterSwitch.ShownHeritage = 1u;
		AfterSwitch.SceneRadius = 1;
		AfterSwitch.EntryRadius = 8;
		AfterSwitch.WantedPlaces = Places.GetWanted();
		AfterSwitch.bBeforeList = true;
		const TArray<FAcCharacterSceneGrounds::FArea> Areas = FAcCharacterSceneGrounds::PlanAreas(AfterSwitch);
		TestTrue(TEXT("clearing prior wanted places restores starting-town fallback"), Areas.Num() >= 11 &&
			Areas[0].Landblock == static_cast<uint32>(AcCharacterSceneSpots::Find(1).Landblock) &&
			Areas[1].Landblock == static_cast<uint32>(AcCharacterSceneSpots::Find(2).Landblock));
	}
	// Cancelling a pending load on plan invalidation (selection switch, empty areas, or phase/priority change)
	// discards the handle and removes it from Asked so the old plan's ground cannot compile at stale priority (#9798).
	{
		const FSoftObjectPath GroundPath(TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/"
			"MI_AcSurfaceTerrain_Common_Ultra.MI_AcSurfaceTerrain_Common_Ultra"));
		const TArray<FAcCharacterSceneGrounds::FArea> ServerListAreas = {{0x7C62u, 8, EPSOPrecachePriority::Medium}};
		const TArray<FAcCharacterSceneGrounds::FArea> CharacterListAreas = {{0x7C62u, 8, EPSOPrecachePriority::High}};
		FAcCharacterSceneGrounds Grounds;
		Grounds.BeginLoad(GroundPath, EPSOPrecachePriority::Medium, ServerListAreas);
		TestTrue(TEXT("pending load is tracked before cancellation"), Grounds.Loading.IsValid() && Grounds.Asked.Contains(GroundPath));
		Grounds.CancelPendingLoad();
		TestFalse(TEXT("cancellation clears pending load"), Grounds.Loading.IsValid());
		TestFalse(TEXT("cancellation removes unrequested ground from Asked"), Grounds.Asked.Contains(GroundPath));

		UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Surface = NewObject<UStaticMeshComponent>(Actor);

		// Unchanged areas do not cancel a pending load (under -nullrhi Loading stays pending; under -RenderOffscreen
		// with an already-resident asset Update advances it into Current without removing it from Asked, #9879).
		Grounds.BeginLoad(GroundPath, EPSOPrecachePriority::Medium, ServerListAreas);
		Grounds.Update(*Streamer, *Scenery, *Surface, ServerListAreas);
		TestTrue(TEXT("unchanged plan keeps ground in Asked"), Grounds.Asked.Contains(GroundPath));
		TestTrue(TEXT("unchanged plan keeps pending load or advances it"),
			Grounds.Loading.IsValid() || Grounds.Current.IsValid());
		Grounds.Reset();

		// Changing priority/phase (server list -> character select) cancels a pending load before consuming it.
		Grounds.BeginLoad(GroundPath, EPSOPrecachePriority::Medium, ServerListAreas);
		Grounds.Update(*Streamer, *Scenery, *Surface, CharacterListAreas);
		TestFalse(TEXT("phase/priority change cancels stale server-list load"), Grounds.Loading.IsValid());
		TestFalse(TEXT("phase/priority change removes ground from Asked so High priority can request it"), Grounds.Asked.Contains(GroundPath));

		// Passing an empty plan to Update (e.g. switching to a custom-DAT server) also cancels any pending load.
		Grounds.BeginLoad(GroundPath, EPSOPrecachePriority::High, CharacterListAreas);
		TestTrue(TEXT("pending load restarts cleanly after prior cancellation"), Grounds.Loading.IsValid() && Grounds.Asked.Contains(GroundPath));
		Grounds.Update(*Streamer, *Scenery, *Surface, {});
		TestFalse(TEXT("empty plan cancels pending load"), Grounds.Loading.IsValid());
		TestFalse(TEXT("empty plan removes unrequested ground from Asked"), Grounds.Asked.Contains(GroundPath));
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
	return true;
}

#endif
