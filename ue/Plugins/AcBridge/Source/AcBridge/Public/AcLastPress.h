#pragma once

#include "Containers/UnrealString.h"
#include "InputCoreTypes.h"

/**
 * The player's newest press, numbered, for a log line that says what started an action. Two actions
 * that name the same press came from one press.
 */
class FAcLastPress final
{
public:
	/** A held key's repeats belong to its press, never a new one: they are counted while it is the newest. */
	void Note(const FKey& InKey, bool bInRepeat, bool bInDoubleClick, double Now)
	{
		if (bInRepeat)
		{
			Repeats += InKey == Key ? 1 : 0;
			return;
		}
		Key = InKey;
		++Number;
		Repeats = 0;
		bDoubleClick = bInDoubleClick;
		PressSeconds = Now;
	}

	/** "press 12: Left Mouse Button, double click, 0.02 s ago"; "no press yet" before the first. */
	FString Describe(double Now) const
	{
		if (Number == 0)
		{
			return TEXT("no press yet");
		}
		FString Text = FString::Printf(TEXT("press %u: %s"), Number, *Key.ToString());
		if (bDoubleClick)
		{
			Text += TEXT(", double click");
		}
		if (Repeats > 0)
		{
			Text += FString::Printf(TEXT(", held, repeat %d"), Repeats);
		}
		return Text + FString::Printf(TEXT(", %.2f s ago"), Now - PressSeconds);
	}

private:
	FKey Key;
	uint32 Number = 0;
	int32 Repeats = 0;
	bool bDoubleClick = false;
	double PressSeconds = 0.0;
};
