#include "AcFindTargetWidget.h"

#include "AcFindTargetDomain.h"
#include "AcFindTargetWidgetParts.h"
#include "AcShellGamepad.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitGlyphs.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextField.h"

#include "Algo/Count.h"
#include "Blueprint/WidgetTree.h"
#include "Components/ButtonSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"
#include "Engine/Texture2D.h"

#define LOCTEXT_NAMESPACE "MattekarFindTarget"

static const FName GAcFindTargetNearbyKey(TEXT("Nearby"));
static const FName GAcFindTargetExpandAllBox(TEXT("ExpandAll"));
static const FName GAcFindTargetPlayersBox(TEXT("Players"));
static const FName GAcFindTargetMonstersBox(TEXT("Monsters"));
static const FName GAcFindTargetOtherBox(TEXT("Other"));
/** The room before each row for a group's arrow (find_target.md: the group triangle). */
static constexpr float GAcFindTargetArrowWidth = 20.0f;
/** An open group's members sit this much further in. */
static constexpr float GAcFindTargetMemberIndent = 12.0f;
static constexpr float GAcFindTargetOrderWidth = 188.0f;

// find_target.md: a filled triangle, 10 x 7, independent of the text face and Text Scale.
// The buttons share one white mask at twice the design size. Their brushes own it while in use.
static UTexture2D* NearbyGroupTriangle()
{
	static TWeakObjectPtr<UTexture2D> Cached;
	if (UTexture2D* Existing = Cached.Get())
	{
		return Existing;
	}
	constexpr int32 Width = 20;
	constexpr int32 Height = 14;
	TArray64<uint8> Pixels;
	Pixels.Init(255, Width * Height * 4);
	for (int32 Y = 0; Y < Height; ++Y)
	{
		const float HalfWidth = 0.5f * Width * (1.0f - (Y + 0.5f) / Height);
		for (int32 X = 0; X < Width; ++X)
		{
			const float Distance = FMath::Abs(X + 0.5f - 0.5f * Width);
			const float Coverage = FMath::Clamp(HalfWidth - Distance + 0.5f, 0.0f, 1.0f);
			Pixels[(Y * Width + X) * 4 + 3] = static_cast<uint8>(FMath::RoundToInt(Coverage * 255.0f));
		}
	}
	UTexture2D* Mask = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, NAME_None, Pixels);
	if (Mask)
	{
		Mask->AddressX = TA_Clamp;
		Mask->AddressY = TA_Clamp;
		Mask->UpdateResource();
		Cached = Mask;
	}
	return Mask;
}

static void SetNearbyGroupArrow(UAcUiButton& Toggle, bool bOpen)
{
	static const FName AcuiSkin(TEXT("acui"));
	if (AcUiTheme::Get().Skin == AcuiSkin)
	{
		if (!Toggle.GetLabelImage())
		{
			Toggle.SetImageLabel(NearbyGroupTriangle(), 10.0f);
			if (UImage* Image = Toggle.GetLabelImage())
			{
				Image->SetDesiredSizeOverride(FVector2D(10.0, 7.0));
				Image->SetBrushTintColor(FSlateColor(FLinearColor::FromSRGBColor(FColor(0xCA, 0xB0, 0x6D))));
				Image->SetRenderTransformPivot(FVector2D(0.5, 0.5));
				// The icon style leaves just six units in the 20-unit gutter. Center the triangle
				// at its own size and keep a full 24-unit hit target vertically.
				if (UButtonSlot* Slot = Cast<UButtonSlot>(Toggle.GetContentSlot()))
				{
					Slot->SetPadding(FMargin(-AcUiKitMetrics::IconPaddingX, 8.5f,
						-AcUiKitMetrics::IconPaddingX, 8.5f - AcUiKitMetrics::IconPaddingBottom));
				}
			}
		}
		if (UImage* Glyph = Toggle.GetLabelImage())
		{
			Glyph->SetRenderTransformAngle(bOpen ? 0.0f : -90.0f);
			return;
		}
	}
	if (Toggle.GetLabelImage())
	{
		Toggle.SetImageLabel(nullptr, 0.0f);
	}
	Toggle.SetLabel(FText::AsCultureInvariant(TEXT(">")));
	if (UTextBlock* Glyph = Toggle.GetLabelText())
	{
		Glyph->SetRenderTransformPivot(FVector2D(0.5, 0.5));
		Glyph->SetRenderTransformAngle(bOpen ? AcUiKitGlyphs::StepTurnDegrees : 0.0f);
	}
}

static const FName GAcNearbyOrderKeys[] = {TEXT("Default"), TEXT("Distance"), TEXT("Name"), TEXT("Relevance")};

static TArray<FAcUiListColumn> NearbyColumns()
{
	TArray<FAcUiListColumn> Columns;
	Columns.SetNum(3);
	Columns[0].FixedWidth = 28.0f;
	Columns[0].Kind = EAcUiCellKind::Icon;
	Columns[1].FillWeight = 1.0f;
	Columns[2].FixedWidth = 64.0f;
	Columns[2].Align = HAlign_Right;
	Columns[2].Kind = EAcUiCellKind::Number;
	return Columns;
}

static UAcUiCheckBox* MakeNearbyBox(UWidgetTree& Tree, const TCHAR* Name, const FText& Label, const FName Key)
{
	UAcUiCheckBox* Box = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), FName(Name));
	Box->SetLabel(Label);
	FAcUiPayload Payload;
	Payload.Key = Key;
	Box->SetPayload(Payload);
	return Box;
}

UWidget* UAcFindTargetWidget::BuildNearbyPage()
{
	using AcFindTargetWidgetParts::AddStacked;
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FindTargetNearbyPage"));
	UHorizontalBox* Top = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("FindTargetNearbyTop"));
	NearbyFilterField = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("FindTargetNearbyFilter"));
	NearbyFilterField->SetRole(EAcUiTextFieldRole::Search);
	NearbyFilterField->SetPlaceholder(LOCTEXT("NearbyFilterPlaceholder", "Filter by name"));
	NearbyFilterField->OnTextChanged.AddUniqueDynamic(this, &UAcFindTargetWidget::HandleNearbyFilterChanged);
	if (UHorizontalBoxSlot* FilterSlot = Top->AddChildToHorizontalBox(NearbyFilterField))
	{
		FilterSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		FilterSlot->SetVerticalAlignment(VAlign_Center);
		FilterSlot->SetPadding(FMargin(0.0f, 0.0f, AcFindTargetWidgetParts::Gap, 0.0f));
	}
	USizeBox* OrderWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("FindTargetNearbyOrderWidth"));
	OrderWidth->SetMinDesiredWidth(GAcFindTargetOrderWidth);
	NearbyOrder = Tree.ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("FindTargetNearbyOrder"));
	const FText OrderLabels[] = {LOCTEXT("SortDefault", "Sort by Default"), LOCTEXT("SortDistance", "Sort by Distance"),
		LOCTEXT("SortName", "Sort by Name"), LOCTEXT("SortRelevance", "Sort by Relevance")};
	TArray<FAcUiDropdownOption> Orders;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(GAcNearbyOrderKeys); ++Index)
	{
		Orders.Add({GAcNearbyOrderKeys[Index], OrderLabels[Index]});
	}
	NearbyOrder->SetOptions(Orders);
	NearbyOrder->SetAccessibleLabel(LOCTEXT("NearbyOrderLabel", "Sort Nearby"));
	NearbyOrder->OnDropdownKeyChanged().AddUObject(this, &UAcFindTargetWidget::HandleNearbyOrderChanged);
	OrderWidth->AddChild(NearbyOrder);
	if (UHorizontalBoxSlot* OrderSlot = Top->AddChildToHorizontalBox(OrderWidth))
	{
		OrderSlot->SetVerticalAlignment(VAlign_Center);
	}
	AddStacked(*Page, Top, 0.0f);

	UWrapBox* Boxes = Tree.ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("FindTargetNearbyBoxes"));
	Boxes->SetInnerSlotPadding(FVector2D(16.0f, AcFindTargetWidgetParts::Gap));
	ExpandAllCheck = MakeNearbyBox(Tree, TEXT("FindTargetExpandAll"), LOCTEXT("ExpandAll", "Expand All"),
		GAcFindTargetExpandAllBox);
	ExpandAllCheck->SetToolTipText(LOCTEXT("ExpandAllTooltip", "List every object on its own row, with no groups."));
	ShowPlayersCheck = MakeNearbyBox(Tree, TEXT("FindTargetShowPlayers"), LOCTEXT("ShowPlayers", "Players"),
		GAcFindTargetPlayersBox);
	ShowMonstersCheck = MakeNearbyBox(Tree, TEXT("FindTargetShowMonsters"), LOCTEXT("ShowMonsters", "Monsters"),
		GAcFindTargetMonstersBox);
	ShowOtherCheck = MakeNearbyBox(Tree, TEXT("FindTargetShowOther"), LOCTEXT("ShowOther", "Other"),
		GAcFindTargetOtherBox);
	ShowOtherCheck->SetToolTipText(LOCTEXT("ShowOtherTooltip",
		"NPCs, vendors, portals, lifestones, corpses, doors, signs and everything else."));
	for (UAcUiCheckBox* Box : {ExpandAllCheck.Get(), ShowPlayersCheck.Get(), ShowMonstersCheck.Get(), ShowOtherCheck.Get()})
	{
		Box->OnPayloadCheckChanged().AddUObject(this, &UAcFindTargetWidget::HandleNearbyBoxChecked);
		if (UWrapBoxSlot* BoxSlot = Boxes->AddChildToWrapBox(Box))
		{
			// Expand All stands apart from the three kind boxes.
			BoxSlot->SetPadding(FMargin(0.0f, 0.0f, Box == ExpandAllCheck ? 8.0f : 0.0f, 0.0f));
			BoxSlot->SetVerticalAlignment(VAlign_Center);
		}
	}
	AddStacked(*Page, Boxes, AcFindTargetWidgetParts::Gap);

	UOverlay* ListArea = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("FindTargetNearbyArea"));
	AddStacked(*Page, ListArea, AcFindTargetWidgetParts::Gap, true);
	NearbyRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("FindTargetNearbyRows"));
	NearbyRows->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
	if (UOverlaySlot* RowsSlot = ListArea->AddChildToOverlay(NearbyRows))
	{
		RowsSlot->SetHorizontalAlignment(HAlign_Fill);
		RowsSlot->SetVerticalAlignment(VAlign_Fill);
	}
	NearbyState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("FindTargetNearbyState"));
	if (UOverlaySlot* StateSlot = ListArea->AddChildToOverlay(NearbyState))
	{
		StateSlot->SetHorizontalAlignment(HAlign_Fill);
		StateSlot->SetVerticalAlignment(VAlign_Center);
	}
	return Page;
}

int32 UAcFindTargetWidget::AcquireNearbyRow(const int32 Index)
{
	while (NearbyRowPool.Num() <= Index)
	{
		const int32 RowIndex = NearbyRowPool.Num();
		UHorizontalBox* Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			FName(*FString::Printf(TEXT("FindTargetNearbyLine%d"), RowIndex)));
		USizeBox* ArrowRoom = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			FName(*FString::Printf(TEXT("FindTargetNearbyArrowRoom%d"), RowIndex)));
		ArrowRoom->SetWidthOverride(GAcFindTargetArrowWidth);
		UAcUiButton* Toggle = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(),
			FName(*FString::Printf(TEXT("FindTargetNearbyToggle%d"), RowIndex)));
		Toggle->SetRole(EAcUiButtonRole::Icon);
		// A group's row names its group (RefreshNearby); until then, and on a member's row where the arrow is
		// hidden, the glyph still says what it is for.
		Toggle->SetAccessibleLabel(LOCTEXT("NearbyGroupToggle", "Show or hide the group"));
		// The glyph takes the whole room: the button's default label padding would squeeze it out.
		Toggle->SetLabelRoom(FMargin(0.0f));
		Toggle->OnPayloadClicked().AddUObject(this, &UAcFindTargetWidget::HandleNearbyToggleClicked);
		ArrowRoom->AddChild(Toggle);
		if (UHorizontalBoxSlot* ArrowSlot = Line->AddChildToHorizontalBox(ArrowRoom))
		{
			ArrowSlot->SetVerticalAlignment(VAlign_Center);
		}
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("FindTargetNearbyRow%d"), RowIndex)));
		Row->SetColumns(NearbyColumns());
		Row->SetCellTone(2, EAcUiTone::Positive);
		Row->SetActionCursor(true);
		Row->OnPayloadClicked().AddUObject(this, &UAcFindTargetWidget::HandleNearbyRowClicked);
		Row->OnPayloadDoubleClicked().AddUObject(this, &UAcFindTargetWidget::HandleNearbyRowDoubleClicked);
		if (UHorizontalBoxSlot* RowSlot = Line->AddChildToHorizontalBox(Row))
		{
			RowSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		if (UScrollBoxSlot* LineSlot = Cast<UScrollBoxSlot>(NearbyRows->AddChild(Line)))
		{
			LineSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcFindTargetWidgetParts::RowGap));
		}
		NearbyLinePool.Add(Line);
		NearbyTogglePool.Add(Toggle);
		NearbyRowPool.Add(Row);
	}
	return Index;
}

void UAcFindTargetWidget::RefreshNearby()
{
	if (!NearbyRows)
	{
		return;
	}
	const AcFindTarget::FOptions& Options = Domain->GetOptions();
	NearbyOrder->SetSelectedKey(GAcNearbyOrderKeys[static_cast<int32>(Options.NearbyOrder)]);
	ExpandAllCheck->SetIsChecked(Options.bExpandAll);
	ShowPlayersCheck->SetIsChecked(Options.bShowPlayers);
	ShowMonstersCheck->SetIsChecked(Options.bShowMonsters);
	ShowOtherCheck->SetIsChecked(Options.bShowOther);
	ShownNearby = Domain->MakeNearbyRows(NearbyFilterText);
	for (int32 Index = 0; Index < ShownNearby.Num(); ++Index)
	{
		AcquireNearbyRow(Index);
		const AcFindTarget::FNearbyRow& Shown = ShownNearby[Index];
		FAcUiPayload Payload;
		Payload.Key = GAcFindTargetNearbyKey;
		Payload.Id = Index;
		UAcUiListRow* Row = NearbyRowPool[Index];
		Row->SetCellIcon(0, Domain->ResolveIcon(Shown.IconId));
		Row->SetCellText(1, FText::FromString(Shown.Label));
		Row->SetCellText(2, FText::FromString(AcFindTarget::FormatDistance(Shown.DistanceMeters)));
		Row->SetPayload(Payload);
		const bool bGroup = Shown.Type == AcFindTarget::ENearbyRowType::Group;
		Row->SetRowTooltip(bGroup
			? AcShellGamepad::ForDevice(
				LOCTEXT("NearbyGroupTooltip", "Select the nearest and make where it is now your destination. Double-click to show or hide the group."),
				LOCTEXT("NearbyGroupTooltipPad", "Select the nearest, make where it is now your destination, and show or hide the group."))
			: LOCTEXT("NearbyRowTooltip", "Select it and make where it is now your destination."));
		UAcUiButton* Toggle = NearbyTogglePool[Index];
		Toggle->SetPayload(Payload);
		if (bGroup)
		{
			SetNearbyGroupArrow(*Toggle, Shown.bOpen);
			Toggle->SetAccessibleLabel(Shown.bOpen
				? FText::Format(LOCTEXT("HideGroup", "Hide {0}"), FText::FromString(Shown.Label))
				: FText::Format(LOCTEXT("ShowGroup", "Show {0}"), FText::FromString(Shown.Label)));
			Toggle->SetVisibility(ESlateVisibility::Visible);
		}
		else
		{
			Toggle->SetVisibility(ESlateVisibility::Hidden);
		}
		if (UHorizontalBoxSlot* RowSlot = Cast<UHorizontalBoxSlot>(Row->Slot))
		{
			RowSlot->SetPadding(FMargin(Shown.Type == AcFindTarget::ENearbyRowType::Member ? GAcFindTargetMemberIndent
				: 0.0f, 0.0f, 0.0f, 0.0f));
		}
		NearbyLinePool[Index]->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	for (int32 Index = ShownNearby.Num(); Index < NearbyLinePool.Num(); ++Index)
	{
		NearbyLinePool[Index]->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (!ShownNearby.IsEmpty())
	{
		NearbyState->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	if (!Domain->HasNearby())
	{
		NearbyState->SetState(EAcUiStateKind::Loading, LOCTEXT("NearbyLoadingTitle", "Looking around"), FText::GetEmpty());
	}
	else if (!Options.bShowPlayers && !Options.bShowMonsters && !Options.bShowOther)
	{
		NearbyState->SetState(EAcUiStateKind::Empty, LOCTEXT("NearbyNoKindsTitle", "Nothing shown"),
			LOCTEXT("NearbyNoKindsDetail", "Tick Players, Monsters or Other to list them."));
	}
	else if (!NearbyFilterText.TrimStartAndEnd().IsEmpty())
	{
		NearbyState->SetState(EAcUiStateKind::Empty, LOCTEXT("NearbyNoMatchTitle", "No match"),
			LOCTEXT("NearbyNoMatchDetail", "Nothing nearby has that in its name."));
	}
	else
	{
		NearbyState->SetState(EAcUiStateKind::Empty, LOCTEXT("NearbyNoneTitle", "Nothing nearby"),
			FText::Format(LOCTEXT("NearbyNoneDetail", "Nothing of the kinds ticked is within {0}."),
				FText::FromString(AcFindTarget::FormatDistance(Options.DetectionRange))));
	}
	NearbyState->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
}

void UAcFindTargetWidget::SyncNearbyInFront()
{
	if (Domain)
	{
		Domain->SetNearbyInFront(bWindowOpen && ActiveTab == NearbyTab);
	}
}

void UAcFindTargetWidget::HandleNearbyFilterChanged(const FText& Text)
{
	NearbyFilterText = Text.ToString();
	if (Domain && !bRefreshing)
	{
		TGuardValue<bool> Guard(bRefreshing, true);
		RefreshNearby();
	}
}

void UAcFindTargetWidget::HandleNearbyOrderChanged(UAcUiDropdown& Dropdown, const FName Key)
{
	(void)Dropdown;
	if (bRefreshing || !Domain)
	{
		return;
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(GAcNearbyOrderKeys); ++Index)
	{
		if (Key == GAcNearbyOrderKeys[Index])
		{
			AcFindTarget::FOptions Options = Domain->GetOptions();
			Options.NearbyOrder = static_cast<AcFindTarget::ENearbyOrder>(Index);
			Domain->SetOptions(Options);
		}
	}
}

void UAcFindTargetWidget::HandleNearbyBoxChecked(UAcUiCheckBox& CheckBox, const bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	if (bRefreshing || !Domain)
	{
		return;
	}
	AcFindTarget::FOptions Options = Domain->GetOptions();
	if (Payload.Key == GAcFindTargetExpandAllBox)
	{
		Options.bExpandAll = bChecked;
	}
	else if (Payload.Key == GAcFindTargetPlayersBox)
	{
		Options.bShowPlayers = bChecked;
	}
	else if (Payload.Key == GAcFindTargetMonstersBox)
	{
		Options.bShowMonsters = bChecked;
	}
	else if (Payload.Key == GAcFindTargetOtherBox)
	{
		Options.bShowOther = bChecked;
	}
	Domain->SetOptions(Options);
}

void UAcFindTargetWidget::HandleNearbyRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	if (Domain && Payload.Key == GAcFindTargetNearbyKey && ShownNearby.IsValidIndex(static_cast<int32>(Payload.Id)))
	{
		// A group's row selects its nearest member.
		Domain->ActivateTarget(ShownNearby[static_cast<int32>(Payload.Id)].ObjectIid);
	}
}

void UAcFindTargetWidget::HandleNearbyRowDoubleClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	if (Payload.Key == GAcFindTargetNearbyKey)
	{
		ToggleNearbyRow(Payload.Id);
	}
}

void UAcFindTargetWidget::HandleNearbyToggleClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	if (Payload.Key == GAcFindTargetNearbyKey)
	{
		ToggleNearbyRow(Payload.Id);
	}
}

void UAcFindTargetWidget::ToggleNearbyRow(const int64 RowIndex)
{
	if (Domain && ShownNearby.IsValidIndex(static_cast<int32>(RowIndex)) &&
		ShownNearby[static_cast<int32>(RowIndex)].Type == AcFindTarget::ENearbyRowType::Group)
	{
		Domain->ToggleNearbyGroup(ShownNearby[static_cast<int32>(RowIndex)].GroupKey);
		Refresh();
	}
}

int32 UAcFindTargetWidget::GetShownNearbyRows() const
{
	return static_cast<int32>(Algo::CountIf(NearbyLinePool, [](const UHorizontalBox* Line)
	{
		return Line && Line->GetVisibility() != ESlateVisibility::Collapsed;
	}));
}

UAcUiListRow* UAcFindTargetWidget::GetNearbyRow(const int32 Index) const
{
	return NearbyRowPool.IsValidIndex(Index) ? NearbyRowPool[Index].Get() : nullptr;
}

UAcUiButton* UAcFindTargetWidget::GetNearbyToggle(const int32 Index) const
{
	return NearbyTogglePool.IsValidIndex(Index) ? NearbyTogglePool[Index].Get() : nullptr;
}

#undef LOCTEXT_NAMESPACE
