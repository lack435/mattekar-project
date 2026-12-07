#pragma once

#include "Containers/Array.h"

// Inventory records re-encoded from the retail ACE session for #5290.
// The fixture uses new object IDs and omits unrelated login and world records.
namespace AcRecordedInventory
{
	inline constexpr uint32 Player = 0x50001234u;
	inline constexpr uint32 Pack = 0x80000010u;
	inline constexpr uint32 Boots = 0x80000011u;
	inline constexpr uint32 Elixir = 0x80000012u;
	inline constexpr uint32 SplitElixir = 0x80000013u;
	inline constexpr uint32 Bar = 0x80000014u;
	inline constexpr uint32 Token = 0x80000015u;
	inline constexpr uint32 Key = 0x80000016u;
	inline constexpr uint32 Purchase = 0x80000017u;
	inline constexpr uint32 Recipient = 0x80000018u;
	inline constexpr uint32 Dart = 0x80000019u;

	template <typename ValueType>
	inline void Append(TArray<uint8>& Message, const ValueType& Value)
	{
		Message.Append(reinterpret_cast<const uint8*>(&Value), static_cast<int32>(sizeof(Value)));
	}

	inline TArray<uint8> Login()
	{
		TArray<uint8> Message;
		const uint32 Words[] = {
			0xF7B0, Player, 1, 0x13,
			1, 11, 0x00080001, 5, 2266, // Burden at the start of the UI comparison.
			1, 0, 1, 0, 100, 0, // Attribute cache with only Strength.
			0, 0, 0, // Options and favorites.
			4, Elixir, 0, Bar, 0, Token, 0, Pack, 1,
			1, Boots, 0x180, 65536,
		};
		Append(Message, Words);
		return Message;
	}

	inline TArray<uint8> Stack(uint8 Stamp, uint32 Item, uint32 Count, uint32 Value)
	{
		TArray<uint8> Message;
		Append(Message, uint32{0x0197});
		Append(Message, Stamp);
		Append(Message, Item);
		Append(Message, Count);
		Append(Message, Value);
		return Message;
	}

	inline TArray<uint8> Burden(uint8 Stamp, uint32 Weight)
	{
		TArray<uint8> Message;
		Append(Message, uint32{0x02CD});
		Append(Message, Stamp);
		Append(Message, uint32{5});
		Append(Message, Weight);
		return Message;
	}
}
