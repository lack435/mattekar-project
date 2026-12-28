#include "AcItemStudio.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcItemReplacement.h"
#include "Tests/AcItemTestPayload.h"
#include "AcItemStudioMotion.h"
#include "AcItemStudioPalette.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "ImageCore.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

using AcItemStudio::ESide;

/** The picture of one side alone. */
static const TArray<ESide> GAcRemasteredPanel{ESide::Remastered};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemStudioPickTest,
	"AcBridge.Items.StudioPick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A mark comes from a ray through the picture into the committed payload: the picture's centre looks at the
// item's centre, which on a dagger seen face-on is solid blade, and a corner of the picture is empty background.
bool FAcItemStudioPickTest::RunTest(const FString&)
{
	if (!HasAcItemTestPayload(*this, AcItemReplacement::FindItem(TEXT("dagger"))))
	{
		return !HasAnyErrors();
	}
	AcItemStudio::FOptions Options;
	Options.Item = TEXT("dagger");
	Options.Side = AcItemStudio::ESide::Remastered;
	Options.Yaw = 0.0;
	Options.Pitch = 0.0;
	AcItemStudio::FMark Mark;
	TestTrue(TEXT("the centre of the picture hits the dagger"), AcItemStudio::Pick(Options, FVector2D(0.5, 0.5), GAcRemasteredPanel, Mark));
	TestTrue(TEXT("on the Remastered mesh"), Mark.Side == AcItemStudio::ESide::Remastered);
	TestTrue(TEXT("a payload triangle"), Mark.Triangle >= 0);
	TestTrue(TEXT("a surface normal"), Mark.Normal.IsNormalized());
	AcItemStudio::FMark Missed;
	TestFalse(TEXT("a corner of the picture misses"), AcItemStudio::Pick(Options, FVector2D(0.02, 0.02), GAcRemasteredPanel, Missed));
	TestFalse(TEXT("an unknown item picks nothing"), AcItemStudio::Pick([] {
		AcItemStudio::FOptions Unknown;
		Unknown.Item = TEXT("no-such-item");
		return Unknown;
	}(), FVector2D(0.5, 0.5), GAcRemasteredPanel, Missed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemStudioBatchListTest,
	"AcBridge.Items.StudioBatchList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The studio's batch list narrows its items to one remaster batch: batch-02's list has the spear and not the
// batch-01 long sword, and no batch lists everything.
bool FAcItemStudioBatchListTest::RunTest(const FString&)
{
	TestTrue(TEXT("batch-02 is a listed batch"), AcItemStudio::ListBatches().Contains(TEXT("batch-02")));
	const TArray<FString> Batch = AcItemStudio::ListItemNames(TEXT("batch-02"));
	TestTrue(TEXT("batch-02 lists the spear"), Batch.Contains(TEXT("spear")));
	TestFalse(TEXT("batch-02 does not list the long sword"), Batch.Contains(TEXT("long-sword")));
	TestTrue(TEXT("no batch lists every item"), AcItemStudio::ListItemNames().Num() > Batch.Num());
	TestTrue(TEXT("an unknown batch lists nothing"), AcItemStudio::ListItemNames(TEXT("no-such-batch")).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemStudioPaletteTest,
	"AcBridge.Items.StudioPalette",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A composed loot palette (tools/items/loot_palette.py's JSON) reads as the colours the client would hold, and
// anything that is not one is refused rather than drawn: a palette the regions view cannot show is refused too.
bool FAcItemStudioPaletteTest::RunTest(const FString&)
{
	FString Json = TEXT("{\"palette_template\": 14, \"shade\": 0.0, \"wcid\": 359, \"name\": \"War Hammer\", \"colors\": [");
	for (int32 Index = 0; Index < 2048; ++Index)
	{
		Json += FString::Printf(TEXT("%s%u"), Index > 0 ? TEXT(",") : TEXT(""), 0xFF000000u | static_cast<uint32>(Index));
	}
	Json += TEXT("]}");
	FAcLootPalette Palette;
	FString Error;
	if (TestTrue(FString::Printf(TEXT("a composed palette parses (%s)"), *Error), AcParseLootPalette(Json, Palette, Error)))
	{
		TestEqual(TEXT("as 2048 colours"), Palette.Colors.Num(), 2048);
		TestEqual(TEXT("ARGB with alpha high"), Palette.Colors[2047], 0xFF0007FFu);
		TestTrue(TEXT("its note names the weenie"), Palette.Description.Contains(TEXT("War Hammer (wcid 359)")));
	}
	TestTrue(TEXT("a palette without texture changes changes none"), Palette.TextureChanges.IsEmpty());
	// The ClothingBase's texture changes (#3342), by old texture; one with an unset side is skipped, as in game.
	FAcLootPalette Changed;
	if (TestTrue(TEXT("a palette with texture changes parses"), AcParseLootPalette(TEXT("{\"colors\": [1], "
		"\"texture_changes\": [{\"part\": 0, \"old\": 83894458, \"new\": 83889688}, {\"part\": 1, \"old\": 0, \"new\": 5}]}"),
		Changed, Error)))
	{
		TestEqual(TEXT("one texture change"), Changed.TextureChanges.Num(), 1);
		TestEqual(TEXT("old -> new"), Changed.TextureChanges.FindRef(0x050020BAu), 0x05000E18u);
		TestTrue(TEXT("its note counts the change"), Changed.Description.Contains(TEXT("1 texture change")));
	}
	// A weenie without a palette (loot_palette.py --textures): texture changes, no colours.
	FAcLootPalette Alone;
	if (TestTrue(TEXT("texture changes alone parse"), AcParseLootPalette(TEXT("{\"wcid\": 27350, \"texture_changes\": "
		"[{\"part\": 0, \"old\": 83893670, \"new\": 83893669}, {\"part\": 0, \"old\": 83893669, \"new\": 83893668}]}"),
		Alone, Error)))
	{
		TestTrue(TEXT("with no colours"), Alone.Colors.IsEmpty());
		TestEqual(TEXT("each change by its old texture"), Alone.TextureChanges.FindRef(0x05001DA5u), 0x05001DA4u);
		TestTrue(TEXT("its note says no palette"), Alone.Description.StartsWith(TEXT("no palette")));
	}
	for (const TCHAR* Bad : {TEXT("not json"), TEXT("{}"), TEXT("{\"colors\": []}"), TEXT("{\"colors\": [-1]}"),
		TEXT("{\"colors\": [4294967296]}"), TEXT("{\"colors\": [1.5]}"), TEXT("{\"colors\": [\"0xFF000000\"]}"),
		TEXT("{\"colors\": [1], \"texture_changes\": [{\"old\": 1}]}"),
		TEXT("{\"colors\": [1], \"texture_changes\": [{\"old\": -1, \"new\": 2}]}"),
		TEXT("{\"colors\": 1, \"texture_changes\": []}"), TEXT("{\"colors\": [1], \"texture_changes\": {}}")})
	{
		FAcLootPalette Refused;
		TestFalse(FString::Printf(TEXT("refused: %s"), Bad), AcParseLootPalette(Bad, Refused, Error));
	}

	// The picker's list (loot_palette.py --list): each template with ACE's name, or none.
	TArray<AcItemStudio::FPaletteChoice> Choices;
	if (TestTrue(TEXT("a palette list parses"), AcParseLootPaletteTemplates(
		TEXT("{\"templates\": [{\"id\": 2, \"name\": \"Blue\"}, {\"id\": 90, \"name\": \"\"}]}"), Choices, Error)))
	{
		TestEqual(TEXT("both templates"), Choices.Num(), 2);
		TestTrue(TEXT("by id and name"), Choices.Num() == 2 && Choices[0].Template == 2 && Choices[0].Name == TEXT("Blue")
			&& Choices[1].Template == 90 && Choices[1].Name.IsEmpty());
	}
	TestFalse(TEXT("a template without an id is refused"),
		AcParseLootPaletteTemplates(TEXT("{\"templates\": [{\"name\": \"Blue\"}]}"), Choices, Error));

	AcItemStudio::FOptions Options;
	Options.Item = TEXT("dagger");
	Options.Palette = 14;
	Options.View = AcItemStudio::EView::Regions;
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	FImage Image;
	bool bPending = false;
	TestFalse(TEXT("a palette with the regions view is refused"), AcItemStudio::Render(*World, Options, Image, Error, bPending));
	TestFalse(TEXT("without composing anything"), bPending);
	World->DestroyWorld(false);
	TestTrue(TEXT("the stem names the palette"), AcItemStudio::DefaultStem(Options).EndsWith(TEXT("_p14")));
	Options.View = AcItemStudio::EView::Lit;
	Options.Palette = INDEX_NONE;
	Options.Wcid = 27350;
	TestTrue(TEXT("the stem names a weenie drawn without a palette"), AcItemStudio::DefaultStem(Options).EndsWith(TEXT("_w27350")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemStudioPickLodTest,
	"AcBridge.Items.StudioPickLod",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A mark lands on the LOD the studio draws: the committed long sword is a two-LOD payload (detail, then budget),
// both framed from the same camera; a LOD the payload does not have picks nothing.
bool FAcItemStudioPickLodTest::RunTest(const FString&)
{
	if (!HasAcItemTestPayload(*this, AcItemReplacement::FindItem(TEXT("long-sword"))))
	{
		return !HasAnyErrors();
	}
	AcItemStudio::FOptions Options;
	Options.Item = TEXT("long-sword");
	Options.Side = AcItemStudio::ESide::Remastered;
	Options.Yaw = 0.0;
	Options.Pitch = 0.0;
	AcItemStudio::FMark Detail;
	AcItemStudio::FMark Budget;
	TestTrue(TEXT("the detail LOD is picked"), AcItemStudio::Pick(Options, FVector2D(0.5, 0.5), GAcRemasteredPanel, Detail));
	Options.Lod = 1;
	TestTrue(TEXT("the budget LOD is picked"), AcItemStudio::Pick(Options, FVector2D(0.5, 0.5), GAcRemasteredPanel, Budget));
	TestTrue(TEXT("both LODs are hit at about the same spot"), Detail.Position.Equals(Budget.Position, 1.0));
	TestTrue(TEXT("the budget mark is a budget-LOD triangle"), Budget.Triangle >= 0 && Budget.Triangle < 3000);
	Options.Lod = 2;
	AcItemStudio::FMark Missed;
	TestFalse(TEXT("a payload has no LOD past its budget LOD"), AcItemStudio::Pick(Options, FVector2D(0.5, 0.5), GAcRemasteredPanel, Missed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemStudioIsolationTest,
	"AcBridge.Items.StudioIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The studio's own lights are the only light on the item: a strong world sun leaves the shot unchanged. Registering
// a scene capture resets its show flags, so isolation set before registering was silently lost and the world's
// sun and sky ambient lit every shot (blown out in a dungeon, the presets doing nothing).
bool FAcItemStudioIsolationTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the studio's materials never compile, so its shots are skipped"));
		return true;
	}
	if (!HasAcItemTestPayload(*this, AcItemReplacement::FindItem(TEXT("dagger"))))
	{
		return !HasAnyErrors();
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	// A context, so the studio can destroy what each render spawns.
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	AcItemStudio::FOptions Options;
	Options.Item = TEXT("dagger");
	Options.Side = AcItemStudio::ESide::Remastered;
	Options.Size = 256;
	FImage Before;
	FImage After;
	FString Error;
	bool bPending = false;
	const bool bRenderedBefore = AcItemStudio::Render(*World, Options, Before, Error, bPending);
	TestTrue(FString::Printf(TEXT("the studio renders without a world light (%s)"), *Error), bRenderedBefore);
	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-50.0, 30.0, 0.0));
	if (UDirectionalLightComponent* Light = Sun ? Cast<UDirectionalLightComponent>(Sun->GetLightComponent()) : nullptr)
	{
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensity(50.0f);
	}
	const bool bRenderedAfter = AcItemStudio::Render(*World, Options, After, Error, bPending);
	TestTrue(FString::Printf(TEXT("the studio renders under a world sun (%s)"), *Error), bRenderedAfter);
	if (bRenderedBefore && bRenderedAfter && TestEqual(TEXT("same size"), After.GetNumPixels(), Before.GetNumPixels()))
	{
		const TArrayView64<FColor> BeforePixels = Before.AsBGRA8();
		const TArrayView64<FColor> AfterPixels = After.AsBGRA8();
		int64 Changed = 0;
		for (int64 Index = 0; Index < BeforePixels.Num(); ++Index)
		{
			const FColor& A = BeforePixels[Index];
			const FColor& B = AfterPixels[Index];
			if (FMath::Abs(A.R - B.R) + FMath::Abs(A.G - B.G) + FMath::Abs(A.B - B.B) > 6)
			{
				++Changed;
			}
		}
		TestTrue(FString::Printf(TEXT("the world sun does not reach the studio (%lld pixels changed)"), Changed),
			Changed < BeforePixels.Num() / 200);
	}
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemStudioCandidateTest,
	"AcBridge.Items.StudioCandidate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A candidate under review shows beside the accepted payload, from the same camera, and an item with only a
// candidate is listed and drawn alone. The candidates are copies of the committed dagger payload in a scratch
// root, so the dagger's two panels must match and the player's own candidates are never touched.
bool FAcItemStudioCandidateTest::RunTest(const FString&)
{
	if (!HasAcItemTestPayload(*this, 0x0200012Fu))
	{
		return !HasAnyErrors();
	}
	constexpr uint32 Dagger = 0x0200012F;
	constexpr uint32 NewItem = 0x02FFFF01;
	constexpr uint32 RetailItem = 0x02FFFF02;
	const FString Payload = AcItemReplacement::FindPayload(Dagger);
	if (!TestFalse(TEXT("the dagger has a committed payload"), Payload.IsEmpty()))
	{
		return false;
	}
	const FString Root = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("StudioCandidateTest"),
		FGuid::NewGuid().ToString());
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	const bool bCopied = Files.CopyDirectoryTree(*FPaths::Combine(Root, TEXT("dagger")), *Payload, true)
		&& Files.CopyDirectoryTree(*FPaths::Combine(Root, TEXT("studio-candidate-test")), *Payload, true)
		&& FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"version\": 1, \"items\": ["
			"{\"setup_id\": \"0x%08X\", \"directory\": \"dagger\"},"
			"{\"setup_id\": \"0x%08X\", \"directory\": \"studio-candidate-test\", \"batch\": \"batch-test\"},"
			"{\"setup_id\": \"0x%08X\", \"directory\": \"studio-retail-test\", \"batch\": \"batch-test\", \"retail\": true}]}"),
			Dagger, NewItem, RetailItem), *FPaths::Combine(Root, TEXT("registrations.json")));
	if (!TestTrue(TEXT("the scratch candidates are written"), bCopied))
	{
		IFileManager::Get().DeleteDirectory(*Root, false, true);
		return false;
	}
	AcItemReplacement::SetCandidateRootForTest(Root);
	ON_SCOPE_EXIT
	{
		AcItemReplacement::SetCandidateRootForTest(FString());
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	};

	TestFalse(TEXT("the dagger has a candidate"), AcItemReplacement::FindCandidate(Dagger).IsEmpty());
	TestEqual(TEXT("an item with only a candidate resolves by name"),
		AcItemReplacement::FindItem(TEXT("studio-candidate-test")), NewItem);
	TestTrue(TEXT("its payload stays unregistered, so the game never draws it"),
		AcItemReplacement::FindPayload(NewItem).IsEmpty());
	const TArray<FString> Candidates = AcItemStudio::ListItemNames(AcItemStudio::CandidatesBatch);
	TestTrue(TEXT("the candidates list has the dagger"), Candidates.Contains(TEXT("dagger")));
	TestTrue(TEXT("and the new item"), Candidates.Contains(TEXT("studio-candidate-test")));
	TestFalse(TEXT("but not an item without one"), Candidates.Contains(TEXT("long-sword")));
	TestTrue(TEXT("the batch list offers the candidates"), AcItemStudio::ListBatches().Contains(AcItemStudio::CandidatesBatch));
	// A retail-only row (pipeline batch studio) lists the item under its batch with nothing authored to draw.
	TestEqual(TEXT("a retail-only item resolves by name"), AcItemReplacement::FindItem(TEXT("studio-retail-test")), RetailItem);
	TestEqual(TEXT("and by id"), AcItemReplacement::FindItem(TEXT("0x02FFFF02")), RetailItem);
	TestTrue(TEXT("it has no candidate to draw"), AcItemReplacement::FindCandidate(RetailItem).IsEmpty());
	TestTrue(TEXT("its batch lists it"), AcItemStudio::ListItemNames(TEXT("batch-test")).Contains(TEXT("studio-retail-test")));
	TestFalse(TEXT("the candidates list does not"), Candidates.Contains(TEXT("studio-retail-test")));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the studio's materials never compile, so its shots are skipped"));
		return true;
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	AcItemStudio::FOptions Options;
	Options.Item = TEXT("dagger");
	Options.Size = 256;
	Options.Yaw = 0.0;
	Options.Pitch = 0.0;
	FImage Image;
	FString Error;
	bool bPending = false;
	TArray<ESide> Panels;
	// Pipelines that no cache holds yet can outlast the studio's own wait; they go on compiling, so it is tried again.
	bool bRendered = false;
	for (int32 Try = 0; Try < 3 && !bRendered; ++Try)
	{
		bRendered = AcItemStudio::Render(*World, Options, Image, Error, bPending, &Panels);
	}
	// A preview world has no Classic content, so a compare shows the two authored sides.
	if (TestTrue(FString::Printf(TEXT("the compare renders (%s)"), *Error), bRendered))
	{
		TestTrue(TEXT("accepted, then candidate"), Panels == TArray<ESide>{ESide::Remastered, ESide::Candidate});
		TestEqual(TEXT("two panels wide"), static_cast<int32>(Image.SizeX), 2 * Options.Size);
		const TArrayView64<const FColor> Pixels = Image.AsBGRA8();
		int64 Different = 0;
		for (int32 Y = 0; Y < Options.Size; ++Y)
		{
			for (int32 X = 0; X < Options.Size; ++X)
			{
				const FColor& A = Pixels[static_cast<int64>(Y) * Image.SizeX + X];
				const FColor& B = Pixels[static_cast<int64>(Y) * Image.SizeX + Options.Size + X];
				Different += FMath::Abs(A.R - B.R) + FMath::Abs(A.G - B.G) + FMath::Abs(A.B - B.B) > 6 ? 1 : 0;
			}
		}
		TestTrue(FString::Printf(TEXT("a copy of the payload draws like it (%lld pixels differ)"), Different),
			Different < static_cast<int64>(Options.Size) * Options.Size / 200);
		AcItemStudio::FMark Mark;
		TestTrue(TEXT("the candidate panel's centre hits the candidate"),
			AcItemStudio::Pick(Options, FVector2D(0.75, 0.5), Panels, Mark) && Mark.Side == ESide::Candidate);
	}
	Options.Item = TEXT("studio-candidate-test");
	Options.Side = ESide::Remastered;
	TestFalse(TEXT("an item with only a candidate has no accepted side"),
		AcItemStudio::Render(*World, Options, Image, Error, bPending, &Panels));
	Options.Side = ESide::Compare;
	if (TestTrue(FString::Printf(TEXT("its compare renders (%s)"), *Error),
		AcItemStudio::Render(*World, Options, Image, Error, bPending, &Panels)))
	{
		TestTrue(TEXT("the candidate alone"), Panels == TArray<ESide>{ESide::Candidate});
	}
	Options.Item = TEXT("studio-retail-test");
	Options.Side = ESide::Remastered;
	TestFalse(TEXT("a retail-only item has no accepted side"), AcItemStudio::Render(*World, Options, Image, Error, bPending));
	// Its compare is the Classic mesh alone, which a preview world without the player's content cannot draw.
	Options.Side = ESide::Compare;
	TestFalse(TEXT("so its compare has nothing to show here"), AcItemStudio::Render(*World, Options, Image, Error, bPending));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemStudioHoldTest,
	"AcBridge.Items.StudioHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A held item's length points where its pose says, toward its striking end (the end away from the grip), its face
// toward the camera's yaw 0; a swing turns it from above the hold to below it about its face, edge first; a run
// carries it forward and the camera keeps pace with all but the bob.
bool FAcItemStudioHoldTest::RunTest(const FString&)
{
	// A blade along -Z from the grip, its flat across Y.
	const FBox Bounds(FVector(-2.0, -0.4, -80.0), FVector(2.0, 0.4, 12.0));
	FVector Length{FVector::ZeroVector};
	FVector Face{FVector::ZeroVector};
	AcItemStudioMotion::FindAxes(Bounds, Length, Face);
	TestTrue(TEXT("the length runs to the far end"), Length.Equals(FVector(0.0, 0.0, -1.0)));
	TestTrue(TEXT("the face is across the thinnest extent"), FMath::IsNearlyEqual(FMath::Abs(Face.Y), 1.0));
	AcItemStudio::FOptions Options;
	TestTrue(TEXT("raised is a named pose"), AcItemStudio::ParsePose(TEXT("raised"), Options));
	TestTrue(TEXT("which holds the item in the world"), AcItemStudioMotion::IsHeld(Options));
	const FQuat Raised = AcItemStudioMotion::FindHoldRotation(Length, Face, Options);
	const FVector Up55(FMath::Cos(FMath::DegreesToRadians(55.0)), 0.0, FMath::Sin(FMath::DegreesToRadians(55.0)));
	TestTrue(TEXT("raised points the length 55 degrees above level"), Raised.RotateVector(Length).Equals(Up55, 1.0e-6));
	TestTrue(TEXT("with the face toward yaw 0"), Raised.RotateVector(Face).Equals(FVector::RightVector, 1.0e-6));
	TestTrue(TEXT("yaw 0 looks at the face"),
		AcItemStudioMotion::FindEyeDirection(0.0, 0.0).Equals(FVector::RightVector, 1.0e-6));
	TestTrue(TEXT("yaw 90 looks down the length from behind the hand"),
		AcItemStudioMotion::FindEyeDirection(90.0, 0.0).Equals(-FVector::ForwardVector, 1.0e-6));
	Options.PoseRoll = 90.0;
	const FQuat Rolled = AcItemStudioMotion::FindHoldRotation(Length, Face, Options);
	TestTrue(TEXT("a roll keeps the length"), Rolled.RotateVector(Length).Equals(Up55, 1.0e-6));
	TestTrue(TEXT("and turns the face about it"),
		FMath::IsNearlyZero(Rolled.RotateVector(Face) | FVector::RightVector, 1.0e-6));

	TestTrue(TEXT("level is a named pose"), AcItemStudio::ParsePose(TEXT("level"), Options));
	Options.PoseRoll = 0.0;
	TestTrue(TEXT("swing is a motion"), AcItemStudio::ParseMotion(TEXT("swing"), Options.Motion));
	const FQuat Level = AcItemStudioMotion::FindHoldRotation(Length, Face, Options);
	const FVector WorldLength = Level.RotateVector(Length);
	const FVector WorldFace = Level.RotateVector(Face);
	const double Seconds = AcItemStudioMotion::GetSwingSeconds(Options);
	const FVector Start =
		AcItemStudioMotion::Evaluate(Options, WorldLength, WorldFace, 0.0).Rotation.RotateVector(WorldLength);
	const FVector Middle =
		AcItemStudioMotion::Evaluate(Options, WorldLength, WorldFace, Seconds * 0.5).Rotation.RotateVector(WorldLength);
	const FVector End =
		AcItemStudioMotion::Evaluate(Options, WorldLength, WorldFace, Seconds * 2.0).Rotation.RotateVector(WorldLength);
	TestTrue(TEXT("a swing starts above the hold"), Start.Z > 0.8);
	TestTrue(TEXT("passes through it"), Middle.Equals(WorldLength, 1.0e-6));
	TestTrue(TEXT("and ends below it, then holds"), End.Z < -0.8);
	TestTrue(TEXT("in the blade's own plane"), FMath::IsNearlyZero(End | WorldFace, 1.0e-6));
	const AcItemStudioMotion::FMotionPose Before = AcItemStudioMotion::Evaluate(Options, WorldLength, WorldFace, -1.0);
	TestTrue(TEXT("before the motion it is at its start"),
		Before.Rotation.RotateVector(WorldLength).Equals(Start, 1.0e-6));

	TestTrue(TEXT("run is a motion"), AcItemStudio::ParseMotion(TEXT("run"), Options.Motion));
	const AcItemStudioMotion::FMotionPose Run = AcItemStudioMotion::Evaluate(Options, WorldLength, WorldFace, 1.0);
	TestTrue(TEXT("a run carries it along its heading"), Run.Follow.X > 200.0 && FMath::IsNearlyZero(Run.Follow.Y));
	const FVector Unfollowed = Run.Offset - Run.Follow;
	TestTrue(TEXT("the camera keeps pace with all but the bob"),
		FMath::Abs(Unfollowed.Z) <= 3.0 + KINDA_SMALL_NUMBER && FMath::IsNearlyZero(Unfollowed.X));
	AcItemStudio::FOptions Timed;
	Timed.Seek = 0.25;
	Timed.FramesPerSecond = 20.0;
	TestEqual(TEXT("frames are spaced at the frame rate from the seek"), AcItemStudio::GetFrameSeconds(Timed, 3), 0.4);
	// The studio simulates its way to the seek synchronously, so an hour's seek must not stall the editor.
	Timed.Seek = 3600.0;
	TestEqual(TEXT("a seek is bounded"), AcItemStudio::GetFrameSeconds(Timed, 0), 30.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemStudioElementTest,
	"AcBridge.Items.StudioElement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

// An element draws its effect and overlay on the studio item, held level so it falls as in game; Pick still finds the
// held item through the same camera; and a motion returns its frames on one sheet, the item moving between them.
bool FAcItemStudioElementTest::RunTest(const FString&)
{
	if (!HasAcItemTestPayload(*this, AcItemReplacement::FindItem(TEXT("dagger"))))
	{
		return !HasAnyErrors();
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	AcItemStudio::FOptions Options;
	Options.Item = TEXT("dagger");
	Options.Side = ESide::Remastered;
	Options.Size = 256;
	Options.Yaw = 0.0;
	Options.Pitch = 0.0;
	TestTrue(TEXT("level is a named pose"), AcItemStudio::ParsePose(TEXT("level"), Options));
	FImage Bare;
	FImage Frosted;
	FString Error;
	bool bPending = false;
	const bool bBare = AcItemStudio::Render(*World, Options, Bare, Error, bPending);
	TestTrue(FString::Printf(TEXT("the held dagger renders (%s)"), *Error), bBare);
	AcItemStudio::FMark Mark;
	TestTrue(TEXT("the centre of the held shot hits the dagger"),
		AcItemStudio::Pick(Options, FVector2D(0.5, 0.5), GAcRemasteredPanel, Mark));
	TestTrue(TEXT("frost is an element"), AcItemStudio::ParseElement(TEXT("frost"), Options.Element));
	const bool bFrosted = AcItemStudio::Render(*World, Options, Frosted, Error, bPending);
	TestTrue(FString::Printf(TEXT("the frost dagger renders (%s)"), *Error), bFrosted);
	if (bBare && bFrosted && TestEqual(TEXT("same size"), Frosted.GetNumPixels(), Bare.GetNumPixels()))
	{
		const TArrayView64<const FColor> BarePixels = Bare.AsBGRA8();
		const TArrayView64<const FColor> FrostedPixels = Frosted.AsBGRA8();
		int64 Changed = 0;
		for (int64 Index = 0; Index < BarePixels.Num(); ++Index)
		{
			const FColor& A = BarePixels[Index];
			const FColor& B = FrostedPixels[Index];
			Changed += FMath::Abs(A.R - B.R) + FMath::Abs(A.G - B.G) + FMath::Abs(A.B - B.B) > 12 ? 1 : 0;
		}
		TestTrue(FString::Printf(TEXT("the effect draws on the item (%lld pixels changed)"), Changed),
			Changed > BarePixels.Num() / 100);
	}

	TestTrue(TEXT("swing is a motion"), AcItemStudio::ParseMotion(TEXT("swing"), Options.Motion));
	Options.Frames = 4;
	Options.FramesPerSecond = 6.0;
	Options.WarmUp = 0.5;
	FImage Sheet;
	TArray<FImage> Frames;
	if (TestTrue(FString::Printf(TEXT("the swing renders (%s)"), *Error),
		AcItemStudio::Render(*World, Options, Sheet, Error, bPending, nullptr, &Frames)) &&
		TestEqual(TEXT("one image per frame"), Frames.Num(), 4))
	{
		TestEqual(TEXT("two frames across"), static_cast<int32>(Sheet.SizeX), 2 * Options.Size);
		TestEqual(TEXT("two frames down"), static_cast<int32>(Sheet.SizeY), 2 * Options.Size);
		const TArrayView64<const FColor> First = Frames[0].AsBGRA8();
		const TArrayView64<const FColor> Last = Frames[3].AsBGRA8();
		int64 Moved = 0;
		for (int64 Index = 0; Index < First.Num(); ++Index)
		{
			Moved += FMath::Abs(First[Index].G - Last[Index].G) > 12 ? 1 : 0;
		}
		TestTrue(FString::Printf(TEXT("the blade moves through the swing (%lld pixels changed)"), Moved),
			Moved > First.Num() / 100);
	}
	TestFalse(TEXT("a motion has no one camera to pick through"),
		AcItemStudio::Pick(Options, FVector2D(0.5, 0.5), GAcRemasteredPanel, Mark));
	return true;
}

#endif
