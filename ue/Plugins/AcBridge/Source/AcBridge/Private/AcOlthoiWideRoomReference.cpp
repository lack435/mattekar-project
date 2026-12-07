#include "AcOlthoiWideRoomReference.h"

#include "AcDungeonGeneration.h"
#include "AcWorldStreamerTypes.h"
#include "Containers/StringConv.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static uint32 ReadWideUnsigned(const uint8* Data)
{
	uint32 Value = 0;
	FMemory::Memcpy(&Value, Data, 4);
	return Value;
}

bool FAcOlthoiWideRoomReference::Load(const FString& Path)
{
	TArray<uint8> Data;
	return FFileHelper::LoadFileToArray(Data, *Path, FILEREAD_Silent) && Parse(MoveTemp(Data));
}

bool FAcOlthoiWideRoomReference::Parse(TArray<uint8>&& Data)
{
	Bytes.Reset(); Cells.Reset(); OwnerRecords.Reset(); BlockCells.Reset(); BodyOffset = 0;
	if (Data.Num() < 16 || FMemory::Memcmp(Data.GetData(), "ACOF", 4) || ReadWideUnsigned(Data.GetData() + 4) != 1)
	{
		return false;
	}
	uint64 IndexSize = 0;
	FMemory::Memcpy(&IndexSize, Data.GetData() + 8, 8);
	if (IndexSize > 64 * 1024 * 1024 || IndexSize > static_cast<uint64>(Data.Num() - 16)) { return false; }
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Data.GetData() + 16), static_cast<int32>(IndexSize));
	TSharedPtr<FJsonObject> Index;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), Index) || !Index)
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* ParsedCells = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* ParsedRecords = nullptr;
	if (!Index->TryGetObjectField(TEXT("cells"), ParsedCells) || !Index->TryGetArrayField(TEXT("records"), ParsedRecords))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *ParsedRecords)
	{
		const TSharedPtr<FJsonObject> Record = Value->AsObject();
		const TArray<TSharedPtr<FJsonValue>>* Pieces = nullptr;
		if (!Record || !Record->TryGetArrayField(TEXT("pieces"), Pieces) || Pieces->IsEmpty()) { return false; }
		for (const TSharedPtr<FJsonValue>& PieceValue : *Pieces)
		{
			const TSharedPtr<FJsonObject> Piece = PieceValue->AsObject();
			if (!Piece) { return false; }
			for (const TCHAR* Field : {TEXT("asset"), TEXT("material")})
			{
				FString Path;
				if (Piece->TryGetStringField(Field, Path) && !Path.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/")))
				{
					return false;
				}
			}
			if (!Piece->HasField(TEXT("asset")))
			{
				const int64 Offset = Piece->GetIntegerField(TEXT("offset"));
				const int64 Size = Piece->GetIntegerField(TEXT("size"));
				const int64 Raw = Piece->GetIntegerField(TEXT("raw_size"));
				if (Offset < 0 || Size <= 0 || Raw <= 0 || Raw > 128 * 1024 * 1024 ||
					Offset + Size > Data.Num() - 16 - static_cast<int64>(IndexSize)) { return false; }
				const TArray<TSharedPtr<FJsonValue>>* Distances = nullptr;
				if (!Piece->TryGetArrayField(TEXT("swaps_cm"), Distances) || Distances->Num() != 3) { return false; }
				double Previous = 0;
				for (const TSharedPtr<FJsonValue>& Distance : *Distances)
				{
					const double Current = Distance->AsNumber();
					if (!FMath::IsFinite(Current) || Current <= Previous) { return false; }
					Previous = Current;
				}
			}
		}
	}
	Cells = *ParsedCells;
	OwnerRecords = *ParsedRecords;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Cells->Values)
	{
		const uint32 FullCellId = static_cast<uint32>(FCString::Strtoui64(*Pair.Key, nullptr, 10));
		const TSharedPtr<FJsonObject> Binding = Pair.Value->AsObject();
		int32 Record = INDEX_NONE;
		if (Binding && Binding->TryGetNumberField(TEXT("record"), Record))
		{
			BlockCells.FindOrAdd(FullCellId >> 16).Emplace(FullCellId, Record);
		}
	}
	BodyOffset = 16 + static_cast<int64>(IndexSize);
	Bytes = MoveTemp(Data);
	return true;
}

int32 FAcOlthoiWideRoomReference::Find(uint32 FullCellId, const FAcEnvCell& Cell) const
{
	const TSharedPtr<FJsonObject>* Binding = nullptr;
	if (!Cells || !Cells->TryGetObjectField(FString::Printf(TEXT("%u"), FullCellId), Binding)) { return INDEX_NONE; }
	const FJsonObject& Bound = **Binding;
	const int32 Record = Bound.GetIntegerField(TEXT("record"));
	if (!OwnerRecords.IsValidIndex(Record) || Bound.GetIntegerField(TEXT("shape")) != Cell.ShapeKey) { return INDEX_NONE; }
	const TArray<TSharedPtr<FJsonValue>>* Surfaces = nullptr;
	if (!Bound.TryGetArrayField(TEXT("surfaces"), Surfaces) || Surfaces->Num() != Cell.Surfaces.Num()) { return INDEX_NONE; }
	for (int32 Index = 0; Index < Surfaces->Num(); ++Index)
	{
		if ((*Surfaces)[Index]->AsNumber() != Cell.Surfaces[Index]) { return INDEX_NONE; }
	}
	const TArray<TSharedPtr<FJsonValue>>& Position = Bound.GetArrayField(TEXT("position"));
	const TArray<TSharedPtr<FJsonValue>>& Rotation = Bound.GetArrayField(TEXT("rotation"));
	if (Position.Num() != 3 || Rotation.Num() != 4 || !Cell.AcPos.Equals(FVector(Position[0]->AsNumber(),
		Position[1]->AsNumber(), Position[2]->AsNumber()), .002) || !Cell.AcRot.Equals(FQuat(Rotation[1]->AsNumber(),
		Rotation[2]->AsNumber(), Rotation[3]->AsNumber(), Rotation[0]->AsNumber()), .0001)) { return INDEX_NONE; }
	TArray<int32> Neighbors;
	for (const FAcEnvCellPortal& Portal : Cell.Portals) { Neighbors.Add(Portal.OtherCell); }
	Neighbors.Sort();
	const TArray<TSharedPtr<FJsonValue>>& Expected = Bound.GetArrayField(TEXT("neighbors"));
	if (Expected.Num() != Neighbors.Num()) { return INDEX_NONE; }
	for (int32 Index = 0; Index < Neighbors.Num(); ++Index)
	{
		if (Expected[Index]->AsNumber() != Neighbors[Index]) { return INDEX_NONE; }
	}
	return Record;
}

const FJsonObject* FAcOlthoiWideRoomReference::FindRecord(int32 Index) const
{
	return OwnerRecords.IsValidIndex(Index) ? OwnerRecords[Index]->AsObject().Get() : nullptr;
}

TArray<int32> FAcOlthoiWideRoomReference::RouteRecords(uint32 FullCellId) const
{
	TArray<int32> Result;
	const TSharedPtr<FJsonObject>* Binding = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Routes = nullptr;
	if (Cells && Cells->TryGetObjectField(FString::Printf(TEXT("%u"), FullCellId), Binding) &&
		(*Binding)->TryGetArrayField(TEXT("routes"), Routes))
	{
		for (const TSharedPtr<FJsonValue>& Route : *Routes)
		{
			const int32 Index = static_cast<int32>(Route->AsNumber());
			if (FindRecord(Index)) { Result.AddUnique(Index); }
		}
	}
	return Result;
}

TArray<TPair<uint32, int32>> FAcOlthoiWideRoomReference::CellsForBlock(uint32 Word) const
{
	const TArray<TPair<uint32, int32>>* Found = BlockCells.Find(Word);
	return Found ? *Found : TArray<TPair<uint32, int32>>();
}

bool FAcOlthoiWideRoomReference::ReadRawLevels(const FJsonObject& Piece, TArray<uint8>& OutRaw) const
{
	if (!Piece.HasField(TEXT("offset"))) { return false; }
	const int32 RawSize = Piece.GetIntegerField(TEXT("raw_size"));
	const int64 Start = BodyOffset + Piece.GetIntegerField(TEXT("offset"));
	const int32 Size = Piece.GetIntegerField(TEXT("size"));
	if (RawSize <= 0 || RawSize > 128 * 1024 * 1024 || Start < BodyOffset || Size <= 0 || Start + Size > Bytes.Num()) { return false; }
	OutRaw.SetNumUninitialized(RawSize);
	return FCompression::UncompressMemory(NAME_Zlib, OutRaw.GetData(), RawSize, Bytes.GetData() + Start, Size);
}

bool FAcOlthoiWideRoomReference::ReadLevels(const FJsonObject& Piece, TArray<FProcMeshSection>& OutLevels) const
{
	TArray<uint8> Raw;
	return ReadRawLevels(Piece, Raw) && AcDungeonGeneration::DecodeLevels(Raw, OutLevels);
}
