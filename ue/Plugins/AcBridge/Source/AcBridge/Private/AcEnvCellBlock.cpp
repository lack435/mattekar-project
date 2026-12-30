#include "AcEnvCellBlock.h"

#include "AcEnvCellPortals.h"
#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"

void AcEnvCellBlock::ParsePlacementRecords(const uint8* Records, uint32 Count, bool bHasPlacementIds, TArray<FAcScenePlacement>& Out)
{
	const uint8* P = Records;
	const uint32 RecordBytes = bHasPlacementIds ? 40 : 36;
	Out.Reserve(Out.Num() + static_cast<int32>(Count));
	for (uint32 i = 0; i < Count; ++i, P += RecordBytes)
	{
		uint32 PlacementId = 0, Model = 0;
		float V[8]; // pos x,y,z then rot w,x,y,z then scale
		const uint32 ModelOffset = bHasPlacementIds ? 4 : 0;
		if (bHasPlacementIds) { FMemory::Memcpy(&PlacementId, P, 4); }
		FMemory::Memcpy(&Model, P + ModelOffset, 4);
		FMemory::Memcpy(V, P + ModelOffset + 4, 32);
		FAcScenePlacement R;
		R.PlacementId = PlacementId;
		R.ModelId = Model;
		R.AcPos = FVector(V[0], V[1], V[2]);
		R.AcRot = FQuat(V[4], V[5], V[6], V[3]); // stored (w,x,y,z); FQuat ctor is (x,y,z,w)
		R.Scale = V[7];
		Out.Add(R);
	}
}

void AcEnvCellBlock::Decode(TConstArrayView<uint8> Bytes, uint32 Count, uint32 PlacementRecordBytes, bool bHasPlacementIds,
	TArray<TPair<uint16, FAcEnvCell>>& OutCells)
{
	OutCells.Reset();
	// Variable-length cells (ACEC v5/current or v4/legacy): cellIdx u16, shapeKey u32,
	// pos f32[3], rot f32[4] (w,x,y,z), staticCount u16, visibleCount u16, seenOutside u8, then
	// statics (40B current, 36B legacy), visible (u16 each), surfaceCount u16, surfaces (u32 each).
	const uint8* P = Bytes.GetData();
	const uint8* End = P + Bytes.Num();
	for (uint32 i = 0; i < Count; ++i)
	{
		constexpr int32 CellHeaderBytes = 2 + 4 + 12 + 16 + 2 + 2 + 1; // 39 (v4: + seenOutside u8)
		if (P + CellHeaderBytes > End)
		{
			break;
		}
		uint16 CellIdx = 0, NumStatics = 0, NumVisible = 0;
		uint32 ShapeKey = 0;
		float V[7]; // pos x,y,z then rot w,x,y,z
		FMemory::Memcpy(&CellIdx, P, 2);
		FMemory::Memcpy(&ShapeKey, P + 2, 4);
		FMemory::Memcpy(V, P + 6, 28);
		FMemory::Memcpy(&NumStatics, P + 34, 2);
		FMemory::Memcpy(&NumVisible, P + 36, 2);
		const uint8 SeenOutsideByte = P[38];
		P += CellHeaderBytes;
		if (PlacementRecordBytes == 0 ||
			P + NumStatics * PlacementRecordBytes + NumVisible * 2 + 2 > End) // +2: surfaceCount
		{
			break;
		}
		FAcEnvCell C;
		C.ShapeKey = ShapeKey;
		C.AcPos = FVector(V[0], V[1], V[2]);
		C.AcRot = FQuat(V[4], V[5], V[6], V[3]); // stored (w,x,y,z); FQuat ctor is (x,y,z,w)
		C.bSeenOutsideKnown = true;
		C.bSeenOutside = SeenOutsideByte != 0;
		ParsePlacementRecords(P, NumStatics, bHasPlacementIds, C.Statics);
		P += NumStatics * PlacementRecordBytes;
		C.Visible.Reserve(NumVisible);
		for (uint16 v = 0; v < NumVisible; ++v)
		{
			uint16 VisIdx = 0;
			FMemory::Memcpy(&VisIdx, P, 2);
			P += 2;
			C.Visible.Add(VisIdx);
		}
		uint16 NumSurfaces = 0;
		FMemory::Memcpy(&NumSurfaces, P, 2);
		P += 2;
		if (P + NumSurfaces * 4 > End)
		{
			break;
		}
		C.Surfaces.Reserve(NumSurfaces);
		for (uint16 s = 0; s < NumSurfaces; ++s)
		{
			uint32 SurfaceId = 0;
			FMemory::Memcpy(&SurfaceId, P, 4);
			P += 4;
			C.Surfaces.Add(SurfaceId);
		}
		OutCells.Emplace(CellIdx, MoveTemp(C));
	}
}

bool AcEnvCellBlock::Read(const FSource& Source, TArray<TPair<uint32, FAcEnvCell>>& OutCells)
{
	OutCells.Reset();
	if (Source.Span.Count == 0)
	{
		return true;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Source.Span.Bytes));
	const TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Source.Path, /*bAllowWrite*/ true));
	if (!File || !File->Seek(Source.Span.Offset) || !File->Read(Bytes.GetData(), Bytes.Num()))
	{
		return false;
	}
	TArray<TPair<uint16, FAcEnvCell>> Cells;
	Decode(Bytes, Source.Span.Count, Source.PlacementRecordBytes, Source.bHasPlacementIds, Cells);
	TMap<uint32, FAcEnvCell> ByCell;
	ByCell.Reserve(Cells.Num());
	for (TPair<uint16, FAcEnvCell>& Cell : Cells)
	{
		ByCell.Add((Source.LandblockWord << 16) | Cell.Key, MoveTemp(Cell.Value));
	}
	if (Source.Portals)
	{
		Source.Portals->FillBlock(Source.LandblockWord, ByCell);
	}
	// A fresh map without removals iterates in insertion order: the export's file order.
	OutCells.Reserve(ByCell.Num());
	for (TPair<uint32, FAcEnvCell>& Cell : ByCell)
	{
		OutCells.Emplace(Cell.Key, MoveTemp(Cell.Value));
	}
	return true;
}
