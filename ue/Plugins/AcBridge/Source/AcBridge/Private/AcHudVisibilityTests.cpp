#include "AcHudVisibility.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcAudioDomain.h"
#include "AcFloatingCombatTextDomain.h"
#include "AcFloatingCombatTextModel.h"
#include "AcFrameContext.h"
#include "AcBridgeSubsystem.h"
#include "AcHudLayoutTestViewport.h"
#include "AcInventoryRetailSurface.h"
#include "AcLegacyViewDomain.h"
#include "AcLegacyViewSurface.h"
#include "AcLowHealthWarningDomain.h"
#include "AcMapDomain.h"
#include "AcMusicDomain.h"
#include "AcNameplateDomain.h"
#include "AcObjectMirror.h"
#include "AcOriginalViewPaperDoll.h"
#include "AcOriginalViewRaster.h"
#include "AcPresentationFrameDomain.h"
#include "AcPresentationOwners.h"
#include "AcRetailUiHostWidget.h"
#include "AcRetailWindowSurface.h"
#include "AcSelectionIndicatorDomain.h"
#include "AcUiModelTestAccess.h"
#include "AcUiZBands.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/GameViewportSubsystem.h"
#include "Components/HorizontalBox.h"
#include "Components/Overlay.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "MattekarMapSubsystem.h"
#include "MattekarGameViewportClient.h"
#include "MattekarPlayerSettings.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/SObjectWidget.h"
#include "Slate/UMGDragDropOp.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SVirtualWindow.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShowHudVisibilityPolicyTest,
	"Mattekar.UI.ShowHUD.VisibilityPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShowHudVisibilityPolicyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestTrue(TEXT("worlds without an AHUD remain visible"),
		AcHudVisibility::FromPresentation(false, false, EAcLegacyViewMode::Remastered) == EVisibility::SelfHitTestInvisible);
	TestTrue(TEXT("ShowHUD on presents the UMG layer"),
		AcHudVisibility::FromPresentation(true, true, EAcLegacyViewMode::Remastered) == EVisibility::SelfHitTestInvisible);
	TestTrue(TEXT("ShowHUD off collapses the UMG layer and its hit testing"),
		AcHudVisibility::FromPresentation(true, false, EAcLegacyViewMode::Remastered) == EVisibility::Collapsed);
	TestTrue(TEXT("a visible widget accepts HUD input while ShowHUD is on"),
		AcHudVisibility::IsEffectivelyVisible(true, true, true, EAcLegacyViewMode::Remastered));
	TestFalse(TEXT("a widget hidden by its domain does not accept HUD input"),
		AcHudVisibility::IsEffectivelyVisible(false, true, true, EAcLegacyViewMode::Remastered));
	TestFalse(TEXT("a widget hidden by ShowHUD does not accept HUD input"),
		AcHudVisibility::IsEffectivelyVisible(true, true, false, EAcLegacyViewMode::Remastered));
	TestTrue(TEXT("worlds without an AHUD retain HUD input"),
		AcHudVisibility::IsEffectivelyVisible(true, false, false, EAcLegacyViewMode::Remastered));

	// Reproduce the production topology: UWidget::SetVisibility owns the outer Slate widget,
	// while ShowHUD owns an independently bound inner gate. Panel visibility churn must not
	// replace the gate's attribute.
	bool bShowHud = true;
	const TSharedRef<SBox> ShowHudGate = SNew(SBox)
		.Visibility(TAttribute<EVisibility>::Create(
			TAttribute<EVisibility>::FGetter::CreateLambda([&bShowHud]()
			{
				return AcHudVisibility::FromPresentation(true, bShowHud, EAcLegacyViewMode::Remastered);
			})))
		[
			SNullWidget::NullWidget
		];
	const TSharedRef<SBox> UmgOwnedSurface = SNew(SBox)[ShowHudGate];
	UmgOwnedSurface->SetVisibility(EVisibility::Collapsed);
	UmgOwnedSurface->SetVisibility(EVisibility::SelfHitTestInvisible);
	bShowHud = false;
	UmgOwnedSurface->SlatePrepass(1.0f);
	TestTrue(TEXT("panel visibility changes do not overwrite the inner ShowHUD gate"),
		ShowHudGate->GetVisibility() == EVisibility::Collapsed);
	bShowHud = true;
	UmgOwnedSurface->SlatePrepass(1.0f);
	TestTrue(TEXT("the bound ShowHUD gate restores without rebuilding the panel"),
		ShowHudGate->GetVisibility() == EVisibility::SelfHitTestInvisible);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewHudHitTest,
	"Mattekar.UI.OriginalView.HiddenPanelsDoNotHitTest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewHudHitTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Original View suppresses HUD even without an AHUD"),
		AcHudVisibility::FromPresentation(false, false, EAcLegacyViewMode::Original) == EVisibility::Collapsed);
	TestFalse(TEXT("Original View panels cannot claim pointer or keyboard input"),
		AcHudVisibility::IsEffectivelyVisible(true, true, true, EAcLegacyViewMode::Original));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: painted hit-test checks skipped"));
		return true;
	}

	EAcLegacyViewMode Mode = EAcLegacyViewMode::Remastered;
	const TSharedRef<SButton> ModernControl = SNew(SButton).ToolTipText(FText::FromString(TEXT("Modern tooltip")));
	const TSharedRef<SButton> ShellControl = SNew(SButton).ToolTipText(FText::FromString(TEXT("Shell tooltip")));
	// As in UAcHudPanel, UMG owns the outer surface; the inner gate retains the view binding.
	const TSharedRef<SBox> Panel = SNew(SBox)
	[
		SNew(SBox).Visibility_Lambda([&Mode]()
		{
			return AcHudVisibility::FromPresentation(true, true, Mode);
		})
		[ModernControl]
	];
	const TSharedRef<SOverlay> Layers = SNew(SOverlay)
		+ SOverlay::Slot()[Panel]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)
		[
			SNew(SBox).WidthOverride(40.0f).HeightOverride(40.0f)[ShellControl]
		];
	const FVector2D Size(200.0, 120.0);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(Size);
	Window->SetContent(Layers);
	FHittestGrid Grid;
	FWidgetRenderer* Renderer = new FWidgetRenderer(true);
	UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(Size, TF_Bilinear, true);
	const auto Paint = [&]()
	{
		Renderer->DrawWindow(Target, Grid, Window, 1.0f, Size, 0.0f);
		FlushRenderingCommands();
	};
	const auto Hits = [&Grid](const FVector2D& Point, const SWidget& Widget)
	{
		const FWidgetPath Path(Grid.GetBubblePath(Point, 0.0f, true));
		for (int32 Index = 0; Index < Path.Widgets.Num(); ++Index)
		{
			if (&Path.Widgets[Index].Widget.Get() == &Widget)
			{
				return true;
			}
		}
		return false;
	};
	const FVector2D ModernPoint(30.0, 30.0);
	const FVector2D ShellPoint(180.0, 100.0);
	Paint();
	TestTrue(TEXT("Modern control starts on the hover and tooltip path"), Hits(ModernPoint, *ModernControl));
	Mode = EAcLegacyViewMode::WaitingForFreshFrame;
	Paint();
	TestTrue(TEXT("Modern panels stay drawn while the Original frame is pending"),
		AcHudVisibility::FromPresentation(true, true, Mode) == EVisibility::HitTestInvisible);
	TestFalse(TEXT("Pending entry excludes Modern hover and tooltip paths"), Hits(ModernPoint, *ModernControl));
	TestTrue(TEXT("Shell controls remain reachable during entry"), Hits(ShellPoint, *ShellControl));
	Mode = EAcLegacyViewMode::Remastered;
	Paint();
	TestTrue(TEXT("Cancelling entry restores Modern input"), Hits(ModernPoint, *ModernControl));
	Mode = EAcLegacyViewMode::Original;
	Panel->SetVisibility(EVisibility::Collapsed);
	Panel->SetVisibility(EVisibility::SelfHitTestInvisible);
	Paint();
	TestFalse(TEXT("Original View removes covered controls even after panel visibility churn"), Hits(ModernPoint, *ModernControl));
	TestTrue(TEXT("Shell controls remain reachable over Original View"), Hits(ShellPoint, *ShellControl));
	Mode = EAcLegacyViewMode::Remastered;
	Paint();
	TestTrue(TEXT("Returning to Modern restores the existing control"), Hits(ModernPoint, *ModernControl));
	Target->ReleaseResource();
	BeginCleanup(Renderer);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewNativePresentationTest,
	"Mattekar.UI.OriginalView.NativePresentationByMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewNativePresentationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleManager& Console = IConsoleManager::Get();
	IConsoleVariable* Source = Console.FindConsoleVariable(TEXT("ac.OriginalView.Emulation"));
	IConsoleVariable* MusicEnabled = Console.FindConsoleVariable(TEXT("ac.music.Enabled"));
	IConsoleVariable* MusicPreview = Console.FindConsoleVariable(TEXT("ac.music.Preview"));
	if (!TestNotNull(TEXT("the Original View source is selectable"), Source) ||
		!TestNotNull(TEXT("adaptive music can be enabled"), MusicEnabled) ||
		!TestNotNull(TEXT("adaptive music can be auditioned"), MusicPreview))
	{
		return false;
	}
	const int32 PreviousSource = Source->GetInt();
	const EConsoleVariableFlags SourcePriority = static_cast<EConsoleVariableFlags>(Source->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT { Source->Set(PreviousSource, SourcePriority); };
	const int32 PreviousMusicEnabled = MusicEnabled->GetInt();
	const int32 PreviousMusicPreview = MusicPreview->GetInt();
	const EConsoleVariableFlags MusicPriority = static_cast<EConsoleVariableFlags>(MusicEnabled->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags PreviewPriority = static_cast<EConsoleVariableFlags>(MusicPreview->GetFlags() & ECVF_SetByMask);
	MusicEnabled->Set(1, MusicPriority);
	MusicPreview->Set(1, PreviewPriority);
	ON_SCOPE_EXIT
	{
		MusicEnabled->Set(PreviousMusicEnabled, MusicPriority);
		MusicPreview->Set(PreviousMusicPreview, PreviewPriority);
	};
	FHudLayoutTestViewport Fixture(UMattekarGameViewportClient::StaticClass());
	const UMattekarGameViewportClient& Viewport = *CastChecked<UMattekarGameViewportClient>(Fixture.World->GetGameViewport());
	UAcBridgeSubsystem* Bridge = NewObject<UAcBridgeSubsystem>(Fixture.World);
	UAcLegacyViewDomain* Legacy = NewObject<UAcLegacyViewDomain>(Bridge);
	Legacy->Subsystem = Bridge;
	UAcMapDomain* Domain = NewObject<UAcMapDomain>();
	UAcPresentationFrameDomain* Presentation = NewObject<UAcPresentationFrameDomain>(Bridge);
	UAcAudioDomain* Audio = NewObject<UAcAudioDomain>(Bridge);
	UAcMusicDomain* Music = NewObject<UAcMusicDomain>(Bridge);
	UAcFloatingCombatTextDomain* CombatText = NewObject<UAcFloatingCombatTextDomain>(Bridge);
	UAcNameplateDomain* Nameplates = NewObject<UAcNameplateDomain>(Bridge);
	UAcLowHealthWarningDomain* LowHealth = NewObject<UAcLowHealthWarningDomain>(Bridge);
	UAcSelectionIndicatorDomain* SelectionIndicator = NewObject<UAcSelectionIndicatorDomain>(Bridge);
	UAcUiModel* UiModel = NewObject<UAcUiModel>(Bridge);
	Bridge->Domains = {Presentation, Audio, Legacy, NewObject<UAcObjectMirror>(Bridge), UiModel, Music};
	Presentation->Initialize(*Bridge);
	FAcUiVitals Vitals;
	Vitals.bValid = true;
	Vitals.HealthCurrent = 1;
	Vitals.HealthMax = 100;
	FAcUiModelTestAccess::SetVitals(*UiModel, Vitals);
	CombatText->Initialize(*Bridge);
	Nameplates->Initialize(*Bridge);
	LowHealth->Initialize(*Bridge);
	SelectionIndicator->Initialize(*Bridge);
	Music->Initialize(*Bridge);
	ON_SCOPE_EXIT
	{
		Music->Deinitialize();
		SelectionIndicator->Deinitialize();
		LowHealth->Deinitialize();
		Nameplates->Deinitialize();
		CombatText->Deinitialize();
		Presentation->Deinitialize();
	};
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const EAcFloatingCombatText PreviousCombatText = Settings->GetFloatingCombatText();
	const bool bPreviousNameplates = Settings->GetNameplateHostiles();
	const bool bPreviousLowHealth = Settings->GetLowHealthWarning();
	const float PreviousThreshold = Settings->GetLowHealthWarningThreshold();
	Settings->SetFloatingCombatText(EAcFloatingCombatText::Both);
	Settings->SetNameplateHostiles(true);
	Settings->SetLowHealthWarning(true);
	Settings->SetLowHealthWarningThreshold(25.0f);
	ON_SCOPE_EXIT
	{
		Settings->SetFloatingCombatText(PreviousCombatText);
		Settings->SetNameplateHostiles(bPreviousNameplates);
		Settings->SetLowHealthWarning(bPreviousLowHealth);
		Settings->SetLowHealthWarningThreshold(PreviousThreshold);
	};
	UMattekarMapSubsystem* Map = NewObject<UMattekarMapSubsystem>(NewObject<UGameInstance>());
	FAcUiModelTestAccess::PrepareMapSubsystem(*Map, FPaths::AutomationTransientDir());
	Domain->LegacyView = Legacy;
	Domain->MapSubsystem = Map;

	// The world gates follow the native presentation (the UI preview keeps the Remastered world); Mattekar's HUD shows
	// in no Original View mode (#5387), and retail's UI is hosted natively in the emulated modes.
	// #6113: each view's selection overlay is built once; a switch shows the kept one again.
	TMap<bool, TSharedPtr<SWidget>> SelectionOverlays;
	const auto CheckPresentation = [&, this](const TCHAR* Context, bool bWorldModern, bool bHudShown, bool bRetailHosted)
	{
		const EVisibility World = AcHudVisibility::FromPresentation(true, true, Legacy->GetNativePresentationMode());
		TestTrue(FString::Printf(TEXT("%s world presentation"), Context),
			World == (bWorldModern ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed));
		const EVisibility Hud = AcHudVisibility::FromPresentation(true, true, Legacy->GetHudPresentationMode());
		TestTrue(FString::Printf(TEXT("%s HUD visibility"), Context),
			Hud == (bHudShown ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed));
		TestEqual(FString::Printf(TEXT("%s retail UI hosted"), Context), Legacy->IsRetailUiHosted(), bRetailHosted);
		SelectionIndicator->UpdateOverlayForView(Legacy);
		TestEqual(FString::Printf(TEXT("%s selection overlay ownership"), Context),
			SelectionIndicator->IsOverlayPresent(), bHudShown || bRetailHosted);
		if (SelectionIndicator->IsOverlayPresent())
		{
			TestEqual(FString::Printf(TEXT("%s selection art"), Context),
				SelectionIndicator->bOverlayUsesRetailArt, bRetailHosted);
			TSharedPtr<SWidget>& Seen = SelectionOverlays.FindOrAdd(bRetailHosted);
			if (Seen.IsValid())
			{
				TestTrue(FString::Printf(TEXT("%s selection overlay kept across switches"), Context),
					Seen == SelectionIndicator->Overlay);
			}
			Seen = SelectionIndicator->Overlay;
		}
		Domain->TickDomain(FAcFrameContextV2{}, 0.0f);
		TestEqual(FString::Printf(TEXT("%s Map presentation"), Context), Map->IsPresentationAllowed(), bWorldModern);

		CombatText->Model->Clear();
		AcFloatingCombatText::FNumber Number;
		Number.Text = TEXT("12");
		CombatText->Model->Spawn(1, FVector::ZeroVector, Number);
		FAcFrameContextV2 Frame;
		Frame.World = Fixture.World;
		Frame.bInWorld = true;
		CombatText->TickDomain(Frame, 0.0f);
		Nameplates->TickDomain(Frame, 0.0f);
		LowHealth->TickDomain(Frame, 1.0f);
		TestEqual(FString::Printf(TEXT("%s live combat text"), Context), CombatText->GetLiveCount(), bHudShown ? 1 : 0);
		const TArray<FString> Visible = Viewport.FindVisibleMattekarWidgets();
		if (bHudShown)
		{
			TestTrue(FString::Printf(TEXT("%s combat text is hosted"), Context), Visible.Contains(TEXT("SAcFloatingCombatText")));
			TestTrue(FString::Printf(TEXT("%s nameplates are hosted"), Context), Visible.Contains(TEXT("SAcNameplates")));
			TestTrue(FString::Printf(TEXT("%s low-health vignette is hosted"), Context), Visible.Contains(TEXT("SAcLowHealthWarning")));
		}
		else
		{
			TestTrue(FString::Printf(TEXT("%s has no Mattekar widgets (visible: %s)"), Context,
				*FString::Join(Visible, TEXT(", "))), Visible.IsEmpty());
		}
	};

	const auto CheckAudio = [&, this](const TCHAR* Context, bool bRemastered)
	{
		FAcFrameContextV2 Frame;
		Frame.World = Fixture.World;
		Frame.bInWorld = true;
		Frame.PresentationProvider.Provider = Presentation;
		Music->TickDomain(Frame, 0.0f);
		TestEqual(FString::Printf(TEXT("%s adaptive score is active"), Context), Music->GetLabState().bActive, bRemastered);
		TestEqual(FString::Printf(TEXT("%s audio route"), Context), Audio->GetPresentationTarget(),
			bRemastered ? EAcAudioPresentation::Remastered : EAcAudioPresentation::OriginalView);
		TestEqual(FString::Printf(TEXT("%s Remastered mixer gain"), Context),
			Audio->GetRemasteredPresentationGain(), bRemastered ? 1.0f : 0.0f);
		TestEqual(FString::Printf(TEXT("%s Original View mixer gain"), Context),
			Audio->GetOriginalViewPresentationGain(), bRemastered ? 0.0f : 1.0f);
	};
	CheckPresentation(TEXT("Remastered"), true, true, false);
	CheckAudio(TEXT("Remastered"), true);
	Legacy->Mode = EAcLegacyViewMode::Original;
	CheckPresentation(TEXT("Mode 0 retail frame"), false, false, false);
	Legacy->bEmulationActive = true;
	CheckPresentation(TEXT("Mode 1 outdoor emulation"), false, false, true);
	// #6113: leave and re-enter, so both kept overlays are shown again after being hidden.
	Legacy->bEmulationActive = false;
	Legacy->Mode = EAcLegacyViewMode::Remastered;
	CheckPresentation(TEXT("Remastered between emulations"), true, true, false);
	Legacy->Mode = EAcLegacyViewMode::Original;
	Legacy->bEmulationActive = true;
	CheckPresentation(TEXT("Mode 1 outdoor emulation revisited"), false, false, true);
	Legacy->bEmulationActive = false;
	Legacy->Mode = EAcLegacyViewMode::Remastered;
	Legacy->bLatestInWorld = true;
	Source->Set(2, SourcePriority);
	if (!TestTrue(TEXT("the native UI preview enters through the regular toggle"), Legacy->RequestToggle()))
	{
		return false;
	}
	CheckPresentation(TEXT("Mode 2 native UI preview"), true, false, true);
	CheckAudio(TEXT("Mode 2 native UI preview"), false);
	// Back in Mattekar's view the HUD returns.
	TestTrue(TEXT("the regular toggle returns to Remastered"), Legacy->RequestToggle());
	CheckPresentation(TEXT("Remastered again"), true, true, false);
	CheckAudio(TEXT("Remastered again"), true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewViewportOwnershipTest,
	"Mattekar.UI.OriginalView.ViewportOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewViewportOwnershipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Fixture(UMattekarGameViewportClient::StaticClass());
	UMattekarGameViewportClient& Viewport = *CastChecked<UMattekarGameViewportClient>(Fixture.World->GetGameViewport());
	UAcRetailUiHostWidget* Retail = CreateWidget<UAcRetailUiHostWidget>(Fixture.World, UAcRetailUiHostWidget::StaticClass());
	UGameViewportSubsystem* WidgetHost = UGameViewportSubsystem::Get();
	if (!TestNotNull(TEXT("Retail has a widget"), Retail) || !TestNotNull(TEXT("UMG has a viewport host"), WidgetHost))
	{
		return false;
	}
	Retail->AddToViewport(AcUiZBands::RetailUi);
	ON_SCOPE_EXIT { Retail->RemoveFromParent(); };
	TestTrue(TEXT("the retail UI attached"), Retail->IsInViewport());
	TestTrue(TEXT("the retail UI is allowed"), Viewport.FindVisibleMattekarWidgets().IsEmpty());

	UTextBlock* UnlistedPanel = NewObject<UTextBlock>(Fixture.World);
	UnlistedPanel->SetText(FText::FromString(TEXT("Unlisted panel")));
	Retail->Place(*UnlistedPanel, FIntPoint::ZeroValue, true);
	TestTrue(TEXT("an unexpected control inside the retail host is still reported"),
		Viewport.FindVisibleMattekarWidgets().ContainsByPredicate([](const FString& Source)
		{
			return Source.StartsWith(TEXT("Retail UI host:")) && Source.Contains(TEXT("(TextBlock)"));
		}));
	Retail->Remove(*UnlistedPanel);

	UAcInventoryRetailSurface* Inventory = CreateWidget<UAcInventoryRetailSurface>(
		Fixture.World, UAcInventoryRetailSurface::StaticClass());
	UAcRetailWindowSurface* Examination = CreateWidget<UAcRetailWindowSurface>(
		Fixture.World, UAcRetailWindowSurface::StaticClass());
	UTextureRenderTarget2D* Figure = NewObject<UTextureRenderTarget2D>(Fixture.World);
	const FIntRect FigureRect(0, 0, 32, 32);
	Inventory->SetDollFigure(Figure, FigureRect, nullptr);
	Examination->SetViewportFigure(Figure, FigureRect);
	Retail->Place(*Inventory, FIntPoint::ZeroValue, true);
	Retail->Place(*Examination, FIntPoint::ZeroValue, true);
	TestTrue(TEXT("a visible figure without recorded sources is reported"),
		Viewport.FindVisibleMattekarWidgets().Contains(TEXT("Inventory figure: figure has no submitted mesh sources")));

	AcOriginalView::FFrame ForeignFigure;
	ForeignFigure.MeshArchives.Add(TEXT("fixtures/foreign-figure.accontent"));
	AcOriginalView::FPaperDoll::RecordAssetSources(*Figure, ForeignFigure);
	const TArray<FString> FigureSources = Viewport.FindVisibleMattekarWidgets();
	TestTrue(TEXT("the inventory paperdoll reports the mesh archive painted by its figure"),
		FigureSources.Contains(TEXT("Inventory figure: Original View mesh archive outside installed DAT art: foreign-figure.accontent")));
	TestTrue(TEXT("the hosted examination portrait reports the mesh archive painted by its figure"),
		FigureSources.Contains(TEXT("Hosted window portrait: Original View mesh archive outside installed DAT art: foreign-figure.accontent")));
	Retail->Remove(*Inventory);
	Retail->Remove(*Examination);
	TestTrue(TEXT("prepared figures outside the visible host do not affect the audit"),
		Viewport.FindVisibleMattekarWidgets().IsEmpty());

	UDragDropOperation* Operation = NewObject<UDragDropOperation>(Retail);
	UTextBlock* DragText = NewObject<UTextBlock>(Operation);
	DragText->SetText(FText::FromString(TEXT("Unlisted drag")));
	Operation->DefaultDragVisual = DragText;
	const TSharedRef<SObjectWidget> SourceWidget = StaticCastSharedRef<SObjectWidget>(Retail->TakeWidget());
	const TSharedRef<FUMGDragDropOp> VisibleDecorator = FUMGDragDropOp::New(Operation, 0,
		FVector2D::ZeroVector, FVector2D::ZeroVector, 1.0f, SourceWidget);
	TArray<FString> DragSources;
	FAcPresentationOwners::AppendUnexpectedDragPaint(*VisibleDecorator, *Fixture.World, DragSources);
	TestTrue(TEXT("a visible UMG decorator outside the viewport tree reaches the audit"),
		DragSources.Contains(TEXT("UMG drag decorator: STextBlock")));
	Operation->DefaultDragVisual = nullptr;
	DragSources.Reset();
	FAcPresentationOwners::AppendUnexpectedDragPaint(*VisibleDecorator, *Fixture.World, DragSources);
	TestTrue(TEXT("the audit reads the constructed decorator even if the operation's visual reference changes"),
		DragSources.Contains(TEXT("UMG drag decorator: STextBlock")));
	const TSharedRef<FUMGDragDropOp> EmptyDecorator = FUMGDragDropOp::New(Operation, 0,
		FVector2D::ZeroVector, FVector2D::ZeroVector, 1.0f, SourceWidget);
	DragSources.Reset();
	FAcPresentationOwners::AppendUnexpectedDragPaint(*EmptyDecorator, *Fixture.World, DragSources);
	TestTrue(TEXT("the empty decorator used with a hosted retail drag paints no art"), DragSources.IsEmpty());

	Retail->SetDragIcon(UTexture2D::CreateTransient(8, 8), FVector2D::ZeroVector);
	TestTrue(TEXT("the hosted drag also verifies where its texture came from"),
		Viewport.FindVisibleMattekarWidgets().Contains(TEXT("Retail UI host: unknown drag texture")));
	Retail->SetDragIcon(nullptr, FVector2D::ZeroVector);

	UHorizontalBox* Row = NewObject<UHorizontalBox>(Fixture.World);
	Row->AddChildToHorizontalBox(UnlistedPanel);
	UVerticalBox* Column = NewObject<UVerticalBox>(Fixture.World);
	Column->AddChildToVerticalBox(Row);
	UOverlay* Layout = NewObject<UOverlay>(Fixture.World);
	Layout->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Layout->AddChildToOverlay(Column);
	TestTrue(TEXT("the UMG overlay attached"), WidgetHost->AddWidget(Layout, FGameViewportWidgetSlot{}));
	ON_SCOPE_EXIT { WidgetHost->RemoveWidget(Layout); };
	const TArray<FString> Visible = Viewport.FindVisibleMattekarWidgets();
	TestEqual(TEXT("a new UMG panel is Mattekar-owned by default"), Visible.Num(), 1);
	TestTrue(TEXT("the visible content is reported through the layout widgets"), Visible.Contains(TEXT("STextBlock")));
	UnlistedPanel->SetVisibility(ESlateVisibility::Collapsed);
	TestTrue(TEXT("nested UMG layouts with collapsed content have no visible presentation"),
		Viewport.FindVisibleMattekarWidgets().IsEmpty());

	const TSharedRef<SButton> UnlistedOverlay = SNew(SButton);
	AcMarkRetailPresentation(*UnlistedOverlay);
	Viewport.AddViewportWidgetContent(UnlistedOverlay);
	TestTrue(TEXT("a Mattekar control remains visible to the audit after it is mis-tagged as retail"),
		Viewport.FindVisibleMattekarWidgets().Contains(TEXT("SButton")));
	Viewport.RemoveViewportWidgetContent(UnlistedOverlay);
	TestTrue(TEXT("a detached overlay can be held for reuse"), Viewport.FindVisibleMattekarWidgets().IsEmpty());

	const UAcSelectionIndicatorDomain* Indicator = NewObject<UAcSelectionIndicatorDomain>(Fixture.World);
	const TSharedRef<SWidget> RemasteredMarker = Indicator->CreateOverlay(false);
	Viewport.AddViewportWidgetContent(RemasteredMarker, AcUiZBands::SelectionIndicator);
	TestTrue(TEXT("Original View rejects the Remastered selection marker"),
		Viewport.FindVisibleMattekarWidgets().Contains(TEXT("SAcSelectionIndicator")));
	Viewport.RemoveViewportWidgetContent(RemasteredMarker);
	const TSharedRef<SWidget> RetailMarker = Indicator->CreateOverlay(true);
	Viewport.AddViewportWidgetContent(RetailMarker, AcUiZBands::SelectionIndicator);
	TestTrue(TEXT("Original View allows the retail selection marker"),
		Viewport.FindVisibleMattekarWidgets().IsEmpty());
	Viewport.RemoveViewportWidgetContent(RetailMarker);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewBrightnessOwnershipTest,
	"Mattekar.UI.OriginalView.BrightnessOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewBrightnessOwnershipTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture(UMattekarGameViewportClient::StaticClass(), EWorldType::Game);
	UMattekarGameViewportClient& Viewport = *CastChecked<UMattekarGameViewportClient>(Fixture.World->GetGameViewport());
	UAcBridgeSubsystem* Bridge = Fixture.World->GetSubsystem<UAcBridgeSubsystem>();
	UAcLegacyViewDomain* Legacy = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	if (!TestNotNull(TEXT("Original View domain"), Legacy))
	{
		return false;
	}

	const int32 Before = Fixture.Layer->GetChildren()->Num();
	Legacy->Mode = EAcLegacyViewMode::Original;
	Legacy->SyncOriginalViewBrightness(Fixture.World);
	if (!TestEqual(TEXT("Original View mounts its retail brightness ramp"),
		Fixture.Layer->GetChildren()->Num(), Before + 1))
	{
		return false;
	}
	// The layout fixture associates the viewport with the world context. Pass that world to the audit directly.
	FAcPresentationOwners Audit;
	Audit.RecordWidget(Fixture.Layer->GetChildren()->GetChildAt(Before));
	TestFalse(TEXT("the owned ramp is accepted by the viewport audit"),
		Audit.FindVisibleMattekarWidgets(Fixture.World).Contains(TEXT("SAcOriginalViewBrightness")));

	UAcLegacyViewSurface* Foreign = NewObject<UAcLegacyViewSurface>(Fixture.World);
	Foreign->UpdateBrightness(&Viewport);
	if (TestEqual(TEXT("the foreign brightness ramp is mounted"),
		Fixture.Layer->GetChildren()->Num(), Before + 2))
	{
		Audit.RecordWidget(Fixture.Layer->GetChildren()->GetChildAt(Before + 1));
		TestTrue(TEXT("another ramp widget of the same type is still reported"),
			Audit.FindVisibleMattekarWidgets(Fixture.World).Contains(TEXT("SAcOriginalViewBrightness")));
	}
	Foreign->UpdateBrightness(nullptr);

	Legacy->RequestExit(TEXT("brightness ownership test"));
	TestEqual(TEXT("Original View returns to Remastered"),
		Legacy->GetHudPresentationMode(), EAcLegacyViewMode::Remastered);
	TestEqual(TEXT("returning to Remastered removes the brightness ramp"), Fixture.Layer->GetChildren()->Num(), Before);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
