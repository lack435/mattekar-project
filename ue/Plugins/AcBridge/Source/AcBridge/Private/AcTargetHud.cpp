#include "AcTargetHud.h"
#include "AcBridgeSubsystem.h"
#include "AcEditHudDomain.h"
#include "AcInventoryDomain.h"
#include "AcTradeDomain.h"
#include "AcInventoryHelpers.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcTargetAppraisalContent.h"
#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "AcUiInventoryModel.h"
#include "AcVendorWidgetParts.h"
#include "AcWorldTooltipDomain.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiLevelFrame.h"
#include "Kit/AcUiSection.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ProgressBar.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "MattekarTargetHud"

/** The native frame's width, in layout units (the Target zone's reserved width). */
static constexpr float GAcTargetFrameWidth = 320.0f;
/** The accent down the plate's leading edge, as the world tooltip's. */
static constexpr float GAcTargetAccentWidth = 3.0f;
/** The gap between the name and the level's framed box; the name keeps the same room on its other side. */
static constexpr float GAcTargetLevelGap = 6.0f;
/**
 * What the Details lines are given when no room at all is left above the world tooltip's zone (a frame the
 * player placed low, or a layout that short): one line that scrolls. Otherwise they get exactly that room.
 */
static constexpr float GAcTargetDetailsMinHeight = 24.0f;
/** The gap kept above the world tooltip's zone. */
static constexpr float GAcTargetDetailsClearance = 8.0f;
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
		Wait = EDetailsWait::None;
	}
}

bool AcTargetHud::FDetailsState::OnExamine(int64 Iid, double Now)
{
	if (Iid == 0 || Iid != ShownIid)
	{
		return false;
	}
	ExamineIid = Iid;
	AnswerDeadline = Now + GAcTargetExamineAnswerSeconds;
	Wait = EDetailsWait::Appraising;
	bExpanded = true;
	return true;
}

bool AcTargetHud::FDetailsState::OnAppraisal(int64 Iid)
{
	if (Iid == 0 || Iid != ExamineIid || Iid != ShownIid)
	{
		return false;
	}
	ExamineIid = 0;
	Wait = EDetailsWait::None;
	return true;
}

bool AcTargetHud::FDetailsState::OnTick(double Now)
{
	if (Wait != EDetailsWait::Appraising || Now < AnswerDeadline)
	{
		return false;
	}
	// The answer may still come late (OnAppraisal ends the wait then); until it does, say none came.
	Wait = EDetailsWait::NoAnswer;
	return true;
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
	if (UScrollBox* DetailsScroll = Cast<UScrollBox>(WidgetTree->FindWidget(TEXT("TargetDetailsScroll"))))
	{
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
	if (DetailsSection != nullptr)
	{
		DetailsSection->OnSectionExpansionChanged().RemoveAll(this);
		DetailsSection->OnSectionExpansionChanged().AddUObject(this, &UAcTargetHudWidget::HandleDetailsExpansionChanged);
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
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { PaintAccent(); });
	PaintAccent();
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
	if (DetailsSection != nullptr)
	{
		DetailsSection->OnSectionExpansionChanged().RemoveAll(this);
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
	// The frame moved with no change of size (an Edit HUD drag): the details' room changes with its top.
	if (DetailsBox && DetailsSection && DetailsSection->IsContentShown())
	{
		const FGeometry& Painted = DetailsBox->GetCachedGeometry();
		if (!Painted.GetLocalSize().IsNearlyZero() &&
			!FMath::IsNearlyEqual(MyGeometry.AbsoluteToLocal(Painted.GetAbsolutePosition()).Y, DetailsTop, 0.5))
		{
			RequestLayoutSettle();
		}
	}
	if (DetailsState.OnTick(FPlatformTime::Seconds()))
	{
		ApplyAppraisal(BoundModel ? BoundModel->GetLastAppraisal() : FAcUiAppraisal());
	}
	// A spell line's icon drawn with its stand-in: rebuild once the authored icon (or a runtime build) lands.
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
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
	const bool bOffered = Trade != nullptr && !Trade->IsTradeOpen() && IsSelectedOtherPlayer();
	const ESlateVisibility Wanted = bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	if (TradeButton->GetVisibility() != Wanted)
	{
		TradeButton->SetVisibility(Wanted);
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

void UAcTargetHudWidget::HandleExamineClicked()
{
	if (!BoundModel)
	{
		return;
	}
	// #3173: the click opens the Details at once, as retail's Examine opens its panel: the selection's known
	// appraisal shows now (the fresh answer refreshes it), else "Appraising..." until the answer lands.
	if (DetailsState.OnExamine(DisplayedSelection.SelectedIid, FPlatformTime::Seconds()))
	{
		// #2475: the Details open by themselves (SetExpanded broadcasts no toggle); their next paint lays them out.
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

void UAcTargetHudWidget::HandleDetailsExpansionChanged(UAcUiSection& Section, bool bExpanded, const FAcUiPayload& Payload)
{
	DetailsState.OnHeaderToggled(bExpanded);
	RequestLayoutSettle();
}

void UAcTargetHudWidget::ApplySelection(const FAcUiSelection& Selection)
{
	// #2475: a new target rebuilds the frame's lines; the next paint lays them out.
	if (Selection.SelectedIid != DisplayedSelection.SelectedIid || Selection.bHasTarget != DisplayedSelection.bHasTarget)
	{
		RequestLayoutSettle();
	}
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
		// The name keeps the box's room on its leading side too, so it stays centred on the frame.
		const float Room = LevelFrame->IsShowingLevel() ? AcUiKitMetrics::LevelFrameMinWidth + GAcTargetLevelGap : 0.0f;
		NameSlot->SetPadding(FMargin(Room, 0.0f, 0.0f, 0.0f));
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
		Content = AcTargetAppraisalContent::Build(Appraisal, bHaveDetail ? &Detail : nullptr, BoundMagicModel, PyrealIcon,
			InventoryDomain);
	}
	else if (DisplayedSelection.bValid && DisplayedSelection.bHasTarget)
	{
		// #3173: the player's Examine of the selection, with nothing known of it yet (the wait is the selection's).
		Content = AcTargetAppraisalContent::BuildWait(DetailsState.GetWait());
	}
	const bool bShowDetails = !Content.IsEmpty();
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
	if (AppraisalDetailsPanel != nullptr)
	{
		// SelfHitTestInvisible: the native build's section header (and a skin's own controls) take clicks.
		AppraisalDetailsPanel->SetVisibility(bShowDetails
			? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (AppraisalDetailsText != nullptr)
	{
		AppraisalDetailsText->SetText(bShowDetails ? DetailsContent.ToText() : FText::GetEmpty());
	}
	if (DetailsSection != nullptr && DetailsSection->IsExpanded() != DetailsState.IsExpanded())
	{
		DetailsSection->SetExpanded(DetailsState.IsExpanded());
	}
}

bool UAcTargetHudWidget::NativeSettleMeasure()
{
	FGeometry Root;
	FGeometry Box;
	if (!DetailsBox || !DetailsSection || !DetailsSection->IsContentShown() ||
		!WidgetTree || !WidgetTree->RootWidget || !FindSettleGeometry(*WidgetTree->RootWidget, Root) ||
		!FindSettleGeometry(*DetailsBox, Box))
	{
		return false;
	}
	const FVector2D Viewport(Root.GetLocalSize());
	FBox2D TooltipZone(ForceInit);
	if (Viewport.X <= 1.0 || Viewport.Y <= 1.0 ||
		!AcUiHudZones::FindReservedRect(TEXT("WorldTooltip"), Viewport, TooltipZone))
	{
		return false;
	}
	// The lines wrap at the body's width in this paint, not their last paint's (a frame late).
	FGeometry BodyGeometry;
	bool bChanged = DetailsBody && FindSettleGeometry(*DetailsBody, BodyGeometry) &&
		DetailsBody->SetFillWidth(static_cast<float>(BodyGeometry.GetLocalSize().X));
	DetailsTop = Root.AbsoluteToLocal(Box.GetAbsolutePosition()).Y;
	// Exactly the room left above the world tooltip's zone; with none left at all, one scrolling line.
	const float Available = static_cast<float>(TooltipZone.Min.Y - GAcTargetDetailsClearance - DetailsTop);
	const float Room = Available > 0.0f ? Available : GAcTargetDetailsMinHeight;
	if (!FMath::IsNearlyEqual(DetailsBox->GetMaxDesiredHeight(), Room, 0.5f))
	{
		DetailsBox->SetMaxDesiredHeight(Room);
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

		// The plate (named InnerPanel, as a skin's is, so the theme paints it below).
		UBorder* InnerPanel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("InnerPanel"));
		InnerPanel->SetPadding(FMargin(0.0f));
		InnerPanel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(InnerPanel);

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
			StackSlot->SetPadding(FMargin(8.0f, 6.0f, 10.0f, 8.0f));
			StackSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}

		// The name, centred, and the level in retail's framed box at its end (collapsed while unknown).
		UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("TargetHeader"));
		Header->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* HeaderSlot = Stack->AddChildToVerticalBox(Header))
		{
			HeaderSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		NameText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("TargetName"));
		NameText->SetJustification(ETextJustify::Center);
		NameText->SetAutoWrapText(true);
		NameText->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UHorizontalBoxSlot* NameSlot = Header->AddChildToHorizontalBox(NameText))
		{
			NameSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			NameSlot->SetVerticalAlignment(VAlign_Center);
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

		HealthBar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("TargetHealth"));
		HealthBar->SetPercent(1.0f);
		HealthBar->SetVisibility(ESlateVisibility::HitTestInvisible);
		BarFrame->AddChild(HealthBar);

		// The actions, centred: Examine, and Take for part of a ground stack (#2290).
		UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("TargetActions"));
		Actions->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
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
		UAcUiButton* Examine = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TargetExamine"));
		Examine->SetRole(EAcUiButtonRole::Secondary);
		Examine->SetLabel(LOCTEXT("Examine", "Examine"));
		ExamineButton = Examine;
		Actions->AddChildToHorizontalBox(Examine);
		TakeButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TargetTake"));
		TakeButton->SetRole(EAcUiButtonRole::Secondary);
		TakeButton->SetLabel(LOCTEXT("Take", "Take Some"));
		TakeButton->SetVisibility(ESlateVisibility::Collapsed);
		if (UHorizontalBoxSlot* TakeSlot = Actions->AddChildToHorizontalBox(TakeButton))
		{
			TakeSlot->SetPadding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
		}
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

		// The appraisal's full detail, collapsed until the player opens it or clicks Examine (#2211, #3173).
		DetailsSection = WidgetTree->ConstructWidget<UAcUiSection>(UAcUiSection::StaticClass(), TEXT("TargetSectionAppraisal"));
		DetailsSection->SetTitle(LOCTEXT("Details", "Details"));
		DetailsSection->SetExpanded(false);
		DetailsSection->SetVisibility(ESlateVisibility::Collapsed);
		AppraisalDetailsPanel = DetailsSection;
		if (UVerticalBoxSlot* DetailsSlot = Stack->AddChildToVerticalBox(DetailsSection))
		{
			DetailsSlot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
			DetailsSlot->SetHorizontalAlignment(HAlign_Fill);
		}

		UBorder* DetailsPlate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("TargetDetailsPlate"));
		DetailsPlate->SetPadding(FMargin(8.0f, 6.0f));
		DetailsPlate->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		AcTextStyle::RegisterBrushColor(DetailsPlate, AcTextStyle::EAcPaletteRole::PanelInset, 0.92f);
		DetailsSection->SetContent(DetailsPlate);

		DetailsBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TargetDetailsBox"));
		DetailsBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		DetailsPlate->SetContent(DetailsBox);

		UScrollBox* DetailsScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("TargetDetailsScroll"));
		DetailsScroll->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);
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

	return Super::RebuildWidget();
}

#undef LOCTEXT_NAMESPACE
