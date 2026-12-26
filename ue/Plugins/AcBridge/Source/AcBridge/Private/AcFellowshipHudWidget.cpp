#include "AcFellowshipHudWidget.h"

#include "AcEditHudDomain.h"
#include "AcShellGamepad.h"
#include "AcSocialDomain.h"
#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "AcUiModel.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiVitalMeter.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"

#define LOCTEXT_NAMESPACE "MattekarFellowshipHud"

/** The element's options (docs/ui/layout-profile-format.md "Element options"): each member's stamina and mana. */
static const TCHAR* const GAcFellowshipStaminaKey = TEXT("stamina");
static const TCHAR* const GAcFellowshipManaKey = TEXT("mana");
static const TCHAR* const GAcFellowshipHiddenValue = TEXT("hidden");
static const TCHAR* const GAcFellowshipShownValue = TEXT("shown");
static const FName GAcFellowshipRowKey(TEXT("Fellow"));
/** The Leader column's width; the name takes the rest. */
static constexpr float GAcFellowshipLeaderColumnWidth = 52.0f;
/** An out-of-range member's meters, faded as its words are muted. */
static constexpr float GAcFellowshipDimmedOpacity = 0.45f;
/** The gap between two members' slots, and between a row and its meters. */
static constexpr float GAcFellowshipSlotGap = 2.0f;
static constexpr float GAcFellowshipMeterGap = 1.0f;

static bool AcFellowshipRowsEqual(const FAcFellowshipHudRow& A, const FAcFellowshipHudRow& B)
{
	return A.ObjectId == B.ObjectId && A.Name == B.Name && A.bLeader == B.bLeader && A.bSelf == B.bSelf &&
		A.bOutOfRange == B.bOutOfRange && A.bSelected == B.bSelected && A.CurrentHealth == B.CurrentHealth &&
		A.MaxHealth == B.MaxHealth && A.CurrentStamina == B.CurrentStamina && A.MaxStamina == B.MaxStamina &&
		A.CurrentMana == B.CurrentMana && A.MaxMana == B.MaxMana;
}

TArray<FAcFellowshipHudRow> AcFellowshipHud::BuildRows(TConstArrayView<FAcFellowshipMemberValue> Members,
	int64 PlayerIid, const FAcUiRadarState& Radar, int64 SelectedIid)
{
	TArray<FAcFellowshipHudRow> Out;
	for (const FAcFellowshipMemberValue& Member : Members)
	{
		if (Out.Num() >= MaxRows)
		{
			break;
		}
		FAcFellowshipHudRow& Row = Out.AddDefaulted_GetRef();
		Row.ObjectId = Member.ObjectId;
		Row.Name = Member.Name;
		Row.bLeader = Member.bLeader;
		Row.bSelf = PlayerIid != 0 && Member.ObjectId == PlayerIid;
		Row.bSelected = SelectedIid != 0 && Member.ObjectId == SelectedIid;
		Row.bOutOfRange = Radar.bValid && !Row.bSelf && !Radar.Contacts.ContainsByPredicate(
			[&Member](const FAcUiRadarContact& Contact) { return Contact.ObjectIid == Member.ObjectId; });
		Row.CurrentHealth = Member.CurrentHealth;
		Row.MaxHealth = Member.MaxHealth;
		Row.CurrentStamina = Member.CurrentStamina;
		Row.MaxStamina = Member.MaxStamina;
		Row.CurrentMana = Member.CurrentMana;
		Row.MaxMana = Member.MaxMana;
	}
	return Out;
}

UAcFellowshipHudWidget::UAcFellowshipHudWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Fellowship");
	SetIsFocusable(false);
}

void UAcFellowshipHudWidget::SetModels(UAcSocialDomain* InDomain, UAcUiModel* InUiModel)
{
	if (Domain && Domain->GetModel())
	{
		Domain->GetModel()->OnSocialChanged.RemoveDynamic(this, &UAcFellowshipHudWidget::HandleSocialChanged);
	}
	if (UiModel)
	{
		UiModel->OnSelectionChanged.RemoveDynamic(this, &UAcFellowshipHudWidget::HandleSelectionChanged);
	}
	Domain = InDomain;
	UiModel = InUiModel;
	if (Domain && Domain->GetModel())
	{
		Domain->GetModel()->OnSocialChanged.AddUniqueDynamic(this, &UAcFellowshipHudWidget::HandleSocialChanged);
	}
	if (UiModel)
	{
		UiModel->OnSelectionChanged.AddUniqueDynamic(this, &UAcFellowshipHudWidget::HandleSelectionChanged);
	}
	Refresh();
}

void UAcFellowshipHudWidget::GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const
{
	const auto Add = [&OutOptions](const TCHAR* Key, const FText& Caption)
	{
		FAcHudElementOption& Option = OutOptions.AddDefaulted_GetRef();
		Option.Key = Key;
		Option.Caption = Caption;
		Option.Choices.Add({GAcFellowshipHiddenValue, LOCTEXT("Hidden", "Hidden")});
		Option.Choices.Add({GAcFellowshipShownValue, LOCTEXT("Shown", "Shown")});
	};
	Add(GAcFellowshipStaminaKey, LOCTEXT("StaminaCaption", "Stamina"));
	Add(GAcFellowshipManaKey, LOCTEXT("ManaCaption", "Mana"));
}

bool UAcFellowshipHudWidget::ShowsStamina() const
{
	return GetElementOptionChoice(GAcFellowshipStaminaKey) == 1;
}

bool UAcFellowshipHudWidget::ShowsMana() const
{
	return GetElementOptionChoice(GAcFellowshipManaKey) == 1;
}

void UAcFellowshipHudWidget::OnElementOptionsChanged()
{
	Paint();
}

void UAcFellowshipHudWidget::NativeConstruct()
{
	Super::NativeConstruct();
	AcShellGamepad::FollowDevice(*this, [this]() { Refresh(); });
	if (!EditHudChangedHandle.IsValid())
	{
		// A collapsed panel does not tick: entering or leaving Edit HUD shows or drops the placeholder.
		EditHudChangedHandle = UAcEditHudDomain::OnEditHudChanged().AddWeakLambda(this,
			[this](const UWorld* World, bool bEditing)
			{
				(void)bEditing;
				if (World == GetWorld())
				{
					Refresh();
				}
			});
	}
	Refresh();
}

void UAcFellowshipHudWidget::NativeDestruct()
{
	if (EditHudChangedHandle.IsValid())
	{
		UAcEditHudDomain::OnEditHudChanged().Remove(EditHudChangedHandle);
		EditHudChangedHandle.Reset();
	}
	Super::NativeDestruct();
}

void UAcFellowshipHudWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// The radar moves every frame: a fellow coming into or leaving range repaints its row.
	Refresh();
}

TSharedRef<SWidget> UAcFellowshipHudWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// Its zone under the pinned effects (ADR 0046 section 4), as wide as the player column.
		FAcUiHudZoneSlot Zone;
		AcUiHudZones::FindSlot(GetHudPanelId(), AcUiHudZones::GReferenceViewport, Zone);
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("FellowshipFrame"));
		Frame->SetWidthOverride(static_cast<float>(Zone.Reserved.X));
		Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);

		UBorder* Plate = AcTextStyle::MakePanel(WidgetTree, TEXT("FellowshipPlate"), AcTextStyle::Panel(),
			FMargin(6.0f));
		Plate->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(Plate);

		RowList = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FellowshipRows"));
		RowList->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Plate->SetContent(RowList);

		const TArray<FAcUiListColumn> Columns = [] {
			FAcUiListColumn Leader;
			Leader.FixedWidth = GAcFellowshipLeaderColumnWidth;
			Leader.Align = HAlign_Right;
			return TArray<FAcUiListColumn>{FAcUiListColumn(), Leader};
		}();
		for (int32 Index = 0; Index < AcFellowshipHud::MaxRows; ++Index)
		{
			UVerticalBox* Entry = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
				FName(*FString::Printf(TEXT("FellowshipSlot%d"), Index)));
			Entry->SetVisibility(ESlateVisibility::Collapsed);
			UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
				FName(*FString::Printf(TEXT("FellowshipRow%d"), Index)));
			Row->SetColumns(Columns);
			Row->SetCellTone(1, EAcUiTone::Muted);
			Row->OnPayloadClicked().AddUObject(this, &UAcFellowshipHudWidget::HandleRowClicked);
			Entry->AddChildToVerticalBox(Row);
			const auto AddMeter = [this, Entry, Index](const TCHAR* Vital, EAcUiVital Kind)
			{
				UAcUiVitalMeter* Meter = WidgetTree->ConstructWidget<UAcUiVitalMeter>(UAcUiVitalMeter::StaticClass(),
					FName(*FString::Printf(TEXT("Fellowship%s%d"), Vital, Index)));
				Meter->SetVital(Kind);
				if (UVerticalBoxSlot* MeterSlot = Entry->AddChildToVerticalBox(Meter))
				{
					MeterSlot->SetPadding(FMargin(0.0f, GAcFellowshipMeterGap, 0.0f, 0.0f));
				}
				return Meter;
			};
			HealthMeters.Add(AddMeter(TEXT("Health"), EAcUiVital::Health));
			StaminaMeters.Add(AddMeter(TEXT("Stamina"), EAcUiVital::Stamina));
			ManaMeters.Add(AddMeter(TEXT("Mana"), EAcUiVital::Mana));
			if (UVerticalBoxSlot* EntrySlot = RowList->AddChildToVerticalBox(Entry))
			{
				EntrySlot->SetPadding(FMargin(0.0f, Index == 0 ? 0.0f : GAcFellowshipSlotGap, 0.0f, 0.0f));
			}
			RowSlots.Add(Entry);
			RowWidgets.Add(Row);
		}
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	Paint();
	return Built;
}

UAcUiListRow* UAcFellowshipHudWidget::GetRowWidget(int32 Index) const
{
	return RowWidgets.IsValidIndex(Index) ? RowWidgets[Index].Get() : nullptr;
}

UAcUiVitalMeter* UAcFellowshipHudWidget::GetMeter(int32 Index, EAcUiVital Vital) const
{
	const TArray<TObjectPtr<UAcUiVitalMeter>>& Meters = Vital == EAcUiVital::Health ? HealthMeters
		: Vital == EAcUiVital::Stamina ? StaminaMeters : ManaMeters;
	return Meters.IsValidIndex(Index) ? Meters[Index].Get() : nullptr;
}

void UAcFellowshipHudWidget::HandleSocialChanged()
{
	Refresh();
}

void UAcFellowshipHudWidget::HandleSelectionChanged(const FAcUiSelection& Selection)
{
	(void)Selection;
	Refresh();
}

void UAcFellowshipHudWidget::HandleRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	if (Domain && Payload.Key == GAcFellowshipRowKey && Payload.Id > 0 && !IsHudLayoutUnlocked())
	{
		Domain->SelectFellow(static_cast<uint32>(Payload.Id));
	}
}

void UAcFellowshipHudWidget::OpenMemberActions(int32 Index)
{
	if (Domain && Rows.IsValidIndex(Index) && !IsHudLayoutUnlocked())
	{
		Domain->ShowFellowActions(static_cast<uint32>(Rows[Index].ObjectId));
	}
}

int32 UAcFellowshipHudWidget::FindRowAt(const FVector2D& ScreenPosition) const
{
	for (int32 Index = 0; Index < Rows.Num() && Index < RowSlots.Num(); ++Index)
	{
		const UVerticalBox* Entry = RowSlots[Index];
		if (Entry && Entry->IsVisible() && Entry->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

FReply UAcFellowshipHudWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// A list row takes only the left button; a right press on a member's slot reaches the panel here.
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && !IsHudLayoutUnlocked())
	{
		const int32 Index = FindRowAt(InMouseEvent.GetScreenSpacePosition());
		if (Index != INDEX_NONE)
		{
			OpenMemberActions(Index);
			return FReply::Handled();
		}
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

void UAcFellowshipHudWidget::Refresh()
{
	const UAcSocialModel* Model = Domain ? Domain->GetModel() : nullptr;
	const bool bInFellowship = Model && Model->IsValid() && Model->IsInFellowship();
	TArray<FAcFellowshipHudRow> Fresh;
	if (bInFellowship)
	{
		// By reference: this runs every frame, and the radar's contacts are a variable-sized list.
		static const FAcUiRadarState NoRadar;
		const FAcUiRadarState& Radar = UiModel ? UiModel->GetRadar() : NoRadar;
		static const FAcUiSelection NoSelection;
		const FAcUiSelection& Selection = UiModel ? UiModel->GetSelection() : NoSelection;
		const int64 Selected = Selection.bValid && Selection.bHasTarget ? Selection.SelectedIid : 0;
		const TArray<FAcFellowshipMemberValue> Members = Model->GetFellowshipMembers();
		Fresh = AcFellowshipHud::BuildRows(Members, Model->GetPlayerObjectId(), Radar, Selected);
	}
	// In a fellowship, or as Edit HUD's placeholder (ADR 0046 P5-1).
	const bool bShow = !Fresh.IsEmpty() || IsHudLayoutUnlocked();
	const ESlateVisibility Wanted = bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
	if (GetVisibility() != Wanted)
	{
		SetVisibility(Wanted);
	}
	bool bSame = Fresh.Num() == Rows.Num();
	for (int32 Index = 0; bSame && Index < Fresh.Num(); ++Index)
	{
		bSame = AcFellowshipRowsEqual(Fresh[Index], Rows[Index]);
	}
	const bool bPlaceholder = Fresh.IsEmpty() && bShow;
	if (!bSame || bPlaceholder != bPaintedPlaceholder)
	{
		Rows = MoveTemp(Fresh);
		Paint();
	}
}

void UAcFellowshipHudWidget::Paint()
{
	if (RowSlots.IsEmpty())
	{
		return;
	}
	const bool bPlaceholder = Rows.IsEmpty() && IsHudLayoutUnlocked();
	bPaintedPlaceholder = bPlaceholder;
	const bool bStamina = ShowsStamina();
	const bool bMana = ShowsMana();
	const ESlateVisibility MeterShown = ESlateVisibility::HitTestInvisible;
	for (int32 Index = 0; Index < RowSlots.Num(); ++Index)
	{
		UVerticalBox* Entry = RowSlots[Index];
		UAcUiListRow* Row = RowWidgets[Index];
		UAcUiVitalMeter* Health = HealthMeters[Index];
		UAcUiVitalMeter* Stamina = StaminaMeters[Index];
		UAcUiVitalMeter* Mana = ManaMeters[Index];
		const bool bPlaceholderRow = bPlaceholder && Index == 0;
		if (!Rows.IsValidIndex(Index) && !bPlaceholderRow)
		{
			Row->SetSelected(false);
			Entry->SetVisibility(ESlateVisibility::Collapsed);
			continue;
		}
		Entry->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Stamina->SetVisibility(bStamina ? MeterShown : ESlateVisibility::Collapsed);
		Mana->SetVisibility(bMana ? MeterShown : ESlateVisibility::Collapsed);
		if (bPlaceholderRow)
		{
			// Edit HUD outside a fellowship: one row of full meters, so the player sees what they place.
			Row->SetCells({LOCTEXT("Placeholder", "Fellowship"), FText::GetEmpty()});
			Row->SetPayload(FAcUiPayload());
			Row->SetSelected(false);
			Row->SetUnavailable(false);
			Row->SetRowTooltip(FText::GetEmpty());
			for (UAcUiVitalMeter* Meter : {Health, Stamina, Mana})
			{
				Meter->SetValues(1, 1);
				Meter->SetRenderOpacity(1.0f);
			}
			continue;
		}
		const FAcFellowshipHudRow& Member = Rows[Index];
		const FText Name = FText::FromString(Member.Name);
		Row->SetCells({Name, Member.bLeader ? LOCTEXT("Leader", "Leader") : FText::GetEmpty()});
		FAcUiPayload Payload;
		Payload.Key = GAcFellowshipRowKey;
		Payload.Id = Member.ObjectId;
		Row->SetPayload(Payload);
		Row->SetSelected(Member.bSelected);
		Row->SetUnavailable(Member.bOutOfRange);
		// The meters carry no numbers; the tooltip does (as Social's rows).
		FTextBuilder Tooltip;
		Tooltip.AppendLine(Name);
		if (Member.bLeader)
		{
			Tooltip.AppendLine(LOCTEXT("TooltipLeader", "Fellowship leader"));
		}
		if (Member.bOutOfRange)
		{
			Tooltip.AppendLine(LOCTEXT("TooltipOutOfRange", "Out of range"));
		}
		Tooltip.AppendLine(FText::Format(LOCTEXT("TooltipVitals", "Health {0} of {1}\nStamina {2} of {3}\nMana {4} of {5}"),
			FText::AsNumber(Member.CurrentHealth), FText::AsNumber(Member.MaxHealth),
			FText::AsNumber(Member.CurrentStamina), FText::AsNumber(Member.MaxStamina),
			FText::AsNumber(Member.CurrentMana), FText::AsNumber(Member.MaxMana)));
		Tooltip.AppendLine(AcShellGamepad::ForDevice(
			LOCTEXT("TooltipHint", "Click to select. Right-click for fellowship actions."),
			LOCTEXT("TooltipHintPad", "Press A to select, X for fellowship actions.")));
		Row->SetRowTooltip(Tooltip.ToText());
		Health->SetValues(Member.CurrentHealth, Member.MaxHealth);
		Stamina->SetValues(Member.CurrentStamina, Member.MaxStamina);
		Mana->SetValues(Member.CurrentMana, Member.MaxMana);
		const float Opacity = Member.bOutOfRange ? GAcFellowshipDimmedOpacity : 1.0f;
		for (UAcUiVitalMeter* Meter : {Health, Stamina, Mana})
		{
			Meter->SetRenderOpacity(Opacity);
		}
	}
}

#undef LOCTEXT_NAMESPACE
