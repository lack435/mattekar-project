#include "AcPreparedOverlay.h"

#include "AcBiomeArtifactBinary.h"
#include "AcBridgeLog.h"
#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <filesystem>

static constexpr uint32 PreparedRecordsMagic = 0x504F4B4D; // "MKOP"
static constexpr uint32 PreparedRecordsVersion = 1;
static constexpr int64 MaximumPreparedRecordsBytes = 64 * 1024 * 1024;
static constexpr size_t MaximumOverlayRecordBytes = 64 * 1024 * 1024;
static constexpr uint32 RegionRecord = 0x13000000;
static constexpr uint8 PortalFile = static_cast<uint8>(AcCore::EDatOverlayFile::Portal);
static constexpr uint8 CellFile = static_cast<uint8>(AcCore::EDatOverlayFile::Cell);
static constexpr uint8 LanguageFile = static_cast<uint8>(AcCore::EDatOverlayFile::Language);

bool FAcPreparedOverlay::Load(const FString& SlotRoot)
{
	Read({});
	const FString Path = SlotRoot / TEXT("overlay-records-v1.bin");
	const int64 Size = SlotRoot.IsEmpty() ? INDEX_NONE : IFileManager::Get().FileSize(*Path);
	if (Size == INDEX_NONE)
	{
		return false;
	}
	TArray<uint8> Bytes;
	if (Size > MaximumPreparedRecordsBytes || !FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("[prepared overlay] %s is unreadable; patched places draw from the DATs"), *Path);
		return false;
	}
	if (!Read(Bytes))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("[prepared overlay] %s is damaged; patched places draw from the DATs"), *Path);
		return false;
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("[prepared overlay] this content was prepared from %d model and text and %d land records"),
		Records[PortalFile].Num() + Records[LanguageFile].Num(), Records[CellFile].Num());
	return true;
}

bool FAcPreparedOverlay::Read(TConstArrayView<uint8> Bytes)
{
	*this = FAcPreparedOverlay{};
	AcCore::FByteReader Reader(Bytes.GetData(), static_cast<size_t>(Bytes.Num()));
	uint32 Magic = 0;
	uint32 Version = 0;
	bool bValid = Reader.ReadU32(Magic) && Reader.ReadU32(Version) &&
		Magic == PreparedRecordsMagic && Version == PreparedRecordsVersion;
	for (FRecords& File : Records)
	{
		uint32 Count = 0;
		bValid = bValid && Reader.ReadU32(Count) && Count <= Reader.GetRemaining() / (sizeof(uint32) + sizeof(FDigest));
		for (uint32 Index = 0; bValid && Index < Count; ++Index)
		{
			uint32 Id = 0;
			const uint8* Digest = nullptr;
			bValid = Reader.ReadU32(Id) && Reader.ReadBytes(sizeof(FDigest), Digest);
			if (bValid)
			{
				FMemory::Memcpy(File.Add(Id).GetData(), Digest, sizeof(FDigest));
			}
		}
	}
	if (!bValid || Reader.GetRemaining() != 0)
	{
		*this = FAcPreparedOverlay{};
		return false;
	}
	for (const TPair<uint32, FDigest>& Record : Records[CellFile])
	{
		CellRecordsByLandblock.Add(Record.Key >> 16, Record.Key);
	}
	return true;
}

static bool IsInOverlay(uint8 File, uint32 Id)
{
	// A zero read bound reports a stored record as Invalid without reading it.
	std::vector<uint8> Bytes;
	return AcCore::ReadDatOverlayRecord(static_cast<AcCore::EDatOverlayFile>(File), Id, Bytes, 0) != AcCore::EDatOverlayRecord::Absent;
}

bool FAcPreparedOverlay::HashCurrentRecord(uint8 File, uint32 Id, FDigest& OutDigest)
{
	std::vector<uint8> Bytes;
	switch (AcCore::ReadDatOverlayRecord(static_cast<AcCore::EDatOverlayFile>(File), Id, Bytes, MaximumOverlayRecordBytes))
	{
	case AcCore::EDatOverlayRecord::Purged:
		FMemory::Memzero(OutDigest.GetData(), sizeof(FDigest));
		return true;
	case AcCore::EDatOverlayRecord::Available:
		FMemory::Memcpy(OutDigest.GetData(),
			AcBiomeDressingArtifactPrivate::HashBytes(Bytes.data(), Bytes.size()).Bytes.GetData(), sizeof(FDigest));
		return true;
	default:
		return false;
	}
}

bool FAcPreparedOverlay::IsUnchanged(uint8 File, uint32 Id, const FDigest& Prepared)
{
	FDigest Current;
	return HashCurrentRecord(File, Id, Current) &&
		FMemory::Memcmp(Current.GetData(), Prepared.GetData(), sizeof(FDigest)) == 0;
}

bool FAcPreparedOverlay::IsCellRecordListed(uint32 Id) const
{
	return Records[CellFile].Contains(Id);
}

bool FAcPreparedOverlay::IsCellRecordPrepared(uint32 Id) const
{
	const FDigest* Prepared = Records[CellFile].Find(Id);
	return Prepared && IsUnchanged(CellFile, Id, *Prepared);
}

bool FAcPreparedOverlay::IsLandblockPrepared(uint32 LandblockWord) const
{
	for (const uint32 Id : {(LandblockWord << 16) | 0xFFFFu, (LandblockWord << 16) | 0xFFFEu})
	{
		if (!Records[CellFile].Contains(Id) && IsInOverlay(CellFile, Id)) // the listed ones are checked below
		{
			return false;
		}
	}
	for (TMultiMap<uint32, uint32>::TConstKeyIterator Id = CellRecordsByLandblock.CreateConstKeyIterator(LandblockWord); Id; ++Id)
	{
		if (!IsCellRecordPrepared(Id.Value()))
		{
			return false;
		}
	}
	return true;
}

TSet<uint32> FAcPreparedOverlay::FindCellRecords(uint32 LandblockWord) const
{
	TSet<uint32> Ids;
	for (const uint32 Id : AcCore::GetWorldDatOverlayIds(LandblockWord << 16))
	{
		Ids.Add(Id);
	}
	for (TMultiMap<uint32, uint32>::TConstKeyIterator Id = CellRecordsByLandblock.CreateConstKeyIterator(LandblockWord); Id; ++Id)
	{
		Ids.Add(Id.Value());
	}
	return Ids;
}

bool FAcPreparedOverlay::IsLandPrepared(uint32 LandblockWord) const
{
	const uint32 Id = (LandblockWord << 16) | 0xFFFFu;
	return Records[CellFile].Contains(Id) ? IsCellRecordPrepared(Id) : !IsInOverlay(CellFile, Id);
}

bool FAcPreparedOverlay::HasSameObjects(const FAcPreparedOverlay& Other, uint32 LandblockWord) const
{
	const uint32 Id = (LandblockWord << 16) | 0xFFFEu;
	const FDigest* Mine = Records[CellFile].Find(Id);
	const FDigest* Theirs = Other.Records[CellFile].Find(Id);
	return Mine && Theirs ? FMemory::Memcmp(Mine->GetData(), Theirs->GetData(), sizeof(FDigest)) == 0 : !Mine && !Theirs;
}

static bool ReadInstalledPortalRecord(const FString& DatDirectory, uint32 Id, std::vector<uint8>& OutBytes)
{
	return AcCore::FDatContainer::ReadInstalledRecord(
		std::filesystem::path(*(DatDirectory / TEXT("client_portal.dat"))), Id, OutBytes);
}

bool FAcPreparedOverlay::IsUsableWithLaterRecords(const FString& DatDirectory) const
{
	// A removed record draws from the DATs like a changed one. Once most are gone, the content without them is nearer.
	int32 Patched = 0;
	int32 Gone = 0;
	for (const uint8 File : {PortalFile, CellFile, LanguageFile})
	{
		for (const TPair<uint32, FDigest>& Record : Records[File])
		{
			++(IsInOverlay(File, Record.Key) ? Patched : Gone);
		}
	}
	if (Gone > Patched)
	{
		return false;
	}
	if (const FDigest* Region = Records[PortalFile].Find(RegionRecord))
	{
		return IsUnchanged(PortalFile, RegionRecord, *Region);
	}
	return !IsInOverlay(PortalFile, RegionRecord);
}

bool FAcPreparedOverlay::HasPortalRecordChanged(const FString& DatDirectory, uint32 Id) const
{
	if (const FDigest* Prepared = Records[PortalFile].Find(Id))
	{
		return !IsUnchanged(PortalFile, Id, *Prepared);
	}
	// One new to the DATs too has no earlier state to hold.
	std::vector<uint8> Installed;
	if (!IsInOverlay(PortalFile, Id) || !ReadInstalledPortalRecord(DatDirectory, Id, Installed))
	{
		return false;
	}
	FDigest InInstalled;
	FMemory::Memcpy(InInstalled.GetData(),
		AcBiomeDressingArtifactPrivate::HashBytes(Installed.data(), Installed.size()).Bytes.GetData(), sizeof(FDigest));
	return !IsUnchanged(PortalFile, Id, InInstalled);
}

TSet<uint32> FAcPreparedOverlay::FindChangedPortalRecords(const FString& DatDirectory) const
{
	TSet<uint32> Changed;
	for (const TPair<uint32, FDigest>& Record : Records[PortalFile])
	{
		if (HasPortalRecordChanged(DatDirectory, Record.Key))
		{
			Changed.Add(Record.Key);
		}
	}
	for (const uint32 Id : AcCore::GetDatOverlayIds(AcCore::EDatOverlayFile::Portal))
	{
		if (!Records[PortalFile].Contains(Id) && HasPortalRecordChanged(DatDirectory, Id))
		{
			Changed.Add(Id);
		}
	}
	return Changed;
}

TSet<uint32> FAcPreparedOverlay::FindNewEnvironments(const FString& DatDirectory) const
{
	TSet<uint32> New;
	for (const uint32 Id : AcCore::GetDatOverlayIds(AcCore::EDatOverlayFile::Portal))
	{
		std::vector<uint8> Installed;
		if ((Id >> 24) == 0x0D && !Records[PortalFile].Contains(Id) && !ReadInstalledPortalRecord(DatDirectory, Id, Installed))
		{
			New.Add(Id);
		}
	}
	return New;
}

int32 FAcPreparedOverlay::CountUnpreparedLandblocks() const
{
	TSet<uint32> Landblocks;
	CellRecordsByLandblock.GetKeys(Landblocks);
	for (const uint32 Id : AcCore::GetDatOverlayIds(AcCore::EDatOverlayFile::Cell))
	{
		Landblocks.Add(Id >> 16);
	}
	int32 Count = 0;
	for (const uint32 Word : Landblocks)
	{
		Count += IsLandblockPrepared(Word) ? 0 : 1;
	}
	return Count;
}
