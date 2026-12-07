#pragma once

#include "Containers/Array.h"

// Re-encode numeric observations from the test ACE session. Session captures stay local.
// This fixture has its own envelope identities and omits options, names, and inventory.
namespace AcRecordedCharacter
{
	inline constexpr uint32 Player = 0x50001234u;

	template <typename ValueType>
	inline void Append(TArray<uint8>& Message, const ValueType& Value)
	{
		Message.Append(reinterpret_cast<const uint8*>(&Value), static_cast<int32>(sizeof(Value)));
	}

	inline TArray<uint8> GameEvent(uint32 Sequence, uint32 Type)
	{
		TArray<uint8> Message;
		Append(Message, uint32{0xF7B0});
		Append(Message, Player);
		Append(Message, Sequence);
		Append(Message, Type);
		return Message;
	}

	inline TArray<uint8> Login()
	{
		TArray<uint8> Message = GameEvent(1, 0x13);
		const uint32 Words[] = {
			0x81, 11, // Base property mask and weenie type.
			0x00080004, 5, 2272, 24, 4, 25, 5, 326, 1, // Four integer properties.
			0x00080002, 1, 11181, 0, 2, 11181, 0, // Total and unassigned experience.
			3, 0, 0x1FF, // Attributes and skills, no database identity.
			0, 100, 0, 0, 40, 0, 0, 50, 0, // Strength, endurance and quickness.
			0, 100, 0, 0, 20, 0, 0, 20, 0, // Coordination, focus and self.
			0, 0, 0, 20, 0, 0, 0, 40, 0, 0, 0, 20, // Health, stamina and mana.
			0x00080001, 6, 0x00010000, 3, 0, 10, 0, 0, 0, // Specialized Melee Defense.
			0, 0, 0, 0, 0, // Options, favorites, inventory and equipment.
		};
		Append(Message, Words);
		return Message;
	}

	template <typename ValueType>
	inline TArray<uint8> PrivateQuality(uint32 Opcode, uint8 Stamp, uint32 Property, ValueType Value)
	{
		TArray<uint8> Message;
		Append(Message, Opcode);
		Append(Message, Stamp);
		Append(Message, Property);
		Append(Message, Value);
		return Message;
	}

	inline TArray<uint8> Enchantment(uint32 Sequence, uint32 Id, uint16 Category, uint32 Power,
		double Duration, uint32 Modifier, uint32 Key, float Value)
	{
		TArray<uint8> Message = GameEvent(Sequence, 0x02C2);
		Append(Message, Id);
		Append(Message, Category);
		Append(Message, uint16{1});
		Append(Message, Power);
		Append(Message, 0.0);
		Append(Message, Duration);
		Append(Message, uint32{0});
		Append(Message, 0.0f);
		Append(Message, 0.0f);
		Append(Message, 0.0);
		Append(Message, Modifier);
		Append(Message, Key);
		Append(Message, Value);
		Append(Message, uint32{0});
		return Message;
	}
}
