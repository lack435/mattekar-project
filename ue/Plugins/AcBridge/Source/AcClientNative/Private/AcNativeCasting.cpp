#include "AcNativeCasting.h"

#include "AcCore/AcInboundMessages.h"
#include "Logging/LogMacros.h"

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

void FAcNativeNextCast::NoteDone(uint32 Error)
{
	constexpr uint32 Fizzled = 0x0402u;
	SentAt.Reset();
	if (Error != 0u && Error != Fizzled)
	{
		Drop(TEXT("the one before was refused or broken off"));
	}
}

bool FAcNativeNextCast::IsCasting(double Now) const
{
	constexpr double MostSeconds = 15.0;
	return SentAt && Now < *SentAt + MostSeconds;
}

void FAcNativeNextCast::Keep(const FAcNativeCastCommand& Cast, uint32 Selection, bool bOnSelection, double Now)
{
	UE_LOG(LogAcNativeCasting, Log, TEXT("Spell cast spell=%u waits for the one before%s"), Cast.SpellId,
		Kept ? *FString::Printf(TEXT(", instead of spell=%u"), Kept->Cast.SpellId) : TEXT(""));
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
		Kept.Reset();
	}
}

void FAcNativeNextCast::Reset()
{
	Kept.Reset();
	SentAt.Reset();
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
