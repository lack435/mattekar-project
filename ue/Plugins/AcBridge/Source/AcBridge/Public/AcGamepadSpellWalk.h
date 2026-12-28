#pragma once

#include "AcGamepadRepeat.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "InputCoreTypes.h"
#include "Misc/Optional.h"

/**
 * #9506: the two buttons that move the selected spell along the spell bar in the magic stance. A held one goes on by
 * itself, faster the longer it is held; what its steps do is UAcActionBarDomain::StepSpellForGamepad's. D-pad left and
 * right step the power of a held attack the same way (UAcBridgeInput::StepGamepadAttackPower).
 */
class ACBRIDGE_API FAcGamepadSpellWalk final
{
public:
	struct FStep
	{
		bool bNext = false;
		/** The button's own press, not one it made by being held. */
		bool bPressed = false;
	};

	void Press(const FKey& Key, bool bNext);
	/** Whether Key's press was one of these, so that its repeats and its release are too. */
	bool IsTaken(const FKey& Key) const { return Taken.Contains(Key); }
	bool Release(const FKey& Key);
	/** The world has no use for the pad now: nothing goes on by itself, and what was pressed is forgotten. */
	void LetGo();
	/** The next step, one at a time and in order: the caller asks again once the bar shows the last one. */
	TOptional<FStep> TakeStep(float DeltaSeconds);

private:
	TSet<FKey> Taken;
	/** The button that goes on by itself: the one pressed last. */
	FKey Held;
	bool bHeldNext = false;
	FAcGamepadRepeat Repeat;
	TArray<FStep> Steps;
};
