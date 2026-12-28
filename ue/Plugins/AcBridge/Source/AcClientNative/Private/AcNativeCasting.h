#pragma once

#include "AcCore/AcCastingGameplay.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"

#include <atomic>

namespace AcCore { struct FInboundMessage; }

struct FAcNativeCastCommand
{
	uint32 SpellId = 0;
	/** #10024: who it goes on, whatever is selected; 0: the selection. */
	uint32 TargetId = 0;
};

/**
 * #10116: a gamepad's cast pressed while the one before is still being cast. Only the latest is kept, once, and it goes when
 * the server says that one is done: the moment the next press of a keyboard would be taken. The worker's, but for the options.
 */
class FAcNativeNextCast final
{
public:
	/** From the game thread, every frame. bKeeps: the pad is in the world, so a press waits; no longer so, what waits is
	 *  dropped. bAutoTargets: Auto Target works in the magic stance too (#10117), an attack spell being selected. */
	void SetOptions(bool bInKeeps, bool bInAutoTargets)
	{
		bKeeps.store(bInKeeps);
		bAutoTargets.store(bInAutoTargets);
	}
	bool IsKeeping() const { return bKeeps.load(); }
	bool IsAutoTargeting() const { return bAutoTargets.load(); }

	void NoteSent(double Now) { SentAt = Now; }
	/** The server's UseDone for it: anything but a cast or a fizzle drops what waits. */
	void NoteDone(uint32 Error);
	/** Whether a cast is still on its way. The server drops one now and then without a word, so not for ever. */
	bool IsCasting(double Now) const;

	/** Instead of the one kept before. bOnSelection: it goes on Selection, the object selected now. */
	void Keep(const FAcNativeCastCommand& Cast, uint32 Selection, bool bOnSelection, double Now);
	/** What waits, once nothing is being cast; dropped instead when it no longer is what the player meant. */
	TOptional<FAcNativeCastCommand> Take(uint32 Selection, bool bMagicStance, double Now);
	void Drop(const TCHAR* Reason);
	void Reset();

private:
	struct FKept
	{
		FAcNativeCastCommand Cast;
		uint32 Selection = 0;
		bool bOnSelection = false;
		double PressedAt = 0.0;
	};

	TOptional<FKept> Kept;
	TOptional<double> SentAt;
	std::atomic<bool> bKeeps{false};
	std::atomic<bool> bAutoTargets{false};
};

// Why the cast is not sent, for the player; empty when it is. TargetName is the selected object's, for a refused target.
FString AcNativeCastRefusal(AcCore::ESpellCastOutcome Outcome, const FString& TargetName);
void AcLogNativeEnchantmentUpdate(const AcCore::FInboundMessage& Message);
