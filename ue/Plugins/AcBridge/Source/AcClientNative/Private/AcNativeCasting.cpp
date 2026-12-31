#include "AcNativeCasting.h"

#include "AcCore/AcInboundMessages.h"
#include "AcNativeWeenieErrorText.h"
#include "Logging/LogMacros.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeCasting, Log, All);

FString AcNativeCastRefusal(AcCore::ESpellCastOutcome Outcome, const FString& TargetName)
{
	using AcCore::ESpellCastOutcome;
	switch (Outcome)
	{
	case ESpellCastOutcome::UnknownSpell: return TEXT("That spell is not in the installed spell tables.");
	case ESpellCastOutcome::InvalidFormula: return TEXT("That spell's component formula is unavailable.");
	case ESpellCastOutcome::MissingComponents: return TEXT("You do not have all of this spell's components");
	case ESpellCastOutcome::SelectTarget: return TEXT("You must select a suitable target before casting this spell");
	case ESpellCastOutcome::CannotTargetSelf: return TEXT("You cannot cast this spell upon yourself");
	case ESpellCastOutcome::TargetUnavailable: return TEXT("The selected spell target is no longer available.");
	case ESpellCastOutcome::CannotTargetStack: return TEXT("Cannot cast spell on a stack of items.");
	case ESpellCastOutcome::IncompatibleTarget: return TEXT("This spell cannot be cast on ") + TargetName;
	case ESpellCastOutcome::CasterUnavailable: return TEXT("Enter the world before casting a spell.");
	case ESpellCastOutcome::SendUntargeted:
	case ESpellCastOutcome::SendTargeted:
		return {};
	}
	return TEXT("That spell cannot be cast in the native client.");
}

static constexpr uint32 AcCastFizzled = 0x0402u;
/** The server drops a cast now and then without a word, so none is waited for longer. */
static constexpr double AcCastAnswerSeconds = 15.0;

bool AcIsSpellCastWeenieError(uint32 Error)
{
	switch (Error)
	{
	case 0x0036u: // Action cancelled
	case 0x03FAu: // Impossible spell path
	case 0x03FEu: // Don't know that spell
	case 0x03FFu: // Incorrect target type
	case 0x0400u: // Missing components
	case 0x0401u: // Not enough mana
	case 0x0402u: // Spell fizzled
	case 0x0403u: // Spell target missing
	case 0x0404u: // Projectile mislaunched
	case 0x0407u: // Cannot cast outside
	case 0x0408u: // Cannot cast inside
	case 0x040Au: // Unprepared to cast
	case 0x0550u: // Out of range
		return true;
	default:
		return false;
	}
}

int32 FAcNativeCastLog::FindQueued(uint32 SpellId) const
{
	return Entries.IndexOfByPredicate([SpellId](const FEntry& Entry) { return !Entry.bSent && Entry.SpellId == SpellId; });
}

void FAcNativeCastLog::NoteQueued(uint32 SpellId, double Now)
{
	FScopeLock Lock(&Mutex);
	Entries.Add({SpellId, false, Now});
}

void FAcNativeCastLog::NoteSent(uint32 SpellId, double Now)
{
	FScopeLock Lock(&Mutex);
	if (const int32 Index = FindQueued(SpellId); Index != INDEX_NONE)
	{
		Entries.RemoveAt(Index);
	}
	// Those sent stay in front, in the order they went.
	const int32 FirstQueued = Entries.IndexOfByPredicate([](const FEntry& Entry) { return !Entry.bSent; });
	Entries.Insert({SpellId, true, Now}, FirstQueued == INDEX_NONE ? Entries.Num() : FirstQueued);
}

void FAcNativeCastLog::NoteRefused(uint32 SpellId, const FString& Reason)
{
	FScopeLock Lock(&Mutex);
	if (const int32 Index = FindQueued(SpellId); Index != INDEX_NONE)
	{
		Entries.RemoveAt(Index);
	}
	Finish(SpellId, EAcNativeCastEnd::Refused, Reason);
}

void FAcNativeCastLog::NoteServerError(uint32 Error)
{
	FScopeLock Lock(&Mutex);
	const int32 Index = Entries.IndexOfByPredicate([](const FEntry& Entry) { return Entry.bSent; });
	if (Index != INDEX_NONE && Entries[Index].PendingError == 0u)
	{
		Entries[Index].PendingError = Error;
	}
}

void FAcNativeCastLog::NoteDone(uint32 Error, bool bIgnored)
{
	constexpr uint32 TooBusy = 0x001Du;
	FScopeLock Lock(&Mutex);
	const int32 Index = Error == TooBusy
		? Entries.FindLastByPredicate([](const FEntry& Entry) { return Entry.bSent; })
		: Entries.IndexOfByPredicate([](const FEntry& Entry) { return Entry.bSent; });
	if (Index == INDEX_NONE)
	{
		return;
	}
	const uint32 SpellId = Entries[Index].SpellId;
	const uint32 EffectiveError = Error != 0u ? Error : Entries[Index].PendingError;
	Entries.RemoveAt(Index);
	if (EffectiveError == AcCastFizzled)
	{
		Finish(SpellId, EAcNativeCastEnd::Fizzled, FString());
	}
	else if (EffectiveError == 0u && !bIgnored)
	{
		Finish(SpellId, EAcNativeCastEnd::Succeeded, FString());
	}
	else
	{
		FString Reason;
		uint32 ChatType = 0;
		if (EffectiveError != 0u)
		{
			AcFormatNativeWeenieError(EffectiveError, {}, Reason, ChatType);
		}
		else
		{
			Reason = AcCastOutsideMagicNotice;
		}
		Finish(SpellId, EAcNativeCastEnd::Refused, Reason.TrimEnd());
	}
}

void FAcNativeCastLog::Finish(uint32 SpellId, EAcNativeCastEnd End, const FString& Reason)
{
	constexpr int32 MostResults = 32;
	if (Results.Num() >= MostResults)
	{
		Results.RemoveAt(0);
	}
	Results.Add({++LastSequence, SpellId, End, Reason});
}

void FAcNativeCastLog::Reset()
{
	FScopeLock Lock(&Mutex);
	Entries.Reset();
	Results.Reset();
}

void FAcNativeCastLog::Copy(double Now, FAcNativeCastSnapshot& Out)
{
	FScopeLock Lock(&Mutex);
	for (int32 Index = 0; Index < Entries.Num();)
	{
		// Only casts sent to the server wait on a server answer; queued casts end locally via NoteSent/NoteRefused/Reset.
		if (!Entries[Index].bSent || Now < Entries[Index].Since + AcCastAnswerSeconds)
		{
			++Index;
			continue;
		}
		const uint32 SpellId = Entries[Index].SpellId;
		Entries.RemoveAt(Index);
		Finish(SpellId, EAcNativeCastEnd::Unanswered, FString());
	}
	Out.CastingSpellId = Entries.IsEmpty() ? 0u : Entries[0].SpellId;
	Out.LastSequence = LastSequence;
	Out.Results = Results;
}

void FAcNativeNextCast::NoteDone(uint32 Error)
{
	SentAt.Reset();
	if (Error != 0u && Error != AcCastFizzled)
	{
		Drop(TEXT("the one before was refused or broken off"));
	}
}

bool FAcNativeNextCast::IsCasting(double Now) const
{
	return SentAt && Now < *SentAt + AcCastAnswerSeconds;
}

void FAcNativeNextCast::Keep(const FAcNativeCastCommand& Cast, uint32 Selection, bool bOnSelection, double Now)
{
	UE_LOG(LogAcNativeCasting, Log, TEXT("Spell cast spell=%u waits for the one before%s"), Cast.SpellId,
		Kept ? *FString::Printf(TEXT(", instead of spell=%u"), Kept->Cast.SpellId) : TEXT(""));
	if (Kept)
	{
		Log.NoteRefused(Kept->Cast.SpellId, TEXT("Another spell was cast instead."));
	}
	Kept = FKept{Cast, Selection, bOnSelection, Now};
}

TOptional<FAcNativeCastCommand> FAcNativeNextCast::Take(uint32 Selection, bool bMagicStance, double Now)
{
	// Longer than a cast takes, so a press right after the last one lasts to its end.
	constexpr double MostSeconds = 4.0;
	if (!Kept)
	{
		return {};
	}
	const TCHAR* const Reason = !IsKeeping() ? TEXT("the gamepad left the world") : !bMagicStance ? TEXT("the stance changed")
		: Kept->bOnSelection && Selection != Kept->Selection ? TEXT("the target changed")
		: Now >= Kept->PressedAt + MostSeconds ? TEXT("it waited too long") : nullptr;
	if (Reason)
	{
		Drop(Reason);
		return {};
	}
	if (IsCasting(Now))
	{
		return {};
	}
	const FAcNativeCastCommand Cast = Kept->Cast;
	Kept.Reset();
	return Cast;
}

void FAcNativeNextCast::Drop(const TCHAR* Reason)
{
	if (Kept)
	{
		UE_LOG(LogAcNativeCasting, Log, TEXT("Waiting spell cast spell=%u dropped: %s"), Kept->Cast.SpellId, Reason);
		Log.NoteRefused(Kept->Cast.SpellId, TEXT("The waiting spell was called off."));
		Kept.Reset();
	}
}

void FAcNativeNextCast::Reset()
{
	Kept.Reset();
	SentAt.Reset();
	Log.Reset();
}

void AcLogNativeEnchantmentUpdate(const AcCore::FInboundMessage& Message)
{
	const auto* Event = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload);
	if (Event && Event->Type == AcCore::EMagicCombatEventType::UpdateEnchantment)
	{
		const auto& Record = std::get<AcCore::FPlayerDescriptionEnchantment>(Event->Payload);
		UE_LOG(LogAcNativeCasting, Verbose, TEXT("enchantment 0x%08X caster 0x%08X duration %.2f modifier %.2f"),
			Record.EnchantmentId, Record.CasterId, Record.Duration, static_cast<double>(Record.StatModifierValue));
	}
}
