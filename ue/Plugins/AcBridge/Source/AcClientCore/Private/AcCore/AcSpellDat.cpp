#include "AcCore/AcSpellDat.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcDatReader.h"
#include "AcPackedText.h"
#include "AcSpellStringHash.h"

#include <utility>
#include <vector>

namespace AcCore
{
	static bool ReadSwappedText(FByteReader& Reader, std::string& OutText)
	{
		if (!ReadPackedText(Reader, OutText))
		{
			return false;
		}
		for (char& Character : OutText)
		{
			const uint8_t Byte = static_cast<uint8_t>(Character);
			Character = static_cast<char>(static_cast<uint8_t>((Byte >> 4) | (Byte << 4)));
		}
		return true;
	}

	static bool ReadSpell(FByteReader& Reader, FSpellBase& OutSpell)
	{
		if (!ReadSwappedText(Reader, OutSpell.Name) || !ReadSwappedText(Reader, OutSpell.Description))
		{
			return false;
		}

		Reader.ReadU32(OutSpell.School);
		Reader.ReadU32(OutSpell.Icon);
		Reader.ReadU32(OutSpell.Category);
		Reader.ReadU32(OutSpell.Flags);
		Reader.ReadI32(OutSpell.BaseMana);
		Reader.ReadF32(OutSpell.BaseRange);
		Reader.ReadF32(OutSpell.RangePerSkill);
		Reader.ReadI32(OutSpell.Power);
		Reader.ReadF32(OutSpell.EconomyModifier);
		Reader.ReadU32(OutSpell.FormulaVersion);
		Reader.ReadF32(OutSpell.ComponentLoss);
		Reader.ReadU32(OutSpell.MetaSpellType);
		Reader.ReadU32(OutSpell.MetaSpellId);
		switch (OutSpell.MetaSpellType)
		{
		case 1:
		case 12:
			Reader.ReadF64(OutSpell.Duration);
			Reader.ReadF32(OutSpell.DegradeModifier);
			Reader.ReadF32(OutSpell.DegradeLimit);
			break;
		case 7:
			Reader.ReadF64(OutSpell.PortalLifetime);
			break;
		default:
			if (OutSpell.MetaSpellType == 0 || OutSpell.MetaSpellType > 15)
			{
				return false;
			}
			break;
		}

		const uint32_t FormulaOffset = HashSpellString(OutSpell.Name) + HashSpellString(OutSpell.Description);
		for (uint32_t& Component : OutSpell.Formula)
		{
			Reader.ReadU32(Component);
			if (Component)
			{
				Component -= FormulaOffset;
			}
		}
		Reader.ReadU32(OutSpell.CasterEffect);
		Reader.ReadU32(OutSpell.TargetEffect);
		Reader.ReadU32(OutSpell.FizzleEffect);
		Reader.ReadF64(OutSpell.RecoveryInterval);
		Reader.ReadF32(OutSpell.RecoveryAmount);
		Reader.ReadI32(OutSpell.DisplayOrder);
		Reader.ReadU32(OutSpell.NonComponentTargetType);
		Reader.ReadI32(OutSpell.ManaPerTarget);
		return !Reader.HasFailed();
	}

	static bool ReadComponent(FByteReader& Reader, FSpellComponent& OutComponent)
	{
		if (!ReadSwappedText(Reader, OutComponent.Name))
		{
			return false;
		}
		Reader.ReadU32(OutComponent.Category);
		Reader.ReadU32(OutComponent.Icon);
		Reader.ReadU32(OutComponent.Type);
		Reader.ReadU32(OutComponent.Gesture);
		Reader.ReadF32(OutComponent.GestureTime);
		return ReadSwappedText(Reader, OutComponent.Incantation) &&
			Reader.ReadF32(OutComponent.DifficultyModifier);
	}

	static bool ReadRecordId(FByteReader& Reader, uint32_t ExpectedId)
	{
		uint32_t Id = 0;
		return Reader.ReadU32(Id) && Id == ExpectedId;
	}

	template <typename ValueType>
	static bool ReadPackableTable(FByteReader& Reader, size_t MinimumEntrySize,
		bool (*ReadValue)(FByteReader&, ValueType&), std::map<uint32_t, ValueType>& OutTable)
	{
		uint32_t Header = 0;
		if (!Reader.ReadU32(Header))
		{
			return false;
		}
		const size_t Count = Header & 0xFFFFu;
		if (Count > Reader.GetRemaining() / MinimumEntrySize)
		{
			return false;
		}
		for (size_t Index = 0; Index < Count; ++Index)
		{
			uint32_t Key = 0;
			ValueType Value{};
			if (!Reader.ReadU32(Key) || !ReadValue(Reader, Value) ||
				!OutTable.try_emplace(Key, std::move(Value)).second)
			{
				return false;
			}
		}
		return true;
	}

	static bool SkipEquipmentSets(FByteReader& Reader)
	{
		uint32_t Header = 0;
		if (!Reader.ReadU32(Header))
		{
			return false;
		}
		const uint32_t Count = Header & 0xFFFFFFu;
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			uint32_t Ignored = 0;
			uint32_t TierCount = 0;
			if (!Reader.ReadU32(Ignored) || !Reader.ReadU32(TierCount) ||
				TierCount > Reader.GetRemaining() / 8)
			{
				return false;
			}
			for (uint32_t Tier = 0; Tier < TierCount; ++Tier)
			{
				uint32_t SpellCount = 0;
				const uint8_t* Spells = nullptr;
				if (!Reader.ReadU32(Ignored) || !Reader.ReadU32(SpellCount) ||
					SpellCount > Reader.GetRemaining() / 4 || !Reader.ReadBytes(size_t{SpellCount} * 4, Spells))
				{
					return false;
				}
			}
		}
		return true;
	}

	bool DecodeSpellTable(const uint8_t* Bytes, size_t Size, std::map<uint32_t, FSpellBase>& OutSpells)
	{
		OutSpells.clear();
		FByteReader Reader(Bytes, Size);
		std::map<uint32_t, FSpellBase> Spells;
		if (!ReadRecordId(Reader, SpellTableDatId) || !ReadPackableTable(Reader, 132, ReadSpell, Spells) ||
			!SkipEquipmentSets(Reader))
		{
			return false;
		}
		OutSpells = std::move(Spells);
		return true;
	}

	bool DecodeSpellComponentTable(const uint8_t* Bytes, size_t Size, std::map<uint32_t, FSpellComponent>& OutComponents)
	{
		OutComponents.clear();
		FByteReader Reader(Bytes, Size);
		std::map<uint32_t, FSpellComponent> Components;
		if (!ReadRecordId(Reader, SpellComponentTableDatId) || !ReadPackableTable(Reader, 36, ReadComponent, Components))
		{
			return false;
		}
		OutComponents = std::move(Components);
		return true;
	}

	static bool ReadArchiveCount(FDatReader& Reader, size_t MinimumEntrySize, size_t& OutCount)
	{
		if (Reader.U8() >= 23)
		{
			return false;
		}
		OutCount = Reader.Count(Reader.PackedCount(), MinimumEntrySize);
		return Reader.IsValid();
	}

	static bool ReadArchiveIds(FDatReader& Reader, std::map<uint32_t, uint32_t>& OutIds)
	{
		size_t Count = 0;
		if (!ReadArchiveCount(Reader, 8, Count))
		{
			return false;
		}
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const uint32_t Key = Reader.U32();
			const uint32_t Class = Reader.U32();
			OutIds.try_emplace(Key, Class);
		}
		return true;
	}

	static bool SkipArchiveNames(FDatReader& Reader)
	{
		size_t Count = 0;
		if (!ReadArchiveCount(Reader, 5, Count))
		{
			return false;
		}
		for (size_t Index = 0; Index < Count; ++Index)
		{
			Reader.Skip(4);
			Reader.Skip(Reader.PackedCount());
			if (!Reader.IsValid())
			{
				return false;
			}
		}
		return true;
	}

	bool DecodeSpellClassMap(const uint8_t* Bytes, size_t Size, uint32_t RecordId, std::map<uint32_t, uint32_t>& OutClasses)
	{
		OutClasses.clear();
		FDatReader Reader(Bytes, Size);
		std::map<uint32_t, uint32_t> Classes;
		if ((RecordId != SpellComponentClassesDatId && RecordId != MagicSchoolClassesDatId) ||
			Reader.U32() != RecordId || !ReadArchiveIds(Reader, Classes) || !SkipArchiveNames(Reader) ||
			!ReadArchiveIds(Reader, Classes) || !SkipArchiveNames(Reader))
		{
			return false;
		}
		OutClasses = std::move(Classes);
		return true;
	}

	bool ReadSpellDat(const FDatContainer& Portal, FSpellDat& OutDat)
	{
		OutDat = {};
		FSpellDat Dat{};
		std::vector<uint8_t> Bytes;
		if (!Portal.ReadBytes(SpellTableDatId, Bytes) || !DecodeSpellTable(Bytes.data(), Bytes.size(), Dat.Spells) ||
			!Portal.ReadBytes(SpellComponentTableDatId, Bytes) ||
			!DecodeSpellComponentTable(Bytes.data(), Bytes.size(), Dat.Components) ||
			!Portal.ReadBytes(SpellComponentClassesDatId, Bytes) ||
			!DecodeSpellClassMap(Bytes.data(), Bytes.size(), SpellComponentClassesDatId, Dat.ComponentClasses) ||
			!Portal.ReadBytes(MagicSchoolClassesDatId, Bytes) ||
			!DecodeSpellClassMap(Bytes.data(), Bytes.size(), MagicSchoolClassesDatId, Dat.SchoolPackClasses))
		{
			return false;
		}
		OutDat = std::move(Dat);
		return true;
	}
}
