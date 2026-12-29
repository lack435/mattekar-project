#include "Kit/AcUiLevelColumn.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Styling/SlateBrush.h"

static constexpr float LevelButtonWidth = 40.0f;
static constexpr float LevelButtonHeight = 28.0f;
static constexpr float LevelButtonGap = 4.0f;
/** One size for every number, the lit one too: two digits of it stay clear of ACUI's round gem. */
static constexpr int32 LevelNumberSize = 14;
/** The "you are here" dot beside the player's level. */
static constexpr float LevelMarkSize = 7.0f;

UAcUiLevelColumn::UAcUiLevelColumn(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// This widget and its scroll box are one Slate widget, and this one's clipping is the one that is set on it.
	SetClipping(EWidgetClipping::ClipToBounds);
}

void UAcUiLevelColumn::EnsureList()
{
	if (List == nullptr)
	{
		// A deep dungeon has more levels than the window has room for (#10148).
		Scroll = NewObject<UScrollBox>(this, TEXT("LevelScroll"));
		Scroll->SetIsFocusable(false);
		Scroll->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);
		List = NewObject<UVerticalBox>(this, TEXT("LevelList"));
		Scroll->AddChild(List);
	}
}

void UAcUiLevelColumn::SetLevels(int32 Count, int32 Selected, int32 Marked)
{
	const int32 NewCount = FMath::Max(Count, 0);
	const int32 NewSelected = Selected >= 0 && Selected < NewCount ? Selected : INDEX_NONE;
	const int32 NewMarked = Marked >= 0 && Marked < NewCount ? Marked : INDEX_NONE;
	if (NewCount == LevelCount && NewSelected == SelectedLevel && NewMarked == MarkedLevel && List != nullptr)
	{
		return; // called every refresh: an unchanged column costs nothing
	}
	const bool bShowsAnother = NewCount != LevelCount || NewSelected != SelectedLevel;
	LevelCount = NewCount;
	SelectedLevel = NewSelected;
	MarkedLevel = NewMarked;
	Refresh();
	if (bShowsAnother)
	{
		BringSelectedIntoView(); // not on every change: the player may have scrolled to look at the others
	}
}

void UAcUiLevelColumn::BringSelectedIntoView()
{
	if (Rows.IsValidIndex(SelectedLevel))
	{
		// With the level beside it, where there is one.
		Scroll->ScrollWidgetIntoView(Rows[SelectedLevel], false, EDescendantScrollDestination::IntoView,
			LevelButtonHeight + LevelButtonGap);
	}
}

void UAcUiLevelColumn::SetMarkerLevels(const TSet<int32>& Levels)
{
	if (Levels.Num() == MarkerLevels.Num() && Levels.Includes(MarkerLevels))
	{
		return;
	}
	MarkerLevels = Levels;
	Refresh();
}

void UAcUiLevelColumn::Refresh()
{
	EnsureList();
	List->ClearChildren();
	for (int32 Index = 0; Index < LevelCount; ++Index)
	{
		if (!Buttons.IsValidIndex(Index))
		{
			UHorizontalBox* Row = NewObject<UHorizontalBox>(this, *FString::Printf(TEXT("LevelRow%d"), Index));
			USizeBox* MarkSize = NewObject<USizeBox>(Row, *FString::Printf(TEXT("LevelMarkSize%d"), Index));
			MarkSize->SetWidthOverride(LevelMarkSize);
			MarkSize->SetHeightOverride(LevelMarkSize);
			UBorder* Mark = NewObject<UBorder>(MarkSize, *FString::Printf(TEXT("LevelMark%d"), Index));
			Mark->SetPadding(FMargin(0.0f));
			FSlateBrush Dot;
			Dot.DrawAs = ESlateBrushDrawType::RoundedBox;
			Dot.OutlineSettings.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;
			Mark->SetBrush(Dot);
			MarkSize->SetContent(Mark);
			UAcUiButton* Button = NewObject<UAcUiButton>(this, *FString::Printf(TEXT("Level%d"), Index));
			Button->SetLabelSize(LevelNumberSize);
			Button->OnPayloadClicked().AddUObject(this, &UAcUiLevelColumn::HandleLevelClicked);
			if (UHorizontalBoxSlot* MarkSlot = Row->AddChildToHorizontalBox(MarkSize))
			{
				MarkSlot->SetVerticalAlignment(VAlign_Center);
				MarkSlot->SetPadding(FMargin(0.0f, 0.0f, 4.0f, 0.0f));
			}
			USizeBox* ButtonWidth = NewObject<USizeBox>(Row, *FString::Printf(TEXT("LevelWidth%d"), Index));
			ButtonWidth->SetWidthOverride(LevelButtonWidth);
			ButtonWidth->SetHeightOverride(LevelButtonHeight);
			ButtonWidth->SetContent(Button);
			Row->AddChildToHorizontalBox(ButtonWidth);
			USizeBox* MarkerSize = NewObject<USizeBox>(Row, *FString::Printf(TEXT("LevelMarkerSize%d"), Index));
			MarkerSize->SetWidthOverride(LevelMarkSize);
			MarkerSize->SetHeightOverride(LevelMarkSize);
			UBorder* MarkerDot = NewObject<UBorder>(MarkerSize, *FString::Printf(TEXT("LevelMarkers%d"), Index));
			MarkerDot->SetPadding(FMargin(0.0f));
			MarkerDot->SetBrush(Dot);
			MarkerSize->SetContent(MarkerDot);
			if (UHorizontalBoxSlot* MarkerSlot = Row->AddChildToHorizontalBox(MarkerSize))
			{
				MarkerSlot->SetVerticalAlignment(VAlign_Center);
				MarkerSlot->SetPadding(FMargin(4.0f, 0.0f, 0.0f, 0.0f));
			}
			Rows.Add(Row);
			Marks.Add(Mark);
			Buttons.Add(Button);
			MarkerDots.Add(MarkerDot);
		}
		UAcUiButton* Button = Buttons[Index];
		const bool bMarked = Index == MarkedLevel;
		Button->SetLabel(FText::AsNumber(Index + 1));
		// The level shown is the kit's lit plate (an accent plate in a horn edge, as the menu bar's open panels);
		// the others are quiet numbers, plated only under the pointer, so the lit one stands out at a glance.
		const bool bSelected = Index == SelectedLevel;
		Button->SetRole(bSelected ? EAcUiButtonRole::Compact : EAcUiButtonRole::Ghost);
		Button->SetToggled(bSelected);
		// A quiet number gets the lit one's room, or a word button's wider padding would shrink it.
		Button->SetLabelRoom(bSelected ? FMargin(0.0f)
			: FMargin(AcUiKitMetrics::CompactPaddingX - AcUiKitMetrics::ButtonPaddingX, -AcUiKitMetrics::ButtonPaddingY));
		FAcUiPayload Payload;
		Payload.Aux = Index;
		Button->SetPayload(Payload);
		FText Accessible = bMarked
			? FText::Format(NSLOCTEXT("MattekarKit", "LevelColumnMarked", "Level {0} of {1}, where you are"),
				FText::AsNumber(Index + 1), FText::AsNumber(LevelCount))
			: FText::Format(NSLOCTEXT("MattekarKit", "LevelColumnLevel", "Level {0} of {1}"),
				FText::AsNumber(Index + 1), FText::AsNumber(LevelCount));
		if (MarkerLevels.Contains(Index))
		{
			Accessible = FText::Format(NSLOCTEXT("MattekarKit", "LevelColumnMarkers", "{0}, with your markers"), Accessible);
		}
		Button->SetAccessibleLabel(Accessible);
		if (UVerticalBoxSlot* RowSlot = List->AddChildToVerticalBox(Rows[Index]))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, LevelButtonGap));
		}
	}
	ApplyTheme();
}

void UAcUiLevelColumn::ApplyTheme()
{
	AcUiKitStyle::ApplyScrollBar(*Scroll, AcUiPresentation::IsHighContrast());
	for (int32 Index = 0; Index < Marks.Num(); ++Index)
	{
		if (UBorder* Mark = Marks[Index])
		{
			// Where the player is: a red dot, the colour of the Map's player arrow family (color.negative on the dark chrome).
			Mark->SetBrushColor(Index == MarkedLevel ? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Negative, 1.0f)
				: FLinearColor::Transparent);
		}
	}
	for (int32 Index = 0; Index < MarkerDots.Num(); ++Index)
	{
		if (UBorder* MarkerDot = MarkerDots[Index])
		{
			// A level holding the player's markers: a gold dot after its number, the theme's accent.
			MarkerDot->SetBrushColor(MarkerLevels.Contains(Index) ? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 1.0f)
				: FLinearColor::Transparent);
		}
	}
}

void UAcUiLevelColumn::HandleLevelClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	if (Payload.Aux >= 0 && Payload.Aux < LevelCount)
	{
		LevelChosen.Broadcast(Payload.Aux);
	}
}

UAcUiButton* UAcUiLevelColumn::GetLevelButton(int32 Index) const
{
	return Index >= 0 && Index < LevelCount && Buttons.IsValidIndex(Index) ? Buttons[Index].Get() : nullptr;
}

void UAcUiLevelColumn::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	for (int32 Index = 0; Index < LevelCount && Buttons.IsValidIndex(Index); ++Index)
	{
		if (UAcUiButton* Button = Buttons[Index])
		{
			Visitor(*Button);
		}
	}
}

TSharedRef<SWidget> UAcUiLevelColumn::RebuildWidget()
{
	EnsureList();
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// High Contrast and a theme reload repaint the marks (the buttons repaint themselves).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { ApplyTheme(); });
	}
	ApplyTheme();
	const TSharedRef<SWidget> Built = Scroll->TakeWidget();
	BringSelectedIntoView();
	return Built;
}

void UAcUiLevelColumn::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	if (UWidget* ScrollWidget = Scroll.Get())
	{
		ScrollWidget->ReleaseSlateResources(bReleaseChildren); // public on UWidget, protected on panels
	}
	if (PresentationRefreshHandle.IsValid())
	{
		AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		PresentationRefreshHandle.Reset();
	}
}

#if WITH_EDITOR
const FText UAcUiLevelColumn::GetPaletteCategory()
{
	return NSLOCTEXT("MattekarKit", "PaletteCategory", "Mattekar");
}
#endif
