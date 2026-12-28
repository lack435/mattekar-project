#pragma once

#include "Containers/Array.h"
#include "InputCoreTypes.h"
#include "Misc/Optional.h"

/**
 * #10024: the gamepad's X where a tap and a hold differ. In the magic stance a tap casts a helpful item spell on the player
 * (or a friend who is selected), and a hold lets the player choose one piece of gear for it; at peace a tap on an enemy
 * draws the weapon and attacks, and a hold shows its details. It decides, and UAcBridgeInput does.
 */
class ACBRIDGE_API FAcGamepadSpellAim final
{
public:
	/** Down, and not yet told from a tap. SpellId is 0 at peace. */
	void Hold(const FKey& Key, int64 SpellId);
	/** Key is let go: the spell of a tap (0 at peace), or unset when it was none of this. */
	TOptional<int64> Release(const FKey& Key);
	/** Whether the button was just held long enough: its spell (0 at peace). */
	TOptional<int64> Tick(float DeltaSeconds);
	bool IsHeld() const { return Held.IsSet(); }

	/** Choices: the player, then what is worn, wielded and a shield carried. It starts on the player. */
	void Choose(int64 SpellId, TArray<uint32> NewChoices);
	/** The spell in use and its choices now: another spell, or nothing left to choose among, ends it. */
	void Follow(int64 SpellId, TArray<uint32> NewChoices);
	bool IsChoosing() const { return !Choices.IsEmpty(); }
	void Step(bool bNext);
	uint32 GetTarget() const { return Target; }
	uint32 GetCaster() const { return Choices.IsEmpty() ? 0u : Choices[0]; }
	int64 GetSpell() const { return Spell; }

	/** Neither held nor choosing. */
	void Stop();

private:
	struct FHeld
	{
		FKey Key;
		int64 SpellId = 0;
		float Seconds = 0.0f;
	};
	TOptional<FHeld> Held;
	int64 Spell = 0;
	TArray<uint32> Choices;
	uint32 Target = 0;
};
