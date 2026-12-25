#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "InputCoreTypes.h"

enum class EAcGamepadCrossTrigger : uint8
{
	Left,
	Right,
};

/** Which set of eight slots the held triggers open. */
enum class EAcGamepadCrossSet : uint8
{
	None,
	Left,
	Right,
	Both,
};

/** Where one slot of a set leads: a spell of the open spell tab or an item shortcut, by index; none past the last. */
struct FAcGamepadCrossPlace
{
	bool bSpell = false;
	int32 Index = INDEX_NONE;
};

/**
 * #9506: the shortcuts and spells under a held trigger. While one is held the D-pad and the face buttons press that set's
 * eight slots, and a press it takes goes nowhere else: not its first event, a repeat or its release, even when the
 * trigger is let go first. Letting a trigger go does nothing.
 */
class ACBRIDGE_API FAcGamepadCrosses final
{
public:
	static constexpr int32 SlotCount = 8;
	/** The shoulder buttons, which step the spell tab while a set shows spells. */
	static constexpr int32 PreviousTab = SlotCount;
	static constexpr int32 NextTab = SlotCount + 1;
	/** The answer no to what is asked (Ask). */
	static constexpr int32 Cancel = SlotCount + 2;

	struct FPress
	{
		EAcGamepadCrossSet Set = EAcGamepadCrossSet::None;
		/** A slot, PreviousTab, NextTab or Cancel. */
		int32 Button = INDEX_NONE;
	};

	/** Slots 0-3 are the D-pad and 4-7 the face buttons, each clockwise from its left. */
	static FKey ButtonKey(int32 Button);
	/**
	 * The one table of what the sets hold. In the magic stance the right trigger has the open tab's first eight spells
	 * and both triggers its next eight; else they go on through the item shortcuts, whose first eight the left has.
	 */
	static FAcGamepadCrossPlace PlaceOf(EAcGamepadCrossSet Set, int32 Slot, bool bMagicStance);

	void HoldTrigger(EAcGamepadCrossTrigger Trigger, const FKey& Key);
	EAcGamepadCrossSet GetSet() const;
	void SetMagicStance(bool bInMagicStance) { bMagicStance = bInMagicStance; }
	/** True when a set takes the press, or a repeat of one it took. */
	bool Press(const FKey& Key, bool bRepeat);
	/** True when the press was a set's, so its release is too. Lets a trigger go as well. */
	bool Release(const FKey& Key);
	/** Whether the button a set took is still down. */
	bool IsDown(int32 Button) const { return Taken.Contains(ButtonKey(Button)); }
	/** The presses since the last call, in order. */
	TArray<FPress> TakePresses();
	/**
	 * Until StopAsking every button is an answer and none of it reaches the game or a window: a slot under the right
	 * trigger or both, which hold spells in any stance now, a shoulder button, or the cancel button with no trigger held.
	 */
	void Ask();
	void StopAsking();
	bool IsAsking() const { return bAsking; }
	/** Its answer has been taken and only shows still: a new press, with no trigger held, is no answer to it. */
	void SetAnswered() { bAnswered = true; }
	bool IsAnswerOver() const { return bAsking && bAnswered && GetSet() == EAcGamepadCrossSet::None; }
	/**
	 * Key, pressed once the answer is over, ends the asking. True when it does nothing more: only a step goes on in the
	 * window, as the window's own buttons (Y casts) are not named while the picture shows.
	 */
	bool EndAnswerWith(const FKey& Key);
	/** A button these took that is still down, whose repeats go nowhere else. */
	bool IsTaken(const FKey& Key) const { return Taken.Contains(Key); }
	/** The world has no use for the pad now: close the sets and forget their presses, but still keep their releases. */
	void LetGo();

private:
	void Answer(const FKey& Key);

	TSet<FKey> LeftTriggers;
	TSet<FKey> RightTriggers;
	/** Buttons a set took and that are still down. */
	TSet<FKey> Taken;
	TArray<FPress> Presses;
	bool bMagicStance = false;
	bool bAsking = false;
	bool bAnswered = false;
};
