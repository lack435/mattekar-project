#pragma once

// The Journal window's shared pieces (AcJournalWidget.cpp, AcJournalWidgetPages.cpp).

#include "CoreMinimal.h"
#include "AcJournalPageStore.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitTypes.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"

namespace AcJournalWidgetParts
{
	/** The contract list's columns: name, status. */
	enum EContractColumn : int32 { ContractName, ContractStatus, ContractColumnCount };
	/** The page list's columns: page number, title, timer, label. */
	enum EPageColumn : int32 { PageNumberColumn, PageTitle, PageTimer, PageLabel, PageColumnCount };

	/** The space between a list and what comes before or after it, and between rows. */
	inline constexpr float ControlGap = 6.0f;
	inline constexpr float HeaderGap = 2.0f;
	inline constexpr float RowGap = 2.0f;
	/** The space around a button in a row of them. */
	inline constexpr float ButtonGap = 3.0f;
	/** The notes area's least height; it takes whatever height the page's other rows leave. */
	inline constexpr float NotesMinHeight = 96.0f;
	/** The Contracts tab's height, shared between the contract list and the selected contract's sheet. */
	inline constexpr float ContractListFill = 1.0f;
	inline constexpr float ContractSheetFill = 1.2f;
	/** A box slot that takes Share of the room its siblings leave (the Fill rule, weighted). */
	inline FSlateChildSize FillShare(float Share)
	{
		FSlateChildSize Size(ESlateSizeRule::Fill);
		Size.Value = Share;
		return Size;
	}

	/** The gap between a caption on a page and what it names. */
	inline constexpr float CaptionGap = 10.0f;
	/** The gap after each part of the timer's length (its unit), before the next part. */
	inline constexpr float TimerPartGap = 8.0f;

	inline TArray<FAcUiListColumn> ContractColumns()
	{
		TArray<FAcUiListColumn> Columns;
		Columns.SetNum(ContractColumnCount);
		// Shares, not a fixed status width: a fixed one grows with Text Scale and crowds out the name.
		Columns[ContractName].FillWeight = 3.0f;
		Columns[ContractStatus].FillWeight = 2.0f;
		return Columns;
	}

	inline TArray<FAcUiListColumn> PageColumns()
	{
		TArray<FAcUiListColumn> Columns;
		Columns.SetNum(PageColumnCount);
		Columns[PageNumberColumn].FixedWidth = 32.0f;
		Columns[PageNumberColumn].Kind = EAcUiCellKind::Number;
		Columns[PageNumberColumn].Align = HAlign_Right;
		Columns[PageTitle].FillWeight = 1.0f;
		Columns[PageTimer].FixedWidth = 104.0f;
		Columns[PageTimer].Kind = EAcUiCellKind::Number;
		Columns[PageTimer].Align = HAlign_Right;
		Columns[PageLabel].FixedWidth = 96.0f;
		return Columns;
	}

	/** A line of the window's own text, repainted by role on a theme or contrast change. */
	inline UTextBlock* MakeText(UWidgetTree& Tree, FName Name, const FText& Value,
		AcTextStyle::EAcTextRole Role = AcTextStyle::EAcTextRole::Body, bool bWrap = true)
	{
		UTextBlock* Text = Tree.ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
		Text->SetText(Value);
		Text->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
		Text->SetAutoWrapText(bWrap);
		Text->SetVisibility(ESlateVisibility::HitTestInvisible);
		AcTextStyle::RegisterText(Text, Role, AcTextStyle::EAcTextSurface::Hud);
		return Text;
	}

	/** A kit button under its tooling name (JournalNewPage and the like). */
	inline UAcUiButton* MakeButton(UWidgetTree& Tree, FName Name, const FText& Label,
		EAcUiButtonRole Role = EAcUiButtonRole::Secondary)
	{
		UAcUiButton* Button = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
		Button->SetRole(Role);
		Button->SetLabel(Label);
		return Button;
	}

	/**
	 * A glyph button (the Compact role: the paging arrows) under its tooling name, with the accessible
	 * label a glyph needs, which is also its tooltip ("First page").
	 */
	inline UAcUiButton* MakeGlyphButton(UWidgetTree& Tree, FName Name, const TCHAR* Glyph, const FText& AccessibleLabel)
	{
		UAcUiButton* Button = MakeButton(Tree, Name, FText::AsCultureInvariant(Glyph), EAcUiButtonRole::Compact);
		Button->SetAccessibleLabel(AccessibleLabel);
		return Button;
	}

	/** Add Button to Row with the gap buttons keep between them. */
	inline void AddButton(UHorizontalBox& Row, UWidget& Button)
	{
		if (UHorizontalBoxSlot* Slot = Row.AddChildToHorizontalBox(&Button))
		{
			Slot->SetPadding(FMargin(ButtonGap));
			Slot->SetVerticalAlignment(VAlign_Center);
		}
	}

	/** A time left: "3d 04h 05m 06s", or "04h 05m 06s" under a day. */
	inline FText DurationText(double Seconds)
	{
		if (!FMath::IsFinite(Seconds))
		{
			return NSLOCTEXT("MattekarJournal", "DurationUnknown", "Unknown");
		}
		const int64 Total = static_cast<int64>(FMath::CeilToDouble(FMath::Clamp(Seconds, 0.0, 315360000.0)));
		const int64 Days = Total / 86400;
		const int64 Hours = (Total % 86400) / 3600;
		const int64 Minutes = (Total % 3600) / 60;
		const int64 Remaining = Total % 60;
		return FText::AsCultureInvariant(Days > 0
			? FString::Printf(TEXT("%lldd %02lldh %02lldm %02llds"), Days, Hours, Minutes, Remaining)
			: FString::Printf(TEXT("%02lldh %02lldm %02llds"), Hours, Minutes, Remaining));
	}

	/**
	 * A page's timer in the page list and the page editor: its time left while it runs, "Finished"
	 * once that reaches nothing (until the player resets it), and nothing while it is stopped.
	 */
	inline FText PageTimerText(const FAcJournalPageValue& Page, int64 NowUtc)
	{
		if (!Page.bTimerRunning)
		{
			return FText::GetEmpty();
		}
		const int64 Remaining = FAcJournalPageStore::RemainingTimerSeconds(Page, NowUtc);
		return Remaining > 0 ? DurationText(static_cast<double>(Remaining))
			: NSLOCTEXT("MattekarJournal", "TimerFinished", "Finished");
	}
}
