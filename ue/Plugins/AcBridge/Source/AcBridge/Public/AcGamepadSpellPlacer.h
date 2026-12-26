#pragma once

#include "AcGamepadRepeat.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

/**
 * #9506: a gamepad's buttons while the player puts a spell on the spell bar, or changes what is on it. Every button is its
 * own then: left and right go along the bar, up and down to another tab, and the rest pick up, put down and take off. It
 * decides, and UAcGamepadSpellsDomain does, through the same drops a mouse makes.
 */
class ACBRIDGE_API FAcGamepadSpellPlacer final
{
public:
	/** The spell bar as it is now: the tab shown and its spells, in the order the game keeps them. */
	struct FBar
	{
		int32 Tab = INDEX_NONE;
		int32 TabCount = 0;
		TArray<int64> Spells;
		/** Every place of Spells, and the one after the last, in the order they are read on the screen. */
		TArray<int32> Order;
		/** The game has yet to answer the last change. */
		bool bWaits = false;
	};
	/** A spell in hand: from the spellbook, or from a place on the bar. */
	struct FHeld
	{
		int64 SpellId = 0;
		FString Name;
		int32 FromTab = INDEX_NONE;
		int32 FromPlace = INDEX_NONE;
	};
	enum class EOrder : uint8
	{
		OpenTab,
		/** The spell in hand goes before what is at Place, or after the last. */
		Put,
		TakeOff,
	};
	struct FOrder
	{
		EOrder Kind = EOrder::OpenTab;
		int32 Tab = INDEX_NONE;
		int32 Place = INDEX_NONE;
		FHeld Spell;
	};

	/** Puts a spell of the spellbook's on the bar, starting after the last one of the tab shown. */
	void Start(int64 SpellId, const FString& Name);
	/** Goes to the bar with nothing in hand, starting at its place Place. */
	void Browse(int32 Place);
	/** Back to the window it came from. */
	void Stop();
	bool IsOn() const { return bOn; }
	const FHeld* GetHeld() const { return Held.GetPtrOrNull(); }
	/** Among the bar's Spells, or the one after them. */
	int32 GetPlace() const { return Place; }

	/** A pad button while it is on; true as it is always taken. Acted on in Tick. */
	bool Press(const FKey& Key, bool bRepeat);
	bool Release(const FKey& Key);
	void NoteStick(const FKey& Key, float Value);
	/** The sticks move nothing else: it is on, or one pushed for it has not come to rest. */
	bool HoldsSticks() const { return bOn || bStickHeld; }
	/** To the tab before the one shown, round the ends: a tap of the button the wheel of tabs is on. */
	void StepTabBack() { Queue.Add(EKeys::Gamepad_DPad_Up); }
	/** Tab was asked for from the wheel: what is pressed next is meant for it. */
	void AwaitTab(int32 Tab);
	/** Its last order was not carried out: nothing on the bar is going to change, and what was pressed since is dropped. */
	void NoteRefused();

	/** What the player's buttons ask of Bar, at most one thing at a time: the next waits until the bar shows it. */
	TOptional<FOrder> Tick(const FBar& Bar, float DeltaSeconds);

private:
	TOptional<FOrder> Act(const FKey& Key, const FBar& Bar);
	void StepPlace(const FBar& Bar, bool bNext);
	/** The bar has changed under it, or shows another tab. */
	void Follow(const FBar& Bar);

	bool bOn = false;
	TOptional<FHeld> Held;
	int32 Place = INDEX_NONE;
	/** The tab Place is on. */
	int32 ShownTab = INDEX_NONE;
	/** Asked for, and not yet seen on the bar. */
	int32 AwaitedTab = INDEX_NONE;
	TOptional<TArray<int64>> AwaitedChange;
	float AwaitedSeconds = 0.0f;

	TSet<FKey> Taken;
	TArray<FKey> Queue;
	FKey HeldWay;
	FAcGamepadRepeat Repeat;
	FAcStickDirection Stick;
	FVector2D LeftStick{FVector2D::ZeroVector};
	/** The stick was already pushed as it began: nothing until it has come to rest. */
	bool bStickRested = false;
	/** Still pushed since it ended. */
	bool bStickHeld = false;
};
