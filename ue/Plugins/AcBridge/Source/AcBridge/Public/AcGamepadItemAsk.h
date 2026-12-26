#pragma once

#include "AcGamepadCross.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

class UAcItemShortcutDomain;

/**
 * #9506: asks which button an item goes on. The player answers by pressing the
 * buttons that use it later: a trigger or both, then a slot of the set they open. It puts the item on that slot of the
 * item shortcut bar, as a drop there does, and uses nothing.
 */
class ACBRIDGE_API FAcGamepadItemAsk final
{
public:
	/** How long what it did shows. */
	static constexpr double ShowSeconds = 1.3;

	/** InFirstSet shows until a trigger is held. */
	void Start(int64 InIid, const FString& InName, EAcGamepadCrossSet InFirstSet);
	void Press(const FAcGamepadCrosses::FPress& Pressed, UAcItemShortcutDomain& Shortcuts, double Now);
	/** Answered or given up, and shown for long enough. */
	bool IsOver(double Now) const { return bCancelled || (IsAnswered() && Now >= AnsweredAt + ShowSeconds); }
	bool IsAnswered() const { return AnsweredAt > 0.0; }

	/** The set to show: the one held, else the first. Once answered, the answer's. */
	EAcGamepadCrossSet FindShownSet(EAcGamepadCrossSet Held) const;
	/** The bar has that slot, and it holds no spell. */
	static bool IsOffered(EAcGamepadCrossSet Set, int32 Slot, const UAcItemShortcutDomain& Shortcuts);
	FText GetTitle() const;
	/** What the last press did ("Replaces Healing Kit"), or why it did nothing; empty before one. */
	const FText& GetNote() const { return Note; }
	/** The slot the answer put it on. */
	const FAcGamepadCrosses::FPress& GetAnswer() const { return Answer; }

private:
	int64 Iid = 0;
	FString Name;
	EAcGamepadCrossSet FirstSet = EAcGamepadCrossSet::Left;
	FText Note;
	FAcGamepadCrosses::FPress Answer;
	double AnsweredAt = 0.0;
	bool bCancelled = false;
};
