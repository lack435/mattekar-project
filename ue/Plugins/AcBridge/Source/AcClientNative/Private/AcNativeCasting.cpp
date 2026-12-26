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
