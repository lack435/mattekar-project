#pragma once

#include "AcGamepadCross.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

class UAcActionBarDomain;

/**
 * #9506: asks which button a spell goes on. The player answers by pressing the buttons that cast it later: the right
 * trigger or both, then a slot of the set they open; the shoulder buttons choose the spell tab. Nothing is cast by it
 * (FAcGamepadCrosses keeps every button from the game meanwhile), and what it did shows for a moment before it closes.
 */
class ACBRIDGE_API FAcGamepadSpellAsk final
{
public:
	/** How long what it did shows. */
	static constexpr double ShowSeconds = 1.3;

	void Start(int64 InSpellId, const FString& InName, const UAcActionBarDomain& Bar);
	void Press(const FAcGamepadCrosses::FPress& Pressed, UAcActionBarDomain& Bar, double Now);
	/** Answered or given up, and shown for long enough. */
	bool IsOver(double Now) const { return bCancelled || (IsAnswered() && Now >= AnsweredAt + ShowSeconds); }
	bool IsAnswered() const { return AnsweredAt > 0.0; }
	/** The answer was sent and the bar still does not show it. */
	bool HasFailed(const UAcActionBarDomain& Bar) const;

	/** The set to show: the one held, else the one the right trigger alone opens. Once answered, the answer's. */
	EAcGamepadCrossSet FindShownSet(EAcGamepadCrossSet Held) const;
	int32 GetTab() const { return Tab; }
	/** Whether the spell can go on Slot of the shown set, or is there. */
	bool IsOffered(EAcGamepadCrossSet Set, int32 Slot, const UAcActionBarDomain& Bar) const;
	FText GetTitle() const;
	/** What the last press did ("Replaces Flame Bolt V"), or why it did nothing; empty before one. */
	const FText& GetNote() const { return Note; }
	/** The slot the answer put it on. */
	const FAcGamepadCrosses::FPress& GetAnswer() const { return Answer; }

private:
	int64 SpellId = 0;
	FString Name;
	int32 Tab = INDEX_NONE;
	FText Note;
	FAcGamepadCrosses::FPress Answer;
	double AnsweredAt = 0.0;
	bool bCancelled = false;
};
