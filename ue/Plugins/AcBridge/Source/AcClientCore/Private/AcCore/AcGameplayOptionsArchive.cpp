#include "AcCore/AcPlayerStateActions.h"

#include "AcCore/AcByteReader.h"
#include "AcArchiveHash.h"
#include "AcPackableTableReader.h"
#include "AcPackedText.h"
#include "AcPlayerOptionsCodec.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <set>
#include <utility>

namespace AcCore
{
	static bool ReadArchiveCount(FByteReader& Reader, uint32_t& OutCount, uint8_t& OutWidth)
	{
		uint8_t First = 0;
		if (!Reader.ReadU8(First))
		{
			return false;
		}
		if ((First & 0x80u) == 0)
		{
			OutWidth = 1;
			OutCount = First;
			return true;
		}
		uint8_t Second = 0;
		if (!Reader.ReadU8(Second))
		{
			return false;
		}
		OutCount = (static_cast<uint32_t>(First & 0x3fu) << 8u) | Second;
		if ((First & 0x40u) == 0)
		{
			OutWidth = 2;
			return true;
		}
		uint16_t Low = 0;
		if (!Reader.ReadU16(Low))
		{
			return false;
		}
		OutWidth = 4;
		OutCount = (OutCount << 16u) | Low;
		return true;
	}

	template <typename CharacterType>
	static bool ReadArchiveString(FByteReader& Reader, std::basic_string<CharacterType>& OutString, uint8_t& OutWidth)
	{
		uint32_t Count = 0;
		if (!ReadArchiveCount(Reader, Count, OutWidth) || Count > Reader.GetRemaining() / sizeof(CharacterType))
		{
			return false;
		}
		const size_t Size = static_cast<size_t>(Count) * sizeof(CharacterType);
		const uint8_t* Bytes = nullptr;
		if (!Reader.ReadBytes(Size, Bytes))
		{
			return false;
		}
		OutString.resize(Count);
		std::memcpy(OutString.data(), Bytes, Size);
		return true;
	}

	static bool ReadArchiveTableHeader(FByteReader& Reader, size_t MinimumEntrySize, uint8_t& OutBucketIndex,
		uint32_t& OutCount, uint8_t& OutWidth)
	{
		return Reader.ReadU8(OutBucketIndex) && OutBucketIndex < ArchiveHashBucketCounts.size()
			&& ReadArchiveCount(Reader, OutCount, OutWidth) && OutCount <= Reader.GetRemaining() / MinimumEntrySize;
	}

	constexpr uint32_t MaximumArchiveDepth = 32;

	static bool ReadArchiveStringInfo(FByteReader& Reader, uint32_t Depth, FPlayerDescriptionStringInfo& OutString);

	static bool ReadArchiveVariable(FByteReader& Reader, uint32_t Depth, FPlayerDescriptionStringVariable& OutVariable)
	{
		if (!Reader.ReadU16(OutVariable.AllocationType) || !Reader.ReadU16(OutVariable.WireType)
			|| !Reader.ReadU32(OutVariable.VariableId))
		{
			return false;
		}
		switch (OutVariable.AllocationType)
		{
		case 1:
			return ReadArchiveStringInfo(Reader, Depth, OutVariable.Value.emplace<FPlayerDescriptionStringInfo>());
		case 2: case 3:
			return Reader.ReadF64(OutVariable.Value.emplace<double>())
				&& Reader.ReadU16(OutVariable.Precision)
				&& (OutVariable.AllocationType != 3
					|| (Reader.ReadU8(OutVariable.WireGrouping) && Reader.ReadU16(OutVariable.Base)));
		case 4: case 5:
			return ReadPackableScalar(Reader, OutVariable.Value.emplace<int64_t>());
		case 6: case 7:
			return ReadPackableScalar(Reader, OutVariable.Value.emplace<uint64_t>());
		default:
			return false;
		}
	}

	static bool ReadArchiveStringInfo(FByteReader& Reader, uint32_t Depth, FPlayerDescriptionStringInfo& OutString)
	{
		if (Depth >= MaximumArchiveDepth || !Reader.ReadU8(OutString.WireOverride))
		{
			return false;
		}
		if (OutString.WireOverride == 1)
		{
			if (!ReadArchiveString(Reader, OutString.Literal, OutString.WireLiteralCountWidth))
			{
				return false;
			}
		}
		else if (!Reader.ReadU32(OutString.StringId) || !Reader.ReadU32(OutString.TableId))
		{
			return false;
		}

		uint8_t HasToken = 0;
		if (!Reader.ReadU8(HasToken) || HasToken > 1)
		{
			return false;
		}
		if (HasToken != 0)
		{
			auto& Texts = OutString.TokenTexts.emplace();
			for (size_t Index = 0; Index < Texts.size(); ++Index)
			{
				if (!ReadArchiveString(Reader, Texts[Index], OutString.WireTokenCountWidths[Index]))
				{
					return false;
				}
			}
		}

		uint32_t Count = 0;
		if (!ReadArchiveTableHeader(Reader, 12u, OutString.WireVariableBucketIndex, Count, OutString.WireVariableCountWidth))
		{
			return false;
		}
		std::set<uint32_t> Keys;
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			FPlayerDescriptionStringVariable Variable{};
			if (!Reader.ReadU32(Variable.Key) || !Keys.insert(Variable.Key).second
				|| !ReadArchiveVariable(Reader, Depth + 1, Variable))
			{
				return false;
			}
			OutString.Variables.push_back(std::move(Variable));
		}
		return true;
	}

	static bool ReadGameplayProperties(FByteReader& Reader, uint32_t Depth,
		FPlayerDescriptionGameplayProperties& OutProperties);

	static bool ReadGameplayProperty(FByteReader& Reader, uint32_t Depth, FPlayerDescriptionGameplayProperty& OutProperty)
	{
		if (Depth >= MaximumArchiveDepth || !Reader.ReadU32(OutProperty.Name))
		{
			return false;
		}
		// The wire omits types. These names belong to the gameplay options group in MasterProperty.
		switch (OutProperty.Name)
		{
		case 0:
			return true;
		case 0x000000d2u: case 0x1000008cu:
		{
			uint32_t Count = 0;
			if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / sizeof(uint32_t))
			{
				return false;
			}
			auto& Items = OutProperty.Value.emplace<std::vector<FPlayerDescriptionGameplayProperty>>();
			for (uint32_t Index = 0; Index < Count; ++Index)
			{
				FPlayerDescriptionGameplayProperty Item{};
				if (!ReadGameplayProperty(Reader, Depth + 1, Item))
				{
					return false;
				}
				Items.push_back(std::move(Item));
			}
			return true;
		}
		case 0x000000d3u: case 0x1000008bu:
			return ReadGameplayProperties(Reader, Depth + 1, OutProperty.Value.emplace<FPlayerDescriptionGameplayProperties>());
		case 0x000000d4u: case 0x000000d5u: case 0x1000008du:
			return ReadArchiveStringInfo(Reader, Depth, OutProperty.Value.emplace<FPlayerDescriptionStringInfo>());
		case 0x000000d6u:
			return Reader.ReadU32(OutProperty.Value.emplace<uint32_t>());
		case 0x000000d7u: case 0x000000d8u: case 0x000000d9u: case 0x000000dau:
		case 0x10000080u: case 0x10000081u:
			return Reader.ReadF32(OutProperty.Value.emplace<float>());
		case 0x000000dbu: case 0x10000086u: case 0x10000087u: case 0x10000088u: case 0x10000089u:
			return Reader.ReadI32(OutProperty.Value.emplace<int32_t>());
		case 0x1000007fu:
			return ReadPackableScalar(Reader, OutProperty.Value.emplace<uint64_t>());
		case 0x1000008au:
			return Reader.ReadU8(OutProperty.Value.emplace<uint8_t>());
		default:
			return false;
		}
	}

	static bool ReadGameplayProperties(FByteReader& Reader, uint32_t Depth,
		FPlayerDescriptionGameplayProperties& OutProperties)
	{
		uint32_t Count = 0;
		if (!ReadArchiveTableHeader(Reader, 8u, OutProperties.WireBucketIndex, Count, OutProperties.WireCountWidth))
		{
			return false;
		}
		std::set<uint32_t> Keys;
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			FPlayerDescriptionGameplayProperty Property{};
			uint32_t& Key = Property.Key.emplace();
			if (!Reader.ReadU32(Key) || !Keys.insert(Key).second || !ReadGameplayProperty(Reader, Depth, Property))
			{
				return false;
			}
			OutProperties.Entries.push_back(std::move(Property));
		}
		return true;
	}

	bool ReadGameplayOptionsArchive(FByteReader& Reader, FPlayerDescriptionGameplayOptions& OutOptions)
	{
		constexpr uint32_t CoreToken = 0x436f7265u;
		constexpr uint32_t VersionValueMask = 0x3fffffffu;
		constexpr uint32_t HasVersionFooter = 0x80000000u;
		if (!Reader.ReadU32(OutOptions.WireVersionHeader))
		{
			return false;
		}
		const uint32_t Value = OutOptions.WireVersionHeader & VersionValueMask;
		if ((OutOptions.WireVersionHeader & HasVersionFooter) == 0)
		{
			OutOptions.Versions.push_back({CoreToken, Value});
			return ReadGameplayProperties(Reader, 0, OutOptions.Properties);
		}

		const uint8_t* PropertyBytes = nullptr;
		if (Value < sizeof(uint32_t) || !Reader.ReadBytes(Value - sizeof(uint32_t), PropertyBytes))
		{
			return false;
		}
		FByteReader Properties(PropertyBytes, Value - sizeof(uint32_t));
		if (!ReadGameplayProperties(Properties, 0, OutOptions.Properties) || Properties.GetRemaining() != 0)
		{
			return false;
		}

		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / 8u)
		{
			return false;
		}
		OutOptions.Versions.resize(Count);
		for (FPlayerDescriptionArchiveVersion& Entry : OutOptions.Versions)
		{
			Reader.ReadU32(Entry.Token);
			Reader.ReadU32(Entry.Version);
		}
		return !Reader.HasFailed();
	}

	bool DecodeGameplayOptionsArchive(const uint8_t* Data, size_t Size,
		FPlayerDescriptionGameplayOptions& OutOptions, size_t& OutConsumed)
	{
		OutOptions = {};
		OutConsumed = 0;
		FByteReader Reader(Data, Size);
		FPlayerDescriptionGameplayOptions Options{};
		if (!ReadGameplayOptionsArchive(Reader, Options))
		{
			return false;
		}
		OutOptions = std::move(Options);
		OutConsumed = Reader.GetPosition();
		return true;
	}

	static bool AppendArchiveCount(std::vector<uint8_t>& Bytes, size_t Count, uint8_t WireWidth)
	{
		const uint8_t MinimumWidth = Count < 0x80u ? 1 : Count < 0x4000u ? 2 : 4;
		const uint8_t Width = std::max(MinimumWidth, WireWidth);
		if (Count > 0x3fffffffu)
		{
			return false;
		}
		switch (Width)
		{
		case 1:
			AppendPackedValue(Bytes, static_cast<uint8_t>(Count));
			return true;
		case 2:
			AppendPackedValue(Bytes, static_cast<uint8_t>(0x80u | (Count >> 8u)));
			AppendPackedValue(Bytes, static_cast<uint8_t>(Count));
			return true;
		case 4:
			AppendPackedValue(Bytes, static_cast<uint8_t>(0xc0u | (Count >> 24u)));
			AppendPackedValue(Bytes, static_cast<uint8_t>(Count >> 16u));
			AppendPackedValue(Bytes, static_cast<uint16_t>(Count));
			return true;
		default:
			return false;
		}
	}

	template <typename CharacterType>
	static bool AppendArchiveString(std::vector<uint8_t>& Bytes, const std::basic_string<CharacterType>& Text,
		uint8_t WireWidth)
	{
		if (!AppendArchiveCount(Bytes, Text.size(), WireWidth))
		{
			return false;
		}
		const uint8_t* Data = reinterpret_cast<const uint8_t*>(Text.data());
		Bytes.insert(Bytes.end(), Data, Data + Text.size() * sizeof(CharacterType));
		return true;
	}

	template <typename ValueType, typename VariantType>
	static bool AppendArchiveValue(std::vector<uint8_t>& Bytes, const VariantType& Value)
	{
		const ValueType* Typed = std::get_if<ValueType>(&Value);
		if (!Typed)
		{
			return false;
		}
		AppendPackedValue(Bytes, *Typed);
		return true;
	}

	static bool AppendArchiveStringInfo(std::vector<uint8_t>& Bytes, const FPlayerDescriptionStringInfo& Text,
		uint32_t Depth, bool bPreserveWire);

	template <typename EntryType, typename KeyType>
	static std::vector<const EntryType*> GetArchiveEntryOrder(const std::vector<EntryType>& Entries,
		uint8_t BucketIndex, bool bPreserveWire, KeyType GetKey)
	{
		std::vector<const EntryType*> Ordered;
		Ordered.reserve(Entries.size());
		for (const EntryType& Entry : Entries)
		{
			Ordered.push_back(&Entry);
		}
		if (!bPreserveWire)
		{
			const uint32_t Buckets = ArchiveHashBucketCounts[BucketIndex];
			std::stable_sort(Ordered.begin(), Ordered.end(), [Buckets, GetKey](const EntryType* Left, const EntryType* Right)
			{
				return GetKey(*Left) % Buckets < GetKey(*Right) % Buckets;
			});
		}
		return Ordered;
	}

	static bool AppendArchiveVariable(std::vector<uint8_t>& Bytes, const FPlayerDescriptionStringVariable& Variable,
		uint32_t Depth, bool bPreserveWire)
	{
		AppendPackedValue(Bytes, Variable.Key);
		AppendPackedValue(Bytes, Variable.AllocationType);
		AppendPackedValue(Bytes, Variable.WireType);
		AppendPackedValue(Bytes, Variable.VariableId);
		switch (Variable.AllocationType)
		{
		case 1:
			if (const auto* Text = std::get_if<FPlayerDescriptionStringInfo>(&Variable.Value))
			{
				return AppendArchiveStringInfo(Bytes, *Text, Depth, bPreserveWire);
			}
			return false;
		case 2: case 3:
			if (!AppendArchiveValue<double>(Bytes, Variable.Value))
			{
				return false;
			}
			AppendPackedValue(Bytes, Variable.Precision);
			if (Variable.AllocationType == 3)
			{
				AppendPackedValue(Bytes, Variable.WireGrouping);
				AppendPackedValue(Bytes, Variable.Base);
			}
			return true;
		case 4: case 5:
			return AppendArchiveValue<int64_t>(Bytes, Variable.Value);
		case 6: case 7:
			return AppendArchiveValue<uint64_t>(Bytes, Variable.Value);
		default:
			return false;
		}
	}

	static bool AppendArchiveStringInfo(std::vector<uint8_t>& Bytes, const FPlayerDescriptionStringInfo& Text,
		uint32_t Depth, bool bPreserveWire)
	{
		if (Depth >= MaximumArchiveDepth || Text.WireVariableBucketIndex >= ArchiveHashBucketCounts.size())
		{
			return false;
		}
		AppendPackedValue(Bytes, Text.WireOverride);
		if (Text.WireOverride == 1)
		{
			if (!AppendArchiveString(Bytes, Text.Literal, bPreserveWire ? Text.WireLiteralCountWidth : 0))
			{
				return false;
			}
		}
		else
		{
			AppendPackedValue(Bytes, Text.StringId);
			AppendPackedValue(Bytes, Text.TableId);
		}
		AppendPackedValue(Bytes, static_cast<uint8_t>(Text.TokenTexts.has_value()));
		if (Text.TokenTexts)
		{
			for (size_t Index = 0; Index < Text.TokenTexts->size(); ++Index)
			{
				if (!AppendArchiveString(Bytes, (*Text.TokenTexts)[Index], bPreserveWire ? Text.WireTokenCountWidths[Index] : 0))
				{
					return false;
				}
			}
		}
		AppendPackedValue(Bytes, Text.WireVariableBucketIndex);
		if (!AppendArchiveCount(Bytes, Text.Variables.size(), bPreserveWire ? Text.WireVariableCountWidth : 0))
		{
			return false;
		}
		std::set<uint32_t> Keys;
		const auto Ordered = GetArchiveEntryOrder(Text.Variables, Text.WireVariableBucketIndex, bPreserveWire,
			[](const FPlayerDescriptionStringVariable& Variable) { return Variable.Key; });
		for (const FPlayerDescriptionStringVariable* Variable : Ordered)
		{
			if (!Keys.insert(Variable->Key).second || !AppendArchiveVariable(Bytes, *Variable, Depth + 1, bPreserveWire))
			{
				return false;
			}
		}
		return true;
	}

	static bool AppendGameplayProperties(std::vector<uint8_t>& Bytes, const FPlayerDescriptionGameplayProperties& Properties,
		uint32_t Depth, bool bPreserveWire);

	static bool AppendGameplayProperty(std::vector<uint8_t>& Bytes, const FPlayerDescriptionGameplayProperty& Property,
		uint32_t Depth, bool bPreserveWire)
	{
		if (Depth >= MaximumArchiveDepth)
		{
			return false;
		}
		AppendPackedValue(Bytes, Property.Name);
		switch (Property.Name)
		{
		case 0:
			return std::holds_alternative<std::monostate>(Property.Value);
		case 0x000000d2u: case 0x1000008cu:
		{
			const auto* Items = std::get_if<std::vector<FPlayerDescriptionGameplayProperty>>(&Property.Value);
			if (!Items || Items->size() > (std::numeric_limits<uint32_t>::max)())
			{
				return false;
			}
			AppendPackedValue(Bytes, static_cast<uint32_t>(Items->size()));
			for (const FPlayerDescriptionGameplayProperty& Item : *Items)
			{
				if (Item.Key || !AppendGameplayProperty(Bytes, Item, Depth + 1, bPreserveWire))
				{
					return false;
				}
			}
			return true;
		}
		case 0x000000d3u: case 0x1000008bu:
			if (const auto* Properties = std::get_if<FPlayerDescriptionGameplayProperties>(&Property.Value))
			{
				return AppendGameplayProperties(Bytes, *Properties, Depth + 1, bPreserveWire);
			}
			return false;
		case 0x000000d4u: case 0x000000d5u: case 0x1000008du:
			if (const auto* Text = std::get_if<FPlayerDescriptionStringInfo>(&Property.Value))
			{
				return AppendArchiveStringInfo(Bytes, *Text, Depth, bPreserveWire);
			}
			return false;
		case 0x000000d6u:
			return AppendArchiveValue<uint32_t>(Bytes, Property.Value);
		case 0x000000d7u: case 0x000000d8u: case 0x000000d9u: case 0x000000dau:
		case 0x10000080u: case 0x10000081u:
			return AppendArchiveValue<float>(Bytes, Property.Value);
		case 0x000000dbu: case 0x10000086u: case 0x10000087u: case 0x10000088u: case 0x10000089u:
			return AppendArchiveValue<int32_t>(Bytes, Property.Value);
		case 0x1000007fu:
			return AppendArchiveValue<uint64_t>(Bytes, Property.Value);
		case 0x1000008au:
			return AppendArchiveValue<uint8_t>(Bytes, Property.Value);
		default:
			return false;
		}
	}

	static bool AppendGameplayProperties(std::vector<uint8_t>& Bytes, const FPlayerDescriptionGameplayProperties& Properties,
		uint32_t Depth, bool bPreserveWire)
	{
		AppendPackedValue(Bytes, Properties.WireBucketIndex);
		if (Properties.WireBucketIndex >= ArchiveHashBucketCounts.size() ||
			!AppendArchiveCount(Bytes, Properties.Entries.size(), bPreserveWire ? Properties.WireCountWidth : 0))
		{
			return false;
		}
		std::set<uint32_t> Keys;
		const auto Ordered = GetArchiveEntryOrder(Properties.Entries, Properties.WireBucketIndex, bPreserveWire,
			[](const FPlayerDescriptionGameplayProperty& Property) { return Property.Key.value_or(0u); });
		for (const FPlayerDescriptionGameplayProperty* Property : Ordered)
		{
			if (!Property->Key || !Keys.insert(*Property->Key).second)
			{
				return false;
			}
			AppendPackedValue(Bytes, *Property->Key);
			if (!AppendGameplayProperty(Bytes, *Property, Depth, bPreserveWire))
			{
				return false;
			}
		}
		return true;
	}

	bool AppendGameplayOptionsArchive(std::vector<uint8_t>& Bytes, const FPlayerDescriptionGameplayOptions& Options,
		bool bPreserveWire)
	{
		constexpr uint32_t FooterFlag = 0x80000000u;
		constexpr uint32_t ValueMask = 0x3fffffffu;
		constexpr uint32_t RetailCoreVersion = 2u;
		const size_t ArchiveStart = Bytes.size();
		const uint32_t Header = bPreserveWire ? Options.WireVersionHeader : RetailCoreVersion;
		AppendPackedValue(Bytes, Header);
		if (!AppendGameplayProperties(Bytes, Options.Properties, 0, bPreserveWire))
		{
			return false;
		}
		if (Header & FooterFlag)
		{
			const size_t FooterOffset = Bytes.size() - ArchiveStart;
			if (FooterOffset > ValueMask || Options.Versions.size() > (std::numeric_limits<uint32_t>::max)())
			{
				return false;
			}
			const uint32_t UpdatedHeader = (Header & ~ValueMask) | static_cast<uint32_t>(FooterOffset);
			std::memcpy(Bytes.data() + ArchiveStart, &UpdatedHeader, sizeof(UpdatedHeader));
			AppendPackedValue(Bytes, static_cast<uint32_t>(Options.Versions.size()));
			for (const FPlayerDescriptionArchiveVersion& Entry : Options.Versions)
			{
				AppendPackedValue(Bytes, Entry.Token);
				AppendPackedValue(Bytes, Entry.Version);
			}
		}
		return true;
	}

	std::vector<uint8_t> EncodeGameplayOptionsArchive(const FPlayerDescriptionGameplayOptions& Options)
	{
		std::vector<uint8_t> Bytes;
		if (!AppendGameplayOptionsArchive(Bytes, Options, true))
		{
			Bytes.clear();
		}
		return Bytes;
	}
}
