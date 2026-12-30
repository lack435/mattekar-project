#include "AcChat.h"

#include "AcChatDomain.h"
#include "AcChatLineText.h"
#include "AcChatRetailSurface.h"

#include "Components/ScrollBox.h"
#include "Components/VerticalBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/ArrangedChildren.h"

// ADR 0046 P3-27c: a selection in Chat's log. A left press on the log (the HUD layout locked) may become a
// drag; once it moves past Slate's drag distance it selects from the pressed character to the one under the
// pointer, across lines, and the log scrolls while the pointer is past its top or bottom. Its ends are kept by
// line serial, so new lines, a scroll or the oldest lines going leave it on its text; a line of it leaving the
// view ends it. One window holds a selection at a time (the chat domain clears the others), and Ctrl+C or a
// menu's Copy selection copies it.

/** How fast a drag past the log's top or bottom scrolls it: units a second per unit past the edge, and its bounds. */
static constexpr float GAcChatSelectScrollPerUnit = 12.0f;
static constexpr float GAcChatSelectScrollMin = 120.0f;
static constexpr float GAcChatSelectScrollMax = 1800.0f;

int32 UAcChatWidget::FindShownLineBySerial(uint64 Serial) const
{
	if (Serial == 0)
	{
		return INDEX_NONE;
	}
	const int32 Count = GetShownLineCount();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (ShownLines[Index].Serial == Serial)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool UAcChatWidget::FindLogTextPointAt(const FVector2D& ScreenPosition, FLogTextPoint& OutPoint) const
{
	const int32 Count = GetShownLineCount();
	const TSharedPtr<SWidget> Lines = ChatLogLines ? ChatLogLines->GetCachedWidget() : nullptr;
	if (Count == 0 || !Lines.IsValid())
	{
		return false;
	}
	// One arrangement of the log (GetLineGeometry's rule), each shown line's place found in it.
	FArrangedChildren Arranged(EVisibility::All);
	Lines->ArrangeChildren(ChatLogLines->GetCachedGeometry(), Arranged);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const SWidget* Block = LogLineBlocks[Index]->GetCachedWidget().Get();
		const FArrangedWidget* Placed = Block != nullptr ? Arranged.GetInternalArray().FindByPredicate(
			[Block](const FArrangedWidget& Child) { return &Child.Widget.Get() == Block; }) : nullptr;
		if (!Placed)
		{
			continue;
		}
		const FGeometry& Geometry = Placed->Geometry;
		const double Top = Geometry.GetAbsolutePosition().Y;
		const double Bottom = Top + Geometry.GetAbsoluteSize().Y;
		if (ScreenPosition.Y >= Bottom && Index < Count - 1)
		{
			continue;
		}
		OutPoint.Serial = ShownLines[Index].Serial;
		if (ScreenPosition.Y < Top)
		{
			OutPoint.Offset = 0;
		}
		else if (ScreenPosition.Y >= Bottom)
		{
			OutPoint.Offset = LogLineBlocks[Index]->GetText().ToString().Len();
		}
		else
		{
			OutPoint.Offset = LogLineBlocks[Index]->FindCharacterAt(Geometry, ScreenPosition);
		}
		return true;
	}
	return false;
}

bool UAcChatWidget::GetOrderedLogSelection(int32& OutFirstLine, int32& OutFirstOffset, int32& OutLastLine,
	int32& OutLastOffset) const
{
	if (!bHasLogSelection)
	{
		return false;
	}
	const int32 AnchorLine = FindShownLineBySerial(SelectionAnchor.Serial);
	const int32 FocusLine = FindShownLineBySerial(SelectionFocus.Serial);
	if (AnchorLine == INDEX_NONE || FocusLine == INDEX_NONE)
	{
		return false;
	}
	const bool bAnchorFirst = AnchorLine < FocusLine || (AnchorLine == FocusLine && SelectionAnchor.Offset <= SelectionFocus.Offset);
	OutFirstLine = bAnchorFirst ? AnchorLine : FocusLine;
	OutFirstOffset = bAnchorFirst ? SelectionAnchor.Offset : SelectionFocus.Offset;
	OutLastLine = bAnchorFirst ? FocusLine : AnchorLine;
	OutLastOffset = bAnchorFirst ? SelectionFocus.Offset : SelectionAnchor.Offset;
	return OutFirstLine != OutLastLine || OutFirstOffset != OutLastOffset;
}

void UAcChatWidget::ApplyLogSelection()
{
	int32 FirstLine = 0;
	int32 FirstOffset = 0;
	int32 LastLine = 0;
	int32 LastOffset = 0;
	const bool bShown = GetOrderedLogSelection(FirstLine, FirstOffset, LastLine, LastOffset);
	if (!bShown && !bLogSelecting)
	{
		// Its lines left the view (or it was a point): it ends.
		bHasLogSelection = false;
	}
	for (int32 Index = 0; Index < LogLineBlocks.Num(); ++Index)
	{
		UAcChatLineText& Block = *LogLineBlocks[Index];
		if (!bShown || Index < FirstLine || Index > LastLine || Index >= GetShownLineCount())
		{
			Block.SetSelectionRange(0, 0);
			continue;
		}
		const int32 Begin = Index == FirstLine ? FirstOffset : 0;
		const int32 End = Index == LastLine ? LastOffset : MAX_int32;
		// A line before the last holds its break in the selection (the copy joins the lines with it).
		Block.SetSelectionRange(Begin, End, Index < LastLine);
	}
}

bool UAcChatWidget::HasLogSelection() const
{
	if (RetailWindow)
	{
		return !GetLogSelectionText().IsEmpty();
	}
	int32 FirstLine = 0;
	int32 FirstOffset = 0;
	int32 LastLine = 0;
	int32 LastOffset = 0;
	return GetOrderedLogSelection(FirstLine, FirstOffset, LastLine, LastOffset);
}

FString UAcChatWidget::GetLogSelectionText() const
{
	if (RetailWindow && RetailSurface)
	{
		FString Text = RetailSurface->GetLogSelectionText();
		for (const UAcChatRetailSurface* Floating : RetailFloatingSurfaces)
		{
			if (!Text.IsEmpty())
			{
				break;
			}
			if (Floating)
			{
				Text = Floating->GetLogSelectionText();
			}
		}
		return Text;
	}
	int32 FirstLine = 0;
	int32 FirstOffset = 0;
	int32 LastLine = 0;
	int32 LastOffset = 0;
	if (!GetOrderedLogSelection(FirstLine, FirstOffset, LastLine, LastOffset))
	{
		return FString();
	}
	TArray<FString> Parts;
	for (int32 Index = FirstLine; Index <= LastLine; ++Index)
	{
		const FString Text = LogLineBlocks[Index]->GetText().ToString();
		const int32 Begin = Index == FirstLine ? FMath::Clamp(FirstOffset, 0, Text.Len()) : 0;
		const int32 End = Index == LastLine ? FMath::Clamp(LastOffset, Begin, Text.Len()) : Text.Len();
		Parts.Add(Text.Mid(Begin, End - Begin));
	}
	return FString::Join(Parts, TEXT("\n"));
}

void UAcChatWidget::ClearLogSelection()
{
	if (RetailWindow && RetailSurface)
	{
		RetailSurface->ClearLogSelection();
		for (UAcChatRetailSurface* Floating : RetailFloatingSurfaces)
		{
			if (Floating)
			{
				Floating->ClearLogSelection();
			}
		}
	}
	ClearRemasteredLogSelection();
}

void UAcChatWidget::ClearRemasteredLogSelection()
{
	bLogSelectPressed = false;
	bLogSelecting = false;
	if (bHasLogSelection)
	{
		bHasLogSelection = false;
		ApplyLogSelection();
	}
}

bool UAcChatWidget::CopyLogSelection() const
{
	const FString Text = GetLogSelectionText();
	if (Text.IsEmpty())
	{
		return false;
	}
	CopyToClipboard(Text);
	return true;
}

bool UAcChatWidget::GetLogSelectPressPoint(const UWidget& Line, FVector2D& OutPoint) const
{
	const int32 Index = LogLineBlocks.IndexOfByPredicate([&Line](const TObjectPtr<UAcChatLineText>& Block) { return Block == &Line; });
	FGeometry Geometry;
	if (Index == INDEX_NONE || !GetLineGeometry(Index, Geometry))
	{
		return false;
	}
	// Just inside its first character, on its first row; a line scrolled out of view has no press.
	OutPoint = FVector2D(Geometry.LocalToAbsolute(FVector2D(1.0, 4.0)));
	return IsPointOnLog(OutPoint);
}

void UAcChatWidget::BeginLogSelectionPress(const FVector2D& ScreenPosition)
{
	ClearLogSelection();
	FLogTextPoint Point;
	if (!FindLogTextPointAt(ScreenPosition, Point))
	{
		return;
	}
	bLogSelectPressed = true;
	LogSelectPressPoint = ScreenPosition;
	LogSelectPointer = ScreenPosition;
	SelectionAnchor = Point;
	SelectionFocus = Point;
}

void UAcChatWidget::UpdateLogSelectionDrag(const FVector2D& ScreenPosition)
{
	if (!bLogSelectPressed)
	{
		return;
	}
	LogSelectPointer = ScreenPosition;
	if (!bLogSelecting)
	{
		const float DragDistance = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetDragTriggerDistance() : 5.0f;
		if (FVector2D::Distance(ScreenPosition, LogSelectPressPoint) < DragDistance)
		{
			return;
		}
		// The drag starts: a press on a name is no longer a tell, and the other windows' selections go.
		bLogSelecting = true;
		bHasLogSelection = true;
		NamePressedLine = INDEX_NONE;
		NamePressedName.Reset();
		if (OwnerDomain)
		{
			OwnerDomain->ClearOtherLogSelections(*this);
		}
	}
	FLogTextPoint Point;
	if (FindLogTextPointAt(ScreenPosition, Point))
	{
		SelectionFocus = Point;
	}
	ApplyLogSelection();
}

bool UAcChatWidget::EndLogSelectionDrag()
{
	const bool bWasDrag = bLogSelecting;
	bLogSelectPressed = false;
	bLogSelecting = false;
	// A drag that came back to where it started selects nothing.
	ApplyLogSelection();
	return bWasDrag;
}

void UAcChatWidget::TickLogSelectionScroll(float DeltaSeconds)
{
	if (!bLogSelecting || !ChatScroll || DeltaSeconds <= 0.0f)
	{
		return;
	}
	if (FSlateApplication::IsInitialized())
	{
		LogSelectPointer = FSlateApplication::Get().GetCursorPos();
	}
	const FGeometry& Scroll = ChatScroll->GetCachedGeometry();
	const double Top = Scroll.GetAbsolutePosition().Y;
	const double Bottom = Top + Scroll.GetAbsoluteSize().Y;
	const double Past = LogSelectPointer.Y < Top ? LogSelectPointer.Y - Top : LogSelectPointer.Y > Bottom ? LogSelectPointer.Y - Bottom : 0.0;
	if (Past == 0.0 || Scroll.Scale <= 0.0f)
	{
		return;
	}
	// The distance past the edge in the log's own units sets the speed.
	const float Units = static_cast<float>(FMath::Abs(Past) / Scroll.Scale);
	const float Speed = FMath::Clamp(Units * GAcChatSelectScrollPerUnit, GAcChatSelectScrollMin, GAcChatSelectScrollMax);
	const float End = ChatScroll->GetScrollOffsetOfEnd();
	const float Offset = FMath::Clamp(ChatScroll->GetScrollOffset() + FMath::Sign(static_cast<float>(Past)) * Speed * DeltaSeconds, 0.0f, End);
	ChatScroll->SetScrollOffset(Offset);
	// Scrolled up, the log stops following its end; back at the end, it follows again (HandleLogScrolled's rule).
	SetLogFollowsEnd(Offset >= End);
	UpdateLogSelectionDrag(LogSelectPointer);
}
