#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiDockingTestFixture.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"

#include "Dom/JsonObject.h"
#include "Engine/UserInterfaceSettings.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// ADR 0046 P3-17a: the Inventory and its loot window painted docked, offscreen, at each resolution and
// UI Scale a player uses (the PIE viewport cannot be sized, so this is where resolutions are seen). Each
// paint checks the seam from the painted geometry; with ac.Ui.DockPreviewDir set, it also writes each
// pair (both contrasts) and a small whole-frame preview as PNGs, with pair_matrix.json captioning them,
// for the review packet.

static TAutoConsoleVariable<FString> CVarAcUiDockPreviewDir(TEXT("ac.Ui.DockPreviewDir"), TEXT(""),
	TEXT("Automation tests: Mattekar.UI.WindowManager.Docking.PairPreviewMatrix writes its docked-pair PNGs and "
		"pair_matrix.json here, Docking.RedockEdgeHighlight its re-dock highlight PNGs and Docking.RedockReachIsDesignValue "
		"its first paint after the pull; empty (the default) writes none."),
	ECVF_Default);

namespace AcUiDockingPreviewTests
{
	using namespace AcUiDockingRuntimeTests;

	/** One paint of the pair: its rects in layout units, from the painted geometry. */
	struct FPaintedPair
	{
		FBox2D Host = FBox2D(ForceInit);
		FBox2D Tray = FBox2D(ForceInit);
		TArray<FColor> Pixels;
	};

	FBox2D PaintedRect(const UAcHudPanel& Panel, float Scale)
	{
		const FAcHudPanelDiagnostics Facts = Panel.GetHudPanelDiagnostics();
		return FBox2D(Facts.FrameAbsolutePosition / Scale, (Facts.FrameAbsolutePosition + Facts.FrameAbsoluteSize) / Scale);
	}

	/** Paint until the placement settles (docking places on a tick, the canvas arranges on the next paint), or Paints times. */
	FPaintedPair PaintPair(FDockFixture& Fixture, const FIntPoint& Pixels, float Scale, bool bReadPixels, int32 Paints = 3)
	{
		FPaintedPair Pair;
		for (int32 Paint = 0; Paint < Paints; ++Paint)
		{
			PaintHudLayoutTestViewport(Fixture.Viewport, Pixels, Paint == Paints - 1 && bReadPixels ? &Pair.Pixels : nullptr,
				Scale);
		}
		Pair.Host = PaintedRect(*Fixture.Inventory, Scale);
		Pair.Tray = PaintedRect(*Fixture.Tray, Scale);
		return Pair;
	}

	/** Over a flat mid grey (the overlay is transparent outside the windows), as 8-bit sRGB. */
	TArray<FColor> OverGrey(TConstArrayView<FColor> Pixels)
	{
		TArray<FColor> Out;
		Out.Reserve(Pixels.Num());
		for (const FColor& Pixel : Pixels)
		{
			const float Alpha = Pixel.A / 255.0f;
			const auto Mix = [Alpha](uint8 Channel) { return static_cast<uint8>(FMath::RoundToInt(Channel * Alpha + 96.0f * (1.0f - Alpha))); };
			Out.Emplace(Mix(Pixel.R), Mix(Pixel.G), Mix(Pixel.B), 255);
		}
		return Out;
	}

	/** Save the pair's union (with a margin) and a quarter-size whole frame; the files' names. */
	TPair<FString, FString> SavePair(const FString& Dir, const FString& Stem, const FPaintedPair& Pair, const FIntPoint& Size,
		float Scale)
	{
		const TArray<FColor> Frame = OverGrey(Pair.Pixels);
		FBox2D Union = Pair.Host;
		if (Pair.Tray.bIsValid)
		{
			Union += Pair.Tray;
		}
		const int32 Margin = 24;
		const FIntRect Crop(FMath::Clamp(FMath::FloorToInt(Union.Min.X * Scale) - Margin, 0, Size.X),
			FMath::Clamp(FMath::FloorToInt(Union.Min.Y * Scale) - Margin, 0, Size.Y),
			FMath::Clamp(FMath::CeilToInt(Union.Max.X * Scale) + Margin, 0, Size.X),
			FMath::Clamp(FMath::CeilToInt(Union.Max.Y * Scale) + Margin, 0, Size.Y));
		TArray<FColor> Cropped;
		for (int32 Y = Crop.Min.Y; Y < Crop.Max.Y; ++Y)
		{
			Cropped.Append(&Frame[Y * Size.X + Crop.Min.X], Crop.Width());
		}
		const FString PairFile = Stem + TEXT("_pair.png");
		FImageUtils::SaveImageByExtension(*(Dir / PairFile), FImageView(Cropped.GetData(), Crop.Width(), Crop.Height()));
		// A quarter-size frame, box-filtered, to see where the pair sits on the screen.
		const FIntPoint Small(Size.X / 4, Size.Y / 4);
		TArray<FColor> Thumb;
		Thumb.SetNumUninitialized(Small.X * Small.Y);
		for (int32 Y = 0; Y < Small.Y; ++Y)
		{
			for (int32 X = 0; X < Small.X; ++X)
			{
				int32 R = 0, G = 0, B = 0;
				for (int32 Dy = 0; Dy < 4; ++Dy)
				{
					for (int32 Dx = 0; Dx < 4; ++Dx)
					{
						const FColor& Source = Frame[(Y * 4 + Dy) * Size.X + X * 4 + Dx];
						R += Source.R;
						G += Source.G;
						B += Source.B;
					}
				}
				Thumb[Y * Small.X + X] = FColor(R / 16, G / 16, B / 16, 255);
			}
		}
		const FString FrameFile = Stem + TEXT("_frame.png");
		FImageUtils::SaveImageByExtension(*(Dir / FrameFile), FImageView(Thumb.GetData(), Small.X, Small.Y));
		return TPair<FString, FString>(PairFile, FrameFile);
	}

	const TCHAR* EdgeName(EAcUiDockEdge Edge)
	{
		return Edge == EAcUiDockEdge::Below ? TEXT("below") : Edge == EAcUiDockEdge::Left ? TEXT("left") : TEXT("none");
	}

	const TCHAR* RungName(EAcUiDockRung Rung)
	{
		switch (Rung)
		{
		case EAcUiDockRung::Defaults: return TEXT("defaults");
		case EAcUiDockRung::GuestShrunk: return TEXT("guest_shrunk");
		case EAcUiDockRung::OverPlayerColumn: return TEXT("over_player_column");
		case EAcUiDockRung::OverBothColumns: return TEXT("over_both_columns");
		case EAcUiDockRung::HostShrunk: return TEXT("host_shrunk");
		case EAcUiDockRung::None: break;
		}
		return TEXT("none");
	}

	const TCHAR* ReasonName(EAcUiUndockReason Reason)
	{
		switch (Reason)
		{
		case EAcUiUndockReason::NoRoom: return TEXT("no_room");
		case EAcUiUndockReason::EdgeHeld: return TEXT("edge_held");
		case EAcUiUndockReason::HostClosed: return TEXT("host_closed");
		case EAcUiUndockReason::PlayerPlaced: return TEXT("player_placed");
		case EAcUiUndockReason::None: break;
		}
		return TEXT("none");
	}
}

// The pair painted at 1280x720, 1920x1080, 2560x1440 and 3440x1440 at UI Scale 0.75 to 1.5: where the
// tray docks it sits exactly where docking put it, flush on the seam (under the Inventory with right
// edges aligned, or against its left edge with tops aligned); where it cannot, it opens undocked for
// want of room. Then the Inventory saved by the player at 1920x1080: at (1000, 180) the tray goes to
// its left, and near the left edge, with no room under it above the combat cluster (ADR 0046 P4-1) nor
// left of it, it opens undocked; the saved Inventory keeps its place and size.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingPairPreviewMatrixTest,
	"Mattekar.UI.WindowManager.Docking.PairPreviewMatrix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingPairPreviewMatrixTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingPreviewTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted matrix is skipped"));
		return true;
	}
	const FString Dir = CVarAcUiDockPreviewDir.GetValueOnGameThread();
	const bool bWrite = !Dir.IsEmpty();
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorContrast); };
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Items;
	for (int32 Index = 0; Index < 18; ++Index)
	{
		Items.Add(AcInventoryWidgetTests::MakeItem(0x80000200 + Index, TEXT("Axe"), AcInventoryWidgetTests::PlayerIid, Index));
	}
	AcInventoryWidgetTests::Publish(*Fixture.Domain->GetModel(), MoveTemp(Items));
	Fixture.OpenChest(9);
	Fixture.WindowManager->ApplyDocking();
	Fixture.WindowManager->ApplyStack();
	if (!TestTrue(TEXT("the Inventory opens for the tray"), Fixture.Inventory->IsVisible()))
	{
		return false;
	}
	if (bWrite)
	{
		IFileManager::Get().MakeDirectory(*Dir, true);
	}
	TArray<TSharedPtr<FJsonValue>> Cells;
	const auto Record = [&](const FString& Case, const FIntPoint& Pixels, float UiScale, const FVector2D& View,
		const FPaintedPair& Pair, const FString& Placement)
	{
		const FAcUiDockReport Tray = Fixture.Dock(GTray);
		const TSharedRef<FJsonObject> Cell = MakeShared<FJsonObject>();
		Cell->SetStringField(TEXT("case"), Case);
		Cell->SetStringField(TEXT("placement"), Placement);
		Cell->SetStringField(TEXT("resolution"), FString::Printf(TEXT("%dx%d"), Pixels.X, Pixels.Y));
		Cell->SetNumberField(TEXT("ui_scale"), UiScale);
		Cell->SetStringField(TEXT("layout"), FString::Printf(TEXT("%.0fx%.0f"), View.X, View.Y));
		Cell->SetBoolField(TEXT("docked"), Tray.bDocked);
		Cell->SetStringField(TEXT("edge"), EdgeName(Tray.Edge));
		Cell->SetStringField(TEXT("rung"), RungName(Tray.Rung));
		Cell->SetStringField(TEXT("undock_reason"), ReasonName(Tray.UndockReason));
		Cell->SetStringField(TEXT("tray_size"), FString::Printf(TEXT("%.0fx%.0f"), Pair.Tray.GetSize().X, Pair.Tray.GetSize().Y));
		Cell->SetStringField(TEXT("host_size"), FString::Printf(TEXT("%.0fx%.0f"), Pair.Host.GetSize().X, Pair.Host.GetSize().Y));
		return Cell;
	};
	const auto CheckSeam = [&](const FString& Case, const FPaintedPair& Pair, float Scale)
	{
		const FAcUiDockReport Tray = Fixture.Dock(GTray);
		// Half a pixel, in layout units.
		const double Tolerance = 0.5 / Scale;
		if (!Tray.bDocked)
		{
			TestTrue(Case + TEXT(": an undocked tray says why"), Tray.UndockReason != EAcUiUndockReason::None);
			return;
		}
		if (Tray.Edge == EAcUiDockEdge::Below)
		{
			TestTrue(FString::Printf(TEXT("%s: the tray is flush under the Inventory (%s under %s)"), *Case,
				*Describe(Pair.Tray), *Describe(Pair.Host)), FMath::Abs(Pair.Tray.Min.Y - Pair.Host.Max.Y) <= Tolerance &&
				FMath::Abs(Pair.Tray.Max.X - Pair.Host.Max.X) <= Tolerance);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("%s: the tray is flush against the Inventory's left (%s beside %s)"), *Case,
				*Describe(Pair.Tray), *Describe(Pair.Host)), FMath::Abs(Pair.Tray.Max.X - Pair.Host.Min.X) <= Tolerance &&
				FMath::Abs(Pair.Tray.Min.Y - Pair.Host.Min.Y) <= Tolerance);
		}
	};
	const auto Capture = [&](const FString& Case, const FString& Stem, const FIntPoint& Pixels, float Scale, float UiScale,
		const FVector2D& View, const FString& Placement)
	{
		for (const bool bHighContrast : {false, true})
		{
			if (bHighContrast && !bWrite)
			{
				break;
			}
			AcUiPresentation::SetHighContrastOverride(bHighContrast);
			const FPaintedPair Pair = PaintPair(Fixture, Pixels, Scale, bWrite);
			if (!bHighContrast)
			{
				CheckSeam(Case, Pair, Scale);
			}
			if (bWrite)
			{
				const FString Contrast = bHighContrast ? TEXT("high") : TEXT("normal");
				const TPair<FString, FString> Files = SavePair(Dir, Stem + TEXT("_") + Contrast, Pair, Pixels, Scale);
				const TSharedRef<FJsonObject> Cell = Record(Case, Pixels, UiScale, View, Pair, Placement);
				Cell->SetStringField(TEXT("contrast"), Contrast);
				Cell->SetStringField(TEXT("pair_png"), Files.Key);
				Cell->SetStringField(TEXT("frame_png"), Files.Value);
				Cells.Add(MakeShared<FJsonValueObject>(Cell));
			}
		}
	};

	const UUserInterfaceSettings* Settings = GetDefault<UUserInterfaceSettings>();
	const float ApplicationScale = Settings->ApplicationScale;
	for (const FIntPoint& Pixels : {FIntPoint(1280, 720), FIntPoint(1920, 1080), FIntPoint(2560, 1440), FIntPoint(3440, 1440)})
	{
		const float DpiScale = Settings->GetDPIScaleBasedOnSize(Pixels);
		const float CurveScale = ApplicationScale > 0.0f ? DpiScale / ApplicationScale : DpiScale;
		for (const float UiScale : {0.75f, 1.0f, 1.25f, 1.5f})
		{
			const float Scale = CurveScale * UiScale;
			const FVector2D View = AcUiLayoutCheck::LayoutSizeFor(Pixels, CurveScale, UiScale);
			const FString Case = FString::Printf(TEXT("%dx%d@%.2f"), Pixels.X, Pixels.Y, UiScale);
			const FString Stem = FString::Printf(TEXT("pair_%dx%d_ui%03d"), Pixels.X, Pixels.Y, FMath::RoundToInt(UiScale * 100.0f));
			Capture(Case, Stem, Pixels, Scale, UiScale, View, TEXT("unsaved"));
		}
	}

	// The player's own place for the Inventory, at 1920x1080 (UI Scale 1): never moved or resized.
	const FIntPoint Full(1920, 1080);
	const float FullCurve = ApplicationScale > 0.0f ? Settings->GetDPIScaleBasedOnSize(Full) / ApplicationScale
		: Settings->GetDPIScaleBasedOnSize(Full);
	const FVector2D FullView = AcUiLayoutCheck::LayoutSizeFor(Full, FullCurve, 1.0f);
	struct FSaved
	{
		const TCHAR* Name;
		FVector2D TopLeft;
		/** None: it opens undocked for want of room. */
		EAcUiDockEdge Edge;
		FVector2D TraySize;
	};
	const FSaved SavedCases[] = {
		{TEXT("saved_1000_180"), FVector2D(1000.0, 180.0), EAcUiDockEdge::Left, FVector2D(687.2, 190.0)},
		{TEXT("saved_100_100"), FVector2D(100.0, 100.0), EAcUiDockEdge::None, FVector2D::ZeroVector},
	};
	for (const FSaved& Saved : SavedCases)
	{
		FAcLayoutEntry Entry;
		Entry.bHasAnchor = true;
		Entry.Anchor = (Saved.TopLeft + FVector2D(484.0, 680.0) * 0.5) / FullView;
		Fixture.Inventory->ApplyLayoutEntry(&Entry);
		const FString Case = FString::Printf(TEXT("1920x1080@1.00 %s"), Saved.Name);
		Capture(Case, FString::Printf(TEXT("pair_1920x1080_ui100_%s"), Saved.Name), Full, FullCurve, 1.0f, FullView,
			FString::Printf(TEXT("saved at %.0f,%.0f"), Saved.TopLeft.X, Saved.TopLeft.Y));
		AcUiPresentation::SetHighContrastOverride(false);
		const FPaintedPair Pair = PaintPair(Fixture, Full, FullCurve, false);
		const FAcUiDockReport Tray = Fixture.Dock(GTray);
		TestTrue(FString::Printf(TEXT("%s: the saved Inventory keeps its place and size, %s"), *Case, *Describe(Pair.Host)),
			RectEquals(Pair.Host, FBox2D(Saved.TopLeft, Saved.TopLeft + FVector2D(484.0, 680.0)), 0.5));
		if (Saved.Edge == EAcUiDockEdge::None)
		{
			TestTrue(FString::Printf(TEXT("%s: the tray has no room to dock"), *Case),
				!Tray.bDocked && Tray.UndockReason == EAcUiUndockReason::NoRoom);
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s: the tray docks %s at %s"), *Case, EdgeName(Saved.Edge), *Describe(Pair.Tray)),
			Tray.bDocked && Tray.Edge == Saved.Edge && Pair.Tray.GetSize().Equals(Saved.TraySize, 0.5));
	}

	if (bWrite)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetArrayField(TEXT("cells"), Cells);
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(Json, Writer);
		TestTrue(TEXT("the captions are written"), FFileHelper::SaveStringToFile(Text, *(Dir / TEXT("pair_matrix.json"))));
		AddInfo(FString::Printf(TEXT("Docking previews written to %s (%d images)"), *Dir, Cells.Num() * 2));
	}
	return true;
}

// ADR 0046 P3-17b: while the loot tray is dragged by its title, the Inventory's edge a release would
// re-dock it to shows a bar in the theme's selection edge colour (repainted in High Contrast), along the
// span the tray would share: only where a dock would succeed, and never out of range, after the release,
// or once the drag is given up. A docked tray held in reach shows the edge it stays on. With
// ac.Ui.DockPreviewDir set it writes the highlight in both contrasts for the review packet.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingRedockEdgeHighlightTest,
	"Mattekar.UI.WindowManager.Docking.RedockEdgeHighlight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingRedockEdgeHighlightTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingPreviewTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted drag is skipped"));
		return true;
	}
	const FString Dir = CVarAcUiDockPreviewDir.GetValueOnGameThread();
	const bool bWrite = !Dir.IsEmpty();
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorContrast); };
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenChest();
	Fixture.Settle();
	Fixture.Paint();
	UAcUiWindowFrame* HostFrame = Fixture.Inventory->GetWindowFrame();
	FVector2D Title;
	if (!TestTrue(TEXT("the tray has a title bar to drag"), HostFrame != nullptr &&
		Fixture.Tray->GetWindowFrame()->FindTitleDragPoint(Title)))
	{
		return false;
	}
	FAcUiFrameSeam Target;
	const auto Highlighted = [&]()
	{
		return HostFrame->GetDockTarget(Target) && Target.Side == EAcUiFrameSide::Bottom && Target.To > Target.From &&
			Fixture.Dock(GInventory).SnapTarget == EAcUiDockEdge::Below;
	};

	// Held in reach, the docked tray's edge shows it stays docked; the release clears it.
	FDockFixture::Press(*Fixture.Tray, Title);
	FDockFixture::MoveTo(*Fixture.Tray, Title + FVector2D(0.0, 10.0));
	TestTrue(TEXT("held, the Inventory's bottom edge is highlighted"), Highlighted());
	FDockFixture::Release(*Fixture.Tray, Title + FVector2D(0.0, 10.0));
	TestFalse(TEXT("the release clears it"), HostFrame->GetDockTarget(Target));
	Fixture.Settle();
	Fixture.Paint();

	// Dragged away: nothing; flush under the Inventory but slid so the two overlap by less than a third
	// of the Inventory's width: nothing; back in reach (8 units down, 10 along): the edge, along the whole
	// bottom, and slid 100 units along it: still the edge. The Inventory is measured once the drag has
	// begun: at 1080p it shrank for the tray (ADR 0046 P4-1), and takes its own size back while it is away.
	FDockFixture::Press(*Fixture.Tray, Title);
	FDockFixture::MoveTo(*Fixture.Tray, Title + FVector2D(-300.0, 150.0));
	TestFalse(TEXT("out of range, nothing is highlighted"), HostFrame->GetDockTarget(Target));
	Fixture.Paint();
	const FBox2D Host = Fixture.InventoryRect();
	const FVector2D Near = Title + (FVector2D(Host.Max.X - 10.0 - 760.0, Host.Max.Y + 8.0) - GTrayDocked.Min);
	const FVector2D Along = Title + (FVector2D(Host.Max.X - 100.0 - 760.0, Host.Max.Y) - GTrayDocked.Min);
	const FVector2D Beyond = Title + (FVector2D(Host.Min.X + 100.0 - 760.0, Host.Max.Y) - GTrayDocked.Min);
	FDockFixture::MoveTo(*Fixture.Tray, Beyond);
	TestFalse(TEXT("flush on the edge but overlapping it by 100 units, nothing is highlighted"), HostFrame->GetDockTarget(Target));
	FDockFixture::MoveTo(*Fixture.Tray, Along);
	TestTrue(TEXT("slid 100 units along the edge, it is highlighted"), Highlighted());
	FDockFixture::MoveTo(*Fixture.Tray, Near);
	TestTrue(TEXT("8 units under the edge, the Inventory's bottom edge is highlighted"), Highlighted());
	TestTrue(FString::Printf(TEXT("along the span the tray would share (%.1f-%.1f)"), Target.From, Target.To),
		FMath::IsNearlyEqual(Target.From, 0.0f, 0.05f) && FMath::IsNearlyEqual(Target.To, 484.0f, 0.05f));
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const FPaintedPair Pair = PaintPair(Fixture, FIntPoint(1920, 1080), 1.0f, true);
		// As the offscreen target reads back: Slate writes the colour's sRGB bytes, and the gamma-corrected
		// render target encodes them to sRGB once more (AcUiWindowFrameTests.cpp).
		const FColor Srgb = AcUiTheme::Get().Get(TEXT("color.selectionEdge"), bHighContrast).ToFColor(true);
		const FColor Expected = FLinearColor(Srgb.R / 255.0f, Srgb.G / 255.0f, Srgb.B / 255.0f, 1.0f).ToFColor(true);
		const int32 X = FMath::RoundToInt(Host.Min.X + 120.0);
		const int32 Y = FMath::FloorToInt(Host.Max.Y - 1.5);
		const FColor Painted = Pair.Pixels.IsValidIndex(Y * 1920 + X) ? Pair.Pixels[Y * 1920 + X] : FColor::Transparent;
		TestTrue(FString::Printf(TEXT("%s contrast: the bar paints the selection edge (%s, want %s)"),
			bHighContrast ? TEXT("high") : TEXT("normal"), *Painted.ToString(), *Expected.ToString()),
			FMath::Abs(Painted.R - Expected.R) <= 12 && FMath::Abs(Painted.G - Expected.G) <= 12 &&
			FMath::Abs(Painted.B - Expected.B) <= 12);
		if (bWrite)
		{
			IFileManager::Get().MakeDirectory(*Dir, true);
			SavePair(Dir, bHighContrast ? TEXT("redock_highlight_high") : TEXT("redock_highlight_normal"), Pair,
				FIntPoint(1920, 1080), 1.0f);
		}
	}
	AcUiPresentation::SetHighContrastOverride(false);
	FDockFixture::MoveTo(*Fixture.Tray, Title + FVector2D(-300.0, 150.0));
	TestFalse(TEXT("out of range again, it clears"), HostFrame->GetDockTarget(Target));
	FDockFixture::MoveTo(*Fixture.Tray, Near);
	TestTrue(TEXT("and comes back"), Highlighted());
	static_cast<UAcHudPanel*>(Fixture.Tray)->NativeOnMouseCaptureLost(FCaptureLostEvent(0, 0));
	TestFalse(TEXT("a drag given up clears it"), HostFrame->GetDockTarget(Target));
	Fixture.Settle();
	TestTrue(TEXT("and the tray is back, docked"), Fixture.Dock(GTray).bDocked && RectEquals(Fixture.TrayRect(), GTrayDocked));

	// Released there: cleared, and docked.
	Fixture.Paint();
	FDockFixture::Press(*Fixture.Tray, Title);
	FDockFixture::MoveTo(*Fixture.Tray, Title + FVector2D(-300.0, 150.0));
	// A frame away, as above: the Inventory back at its own size.
	Fixture.Paint();
	FDockFixture::MoveTo(*Fixture.Tray, Near);
	FDockFixture::Release(*Fixture.Tray, Near);
	TestFalse(TEXT("the release clears it"), HostFrame->GetDockTarget(Target));
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("and the tray docks, %s"), *Describe(Fixture.TrayRect())), Fixture.Dock(GTray).bDocked &&
		RectEquals(Fixture.TrayRect(), GTrayDocked));

	// Where the tray cannot dock (UI Scale 1.5 on 1080p), nothing is highlighted however near it comes.
	const FVector2D Small(1280.0, 720.0);
	Fixture.Settle(Small);
	PaintHudLayoutTestViewport(Fixture.Viewport, FIntPoint(1280, 720));
	TestEqual(TEXT("at 1280x720 the tray has no room to dock"), static_cast<int32>(Fixture.Dock(GTray).UndockReason),
		static_cast<int32>(EAcUiUndockReason::NoRoom));
	const FBox2D SmallHost = PaintedRect(*Fixture.Inventory, 1.0f);
	const FBox2D SmallTray = PaintedRect(*Fixture.Tray, 1.0f);
	FVector2D SmallTitle;
	if (TestTrue(TEXT("the undocked tray has a title bar"), Fixture.Tray->GetWindowFrame()->FindTitleDragPoint(SmallTitle)))
	{
		FDockFixture::Press(*Fixture.Tray, SmallTitle);
		FDockFixture::MoveTo(*Fixture.Tray, SmallTitle + FVector2D(30.0, 30.0));
		FDockFixture::MoveTo(*Fixture.Tray, SmallTitle + (FVector2D(SmallHost.Max.X - SmallTray.GetSize().X, SmallHost.Max.Y - 4.0)
			- SmallTray.Min));
		TestFalse(TEXT("near the edge with no room, nothing is highlighted"), HostFrame->GetDockTarget(Target));
		static_cast<UAcHudPanel*>(Fixture.Tray)->NativeOnMouseCaptureLost(FCaptureLostEvent(0, 0));
	}
	return true;
}

// ADR 0046 P3-17b, #2207: the re-dock reach is the design's DockReach as the player sees it. The loot tray
// docked under the Inventory at 1080p (both shrunk for each other, ADR 0046 P4-1) is dragged away by its
// title, and the first paint after that shows each at its own size where it belongs: the tray where the
// pointer put it (the frame the drag measures is the frame painted), the Inventory at its own height from
// its top-left. Then the tray comes back toward the Inventory's bottom edge a unit at a time, as fast as the
// player can move it (no paint between the moves): the edge is highlighted for every painted gap up to
// DockReach and not one unit past it, and a release at DockReach re-docks the tray.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingRedockReachTest,
	"Mattekar.UI.WindowManager.Docking.RedockReachIsDesignValue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingRedockReachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingPreviewTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted drag is skipped"));
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenChest();
	Fixture.Settle();
	Fixture.Paint();
	UAcUiWindowFrame* HostFrame = Fixture.Inventory->GetWindowFrame();
	FVector2D Title;
	if (!TestTrue(TEXT("the tray is docked and has a title bar to drag"), HostFrame != nullptr &&
		Fixture.Dock(GTray).bDocked && Fixture.Tray->GetWindowFrame()->FindTitleDragPoint(Title)))
	{
		return false;
	}
	const FBox2D Docked = PaintedRect(*Fixture.Tray, 1.0f);
	TestTrue(FString::Printf(TEXT("docked, the tray is painted at its docked place, %s"), *Describe(Docked)),
		RectEquals(Docked, GTrayDocked, 0.5));
	FAcUiFrameSeam Target;
	const auto Highlighted = [&]()
	{
		return HostFrame->GetDockTarget(Target) && Target.Side == EAcUiFrameSide::Bottom &&
			Fixture.Dock(GInventory).SnapTarget == EAcUiDockEdge::Below;
	};
	const FVector2D Grab = Title - Docked.Min;
	FDockFixture::Press(*Fixture.Tray, Title);
	const FVector2D AwayTopLeft = Docked.Min + FVector2D(-300.0, 150.0);
	FDockFixture::MoveTo(*Fixture.Tray, AwayTopLeft + Grab);
	TestFalse(TEXT("pulled away, nothing is highlighted"), HostFrame->GetDockTarget(Target));
	// The first paint after the pull; with ac.Ui.DockPreviewDir set it is written for the review packet.
	const FString Dir = CVarAcUiDockPreviewDir.GetValueOnGameThread();
	const FPaintedPair Pulled = PaintPair(Fixture, FIntPoint(1920, 1080), 1.0f, !Dir.IsEmpty(), 1);
	if (!Dir.IsEmpty())
	{
		IFileManager::Get().MakeDirectory(*Dir, true);
		SavePair(Dir, TEXT("redock_first_paint"), Pulled, FIntPoint(1920, 1080), 1.0f);
	}
	const FBox2D Away = Pulled.Tray;
	const FBox2D Host = Pulled.Host;
	TestTrue(FString::Printf(TEXT("the first paint shows the tray at its own size where the pointer put it, %s"),
		*Describe(Away)), RectEquals(Away, FBox2D(AwayTopLeft, AwayTopLeft + FVector2D(760.0, 190.0)), 0.5));
	TestTrue(FString::Printf(TEXT("and the Inventory at its own height from its top-left, %s"), *Describe(Host)),
		RectEquals(Host, GHostLeft, 0.5));
	double Reach = -1.0;
	bool bPastReach = false;
	for (int32 Gap = 0; Gap <= static_cast<int32>(UAcUiWindowManager::DockReach) + 8; ++Gap)
	{
		// The tray's top-left: right edges 10 units apart, Gap units under the painted edge.
		const FVector2D TopLeft(Host.Max.X - 10.0 - Away.GetSize().X, Host.Max.Y + Gap);
		FDockFixture::MoveTo(*Fixture.Tray, TopLeft + Grab);
		const bool bLit = Highlighted();
		if (bLit)
		{
			Reach = FMath::Max(Reach, static_cast<double>(Gap));
		}
		bPastReach |= bLit && Gap > UAcUiWindowManager::DockReach;
		if (!bLit && Gap <= UAcUiWindowManager::DockReach)
		{
			AddError(FString::Printf(TEXT("%d under the edge (in reach), nothing is highlighted"), Gap));
		}
	}
	AddInfo(FString::Printf(TEXT("re-dock reach as painted: %.0f units (design %.0f)"), Reach, UAcUiWindowManager::DockReach));
	TestTrue(FString::Printf(TEXT("the re-dock reach is the design value (%.0f, want %.0f)"), Reach,
		UAcUiWindowManager::DockReach), FMath::IsNearlyEqual(Reach, UAcUiWindowManager::DockReach, 0.5));
	TestFalse(TEXT("and nothing is highlighted past it"), bPastReach);
	// Painted there, the tray is where the pointer put it.
	const FVector2D AtReach(Host.Max.X - 10.0 - Away.GetSize().X, Host.Max.Y + UAcUiWindowManager::DockReach);
	FDockFixture::MoveTo(*Fixture.Tray, AtReach + Grab);
	Fixture.Paint();
	TestTrue(FString::Printf(TEXT("at the reach, the painted tray is where the pointer put it, %s"),
		*Describe(PaintedRect(*Fixture.Tray, 1.0f))), PaintedRect(*Fixture.Tray, 1.0f).Min.Equals(AtReach, 0.5));
	// Released at the reach's far end, it re-docks.
	FDockFixture::Release(*Fixture.Tray, AtReach + Grab);
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("released %.0f under the edge, the tray docks again, %s"), UAcUiWindowManager::DockReach,
		*Describe(Fixture.TrayRect())), Fixture.Dock(GTray).bDocked && RectEquals(Fixture.TrayRect(), GTrayDocked));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
