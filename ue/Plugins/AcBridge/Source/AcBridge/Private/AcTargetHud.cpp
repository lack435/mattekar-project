#include "AcTargetHud.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcEditHudDomain.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcTradeDomain.h"
#include "AcInventoryHelpers.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsDomain.h"
#include "AcServerFeatures.h"
#include "AcTargetAppraisalContent.h"
#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "AcUiInventoryModel.h"
#include "AcVendorWidgetParts.h"
#include "AcWorldTooltipDomain.h"
#include "MattekarPlayerSettings.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitGlyphs.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiLevelFrame.h"
#include "Kit/AcUiSkinBorder.h"
#include "Kit/AcUiSkinFrame.h"
#include "Kit/AcUiSkinMeter.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "UObject/SoftObjectPath.h"

#define LOCTEXT_NAMESPACE "MattekarTargetHud"

/** The native frame's width, in layout units (the Target zone's reserved width). */
static constexpr float GAcTargetFrameWidth = 320.0f;
/** The accent down the plate's leading edge, as the world tooltip's. */
static constexpr float GAcTargetAccentWidth = 3.0f;
/** The gap between the name and the level's framed box; the name keeps the same room on its other side. */
static constexpr float GAcTargetLevelGap = 6.0f;
/** The gap the Details keep above the world tooltip's zone, and above the viewport's bottom edge. */
static constexpr float GAcTargetDetailsClearance = 8.0f;
/**
 * #7487: the Examine glyph, a magnifier before the name as retail's examine button (the HUD glyph set,
 * ue/SourceArt/Mattekar/UI/MenuBarIcons), drawn this many layout units square.
 */
static const TCHAR* const GAcTargetExamineGlyphPath = TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Examine.T_MenuBar_Examine");
static constexpr float GAcTargetExamineGlyphSize = 24.0f;
/**
 * #7751: the Details' disclosure tab, a small plate centred at the seam between the frame and the Details (a drawer pull):
 * this wide and tall. It stays put whether they show; while they are folded the frame's plate ends at the tab's middle, so
 * the tab hangs across its bottom edge.
 */
static constexpr float GAcTargetToggleWidth = 36.0f;
static constexpr float GAcTargetToggleHeight = 18.0f;
/** #8689: ACUI's gem_xs box size and bottom room (half the gem plus glow clearance) so the chevron never clips. */
static constexpr float GAcTargetAcuiToggleSize = 26.0f;
static constexpr float GAcTargetAcuiTabRoom = 21.0f;
/** #7751: the tab's chevron (the HUD glyph set), pointing down, drawn this many layout units square and turned up while open. */
static const TCHAR* const GAcTargetChevronGlyphPath = TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Chevron.T_MenuBar_Chevron");
static constexpr float GAcTargetChevronGlyphSize = 16.0f;
/** The frame's padding under its last row. */
static constexpr float GAcTargetFrameBottomPadding = 8.0f;

/** #3173: how long the Details say "Appraising..." before they say no answer came (an answer takes well under one). */
static constexpr double GAcTargetExamineAnswerSeconds = 8.0;

TOptional<FLinearColor> AcTargetHud::ResolveAccent(const UAcUiModel& Model, int64 Iid)
{
	const FAcUiSelection& Selection = Model.GetSelection();
	if (Iid == 0 || !Selection.bValid || !Selection.bHasTarget || Selection.SelectedIid != Iid)
	{
		return TOptional<FLinearColor>();
	}
	FLinearColor Accent = FLinearColor::White;
	if (Model.FindContactAccent(Iid, Accent))
	{
		return Accent;
	}
	// Off the radar (an item in a pack, an object out of range): horn gold (#2187 Q4(a)).
	return AcTextStyle::Accent();
}

void AcTargetHud::FDetailsState::OnSelection(int64 Iid)
{
	if (Iid != ShownIid)
	{
		ShownIid = Iid;
		ExamineIid = 0;
		RequestedAtSeconds = 0.0;
		AnswerDeadline = 0.0;
		Wait = EDetailsWait::None;
		bAwaitingDispatch = false;
	}
}

bool AcTargetHud::FDetailsState::OnExamine(int64 Iid, double Now, bool bWaitForDispatch)
{
	if (Iid == 0 || Iid != ShownIid)
	{
		return false;
	}
	ExamineIid = Iid;
	RequestedAtSeconds = Now;
	bAwaitingDispatch = bWaitForDispatch;
	AnswerDeadline = bWaitForDispatch ? 0.0 : Now + GAcTargetExamineAnswerSeconds;
	Wait = EDetailsWait::Appraising;
	bExpanded = true;
	return true;
}

bool AcTargetHud::FDetailsState::OnDispatched(int64 Iid, double SentAt)
{
	if (Wait != EDetailsWait::Appraising || !bAwaitingDispatch || Iid == 0 || Iid != ExamineIid)
	{
		return false;
	}
	bAwaitingDispatch = false;
	AnswerDeadline = SentAt + GAcTargetExamineAnswerSeconds;
	return true;
}

bool AcTargetHud::FDetailsState::OnAppraisal(int64 Iid)
{
	if (Iid == 0 || Iid != ExamineIid || Iid != ShownIid)
	{
		return false;
	}
	ExamineIid = 0;
	RequestedAtSeconds = 0.0;
	bAwaitingDispatch = false;
	Wait = EDetailsWait::None;
	return true;
}

bool AcTargetHud::FDetailsState::OnTick(double Now)
{
	if (Wait != EDetailsWait::Appraising || bAwaitingDispatch || Now < AnswerDeadline)
	{
		return false;
	}
	// The answer may still come late (OnAppraisal ends the wait then); until it does, say none came.
	Wait = EDetailsWait::NoAnswer;
	return true;
}

float AcTargetHud::ComputeDetailsRoom(double DetailsTop, double DetailsLeft, double DetailsRight, double ViewportHeight,
	const FBox2D& TooltipZone)
{
	double Bottom = ViewportHeight - GAcTargetDetailsClearance;
	// Only Details that would run into the tooltip's zone stop above it: they span its columns and start above
	// its top. Beside it, or already below its top, they take the room to the bottom edge.
	const bool bSpansTooltip = TooltipZone.bIsValid && DetailsLeft < TooltipZone.Max.X && DetailsRight > TooltipZone.Min.X;
	if (bSpansTooltip && DetailsTop < TooltipZone.Min.Y)
	{
		Bottom = FMath::Min(Bottom, TooltipZone.Min.Y - GAcTargetDetailsClearance);
	}
	// Short of a few lines they overlap what is below (the world tooltip draws over the frame).
	return FMath::Max(static_cast<float>(Bottom - DetailsTop), MinimumDetailsHeight);
}

AcTargetHud::FGroundTakeOffer AcTargetHud::MakeGroundTakeOffer(int32 StackCount)
{
	FGroundTakeOffer Offer;
	if (StackCount > 1)
	{
		Offer.bOffered = true;
		Offer.Maximum = StackCount - 1;
		Offer.Initial = FMath::Clamp(StackCount / 2, 1, Offer.Maximum);
	}
	return Offer;
}

FText AcTargetHud::MakeTitle(const FString& SelectionName, const FString& QueriedName, int32 StackCount,
	int64 OwnedCoinTotal, ETitleDigits Digits)
{
	// Plain is retail's "%d": ASCII digits whatever the culture, which FText::AsNumber does not promise.
	auto Number = [Digits](int64 Value)
	{
		return Digits == ETitleDigits::Plain ? FText::FromString(LexToString(Value)) : FText::AsNumber(Value);
	};
	const bool bNamedStack = StackCount > 1 && !QueriedName.IsEmpty();
	if (OwnedCoinTotal > 0 && (bNamedStack || (StackCount == 1 && !SelectionName.IsEmpty())))
	{
		return FText::Format(LOCTEXT("OwnedCoinTitle", "{0} {1} (of {2})"), Number(StackCount),
			FText::FromString(bNamedStack ? QueriedName : SelectionName), Number(OwnedCoinTotal));
	}
	if (bNamedStack)
	{
		return FText::Format(LOCTEXT("StackTitle", "{0} {1}"), Number(StackCount), FText::FromString(QueriedName));
	}
	return FText::FromString(SelectionName);
}

FText AcTargetHud::MakeSelectionTitle(const FString& SelectionName, const FAcWorldNameEntry* Entry,
	const UAcUiInventoryModel* Inventory, int64 Iid, ETitleDigits Digits)
{
	const bool bNamed = Entry && Entry->IsNamed();
	FString QueriedName = bNamed ? Entry->Name : FString();
	int32 StackCount = bNamed ? static_cast<int32>(FMath::Min<uint32>(Entry->StackSize, static_cast<uint32>(MAX_int32))) : 0;
	int64 OwnedCoinTotal = 0;
	// #2301: a coin stack the player owns (retail's IsCoinstack, the Pyreal's class, and IsOwnedByPlayer) says
	// the player's coin total too; its count is the pack's, its plural the query's while it heard more than one.
	FAcUiInventoryItem Owned;
	if (Inventory && Inventory->FindItem(Iid, Owned) && Owned.Wcid == AcInventoryHelpers::PyrealWcid)
	{
		StackCount = FMath::Max(1, Owned.StackSize);
		OwnedCoinTotal = Inventory->CountHeld(AcInventoryHelpers::PyrealWcid);
		if (StackCount == 1 || !bNamed || Entry->StackSize <= 1u)
		{
			QueriedName.Reset();
		}
	}
	return MakeTitle(SelectionName, QueriedName, StackCount, OwnedCoinTotal, Digits);
}

UAcTargetHudWidget::UAcTargetHudWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Target");
}

void UAcTargetHudWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// #2475: the Details keep their scroll bar's room, so a target whose lines overflow the room and one whose lines
	// fit lay out at one width.
	if (!DetailsScroll)
	{
		// A skin's tree may name its own.
		DetailsScroll = Cast<UScrollBox>(WidgetTree->FindWidget(TEXT("TargetDetailsScroll")));
	}
	if (DetailsScroll)
	{
		ApplyScrollBarTheme();
		KeepScrollBarRoom(*DetailsScroll);
	}

	BoundModel = GetUiModel();
	if (const UWorld* World = GetWorld())
	{
		if (UAcBridgeSubsystem* Subsystem = World->GetSubsystem<UAcBridgeSubsystem>())
		{
			BoundInventoryModel = Subsystem->GetInventoryModel();
			BoundMagicModel = Subsystem->GetMagicModel();
		}
	}
	if (BoundInventoryModel != nullptr)
	{
		BoundInventoryModel->OnDetailChanged.AddUniqueDynamic(this, &UAcTargetHudWidget::HandleDetailChanged);
	}
	if (BoundMagicModel != nullptr)
	{
		BoundMagicModel->OnMagicChanged.AddUniqueDynamic(this, &UAcTargetHudWidget::HandleMagicChanged);
	}
	if (BoundModel != nullptr)
	{
		// AddUnique: defensive so the reusable UAcHudPanel base can't double-bind if a subclass'
		// construct path ever runs twice without an intervening NativeDestruct.
		BoundModel->OnSelectionChanged.AddUniqueDynamic(this, &UAcTargetHudWidget::HandleSelectionChanged);
		BoundModel->OnAppraisal.AddUniqueDynamic(this, &UAcTargetHudWidget::HandleAppraisal);
		ApplySelection(BoundModel->GetSelection()); // seed from the current snapshot
	}
	else
	{
		ApplySelection(FAcUiSelection()); // no model yet -> hidden
	}
	if (ExamineButton != nullptr)
	{
		ExamineButton->OnClicked.AddUniqueDynamic(this, &UAcTargetHudWidget::HandleExamineClicked);
	}
	if (DetailsToggleButton != nullptr)
	{
		DetailsToggleButton->OnClicked.AddUniqueDynamic(this, &UAcTargetHudWidget::HandleDetailsToggleClicked);
	}
	if (TakeButton != nullptr)
	{
		TakeButton->OnClicked.AddUniqueDynamic(this, &UAcTargetHudWidget::HandleTakeClicked);
	}
	if (TradeButton != nullptr)
	{
		TradeButton->OnClicked.AddUniqueDynamic(this, &UAcTargetHudWidget::HandleTradeClicked);
	}
	// ADR 0046 P5-1: entering or leaving Edit HUD shows or drops the placeholder (a collapsed frame does not tick).
	if (!EditHudChangedHandle.IsValid())
	{
		EditHudChangedHandle = UAcEditHudDomain::OnEditHudChanged().AddWeakLambda(this, [this](const UWorld* World, bool bEditing)
		{
			(void)bEditing;
			if (World == GetWorld())
			{
				ApplySelection(DisplayedSelection);
			}
		});
	}
	// The accent follows a live High Contrast toggle (horn gold is a theme colour).
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		PaintAccent();
		ApplyChromeTheme();
		if (ApplyScrollBarTheme() && DetailsScroll != nullptr)
		{
			KeepScrollBarRoom(*DetailsScroll);
			RequestLayoutSettle();
		}
	});
	PaintAccent();
	ApplyChromeTheme();
}

void UAcTargetHudWidget::ApplyChromeTheme()
{
	const bool bSkinFrame = AcUiSkinFrame::IsShown();
	if (UBorder* InnerPanel = WidgetTree ? Cast<UBorder>(WidgetTree->FindWidget(TEXT("InnerPanel"))) : nullptr)
	{
		// Inset content inside ACUI's 2px thin_border so the target accent stripe never paints over the border.
		const FMargin WantedPadding = bSkinFrame ? FMargin(2.0f) : FMargin(0.0f);
		if (!(InnerPanel->GetPadding() == WantedPadding))
		{
			InnerPanel->SetPadding(WantedPadding);
		}
	}
	if (NameText != nullptr)
	{
		if (bSkinFrame)
		{
			// ACUI target_window.md:23: target name 12/16 bold (Badge role = 9pt/12px bold) with 1px black shadow.
			NameText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud));
			NameText->SetShadowOffset(FVector2D(0.0f, 1.0f));
			NameText->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
		}
		else
		{
			NameText->SetShadowOffset(FVector2D(1.0f, 1.0f));
		}
	}
	const bool bSkinGem = AcUiKitSkin::HasFamily(TEXT("gem_xs"));
	if (DetailsToggleBox != nullptr)
	{
		const float ToggleWidth = bSkinGem ? GAcTargetAcuiToggleSize : GAcTargetToggleWidth;
		const float ToggleHeight = bSkinGem ? GAcTargetAcuiToggleSize : GAcTargetToggleHeight;
		if (!FMath::IsNearlyEqual(DetailsToggleBox->GetWidthOverride(), ToggleWidth, 0.01f))
		{
			DetailsToggleBox->SetWidthOverride(ToggleWidth);
		}
		if (!FMath::IsNearlyEqual(DetailsToggleBox->GetHeightOverride(), ToggleHeight, 0.01f))
		{
			DetailsToggleBox->SetHeightOverride(ToggleHeight);
		}
	}
	if (DetailsTabRoom != nullptr)
	{
		const double RoomHeight = bSkinGem ? static_cast<double>(GAcTargetAcuiTabRoom) : GAcTargetToggleHeight * 0.5;
		if (!FMath::IsNearlyEqual(DetailsTabRoom->GetSize().Y, RoomHeight, 0.01))
		{
			DetailsTabRoom->SetSize(FVector2D(0.0, RoomHeight));
		}
	}
	RefreshDetailsToggle();
}

bool UAcTargetHudWidget::ApplyScrollBarTheme()
{
	if (DetailsScroll == nullptr)
	{
		return false;
	}
	if (AcUiKitStyle::ApplyScrollBarSkin(*DetailsScroll, EAcUiScrollLook::Chain))
	{
		const bool bChanged = !bDetailsScrollSkinned;
		bDetailsScrollSkinned = true;
		return bChanged;
	}
	if (!bDetailsScrollSkinned)
	{
		return false;
	}
	bDetailsScrollSkinned = false;
	const UScrollBox* Defaults = GetDefault<UScrollBox>();
	DetailsScroll->SetWidgetBarStyle(Defaults->GetWidgetBarStyle());
	DetailsScroll->SetScrollbarThickness(Defaults->GetScrollbarThickness());
	return true;
}

void UAcTargetHudWidget::NativeDestruct()
{
	if (EditHudChangedHandle.IsValid())
	{
		UAcEditHudDomain::OnEditHudChanged().Remove(EditHudChangedHandle);
		EditHudChangedHandle.Reset();
	}
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (BoundModel != nullptr)
	{
		BoundModel->SetLiveAppraisalIid(0);
		BoundModel->OnSelectionChanged.RemoveDynamic(this, &UAcTargetHudWidget::HandleSelectionChanged);
		BoundModel->OnAppraisal.RemoveDynamic(this, &UAcTargetHudWidget::HandleAppraisal);
		BoundModel = nullptr;
	}
	if (BoundInventoryModel != nullptr)
	{
		BoundInventoryModel->OnDetailChanged.RemoveDynamic(this, &UAcTargetHudWidget::HandleDetailChanged);
		BoundInventoryModel = nullptr;
	}
	if (BoundMagicModel != nullptr)
	{
		BoundMagicModel->OnMagicChanged.RemoveDynamic(this, &UAcTargetHudWidget::HandleMagicChanged);
		BoundMagicModel = nullptr;
	}
	if (ExamineButton != nullptr)
	{
		ExamineButton->OnClicked.RemoveDynamic(this, &UAcTargetHudWidget::HandleExamineClicked);
	}
	if (DetailsToggleButton != nullptr)
	{
		DetailsToggleButton->OnClicked.RemoveDynamic(this, &UAcTargetHudWidget::HandleDetailsToggleClicked);
	}
	if (TakeButton != nullptr)
	{
		TakeButton->OnClicked.RemoveDynamic(this, &UAcTargetHudWidget::HandleTakeClicked);
	}
	if (TradeButton != nullptr)
	{
		TradeButton->OnClicked.RemoveDynamic(this, &UAcTargetHudWidget::HandleTradeClicked);
	}
	Super::NativeDestruct();
}

void UAcTargetHudWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// The frame moved with no change of size (an Edit HUD drag): the details' room changes with its place.
	if (DetailsBox && AreDetailsShown())
	{
		const FGeometry& Painted = DetailsBox->GetCachedGeometry();
		const FVector2D PaintedAt = MyGeometry.AbsoluteToLocal(Painted.GetAbsolutePosition());
		// Or the world tooltip moved into or out of its corner (its anchor or Display World Tooltips changed).
		if ((!Painted.GetLocalSize().IsNearlyZero() &&
			(!FMath::IsNearlyEqual(PaintedAt.Y, DetailsTop, 0.5) || !FMath::IsNearlyEqual(PaintedAt.X, DetailsLeft, 0.5))) ||
			IsWorldTooltipInCorner() != bSettledClearOfTooltip)
		{
			RequestLayoutSettle();
		}
	}
	const double PlatformNow = FPlatformTime::Seconds();
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (DetailsState.IsAwaitingDispatch())
	{
		const UAcLobbyDomain* Lobby = Subsystem != nullptr ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		double SentAt = 0.0;
		const int64 ExamineIid = DetailsState.GetExamineIid();
		const EAcNativeAppraisalDispatch Dispatch = Lobby != nullptr && ExamineIid > 0 && ExamineIid <= 0xFFFFFFFFll
			? Lobby->GetNativeAppraisalDispatch(static_cast<uint32>(ExamineIid),
				DetailsState.GetRequestedAtSeconds(), SentAt)
			: EAcNativeAppraisalDispatch::None;
		if (Dispatch == EAcNativeAppraisalDispatch::Sent)
		{
			DetailsState.OnDispatched(ExamineIid, SentAt);
		}
		else if (Dispatch == EAcNativeAppraisalDispatch::None)
		{
			DetailsState.OnDispatched(ExamineIid, PlatformNow);
		}
	}
	if (DetailsState.OnTick(PlatformNow))
	{
		ApplyAppraisal(BoundModel ? BoundModel->GetLastAppraisal() : FAcUiAppraisal());
	}
	// A spell line's icon drawn with its stand-in: rebuild once the authored icon (or a runtime build) lands.
	if (const UAcMagicDomain* Magic = Subsystem != nullptr ? Subsystem->GetMagicDomain() : nullptr)
	{
		const uint64 SpellIconGeneration = Magic->GetSpellIconResidencyGeneration();
		if (SpellIconGeneration != DetailsSpellIconGeneration)
		{
			DetailsSpellIconGeneration = SpellIconGeneration;
			if (!DetailsContent.IsEmpty())
			{
				ApplyAppraisal(BoundModel ? BoundModel->GetLastAppraisal() : FAcUiAppraisal());
			}
		}
	}
	RefreshTake();
	RefreshTrade();
	RefreshActionsRow();
	RefreshTitle();
	// Whether the selection is a creature is this tick's frame's (the world tooltip domain's record).
	RefreshLevel();
}

int32 UAcTargetHudWidget::FindSelectedGroundStackCount() const
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldTooltipDomain* WorldTooltip = Subsystem != nullptr ? Subsystem->GetDomain<UAcWorldTooltipDomain>() : nullptr;
	const int64 Iid = DisplayedSelection.SelectedIid;
	if (WorldTooltip == nullptr || !DisplayedSelection.bValid || !DisplayedSelection.bHasTarget || Iid <= 0 ||
		Iid > 0xFFFFFFFFll)
	{
		return 0;
	}
	return WorldTooltip->FindGroundStackCount(static_cast<uint32>(Iid));
}

void UAcTargetHudWidget::RefreshTake()
{
	if (TakeButton == nullptr)
	{
		return;
	}
	const AcTargetHud::FGroundTakeOffer Offer = AcTargetHud::MakeGroundTakeOffer(FindSelectedGroundStackCount());
	const ESlateVisibility Wanted = Offer.bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	if (TakeButton->GetVisibility() != Wanted)
	{
		TakeButton->SetVisibility(Wanted);
	}
}

bool UAcTargetHudWidget::IsSelectedOtherPlayer() const
{
	const int64 Iid = DisplayedSelection.SelectedIid;
	if (BoundModel == nullptr || !DisplayedSelection.bValid || !DisplayedSelection.bHasTarget || Iid <= 0 ||
		Iid > 0xFFFFFFFFll)
	{
		return false;
	}
	return BoundModel->IsOtherPlayer(static_cast<uint32>(Iid));
}

void UAcTargetHudWidget::RefreshTrade()
{
	if (TradeButton == nullptr)
	{
		return;
	}
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcTradeDomain* Trade = Subsystem != nullptr ? Subsystem->GetDomain<UAcTradeDomain>() : nullptr;
	const bool bOffered = Trade != nullptr && !Trade->IsTradeOpen() && IsSelectedOtherPlayer() &&
		AcServerFeatures::IsSupported(Subsystem, AcCore::EServerFeature::Trade);
	const ESlateVisibility Wanted = bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	if (TradeButton->GetVisibility() != Wanted)
	{
		TradeButton->SetVisibility(Wanted);
	}
}

void UAcTargetHudWidget::RefreshActionsRow()
{
	if (ActionsRow == nullptr)
	{
		return;
	}
	const bool bOffered = (TakeButton && TakeButton->GetVisibility() != ESlateVisibility::Collapsed) ||
		(TradeButton && TradeButton->GetVisibility() != ESlateVisibility::Collapsed);
	const ESlateVisibility Wanted = bOffered ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
	if (ActionsRow->GetVisibility() != Wanted)
	{
		ActionsRow->SetVisibility(Wanted);
		RequestLayoutSettle();
	}
}

void UAcTargetHudWidget::HandleTradeClicked()
{
	UWorld* World = GetWorld();
	UAcBridgeSubsystem* Subsystem = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcTradeDomain* Trade = Subsystem != nullptr ? Subsystem->GetDomain<UAcTradeDomain>() : nullptr;
	if (Trade != nullptr && IsSelectedOtherPlayer())
	{
		Trade->RequestOpen(DisplayedSelection.SelectedIid);
	}
}

void UAcTargetHudWidget::RefreshTitle()
{
	if (!NameText || !DisplayedSelection.bValid || !DisplayedSelection.bHasTarget)
	{
		return;
	}
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldTooltipDomain* WorldTooltip = Subsystem ? Subsystem->GetDomain<UAcWorldTooltipDomain>() : nullptr;
	const int64 Iid = DisplayedSelection.SelectedIid;
	const FAcWorldNameEntry* Entry = WorldTooltip && Iid > 0 && Iid <= 0xFFFFFFFFll
		? WorldTooltip->GetNameQuery().Find(static_cast<uint32>(Iid)) : nullptr;
	const FText Title = AcTargetHud::MakeSelectionTitle(DisplayedSelection.Name, Entry, BoundInventoryModel, Iid);
	if (!NameText->GetText().EqualTo(Title))
	{
		NameText->SetText(Title);
	}
}

void UAcTargetHudWidget::HandleTakeClicked()
{
	const int32 Count = FindSelectedGroundStackCount();
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcInventoryDomain* Inventory = Subsystem != nullptr ? Subsystem->GetInventoryDomain() : nullptr;
	const UAcWorldTooltipDomain* WorldTooltip = Subsystem != nullptr ? Subsystem->GetDomain<UAcWorldTooltipDomain>() : nullptr;
	if (Inventory == nullptr || !AcTargetHud::MakeGroundTakeOffer(Count).bOffered)
	{
		return;
	}
	// The client's own name for the stack (the plural for more than one, #2214), else the selection's.
	const FAcWorldNameEntry* Entry = WorldTooltip != nullptr
		? WorldTooltip->GetNameQuery().Find(static_cast<uint32>(DisplayedSelection.SelectedIid)) : nullptr;
	const FString Name = Entry != nullptr && Entry->IsNamed() ? Entry->Name : DisplayedSelection.Name;
	// The Inventory asks how many: the frame has no room for the question beside its answers.
	Inventory->AskTakePartOfStack(DisplayedSelection.SelectedIid, Count, Name);
}

void UAcTargetHudWidget::SetAccent(const TOptional<FLinearColor>& Accent)
{
	const bool bChanged = AccentColor.IsSet() != Accent.IsSet() ||
		(Accent.IsSet() && !AccentColor.GetValue().Equals(Accent.GetValue()));
	if (bChanged)
	{
		AccentColor = Accent;
		PaintAccent();
	}
}

void UAcTargetHudWidget::SetLockedOn(bool bLocked)
{
	if (bLockedOn != bLocked)
	{
		bLockedOn = bLocked;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
}

int32 UAcTargetHudWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	const UWidget* const Plate = bLockedOn && DisplayedSelection.bHasTarget && WidgetTree
		? WidgetTree->FindWidget(TEXT("InnerPanel")) : nullptr;
	if (!Plate)
	{
		return Layer;
	}
	constexpr double Arm = 14.0;
	constexpr double Outset = 4.0;
	constexpr float Thickness = 2.5f;
	// The plate's geometry is in tick space, this paint's is not; local space is the same in both.
	const FGeometry& Mine = GetTickSpaceGeometry();
	const FGeometry& Its = Plate->GetTickSpaceGeometry();
	const FVector2D Start = FVector2D(Mine.AbsoluteToLocal(Its.LocalToAbsolute(FVector2D::ZeroVector))) - FVector2D(Outset);
	const FVector2D End = FVector2D(Mine.AbsoluteToLocal(Its.LocalToAbsolute(FVector2D(Its.GetLocalSize())))) + FVector2D(Outset);
	const FLinearColor Color = AcTextStyle::Accent() * InWidgetStyle.GetColorAndOpacityTint();
	for (const FVector2D& Corner : {Start, FVector2D(End.X, Start.Y), End, FVector2D(Start.X, End.Y)})
	{
		const FVector2D Inward(Corner.X == Start.X ? Arm : -Arm, Corner.Y == Start.Y ? Arm : -Arm);
		FSlateDrawElement::MakeLines(OutDrawElements, Layer + 1, AllottedGeometry.ToPaintGeometry(),
			TArray<FVector2D>{Corner + FVector2D(Inward.X, 0.0), Corner, Corner + FVector2D(0.0, Inward.Y)},
			ESlateDrawEffect::None, Color, true, Thickness);
	}
	return Layer + 1;
}

void UAcTargetHudWidget::PaintAccent()
{
	if (AccentBar != nullptr)
	{
		AccentBar->SetBrushColor(AccentColor.Get(FLinearColor::Transparent));
		AccentBar->SetVisibility(AccentColor.IsSet() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
	}
}

void UAcTargetHudWidget::HandleSelectionChanged(const FAcUiSelection& Selection)
{
	ApplySelection(Selection);
}

void UAcTargetHudWidget::HandleAppraisal(const FAcUiAppraisal& Appraisal)
{
	// The answer to the player's Examine ends its wait; no appraisal opens or closes the section by itself.
	DetailsState.OnAppraisal(Appraisal.Iid);
	// The model caches only the selection's appraisal; an unrelated one never clears what is shown.
	ApplyAppraisal(BoundModel ? BoundModel->GetLastAppraisal() : FAcUiAppraisal());
}

bool UAcTargetHudWidget::IsNativeAppraisalSpaced() const
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLobbyDomain* Lobby = Subsystem != nullptr ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby != nullptr && Lobby->HasNativeAppraisalSpacing();
}

void UAcTargetHudWidget::HandleExamineClicked()
{
	if (!BoundModel)
	{
		return;
	}
	// #3173: the click opens the Details at once, as retail's Examine opens its panel: the selection's known
	// appraisal shows now (the fresh answer refreshes it), else "Appraising..." until the answer lands.
	if (DetailsState.OnExamine(DisplayedSelection.SelectedIid, FPlatformTime::Seconds(), IsNativeAppraisalSpaced()))
	{
		// #2475: the Details open by themselves; their next paint lays them out.
		RequestLayoutSettle();
	}
	BoundModel->ExamineSelected();
	ApplyAppraisal(BoundModel->GetLastAppraisal());
}

void UAcTargetHudWidget::HandleDetailChanged(const FAcUiInventoryDetail& Detail)
{
	if (Detail.Iid != 0 && Detail.Iid == DisplayedSelection.SelectedIid && BoundModel != nullptr)
	{
		ApplyAppraisal(BoundModel->GetLastAppraisal());
	}
}

void UAcTargetHudWidget::HandleMagicChanged()
{
	if (BoundModel != nullptr && !DetailsContent.IsEmpty())
	{
		ApplyAppraisal(BoundModel->GetLastAppraisal());
	}
}

void UAcTargetHudWidget::HandleDetailsCloseClicked()
{
	DetailsState.OnCloseClicked();
	ApplyAppraisal(BoundModel ? BoundModel->GetLastAppraisal() : FAcUiAppraisal());
	RequestLayoutSettle();
}

void UAcTargetHudWidget::HandleDetailsToggleClicked()
{
	ToggleDetails();
}

void UAcTargetHudWidget::ToggleDetails()
{
	if (DetailsState.IsExpanded())
	{
		HandleDetailsCloseClicked();
	}
	else
	{
		HandleExamineClicked();
	}
}

void UAcTargetHudWidget::RefreshDetailsToggle()
{
	if (DetailsToggleButton == nullptr)
	{
		return;
	}
	// While the Details are folded the frame's plate ends at the tab's middle (its slot reaches back over the frame's
	// bottom padding and half the tab), so the tab hangs across the plate's edge; the tab itself never moves.
	if (UVerticalBoxSlot* ToggleSlot = DetailsToggleBox ? Cast<UVerticalBoxSlot>(DetailsToggleBox->Slot) : nullptr)
	{
		const bool bHangs = !AreDetailsShown();
		const float ToggleHeight = AcUiKitSkin::HasFamily(TEXT("gem_xs"))
			? GAcTargetAcuiToggleSize : GAcTargetToggleHeight;
		const float Hang = bHangs ? -(GAcTargetFrameBottomPadding + ToggleHeight * 0.5f) : 0.0f;
		const FMargin TabPadding(0.0f, 4.0f, 0.0f, Hang);
		if (!(ToggleSlot->GetPadding() == TabPadding))
		{
			ToggleSlot->SetPadding(TabPadding);
		}
		if (DetailsTabRoom)
		{
			DetailsTabRoom->SetVisibility(bHangs ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		}
	}
	const bool bOpen = DetailsState.IsExpanded();
	if (bShownToggleOpen.IsSet() && bShownToggleOpen.GetValue() == bOpen)
	{
		return;
	}
	bShownToggleOpen = bOpen;
	if (UTexture2D* Chevron = Cast<UTexture2D>(FSoftObjectPath(GAcTargetChevronGlyphPath).TryLoad()))
	{
		DetailsToggleButton->SetImageLabel(Chevron, GAcTargetChevronGlyphSize);
		if (UImage* Glyph = DetailsToggleButton->GetLabelImage())
		{
			Glyph->SetRenderTransformPivot(FVector2D(0.5, 0.5));
			Glyph->SetRenderTransformAngle(bOpen ? 180.0f : 0.0f);
		}
	}
	else
	{
		// Without its glyph the tab draws the kit's text arrow.
		AcUiKitGlyphs::SetDisclosure(*DetailsToggleButton, bOpen);
	}
	DetailsToggleButton->SetAccessibleLabel(bOpen ? LOCTEXT("HideDetails", "Hide Details") : LOCTEXT("ShowDetails", "Show Details"));
}

bool UAcTargetHudWidget::IsWorldTooltipInCorner() const
{
	if (UMattekarPlayerSettings::Get()->GetWorldTooltipAnchor() != EAcWorldTooltipAnchor::BottomRight)
	{
		return false;
	}
	// The world tooltip domain hides the tooltip with the player option off (AcWorldTooltipDomain's tick).
	bool bDisplayWorldTooltips = true;
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (const UAcSettingsDomain* Settings = Subsystem ? Subsystem->GetDomain<UAcSettingsDomain>() : nullptr)
	{
		Settings->ReadPlayerOption(AcPlayerOptionCatalog::DisplayWorldTooltipsOptionId, bDisplayWorldTooltips);
	}
	return bDisplayWorldTooltips;
}

void UAcTargetHudWidget::SetExaminePreviewFigure(UMaterialInterface* Figure)
{
	if (!ExaminePreviewBox || !ExaminePreviewImage || !Figure)
	{
		ClearExaminePreview();
		return;
	}
	if (ExaminePreviewMode != 1 || ExaminePreviewImage->GetBrush().GetResourceObject() != Figure)
	{
		ExaminePreviewImage->SetBrushFromMaterial(Figure);
		ExaminePreviewImage->SetDesiredSizeOverride(FVector2D(ExaminePreviewEdge, ExaminePreviewEdge));
	}
	ExaminePreviewImage->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (ExaminePreviewIcon)
	{
		ExaminePreviewIcon->SetVisibility(ESlateVisibility::Collapsed);
	}
	ExaminePreviewBox->SetVisibility(ESlateVisibility::HitTestInvisible);
	ExaminePreviewMode = 1;
}

void UAcTargetHudWidget::SetExaminePreviewIcon(const FAcUiItemArt& Art)
{
	if (!ExaminePreviewBox || !ExaminePreviewIcon)
	{
		return;
	}
	ExaminePreviewIcon->SetArt(Art);
	ExaminePreviewIcon->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (ExaminePreviewImage)
	{
		ExaminePreviewImage->SetVisibility(ESlateVisibility::Collapsed);
	}
	ExaminePreviewBox->SetVisibility(ESlateVisibility::HitTestInvisible);
	ExaminePreviewMode = 2;
}

void UAcTargetHudWidget::HoldExaminePreviewRoom()
{
	if (!ExaminePreviewBox || ExaminePreviewMode == 3)
	{
		return;
	}
	// Hidden keeps the box's room in the layout (Collapsed would give it up) and draws none of it.
	ExaminePreviewBox->SetVisibility(ESlateVisibility::Hidden);
	ExaminePreviewMode = 3;
}

void UAcTargetHudWidget::ClearExaminePreview()
{
	if (ExaminePreviewMode == 0)
	{
		return;
	}
	ExaminePreviewMode = 0;
	if (ExaminePreviewBox)
	{
		ExaminePreviewBox->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (ExaminePreviewImage)
	{
		// Let go of the capture's material, so a torn-down stage leaves nothing on the plate.
		ExaminePreviewImage->SetBrushResourceObject(nullptr);
		ExaminePreviewImage->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (ExaminePreviewIcon)
	{
		ExaminePreviewIcon->SetVisibility(ESlateVisibility::Collapsed);
	}
}

bool UAcTargetHudWidget::AreDetailsShown() const
{
	return AppraisalDetailsPanel != nullptr && AppraisalDetailsPanel->GetVisibility() != ESlateVisibility::Collapsed;
}

void UAcTargetHudWidget::ApplySelection(const FAcUiSelection& Selection)
{
	// #2475: a new target rebuilds the frame's lines; the next paint lays them out.
	if (Selection.SelectedIid != DisplayedSelection.SelectedIid || Selection.bHasTarget != DisplayedSelection.bHasTarget)
	{
		RequestLayoutSettle();
	}
	const int64 PreviousIid = DisplayedSelection.SelectedIid;
	DisplayedSelection = Selection;
	// Present nothing unless there is a valid, real target (UNKNOWN or empty selection = hidden).
	const bool bShow = Selection.bValid && Selection.bHasTarget;
	DetailsState.OnSelection(bShow ? Selection.SelectedIid : 0);
	// ADR 0046 P5-1: with nothing selected, Edit HUD still shows the frame (a placeholder: its name, no bar
	// or details), so the player can place it.
	const bool bPlaceholder = !bShow && IsHudLayoutUnlocked();
	// The panel itself should not eat world input, but its Examine button must remain hit-testable.
	SetVisibility(bShow || bPlaceholder ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (!bShow)
	{
		ApplyAppraisal(FAcUiAppraisal());
		if (bPlaceholder)
		{
			if (NameText)
			{
				NameText->SetText(LOCTEXT("Placeholder", "Target"));
			}
			if (HealthBar)
			{
				HealthBar->SetVisibility(ESlateVisibility::Collapsed);
			}
			if (ExamineButton)
			{
				ExamineButton->SetIsEnabled(false);
			}
			if (DetailsToggleButton)
			{
				DetailsToggleButton->SetIsEnabled(false);
			}
		}
		return;
	}

	RefreshTitle();
	if (HealthBar != nullptr)
	{
		// Collapse the bar (not zero it, and reserve no empty band) until the client pushes a
		// health response for this target; QueryHealthResponse usually follows a select promptly.
		HealthBar->SetVisibility(Selection.bHealthValid ? ESlateVisibility::HitTestInvisible
		                                                : ESlateVisibility::Collapsed);
		HealthBar->SetPercent(Selection.bHealthValid ? Selection.HealthFraction : 0.0f);
	}
	if (ExamineButton != nullptr)
	{
		ExamineButton->SetIsEnabled(Selection.SelectedIid > 0 && Selection.SelectedIid <= 0xFFFFFFFFll);
	}
	if (DetailsToggleButton != nullptr)
	{
		DetailsToggleButton->SetIsEnabled(Selection.SelectedIid > 0 && Selection.SelectedIid <= 0xFFFFFFFFll);
	}
	// #7487: open Details stay open and follow the selection: a new target is examined as the player's click would
	// (its known appraisal at once, else "Appraising..." until the answer lands).
	if (BoundModel != nullptr && DetailsState.IsExpanded() && Selection.SelectedIid != PreviousIid &&
		DetailsState.OnExamine(Selection.SelectedIid, FPlatformTime::Seconds(), IsNativeAppraisalSpaced()))
	{
		BoundModel->Examine(Selection.SelectedIid);
	}
	ApplyAppraisal(BoundModel != nullptr ? BoundModel->GetLastAppraisal() : FAcUiAppraisal());
}

int32 UAcTargetHudWidget::GetShownLevel() const
{
	return LevelFrame != nullptr ? FMath::Max(0, LevelFrame->GetLevel()) : 0;
}

bool UAcTargetHudWidget::IsShowingUnknownLevel() const
{
	return LevelFrame != nullptr && LevelFrame->IsUnknown();
}

void UAcTargetHudWidget::RefreshLevel()
{
	if (LevelFrame == nullptr)
	{
		return;
	}
	// Retail frames the level for a creature and a player alike (BasicCreatureExamineUI.m_levelValueText): any
	// appraisal of the selection gives it (the background one the Inventory sends for it, or Examine), the
	// character sheet the player's. Until it is known, a creature or player shows "???" so the box is there first.
	const int64 Iid = DisplayedSelection.SelectedIid;
	const bool bTarget = DisplayedSelection.bValid && DisplayedSelection.bHasTarget && Iid > 0 && Iid <= 0xFFFFFFFFll;
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldTooltipDomain* WorldTooltip = Subsystem != nullptr ? Subsystem->GetDomain<UAcWorldTooltipDomain>() : nullptr;
	int32 Level = 0;
	bool bExpected = false;
	if (bTarget)
	{
		const uint32 Target = static_cast<uint32>(Iid);
		Level = WorldTooltip != nullptr ? WorldTooltip->FindKnownLevel(Target)
			: BoundModel != nullptr ? BoundModel->FindKnownLevel(Iid) : 0;
		bExpected = WorldTooltip != nullptr && WorldTooltip->IsSelectionCreature(Target);
	}
	const bool bUnknown = Level <= 0 && bExpected;
	if (LevelFrame->GetLevel() == (bUnknown ? 0 : Level) && LevelFrame->IsUnknown() == bUnknown)
	{
		return;
	}
	if (bUnknown)
	{
		LevelFrame->SetUnknown();
	}
	else
	{
		LevelFrame->SetLevel(Level);
	}
	if (UHorizontalBoxSlot* NameSlot = NameText != nullptr ? Cast<UHorizontalBoxSlot>(NameText->Slot) : nullptr)
	{
		// #7487: the Examine glyph takes the box's room before the name, so with no box shown the name keeps that
		// room after it too, and stays centred on the frame.
		const float Room = LevelFrame->IsShowingLevel() ? 0.0f : AcUiKitMetrics::LevelFrameMinWidth + GAcTargetLevelGap;
		NameSlot->SetPadding(FMargin(0.0f, 0.0f, Room, 0.0f));
	}
	RequestLayoutSettle();
}

void UAcTargetHudWidget::ApplyAppraisal(const FAcUiAppraisal& Appraisal)
{
	const bool bMatchesSelection = DisplayedSelection.bValid && DisplayedSelection.bHasTarget &&
		Appraisal.Iid != 0 && Appraisal.Iid == DisplayedSelection.SelectedIid;
	FAcUiRichTooltipContent Content;
	if (bMatchesSelection)
	{
		FAcUiInventoryDetail Detail;
		const bool bHaveDetail = BoundInventoryModel != nullptr && BoundInventoryModel->GetItemDetail(Appraisal.Iid, Detail);
		UTexture2D* PyrealIcon = nullptr;
		UAcInventoryDomain* InventoryDomain = nullptr;
		if (const UWorld* World = GetWorld(); World != nullptr && BoundInventoryModel != nullptr)
		{
			const UAcBridgeSubsystem* Subsystem = World->GetSubsystem<UAcBridgeSubsystem>();
			InventoryDomain = Subsystem != nullptr ? Subsystem->GetInventoryDomain() : nullptr;
			const int64 PyrealDid = AcVendorWidgetParts::FindCurrencyIconDid(*BoundInventoryModel, AcInventoryHelpers::PyrealWcid);
			if (InventoryDomain != nullptr && PyrealDid > 0 && PyrealDid <= 0xFFFFFFFFll)
			{
				PyrealIcon = InventoryDomain->ResolveItemIcon(static_cast<uint32>(PyrealDid), false);
			}
		}
		const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
		Content = AcTargetAppraisalContent::Build(Appraisal, bHaveDetail ? &Detail : nullptr, BoundMagicModel, PyrealIcon,
			InventoryDomain, AcTargetAppraisalContent::EStyle::TargetDetails,
			Settings ? Settings->GetExamineSpellDescriptions() : EAcExamineSpellDescriptions::AtEnd);
	}
	else if (DisplayedSelection.bValid && DisplayedSelection.bHasTarget)
	{
		// #3173: the player's Examine of the selection, with nothing known of it yet (the wait is the selection's).
		Content = AcTargetAppraisalContent::BuildWait(DetailsState.GetWait());
	}
	// #7487: the Details show only while the player has them open (Examine opens them, their close closes them).
	const bool bShowDetails = !Content.IsEmpty() && DetailsState.IsExpanded();
	RefreshLevel();
	if (Content != DetailsContent)
	{
		// #2475: only new lines need laying out (a health push or an unrelated appraisal changes none).
		RequestLayoutSettle();
		DetailsContent = Content;
		if (DetailsBody != nullptr)
		{
			DetailsBody->SetContent(DetailsContent);
		}
	}
	// #7751: the lines are always the selection's; another object's start at the top (its spells lead), the same one's
	// refresh keeps where the player scrolled.
	const int64 LinesIid = DisplayedSelection.bValid && DisplayedSelection.bHasTarget ? DisplayedSelection.SelectedIid : 0;
	if (LinesIid != DetailsShownIid)
	{
		DetailsShownIid = LinesIid;
		if (DetailsScroll)
		{
			DetailsScroll->ScrollToStart();
		}
	}
	if (AppraisalDetailsPanel != nullptr)
	{
		// SelfHitTestInvisible: a skin's own controls take clicks.
		const ESlateVisibility Wanted = bShowDetails ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
		if (AppraisalDetailsPanel->GetVisibility() != Wanted)
		{
			AppraisalDetailsPanel->SetVisibility(Wanted);
			RequestLayoutSettle();
		}
	}
	if (AppraisalDetailsText != nullptr)
	{
		AppraisalDetailsText->SetText(bShowDetails ? DetailsContent.ToText() : FText::GetEmpty());
	}
	// #8646: open Details on a creature or character keep its vitals current during a fight (the background appraisal
	// queue re-appraises it in a combat stance, as retail's examination panel does).
	if (BoundModel != nullptr)
	{
		BoundModel->SetLiveAppraisalIid(bShowDetails && bMatchesSelection && Appraisal.bHasCreature ? Appraisal.Iid : 0);
	}
	RefreshDetailsToggle();
}

bool UAcTargetHudWidget::NativeSettleMeasure()
{
	FGeometry Root;
	FGeometry Box;
	if (!DetailsBox || !AreDetailsShown() ||
		!WidgetTree || !WidgetTree->RootWidget || !FindSettleGeometry(*WidgetTree->RootWidget, Root) ||
		!FindSettleGeometry(*DetailsBox, Box))
	{
		return false;
	}
	const FVector2D Viewport(Root.GetLocalSize());
	if (Viewport.X <= 1.0 || Viewport.Y <= 1.0)
	{
		return false;
	}
	// #7487: the world tooltip's corner is avoided only while it shows there (Bottom Right, world tooltips on); At
	// Cursor, Off and the option off leave the whole height to the Details.
	bSettledClearOfTooltip = IsWorldTooltipInCorner();
	FBox2D TooltipZone(ForceInit);
	if (!bSettledClearOfTooltip || !AcUiHudZones::FindReservedRect(TEXT("WorldTooltip"), Viewport, TooltipZone))
	{
		TooltipZone = FBox2D(ForceInit);
	}
	// The lines wrap at the body's width in this paint, not their last paint's (a frame late).
	FGeometry BodyGeometry;
	bool bChanged = DetailsBody && FindSettleGeometry(*DetailsBody, BodyGeometry) &&
		DetailsBody->SetFillWidth(static_cast<float>(BodyGeometry.GetLocalSize().X));
	const FVector2D TopLeft = Root.AbsoluteToLocal(Box.GetAbsolutePosition());
	DetailsTop = TopLeft.Y;
	DetailsLeft = TopLeft.X;
	// The columns are the whole plate's, so the tooltip never covers its edge.
	FGeometry Plate;
	const FGeometry& Columns = AppraisalDetailsPanel && FindSettleGeometry(*AppraisalDetailsPanel, Plate) ? Plate : Box;
	const double ColumnsLeft = Root.AbsoluteToLocal(Columns.GetAbsolutePosition()).X;
	const double ColumnsRight = Root.AbsoluteToLocal(Columns.GetAbsolutePosition() + Columns.GetAbsoluteSize()).X;
	const float Room = AcTargetHud::ComputeDetailsRoom(DetailsTop, ColumnsLeft, ColumnsRight, Viewport.Y, TooltipZone);
	if (!FMath::IsNearlyEqual(DetailsBox->GetMaxDesiredHeight(), Room, 0.5f))
	{
		DetailsBox->SetMaxDesiredHeight(Room);
		bChanged = true;
	}
	// #8701: the preview behind the lines shares their room; on a cramped screen it shrinks rather than push the
	// plate past it (into the world tooltip's corner or off the screen).
	const float PreviewEdge = FMath::Min(ExaminePreviewEdge, Room);
	if (ExaminePreviewBox && !FMath::IsNearlyEqual(ExaminePreviewBox->GetHeightOverride(), PreviewEdge, 0.5f))
	{
		ExaminePreviewBox->SetWidthOverride(PreviewEdge);
		ExaminePreviewBox->SetHeightOverride(PreviewEdge);
		bChanged = true;
	}
	return bChanged;
}

TSharedRef<SWidget> UAcTargetHudWidget::RebuildWidget()
{
	// Only build a default tree when no asset supplied one (a skin's .uasset provides the tree +
	// BindWidgetOptional fills NameText/HealthBar, leaving RootWidget non-null).
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TargetFrame"));
		// A set width at every Text Scale, the zone's reservation: the name and the Details lines wrap in it.
		Frame->SetWidthOverride(GAcTargetFrameWidth);
		Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Top-right, directly under the radar: its zone's slot (ADR 0046 P4).
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}

		// The plate (named InnerPanel, as a skin's is, so the theme paints it below; #8689: ACUI thin_border).
		UAcUiSkinBorder* InnerPanel = WidgetTree->ConstructWidget<UAcUiSkinBorder>(UAcUiSkinBorder::StaticClass(), TEXT("InnerPanel"));
		InnerPanel->SetThinBorder(true);
		InnerPanel->SetPadding(FMargin(0.0f));
		InnerPanel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		// #7751: the plate in a column with room under it for the disclosure tab's half that hangs below the plate's edge
		// while the Details fold, so the frame's box (what keeps a press off the world) covers the whole tab.
		UVerticalBox* FrameColumn = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TargetFrameColumn"));
		FrameColumn->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(FrameColumn);
		if (UVerticalBoxSlot* PlateSlot = FrameColumn->AddChildToVerticalBox(InnerPanel))
		{
			PlateSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		DetailsTabRoom = WidgetTree->ConstructWidget<USpacer>(USpacer::StaticClass(), TEXT("TargetDetailsTabRoom"));
		DetailsTabRoom->SetSize(FVector2D(0.0, GAcTargetToggleHeight * 0.5));
		DetailsTabRoom->SetVisibility(ESlateVisibility::HitTestInvisible);
		FrameColumn->AddChildToVerticalBox(DetailsTabRoom);

		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("TargetRow"));
		Row->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		InnerPanel->SetContent(Row);

		USizeBox* AccentBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TargetAccentBox"));
		AccentBox->SetWidthOverride(GAcTargetAccentWidth);
		AccentBox->SetVisibility(ESlateVisibility::HitTestInvisible);
		AccentBar = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("TargetAccent"));
		AccentBox->AddChild(AccentBar);
		if (UHorizontalBoxSlot* AccentSlot = Row->AddChildToHorizontalBox(AccentBox))
		{
			AccentSlot->SetVerticalAlignment(VAlign_Fill);
		}

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Stack"));
		Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UHorizontalBoxSlot* StackSlot = Row->AddChildToHorizontalBox(Stack))
		{
			StackSlot->SetPadding(FMargin(8.0f, 6.0f, 10.0f, GAcTargetFrameBottomPadding));
			StackSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}

		// #7487: Examine as retail's, a magnifier glyph before the name; the name centred; the level in retail's
		// framed box at its end (collapsed while unknown). The glyph's box is the level box's width, so the name
		// stays centred on the frame.
		UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("TargetHeader"));
		Header->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* HeaderSlot = Stack->AddChildToVerticalBox(Header))
		{
			HeaderSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		USizeBox* ExamineBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TargetExamineBox"));
		ExamineBox->SetWidthOverride(AcUiKitMetrics::LevelFrameMinWidth);
		ExamineBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UHorizontalBoxSlot* ExamineSlot = Header->AddChildToHorizontalBox(ExamineBox))
		{
			ExamineSlot->SetVerticalAlignment(VAlign_Center);
			ExamineSlot->SetPadding(FMargin(0.0f, 0.0f, GAcTargetLevelGap, 0.0f));
		}
		UAcUiButton* Examine = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TargetExamine"));
		Examine->SetRole(EAcUiButtonRole::Compact);
		Examine->SetAccessibleLabel(LOCTEXT("Examine", "Examine"));
		if (UTexture2D* Glyph = Cast<UTexture2D>(FSoftObjectPath(GAcTargetExamineGlyphPath).TryLoad()))
		{
			Examine->SetImageLabel(Glyph, GAcTargetExamineGlyphSize);
		}
		else
		{
			// Without its glyph the button still works, labelled in words.
			static bool bReported = false;
			if (!bReported)
			{
				bReported = true;
				UE_LOG(LogAcUi, Warning, TEXT("TargetHud: the Examine glyph %s did not load; Examine shows its word"),
					GAcTargetExamineGlyphPath);
			}
			Examine->SetRole(EAcUiButtonRole::Secondary);
			Examine->SetLabel(LOCTEXT("Examine", "Examine"));
		}
		ExamineButton = Examine;
		ExamineBox->AddChild(Examine);
		if (USizeBoxSlot* ExamineButtonSlot = Cast<USizeBoxSlot>(Examine->Slot))
		{
			ExamineButtonSlot->SetHorizontalAlignment(HAlign_Left);
			ExamineButtonSlot->SetVerticalAlignment(VAlign_Center);
		}
		NameText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("TargetName"));
		NameText->SetJustification(ETextJustify::Center);
		NameText->SetAutoWrapText(true);
		NameText->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UHorizontalBoxSlot* NameSlot = Header->AddChildToHorizontalBox(NameText))
		{
			NameSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			NameSlot->SetVerticalAlignment(VAlign_Center);
			// No level box yet: the name keeps the glyph's room after it (RefreshLevel).
			NameSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitMetrics::LevelFrameMinWidth + GAcTargetLevelGap, 0.0f));
		}
		LevelFrame = WidgetTree->ConstructWidget<UAcUiLevelFrame>(UAcUiLevelFrame::StaticClass(), TEXT("TargetLevel"));
		if (UHorizontalBoxSlot* LevelSlot = Header->AddChildToHorizontalBox(LevelFrame))
		{
			LevelSlot->SetVerticalAlignment(VAlign_Center);
			LevelSlot->SetPadding(FMargin(GAcTargetLevelGap, 0.0f, 0.0f, 0.0f));
		}
		USizeBox* BarFrame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("HealthFrame"));
		BarFrame->SetHeightOverride(14.0f);
		BarFrame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* BarSlot = Stack->AddChildToVerticalBox(BarFrame))
		{
			BarSlot->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
			BarSlot->SetHorizontalAlignment(HAlign_Fill);
		}

		// Under an interface skin with the target toolbar meter (ACUI's toolbar_meter_health), the bar draws that (#8689).
		UAcUiSkinMeter* SkinHealthBar = WidgetTree->ConstructWidget<UAcUiSkinMeter>(UAcUiSkinMeter::StaticClass(),
			TEXT("TargetHealth"));
		SkinHealthBar->SetSkinFamily(TEXT("toolbar_meter_health"));
		HealthBar = SkinHealthBar;
		HealthBar->SetPercent(1.0f);
		HealthBar->SetVisibility(ESlateVisibility::HitTestInvisible);
		BarFrame->AddChild(HealthBar);

		// The actions, centred: Take for part of a ground stack (#2290) and Trade (#3019); the row takes room only
		// while one is offered (#7487: Examine is the header's glyph).
		UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("TargetActions"));
		Actions->SetVisibility(ESlateVisibility::Collapsed);
		ActionsRow = Actions;
		if (UVerticalBoxSlot* ActionsSlot = Stack->AddChildToVerticalBox(Actions))
		{
			ActionsSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
			ActionsSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		auto AddSpacer = [this, Actions](const TCHAR* Name)
		{
			USpacer* Spacer = WidgetTree->ConstructWidget<USpacer>(USpacer::StaticClass(), FName(Name));
			if (UHorizontalBoxSlot* SpacerSlot = Actions->AddChildToHorizontalBox(Spacer))
			{
				SpacerSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			}
		};
		AddSpacer(TEXT("TargetActionsLead"));
		TakeButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TargetTake"));
		TakeButton->SetRole(EAcUiButtonRole::Secondary);
		TakeButton->SetLabel(LOCTEXT("Take", "Take Some"));
		TakeButton->SetVisibility(ESlateVisibility::Collapsed);
		Actions->AddChildToHorizontalBox(TakeButton);
		// #3019: Trade, for another player.
		TradeButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TargetTrade"));
		TradeButton->SetRole(EAcUiButtonRole::Secondary);
		TradeButton->SetLabel(LOCTEXT("Trade", "Trade"));
		TradeButton->SetTooltip(LOCTEXT("TradeTooltip", "Open a secure trade with this player."), true);
		TradeButton->SetVisibility(ESlateVisibility::Collapsed);
		if (UHorizontalBoxSlot* TradeSlot = Actions->AddChildToHorizontalBox(TradeButton))
		{
			TradeSlot->SetPadding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
		}
		AddSpacer(TEXT("TargetActionsTrail"));

		// #7751: the Details' disclosure tab, a drawer pull centred at the seam between the frame and the Details (it stays
		// put whether they show): an arrow down while they are folded, up while they show; a click opens or folds them.
		DetailsToggleBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TargetDetailsToggleBox"));
		DetailsToggleBox->SetWidthOverride(GAcTargetToggleWidth);
		DetailsToggleBox->SetHeightOverride(GAcTargetToggleHeight);
		DetailsToggleBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		USizeBox* ToggleBox = DetailsToggleBox;
		if (UVerticalBoxSlot* ToggleSlot = Stack->AddChildToVerticalBox(ToggleBox))
		{
			ToggleSlot->SetHorizontalAlignment(HAlign_Center);
		}
		DetailsToggleButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TargetDetailsToggle"));
		DetailsToggleButton->SetRole(EAcUiButtonRole::Compact);
		ToggleBox->AddChild(DetailsToggleButton);
		if (USizeBoxSlot* ToggleButtonSlot = Cast<USizeBoxSlot>(DetailsToggleButton->Slot))
		{
			ToggleButtonSlot->SetHorizontalAlignment(HAlign_Fill);
			ToggleButtonSlot->SetVerticalAlignment(VAlign_Fill);
		}
		RefreshDetailsToggle();

		// The appraisal's full detail, hidden until the player clicks Examine (#2211, #3173); #7487: no header row. #7751:
		// no close in the plate either (the disclosure tab above folds it), so the lines take its whole width.
		UBorder* DetailsPlate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("TargetDetailsPlate"));
		DetailsPlate->SetPadding(FMargin(8.0f, 6.0f, 4.0f, 6.0f));
		DetailsPlate->SetVisibility(ESlateVisibility::Collapsed);
		AppraisalDetailsPanel = DetailsPlate;
		if (UVerticalBoxSlot* DetailsSlot = Stack->AddChildToVerticalBox(DetailsPlate))
		{
			DetailsSlot->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
			DetailsSlot->SetHorizontalAlignment(HAlign_Fill);
		}

		UVerticalBox* DetailsColumn = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TargetDetailsColumn"));
		DetailsColumn->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		DetailsPlate->SetContent(DetailsColumn);

		// #8701: retail's examine panel shows the object turning in 3D behind its lines, centred on them, so it costs no
		// rows: a square layered under the scrolling lines (it stays put while they scroll), set straight onto the plate
		// (no well of its own), its icon on a kit item slot when the model can't be shown. Collapsed until it has either.
		UOverlay* DetailsLayers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("TargetDetailsLayers"));
		DetailsLayers->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* LayersSlot = DetailsColumn->AddChildToVerticalBox(DetailsLayers))
		{
			LayersSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		ExaminePreviewBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TargetPreviewBox"));
		ExaminePreviewBox->SetWidthOverride(ExaminePreviewEdge);
		ExaminePreviewBox->SetHeightOverride(ExaminePreviewEdge);
		ExaminePreviewBox->SetVisibility(ESlateVisibility::Collapsed);
		if (UOverlaySlot* PreviewSlot = DetailsLayers->AddChildToOverlay(ExaminePreviewBox))
		{
			PreviewSlot->SetHorizontalAlignment(HAlign_Center);
			PreviewSlot->SetVerticalAlignment(VAlign_Center);
		}
		UOverlay* PreviewLayers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("TargetPreviewLayers"));
		PreviewLayers->SetVisibility(ESlateVisibility::HitTestInvisible);
		ExaminePreviewBox->AddChild(PreviewLayers);
		ExaminePreviewImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("TargetPreview"));
		ExaminePreviewImage->SetVisibility(ESlateVisibility::Collapsed);
		if (UOverlaySlot* ImageSlot = PreviewLayers->AddChildToOverlay(ExaminePreviewImage))
		{
			ImageSlot->SetHorizontalAlignment(HAlign_Fill);
			ImageSlot->SetVerticalAlignment(VAlign_Fill);
		}
		ExaminePreviewIcon = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), TEXT("TargetPreviewIcon"));
		ExaminePreviewIcon->SetTileSize(64);
		ExaminePreviewIcon->SetVisibility(ESlateVisibility::Collapsed);
		if (UOverlaySlot* IconSlot = PreviewLayers->AddChildToOverlay(ExaminePreviewIcon))
		{
			IconSlot->SetHorizontalAlignment(HAlign_Center);
			IconSlot->SetVerticalAlignment(VAlign_Center);
		}

		DetailsBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TargetDetailsBox"));
		DetailsBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UOverlaySlot* BoxSlot = DetailsLayers->AddChildToOverlay(DetailsBox))
		{
			BoxSlot->SetHorizontalAlignment(HAlign_Fill);
			BoxSlot->SetVerticalAlignment(VAlign_Fill);
		}

		DetailsScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("TargetDetailsScroll"));
		DetailsScroll->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);
		ApplyScrollBarTheme();
		DetailsBox->AddChild(DetailsScroll);

		DetailsBody = WidgetTree->ConstructWidget<UAcUiRichTooltip>(UAcUiRichTooltip::StaticClass(), TEXT("TargetDetailsBody"));
		DetailsBody->SetVisibility(ESlateVisibility::HitTestInvisible);
		DetailsBody->SetFillsWidth(true);
		DetailsScroll->AddChild(DetailsBody);
		PaintAccent();
	}

	// Colour and register the bound parts once -- whether they came from the native build above or
	// a skin's .uasset -- so the palette and live high-contrast reach a skin too, which leaves
	// RootWidget non-null and skips the native build. Guarded so a repeated RebuildWidget (viewport
	// Z-order transition) does not re-append text registrations.
	if (!bBoundPartsRegistered)
	{
		bBoundPartsRegistered = true;
		if (NameText != nullptr)
		{
			NameText->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
			AcTextStyle::RegisterText(NameText, AcTextStyle::EAcTextRole::Title, AcTextStyle::EAcTextSurface::Hud);
		}
		if (HealthBar != nullptr)
		{
			AcTextStyle::RegisterFill(HealthBar, AcTextStyle::EAcPaletteRole::VitalHealth);
		}
		// A skin's plates may carry a tint and edge in their brushes, which the brush colour would
		// multiply; clear both so the plates paint from the theme like every other HUD panel.
		auto ThemePlate = [](UBorder* Plate, AcTextStyle::EAcPaletteRole Role, float Alpha)
		{
			FSlateBrush Brush = Plate->Background;
			Brush.TintColor = FSlateColor(FLinearColor::White);
			Brush.OutlineSettings.Color = FSlateColor(FLinearColor::Transparent);
			Plate->SetBrush(Brush);
			AcTextStyle::RegisterBrushColor(Plate, Role, Alpha);
		};
		if (UBorder* InnerPanel = Cast<UBorder>(WidgetTree->FindWidget(TEXT("InnerPanel"))))
		{
			ThemePlate(InnerPanel, AcTextStyle::EAcPaletteRole::Panel, 0.92f);
		}
		if (UBorder* DetailsBorder = Cast<UBorder>(AppraisalDetailsPanel))
		{
			ThemePlate(DetailsBorder, AcTextStyle::EAcPaletteRole::PanelInset, 0.92f);
		}
		if (AppraisalDetailsText != nullptr)
		{
			AppraisalDetailsText->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
			AcTextStyle::RegisterText(AppraisalDetailsText, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
		}
	}
	ApplyChromeTheme();

	return Super::RebuildWidget();
}

#undef LOCTEXT_NAMESPACE
