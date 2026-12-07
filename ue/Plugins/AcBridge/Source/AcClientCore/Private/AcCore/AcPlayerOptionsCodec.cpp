#include "AcPlayerOptionsCodec.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcPackableList.h"
#include "AcPackableTableReader.h"
#include "AcPackedText.h"

#include <algorithm>
#include <array>
#include <limits>
#include <set>
#include <string>

namespace AcCore
{
	static bool ReadShortcut(FByteReader& Reader, FPlayerDescriptionShortcut& OutShortcut)
	{
		return ReadPackableScalar(Reader, OutShortcut.Slot)
			&& Reader.ReadU32(OutShortcut.ObjectId)
			&& Reader.ReadU32(OutShortcut.SpellId);
	}

	static size_t GetFavoriteListCount(uint32_t Mask)
	{
		if ((Mask & 0x004u) != 0)
		{
			return 5;
		}
		if ((Mask & 0x010u) != 0)
		{
			return 7;
		}
		if ((Mask & 0x400u) != 0)
		{
			return 8;
		}
		return 1;
	}

	template <typename ValueType>
	static bool ReadOptionTable(FByteReader& Reader, uint32_t Mask, uint32_t Flag,
		FPlayerDescriptionOptionTable<ValueType>& OutTable,
		bool (*ReadValue)(FByteReader&, ValueType&) = ReadPackableScalar<ValueType>,
		size_t MinimumValueSize = sizeof(ValueType))
	{
		return !(Mask & Flag) || ReadPackableTable(Reader, MinimumValueSize, ReadValue, OutTable, &OutTable.InsertionOrder);
	}

	static bool ReadGenericOptions(FByteReader& Reader, FPlayerDescriptionOptionData& OutOptions)
	{
		uint32_t& Mask = OutOptions.WireMask;
		return Reader.ReadU32(Mask)
			&& ReadOptionTable(Reader, Mask, 0x1u, OutOptions.Integers)
			&& ReadOptionTable(Reader, Mask, 0x2u, OutOptions.WireBooleans)
			&& ReadOptionTable(Reader, Mask, 0x4u, OutOptions.Floats)
			&& ReadOptionTable(Reader, Mask, 0x8u, OutOptions.Strings, ReadPackableName, 4u);
	}

	bool ReadPlayerOptions(FByteReader& Reader, FPlayerDescriptionOptions& OutOptions)
	{
		constexpr uint32_t HasGameplayPropertyArchive = 0x200u;
		uint32_t& Mask = OutOptions.WireMask;
		if (!Reader.ReadU32(Mask) || !Reader.ReadU32(OutOptions.PrimaryOptions)
			|| ((Mask & 0x001u) != 0 && !ReadPackableList(Reader, 12u, ReadShortcut, OutOptions.WireShortcuts)))
		{
			return false;
		}

		const size_t FavoriteListCount = GetFavoriteListCount(Mask);
		for (size_t Index = 0; Index < FavoriteListCount; ++Index)
		{
			if (!ReadPackableList(Reader, sizeof(uint32_t), ReadPackableScalar<uint32_t>, OutOptions.SpellFavorites[Index]))
			{
				return false;
			}
		}

		return ReadOptionTable(Reader, Mask, 0x008u, OutOptions.DesiredComponents)
			&& ((Mask & 0x020u) == 0 || Reader.ReadU32(OutOptions.SpellbookFilters))
			&& ((Mask & 0x040u) == 0 || Reader.ReadU32(OutOptions.SecondaryOptions))
			&& ((Mask & 0x080u) == 0 || ReadPackableName(Reader, OutOptions.LegacyTimestampFormat.emplace()))
			&& ((Mask & 0x100u) == 0 || ReadGenericOptions(Reader, OutOptions.GenericOptions))
			&& ((Mask & HasGameplayPropertyArchive) == 0 || ReadGameplayOptionsArchive(Reader, OutOptions.GameplayOptions.emplace()))
			&& Reader.AlignToFour();
	}

	template <typename ValueType>
	static bool AppendOptionValue(std::vector<uint8_t>& Bytes, const ValueType& Value)
	{
		AppendPackedValue(Bytes, Value);
		return true;
	}

	static bool AppendOptionValue(std::vector<uint8_t>& Bytes, const FPackedName& Value)
	{
		if (Value.bWireHadTrailingNull)
		{
			std::string Text = Value.Text;
			Text.push_back('\0');
			return AppendPackedText(Bytes, Text);
		}
		return AppendPackedText(Bytes, Value.Text);
	}

	template <typename ValueType>
	static bool AppendOptionsTable(std::vector<uint8_t>& Bytes, const FPlayerDescriptionOptionTable<ValueType>& Table)
	{
		const uint16_t Buckets = Table.WireBucketCount;
		if (Table.Entries.size() > (std::numeric_limits<uint16_t>::max)() || (!Buckets && !Table.Entries.empty()))
		{
			return false;
		}
		AppendPackedValue(Bytes, static_cast<uint16_t>(Table.Entries.size()));
		AppendPackedValue(Bytes, Buckets);

		using EntryType = typename std::map<uint32_t, ValueType>::value_type;
		std::vector<const EntryType*> Entries;
		Entries.reserve(Table.Entries.size());
		std::set<uint32_t> Included;
		for (auto Key = Table.InsertionOrder.rbegin(); Key != Table.InsertionOrder.rend(); ++Key)
		{
			const auto Entry = Table.Entries.find(*Key);
			if (Entry != Table.Entries.end() && Included.insert(*Key).second)
			{
				Entries.push_back(&*Entry);
			}
		}
		for (const EntryType& Entry : Table.Entries)
		{
			if (Included.find(Entry.first) == Included.end())
			{
				Entries.push_back(&Entry);
			}
		}
		std::stable_sort(Entries.begin(), Entries.end(), [Buckets](const EntryType* Left, const EntryType* Right)
		{
			return Left->first % Buckets < Right->first % Buckets;
		});
		for (const EntryType* Entry : Entries)
		{
			AppendPackedValue(Bytes, Entry->first);
			if (!AppendOptionValue(Bytes, Entry->second))
			{
				return false;
			}
		}
		return true;
	}

	static bool AppendGenericOptions(std::vector<uint8_t>& Bytes, const FPlayerDescriptionOptionData& Options)
	{
		const uint32_t Mask = (Options.WireMask & 0x0fu)
			| (Options.Integers.Entries.empty() ? 0u : 1u)
			| (Options.WireBooleans.Entries.empty() ? 0u : 2u)
			| (Options.Floats.Entries.empty() ? 0u : 4u)
			| (Options.Strings.Entries.empty() ? 0u : 8u);
		AppendPackedValue(Bytes, Mask);
		return (!(Mask & 1u) || AppendOptionsTable(Bytes, Options.Integers))
			&& (!(Mask & 2u) || AppendOptionsTable(Bytes, Options.WireBooleans))
			&& (!(Mask & 4u) || AppendOptionsTable(Bytes, Options.Floats))
			&& (!(Mask & 8u) || AppendOptionsTable(Bytes, Options.Strings));
	}

	bool AppendPlayerOptions(std::vector<uint8_t>& Bytes, const FPlayerDescriptionOptions& Options)
	{
		constexpr uint32_t ShortcutFlag = 0x001u;
		constexpr uint32_t DesiredComponentsFlag = 0x008u;
		constexpr uint32_t GenericOptionsFlag = 0x100u;
		constexpr uint32_t GameplayArchiveFlag = 0x200u;
		std::array<const FPlayerDescriptionShortcut*, ItemShortcutSlotCount> Slots{};
		for (const FPlayerDescriptionShortcut& Shortcut : Options.WireShortcuts)
		{
			if (Shortcut.Slot >= 0 && Shortcut.Slot < ItemShortcutSlotCount)
			{
				Slots[Shortcut.Slot] = &Shortcut;
			}
		}
		const auto ShortcutCount = static_cast<int32_t>(std::count_if(Slots.begin(), Slots.end(),
			[](const FPlayerDescriptionShortcut* Shortcut) { return Shortcut != nullptr; }));
		const FPlayerDescriptionOptionData& Generic = Options.GenericOptions;
		const uint32_t Mask = 0x460u | (Options.WireMask & (ShortcutFlag | DesiredComponentsFlag | GenericOptionsFlag))
			| (ShortcutCount ? ShortcutFlag : 0u)
			| (!Options.DesiredComponents.Entries.empty() ? DesiredComponentsFlag : 0u)
			| ((Generic.WireMask || !Generic.Integers.Entries.empty() || !Generic.WireBooleans.Entries.empty()
				|| !Generic.Floats.Entries.empty() || !Generic.Strings.Entries.empty()) ? GenericOptionsFlag : 0u)
			| (Options.GameplayOptions && !Options.GameplayOptions->Properties.Entries.empty() ? GameplayArchiveFlag : 0u);
		AppendPackedValue(Bytes, Mask);
		AppendPackedValue(Bytes, Options.PrimaryOptions);
		if (Mask & ShortcutFlag)
		{
			AppendPackedValue(Bytes, ShortcutCount);
			for (const FPlayerDescriptionShortcut* Shortcut : Slots)
			{
				if (Shortcut)
				{
					AppendPackedValue(Bytes, Shortcut->Slot);
					AppendPackedValue(Bytes, Shortcut->ObjectId);
					AppendPackedValue(Bytes, Shortcut->SpellId);
				}
			}
		}
		for (const std::vector<uint32_t>& Favorites : Options.SpellFavorites)
		{
			if (Favorites.size() > static_cast<size_t>((std::numeric_limits<int32_t>::max)()))
			{
				return false;
			}
			AppendPackedValue(Bytes, static_cast<int32_t>(Favorites.size()));
			for (uint32_t SpellId : Favorites)
			{
				AppendPackedValue(Bytes, SpellId);
			}
		}
		if ((Mask & DesiredComponentsFlag) && !AppendOptionsTable(Bytes, Options.DesiredComponents))
		{
			return false;
		}
		AppendPackedValue(Bytes, Options.SpellbookFilters);
		AppendPackedValue(Bytes, Options.SecondaryOptions);
		if (((Mask & GenericOptionsFlag) && !AppendGenericOptions(Bytes, Generic))
			|| ((Mask & GameplayArchiveFlag) && !AppendGameplayOptionsArchive(Bytes, *Options.GameplayOptions, false)))
		{
			return false;
		}
		Bytes.resize(Bytes.size() + (4u - Bytes.size() % 4u) % 4u, 0u);
		return true;
	}
}
