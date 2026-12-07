#include "AcBiomeMesoCullPlanner.h"

#include "Math/UnrealMathUtility.h"

static int64 FloorDivide(int64 Value, int32 Divisor)
{
	const int64 Quotient = Value / Divisor;
	const int64 Remainder = Value % Divisor;
	return Remainder < 0 ? Quotient - 1 : Quotient;
}

template <typename ValueType>
static void AddUniqueSorted(TArray<ValueType>& Values, const ValueType& Value)
{
	int32 Low = 0;
	int32 High = Values.Num();
	while (Low < High)
	{
		const int32 Middle = Low + (High - Low) / 2;
		if (Values[Middle] < Value)
		{
			Low = Middle + 1;
		}
		else
		{
			High = Middle;
		}
	}
	if (Low >= Values.Num() || !(Values[Low] == Value))
	{
		Values.Insert(Value, Low);
	}
}

template <typename ValueType>
static void RemoveSingleValue(TArray<ValueType>& Values, const ValueType& Value)
{
	Values.RemoveSingle(Value);
}

FAcBiomeMesoCullPlanner::FAcBiomeMesoCullPlanner(const FAcBiomeMesoCullLimits& InLimits)
	: Limits(InLimits)
{
}

bool FAcBiomeMesoCullPlanner::ValidateLimits() const
{
	return Limits.MaximumActiveLandblocks > 0 && Limits.MaximumPlacementsPerLandblock > 0 &&
		Limits.MaximumPlacementsResident > 0 && Limits.MaximumObjectsResident > 0 &&
		Limits.MaximumOverflowObjectsResident > 0 &&
		Limits.MaximumSpatialCells > 0 && Limits.MaximumOverflowSpatialCells > 0 &&
		Limits.MaximumCellReferences > 0 &&
		Limits.MaximumOverflowCellReferences > 0 &&
		Limits.MaximumCellsPerObject > 0 && Limits.CellSizeCm > 0 &&
		Limits.MaximumCoordinateMagnitudeCm > 0 &&
		Limits.MaximumCoordinateMagnitudeCm <= MAX_int64 / 2 &&
		Limits.MaximumObjectsPerTick > 0 &&
		Limits.MaximumQueriesPerTick > 0 && Limits.MaximumPlacementsPerTick > 0 &&
		Limits.MaximumCullUpdatesPerTick > 0;
}

void FAcBiomeMesoCullPlanner::BeginWorld(uint64 InWorldEpoch)
{
	Reset();
	if (InWorldEpoch != 0)
	{
		WorldEpoch = InWorldEpoch;
	}
}

void FAcBiomeMesoCullPlanner::Reset()
{
	Pending.Reset();
	Cells.Reset();
	Objects.Reset();
	OverflowObjects.Reset();
	OverflowObjectIdsByCell.Reset();
	OverflowObjectIdsByHomeLandblock.Reset();
	Landblocks.Reset();
	WorldEpoch = 0;
	NextDirtySerial = 1;
	RegisteredPlacementCount = 0;
	CellReferenceCount = 0;
	OverflowCellReferenceCount = 0;
	bGlobalOverflowed = false;
}

bool FAcBiomeMesoCullPlanner::ValidateCoordinate(int64 Value) const
{
	return Value >= -Limits.MaximumCoordinateMagnitudeCm &&
		Value <= Limits.MaximumCoordinateMagnitudeCm;
}

FAcBiomeMesoCullPlanner::FCellKey FAcBiomeMesoCullPlanner::MakeCell(
	int64 WorldXcm, int64 WorldYcm) const
{
	return {FloorDivide(WorldXcm, Limits.CellSizeCm), FloorDivide(WorldYcm, Limits.CellSizeCm)};
}

bool FAcBiomeMesoCullPlanner::RegisterLandblock(
	uint64 InWorldEpoch, uint32 Landblock, uint64 StreamGeneration,
	TConstArrayView<FAcBiomeMesoPlacementInput> Placements, FString& OutError)
{
	OutError.Reset();
	if (!ValidateLimits() || WorldEpoch == 0 || InWorldEpoch != WorldEpoch || Landblock == 0 ||
		StreamGeneration == 0)
	{
		OutError = TEXT("Meso cull registration has invalid limits, epoch, landblock, or generation");
		return false;
	}
	FLandblockState* Existing = Landblocks.Find(Landblock);
	if (Existing && StreamGeneration <= Existing->StreamGeneration)
	{
		OutError = TEXT("Meso cull registration is stale or duplicate");
		return false;
	}
	auto FailRegistration = [this, Existing, Landblock, &OutError](const TCHAR* Error)
	{
		OutError = Error;
		if (Existing)
		{
			Existing->bRegistrationFailed = true;
			MarkLandblockDirty(Landblock, false);
			InvalidatePendingIfStale();
		}
		return false;
	};
	if (Placements.Num() > Limits.MaximumPlacementsPerLandblock)
	{
		return FailRegistration(TEXT("Meso cull landblock placement cap exceeded"));
	}
	const int32 ExistingCount = Existing ? Existing->Placements.Num() : 0;
	if ((!Existing && Landblocks.Num() >= Limits.MaximumActiveLandblocks) ||
		RegisteredPlacementCount - ExistingCount > Limits.MaximumPlacementsResident - Placements.Num())
	{
		return FailRegistration(TEXT("Meso cull resident cap exceeded"));
	}

	FLandblockState Candidate;
	Candidate.StreamGeneration = StreamGeneration;
	Candidate.CullGeneration = Existing ? Existing->CullGeneration + 1 : 1;
	Candidate.DirtySerial = NextDirtySerial++;
	Candidate.Placements.Reserve(Placements.Num());
	TSet<FAcBiomeDigest> Keys;
	TSet<FCellKey> CandidateCellSet;
	for (const FAcBiomeMesoPlacementInput& Placement : Placements)
	{
		if (Placement.PlacementKey.IsZero() || !ValidateCoordinate(Placement.WorldXcm) ||
			!ValidateCoordinate(Placement.WorldYcm) || !ValidateCoordinate(Placement.WorldZcm) ||
			Keys.Contains(Placement.PlacementKey))
		{
			return FailRegistration(
				TEXT("Meso cull placements contain an invalid coordinate or duplicate/zero key"));
		}
		Keys.Add(Placement.PlacementKey);
		FPlacementRecord& Record = Candidate.Placements.AddDefaulted_GetRef();
		Record.Input = Placement;
		Record.Cell = MakeCell(Placement.WorldXcm, Placement.WorldYcm);
		CandidateCellSet.Add(Record.Cell);
	}
	Candidate.Placements.Sort([](const FPlacementRecord& Left, const FPlacementRecord& Right)
	{
		return Left.Input.PlacementKey < Right.Input.PlacementKey;
	});
	for (int32 Index = 0; Index < Candidate.Placements.Num(); ++Index)
	{
		const FCellKey& Cell = Candidate.Placements[Index].Cell;
		Candidate.PlacementIndicesByCell.FindOrAdd(Cell).Add(Index);
	}
	Candidate.Cells = CandidateCellSet.Array();
	Candidate.Cells.Sort();
	const int32 AddedCellReferences = Candidate.Cells.Num();
	const int32 RemovedCellReferences = Existing ? Existing->Cells.Num() : 0;
	if (CellReferenceCount - RemovedCellReferences >
		Limits.MaximumCellReferences - AddedCellReferences)
	{
		return FailRegistration(TEXT("Meso cull cell-reference cap exceeded"));
	}
	int32 NewCellCount = Cells.Num();
	if (Existing)
	{
		for (const FCellKey& Cell : Existing->Cells)
		{
			const FCellEntry& Entry = Cells.FindChecked(Cell);
			if (!CandidateCellSet.Contains(Cell) && Entry.Landblocks.Num() == 1 &&
				Entry.Landblocks[0] == Landblock && Entry.ObjectIds.IsEmpty())
			{
				--NewCellCount;
			}
		}
	}
	for (const FCellKey& Cell : Candidate.Cells)
	{
		const FCellEntry* Entry = Cells.Find(Cell);
		if (!Entry)
		{
			++NewCellCount;
		}
	}
	if (NewCellCount > Limits.MaximumSpatialCells)
	{
		return FailRegistration(TEXT("Meso cull spatial-cell cap exceeded"));
	}

	if (Existing)
	{
		RegisteredPlacementCount -= Existing->Placements.Num();
		RemoveLandblockIndex(Landblock, *Existing);
	}
	FLandblockState& State = Landblocks.FindOrAdd(Landblock);
	State = MoveTemp(Candidate);
	State.bObjectOverflowed = IsLandblockOverflowed(Landblock, State.Cells);
	RebuildLandblockObjectIds(State);
	RegisteredPlacementCount += State.Placements.Num();
	for (const FCellKey& Cell : State.Cells)
	{
		AddUniqueSorted(Cells.FindOrAdd(Cell).Landblocks, Landblock);
		++CellReferenceCount;
	}
	InvalidatePendingIfStale();
	return true;
}

void FAcBiomeMesoCullPlanner::RemoveLandblockIndex(uint32 Landblock, const FLandblockState& State)
{
	for (const FCellKey& Cell : State.Cells)
	{
		if (FCellEntry* Entry = Cells.Find(Cell))
		{
			RemoveSingleValue(Entry->Landblocks, Landblock);
			--CellReferenceCount;
			if (Entry->Landblocks.IsEmpty() && Entry->ObjectIds.IsEmpty())
			{
				Cells.Remove(Cell);
			}
		}
	}
}

void FAcBiomeMesoCullPlanner::StreamOutLandblock(
	uint64 InWorldEpoch, uint32 Landblock, uint64 StreamGeneration)
{
	if (WorldEpoch == 0 || InWorldEpoch != WorldEpoch)
	{
		return;
	}
	FLandblockState* State = Landblocks.Find(Landblock);
	if (!State || StreamGeneration != State->StreamGeneration)
	{
		return;
	}
	RegisteredPlacementCount -= State->Placements.Num();
	RemoveLandblockIndex(Landblock, *State);
	Landblocks.Remove(Landblock);
	if (Pending && Pending->Landblock == Landblock)
	{
		Pending.Reset();
	}
}

bool FAcBiomeMesoCullPlanner::BuildObjectCells(
	const FAcBiomeMesoObjectInput& Object, TArray<FCellKey>& OutCells) const
{
	const int64 EndXcm = Object.Shape == EAcBiomeMesoCullShape::Circle
		? Object.StartXcm : Object.EndXcm;
	const int64 EndYcm = Object.Shape == EAcBiomeMesoCullShape::Circle
		? Object.StartYcm : Object.EndYcm;
	if (!ValidateCoordinate(Object.StartXcm) || !ValidateCoordinate(Object.StartYcm) ||
		!ValidateCoordinate(EndXcm) || !ValidateCoordinate(EndYcm) ||
		Object.RadiusCm > static_cast<uint64>(Limits.MaximumCoordinateMagnitudeCm))
	{
		return false;
	}
	const int64 MinimumX = FMath::Min(Object.StartXcm, EndXcm) - Object.RadiusCm;
	const int64 MaximumX = FMath::Max(Object.StartXcm, EndXcm) + Object.RadiusCm;
	const int64 MinimumY = FMath::Min(Object.StartYcm, EndYcm) - Object.RadiusCm;
	const int64 MaximumY = FMath::Max(Object.StartYcm, EndYcm) + Object.RadiusCm;
	if (!ValidateCoordinate(MinimumX) || !ValidateCoordinate(MaximumX) ||
		!ValidateCoordinate(MinimumY) || !ValidateCoordinate(MaximumY))
	{
		return false;
	}
	const FCellKey Minimum = MakeCell(MinimumX, MinimumY);
	const FCellKey Maximum = MakeCell(MaximumX, MaximumY);
	const int64 Width = Maximum.X - Minimum.X + 1;
	const int64 Height = Maximum.Y - Minimum.Y + 1;
	if (Width <= 0 || Height <= 0 || Width > Limits.MaximumCellsPerObject ||
		Height > Limits.MaximumCellsPerObject || Width * Height > Limits.MaximumCellsPerObject)
	{
		return false;
	}
	OutCells.Reserve(static_cast<int32>(Width * Height));
	for (int64 X = Minimum.X; X <= Maximum.X; ++X)
	{
		for (int64 Y = Minimum.Y; Y <= Maximum.Y; ++Y)
		{
			OutCells.Add({X, Y});
		}
	}
	return true;
}

void FAcBiomeMesoCullPlanner::MarkLandblockDirty(
	uint32 Landblock, bool bPlayerLocal)
{
	if (FLandblockState* State = Landblocks.Find(Landblock))
	{
		State->bDirty = true;
		State->bPlayerLocalPriority |= bPlayerLocal;
		State->DirtySerial = NextDirtySerial++;
		++State->CullGeneration;
	}
}

void FAcBiomeMesoCullPlanner::MarkCellsDirty(
	TConstArrayView<FCellKey> DirtyCells, bool bPlayerLocal)
{
	TSet<uint32> Affected;
	for (const FCellKey& Cell : DirtyCells)
	{
		if (const FCellEntry* Entry = Cells.Find(Cell))
		{
			Affected.Append(Entry->Landblocks);
		}
	}
	TArray<uint32> Ordered = Affected.Array();
	Ordered.Sort();
	for (uint32 Landblock : Ordered)
	{
		MarkLandblockDirty(Landblock, bPlayerLocal);
	}
}

bool FAcBiomeMesoCullPlanner::IsLandblockOverflowed(
	uint32 Landblock, TConstArrayView<FCellKey> LandblockCells) const
{
	if (bGlobalOverflowed)
	{
		return true;
	}
	if (const TSet<uint32>* HomeObjects = OverflowObjectIdsByHomeLandblock.Find(Landblock))
	{
		if (!HomeObjects->IsEmpty())
		{
			return true;
		}
	}
	for (const FCellKey& Cell : LandblockCells)
	{
		if (const TSet<uint32>* CellObjects = OverflowObjectIdsByCell.Find(Cell))
		{
			if (!CellObjects->IsEmpty())
			{
				return true;
			}
		}
	}
	return false;
}

void FAcBiomeMesoCullPlanner::RecordObjectOverflow(
	const FAcBiomeMesoObjectInput& Object, TConstArrayView<FCellKey> ObjectCells)
{
	if (bGlobalOverflowed)
	{
		// Entering global overflow dirties every block and invalidates Pending first.
		return;
	}
	ClearObjectOverflow(Object.ObjectId, Object.bPlayerLocal);
	int32 NewOverflowCellCount = OverflowObjectIdsByCell.Num();
	for (const FCellKey& Cell : ObjectCells)
	{
		NewOverflowCellCount += OverflowObjectIdsByCell.Contains(Cell) ? 0 : 1;
	}
	if (OverflowObjects.Num() >= Limits.MaximumOverflowObjectsResident ||
		NewOverflowCellCount > Limits.MaximumOverflowSpatialCells ||
		OverflowCellReferenceCount > Limits.MaximumOverflowCellReferences - ObjectCells.Num())
	{
		bGlobalOverflowed = true;
		for (TPair<uint32, FLandblockState>& Pair : Landblocks)
		{
			MarkLandblockDirty(Pair.Key, Object.bPlayerLocal);
		}
		return;
	}
	FOverflowObjectState& Overflow = OverflowObjects.FindOrAdd(Object.ObjectId);
	Overflow.ObjectEpoch = Object.ObjectEpoch;
	Overflow.HomeLandblock = Object.HomeLandblock;
	Overflow.bPlayerLocal = Object.bPlayerLocal;
	Overflow.Cells.Reset(ObjectCells.Num());
	Overflow.Cells.Append(ObjectCells.GetData(), ObjectCells.Num());
	OverflowCellReferenceCount += Overflow.Cells.Num();
	OverflowObjectIdsByHomeLandblock.FindOrAdd(Object.HomeLandblock).Add(Object.ObjectId);
	for (const FCellKey& Cell : ObjectCells)
	{
		OverflowObjectIdsByCell.FindOrAdd(Cell).Add(Object.ObjectId);
		if (const FCellEntry* Entry = Cells.Find(Cell))
		{
			for (uint32 Landblock : Entry->Landblocks)
			{
				Landblocks.FindChecked(Landblock).bObjectOverflowed = true;
			}
		}
	}
	if (FLandblockState* Home = Landblocks.Find(Object.HomeLandblock))
	{
		Home->bObjectOverflowed = true;
	}
	MarkCellsDirty(ObjectCells, Object.bPlayerLocal);
	MarkLandblockDirty(Object.HomeLandblock, Object.bPlayerLocal);
}

void FAcBiomeMesoCullPlanner::ClearObjectOverflow(uint32 ObjectId, bool bPlayerLocal)
{
	FOverflowObjectState Removed;
	if (!OverflowObjects.RemoveAndCopyValue(ObjectId, Removed))
	{
		return;
	}
	OverflowCellReferenceCount -= Removed.Cells.Num();
	if (TSet<uint32>* HomeObjects = OverflowObjectIdsByHomeLandblock.Find(Removed.HomeLandblock))
	{
		HomeObjects->Remove(ObjectId);
		if (HomeObjects->IsEmpty())
		{
			OverflowObjectIdsByHomeLandblock.Remove(Removed.HomeLandblock);
		}
	}
	for (const FCellKey& Cell : Removed.Cells)
	{
		if (TSet<uint32>* CellObjects = OverflowObjectIdsByCell.Find(Cell))
		{
			CellObjects->Remove(ObjectId);
			if (CellObjects->IsEmpty())
			{
				OverflowObjectIdsByCell.Remove(Cell);
			}
		}
	}
	if (bGlobalOverflowed)
	{
		return;
	}
	TSet<uint32> Affected;
	Affected.Add(Removed.HomeLandblock);
	for (const FCellKey& Cell : Removed.Cells)
	{
		if (const FCellEntry* Entry = Cells.Find(Cell))
		{
			Affected.Append(Entry->Landblocks);
		}
	}
	TArray<uint32> Ordered = Affected.Array();
	Ordered.Sort();
	for (uint32 Landblock : Ordered)
	{
		if (FLandblockState* State = Landblocks.Find(Landblock))
		{
			State->bObjectOverflowed = IsLandblockOverflowed(Landblock, State->Cells);
			MarkLandblockDirty(Landblock, bPlayerLocal);
		}
	}
}

void FAcBiomeMesoCullPlanner::RemoveObjectIndex(uint32 ObjectId, const FObjectState& State)
{
	for (const FCellKey& Cell : State.Cells)
	{
		if (FCellEntry* Entry = Cells.Find(Cell))
		{
			Entry->ObjectIds.Remove(ObjectId);
			--CellReferenceCount;
			if (Entry->Landblocks.IsEmpty() && Entry->ObjectIds.IsEmpty())
			{
				Cells.Remove(Cell);
			}
		}
	}
}

void FAcBiomeMesoCullPlanner::AddObjectIndex(
	uint32 ObjectId, TConstArrayView<FCellKey> ObjectCells)
{
	for (const FCellKey& Cell : ObjectCells)
	{
		Cells.FindOrAdd(Cell).ObjectIds.Add(ObjectId);
		++CellReferenceCount;
	}
}

void FAcBiomeMesoCullPlanner::RemoveObjectFromLandblocks(
	uint32 ObjectId, TConstArrayView<FCellKey> ObjectCells)
{
	TSet<uint32> Affected;
	for (const FCellKey& Cell : ObjectCells)
	{
		if (const FCellEntry* Entry = Cells.Find(Cell))
		{
			Affected.Append(Entry->Landblocks);
		}
	}
	for (uint32 Landblock : Affected)
	{
		RemoveSingleValue(Landblocks.FindChecked(Landblock).OrderedObjectIds, ObjectId);
	}
}

void FAcBiomeMesoCullPlanner::AddObjectToLandblocks(
	uint32 ObjectId, TConstArrayView<FCellKey> ObjectCells)
{
	TSet<uint32> Affected;
	for (const FCellKey& Cell : ObjectCells)
	{
		if (const FCellEntry* Entry = Cells.Find(Cell))
		{
			Affected.Append(Entry->Landblocks);
		}
	}
	for (uint32 Landblock : Affected)
	{
		AddUniqueSorted(Landblocks.FindChecked(Landblock).OrderedObjectIds, ObjectId);
	}
}

void FAcBiomeMesoCullPlanner::RebuildLandblockObjectIds(FLandblockState& Landblock)
{
	TSet<uint32> RelevantObjectIds;
	for (const FCellKey& Cell : Landblock.Cells)
	{
		if (const FCellEntry* Entry = Cells.Find(Cell))
		{
			RelevantObjectIds.Append(Entry->ObjectIds);
		}
	}
	Landblock.OrderedObjectIds = RelevantObjectIds.Array();
	Landblock.OrderedObjectIds.Sort();
}

bool FAcBiomeMesoCullPlanner::UpsertObject(
	uint64 InWorldEpoch, const FAcBiomeMesoObjectInput& Object, FString& OutError)
{
	OutError.Reset();
	if (!ValidateLimits() || WorldEpoch == 0 || InWorldEpoch != WorldEpoch || Object.ObjectId == 0 ||
		Object.ObjectEpoch == 0 || Object.HomeLandblock == 0 || Object.RadiusCm == 0 ||
		Object.MinimumZcm >= Object.MaximumZcm || !ValidateCoordinate(Object.MinimumZcm) ||
		!ValidateCoordinate(Object.MaximumZcm) ||
		(Object.Shape != EAcBiomeMesoCullShape::Circle &&
			Object.Shape != EAcBiomeMesoCullShape::Capsule))
	{
		OutError = TEXT("Meso cull object is invalid or belongs to a stale world epoch");
		return false;
	}
	FObjectState* Existing = Objects.Find(Object.ObjectId);
	const FOverflowObjectState* ExistingOverflow = OverflowObjects.Find(Object.ObjectId);
	if (Existing && Object.ObjectEpoch < Existing->Input.ObjectEpoch)
	{
		OutError = TEXT("Meso cull object epoch is stale");
		return false;
	}
	if (ExistingOverflow && Object.ObjectEpoch < ExistingOverflow->ObjectEpoch)
	{
		OutError = TEXT("Meso cull overflow object epoch is stale");
		return false;
	}
	auto RejectWithOverflow = [this, &Object, Existing](TConstArrayView<FCellKey> OverflowCells)
	{
		RecordObjectOverflow(Object, OverflowCells);
		if (Existing)
		{
			RemoveObjectFromLandblocks(Object.ObjectId, Existing->Cells);
			RemoveObjectIndex(Object.ObjectId, *Existing);
			Objects.Remove(Object.ObjectId);
		}
		InvalidatePendingIfStale();
	};
	TArray<FCellKey> NewCells;
	if (!BuildObjectCells(Object, NewCells))
	{
		RejectWithOverflow(Existing ? TConstArrayView<FCellKey>(Existing->Cells) :
			TConstArrayView<FCellKey>());
		OutError = TEXT("Meso cull object bounds exceed the bounded spatial query");
		return false;
	}
	if (!Existing && Objects.Num() >= Limits.MaximumObjectsResident)
	{
		RejectWithOverflow(NewCells);
		OutError = TEXT("Meso cull object cap exceeded; affected landblocks remain fail-hidden");
		return false;
	}
	const int32 OldReferences = Existing ? Existing->Cells.Num() : 0;
	if (CellReferenceCount - OldReferences > Limits.MaximumCellReferences - NewCells.Num())
	{
		TSet<FCellKey> OverflowCells;
		OverflowCells.Append(NewCells);
		if (Existing)
		{
			OverflowCells.Append(Existing->Cells);
		}
		RejectWithOverflow(OverflowCells.Array());
		OutError = TEXT("Meso cull object cell-reference cap exceeded");
		return false;
	}
	TSet<FCellKey> Combined;
	Combined.Append(NewCells);
	TSet<FCellKey> NewCellSet;
	NewCellSet.Append(NewCells);
	if (Existing)
	{
		Combined.Append(Existing->Cells);
	}
	int32 NewCellCount = Cells.Num();
	if (Existing)
	{
		for (const FCellKey& Cell : Existing->Cells)
		{
			const FCellEntry& Entry = Cells.FindChecked(Cell);
			if (!NewCellSet.Contains(Cell) && Entry.ObjectIds.Num() == 1 &&
				Entry.ObjectIds.Contains(Object.ObjectId) && Entry.Landblocks.IsEmpty())
			{
				--NewCellCount;
			}
		}
	}
	for (const FCellKey& Cell : NewCells)
	{
		if (!Cells.Contains(Cell))
		{
			++NewCellCount;
		}
	}
	if (NewCellCount > Limits.MaximumSpatialCells)
	{
		RejectWithOverflow(Combined.Array());
		OutError = TEXT("Meso cull spatial-cell cap exceeded");
		return false;
	}
	ClearObjectOverflow(Object.ObjectId, Object.bPlayerLocal);
	MarkCellsDirty(Combined.Array(), Object.bPlayerLocal || (Existing && Existing->Input.bPlayerLocal));
	if (Existing)
	{
		RemoveObjectFromLandblocks(Object.ObjectId, Existing->Cells);
		RemoveObjectIndex(Object.ObjectId, *Existing);
	}
	FObjectState& State = Objects.FindOrAdd(Object.ObjectId);
	State.Input = Object;
	State.Cells = MoveTemp(NewCells);
	AddObjectIndex(Object.ObjectId, State.Cells);
	AddObjectToLandblocks(Object.ObjectId, State.Cells);
	InvalidatePendingIfStale();
	return true;
}

bool FAcBiomeMesoCullPlanner::RemoveObject(
	uint64 InWorldEpoch, uint32 ObjectId, uint64 ObjectEpoch)
{
	if (WorldEpoch == 0 || InWorldEpoch != WorldEpoch)
	{
		return false;
	}
	FObjectState* Existing = Objects.Find(ObjectId);
	if (!Existing)
	{
		const FOverflowObjectState* Overflow = OverflowObjects.Find(ObjectId);
		if (!Overflow || Overflow->ObjectEpoch != ObjectEpoch)
		{
			return false;
		}
		const bool bPlayerLocal = Overflow->bPlayerLocal;
		ClearObjectOverflow(ObjectId, bPlayerLocal);
		InvalidatePendingIfStale();
		return true;
	}
	if (Existing->Input.ObjectEpoch != ObjectEpoch)
	{
		return false;
	}
	const TArray<FCellKey> OldCells = Existing->Cells;
	const bool bPlayerLocal = Existing->Input.bPlayerLocal;
	MarkCellsDirty(OldCells, bPlayerLocal);
	RemoveObjectFromLandblocks(ObjectId, OldCells);
	RemoveObjectIndex(ObjectId, *Existing);
	Objects.Remove(ObjectId);
	ClearObjectOverflow(ObjectId, bPlayerLocal);
	InvalidatePendingIfStale();
	return true;
}

void FAcBiomeMesoCullPlanner::InvalidatePendingIfStale()
{
	if (!Pending)
	{
		return;
	}
	const FLandblockState* State = Landblocks.Find(Pending->Landblock);
	if (!State || State->DirtySerial != Pending->DirtySerial)
	{
		Pending.Reset();
	}
}

bool FAcBiomeMesoCullPlanner::StartNextRebuild()
{
	if (bGlobalOverflowed)
	{
		return false;
	}
	uint32 SelectedLandblock = 0;
	bool bSelectedPlayerLocal = false;
	for (const TPair<uint32, FLandblockState>& Pair : Landblocks)
	{
		if (!Pair.Value.bDirty || Pair.Value.bRegistrationFailed ||
			Pair.Value.bObjectOverflowed)
		{
			continue;
		}
		if (SelectedLandblock == 0 ||
			(Pair.Value.bPlayerLocalPriority && !bSelectedPlayerLocal) ||
			(Pair.Value.bPlayerLocalPriority == bSelectedPlayerLocal &&
				Pair.Key < SelectedLandblock))
		{
			SelectedLandblock = Pair.Key;
			bSelectedPlayerLocal = Pair.Value.bPlayerLocalPriority;
		}
	}
	if (SelectedLandblock == 0)
	{
		return false;
	}
	FLandblockState& State = Landblocks.FindChecked(SelectedLandblock);
	Pending = MakeUnique<FPendingRebuild>();
	Pending->Landblock = SelectedLandblock;
	Pending->DirtySerial = State.DirtySerial;
	return true;
}

void FAcBiomeMesoCullPlanner::PushCandidate(FPendingRebuild::FCandidateCursor Cursor)
{
	auto Less = [](const FPendingRebuild::FCandidateCursor& Left,
		const FPendingRebuild::FCandidateCursor& Right)
	{
		return Left.PlacementIndex != Right.PlacementIndex
			? Left.PlacementIndex < Right.PlacementIndex
			: Left.Cell < Right.Cell;
	};
	int32 Child = Pending->CandidateHeap.Add(MoveTemp(Cursor));
	while (Child > 0)
	{
		const int32 Parent = (Child - 1) / 2;
		if (!Less(Pending->CandidateHeap[Child], Pending->CandidateHeap[Parent]))
		{
			break;
		}
		Swap(Pending->CandidateHeap[Child], Pending->CandidateHeap[Parent]);
		Child = Parent;
	}
}

FAcBiomeMesoCullPlanner::FPendingRebuild::FCandidateCursor
FAcBiomeMesoCullPlanner::PopCandidate()
{
	auto Less = [](const FPendingRebuild::FCandidateCursor& Left,
		const FPendingRebuild::FCandidateCursor& Right)
	{
		return Left.PlacementIndex != Right.PlacementIndex
			? Left.PlacementIndex < Right.PlacementIndex
			: Left.Cell < Right.Cell;
	};
	FPendingRebuild::FCandidateCursor Result = Pending->CandidateHeap[0];
	FPendingRebuild::FCandidateCursor Last = Pending->CandidateHeap.Last();
	Pending->CandidateHeap.RemoveAt(Pending->CandidateHeap.Num() - 1, 1, EAllowShrinking::No);
	if (!Pending->CandidateHeap.IsEmpty())
	{
		Pending->CandidateHeap[0] = MoveTemp(Last);
		int32 Parent = 0;
		for (;;)
		{
			const int32 LeftChild = Parent * 2 + 1;
			if (LeftChild >= Pending->CandidateHeap.Num())
			{
				break;
			}
			const int32 RightChild = LeftChild + 1;
			const int32 SmallerChild = RightChild < Pending->CandidateHeap.Num() &&
				Less(Pending->CandidateHeap[RightChild], Pending->CandidateHeap[LeftChild])
				? RightChild : LeftChild;
			if (!Less(Pending->CandidateHeap[SmallerChild], Pending->CandidateHeap[Parent]))
			{
				break;
			}
			Swap(Pending->CandidateHeap[Parent], Pending->CandidateHeap[SmallerChild]);
			Parent = SmallerChild;
		}
	}
	return Result;
}

bool FAcBiomeMesoCullPlanner::ContainsPlacement(
	const FAcBiomeMesoObjectInput& Object, const FAcBiomeMesoPlacementInput& Placement) const
{
	if (Placement.WorldZcm < Object.MinimumZcm || Placement.WorldZcm >= Object.MaximumZcm)
	{
		return false;
	}
	const double PointX = static_cast<double>(Placement.WorldXcm);
	const double PointY = static_cast<double>(Placement.WorldYcm);
	const double StartX = static_cast<double>(Object.StartXcm);
	const double StartY = static_cast<double>(Object.StartYcm);
	const double RadiusSquared = static_cast<double>(Object.RadiusCm) * Object.RadiusCm;
	if (Object.Shape == EAcBiomeMesoCullShape::Circle)
	{
		const double DeltaX = PointX - StartX;
		const double DeltaY = PointY - StartY;
		return DeltaX * DeltaX + DeltaY * DeltaY < RadiusSquared;
	}
	const double SegmentX = static_cast<double>(Object.EndXcm - Object.StartXcm);
	const double SegmentY = static_cast<double>(Object.EndYcm - Object.StartYcm);
	const double LengthSquared = SegmentX * SegmentX + SegmentY * SegmentY;
	double Alpha = 0.0;
	if (LengthSquared > 0.0)
	{
		Alpha = FMath::Clamp(
			((PointX - StartX) * SegmentX + (PointY - StartY) * SegmentY) / LengthSquared,
			0.0, 1.0);
	}
	const double DeltaX = PointX - (StartX + Alpha * SegmentX);
	const double DeltaY = PointY - (StartY + Alpha * SegmentY);
	return DeltaX * DeltaX + DeltaY * DeltaY < RadiusSquared;
}

void FAcBiomeMesoCullPlanner::Tick()
{
	if (WorldEpoch == 0 || !ValidateLimits())
	{
		return;
	}
	InvalidatePendingIfStale();
	if (!Pending && !StartNextRebuild())
	{
		return;
	}
	FLandblockState* State = Landblocks.Find(Pending->Landblock);
	if (!State)
	{
		Pending.Reset();
		return;
	}
	int32 ObjectsRemaining = Limits.MaximumObjectsPerTick;
	int32 QueriesRemaining = Limits.MaximumQueriesPerTick;
	int32 PlacementsRemaining = Limits.MaximumPlacementsPerTick;
	int32 UpdatesRemaining = Limits.MaximumCullUpdatesPerTick;
	while (Pending)
	{
		if (Pending->CurrentObjectId == 0)
		{
			if (Pending->ObjectIndex >= State->OrderedObjectIds.Num())
			{
				State->CommittedCulled = MoveTemp(Pending->Culled);
				State->bDirty = false;
				State->bPlayerLocalPriority = false;
				Pending.Reset();
				return;
			}
			if (ObjectsRemaining <= 0)
			{
				return;
			}
			Pending->CurrentObjectId = State->OrderedObjectIds[Pending->ObjectIndex++];
			Pending->ObjectCellIndex = 0;
			Pending->CandidateHeap.Reset();
			--ObjectsRemaining;
		}
		const FObjectState* Object = Objects.Find(Pending->CurrentObjectId);
		if (!Object)
		{
			Pending->CurrentObjectId = 0;
			continue;
		}
		while (Pending->ObjectCellIndex < Object->Cells.Num() && QueriesRemaining > 0)
		{
			const FCellKey& Cell = Object->Cells[Pending->ObjectCellIndex++];
			--QueriesRemaining;
			if (const TArray<int32>* Indices = State->PlacementIndicesByCell.Find(Cell))
			{
				if (!Indices->IsEmpty())
				{
					PushCandidate({Cell, 0, (*Indices)[0]});
				}
			}
		}
		if (Pending->ObjectCellIndex < Object->Cells.Num())
		{
			return;
		}
		if (Pending->CandidateHeap.IsEmpty())
		{
			Pending->CurrentObjectId = 0;
			continue;
		}
		if (PlacementsRemaining <= 0 || UpdatesRemaining <= 0)
		{
			return;
		}
		FPendingRebuild::FCandidateCursor Cursor = PopCandidate();
		--PlacementsRemaining;
		const FAcBiomeMesoPlacementInput& Placement =
			State->Placements[Cursor.PlacementIndex].Input;
		if (ContainsPlacement(Object->Input, Placement) && !Pending->Culled.Contains(Placement.PlacementKey))
		{
			Pending->Culled.Add(Placement.PlacementKey);
			--UpdatesRemaining;
		}
		const TArray<int32>& CellPlacements =
			State->PlacementIndicesByCell.FindChecked(Cursor.Cell);
		++Cursor.CellPlacementIndex;
		if (Cursor.CellPlacementIndex < CellPlacements.Num())
		{
			Cursor.PlacementIndex = CellPlacements[Cursor.CellPlacementIndex];
			PushCandidate(MoveTemp(Cursor));
		}
		if (Pending->CandidateHeap.IsEmpty())
		{
			Pending->CurrentObjectId = 0;
		}
	}
}

FAcBiomeMesoCullReadiness FAcBiomeMesoCullPlanner::GetReadiness(uint32 Landblock) const
{
	FAcBiomeMesoCullReadiness Result;
	Result.WorldEpoch = WorldEpoch;
	Result.Landblock = Landblock;
	const FLandblockState* State = Landblocks.Find(Landblock);
	if (!State)
	{
		return Result;
	}
	Result.StreamGeneration = State->StreamGeneration;
	Result.CullGeneration = State->CullGeneration;
	Result.Status = State->bDirty || State->bRegistrationFailed ||
		State->bObjectOverflowed || bGlobalOverflowed
		? EAcBiomeMesoCullReadiness::RevealWithMesoHidden
		: EAcBiomeMesoCullReadiness::Ready;
	return Result;
}

bool FAcBiomeMesoCullPlanner::IsPlacementCulled(
	uint32 Landblock, const FAcBiomeDigest& PlacementKey) const
{
	const FLandblockState* State = Landblocks.Find(Landblock);
	return State && !State->bDirty && !State->bRegistrationFailed &&
		!State->bObjectOverflowed && !bGlobalOverflowed &&
		State->CommittedCulled.Contains(PlacementKey);
}

int32 FAcBiomeMesoCullPlanner::GetRegisteredLandblockCount() const
{
	return Landblocks.Num();
}

int32 FAcBiomeMesoCullPlanner::GetPendingLandblockCount() const
{
	int32 Count = 0;
	for (const TPair<uint32, FLandblockState>& Pair : Landblocks)
	{
		Count += Pair.Value.bDirty && !Pair.Value.bRegistrationFailed &&
			!Pair.Value.bObjectOverflowed && !bGlobalOverflowed ? 1 : 0;
	}
	return Count;
}
