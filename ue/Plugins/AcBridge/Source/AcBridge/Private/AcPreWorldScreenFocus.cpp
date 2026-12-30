// Pre-world screen focus, keyboard navigation, responsive layout, and narration.
// UAcPreWorldScreen is declared once in the public header and implemented across several
// translation units; this file carries focus tracking, roster/creation focus movement, responsive layout, and status/context narration. Pure code motion split out of
// AcPreWorldScreen.cpp -- behavior is unchanged.

#include "AcPreWorldScreen.h"
#include "AcAppearanceEditor.h"

#include "AcCharacterCreateStage.h"
#include "AcCharacterScreenStyle.h"
#include "AcCharacterSelectStage.h"
#include "AcPreWorldArt.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcPreWorldTownMap.h"
#include "AcProjectLinks.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiSection.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextWrap.h"
#include "AcHudPanel.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/ScaleBox.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiPage.h"
#include "Widgets/Text/STextBlock.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SafeZone.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/LocalPlayer.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MattekarSettingsSubsystem.h"
#include "AcBrightnessCalibrationLayer.h"
#include "AcCharacterLeaveQuestion.h"
#include "AcKeybindPresetLayer.h"
#include "AcUiThemePickerLayer.h"

FString UAcPreWorldScreen::GetFocusedControlName() const
{
	auto FocusedName = [](const UWidget* Widget) -> FString
	{
		return Widget != nullptr && Widget->HasKeyboardFocus()
			? Widget->GetName() : FString();
	};
	if (BrightnessCalibration)
	{
		const FString Name = BrightnessCalibration->GetFocusedControlName();
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	if (LeaveQuestion)
	{
		const FString Name = LeaveQuestion->GetFocusedControlName();
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	if (KeybindPreset)
	{
		const FString Name = KeybindPreset->GetFocusedControlName();
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	if (ThemePicker)
	{
		const FString Name = ThemePicker->GetFocusedControlName();
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	for (const UAcPreWorldRosterButton* Button : RosterButtons)
	{
		const FString Name = FocusedName(Button);
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	int32 StepperDirection = 0;
	if (const UAcUiStepper* Stepper = FindFocusedCreationStepper(StepperDirection))
	{
		// The name tooling reaches the arrow by: CreationHeritage/Increase.
		return Stepper->GetName() + (StepperDirection == 0 ? TEXT("") : StepperDirection < 0 ? TEXT("/Decrease") : TEXT("/Increase"));
	}
	for (const UAcAppearanceEditor* Editor : {AppearanceEditor.Get(), ClothingEditor.Get()})
	{
		for (const UAcUiButton* Swatch : Editor ? Editor->GetShownSwatches() : TArray<UAcUiButton*>())
		{
			if (Swatch->HasKeyboardFocus())
			{
				return Swatch->GetName();
			}
		}
	}
	int32 SkillDirection = 0;
	if (const int32 Skill = FindFocusedCreationSkill(SkillDirection); Skill != INDEX_NONE)
	{
		// A skill row's own buttons, CreationSkill14Lower and CreationSkill14Raise, or the row itself, CreationSkill14.
		return FString::Printf(TEXT("CreationSkill%d%s"), Skill,
			SkillDirection == 0 ? TEXT("") : SkillDirection < 0 ? TEXT("Lower") : TEXT("Raise"));
	}
	for (const UAcPreWorldTownMarkerButton* Button : TownMarkerButtons)
	{
		const FString Name = FocusedName(Button);
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	if (const int32 FocusedTab = FindFocusedCreationTab(); FocusedTab != INDEX_NONE)
	{
		// The name tooling reaches the tab by: PreWorldCreationNav/Tab0.
		return CreationNav->GetName() + AcUiKitChrome::NameSeparator + CreationNav->GetTabButton(FocusedTab)->GetName();
	}
	if (CreateStage)
	{
		const FString Name = CreateStage->GetFocusedName();
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	if (SelectStage)
	{
		const UAcProjectLinks& Links = SelectStage->GetLinks();
		for (const UAcUiButton* Link : {&Links.GetWebsite(), &Links.GetDiscord()})
		{
			if (Link->HasKeyboardFocus())
			{
				return Link->GetName();
			}
		}
	}
	for (const UWidget* Widget :
		 {static_cast<const UWidget*>(LoadDecalCheck),
		  static_cast<const UWidget*>(LoadRynthCoreCheck),
		  static_cast<const UWidget*>(EnterButton),
		  static_cast<const UWidget*>(CreateButton),
		  static_cast<const UWidget*>(DeleteButton),
		  static_cast<const UWidget*>(RestoreButton),
		  static_cast<const UWidget*>(ServerListButton),
		  static_cast<const UWidget*>(SettingsButton),
		  static_cast<const UWidget*>(QuitButton),
		  static_cast<const UWidget*>(DeleteNameBox),
		  static_cast<const UWidget*>(ConfirmDeleteButton),
		  static_cast<const UWidget*>(CancelDeleteButton),
		  static_cast<const UWidget*>(NameBox),
		  static_cast<const UWidget*>(RandomizeButton),
		  static_cast<const UWidget*>(SubmitCreateButton),
		  static_cast<const UWidget*>(ConfirmAttributesButton),
		  static_cast<const UWidget*>(CancelCreateButton)})
	{
		const FString Name = FocusedName(Widget);
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
	return FString();
}

void UAcPreWorldScreen::RestoreFocusAfterModal()
{
	// Over the open calibration (the System Menu closing on it), focus goes back to its buttons.
	if ((BrightnessCalibration && BrightnessCalibration->RestoreFocus()) ||
		(KeybindPreset && KeybindPreset->RestoreFocus()) || (ThemePicker && ThemePicker->RestoreFocus()) ||
		(LeaveQuestion && LeaveQuestion->RestoreFocus()))
	{
		return;
	}
	if (!GetFocusedControlName().IsEmpty())
	{
		return;
	}
	if (bWasCreating)
	{
		if (!IsCreationFocused())
		{
			FocusCreationPage();
		}
		return;
	}
	if (AreRosterControlsHidden())
	{
		// A waiting state hides the controls: the screen holds the keyboard until they return.
		FocusControl(this);
		return;
	}
	for (UAcPreWorldRosterButton* Button : RosterButtons)
	{
		if (Button != nullptr && Button->GetIsEnabled() &&
			(Button->GetCharacterGid() == RosterFocusGid || RosterFocusGid == 0))
		{
			FocusControl(Button);
			if (RosterListScroll != nullptr)
			{
				AcCharacterScreenStyle::ScrollIntoView(*RosterListScroll, *Button);
			}
			return;
		}
	}
	for (UButton* Button :
		 {EnterButton, CreateButton, DeleteButton, SettingsButton, QuitButton})
	{
		if (Button != nullptr && Button->GetIsEnabled())
		{
			FocusControl(Button);
			return;
		}
	}
}

TSharedRef<SWidget> UAcPreWorldScreen::RebuildWidget()
{
	bLayoutSettlePending = true;
	TWeakObjectPtr<UAcPreWorldScreen> WeakScreen(this);
	return AcUiTextWrap::MakeLayoutSettleBox(Super::RebuildWidget(), [WeakScreen](SWidget& Content, const FGeometry& Geometry)
		{
			if (UAcPreWorldScreen* Screen = WeakScreen.Get())
			{
				Screen->TickLayoutSettle(Content, Geometry);
			}
		});
}

void UAcPreWorldScreen::TickLayoutSettle(SWidget& Content, const FGeometry& Geometry)
{
	// As a HUD panel's pass (AcHudPanelSettle.cpp), and switched off by the same diagnostic, ac.UiLayoutSettle 0.
	AcUiTextWrap::ReleaseSettleSeeds(LayoutSettleSeeds);
	const bool bSettle = UAcHudPanel::IsLayoutSettleEnabled();
	if (!bSettle)
	{
		AcUiTextWrap::ReleaseSettleSeeds(LayoutSettleSeeds, true);
	}
	const FVector2D Canvas(Geometry.GetLocalSize());
	bool bPass = bSettle && (bLayoutSettlePending || !Canvas.Equals(LayoutSettleCanvas, 0.5));
	const auto BeginPass = [this, &Content, &Geometry]()
	{
		LayoutSettleContent = &Content;
		LayoutSettleGeometry = Geometry;
		bLayoutSettlePrepassed = false;
	};
	if (bPass)
	{
		BeginPass();
	}
	const bool bFrameChanged = UpdateResponsiveFrame();
	if (bSettle && bFrameChanged && !bPass)
	{
		// A new frame or compact layout no pass asked for (a Text Scale change): this paint lays it out too.
		bPass = true;
		BeginPass();
	}
	if (bPass)
	{
		// The lists that switch between fitting and scrolling keep their bar's room, so their rows keep their width.
		for (UScrollBox* Scroll : {RosterScroll.Get(), RosterListScroll.Get(), LoreScroll.Get()})
		{
			if (Scroll)
			{
				AcUiTextWrap::ReserveScrollBarRoom(*Scroll);
			}
		}
		if (UScrollBox* DetailScroll = CreationSkillDetail ? Cast<UScrollBox>(CreationSkillDetail->GetContent()) : nullptr)
		{
			AcUiTextWrap::ReserveScrollBarRoom(*DetailScroll);
		}
		AcUiTextWrap::SettleLayout(*this, Content, Geometry, LayoutSettleSeeds);
		bLayoutSettlePrepassed = true;
		FitRosterBrand(Content, Geometry, bSettle);
	}
	else if (!bSettle)
	{
		FitRosterBrand(Content, Geometry, bSettle);
	}
	// The pictures fit the column this paint gives them (the wrapped summary over them included).
	UpdateResponsiveLayout(bFrameChanged);
	if (bPass)
	{
		if (!bLayoutSettlePrepassed)
		{
			Content.MarkPrepassAsDirty();
			Content.SlatePrepass(Geometry.Scale);
		}
		LayoutSettleContent = nullptr;
		bLayoutSettlePending = false;
		LayoutSettleCanvas = Canvas;
	}
}

void UAcPreWorldScreen::FitRosterBrand(SWidget& Content, const FGeometry& Geometry, bool bSettle)
{
	if (!RosterBrandFit || !RosterBrandColumn)
	{
		return;
	}
	if (!bSettle)
	{
		if (RosterBrandFit->GetStretch() != EStretch::ScaleToFit)
		{
			RosterBrandFit->SetStretch(EStretch::ScaleToFit);
		}
		return;
	}
	if (RosterBrandFit->GetStretch() != EStretch::UserSpecified)
	{
		RosterBrandFit->SetStretch(EStretch::UserSpecified);
	}
	const UWidget* Brand = RosterBrandFit->GetContent();
	const TSharedPtr<SWidget> BrandSlate = Brand ? Brand->GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> ColumnSlate = RosterBrandColumn->GetCachedWidget();
	if (!BrandSlate.IsValid() || !ColumnSlate.IsValid())
	{
		return;
	}
	// The column's room with the wordmark at its whole size: the column is centred in its share of the row, so it is
	// as wide as its widest part while that fits the share, and the share's width when the wordmark would overrun it.
	RosterBrandFit->SetUserSpecifiedScale(1.0f);
	Content.MarkPrepassAsDirty();
	Content.SlatePrepass(Geometry.Scale);
	const double Whole = BrandSlate->GetDesiredSize().X;
	FGeometry Column;
	float Scale = 1.0f;
	if (Whole > 1.0 && AcUiTextWrap::FindArrangedGeometry(Content, Geometry, *ColumnSlate, Column))
	{
		const double Room = Column.GetLocalSize().X;
		if (Room > 1.0)
		{
			// Clamp decorative fixed-width children and seed text wrap widths to the column so nothing overflows.
			if (BrandRuleWidth)
			{
				BrandRuleWidth->SetWidthOverride(FMath::Min(260.0f, static_cast<float>(Room)));
			}
			if (TipCard)
			{
				TipCard->SetMaxDesiredWidth(FMath::Min(380.0f, static_cast<float>(Room)));
			}
			if (BrandTagline)
			{
				AcUiTextWrap::SetKnownWrapWidth(*BrandTagline, static_cast<float>(Room));
			}
			if (RosterBrandSelectionText)
			{
				AcUiTextWrap::SetKnownWrapWidth(*RosterBrandSelectionText, static_cast<float>(Room));
			}
		}
		Scale = static_cast<float>(FMath::Clamp(Room / Whole, 0.01, 1.0));
		// The font is measured at the scale it draws at, which is not exactly proportional (glyph sizes snap): take
		// the wordmark's measured width at that scale, and step down until it fits the room.
		for (int32 Step = 0; Step < 4 && Scale < 1.0f; ++Step)
		{
			BrandSlate->MarkPrepassAsDirty();
			BrandSlate->SlatePrepass(Geometry.Scale * Scale);
			const double Drawn = BrandSlate->GetDesiredSize().X * Scale;
			if (Drawn <= Room + 0.25)
			{
				break;
			}
			Scale = static_cast<float>(FMath::Max(0.01, Scale * (Room / Drawn) - 0.002));
		}
	}
	RosterBrandFit->SetUserSpecifiedScale(Scale);
	MarkLaidOutGeometryStale();
	FitTipCard(Content, Geometry);
}

void UAcPreWorldScreen::FitTipCard(SWidget& Content, const FGeometry& Geometry)
{
	// The tip and optional branding (emblem, rule, tagline) yield in order when a small screen or large UI/Text
	// scale leaves too little height, keeping the wordmark and selected character name inside the column.
	bTipNoRoom = SelectStage && !SelectStage->HasTipRoom();
	bBrandEmblemCollapsed = false;
	bBrandTaglineCollapsed = false;
	UpdateTipVisibility();
	if (BrandEmblemPlate)
	{
		BrandEmblemPlate->SetVisibility(bHasBrandEmblem ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (BrandRuleWidth)
	{
		BrandRuleWidth->SetVisibility(ESlateVisibility::Visible);
	}
	if (BrandTagline)
	{
		BrandTagline->SetVisibility(ESlateVisibility::Visible);
	}
	const TSharedPtr<SWidget> ColumnSlate = RosterBrandColumn ? RosterBrandColumn->GetCachedWidget() : nullptr;
	const UWidget* RowParent = RosterBrandColumn ? RosterBrandColumn->GetParent() : nullptr;
	const TSharedPtr<SWidget> RowSlate = RowParent ? RowParent->GetCachedWidget() : nullptr;
	if (!ColumnSlate.IsValid())
	{
		return;
	}
	const auto OverflowsColumn = [&]() -> bool
	{
		Content.MarkPrepassAsDirty();
		Content.SlatePrepass(Geometry.Scale);
		// Compare against the parent row's height: RosterBrandColumn is VAlign_Center in the horizontal box, so
		// Slate arranges it at its own desired height even when that overflows the row.
		FGeometry Bounds;
		const SWidget& LimitWidget = RowSlate.IsValid() ? *RowSlate : *ColumnSlate;
		return AcUiTextWrap::FindArrangedGeometry(Content, Geometry, LimitWidget, Bounds)
			&& ColumnSlate->GetDesiredSize().Y > Bounds.GetLocalSize().Y + 0.5;
	};
	if (!SelectStage && TipCard && TipCard->GetVisibility() != ESlateVisibility::Collapsed && OverflowsColumn())
	{
		bTipNoRoom = true;
		UpdateTipVisibility();
	}
	if (BrandEmblemPlate && BrandEmblemPlate->GetVisibility() != ESlateVisibility::Collapsed && OverflowsColumn())
	{
		bBrandEmblemCollapsed = true;
		BrandEmblemPlate->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (BrandTagline && BrandTagline->GetVisibility() != ESlateVisibility::Collapsed && OverflowsColumn())
	{
		bBrandTaglineCollapsed = true;
		if (BrandRuleWidth)
		{
			BrandRuleWidth->SetVisibility(ESlateVisibility::Collapsed);
		}
		BrandTagline->SetVisibility(ESlateVisibility::Collapsed);
		Content.MarkPrepassAsDirty();
		Content.SlatePrepass(Geometry.Scale);
	}
	MarkLaidOutGeometryStale();
}

bool UAcPreWorldScreen::FindLaidOutGeometry(const UWidget& Widget, FGeometry& OutGeometry)
{
	const TSharedPtr<SWidget> Target = Widget.GetCachedWidget();
	if (!Target.IsValid())
	{
		return false;
	}
	if (!LayoutSettleContent)
	{
		OutGeometry = Widget.GetCachedGeometry();
		return true;
	}
	if (!bLayoutSettlePrepassed)
	{
		// What changed since this paint's prepass (the frame, a page's blocks) lays out first.
		LayoutSettleContent->MarkPrepassAsDirty();
		LayoutSettleContent->SlatePrepass(LayoutSettleGeometry.Scale);
		bLayoutSettlePrepassed = true;
	}
	return AcUiTextWrap::FindArrangedGeometry(*LayoutSettleContent, LayoutSettleGeometry, *Target, OutGeometry);
}

bool UAcPreWorldScreen::UpdateResponsiveFrame()
{
	if (!Frame || !Backdrop)
	{
		return false;
	}
	// The room the screen gives the backdrop: in this paint during a settle pass, so the frame is the viewport's from
	// the first paint (#2475 S3), rather than the default 1600x900 for a frame.
	FGeometry BackdropGeometry;
	const FVector2D ViewportSize = FindLaidOutGeometry(*Backdrop, BackdropGeometry)
		? FVector2D(BackdropGeometry.GetLocalSize()) : FVector2D::ZeroVector;
	if (ViewportSize.X <= 1.0f || ViewportSize.Y <= 1.0f)
	{
		return false;
	}
	const FAcPreWorldResponsiveSize Responsive =
		AcPreWorldResponsiveSize(
			{
				static_cast<float>(ViewportSize.X),
				static_cast<float>(ViewportSize.Y),
				480.0f,
				320.0f,
				static_cast<float>(ViewportSize.X),
				static_cast<float>(ViewportSize.Y),
				SelectStage ? 0.0f : 8.0f
			});
	const FVector2D DesiredSize(
		Responsive.Width, Responsive.Height);
	const bool bFrameChanged = !LastResponsiveAppliedSize.Equals(DesiredSize, 0.5f);
	if (bFrameChanged)
	{
		Frame->SetWidthOverride(DesiredSize.X);
		Frame->SetHeightOverride(DesiredSize.Y);
		LastResponsiveAppliedSize = DesiredSize;
		++ResponsiveUpdateCount;
		MarkLaidOutGeometryStale();
	}
	bool bStageMoved = false;
	if (SelectStage && SelectStage->IsShown() && SelectStage->Fit(DesiredSize))
	{
		bStageMoved = true;
		if (bTipNoRoom == SelectStage->HasTipRoom())
		{
			// The tip comes or goes with the room, and the rest is placed round what is left, in this same paint.
			bTipNoRoom = !bTipNoRoom;
			UpdateTipVisibility();
			const TSharedRef<SWidget> Utilities = SelectStage->GetUtilityColumn().TakeWidget();
			Utilities->MarkPrepassAsDirty();
			Utilities->SlatePrepass(BackdropGeometry.Scale);
			SelectStage->Fit(DesiredSize);
		}
		MarkLaidOutGeometryStale();
	}
	if (CreateStage && CreateStage->IsShown() && CreateStage->Fit(DesiredSize))
	{
		bStageMoved = true;
		MarkLaidOutGeometryStale();
	}
	// A short Skills page puts its detail box beside the list (#2192): the column changed, so its pictures and
	// blocks are chosen again.
	bool bCompactChanged = false;
	if (UpdateCreatorCompactLayout())
	{
		RefreshCreationContext();
		MarkLaidOutGeometryStale();
		bCompactChanged = true;
	}
	return bFrameChanged || bCompactChanged || bStageMoved;
}

void UAcPreWorldScreen::UpdateResponsiveLayout(bool bFrameChanged)
{
	if (LastResponsiveAppliedSize.X <= 1.0f || LastResponsiveAppliedSize.Y <= 1.0f)
	{
		return;
	}
	const FVector2D DesiredSize = LastResponsiveAppliedSize;
	// The creator's context column holds what the frame leaves under the title block, the page tabs
	// and the actions, less the summary over the picture; that depends on Text Scale, so it is measured
	// rather than guessed from the frame (#2078). In a settle pass it is this paint's column (#2475 S3), so the
	// pictures fit it on the paint that shows the page; otherwise the last paint's, a frame after a change no pass saw.
	// -1 while the column is hidden or not laid out yet: the pictures keep their frame-derived sizes.
	float ContextHeight = -1.0f;
	FGeometry ColumnGeometry;
	const float ColumnHeight = CreationPreviewColumn && FindLaidOutGeometry(*CreationPreviewColumn, ColumnGeometry)
		? static_cast<float>(ColumnGeometry.GetLocalSize().Y) : 0.0f;
	if (CreationPreviewColumn && CreationPreviewColumn->GetVisibility() != ESlateVisibility::Collapsed &&
		ColumnHeight > 1.0f)
	{
		ContextHeight = ColumnHeight;
		if (CreationSummaryText && CreationSummaryText->GetVisibility() != ESlateVisibility::Collapsed)
		{
			ContextHeight -= static_cast<float>(CreationSummaryText->GetDesiredSize().Y) + 6.0f;
		}
		ContextHeight = FMath::Max(ContextHeight, 0.0f);
	}
	// What the lore page gets under the art (MeasureLoreBudget). The column is a Fill slot, so the lore's
	// wrap width does not follow the art's height and this cannot feed back on itself.
	const float LoreNeed = MeasureLoreBudget();
	// The preview's render target follows the pixels it is presented at.
	FGeometry PreviewGeometry;
	if (Domain && PreviewImage && PreviewImage->IsVisible() && FindLaidOutGeometry(*PreviewImage, PreviewGeometry))
	{
		const float PresentedPixels = static_cast<float>(PreviewGeometry.GetAbsoluteSize().X);
		if (PresentedPixels > 1.0f)
		{
			Domain->SetPreviewPresentedPixels(PresentedPixels);
		}
	}
	// A new budget (another Text Scale, a lore shown or hidden) lays out again, with 2 units of hysteresis.
	if (!bFrameChanged && FMath::IsNearlyEqual(ContextHeight, LastCreationContextHeight, 0.5f) &&
		FMath::IsNearlyEqual(LoreNeed, LastCreationLoreNeed, 2.0f))
	{
		return;
	}
	LastCreationContextHeight = ContextHeight;
	LastCreationLoreNeed = LoreNeed;
	MarkLaidOutGeometryStale();
	const FAcPreWorldPreviewSize PreviewSize =
		AcPreWorldPreviewSize(DesiredSize.X, DesiredSize.Y);
	if (PreviewFrame && PreviewImage)
	{
		const UWidget* PreviewControls = WidgetTree->FindWidget(TEXT("PreWorldPreviewControls"));
		const float PreviewEdge = AcPreWorldFitContextExtent(PreviewSize.Width, ContextHeight,
			PreviewControls ? static_cast<float>(PreviewControls->GetDesiredSize().Y) : 0.0f);
		PreviewFrame->SetWidthOverride(PreviewEdge);
		PreviewFrame->SetHeightOverride(PreviewEdge);
		PreviewImage->SetDesiredSizeOverride(FVector2D(PreviewEdge, PreviewEdge));
	}
	// The lore page under the illustration or the map takes its budget; the art gives way first, down to
	// its floor, and keeps the rest. The budget does not follow the passage shown, so the art (the town
	// map's markers too) holds still from one choice to the next.
	const float ArtHeight = AcPreWorldSplitContextColumn(ContextHeight, LoreNeed);
	if (IllustrationFrame)
	{
		// The retail illustrations are 265x451; keep that aspect.
		const float IllustrationHeight = AcPreWorldFitContextExtent(PreviewSize.Height, ArtHeight, 0.0f);
		IllustrationFrame->SetHeightOverride(IllustrationHeight);
		IllustrationFrame->SetWidthOverride(
			IllustrationHeight * (265.0f / 451.0f));
	}
	if (MapFrame)
	{
		const float MapEdge = CreateStage ? CreateStage->GetMapEdge() : AcPreWorldFitContextExtent(
			AcPreWorldMapPresentedEdge(PreviewSize.Width, DesiredSize.Y), ArtHeight, 0.0f);
		MapFrame->SetWidthOverride(MapEdge);
		MapFrame->SetHeightOverride(MapEdge);
		// Marker offsets are absolute in presented map space, so they are
		// replaced whenever that space changes.
		if ((!LastMapPresentedSize.Equals(FVector2D(MapEdge, MapEdge), 0.5f) ||
				(TownMap && MapBlock && MapBlock->GetVisibility() != ESlateVisibility::Collapsed &&
					TownMap->HasLand() != bMarkersOnLand)) &&
			MapBlock && MapBlock->GetVisibility() != ESlateVisibility::Collapsed)
		{
			RebuildTownMarkers();
		}
	}
}

TArray<FString> UAcPreWorldScreen::ReferenceLorePassages() const
{
	if (!ReferenceLoreOverride.IsEmpty())
	{
		return ReferenceLoreOverride;
	}
	TArray<FString> Passages;
	if (PreWorldArt)
	{
		// The retail heritage keys: 1 Aluvian, 3 Sho. The user's rule of thumb (review 15): these fit,
		// with a line to spare, and anything longer scrolls.
		for (const int32 HeritageKey : {1, 3})
		{
			if (const FAcPreWorldArtOption* Heritage = PreWorldArt->FindHeritage(HeritageKey))
			{
				if (!Heritage->Lore.IsEmpty())
				{
					Passages.Add(Heritage->Lore);
				}
			}
		}
	}
	return Passages;
}

float UAcPreWorldScreen::MeasureLoreBudget()
{
	if (!LorePanel || !LoreText || LorePanel->GetVisibility() == ESlateVisibility::Collapsed)
	{
		return -1.0f;
	}
	// The page's own need: its desired height (the whole passage: its scroll box asks for all of it) and
	// the gap above it.
	const float Need = static_cast<float>(LorePanel->GetDesiredSize().Y) + 10.0f;
	const TArray<FString> Passages = ReferenceLorePassages();
	// The width the passage wraps at (the page keeps its scroll bar's room whether or not it scrolls, #2475 S3).
	FGeometry LoreGeometry;
	const float WrapWidth = FindLaidOutGeometry(*LoreText, LoreGeometry)
		? static_cast<float>(LoreGeometry.GetLocalSize().X) : 0.0f;
	if (Passages.IsEmpty() || WrapWidth <= 1.0f)
	{
		return Need;
	}
	const FSlateFontInfo& Font = LoreText->GetFont();
	int32 PassageCharacters = 0;
	for (const FString& Passage : Passages)
	{
		PassageCharacters += Passage.Len();
	}
	const FString Key = FString::Printf(TEXT("%.1f|%s|%.2f|%d|%d"), WrapWidth,
		*GetNameSafe(Font.FontObject), Font.Size, Passages.Num(), PassageCharacters);
	if (Key != CachedReferenceLoreKey)
	{
		const auto Measure = [&Font](const FString& Text, float Width)
		{
			TSharedRef<STextBlock> Block = SNew(STextBlock)
				.Text(FText::FromString(Text))
				.Font(Font)
				.WrapTextAt(Width)
				.LineHeightPercentage(UAcUiPage::ProseLineHeightPercentage);
			Block->SlatePrepass(1.0f);
			return static_cast<float>(Block->GetDesiredSize().Y);
		};
		float Tallest = 0.0f;
		for (const FString& Passage : Passages)
		{
			Tallest = FMath::Max(Tallest, Measure(Passage, WrapWidth));
		}
		// One more line for the buffer.
		CachedReferenceLoreHeight = Tallest + Measure(TEXT("X"), 0.0f);
		CachedReferenceLoreKey = Key;
	}
	// The page without its passage (title, rule, padding and the gap), plus the reference passage.
	const float Chrome = Need - static_cast<float>(LoreText->GetDesiredSize().Y);
	return Chrome + CachedReferenceLoreHeight;
}

bool UAcPreWorldScreen::MoveRosterFocus(int32 Direction)
{
	if (Direction == 0 || RosterButtons.IsEmpty())
	{
		return false;
	}
	UAcPreWorldModel* Model =
		Domain != nullptr ? Domain->GetModel() : nullptr;
	if (Model == nullptr)
	{
		return false;
	}
	if (Model->GetOperationStatus() ==
		EAcPreWorldOperationStatus::Pending)
	{
		return true;
	}
	TArray<UButton*> ActionButtons = {
		EnterButton, CreateButton, DeleteButton, SettingsButton, ServerListButton, QuitButton};
	// The server list shows in lobby mode only (ADR 0054): a collapsed button takes no focus.
	ActionButtons.RemoveAll([](const UButton* Button) { return Button != nullptr && !Button->IsVisible(); });
	// The plugin ticks (Load Decal, #5934, then Load RynthCore) sit between the roster and the actions where offered.
	TArray<UAcUiCheckBox*> Ticks = {LoadDecalCheck, LoadRynthCoreCheck};
	Ticks.RemoveAll([](const UAcUiCheckBox* Tick) { return Tick == nullptr || !Tick->IsVisible() || !Tick->GetIsEnabled(); });
	const int32 FocusedTick = Ticks.IndexOfByPredicate([](const UAcUiCheckBox* Tick) { return Tick->HasKeyboardFocus(); });
	const bool bTickFocused = FocusedTick != INDEX_NONE;
	if (bTickFocused && Ticks.IsValidIndex(FocusedTick + Direction))
	{
		FocusControl(Ticks[FocusedTick + Direction]);
		return true;
	}
	if (bTickFocused && Direction > 0)
	{
		for (UButton* ActionButton : ActionButtons)
		{
			if (ActionButton != nullptr && ActionButton->GetIsEnabled())
			{
				FocusControl(ActionButton);
				break;
			}
		}
		return true;
	}
	for (UButton* ActionButton : ActionButtons)
	{
		if (bTickFocused || (ActionButton != nullptr &&
			ActionButton->HasKeyboardFocus()))
		{
			if (Direction < 0 && !Ticks.IsEmpty() && !bTickFocused)
			{
				FocusControl(Ticks.Last());
				return true;
			}
			if (Direction < 0)
			{
				UAcPreWorldRosterButton* Fallback = nullptr;
				for (UAcPreWorldRosterButton* Candidate :
					 RosterButtons)
				{
					if (Candidate != nullptr &&
						Candidate->GetIsEnabled())
					{
						if (Fallback == nullptr)
						{
							Fallback = Candidate;
						}
						if (Candidate->GetCharacterGid() !=
							RosterFocusGid)
						{
							continue;
						}
						FocusControl(Candidate);
						if (RosterListScroll != nullptr)
						{
							AcCharacterScreenStyle::ScrollIntoView(*RosterListScroll, *Candidate);
						}
						if (AcPreWorldShouldResubmitRosterSelection(
							static_cast<uint64>(
								Candidate->GetCharacterGid()),
							static_cast<uint64>(
								Model->GetSelectedGid())))
						{
							ActivateRosterIdentity(
								Candidate->GetCharacterGid());
						}
						return true;
					}
				}
				if (Fallback != nullptr)
				{
					FocusControl(Fallback);
					if (RosterListScroll != nullptr)
					{
						AcCharacterScreenStyle::ScrollIntoView(*RosterListScroll, *Fallback);
					}
					ActivateRosterIdentity(
						Fallback->GetCharacterGid());
				}
			}
			return true;
		}
	}
	int32 FocusedIndex = INDEX_NONE;
	for (int32 Index = 0; Index < RosterButtons.Num(); ++Index)
	{
		if (RosterButtons[Index] != nullptr &&
			RosterButtons[Index]->HasKeyboardFocus())
		{
			FocusedIndex = Index;
			break;
		}
	}
	if (FocusedIndex == INDEX_NONE)
	{
		return false;
	}
	for (int32 CandidateIndex = FocusedIndex + Direction;
		 RosterButtons.IsValidIndex(CandidateIndex);
		 CandidateIndex += Direction)
	{
		UAcPreWorldRosterButton* Candidate =
			RosterButtons[CandidateIndex];
		if (Candidate != nullptr && Candidate->GetIsEnabled())
		{
			RosterFocusGid = Candidate->GetCharacterGid();
			FocusControl(Candidate);
			if (RosterListScroll != nullptr)
			{
				AcCharacterScreenStyle::ScrollIntoView(*RosterListScroll, *Candidate);
			}
			ActivateRosterIdentity(Candidate->GetCharacterGid());
			return true;
		}
	}
	if (Direction > 0 && !Ticks.IsEmpty())
	{
		FocusControl(Ticks[0]);
		return true;
	}
	if (Direction > 0)
	{
		for (UButton* ActionButton : ActionButtons)
		{
			if (ActionButton != nullptr &&
				ActionButton->GetIsEnabled())
			{
				FocusControl(ActionButton);
				return true;
			}
		}
	}
	return true;
}

bool UAcPreWorldScreen::MoveRosterActionFocus(int32 Direction)
{
	if (Direction == 0)
	{
		return false;
	}
	TArray<UButton*> ActionButtons = {
		EnterButton, CreateButton, DeleteButton, SettingsButton, QuitButton};
	// #8196: the Seasons notice's buttons, while it shows, after the actions it sits above.
	if (bSeasonsNoticeShowing)
	{
		ActionButtons.Add(SeasonsNoticeOptionsButton);
		ActionButtons.Add(SeasonsNoticeDismissButton);
	}
	int32 FocusedAction = INDEX_NONE;
	for (int32 Index = 0; Index < ActionButtons.Num(); ++Index)
	{
		if (ActionButtons[Index] != nullptr &&
			ActionButtons[Index]->HasKeyboardFocus())
		{
			FocusedAction = Index;
			break;
		}
	}
	if (FocusedAction != INDEX_NONE)
	{
		for (int32 Offset = 1;
			 Offset <= ActionButtons.Num(); ++Offset)
		{
			const int32 CandidateIndex =
				(FocusedAction +
				 (Direction < 0 ? -Offset : Offset) +
				 ActionButtons.Num()) %
				ActionButtons.Num();
			UButton* Candidate = ActionButtons[CandidateIndex];
			if (Candidate != nullptr && Candidate->GetIsEnabled())
			{
				FocusControl(Candidate);
				return true;
			}
		}
		return true;
	}
	for (UAcPreWorldRosterButton* RosterButton : RosterButtons)
	{
		if (RosterButton != nullptr &&
			RosterButton->HasKeyboardFocus())
		{
			const int32 StartIndex =
				Direction > 0 ? 0 : ActionButtons.Num() - 1;
			for (int32 Offset = 0;
				 Offset < ActionButtons.Num(); ++Offset)
			{
				const int32 CandidateIndex =
					(StartIndex + Direction * Offset +
					 ActionButtons.Num()) %
					ActionButtons.Num();
				UButton* Candidate =
					ActionButtons[CandidateIndex];
				if (Candidate != nullptr &&
					Candidate->GetIsEnabled())
				{
					FocusControl(Candidate);
					return true;
				}
			}
			return true;
		}
	}
	return false;
}

void UAcPreWorldScreen::FocusControl(UWidget* Widget)
{
	if (Widget == nullptr)
	{
		return;
	}
	const TSharedPtr<SWidget> Target = SelectStage && bPointerLeads && Widget->IsA<UButton>()
		? Widget->GetCachedWidget() : nullptr;
	if (Target)
	{
		// The player has the pointer in hand (a row that was off while its click was applied, or the list just
		// arriving): the focus moves without the keyboard's edge, now or, for a control not painted yet, next frame.
		if (FSlateApplication::Get().SetKeyboardFocus(Target, EFocusCause::Mouse))
		{
			return;
		}
		if (ULocalPlayer* LocalPlayer = GetOwningLocalPlayer())
		{
			LocalPlayer->GetSlateOperations().SetUserFocus(Target.ToSharedRef(), EFocusCause::Mouse);
			return;
		}
	}
	if (APlayerController* Player = GetOwningPlayer())
	{
		Widget->SetUserFocus(Player);
	}
	else
	{
		// No player (the automation tests): Slate's own keyboard focus, as a player's would move.
		Widget->SetKeyboardFocus();
	}
}

bool UAcPreWorldScreen::MoveCreationFocus(int32 Direction)
{
	if (Direction == 0)
	{
		return false;
	}
	// The ring, top to bottom: the selected page's tab, the name, each choice row (or each skill row in an
	// expanded section), the town markers on the map, then the creation actions (one stop: the first usable one).
	struct FStop
	{
		UWidget* Widget = nullptr;
		/** A row's two buttons: a stepper's arrows, or a skill row's lower and raise. */
		UAcUiButton* Decrease = nullptr;
		UAcUiButton* Increase = nullptr;
		int32 SkillId = INDEX_NONE;
		bool bActions = false;
	};
	TArray<FStop> Stops;
	if (UButton* SelectedTab = CreationNav != nullptr ? CreationNav->GetTabButton(CreationPage) : nullptr)
	{
		Stops.Add({SelectedTab});
	}
	Stops.Add({NameBox});
	if (AppearanceEditor != nullptr)
	{
		for (UAcUiStepper* Stepper : AppearanceEditor->GetShownSteppers())
		{
			Stops.Add({Stepper, Stepper->GetDecreaseButton(), Stepper->GetIncreaseButton()});
		}
	}
	for (const TPair<int32, int32>& Entry : CreationSkillLaidOut)
	{
		const UAcUiSection* Section = CreationSkillSections.IsValidIndex(Entry.Value)
			? CreationSkillSections[Entry.Value].Get() : nullptr;
		if (Section && Section->IsExpanded())
		{
			Stops.Add({CreationSkillRowBoxes.FindRef(Entry.Key), CreationSkillLowerButtons.FindRef(Entry.Key),
				CreationSkillRaiseButtons.FindRef(Entry.Key), Entry.Key});
		}
	}
	if (MapBlock != nullptr && MapBlock->GetVisibility() != ESlateVisibility::Collapsed)
	{
		for (UAcPreWorldTownMarkerButton* Marker : TownMarkerButtons)
		{
			Stops.Add({Marker});
		}
	}
	FStop ActionStop;
	ActionStop.bActions = true;
	Stops.Add(ActionStop);
	const TArray<UButton*> ActionButtons = {RandomizeButton, SubmitCreateButton, ConfirmAttributesButton,
		CancelCreateButton};

	int32 Side = 0;
	int32 FocusedIndex = INDEX_NONE;
	for (int32 Index = 0; Index < Stops.Num() && FocusedIndex == INDEX_NONE; ++Index)
	{
		const FStop& Stop = Stops[Index];
		if (Stop.bActions)
		{
			for (const UButton* Action : ActionButtons)
			{
				if (Action != nullptr && Action->HasKeyboardFocus())
				{
					FocusedIndex = Index;
				}
			}
		}
		else if (Stop.Decrease != nullptr || Stop.Increase != nullptr)
		{
			if (Stop.Decrease != nullptr && Stop.Decrease->HasKeyboardFocus())
			{
				FocusedIndex = Index;
				Side = -1;
			}
			else if (Stop.Increase != nullptr && Stop.Increase->HasKeyboardFocus())
			{
				FocusedIndex = Index;
				Side = 1;
			}
		}
		else if (Stop.Widget != nullptr && (Stop.Widget->HasKeyboardFocus() ||
			(Stop.Widget == NameBox && NameBox->HasUserFocusedDescendants(GetOwningPlayer()))))
		{
			FocusedIndex = Index;
		}
	}
	if (FocusedIndex == INDEX_NONE)
	{
		return false;
	}
	// A row keeps the side the player was on (the next row's same button), else its other button.
	const int32 PreferredSide = Side != 0 ? Side : -1;
	for (int32 Candidate = FocusedIndex + Direction; Stops.IsValidIndex(Candidate); Candidate += Direction)
	{
		const FStop& Stop = Stops[Candidate];
		UWidget* Target = nullptr;
		if (Stop.bActions)
		{
			for (UButton* Action : ActionButtons)
			{
				if (Target == nullptr && Action != nullptr && Action->IsVisible() && Action->GetIsEnabled())
				{
					Target = Action;
				}
			}
		}
		else if (Stop.Decrease != nullptr || Stop.Increase != nullptr)
		{
			UAcUiButton* Same = PreferredSide < 0 ? Stop.Decrease : Stop.Increase;
			UAcUiButton* Other = PreferredSide < 0 ? Stop.Increase : Stop.Decrease;
			Target = Same != nullptr && Same->GetIsEnabled() ? Same : Other != nullptr && Other->GetIsEnabled() ? Other
				: nullptr;
		}
		else if (Stop.Widget != nullptr && Stop.Widget->IsVisible() && Stop.Widget->GetIsEnabled())
		{
			Target = Stop.Widget;
		}
		if (Target == nullptr)
		{
			continue;
		}
		FocusControl(Target);
		// Moving off the map deliberately gives up the marker focus memory.
		if (!Target->IsA<UAcPreWorldTownMarkerButton>())
		{
			FocusedStartArea = INDEX_NONE;
		}
		// A skill's button selects its skill for the detail box.
		if (Stop.SkillId != INDEX_NONE)
		{
			SelectCreationSkill(Stop.SkillId);
		}
		// Town markers are placed on the map, not in the controls' scroll box; scrolling that box
		// for them would move unrelated content.
		if (RosterScroll != nullptr && (Stop.Decrease != nullptr || Stop.Increase != nullptr) && Stop.Widget != nullptr)
		{
			// The keyboard's move scrolls on purpose: a skill step's scroll hold gives way to it.
			CreationSkillHeldScrollFrames = 0;
			AcCharacterScreenStyle::ScrollIntoView(*RosterScroll, *Stop.Widget);
		}
		return true;
	}
	// At either end of the ring focus stays where it is.
	return true;
}

bool UAcPreWorldScreen::MoveCreationSideFocus(int32 Direction)
{
	if (Direction == 0)
	{
		return false;
	}
	int32 Side = 0;
	if (UAcUiStepper* Stepper = FindFocusedCreationStepper(Side))
	{
		// An arrow's sibling, when it has anywhere to go.
		UAcUiButton* Target = Direction < 0 ? Stepper->GetDecreaseButton() : Stepper->GetIncreaseButton();
		if (Target != nullptr && Target->GetIsEnabled() && !Target->HasKeyboardFocus())
		{
			FocusControl(Target);
		}
		return true;
	}
	if (const int32 Skill = FindFocusedCreationSkill(Side); Skill != INDEX_NONE)
	{
		// A skill row's other button: Left its lower, Right its raise.
		UAcUiButton* Target = (Direction < 0 ? CreationSkillLowerButtons : CreationSkillRaiseButtons).FindRef(Skill);
		if (Target != nullptr && Target->GetIsEnabled() && !Target->HasKeyboardFocus())
		{
			FocusControl(Target);
		}
		return true;
	}
	if (FindFocusedCreationTab() != INDEX_NONE)
	{
		// The tabs: the previous or next page, wrapping through all six.
		SetCreationPage(AcPreWorldCycleCreationPage(CreationPage, Direction));
		FocusCreationPage();
		return true;
	}
	const TArray<UButton*> ActionButtons = {RandomizeButton, SubmitCreateButton, ConfirmAttributesButton,
		CancelCreateButton};
	for (int32 Index = 0; Index < ActionButtons.Num(); ++Index)
	{
		if (ActionButtons[Index] == nullptr || !ActionButtons[Index]->HasKeyboardFocus())
		{
			continue;
		}
		for (int32 Candidate = Index + Direction; ActionButtons.IsValidIndex(Candidate); Candidate += Direction)
		{
			UButton* Action = ActionButtons[Candidate];
			if (Action != nullptr && Action->IsVisible() && Action->GetIsEnabled())
			{
				FocusControl(Action);
				break;
			}
		}
		return true;
	}
	return false;
}

void UAcPreWorldScreen::FocusAfterDeleteConfirmation()
{
	const TArray<UButton*> PreferredActions = {
		DeleteButton, EnterButton, CreateButton, QuitButton};
	for (UButton* ActionButton : PreferredActions)
	{
		if (ActionButton != nullptr &&
			ActionButton->GetIsEnabled())
		{
			FocusControl(ActionButton);
			return;
		}
	}
	FocusControl(this);
}

void UAcPreWorldScreen::FocusCreationPage()
{
	if (UButton* Tab = CreationNav != nullptr ? CreationNav->GetTabButton(CreationPage) : nullptr)
	{
		FocusControl(Tab);
	}
}

int32 UAcPreWorldScreen::FindFocusedCreationTab() const
{
	if (CreationNav == nullptr)
	{
		return INDEX_NONE;
	}
	for (int32 Page = 0; Page < CreationNav->GetTabCount(); ++Page)
	{
		const UButton* Tab = CreationNav->GetTabButton(Page);
		if (Tab != nullptr && Tab->HasKeyboardFocus())
		{
			return Page;
		}
	}
	return INDEX_NONE;
}

bool UAcPreWorldScreen::IsCreationFocused() const
{
	if ((NameBox != nullptr && (NameBox->HasKeyboardFocus() || NameBox->HasFocusedDescendants())) ||
		(CreateStage && CreateStage->HasFocus()))
	{
		return true;
	}
	// The creator's surfaces: the page tabs and the actions (over and under both columns), the preview
	// column (the preview's controls, the town markers) and the choice rows.
	for (const UWidget* Surface :
		 {static_cast<const UWidget*>(CreationNav),
		  static_cast<const UWidget*>(CreationActions),
		  static_cast<const UWidget*>(CreationPreviewColumn),
		  static_cast<const UWidget*>(CreationStepsBox)})
	{
		if (Surface != nullptr && Surface->HasFocusedDescendants())
		{
			return true;
		}
	}
	return false;
}

void UAcPreWorldScreen::AnnounceStatusIfChanged(
	const FString& Status)
{
	if (Status.IsEmpty() || Status == LastNarratedStatus)
	{
		return;
	}
	LastNarratedStatus = Status;
	AnnounceContext(Status);
}

void UAcPreWorldScreen::AnnounceContext(const FString& Context)
{
	if (Context.IsEmpty())
	{
		return;
	}
	UGameplayStatics::AnnounceAccessibleString(Context);
	++NarrationCount;
}
