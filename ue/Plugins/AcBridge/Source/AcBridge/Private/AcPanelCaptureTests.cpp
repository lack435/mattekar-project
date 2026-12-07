#include "AcPanelCapture.h"
#include "AcScreenshot.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "AcHudLayoutTestViewport.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPanelCaptureFrameMappingTest,
	"Mattekar.UI.PanelCapture.FrameMapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPanelCaptureFrameMappingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPanelCapture;

	// An integer viewport origin maps Slate absolute space onto frame pixels one to one.
	const FFrameOrigin Whole = ComputeFrameOrigin(FVector2D(100.0, 50.0), FVector2D(0.0, 0.0),
		FVector2D(1920.0, 1080.0));
	TestEqual(TEXT("integer origin"), Whole.OriginAbsolute, FVector2D(100.0, 50.0));
	TestEqual(TEXT("integer size"), Whole.ExpectedSize, FIntPoint(1920, 1080));
	const FPixelCrop Identity = OffsetAbsoluteToFrame(FSlateRect(300.0f, 250.0f, 400.0f, 300.0f),
		Whole.OriginAbsolute, Whole.ExpectedSize, 0.0f);
	TestEqual(TEXT("identity crop"), Identity.Rect, FIntRect(200, 200, 300, 250));
	TestFalse(TEXT("identity crop is not clipped"), Identity.bClipped);
	const FIntRect Embedded = AcScreenshot::GetViewportPixelRect(FVector2D(7.0, 161.75), FVector2D(1024.0, 768.25));
	TestEqual(TEXT("the embedded 1024 by 768 crop starts at its painted edge"), Embedded, FIntRect(7, 162, 1031, 930));

	// Crop the snapped viewport quad. In an embedded viewport its fractional origin and extent
	// must be rounded at the two edges independently.
	const FFrameOrigin Fractional = ComputeFrameOrigin(FVector2D(100.6, 40.3), FVector2D(0.0, 0.0),
		FVector2D(1919.7, 1080.0));
	TestEqual(TEXT("fractional origin snaps to the painted edge"), Fractional.OriginAbsolute, FVector2D(101.0, 40.0));
	TestEqual(TEXT("far edge sets the width"), Fractional.ExpectedSize, FIntPoint(1919, 1080));
	const FPixelCrop Shifted = OffsetAbsoluteToFrame(FSlateRect(300.6f, 140.3f, 400.6f, 240.3f),
		Fractional.OriginAbsolute, Fractional.ExpectedSize, 0.0f);
	TestEqual(TEXT("the panel crop covers the fractional near edge"), Shifted.Rect.Min, FIntPoint(199, 100));
	TestEqual(TEXT("its far edge covers the partly touched pixel"), Shifted.Rect.Max, FIntPoint(300, 201));

	// The window position is kept exactly; the crop is relative to its back buffer.
	const FFrameOrigin InWindow = ComputeFrameOrigin(FVector2D(111.1, 20.9), FVector2D(10.5, 0.0),
		FVector2D(800.0, 600.0));
	TestEqual(TEXT("window-relative snapping"), InWindow.OriginAbsolute, FVector2D(111.5, 21.0));
	const FFrameOrigin Resized = ComputeFrameOrigin(FVector2D(10.2, 21.7), FVector2D::ZeroVector,
		FVector2D(799.4, 599.5));
	TestEqual(TEXT("resize uses the remapped pixel extent"), Resized.ExpectedSize, FIntPoint(800, 599));

	// The snapped 1919-wide frame keeps its last column for a panel reaching the right edge.
	const FPixelCrop RightEdge = OffsetAbsoluteToFrame(FSlateRect(1900.0f, 40.0f, 2019.7f, 50.0f),
		Fractional.OriginAbsolute, Fractional.ExpectedSize, 0.0f);
	TestEqual(TEXT("the last full column is kept"), RightEdge.Rect, FIntRect(1799, 0, 1919, 10));

	// Padding grows every side.
	const FPixelCrop Padded = OffsetAbsoluteToFrame(FSlateRect(300.0f, 250.0f, 400.0f, 300.0f),
		Whole.OriginAbsolute, Whole.ExpectedSize, 8.0f);
	TestEqual(TEXT("8 px of padding on each side"), Padded.Rect, FIntRect(192, 192, 308, 258));

	// Partial overlap is clamped and says so.
	const FPixelCrop Partial = OffsetAbsoluteToFrame(FSlateRect(50.0f, 60.0f, 150.0f, 100.0f),
		Whole.OriginAbsolute, Whole.ExpectedSize, 0.0f);
	TestEqual(TEXT("partial overlap is clamped"), Partial.Rect, FIntRect(0, 10, 50, 50));
	TestTrue(TEXT("partial overlap is clipped"), Partial.bClipped);

	// Wholly outside the frame: nothing to cut.
	const FPixelCrop Outside = OffsetAbsoluteToFrame(FSlateRect(3000.0f, 60.0f, 3100.0f, 100.0f),
		Whole.OriginAbsolute, Whole.ExpectedSize, 0.0f);
	TestTrue(TEXT("a rect outside the frame is empty"), Outside.Rect.IsEmpty());
	TestTrue(TEXT("a rect outside the frame is clipped"), Outside.bClipped);

	// Float noise on an edge does not grow the crop by a pixel.
	const FPixelCrop Noisy = OffsetAbsoluteToFrame(FSlateRect(199.9999f, 99.9999f, 299.9999f, 199.9999f),
		FVector2D(0.0, 0.0), FIntPoint(1000, 1000), 0.0f);
	TestEqual(TEXT("edges at 299.9999 stay at 300"), Noisy.Rect, FIntRect(200, 100, 300, 200));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPanelCaptureCropTest,
	"Mattekar.UI.PanelCapture.Crop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPanelCaptureCropTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FIntPoint FrameSize(5, 4);
	TArray<FColor> Frame;
	for (int32 Y = 0; Y < FrameSize.Y; ++Y)
	{
		for (int32 X = 0; X < FrameSize.X; ++X)
		{
			Frame.Add(FColor(static_cast<uint8>(X), static_cast<uint8>(Y), 7, 255));
		}
	}
	TArray<FColor> Pixels;
	TestTrue(TEXT("an in-bounds crop succeeds"),
		AcPanelCapture::CropPixels(Frame, FrameSize, FIntRect(1, 1, 4, 3), Pixels));
	const FColor Expected[] = {
		FColor(1, 1, 7, 255), FColor(2, 1, 7, 255), FColor(3, 1, 7, 255),
		FColor(1, 2, 7, 255), FColor(2, 2, 7, 255), FColor(3, 2, 7, 255),
	};
	TestEqual(TEXT("exactly the 6 pixels"), Pixels.Num(), 6);
	for (int32 Index = 0; Index < Pixels.Num() && Index < 6; ++Index)
	{
		TestEqual(FString::Printf(TEXT("pixel %d in row order"), Index), Pixels[Index], Expected[Index]);
	}

	const FIntRect Rejected[] = {
		FIntRect(2, 2, 2, 3),   // empty
		FIntRect(3, 2, 6, 4),   // past the right edge
		FIntRect(-1, 0, 2, 2),  // before the left edge
		FIntRect(0, 3, 2, 5),   // past the bottom
	};
	for (const FIntRect& Rect : Rejected)
	{
		TestFalse(FString::Printf(TEXT("%s is rejected"), *Rect.ToString()),
			AcPanelCapture::CropPixels(Frame, FrameSize, Rect, Pixels));
		TestTrue(FString::Printf(TEXT("%s leaves nothing out"), *Rect.ToString()), Pixels.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPanelCaptureManifestTest,
	"Mattekar.UI.PanelCapture.Manifest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPanelCaptureManifestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcPanelCapture::FManifest Manifest;
	Manifest.Name = TEXT("cap_inv");
	Manifest.Dir = TEXT("C:/Saved/Screenshots/WindowsEditor/panels/cap_inv");
	Manifest.FramePx = FIntPoint(1677, 885);
	Manifest.World = TEXT("PIE");
	AcPanelCapture::FManifestPanel Inventory;
	Inventory.Id = TEXT("Inventory");
	Inventory.File = TEXT("Inventory.png");
	Inventory.RectPx = FIntRect(1021, 71, 1644, 628);
	Inventory.RectUnits = FBox2D(FVector2D(1246.6, 86.7), FVector2D(2007.3, 766.8));
	Inventory.ZOrder = 8;
	Manifest.Panels.Add(Inventory);
	AcPanelCapture::FManifestPanel Combat;
	Combat.Id = TEXT("Chat.Combat");
	Combat.File = TEXT("Chat_Combat.png");
	Combat.RectPx = FIntRect(0, 700, 400, 885);
	Combat.bClipped = true;
	Manifest.Panels.Add(Combat);
	AcPanelCapture::FManifestSkip Skip;
	Skip.Id = TEXT("Radar");
	Skip.Reason = TEXT("offscreen");
	Manifest.Skipped.Add(Skip);
	// ADR 0046 P3-17a: the docked group of a target, cropped whole.
	AcPanelCapture::FManifestPair Pair;
	Pair.Id = TEXT("ExternalContainer");
	Pair.Host = TEXT("Inventory");
	Pair.File = TEXT("ExternalContainer_pair.png");
	Pair.RectPx = FIntRect(552, 24, 1312, 894);
	Manifest.Pairs.Add(Pair);

	const FString Json = AcPanelCapture::ManifestToJson(Manifest);
	bool bAscii = true;
	for (const TCHAR Ch : Json)
	{
		bAscii &= Ch < 128;
	}
	TestTrue(TEXT("the manifest is pure ASCII"), bAscii);

	TSharedPtr<FJsonObject> Parsed;
	if (!TestTrue(TEXT("the manifest parses"),
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Parsed) && Parsed.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("name"), Parsed->GetStringField(TEXT("name")), FString(TEXT("cap_inv")));
	TestEqual(TEXT("dir"), Parsed->GetStringField(TEXT("dir")), Manifest.Dir);
	TestEqual(TEXT("frame"), Parsed->GetStringField(TEXT("frame")), FString(TEXT("_frame.png")));
	TestEqual(TEXT("world"), Parsed->GetStringField(TEXT("world")), FString(TEXT("PIE")));
	const TArray<TSharedPtr<FJsonValue>>& FramePx = Parsed->GetArrayField(TEXT("frame_px"));
	TestTrue(TEXT("frame_px"), FramePx.Num() == 2 && FramePx[0]->AsNumber() == 1677 && FramePx[1]->AsNumber() == 885);

	const TArray<TSharedPtr<FJsonValue>>& Panels = Parsed->GetArrayField(TEXT("panels"));
	if (!TestEqual(TEXT("two panels"), Panels.Num(), 2))
	{
		return false;
	}
	const TSharedPtr<FJsonObject> First = Panels[0]->AsObject();
	TestEqual(TEXT("panel id"), First->GetStringField(TEXT("id")), FString(TEXT("Inventory")));
	TestEqual(TEXT("panel file"), First->GetStringField(TEXT("file")), FString(TEXT("Inventory.png")));
	const TArray<TSharedPtr<FJsonValue>>& RectPx = First->GetArrayField(TEXT("rect_px"));
	TestTrue(TEXT("rect_px is x, y, w, h"), RectPx.Num() == 4 && RectPx[0]->AsNumber() == 1021 &&
		RectPx[1]->AsNumber() == 71 && RectPx[2]->AsNumber() == 623 && RectPx[3]->AsNumber() == 557);
	const TArray<TSharedPtr<FJsonValue>>& RectUnits = First->GetArrayField(TEXT("rect_units"));
	TestTrue(TEXT("rect_units is x, y, w, h to 0.1"), RectUnits.Num() == 4 &&
		FMath::IsNearlyEqual(RectUnits[0]->AsNumber(), 1246.6, 1e-6) &&
		FMath::IsNearlyEqual(RectUnits[2]->AsNumber(), 760.7, 1e-6));
	TestEqual(TEXT("z"), First->GetIntegerField(TEXT("z")), 8);
	TestFalse(TEXT("clipped"), First->GetBoolField(TEXT("clipped")));

	const TSharedPtr<FJsonObject> Second = Panels[1]->AsObject();
	TestEqual(TEXT("sanitized file"), Second->GetStringField(TEXT("file")), FString(TEXT("Chat_Combat.png")));
	TestTrue(TEXT("unknown rect_units is null"), Second->HasTypedField<EJson::Null>(TEXT("rect_units")));
	TestTrue(TEXT("unknown z is null"), Second->HasTypedField<EJson::Null>(TEXT("z")));
	TestTrue(TEXT("clipped is carried"), Second->GetBoolField(TEXT("clipped")));

	const TArray<TSharedPtr<FJsonValue>>& Skipped = Parsed->GetArrayField(TEXT("skipped"));
	TestTrue(TEXT("one skipped entry"), Skipped.Num() == 1 &&
		Skipped[0]->AsObject()->GetStringField(TEXT("id")) == TEXT("Radar") &&
		Skipped[0]->AsObject()->GetStringField(TEXT("reason")) == TEXT("offscreen"));
	const TArray<TSharedPtr<FJsonValue>>& Pairs = Parsed->GetArrayField(TEXT("pairs"));
	if (TestEqual(TEXT("one docked pair"), Pairs.Num(), 1))
	{
		const TSharedPtr<FJsonObject> PairJson = Pairs[0]->AsObject();
		TestTrue(TEXT("the pair names its target, host and file"),
			PairJson->GetStringField(TEXT("id")) == TEXT("ExternalContainer") &&
			PairJson->GetStringField(TEXT("host")) == TEXT("Inventory") &&
			PairJson->GetStringField(TEXT("file")) == TEXT("ExternalContainer_pair.png"));
		const TArray<TSharedPtr<FJsonValue>>& PairRect = PairJson->GetArrayField(TEXT("rect_px"));
		TestTrue(TEXT("its rect_px is x, y, w, h"), PairRect.Num() == 4 && PairRect[0]->AsNumber() == 552 &&
			PairRect[2]->AsNumber() == 760 && PairRect[3]->AsNumber() == 870);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcScreenshotSanitizeFileStemTest,
	"Mattekar.UI.Screenshot.SanitizeFileStem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcScreenshotSanitizeFileStemTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("separators and spaces"), AcScreenshot::SanitizeFileStem(TEXT("../x y")), FString(TEXT("___x_y")));
	TestEqual(TEXT("a plain id is unchanged"), AcScreenshot::SanitizeFileStem(TEXT("Inventory")), FString(TEXT("Inventory")));
	TestEqual(TEXT("dots"), AcScreenshot::SanitizeFileStem(TEXT("Chat.Combat")), FString(TEXT("Chat_Combat")));
	TestEqual(TEXT("burst stems keep '-' and '_'"), AcScreenshot::SanitizeFileStem(TEXT("ac_burst-2")),
		FString(TEXT("ac_burst-2")));
	TestEqual(TEXT("empty stays empty"), AcScreenshot::SanitizeFileStem(TEXT("")), FString());
	return true;
}

// #2252: a game capture reads the game world's own viewport, and only once its widget shows it (a level viewport
// shows the level editor's own until PIE takes it over). With no game world, or a widget showing another
// viewport, it is refused and writes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcScreenshotGameViewportOnlyTest,
	"Mattekar.UI.Screenshot.GameViewportOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcScreenshotGameViewportOnlyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Reason = [](const TCHAR* Refusal) { return FString(Refusal != nullptr ? Refusal : TEXT("none")); };
	TestEqual(TEXT("no viewport client: no game world"), Reason(AcScreenshot::FindGameCaptureRefusal(nullptr)),
		FString(TEXT("no_game_world")));
	UWorld* EditorWorld = CreateHudLayoutTestWorld(EWorldType::Editor);
	ON_SCOPE_EXIT { DestroyHudLayoutTestWorld(EditorWorld); };
	UWorld* GameWorld = CreateHudLayoutTestWorld(EWorldType::GamePreview);
	ON_SCOPE_EXIT { DestroyHudLayoutTestWorld(GameWorld); };

	const TSharedRef<SViewport> Widget = SNew(SViewport);
	const TSharedRef<FSceneViewport> Game = MakeShared<FSceneViewport>(static_cast<FViewportClient*>(nullptr),
		Widget);
	const TSharedRef<FSceneViewport> LevelEditor = MakeShared<FSceneViewport>(static_cast<FViewportClient*>(nullptr),
		Widget);
	TestEqual(TEXT("an editor world is no game world, whatever its viewport"),
		Reason(AcScreenshot::FindGameCaptureRefusal(EditorWorld, &Game.Get())), FString(TEXT("no_game_world")));
	TestEqual(TEXT("a game world without a viewport"), Reason(AcScreenshot::FindGameCaptureRefusal(GameWorld, nullptr)),
		FString(TEXT("no_game_viewport")));
	Widget->SetViewportInterface(LevelEditor);
	TestEqual(TEXT("its widget showing another viewport (the level editor's) is not the game's frame"),
		Reason(AcScreenshot::FindGameCaptureRefusal(GameWorld, &Game.Get())), FString(TEXT("game_viewport_not_shown")));
	Widget->SetViewportInterface(Game);
	TestEqual(TEXT("showing the game's, but never sized"),
		Reason(AcScreenshot::FindGameCaptureRefusal(GameWorld, &Game.Get())), FString(TEXT("game_viewport_empty")));

	// Outside PIE (this editor has none running in a test), every mode refuses and writes no file.
	const FString Stem = FPaths::ProjectSavedDir() / TEXT("Automation") / FString::Printf(TEXT("ac_no_game_%s"),
		*FGuid::NewGuid().ToString());
	for (const TCHAR* ModeName : {TEXT("ui"), TEXT("viewport"), TEXT("editor")})
	{
		FString Path;
		FString Error;
		const bool bWritten = AcScreenshot::CaptureGameViewport(nullptr, *AcScreenshot::FindMode(ModeName), Stem, Path, Error);
		TestFalse(FString::Printf(TEXT("%s: refused (%s)"), ModeName, *Error), bWritten);
		TestTrue(FString::Printf(TEXT("%s: saying PIE is not running"), ModeName), Error.StartsWith(TEXT("no_game_world")));
		TestTrue(FString::Printf(TEXT("%s: and writes nothing"), ModeName), Path.IsEmpty() &&
			!IFileManager::Get().FileExists(*(Stem + TEXT(".png"))));
	}
	FString Manifest;
	FString Error;
	TestFalse(TEXT("ac_ui capture refuses an editor world"), AcPanelCapture::Begin(*EditorWorld, NAME_None,
		TEXT("ac_no_game"), 0, nullptr, Manifest, Error));
	TestTrue(FString::Printf(TEXT("asking for PIE (%s)"), *Error), Error.Contains(TEXT("start PIE")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
