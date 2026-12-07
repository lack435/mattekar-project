// Engine-free. Implements re/wire/routine-callbacks.md.
#include "AcCore/AcRoutineCallbacks.h"

#include "AcCore/AcByteReader.h"
#include "AcGameEventReader.h"
#include "AcPackableTableReader.h"

#include <cstring>
#include <utility>

namespace AcCore
{
	static std::array<uint8_t, 16> EncodeObjectQuery(uint32_t Sequence, uint32_t ActionType, uint32_t ObjectId)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, ActionType, ObjectId};
		std::array<uint8_t, sizeof(Words)> Message{};
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}

	std::array<uint8_t, 16> EncodeAppraise(uint32_t Sequence, uint32_t ObjectId)
	{
		return EncodeObjectQuery(Sequence, 0x00C8u, ObjectId);
	}

	std::array<uint8_t, 16> EncodeQueryItemMana(uint32_t Sequence, uint32_t ObjectId)
	{
		return EncodeObjectQuery(Sequence, 0x0263u, ObjectId);
	}

	static bool ReadSpellIds(FByteReader& Reader, std::vector<uint32_t>& OutIds)
	{
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / sizeof(uint32_t))
		{
			return false;
		}
		OutIds.resize(Count);
		for (uint32_t& Id : OutIds)
		{
			Reader.ReadU32(Id);
		}
		return true;
	}

	static bool ReadArmor(FByteReader& Reader, FAppraisalArmorProfile& OutArmor)
	{
		return Reader.ReadF32(OutArmor.Slash) && Reader.ReadF32(OutArmor.Pierce)
			&& Reader.ReadF32(OutArmor.Bludgeon) && Reader.ReadF32(OutArmor.Cold)
			&& Reader.ReadF32(OutArmor.Fire) && Reader.ReadF32(OutArmor.Acid)
			&& Reader.ReadF32(OutArmor.Nether) && Reader.ReadF32(OutArmor.Electric);
	}

	static bool ReadCreature(FByteReader& Reader, FAppraisalCreatureProfile& OutCreature)
	{
		if (!Reader.ReadU32(OutCreature.WireFlags) || !Reader.ReadU32(OutCreature.Health)
			|| !Reader.ReadU32(OutCreature.MaxHealth))
		{
			return false;
		}
		if ((OutCreature.WireFlags & 0x08u) != 0u)
		{
			Reader.ReadU32(OutCreature.Strength);
			Reader.ReadU32(OutCreature.Endurance);
			Reader.ReadU32(OutCreature.Quickness);
			Reader.ReadU32(OutCreature.Coordination);
			Reader.ReadU32(OutCreature.Focus);
			Reader.ReadU32(OutCreature.Self);
			Reader.ReadU32(OutCreature.Stamina);
			Reader.ReadU32(OutCreature.Mana);
			Reader.ReadU32(OutCreature.MaxStamina);
			Reader.ReadU32(OutCreature.MaxMana);
		}
		if ((OutCreature.WireFlags & 0x01u) != 0u)
		{
			Reader.ReadU32(OutCreature.EnchantmentBits);
		}
		return !Reader.HasFailed();
	}

	static bool ReadWeapon(FByteReader& Reader, FAppraisalWeaponProfile& OutWeapon)
	{
		return Reader.ReadU32(OutWeapon.DamageType) && Reader.ReadI32(OutWeapon.WeaponTime)
			&& Reader.ReadU32(OutWeapon.Skill) && Reader.ReadI32(OutWeapon.Damage)
			&& Reader.ReadF64(OutWeapon.DamageVariance) && Reader.ReadF64(OutWeapon.DamageModifier)
			&& Reader.ReadF64(OutWeapon.Length) && Reader.ReadF64(OutWeapon.MaxVelocity)
			&& Reader.ReadF64(OutWeapon.Offense) && Reader.ReadI32(OutWeapon.MaxVelocityEstimated);
	}

	static bool ReadHook(FByteReader& Reader, FAppraisalHookProfile& OutHook)
	{
		return Reader.ReadU32(OutHook.Flags) && Reader.ReadU32(OutHook.ValidLocations)
			&& Reader.ReadU32(OutHook.AmmoType);
	}

	static bool ReadAppraisalProfile(FByteReader& Reader, FAppraisalProfile& OutProfile)
	{
		const uint32_t& Mask = OutProfile.WireMask;
		if (!Reader.ReadU32(OutProfile.WireMask) || !Reader.ReadI32(OutProfile.WireSuccess)
			|| !ReadOptionalPackableTable(Reader, Mask, 0x0001u, OutProfile.Integers)
			|| !ReadOptionalPackableTable(Reader, Mask, 0x2000u, OutProfile.LongIntegers)
			|| !ReadOptionalPackableTable(Reader, Mask, 0x0002u, OutProfile.WireBooleans)
			|| !ReadOptionalPackableTable(Reader, Mask, 0x0004u, OutProfile.Floats)
			|| !ReadOptionalPackableTable(Reader, Mask, 0x0008u, OutProfile.Strings, ReadPackableName, 4u)
			|| !ReadOptionalPackableTable(Reader, Mask, 0x1000u, OutProfile.DataIds))
		{
			return false;
		}
		if (((Mask & 0x0010u) != 0u && !ReadSpellIds(Reader, OutProfile.Spells))
			|| ((Mask & 0x0080u) != 0u && !ReadArmor(Reader, OutProfile.Armor.emplace()))
			|| ((Mask & 0x0100u) != 0u && !ReadCreature(Reader, OutProfile.Creature.emplace()))
			|| ((Mask & 0x0020u) != 0u && !ReadWeapon(Reader, OutProfile.Weapon.emplace()))
			|| ((Mask & 0x0040u) != 0u && !ReadHook(Reader, OutProfile.Hook.emplace())))
		{
			return false;
		}
		if ((Mask & 0x0200u) != 0u)
		{
			Reader.ReadU32(OutProfile.ArmorEnchantmentBits);
		}
		if ((Mask & 0x0800u) != 0u)
		{
			Reader.ReadU32(OutProfile.WeaponEnchantmentBits);
		}
		if ((Mask & 0x0400u) != 0u)
		{
			Reader.ReadU32(OutProfile.ResistanceEnchantmentBits);
		}
		if ((Mask & 0x4000u) != 0u)
		{
			for (int32_t& Value : OutProfile.BaseArmor)
			{
				Reader.ReadI32(Value);
			}
		}
		return !Reader.HasFailed();
	}

	bool DecodeGameEvent01C8(const uint8_t* Message, size_t Size, FGameEvent01C8& OutMessage)
	{
		OutMessage = {};
		FByteReader Reader(Message, Size);
		FGameEvent01C8 Decoded{};
		if (!ReadGameEventType(Reader, GameEvent01C8Type, Decoded.Envelope) || !Reader.ReadU32(Decoded.WireWord))
		{
			return false;
		}
		OutMessage = Decoded;
		return true;
	}

	bool DecodeReturnPing(const uint8_t* Message, size_t Size)
	{
		FByteReader Reader(Message, Size);
		std::optional<FGameEventEnvelope> Envelope;
		return ReadGameEventType(Reader, ReturnPingEventType, Envelope);
	}

	bool DecodeAppraiseDone(const uint8_t* Message, size_t Size)
	{
		FByteReader Reader(Message, Size);
		std::optional<FGameEventEnvelope> Envelope;
		uint32_t ObjectId = 0;
		return ReadGameEventType(Reader, AppraiseDoneEventType, Envelope) && Reader.ReadU32(ObjectId);
	}

	bool DecodeAppraisalResponse(const uint8_t* Message, size_t Size, FAppraisalResponse& OutMessage)
	{
		OutMessage = {};
		FByteReader Reader(Message, Size);
		FAppraisalResponse Decoded{};
		if (!ReadGameEventType(Reader, AppraisalResponseEventType, Decoded.Envelope)
			|| !Reader.ReadU32(Decoded.ObjectId) || !ReadAppraisalProfile(Reader, Decoded.Profile))
		{
			return false;
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	bool DecodeItemManaResponse(const uint8_t* Message, size_t Size, FItemManaResponse& OutMessage)
	{
		OutMessage = {};
		FByteReader Reader(Message, Size);
		FItemManaResponse Decoded{};
		if (!ReadGameEventType(Reader, ItemManaResponseEventType, Decoded.Envelope)
			|| !Reader.ReadU32(Decoded.ItemId) || !Reader.ReadF32(Decoded.ManaFraction)
			|| !Reader.ReadI32(Decoded.WireSuccess))
		{
			return false;
		}
		OutMessage = Decoded;
		return true;
	}
}
