// Engine-free. Implements re/wire/magic-combat-events.md.
#include "AcCore/AcMagicCombatEvents.h"

#include "AcCore/AcByteReader.h"
#include "AcEnchantmentReader.h"
#include "AcPackableList.h"
#include "AcPackedText.h"

#include <cstring>
#include <initializer_list>
#include <utility>

namespace AcCore
{
	static bool ReadEnchantmentId(FByteReader& Reader, uint32_t& OutId)
	{
		return Reader.ReadU32(OutId);
	}

	static bool ReadHit(FByteReader& Reader, bool bIsDefender, FCombatHit& OutHit)
	{
		return ReadPackedText(Reader, OutHit.OtherName)
			&& Reader.ReadU32(OutHit.DamageType)
			&& Reader.ReadF64(OutHit.DamageFraction)
			&& Reader.ReadI32(OutHit.DamageAmount)
			&& (!bIsDefender || Reader.ReadI32(OutHit.HitPart.emplace()))
			&& Reader.ReadI32(OutHit.WireCritical)
			&& Reader.ReadU32(OutHit.WireAttackConditions);
	}

	static bool ReadEventPayload(FByteReader& Reader, FMagicCombatEvent& OutEvent)
	{
		switch (OutEvent.Type)
		{
		case EMagicCombatEventType::UpdateSpell:
		case EMagicCombatEventType::RemoveSpell:
			return Reader.ReadU32(OutEvent.Payload.emplace<FSpellbookChange>().SpellId);
		case EMagicCombatEventType::UpdateEnchantment:
			return ReadEnchantment(Reader, OutEvent.Payload.emplace<FPlayerDescriptionEnchantment>());
		case EMagicCombatEventType::UpdateMultipleEnchantments:
			return ReadEnchantmentList(Reader, OutEvent.Payload.emplace<std::vector<FPlayerDescriptionEnchantment>>());
		case EMagicCombatEventType::RemoveEnchantment:
		case EMagicCombatEventType::DispelEnchantment:
			return Reader.ReadU32(OutEvent.Payload.emplace<FEnchantmentRemoval>().EnchantmentId);
		case EMagicCombatEventType::RemoveMultipleEnchantments:
		case EMagicCombatEventType::DispelMultipleEnchantments:
			return ReadPackableList(Reader, sizeof(uint32_t), ReadEnchantmentId,
				OutEvent.Payload.emplace<std::vector<uint32_t>>());
		case EMagicCombatEventType::CommenceAttack:
		case EMagicCombatEventType::PurgeEnchantments:
		case EMagicCombatEventType::PurgeBadEnchantments:
			return true;
		case EMagicCombatEventType::AttackDone:
			return Reader.ReadU32(OutEvent.Payload.emplace<FAttackDone>().WireStatus);
		case EMagicCombatEventType::AttackerNotification:
		case EMagicCombatEventType::DefenderNotification:
			return ReadHit(Reader, OutEvent.Type == EMagicCombatEventType::DefenderNotification,
				OutEvent.Payload.emplace<FCombatHit>());
		case EMagicCombatEventType::PlayerDeath:
		{
			if (!ReadPackedText(Reader, OutEvent.Payload.emplace<std::string>()))
			{
				return false;
			}
			uint32_t VictimId = 0;
			if (Reader.ReadU32(VictimId))
			{
				OutEvent.VictimId = VictimId;
				uint32_t KillerId = 0;
				if (Reader.ReadU32(KillerId))
				{
					OutEvent.KillerId = KillerId;
				}
			}
			return true;
		}
		case EMagicCombatEventType::EvasionAttackerNotification:
		case EMagicCombatEventType::EvasionDefenderNotification:
		case EMagicCombatEventType::VictimNotification:
		case EMagicCombatEventType::KillerNotification:
			return ReadPackedText(Reader, OutEvent.Payload.emplace<std::string>());
		case EMagicCombatEventType::QueryHealthResponse:
		{
			FQueryHealthResponse& Health = OutEvent.Payload.emplace<FQueryHealthResponse>();
			return Reader.ReadU32(Health.TargetId) && Reader.ReadF32(Health.HealthFraction);
		}
		default:
			return false;
		}
	}

	bool DecodeMagicCombatEvent(const uint8_t* Message, size_t Size, FMagicCombatEvent& OutEvent)
	{
		OutEvent = {};
		FByteReader Header(Message, Size);
		uint32_t Type = 0;
		if (!Header.ReadU32(Type))
		{
			return false;
		}

		FMagicCombatEvent Event{};
		size_t PayloadOffset = Header.GetPosition();
		if (Type == GameEventMessageType)
		{
			FGameEventEnvelope& Envelope = Event.Envelope.emplace();
			if (!DecodeGameEventEnvelope(Message, Size, Envelope))
			{
				return false;
			}
			Type = Envelope.EventType;
			PayloadOffset = 16;
		}
		Event.Type = static_cast<EMagicCombatEventType>(Type);
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		if (!ReadEventPayload(Reader, Event))
		{
			return false;
		}
		OutEvent = std::move(Event);
		return true;
	}

	static bool ReadActionPayload(FByteReader& Reader, FMagicCombatAction& OutAction)
	{
		switch (OutAction.Type)
		{
		case EMagicCombatActionType::CastUntargetedSpell:
		case EMagicCombatActionType::RemoveSpell:
			return Reader.ReadU32(OutAction.Payload.emplace<FSpellbookChange>().SpellId);
		case EMagicCombatActionType::CastTargetedSpell:
		{
			FTargetedSpell& Spell = OutAction.Payload.emplace<FTargetedSpell>();
			return Reader.ReadU32(Spell.TargetId) && Reader.ReadU32(Spell.SpellId);
		}
		case EMagicCombatActionType::TargetedMeleeAttack:
		case EMagicCombatActionType::TargetedMissileAttack:
		{
			FTargetedAttack& Attack = OutAction.Payload.emplace<FTargetedAttack>();
			return Reader.ReadU32(Attack.TargetId) && Reader.ReadU32(Attack.AttackHeight)
				&& Reader.ReadF32(Attack.Power);
		}
		case EMagicCombatActionType::CancelAttack:
			return true;
		case EMagicCombatActionType::ChangeCombatMode:
			return Reader.ReadU32(OutAction.Payload.emplace<FCombatModeChange>().Mode);
		case EMagicCombatActionType::QueryHealth:
			return Reader.ReadU32(OutAction.Payload.emplace<FQueryHealth>().TargetId);
		default:
			return false;
		}
	}

	bool DecodeMagicCombatAction(const uint8_t* Message, size_t Size, FMagicCombatAction& OutAction)
	{
		OutAction = {};
		FGameActionEnvelope Envelope{};
		if (!DecodeGameActionEnvelope(Message, Size, Envelope))
		{
			return false;
		}

		FMagicCombatAction Action{};
		Action.Type = static_cast<EMagicCombatActionType>(Envelope.ActionType);
		Action.Sequence = Envelope.Sequence;
		constexpr size_t PayloadOffset = 12;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		if (!ReadActionPayload(Reader, Action))
		{
			return false;
		}
		OutAction = Action;
		return true;
	}

	static std::vector<uint8_t> EncodeAction(uint32_t Sequence, EMagicCombatActionType Type,
		std::initializer_list<uint32_t> Payload = {})
	{
		const uint32_t Envelope[] = {GameActionMessageType, Sequence, static_cast<uint32_t>(Type)};
		std::vector<uint8_t> Message(sizeof(Envelope) + Payload.size() * sizeof(uint32_t));
		std::memcpy(Message.data(), Envelope, sizeof(Envelope));
		if (Payload.size() != 0)
		{
			std::memcpy(Message.data() + sizeof(Envelope), Payload.begin(), Payload.size() * sizeof(uint32_t));
		}
		return Message;
	}

	std::vector<uint8_t> EncodeCastUntargetedSpell(uint32_t Sequence, uint32_t SpellId)
	{
		return EncodeAction(Sequence, EMagicCombatActionType::CastUntargetedSpell, {SpellId});
	}

	std::vector<uint8_t> EncodeCastTargetedSpell(uint32_t Sequence, uint32_t TargetId, uint32_t SpellId)
	{
		return EncodeAction(Sequence, EMagicCombatActionType::CastTargetedSpell, {TargetId, SpellId});
	}

	std::vector<uint8_t> EncodeRemoveSpell(uint32_t Sequence, uint32_t SpellId)
	{
		return EncodeAction(Sequence, EMagicCombatActionType::RemoveSpell, {SpellId});
	}

	static std::vector<uint8_t> EncodeAttack(uint32_t Sequence, EMagicCombatActionType Type, const FTargetedAttack& Attack)
	{
		uint32_t PowerBits = 0;
		std::memcpy(&PowerBits, &Attack.Power, sizeof(PowerBits));
		return EncodeAction(Sequence, Type, {Attack.TargetId, Attack.AttackHeight, PowerBits});
	}

	std::vector<uint8_t> EncodeTargetedMeleeAttack(uint32_t Sequence, const FTargetedAttack& Attack)
	{
		return EncodeAttack(Sequence, EMagicCombatActionType::TargetedMeleeAttack, Attack);
	}

	std::vector<uint8_t> EncodeTargetedMissileAttack(uint32_t Sequence, const FTargetedAttack& Attack)
	{
		return EncodeAttack(Sequence, EMagicCombatActionType::TargetedMissileAttack, Attack);
	}

	std::vector<uint8_t> EncodeCancelAttack(uint32_t Sequence)
	{
		return EncodeAction(Sequence, EMagicCombatActionType::CancelAttack);
	}

	std::vector<uint8_t> EncodeChangeCombatMode(uint32_t Sequence, uint32_t Mode)
	{
		return EncodeAction(Sequence, EMagicCombatActionType::ChangeCombatMode, {Mode});
	}

	std::vector<uint8_t> EncodeQueryHealth(uint32_t Sequence, uint32_t TargetId)
	{
		return EncodeAction(Sequence, EMagicCombatActionType::QueryHealth, {TargetId});
	}
}
