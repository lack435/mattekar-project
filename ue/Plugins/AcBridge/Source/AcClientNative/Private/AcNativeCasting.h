#pragma once

#include "AcCore/AcCastingGameplay.h"
#include "AcNativeSessionTypes.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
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
 * #10576: every cast from the request to its end, for the mod API. The worker writes it; the game thread queues into it
 * and copies it, so it locks itself.
 */
class FAcNativeCastLog final
{
public:
	/** The player's request, before the worker takes it. */
	void NoteQueued(uint32 SpellId, double Now);
	/** Sent: the queued cast of that spell, or one that never was queued (a plugin's). */
	void NoteSent(uint32 SpellId, double Now);
	/** The client turned it down, or let a waiting one go. */
	void NoteRefused(uint32 SpellId, const FString& Reason);
	/** A spell WeenieError before UseDone (ACE sends WeenieError 0x0402 then UseDone 0 on a fizzle). */
	void NoteServerError(uint32 Error);
	/**
	 * The server's UseDone, which names no spell. A busy refusal answers the last cast sent, anything else the first.
	 * bIgnored: the server dropped it for the stance and said only that it was done.
	 */
	void NoteDone(uint32 Error, bool bIgnored);
	/** The character left the world. */
	void Reset();
	void Copy(double Now, FAcNativeCastSnapshot& Out);

private:
	struct FEntry
	{
		uint32 SpellId = 0;
		bool bSent = false;
		double Since = 0.0;
		uint32 PendingError = 0;
	};

	void Finish(uint32 SpellId, EAcNativeCastEnd End, const FString& Reason);
	int32 FindQueued(uint32 SpellId) const;

	FCriticalSection Mutex;
	TArray<FEntry> Entries;
	TArray<FAcNativeCastResult> Results;
	uint32 LastSequence = 0;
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
	FAcNativeCastLog& GetLog() { return Log; }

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
	FAcNativeCastLog Log;
};

/** The server ends a cast outside magic mode without a word, so the client says it. */
inline constexpr const TCHAR* AcCastOutsideMagicNotice = TEXT("Enter magic combat mode before casting a spell.");

// Why the cast is not sent, for the player; empty when it is. TargetName is the selected object's, for a refused target.
FString AcNativeCastRefusal(AcCore::ESpellCastOutcome Outcome, const FString& TargetName);
/** True for a WeenieError code that describes a spell cast failing or fizzling before UseDone arrives. */
bool AcIsSpellCastWeenieError(uint32 Error);
void AcLogNativeEnchantmentUpdate(const AcCore::FInboundMessage& Message);
