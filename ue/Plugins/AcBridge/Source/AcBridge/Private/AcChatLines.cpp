#include "AcChat.h"

#include "AcBridgeLog.h"
#include "AcChatColors.h"
#include "AcChatLineText.h"
#include "AcChatDomain.h"
#include "AcChatNameHit.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTextWrap.h"

#include "Algo/Count.h"
#include "Blueprint/WidgetTree.h"
#include "Components/EditableTextBox.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "HAL/PlatformTime.h"
#include "Layout/ArrangedChildren.h"

// ADR 0046 P3-27c: Chat's log, each line in its kind's colour (retail's chat colours, the theme's
// `chat` group). The native log is a pool of up to FAcChatLog::MaxViewLines text blocks under ChatScroll,
// updated in place: a refresh sets each shown block's text and colour and collapses the rest. A skin
// that binds ChatLogText instead keeps one block of joined, uncoloured lines, and no speaker's name
// acts (P4-8: a name is found on its own line block), so none is bracketed there (#2319).

#define LOCTEXT_NAMESPACE "MattekarChat"

/** The words a log with no line shows, for the tab's filters. */
static FText AcChatEmptyLogText(TConstArrayView<FString> Filters)
{
	if (AcChatTabs::SelectsAnyChat(Filters))
	{
		return LOCTEXT("NoChat", "No chat messages yet.");
	}
	// Any kind of the combat group, chat.magic included (#2656).
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		if (FCString::Strcmp(AcChatTabs::GroupFor(Kind), AcChatTabs::CombatGroupKey) == 0 && AcChatTabs::Selects(Filters, Kind))
		{
			return LOCTEXT("NoCombat", "No combat events yet.");
		}
	}
	// A kind in no group: centre-screen messages, a plugin's floating chat window.
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		if (AcChatTabs::Selects(Filters, Kind))
		{
			return LOCTEXT("NoMessages", "No messages yet.");
		}
	}
	return AcShellGamepad::ForDevice(
		LOCTEXT("NoFilters", "This tab shows nothing. Right-click it to choose what it shows."),
		LOCTEXT("NoFiltersPad", "This tab shows nothing. Press X on it to choose what it shows."));
}

UAcChatLineText* UAcChatWidget::EnsureLogLine(int32 Index)
{
	while (LogLineBlocks.Num() <= Index)
	{
		UAcChatLineText* Block = WidgetTree->ConstructWidget<UAcChatLineText>(UAcChatLineText::StaticClass(),
			FName(*FString::Printf(TEXT("ChatLogLine%d"), LogLineBlocks.Num())));
		// The font follows Text Scale on the sans-serif chat face; the colour is the line's, painted here.
		AcTextStyle::RegisterControlFont(Block, AcTextStyle::EAcTextRole::Chat, AcTextStyle::EAcTextSurface::Hud, 12);
		Block->SetVisibility(ESlateVisibility::Collapsed);
		Block->SetAutoWrapText(true);
		// v109 carries lines up to 2 KB: an unbroken run (a long link or id list) breaks per character
		// instead of running past the log's edge.
		Block->SetWrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
		if (UVerticalBoxSlot* LineSlot = ChatLogLines->AddChildToVerticalBox(Block))
		{
			LineSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		LogLineBlocks.Add(Block);
	}
	return LogLineBlocks[Index];
}

void UAcChatWidget::RefreshText(bool bScrollToEnd)
{
	// A window with no owner (tests) shows an empty log.
	const TArray<FString> Filters = GetShownFilters();
	TArray<FAcChatLogLine> Lines = OwnerDomain != nullptr ? OwnerDomain->SelectChatLines(GetShownTabId(), Filters)
		: TArray<FAcChatLogLine>();
	// Counted again on every refresh, as a changed filter shows other lines.
	LinesBelowView = bLogFollowsEnd ? 0 : Algo::CountIf(Lines, [this](const FAcChatLogLine& Line)
	{
		return Line.Serial >= ScrolledUpSerial;
	});
	UpdateNewLinesSign();
	const FText Empty = AcChatEmptyLogText(Filters);
	if (ChatLogLines != nullptr)
	{
		// #2319: an actionable name shows in square brackets; the block's text carries them, so the wrap,
		// the measure and the hit test all see the same characters.
		for (FAcChatLogLine& Line : Lines)
		{
			Line = Line.WithBracketedSpeaker();
		}
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			UTextBlock* Block = EnsureLogLine(Index);
			Block->SetText(FText::FromString(Lines[Index].Line));
			Block->SetVisibility(ESlateVisibility::HitTestInvisible);
			TArray<TPair<int32, int32>> LinkRanges;
			for (const FAcChatLink& Link : Lines[Index].Links)
			{
				LinkRanges.Emplace(Link.Start, Link.Start + Link.Length);
			}
			LogLineBlocks[Index]->SetLinkRanges(MoveTemp(LinkRanges));
			LogLineBlocks[Index]->SetTimestampLength(Lines[Index].TimestampLength);
		}
		ShownLines = Lines;
		// #2475 S3: a new line wraps in the log's column from its first paint, not at its pooled block's last width
		// (or none) a frame late. Before the log is first measured, the next paint's pass seeds it.
		if (LogColumnWidth < 1.0f)
		{
			RequestLayoutSettle();
		}
		GiveLogLinesColumnWidth();
		for (int32 Index = Lines.Num(); Index < LogLineBlocks.Num(); ++Index)
		{
			LogLineBlocks[Index]->SetVisibility(ESlateVisibility::Collapsed);
		}
		if (ChatLogEmpty != nullptr)
		{
			ChatLogEmpty->SetText(Empty);
			ChatLogEmpty->SetVisibility(Lines.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		}
		PaintLogLines();
		// A refresh can move the lines under a selection, or take its lines away (AcChatSelection.cpp).
		ApplyLogSelection();
	}
	else if (ChatLogText != nullptr)
	{
		TArray<FString> Text;
		for (const FAcChatLogLine& Line : Lines)
		{
			Text.Add(Line.Line);
		}
		ChatLogText->SetText(Lines.IsEmpty() ? Empty : FText::FromString(FString::Join(Text, TEXT("\n"))));
	}
	if (bScrollToEnd && ChatScroll != nullptr)
	{
		SetLogFollowsEnd(true);
		ChatScroll->ScrollToEnd();
	}
}

void UAcChatWidget::FollowLogEnd()
{
	if (bLogFollowsEnd && ChatScroll != nullptr && ChatScroll->GetScrollOffset() < ChatScroll->GetScrollOffsetOfEnd())
	{
		ChatScroll->ScrollToEnd();
	}
}

void UAcChatWidget::HandleLogScrolled(float CurrentOffset)
{
	SetLogFollowsEnd(ChatScroll == nullptr || CurrentOffset >= ChatScroll->GetScrollOffsetOfEnd() - 2.0f);
}

void UAcChatWidget::SetLogFollowsEnd(bool bFollows)
{
	if (bFollows == bLogFollowsEnd)
	{
		return;
	}
	// Lines that seem to come late, all at once, may have come while the log was scrolled up.
	bLogFollowsEnd = bFollows;
	const double Now = FPlatformTime::Seconds();
	if (bFollows)
	{
		UE_LOG(LogAcUi, Log, TEXT("Chat shows its newest line again after %.1f s: %d lines came meanwhile"), Now - ScrolledUpSeconds,
			LinesBelowView);
	}
	else
	{
		LinesBelowView = 0;
		ScrolledUpSerial = OwnerDomain != nullptr ? OwnerDomain->GetChatLog().GetNextSerial() : 0;
		ScrolledUpSeconds = Now;
		UE_LOG(LogAcUi, Log, TEXT("Chat scrolled up: new lines stay below the view"));
	}
	UpdateNewLinesSign();
}

void UAcChatWidget::UpdateNewLinesSign()
{
	if (NewLinesSign == nullptr)
	{
		return;
	}
	const bool bShows = !bLogFollowsEnd && LinesBelowView > 0;
	if (bShows)
	{
		NewLinesSign->SetLabel(FText::Format(LOCTEXT("NewLines", "{0} New {0}|plural(one=Line,other=Lines)"), LinesBelowView));
	}
	NewLinesSign->SetVisibility(bShows ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
}

void UAcChatWidget::HandleNewLinesClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	RefreshText(true);
}

bool UAcChatWidget::IsNewestLineInView(const FAcChatLogLine& Line) const
{
	if (RetailWindow.IsValid())
	{
		return true;
	}
	return IsInViewport() && IsVisible() && (!IsElementHidden() || IsElementRevealed()) && bLogFollowsEnd &&
		Line.ShowsIn(GetShownTabId(), GetShownFilters());
}

bool UAcChatWidget::NativeSettleMeasure()
{
	// The scroll box is the size watched (a resize runs a pass); the lines' box grows with every line, so it is found
	// under the scroll box rather than watched itself.
	FGeometry Scroll;
	FGeometry Lines;
	const TSharedPtr<SWidget> ScrollSlate = ChatScroll ? ChatScroll->GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> LinesSlate = ChatLogLines ? ChatLogLines->GetCachedWidget() : nullptr;
	if (!ScrollSlate.IsValid() || !LinesSlate.IsValid() || !FindSettleGeometry(*ChatScroll, Scroll) ||
		!AcUiTextWrap::FindArrangedGeometry(*ScrollSlate, Scroll, *LinesSlate, Lines))
	{
		return false;
	}
	LogColumnWidth = static_cast<float>(Lines.GetLocalSize().X);
	bool bChanged = GiveLogLinesColumnWidth();
	if (TalkFocusWidth && ChatEntry->IsVisible() && !RetailWindow)
	{
		// The input row shares the scroll box's width. Leave the entry most of it, even with a long tell target.
		const float Maximum = FMath::Min(MaximumTalkFocusWidth, static_cast<float>(Scroll.GetLocalSize().X) * 0.42f);
		if (!FMath::IsNearlyEqual(Maximum, TalkFocusWidth->GetMaxDesiredWidth()))
		{
			TalkFocusWidth->SetMaxDesiredWidth(Maximum);
			bChanged = true;
		}
	}
	return bChanged;
}

bool UAcChatWidget::GiveLogLinesColumnWidth()
{
	if (!IsLayoutSettleEnabled() && LogColumnWidth >= 1.0f)
	{
		// ac.UiLayoutSettle 0: no pass measures the column any more (a resize would leave a stale width), so the
		// lines go back to plain AutoWrapText, as the engine leaves them.
		LogColumnWidth = 0.0f;
		for (const TObjectPtr<UAcChatLineText>& Block : LogLineBlocks)
		{
			Block->SetWrapTextAt(0.0f);
		}
		return true;
	}
	if (LogColumnWidth < 1.0f)
	{
		return false;
	}
	bool bChanged = false;
	for (int32 Index = 0; Index < GetShownLineCount(); ++Index)
	{
		UTextBlock& Block = *LogLineBlocks[Index];
		const float Before = Block.GetWrapTextAt();
		AcUiTextWrap::SetKnownWrapWidth(Block, LogColumnWidth);
		bChanged |= Block.GetWrapTextAt() != Before;
	}
	return bChanged;
}

void UAcChatWidget::PaintLogLines()
{
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	for (int32 Index = 0; Index < ShownLines.Num() && Index < LogLineBlocks.Num(); ++Index)
	{
		// The player's colour for the kind (Chat Settings) first, else the kind's theme token;
		// mod local lines carry an explicit semantic colour token so they read apart from server/player lines.
		const FAcChatLogLine& Style = ShownLines[Index];
		const FLinearColor Color = Style.ColorToken.IsSet()
			? Theme->Get(*Style.ColorToken, bHighContrast)
			: (OwnerDomain != nullptr
				? OwnerDomain->GetLineColor(Style.ColorKind.Get(Style.Kind), Style.ChatType, bHighContrast)
				: Theme->Get(AcChatColors::TokenFor(Style.ColorKind.Get(Style.Kind), Style.ChatType), bHighContrast));
		LogLineBlocks[Index]->SetColorAndOpacity(FSlateColor(Color));
	}
}

int32 UAcChatWidget::GetShownLineCount() const
{
	if (ChatLogLines == nullptr)
	{
		return 0;
	}
	return FMath::Min(ShownLines.Num(), LogLineBlocks.Num());
}

bool UAcChatWidget::GetShownLine(int32 Index, FString& OutText, FLinearColor& OutColor) const
{
	if (Index < 0 || Index >= GetShownLineCount())
	{
		return false;
	}
	const UTextBlock* Block = LogLineBlocks[Index];
	OutText = Block->GetText().ToString();
	OutColor = Block->GetColorAndOpacity().GetSpecifiedColor();
	return true;
}

FString UAcChatWidget::GetShownLogText() const
{
	if (ChatLogLines == nullptr)
	{
		return ChatLogText != nullptr ? ChatLogText->GetText().ToString() : FString();
	}
	const int32 Count = GetShownLineCount();
	if (Count == 0)
	{
		return ChatLogEmpty != nullptr ? ChatLogEmpty->GetText().ToString() : FString();
	}
	return GetCopyableLogText();
}

FString UAcChatWidget::GetCopyableLogText() const
{
	TArray<FString> Text;
	if (ChatLogLines != nullptr)
	{
		for (int32 Index = 0; Index < GetShownLineCount(); ++Index)
		{
			Text.Add(LogLineBlocks[Index]->GetText().ToString());
		}
	}
	else if (ChatLogText != nullptr && OwnerDomain != nullptr)
	{
		// A skin's one block shows its empty state in the same block, so its lines come from the log (as RefreshText's).
		for (const FAcChatLogLine& Line : OwnerDomain->SelectChatLines(GetShownTabId(), GetShownFilters()))
		{
			Text.Add(Line.Line);
		}
	}
	return FString::Join(Text, TEXT("\n"));
}

//~ A speaker's name (ADR 0046 P4-8)

bool UAcChatWidget::MeasureSpeaker(int32 Index, float LineWidth, AcChatNameHit::FExtent& OutExtent) const
{
	if (Index < 0 || Index >= GetShownLineCount() || !ShownLines[Index].HasSpeaker())
	{
		return false;
	}
	// Measured in the block's font now, so a Text Scale change or presentation refresh is always in it.
	const FAcChatLogLine& Line = ShownLines[Index];
	const UTextBlock* Block = LogLineBlocks[Index];
	return AcChatNameHit::MeasureName(Block->GetText().ToString(), Line.SpeakerStart, Line.SpeakerLength,
		Block->GetFont(), LineWidth, OutExtent);
}

bool UAcChatWidget::GetLineGeometry(int32 Index, FGeometry& OutGeometry) const
{
	// A line the scroll box culls keeps the geometry it was last painted at (it may lie over a line now
	// shown there), so each line's place is arranged afresh from the log's own (painted) geometry.
	const TSharedPtr<SWidget> Lines = ChatLogLines != nullptr ? ChatLogLines->GetCachedWidget() : nullptr;
	const TSharedPtr<SWidget> Line = Index >= 0 && Index < GetShownLineCount() ? LogLineBlocks[Index]->GetCachedWidget() : nullptr;
	if (!Lines.IsValid() || !Line.IsValid())
	{
		return false;
	}
	FArrangedChildren Arranged(EVisibility::All);
	Lines->ArrangeChildren(ChatLogLines->GetCachedGeometry(), Arranged);
	for (int32 Child = 0; Child < Arranged.Num(); ++Child)
	{
		if (Arranged[Child].Widget == Line)
		{
			OutGeometry = Arranged[Child].Geometry;
			return true;
		}
	}
	return false;
}

int32 UAcChatWidget::FindLineGeometryAt(const FVector2D& ScreenPosition, FGeometry& OutGeometry) const
{
	const TSharedPtr<SWidget> Lines = ChatLogLines != nullptr ? ChatLogLines->GetCachedWidget() : nullptr;
	if (!Lines.IsValid() || !IsPointOnLog(ScreenPosition))
	{
		return INDEX_NONE;
	}
	// One arrangement of the log for the whole test (GetLineGeometry's rule: a culled line's cached
	// geometry is stale), then the shown line under the point.
	FArrangedChildren Arranged(EVisibility::All);
	Lines->ArrangeChildren(ChatLogLines->GetCachedGeometry(), Arranged);
	for (int32 Child = 0; Child < Arranged.Num(); ++Child)
	{
		const FGeometry& Geometry = Arranged[Child].Geometry;
		if (!Geometry.IsUnderLocation(ScreenPosition))
		{
			continue;
		}
		const SWidget* Hit = &Arranged[Child].Widget.Get();
		const int32 Index = LogLineBlocks.IndexOfByPredicate([Hit](const TObjectPtr<UAcChatLineText>& Block)
		{
			return Block->GetCachedWidget().Get() == Hit;
		});
		if (Index == INDEX_NONE || Index >= GetShownLineCount())
		{
			return INDEX_NONE;
		}
		OutGeometry = Geometry;
		return Index;
	}
	return INDEX_NONE;
}

int32 UAcChatWidget::FindLineAt(const FVector2D& ScreenPosition) const
{
	FGeometry Geometry;
	return FindLineGeometryAt(ScreenPosition, Geometry);
}

int32 UAcChatWidget::FindLinkAt(const FVector2D& ScreenPosition, int32& OutLink) const
{
	OutLink = INDEX_NONE;
	FGeometry Geometry;
	const int32 Index = FindLineGeometryAt(ScreenPosition, Geometry);
	if (Index == INDEX_NONE || !LogLineBlocks.IsValidIndex(Index) || ShownLines[Index].Links.IsEmpty())
	{
		return INDEX_NONE;
	}
	OutLink = LogLineBlocks[Index]->FindLinkAt(Geometry, ScreenPosition);
	return OutLink != INDEX_NONE && ShownLines[Index].Links.IsValidIndex(OutLink) ? Index : INDEX_NONE;
}

int32 UAcChatWidget::FindSpeakerAt(const FVector2D& ScreenPosition) const
{
	FGeometry Geometry;
	const int32 Index = FindLineGeometryAt(ScreenPosition, Geometry);
	AcChatNameHit::FExtent Extent;
	const bool bOnName = Index != INDEX_NONE &&
		MeasureSpeaker(Index, static_cast<float>(Geometry.GetLocalSize().X), Extent) &&
		AcChatNameHit::IsOnName(FVector2D(Geometry.AbsoluteToLocal(ScreenPosition)), Extent.Left, Extent.Right,
			Extent.FirstLineHeight);
	return bOnName ? Index : INDEX_NONE;
}

UWidget* UAcChatWidget::FindLogLine(const FString& WidgetName) const
{
	const int32 Count = GetShownLineCount();
	if (WidgetName == TEXT("ChatLogLineLast"))
	{
		return Count > 0 ? LogLineBlocks[Count - 1].Get() : nullptr;
	}
	for (const TObjectPtr<UAcChatLineText>& Block : LogLineBlocks)
	{
		if (Block->GetName() == WidgetName)
		{
			return Block;
		}
	}
	return nullptr;
}

bool UAcChatWidget::GetLinkPressPoint(const UWidget& Line, FVector2D& OutPoint) const
{
	const int32 Index = LogLineBlocks.IndexOfByPredicate([&Line](const TObjectPtr<UAcChatLineText>& Block) { return Block == &Line; });
	FGeometry Geometry;
	TArray<FSlateRect> Rects;
	if (Index == INDEX_NONE || !GetLineGeometry(Index, Geometry))
	{
		return false;
	}
	// The first row of the first link: its centre.
	LogLineBlocks[Index]->GetLinkRects(Geometry, Rects);
	if (Rects.IsEmpty())
	{
		return false;
	}
	OutPoint = FVector2D(Geometry.LocalToAbsolute(FVector2D(Rects[0].GetCenter())));
	return true;
}

bool UAcChatWidget::GetSpeakerPressPoint(const UWidget& Line, FVector2D& OutPoint) const
{
	const int32 Index = LogLineBlocks.IndexOfByPredicate([&Line](const TObjectPtr<UAcChatLineText>& Block) { return Block == &Line; });
	AcChatNameHit::FExtent Extent;
	FGeometry Geometry;
	if (Index == INDEX_NONE || !GetLineGeometry(Index, Geometry) ||
		!MeasureSpeaker(Index, static_cast<float>(Geometry.GetLocalSize().X), Extent))
	{
		return false;
	}
	OutPoint = FVector2D(Geometry.LocalToAbsolute(
		FVector2D((Extent.Left + Extent.Right) * 0.5f, Extent.FirstLineHeight * 0.5f)));
	return FindSpeakerAt(OutPoint) == Index;
}

#undef LOCTEXT_NAMESPACE
