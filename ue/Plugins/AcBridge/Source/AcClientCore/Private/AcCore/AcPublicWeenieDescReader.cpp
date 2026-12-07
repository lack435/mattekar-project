// Engine-free (ADR 0059 section 2). Implements the PublicWeenieDesc in re/wire/create-object.md.
#include "AcPublicWeenieDescReader.h"
#include "AcArchiveHash.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcCreateObject.h"

#include <algorithm>
#include <map>
#include <unordered_set>

namespace AcCore
{
	static bool ReadPackedName(FByteReader& Reader, FPackedName& OutName)
	{
		uint16_t ShortLength = 0;
		Reader.ReadU16(ShortLength);
		uint32_t Length = ShortLength;
		if (ShortLength == 0xFFFFu)
		{
			Reader.ReadU32(Length);
		}
		const uint8_t* Bytes = nullptr;
		if (!Reader.ReadBytes(Length, Bytes) || !Reader.AlignToFour())
		{
			return false;
		}
		if (Length > 0)
		{
			OutName.bWireHadTrailingNull = Bytes[Length - 1u] == 0;
			const size_t TextLength = Length - (OutName.bWireHadTrailingNull ? 1u : 0u);
			OutName.Text.assign(reinterpret_cast<const char*>(Bytes), TextLength);
		}
		return true;
	}

	static void LinkModernRestrictions(FRestrictionDatabase& OutDatabase)
	{
		// The high byte selects retail's bucket count. Keep only populated buckets in the core.
		constexpr size_t LastSelector = ArchiveHashBucketCounts.size() - 1;
		const uint32_t BucketCount = ArchiveHashBucketCounts[std::min<size_t>(OutDatabase.WireBucketSelector, LastSelector)];
		const std::vector<FRestrictionEntry>& Wire = OutDatabase.WireEntries;
		const size_t NoEntry = Wire.size();
		std::map<uint32_t, size_t> BucketHeads;
		std::vector<size_t> Next(Wire.size(), NoEntry);
		uint32_t PreviousBucket = 0;
		for (size_t Index = 0; Index < Wire.size(); ++Index)
		{
			const uint32_t Bucket = Wire[Index].ObjectId % BucketCount;
			if (Index == 0 || Bucket > PreviousBucket)
			{
				BucketHeads[Bucket] = Index;
			}
			else if (Bucket == PreviousBucket)
			{
				Next[Index - 1] = Index;
			}
			// Retail compares against the preceding wire entry, including an unlinked one.
			PreviousBucket = Bucket;
		}
		for (const auto& [Bucket, Head] : BucketHeads)
		{
			for (size_t Index = Head; Index != NoEntry; Index = Next[Index])
			{
				OutDatabase.Entries.push_back(Wire[Index]);
			}
		}
	}

	bool ReadRestrictions(FByteReader& Reader, FRestrictionDatabase& OutDatabase)
	{
		Reader.ReadU32(OutDatabase.WireHeader);
		if ((OutDatabase.WireHeader >> 16u) == 0u)
		{
			OutDatabase.Bitmask = OutDatabase.WireHeader != 0u ? 1u : 0u;
		}
		else
		{
			Reader.ReadU32(OutDatabase.Bitmask);
			Reader.ReadU32(OutDatabase.MonarchId);
		}

		uint32_t TableHeader = 0;
		if (!Reader.ReadU32(TableHeader))
		{
			return false;
		}
		const uint32_t Count = TableHeader & 0x00FFFFFFu;
		const uint8_t Selector = static_cast<uint8_t>(TableHeader >> 24u);
		const bool bModern = OutDatabase.WireHeader >= 0x10000002u;
		if (Count > Reader.GetRemaining() / (2 * sizeof(uint32_t)) ||
			(!bModern && (Selector > 32u || (Selector == 0u && Count != 0u))))
		{
			return false;
		}

		OutDatabase.WireBucketSelector = Selector;
		OutDatabase.WireEntries.resize(Count);
		for (FRestrictionEntry& Entry : OutDatabase.WireEntries)
		{
			Reader.ReadU32(Entry.ObjectId);
			Reader.ReadU32(Entry.Value);
		}

		if (bModern)
		{
			LinkModernRestrictions(OutDatabase);
			return true;
		}
		std::unordered_set<uint32_t> ObjectIds;
		for (const FRestrictionEntry& Entry : OutDatabase.WireEntries)
		{
			if (!ObjectIds.insert(Entry.ObjectId).second)
			{
				return false;
			}
		}
		OutDatabase.Entries = OutDatabase.WireEntries;
		return true;
	}

	bool ReadPublicWeenieDesc(FByteReader& Reader, FPublicWeenieDesc& OutDesc)
	{
		constexpr uint32_t IconBase = 0x06000000u;
		constexpr uint32_t HasSecondaryMask = 1u << 26;
		Reader.ReadU32(OutDesc.WirePrimaryMask);
		if (!ReadPackedName(Reader, OutDesc.Name))
		{
			return false;
		}
		ReadCompressedObjectId(Reader, 0, OutDesc.WeenieClassId);
		ReadCompressedObjectId(Reader, IconBase, OutDesc.IconId);
		Reader.ReadU32(OutDesc.ItemType);
		Reader.ReadU32(OutDesc.DescriptionFlags);
		Reader.AlignToFour();

		if ((OutDesc.DescriptionFlags & HasSecondaryMask) != 0u)
		{
			Reader.ReadU32(OutDesc.WireSecondaryMask);
		}

		const uint32_t Primary = OutDesc.WirePrimaryMask;
		const uint32_t Secondary = OutDesc.WireSecondaryMask;
		const auto ReadPrimary = [&Reader, Primary](uint32_t Bit, auto Read, auto& OutValue)
		{
			if ((Primary & (1u << Bit)) != 0u)
			{
				(Reader.*Read)(OutValue);
			}
		};

		if ((Primary & 1u) != 0u && !ReadPackedName(Reader, OutDesc.PluralName))
		{
			return false;
		}
		ReadPrimary(1, &FByteReader::ReadI8, OutDesc.ItemCapacity);
		ReadPrimary(2, &FByteReader::ReadI8, OutDesc.ContainerCapacity);
		ReadPrimary(8, &FByteReader::ReadU16, OutDesc.AmmoType);
		ReadPrimary(3, &FByteReader::ReadU32, OutDesc.Value);
		ReadPrimary(4, &FByteReader::ReadU32, OutDesc.Useability);
		ReadPrimary(5, &FByteReader::ReadF32, OutDesc.UseRadius);
		ReadPrimary(19, &FByteReader::ReadU32, OutDesc.TargetType);
		ReadPrimary(7, &FByteReader::ReadU32, OutDesc.Effects);
		ReadPrimary(9, &FByteReader::ReadU8, OutDesc.CombatUse);
		ReadPrimary(10, &FByteReader::ReadU16, OutDesc.Structure);
		ReadPrimary(11, &FByteReader::ReadU16, OutDesc.MaxStructure);
		ReadPrimary(12, &FByteReader::ReadU16, OutDesc.StackSize);
		ReadPrimary(13, &FByteReader::ReadU16, OutDesc.MaxStackSize);
		ReadPrimary(14, &FByteReader::ReadU32, OutDesc.ContainerId);
		ReadPrimary(15, &FByteReader::ReadU32, OutDesc.WielderId);
		ReadPrimary(16, &FByteReader::ReadU32, OutDesc.ValidLocations);
		ReadPrimary(17, &FByteReader::ReadU32, OutDesc.Location);
		ReadPrimary(18, &FByteReader::ReadU32, OutDesc.Priority);
		ReadPrimary(20, &FByteReader::ReadU8, OutDesc.RadarBlipColor);
		ReadPrimary(23, &FByteReader::ReadU8, OutDesc.RadarBehavior);
		ReadPrimary(27, &FByteReader::ReadU16, OutDesc.PhysicsScript);
		ReadPrimary(24, &FByteReader::ReadF32, OutDesc.Workmanship);
		ReadPrimary(21, &FByteReader::ReadU16, OutDesc.Burden);
		ReadPrimary(22, &FByteReader::ReadU16, OutDesc.SpellId);
		ReadPrimary(25, &FByteReader::ReadU32, OutDesc.HouseOwnerId);
		if ((Primary & (1u << 26)) != 0u && !ReadRestrictions(Reader, OutDesc.Restrictions.emplace()))
		{
			return false;
		}
		ReadPrimary(29, &FByteReader::ReadU32, OutDesc.HookItemTypes);
		ReadPrimary(6, &FByteReader::ReadU32, OutDesc.MonarchId);
		ReadPrimary(28, &FByteReader::ReadU16, OutDesc.HookType);
		if ((Primary & (1u << 30)) != 0u)
		{
			ReadCompressedObjectId(Reader, IconBase, OutDesc.IconOverlayId);
		}
		if ((Secondary & 1u) != 0u)
		{
			ReadCompressedObjectId(Reader, IconBase, OutDesc.IconUnderlayId);
		}
		ReadPrimary(31, &FByteReader::ReadU32, OutDesc.MaterialType);
		if ((Secondary & 2u) != 0u)
		{
			Reader.ReadU32(OutDesc.CooldownId);
		}
		if ((Secondary & 4u) != 0u)
		{
			Reader.ReadF64(OutDesc.CooldownDuration);
		}
		if ((Secondary & 8u) != 0u)
		{
			Reader.ReadU32(OutDesc.PetOwnerId);
		}
		return Reader.AlignToFour();
	}
}
