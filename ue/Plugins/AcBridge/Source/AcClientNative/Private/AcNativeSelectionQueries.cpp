#include "AcNativeSelectionQueries.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcRoutineCallbacks.h"
#include "AcCore/AcShadowState.h"

#include <algorithm>
#include <cmath>

FAcNativeSelectionQueries::EQueryKind FAcNativeSelectionQueries::Classify(
	const AcCore::FShadowState& World, uint32 Selection) const
{
	const auto Object = World.GetObjects().find(Selection);
	if (!Selection || Object == World.GetObjects().end())
	{
		return EQueryKind::None;
	}
	const AcCore::FPublicWeenieDesc& Description = Object->second.Description.Weenie;
	const auto Item = World.GetItems().find(Selection);
	const uint32 StackSize = Item == World.GetItems().end() ? Description.StackSize :
		Item->second.StackSize.value_or(Description.StackSize);
	if (StackSize > 1)
	{
		return EQueryKind::None;
	}
	constexpr uint32 SelectedPlayerFlag = 1u << 3;
	if ((Description.DescriptionFlags & SelectedPlayerFlag) || Description.PetOwnerId ||
		AcCore::ResolveCombatTarget(World, Selection) == Selection)
	{
		return EQueryKind::Health;
	}
	return World.IsItemOwned(Selection) ? EQueryKind::Mana : EQueryKind::None;
}

bool FAcNativeSelectionQueries::Refresh(const AcCore::FShadowState& World, uint32 Selection)
{
	const auto Object = World.GetObjects().find(Selection);
	const uint32 ObjectId = Object == World.GetObjects().end() ? 0 : Selection;
	const uint16 Instance = ObjectId ? Object->second.Description.Physics.Timestamps[8] : 0;
	const EQueryKind Kind = Classify(World, ObjectId);
	bAttackable = Kind == EQueryKind::Health && AcCore::ResolveCombatTarget(World, ObjectId) == ObjectId;
	if (State.ObjectId == ObjectId && State.Instance == Instance && Desired == Kind)
	{
		return false;
	}
	bHealthStopPending = bHealthStopPending || HealthTarget != 0;
	bManaStopPending = bManaStopPending || ManaTarget != 0;
	State = {ObjectId, Instance};
	Desired = Kind;
	bManaFailed = false;
	return true;
}

std::vector<uint8> FAcNativeSelectionQueries::TakeAction(uint32 Sequence, double Now, double HealthInterval)
{
	if (HealthTarget && (bHealthStopPending || Desired != EQueryKind::Health || HealthTarget != State.ObjectId || HealthInstance != State.Instance))
	{
		HealthTarget = 0;
		bHealthStopPending = false;
		return AcCore::EncodeQueryHealth(Sequence, 0);
	}
	const bool bDead = State.bHealthValid && State.HealthFraction <= 0.0f;
	const bool bHealthDue = HealthInterval > 0.0 && bAttackable && !bDead && Now - HealthQueriedAt >= HealthInterval;
	uint32 ItemId = 0;
	if (ManaTarget && (bManaStopPending || Desired != EQueryKind::Mana || bManaFailed || ManaTarget != State.ObjectId || ManaInstance != State.Instance))
	{
		ManaTarget = 0;
		bManaStopPending = false;
	}
	else if (Desired == EQueryKind::Health && (!HealthTarget || bHealthDue))
	{
		HealthTarget = State.ObjectId;
		HealthInstance = State.Instance;
		HealthQueriedAt = Now;
		return AcCore::EncodeQueryHealth(Sequence, HealthTarget);
	}
	else if (Desired == EQueryKind::Mana && !bManaFailed && !ManaTarget)
	{
		ManaTarget = State.ObjectId;
		ManaInstance = State.Instance;
		ItemId = ManaTarget;
	}
	else
	{
		return {};
	}
	const std::array<uint8, 16> Message = AcCore::EncodeQueryItemMana(Sequence, ItemId);
	return {Message.begin(), Message.end()};
}

bool FAcNativeSelectionQueries::ApplyHealth(uint32 ObjectId, float Fraction, std::optional<float>& OutHealth)
{
	if (!HealthTarget || bHealthStopPending || ObjectId != State.ObjectId || HealthTarget != ObjectId ||
		HealthInstance != State.Instance || Desired != EQueryKind::Health)
	{
		return false;
	}
	const bool bValid = std::isfinite(Fraction);
	if (bValid && Fraction >= 0.0f && Fraction <= 1.0f)
	{
		OutHealth = Fraction;
	}
	const float Value = bValid ? std::clamp(Fraction, 0.0f, 1.0f) : 0.0f;
	const bool bChanged = State.bHealthValid != bValid || State.HealthFraction != Value;
	State.bHealthValid = bValid;
	State.HealthFraction = Value;
	return bChanged;
}

bool FAcNativeSelectionQueries::ApplyMana(uint32 ObjectId, float Fraction, bool bSucceeded)
{
	if (!ManaTarget || bManaStopPending || ObjectId != State.ObjectId || ManaTarget != ObjectId ||
		ManaInstance != State.Instance || Desired != EQueryKind::Mana || bManaFailed)
	{
		return false;
	}
	bManaFailed = !bSucceeded;
	bManaStopPending = !bSucceeded;
	const bool bValid = bSucceeded;
	const float Value = bValid && std::isfinite(Fraction) ? std::clamp(Fraction, 0.0f, 1.0f) : 0.0f;
	const bool bChanged = State.bManaValid != bValid || State.ManaFraction != Value;
	State.bManaValid = bValid;
	State.ManaFraction = Value;
	return bChanged;
}

bool FAcNativeSelectionQueries::Observe(const AcCore::FInboundMessage& Message, uint32 PlayerId,
	std::optional<float>& OutHealth)
{
	OutHealth.reset();
	if (const AcCore::FMagicCombatEvent* Event = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload))
	{
		if (Event->Envelope && Event->Envelope->ObjectId != PlayerId)
		{
			return false;
		}
		if (const AcCore::FQueryHealthResponse* Health = std::get_if<AcCore::FQueryHealthResponse>(&Event->Payload))
		{
			return ApplyHealth(Health->TargetId, Health->HealthFraction, OutHealth);
		}
	}
	if (const AcCore::FItemManaResponse* Mana = std::get_if<AcCore::FItemManaResponse>(&Message.Payload))
	{
		if (!Mana->Envelope || Mana->Envelope->ObjectId == PlayerId)
		{
			return ApplyMana(Mana->ItemId, Mana->ManaFraction, Mana->WireSuccess != 0);
		}
	}
	return false;
}
