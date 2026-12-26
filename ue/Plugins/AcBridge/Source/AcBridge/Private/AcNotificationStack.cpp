#include "AcNotificationStack.h"

void FAcNotificationStack::Push(FAcNotificationLine Line)
{
	if (Line.Text.IsEmptyOrWhitespace())
	{
		return;
	}
	// gmSpewBoxUI::Update: a line equal to the newest is removed before the new one goes in, so a
	// repeat restarts the newest line instead of stacking copies of it.
	if (!Lines.IsEmpty() && Lines[0].Text.ToString().Equals(Line.Text.ToString(), ESearchCase::CaseSensitive))
	{
		Lines.RemoveAt(0);
	}
	Line.AgeSeconds = 0.0f;
	Lines.Insert(MoveTemp(Line), 0);
	if (Lines.Num() > MaxLines)
	{
		Lines.SetNum(MaxLines);
	}
}

bool FAcNotificationStack::Tick(float DeltaSeconds)
{
	const int32 Before = Lines.Num();
	for (FAcNotificationLine& Line : Lines)
	{
		Line.AgeSeconds += FMath::Max(DeltaSeconds, 0.0f);
	}
	Lines.RemoveAll([](const FAcNotificationLine& Line) { return Line.AgeSeconds >= HoldSeconds + FadeSeconds; });
	return Lines.Num() != Before;
}

void FAcNotificationStack::ClearWorldLines()
{
	Lines.RemoveAll([](const FAcNotificationLine& Line) { return !Line.bShowOutsideWorld; });
}

void FAcNotificationStack::Withdraw(const FText& Text)
{
	Lines.RemoveAll([&Text](const FAcNotificationLine& Line)
	{
		return Line.Source == EAcNotificationSource::Mattekar && Line.Text.ToString().Equals(Text.ToString(), ESearchCase::CaseSensitive);
	});
}

float FAcNotificationStack::Opacity(const FAcNotificationLine& Line)
{
	if (Line.AgeSeconds <= HoldSeconds)
	{
		return 1.0f;
	}
	return FMath::Clamp(1.0f - (Line.AgeSeconds - HoldSeconds) / FadeSeconds, 0.0f, 1.0f);
}
