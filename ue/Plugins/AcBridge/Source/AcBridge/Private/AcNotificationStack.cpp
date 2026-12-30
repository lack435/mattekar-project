#include "AcNotificationStack.h"

void FAcNotificationStack::Push(FAcNotificationLine Line)
{
	if (Line.Text.IsEmptyOrWhitespace())
	{
		return;
	}
	// gmSpewBoxUI::Update: a line equal to the newest is removed before the new one goes in, so a
	// repeat restarts the newest line instead of stacking copies of it. A refusal that Chat hides is not the game's line,
	// so it does not come between two equal ones: trying a key again keeps one "Using the ..." line.
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		if (Lines[Index].Text.ToString().Equals(Line.Text.ToString(), ESearchCase::CaseSensitive))
		{
			Lines.RemoveAt(Index);
			break;
		}
		if (!Lines[Index].bChatRefusal)
		{
			break;
		}
	}
	Line.AgeSeconds = 0.0f;
	Lines.Insert(MoveTemp(Line), 0);
	if (Lines.Num() > MaxLines)
	{
		Lines.SetNum(MaxLines);
	}
}

void FAcNotificationStack::PushChatRefusal(FAcNotificationLine Line)
{
	const auto SaysTheSame = [&Line](const FAcNotificationLine& Shown)
	{
		return Shown.Text.ToString().Equals(Line.Text.ToString(), ESearchCase::CaseSensitive);
	};
	// Only the newest refusal stays, also where the game's own line says it already.
	Lines.RemoveAll([&SaysTheSame](const FAcNotificationLine& Shown) { return Shown.bChatRefusal && !SaysTheSame(Shown); });
	if (FAcNotificationLine* const Same = Lines.FindByPredicate(SaysTheSame))
	{
		Same->AgeSeconds = 0.0f;
		return;
	}
	Line.bChatRefusal = true;
	Push(MoveTemp(Line));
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
