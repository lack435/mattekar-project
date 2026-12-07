#include "AcOlthoiWideRoomGenerator.h"

#include "AcBridgeLog.h"
#include "AcOlthoiWideRoomGeneratorBridgeHall.h"
#include "AcOlthoiWideRoomGeneratorDressing.h"
#include "AcOlthoiWideRoomGeneratorFit.h"
#include "AcOlthoiWideRoomGeneratorGallery.h"
#include "AcOlthoiWideRoomGeneratorGeneralGallery.h"
#include "AcOlthoiWideRoomGeneratorPack.h"
#include "AcOlthoiWideRoomGeneratorRoom.h"
#include "AcOlthoiWideRoomRecipe.h"
#include "Algo/Count.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

namespace AcOlthoiWideRoomGenerator
{
/** The recipe's inputs every family reads, parsed once per session. */
struct FGeneratorInputs
{
	FFitInputs Fit;
	FWideRoomLayouts Layouts;
	FGalleryLayouts Galleries;
	FRouteDonor Donor;
};

// The variant that adds the Sanctuary bank fillet (olthoi_gallery_floors.bank).
static const TCHAR* const BankFilletLayout = TEXT("ramp_away_short_y_outlet");

TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> FGenerationCache::Find(const FSHAHash& Key) const
{
	return Rooms.Find(Key);
}

TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> FGenerationCache::Add(const FSHAHash& Key, TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> Fit)
{
	return Rooms.Add(Key, MoveTemp(Fit));
}

TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe> FGenerationCache::FindRoutes(const FSHAHash& Key) const
{
	return RouteTemplates.Find(Key);
}

TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe> FGenerationCache::AddRoutes(const FSHAHash& Key,
	TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe> Routes)
{
	return RouteTemplates.Add(Key, MoveTemp(Routes));
}

TArray<TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>> FitRooms(FGenerationCache& Session, TConstArrayView<FSHAHash> Keys,
	TFunctionRef<TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>(int32 Job)> Fitter, TArray<bool>* bOutFitted)
{
	return AcDungeonGeneration::FitDistinct<TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>>(Keys,
		[&Session](const FSHAHash& Key) { return Session.Find(Key); },
		[&Session](const FSHAHash& Key, TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> Fit) { return Session.Add(Key, MoveTemp(Fit)); },
		Fitter, bOutFitted);
}

// Pack every owner in parallel; OutPacked keeps the owners' order. On failure, OutFailed is the first failing owner.
static bool PackOwners(const FOwners& Owners, TFunctionRef<bool(const FOwner&, FPackedRecord&, FString&)> Pack,
	TArray<FPackedRecord>& OutPacked, int32& OutFailed, FString& OutError)
{
	TArray<FString> Errors;
	TArray<bool> Packed;
	OutPacked.SetNum(Owners.Items.Num());
	Errors.SetNum(Owners.Items.Num());
	Packed.Init(false, Owners.Items.Num());
	AcDungeonGeneration::ForEachJob(Owners.Items.Num(), [&](int32 Index) { Packed[Index] = Pack(*Owners.Items[Index], OutPacked[Index], Errors[Index]); });
	OutFailed = Packed.Find(false);
	if (OutFailed == INDEX_NONE) { return true; }
	OutError = MoveTemp(Errors[OutFailed]);
	return false;
}

static TSharedPtr<const FGeneratorInputs, ESPMode::ThreadSafe> ParseInputs(const FAcOlthoiWideRoomRecipe& Recipe)
{
	const TSharedPtr<FGeneratorInputs, ESPMode::ThreadSafe> Inputs = MakeShared<FGeneratorInputs, ESPMode::ThreadSafe>();
	FString Error;
	if (!Inputs->Fit.Load(Recipe) || !Inputs->Layouts.Load(Recipe) || !Inputs->Galleries.Load(Recipe) || !Inputs->Donor.Load(Inputs->Fit, Error))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: the recipe payload lacks a wide-room section; generating nothing"));
		return nullptr;
	}
	return Inputs;
}

TSharedPtr<const FGeneratorInputs, ESPMode::ThreadSafe> FGenerationCache::Inputs(const FAcOlthoiWideRoomRecipe& Recipe)
{
	FScopeLock Guard(&Lock);
	if (!bParsed)
	{
		Parsed = ParseInputs(Recipe);
		bParsed = true;
	}
	return Parsed;
}

bool HasSeed(const FBlockSnapshot& Block)
{
	for (const TPair<uint32, FAcEnvCell>& Pair : Block.Cells)
	{
		const FAcEnvCell& Cell = Pair.Value;
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			if (Cell.Surfaces.IsValidIndex(Patch.Slot) && FinishRole(Cell.Surfaces[Patch.Slot]) != ERole::None) { return true; }
		}
		if (Cell.Statics.ContainsByPredicate([](const FAcScenePlacement& Static) { return Static.ModelId == TimberBridgeModel; }))
		{
			return true;
		}
	}
	return false;
}

FSHAHash GenerationKey(TConstArrayView<FRow> Rows)
{
	// Local deduplication includes native patch outlines and the mapping phase. Cells become their
	// rank in cell order and an opening to a cell outside the rows becomes "outside", as in Python.
	TMap<uint32, int32> Labels;
	for (int32 Index = 0; Index < Rows.Num(); ++Index) { Labels.Add(Rows[Index].Cell, Index); }
	AcDungeonGeneration::FKeyWriter Writer;
	for (const FRow& Row : Rows)
	{
		Writer.Word(Labels[Row.Cell]);
		Writer.Word(Row.bRoom ? 1 : 0);
		Writer.Word(Row.Shape);
		Writer.Word(Row.bTimberBridge ? 1 : 0);
		Writer.Vector(Row.Position);
		Writer.Number(Row.Rotation.W); Writer.Number(Row.Rotation.X); Writer.Number(Row.Rotation.Y); Writer.Number(Row.Rotation.Z);
		Writer.Word(Row.Surfaces.Num());
		for (const uint32 Surface : Row.Surfaces) { Writer.Word(Surface); }
		Writer.Vector(Row.Low);
		Writer.Vector(Row.High);
		Writer.Word(Row.Faces.Num());
		for (const FFace& Face : Row.Faces) { Writer.Word(Face.Finish); Writer.Vector(Face.Normal); Writer.Number(Face.Distance); Writer.Number(Face.Area); }
		Writer.Word(Row.Portals.Num());
		for (const FPortalRow& Portal : Row.Portals)
		{
			const int32* Label = Labels.Find(Portal.Other);
			Writer.Word(Portal.Polygon);
			Writer.Word(Label ? static_cast<uint32>(*Label) : MAX_uint32);
			Writer.Word(Portal.bHasBounds ? 1 : 0);
			if (Portal.bHasBounds) { Writer.Vector(Portal.Min); Writer.Vector(Portal.Max); }
		}
		Writer.Word(Row.Patches.Num());
		for (const FAcEnvCellPatch& Patch : Row.Patches)
		{
			Writer.Word(Patch.Slot);
			Writer.Vector(Patch.Normal);
			Writer.Number(Patch.Distance);
			Writer.Word(Patch.Outline.Num());
			for (const FVector2D& Point : Patch.Outline) { Writer.Number(Point.X); Writer.Number(Point.Y); }
		}
	}
	return Writer.Finish();
}

// One surveyed room of the bake's main loop: fit it with its branch, then pack every owner.
static TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> FitRoom(TConstArrayView<FRow> Rows, const FGeneratorInputs& Inputs,
	TFunctionRef<bool(FOwners& OutOwners, FString& OutError)> Fitter)
{
	const TSharedPtr<FRoomFit, ESPMode::ThreadSafe> Fit = MakeShared<FRoomFit, ESPMode::ThreadSafe>();
	Fit->RowRecords.Init(INDEX_NONE, Rows.Num());
	FOwners Owners;
	FString Error;
	const double Start = FPlatformTime::Seconds();
	if (!Fitter(Owners, Error))
	{
		UE_LOG(LogAcWorldStream, Verbose, TEXT("OlthoiWideRoom: room at %08X not generated: %s"), Rows.IsEmpty() ? 0u : Rows[0].Cell, *Error);
		return Fit;
	}
	const double Packing = FPlatformTime::Seconds();
	TArray<FPackedRecord> Packed;
	int32 Failed = INDEX_NONE;
	if (!PackOwners(Owners, [&Inputs](const FOwner& Owner, FPackedRecord& OutRecord, FString& OutError)
		{
			return PackRecord(Owner, Inputs.Fit, OutRecord, OutError);
		}, Packed, Failed, Error))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: owner %08X not packed: %s"), Owners.Items[Failed]->Cell, *Error);
		return Fit;
	}
	for (int32 Index = 0; Index < Owners.Items.Num(); ++Index)
	{
		const uint32 Cell = Owners.Items[Index]->Cell;
		const int32 Row = Rows.IndexOfByPredicate([Cell](const FRow& Candidate) { return Candidate.Cell == Cell; });
		if (Row != INDEX_NONE) { Fit->RowRecords[Row] = Fit->Records.Num(); }
		Fit->Records.Add(Packed[Index].Record);
		Fit->Levels.Append(MoveTemp(Packed[Index].Levels));
	}
	Fit->bFitted = true;
	UE_LOG(LogAcWorldStream, Log, TEXT("OlthoiWideRoom: fitted room at %08X: %d records in %.3f s (%.3f s packing and LOD plans)"),
		Rows[0].Cell, Fit->Records.Num(), FPlatformTime::Seconds() - Start, FPlatformTime::Seconds() - Packing);
	return Fit;
}

// One general-gallery cell's owner, packed (olthoi_general_gallery.add_rooms' shared record).
static TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> FitGalleryCell(const FGalleryCell& Cell, const FFitInputs& Inputs)
{
	const TSharedPtr<FRoomFit, ESPMode::ThreadSafe> Fit = MakeShared<FRoomFit, ESPMode::ThreadSafe>();
	Fit->RowRecords.Init(INDEX_NONE, 1);
	FOwner Owner;
	FitGeneralGalleryOwner(Cell, Inputs, Owner);
	FPackedRecord Packed;
	FString Error;
	if (!PackRecord(Owner, Inputs, Packed, Error))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: gallery owner %08X not packed: %s"), Cell.Cell, *Error);
		return Fit;
	}
	Fit->RowRecords[0] = 0;
	Fit->Records.Add(Packed.Record);
	Fit->Levels = MoveTemp(Packed.Levels);
	Fit->bFitted = true;
	return Fit;
}

// One recognised bridge hall: owners_for, then pack every owner; only owners with pieces or lights bind a row.
static TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> FitBridgeHallRoom(TConstArrayView<FRow> Rows, const FBridgeHall& Hall,
	const FFitInputs& Inputs)
{
	const TSharedPtr<FRoomFit, ESPMode::ThreadSafe> Fit = MakeShared<FRoomFit, ESPMode::ThreadSafe>();
	Fit->RowRecords.Init(INDEX_NONE, Rows.Num());
	const double Start = FPlatformTime::Seconds();
	FOwners Owners;
	FString Error;
	if (!FitBridgeHall(Rows, Hall, Inputs, Owners, Error))
	{
		// The bake prints BRIDGE_HALL_SKIP and claims none of the hall's cells.
		UE_LOG(LogAcWorldStream, Log, TEXT("OlthoiWideRoom: bridge hall at %08X skipped: %s"), Hall.At(0, 0, 0), *Error);
		return Fit;
	}
	const double Packing = FPlatformTime::Seconds();
	TArray<FPackedRecord> Packed;
	int32 Failed = INDEX_NONE;
	if (!PackOwners(Owners, [&Inputs](const FOwner& Owner, FPackedRecord& OutRecord, FString& OutError)
		{
			return PackBridgeRecord(Owner, Inputs, OutRecord, OutError);
		}, Packed, Failed, Error))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: bridge owner %08X not packed: %s"), Owners.Items[Failed]->Cell, *Error);
		return Fit;
	}
	for (int32 Index = 0; Index < Owners.Items.Num(); ++Index)
	{
		const FPackedRecord& Record = Packed[Index];
		if (Record.Record->GetArrayField(TEXT("pieces")).IsEmpty() && Record.Record->GetArrayField(TEXT("lights")).IsEmpty()) { continue; }
		const uint32 Cell = Owners.Items[Index]->Cell;
		const int32 Row = Rows.IndexOfByPredicate([Cell](const FRow& Candidate) { return Candidate.Cell == Cell; });
		if (Row == INDEX_NONE) { continue; }
		Fit->RowRecords[Row] = Fit->Records.Num();
		Fit->Records.Add(Record.Record);
		Fit->Levels.Append(Record.Levels);
	}
	Fit->bFitted = true;
	UE_LOG(LogAcWorldStream, Log, TEXT("OlthoiWideRoom: fitted bridge hall at %08X: %d bays, %d records in %.3f s (%.3f s packing and LOD plans)"),
		Hall.At(0, 0, 0), Rows.Num(), Fit->Records.Num(), FPlatformTime::Seconds() - Start, FPlatformTime::Seconds() - Packing);
	return Fit;
}

// olthoi_bridge_hall.add_rooms after the main loop: a recognised hall none of whose cells the main loop claimed.
static void GenerateBridgeHalls(const FBlockSnapshot& Block, const FGeneratorInputs& Inputs, FGenerationCache& Session,
	FGeneratedBlock& Result)
{
	TSet<uint32> Claimed;
	for (const FGeneratedBlock::FCell& Cell : Result.Cells) { Claimed.Add(Cell.FullCellId); }
	for (const FBridgeHall& Hall : FindBridgeHalls(Block))
	{
		if (Hall.Room.ContainsByPredicate([&Claimed](uint32 Cell) { return Claimed.Contains(Cell); })) { continue; }
		const TSet<uint32> Room(Hall.Room);
		TArray<FRow> Rows;
		FString Error;
		if (!MeasuredRows(Block, Room, Room, Rows, Error))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: bridge hall at %08X not measured: %s"), Hall.At(0, 0, 0), *Error);
			continue;
		}
		// The hall's rows decide its fit (the grid is read from them), so equal rows share it.
		FSHA1 Tagged;
		const FSHAHash Rooms = GenerationKey(Rows);
		Tagged.UpdateWithString(TEXT("bridge_hall"), 11);
		Tagged.Update(Rooms.Hash, sizeof(Rooms.Hash));
		Tagged.Final();
		FSHAHash Key;
		Tagged.GetHash(Key.Hash);
		TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> Fit = Session.Find(Key);
		if (!Fit) { Fit = Session.Add(Key, FitBridgeHallRoom(Rows, Hall, Inputs.Fit)); }
		if (!Fit->bFitted) { continue; }
		const int32 Base = Result.Records.Num();
		Result.Records.Append(Fit->Records);
		Result.Levels.Append(Fit->Levels);
		for (int32 Row = 0; Row < Rows.Num(); ++Row)
		{
			if (Fit->RowRecords[Row] != INDEX_NONE)
			{
				Result.Cells.Add({Rows[Row].Cell, Base + Fit->RowRecords[Row], {}, PassOf(EAcOlthoiWideRoomPass::Bridge)});
			}
		}
	}
}

// olthoi_general_gallery.add_rooms after the main loop and the bridge hall: a chamber with any claimed cell is skipped.
static void GenerateGeneralGalleries(const FBlockSnapshot& Block, const FGeneratorInputs& Inputs, FGenerationCache& Session,
	FGeneratedBlock& Result)
{
	TSet<uint32> Claimed;
	for (const FGeneratedBlock::FCell& Cell : Result.Cells) { Claimed.Add(Cell.FullCellId); }
	// Describe every chamber first, fit the block's new owners in parallel, then bind in chamber order.
	const double Start = FPlatformTime::Seconds();
	TArray<TPair<uint32, int32>> Chambers; // first cell, cell count
	TArray<FGalleryCell> Cells;
	TArray<int32> Ends;
	for (const TArray<uint32>& Chamber : GeneralGalleryChambers(Block))
	{
		// A bespoke layout can deliberately leave some bays to the runtime kit.
		if (Chamber.ContainsByPredicate([&Claimed](uint32 Cell) { return Claimed.Contains(Cell); })) { continue; }
		TArray<FGalleryCell> Described;
		FString Error;
		if (!DescribeChamber(Block, Chamber, Described, Error))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: gallery chamber at %08X not generated: %s"), Chamber[0], *Error);
			continue;
		}
		Chambers.Emplace(Chamber[0], Chamber.Num());
		Cells.Append(MoveTemp(Described));
		Ends.Add(Cells.Num());
	}
	TArray<FSHAHash> Keys;
	for (const FGalleryCell& Cell : Cells) { Keys.Add(Cell.Key); }
	TArray<bool> bFitted;
	const TArray<TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>> Fits = FitRooms(Session, Keys,
		[&Cells, &Inputs](int32 Job) { return FitGalleryCell(Cells[Job], Inputs.Fit); }, &bFitted);
	TMap<const FRoomFit*, int32> Bases;
	int32 Begin = 0;
	for (int32 Chamber = 0; Chamber < Chambers.Num(); ++Chamber)
	{
		int32 Fitted = 0;
		for (int32 Index = Begin; Index < Ends[Chamber]; ++Index)
		{
			Fitted += bFitted[Index] ? 1 : 0;
			const TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>& Fit = Fits[Index];
			if (!Fit->bFitted) { continue; }
			int32 Base = 0;
			if (const int32* Known = Bases.Find(Fit.Get())) { Base = *Known; }
			else
			{
				Base = Result.Records.Num();
				Bases.Add(Fit.Get(), Base);
				Result.Records.Append(Fit->Records);
				Result.Levels.Append(Fit->Levels);
			}
			Result.Cells.Add({Cells[Index].Cell, Base + Fit->RowRecords[0], {}, PassOf(EAcOlthoiWideRoomPass::Gallery)});
		}
		Begin = Ends[Chamber];
		UE_LOG(LogAcWorldStream, Verbose, TEXT("OlthoiWideRoom: fitted general gallery at %08X: %d cells, %d new owners"),
			Chambers[Chamber].Key, Chambers[Chamber].Value, Fitted);
	}
	if (!Chambers.IsEmpty())
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("OlthoiWideRoom: general galleries of %04X: %d chambers, %d cells, %d new owners in %.3f s"),
			Block.Word, Chambers.Num(), Cells.Num(), Algo::Count(bFitted, true),
			FPlatformTime::Seconds() - Start);
	}
}

// One chamber's template: dress its routes and pack every owner that carries spines.
static TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe> FitRoutes(TConstArrayView<FRow> Rows, TConstArrayView<uint32> Chamber,
	const FGeneratorInputs& Inputs, const TMap<uint32, int32>& CellIndex, const FGeneratedBlock& Result)
{
	const TSharedPtr<FRouteTemplate, ESPMode::ThreadSafe> Routes = MakeShared<FRouteTemplate, ESPMode::ThreadSafe>();
	TArray<FGallerySkin> Skins;
	for (const uint32 Cell : Chamber)
	{
		const FJsonObject& Record = *Result.Records[Result.Cells[CellIndex[Cell]].Record];
		for (const TSharedPtr<FJsonValue>& Value : Record.GetArrayField(TEXT("pieces")))
		{
			const FString Name = Value->AsObject()->GetStringField(TEXT("name"));
			if (Name != TEXT("wall") && Name != TEXT("floor") && Name != TEXT("crown")) { continue; }
			const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe>* Raw = Result.Levels.Find(Value->AsObject().Get());
			FGallerySkin& Skin = Skins.AddDefaulted_GetRef();
			Skin.Kind = Name == TEXT("wall") ? EKind::Wall : Name == TEXT("floor") ? EKind::Floor : EKind::Crown;
			Skin.Cell = Cell;
			if (!Raw || !FirstLevel(**Raw, Skin.Mesh))
			{
				UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: gallery skin of %08X unreadable; no routes"), Cell);
				return Routes;
			}
		}
	}
	FOwners Owners;
	FString Error;
	if (!DressGalleryRoutes(Rows, Skins, Inputs.Fit, Inputs.Donor, Owners, Error))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: gallery routes at %08X not generated: %s"), Chamber[0], *Error);
		return Routes;
	}
	for (const TUniquePtr<FOwner>& Owner : Owners.Items)
	{
		if (Owner->Spines.IsEmpty()) { continue; }
		FPackedRecord Packed;
		const int32 Label = Rows.IndexOfByPredicate([&Owner](const FRow& Row) { return Row.Cell == Owner->Cell; });
		if (Label == INDEX_NONE || !PackRouteRecord(*Owner, Inputs.Fit, Packed, Error))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: route owner %08X not packed: %s"), Owner->Cell, *Error);
			Routes->Entries.Reset();
			Routes->Levels.Reset();
			return Routes;
		}
		Routes->Entries.Emplace(Label, Packed.Record);
		Routes->Levels.Append(MoveTemp(Packed.Levels));
	}
	return Routes;
}

// add_routes' row order: (position, shape, rotation, cell), as Python compares the tuples.
static bool RouteRowBefore(const FRow& A, const FRow& B)
{
	const double Left[8] = {A.Position.X, A.Position.Y, A.Position.Z, static_cast<double>(A.Shape), A.Rotation.W, A.Rotation.X, A.Rotation.Y,
		A.Rotation.Z};
	const double Right[8] = {B.Position.X, B.Position.Y, B.Position.Z, static_cast<double>(B.Shape), B.Rotation.W, B.Rotation.X, B.Rotation.Y,
		B.Rotation.Z};
	for (int32 Index = 0; Index < 8; ++Index)
	{
		if (Left[Index] != Right[Index]) { return Left[Index] < Right[Index]; }
	}
	return A.Cell < B.Cell;
}

// add_routes' template key over the sorted rows.
static FSHAHash RouteKey(TConstArrayView<FRow> Rows, const TMap<uint32, int32>& CellIndex, const FGeneratedBlock& Result)
{
	// The sorted rows' placed surfaces, room owner records and openings, each word 64-bit.
	AcDungeonGeneration::FKeyWriter Writer;
	Writer.Wide(Rows.Num());
	for (const FRow& Row : Rows)
	{
		Writer.Wide(Row.Shape);
		Writer.Wide(Row.Surfaces.Num());
		for (const uint32 Surface : Row.Surfaces) { Writer.Wide(Surface); }
		Writer.Number(Row.Position.X); Writer.Number(Row.Position.Y); Writer.Number(Row.Position.Z);
		Writer.Number(Row.Rotation.W); Writer.Number(Row.Rotation.X); Writer.Number(Row.Rotation.Y); Writer.Number(Row.Rotation.Z);
		// The owner record's identity: the session shares one object per gallery owner key, as the bake shares an index.
		Writer.Wide(Row.bRoom ? reinterpret_cast<uint64>(Result.Records[Result.Cells[CellIndex[Row.Cell]].Record].Get()) : 0);
		Writer.Wide(Row.Portals.Num());
		for (const FPortalRow& Portal : Row.Portals)
		{
			const int32 Label = Rows.IndexOfByPredicate([&Portal](const FRow& Other) { return Other.Cell == Portal.Other; });
			Writer.Wide(Portal.Polygon);
			Writer.Wide(Label == INDEX_NONE ? MAX_uint64 : static_cast<uint64>(Label));
		}
	}
	return Writer.Finish();
}

// olthoi_gallery_route_cache.add_routes, last: chambers whose every cell is a general-gallery owner get
// route dressing, bound to each owner's cell (beside its record, or as its only record).
static void GenerateRoutes(const FBlockSnapshot& Block, const FGeneratorInputs& Inputs, FGenerationCache& Session,
	FGeneratedBlock& Result)
{
	TMap<uint32, int32> CellIndex;
	for (int32 Index = 0; Index < Result.Cells.Num(); ++Index) { CellIndex.Add(Result.Cells[Index].FullCellId, Index); }
	// Measure and key every routed chamber first, fit the block's new templates in parallel, then bind
	// in chamber order. A bind only adds cells no gallery claimed, which no later chamber's key or fit reads.
	struct FRouted
	{
		TArray<uint32> Chamber;
		TArray<FRow> Rows;
	};
	const double Start = FPlatformTime::Seconds();
	TArray<FRouted> Routed;
	TArray<FSHAHash> Keys;
	for (TArray<uint32>& Chamber : GeneralGalleryChambers(Block))
	{
		const bool bGallery = !Chamber.ContainsByPredicate([&](uint32 Cell)
		{
			const int32* Index = CellIndex.Find(Cell);
			bool bFallback = false;
			return !Index || !Result.Records[Result.Cells[*Index].Record]->TryGetBoolField(TEXT("gallery_fallback"), bFallback) || !bFallback;
		});
		if (!bGallery) { continue; }
		const TSet<uint32> Room(Chamber);
		TSet<uint32> Near(Room);
		for (const uint32 Cell : Chamber)
		{
			for (const FAcEnvCellPortal& Portal : Block.Find(Cell)->Portals)
			{
				if (Block.Find(PortalCell(Block.Word, Portal))) { Near.Add(PortalCell(Block.Word, Portal)); }
			}
		}
		TArray<FRow> Rows;
		FString Error;
		if (!MeasuredRows(Block, Room, Near, Rows, Error))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: gallery routes at %08X not measured: %s"), Chamber[0], *Error);
			continue;
		}
		Rows.StableSort(RouteRowBefore);
		// Equal placed surfaces and openings give the same support and dressing.
		// Rebind their streaming owners in this room's own landblock.
		Keys.Add(RouteKey(Rows, CellIndex, Result));
		Routed.Add({MoveTemp(Chamber), MoveTemp(Rows)});
	}
	TArray<bool> bFitted;
	const TArray<TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe>> Templates = AcDungeonGeneration::FitDistinct<TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe>>(
		Keys, [&Session](const FSHAHash& Key) { return Session.FindRoutes(Key); },
		[&Session](const FSHAHash& Key, TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe> Routes) { return Session.AddRoutes(Key, MoveTemp(Routes)); },
		[&](int32 Job) { return FitRoutes(Routed[Job].Rows, Routed[Job].Chamber, Inputs, CellIndex, Result); }, &bFitted);
	for (int32 Job = 0; Job < Routed.Num(); ++Job)
	{
		const TArray<uint32>& Chamber = Routed[Job].Chamber;
		const TArray<FRow>& Rows = Routed[Job].Rows;
		const TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe>& Routes = Templates[Job];
		TArray<TSharedPtr<FJsonValue>> Hosts;
		for (const uint32 Host : Chamber) { Hosts.Add(MakeShared<FJsonValueNumber>(Host & 0xFFFF)); }
		if (!Routes->Entries.IsEmpty()) { Result.Levels.Append(Routes->Levels); }
		for (const TPair<int32, TSharedPtr<FJsonObject>>& Entry : Routes->Entries)
		{
			const uint32 Cell = Rows[Entry.Key].Cell;
			// The template is shared by every bind in the session, on any worker: copy it with its own key set.
			const TSharedPtr<FJsonObject> Record = CopyObject(*Entry.Value);
			Record->SetArrayField(TEXT("route_hosts"), Hosts);
			// A claimed cell (a bridge-hall owner too) keeps its record and gains the route beside it.
			if (const int32* Index = CellIndex.Find(Cell))
			{
				const int32 Added = Result.Records.Add(Record);
				Result.Cells[*Index].Extras.Add(Added);
			}
			else
			{
				const int32 Added = Result.Records.Add(Record);
				CellIndex.Add(Cell, Result.Cells.Add({Cell, Added, {}, PassOf(EAcOlthoiWideRoomPass::Routes)}));
			}
		}
		UE_LOG(LogAcWorldStream, Verbose, TEXT("OlthoiWideRoom: gallery routes at %08X: %d route records%s"), Chamber[0],
			Routes->Entries.Num(), bFitted[Job] ? TEXT("") : TEXT(" (template)"));
	}
	if (!Routed.IsEmpty())
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("OlthoiWideRoom: gallery routes of %04X: %d chambers, %d new templates in %.3f s"), Block.Word,
			Routed.Num(), Algo::Count(bFitted, true), FPlatformTime::Seconds() - Start);
	}
}

FGeneratedBlock GenerateBlock(const FBlockSnapshot& Block, const FAcOlthoiWideRoomRecipe* Recipe, FGenerationCache* Cache)
{
	FGeneratedBlock Result;
	if (!Recipe) { return Result; }
	FGenerationCache Local;
	FGenerationCache& Session = Cache ? *Cache : Local;
	const TSharedPtr<const FGeneratorInputs, ESPMode::ThreadSafe> Inputs = Session.Inputs(*Recipe);
	if (!Inputs) { return Result; }
	// The main loop's rooms: survey and select every seed in file order, fit the block's new rooms in
	// parallel, then bind in seed order, so the output is the sequential bake's.
	struct FSeedRoom
	{
		TArray<FRow> Rows;
		TArray<TPair<uint32, FString>> Groups;
		const FJsonObject* Bank = nullptr;
		FFrame Frame;
		FString Layout;
	};
	const double Start = FPlatformTime::Seconds();
	TArray<FSeedRoom> Seeds;
	TArray<FSHAHash> Keys;
	for (const TPair<uint32, FAcEnvCell>& Seed : Block.Cells)
	{
		// A bank candidate never falls through to the profile branch, as in the bake.
		const bool bClosedBank = IsClosedBankCandidate(Seed.Value);
		const bool bOffsetBank = IsOffsetBankCandidate(Seed.Value);
		if (!bClosedBank && !bOffsetBank && !IsWideRoomCandidate(Seed.Value)) { continue; }
		TArray<FRow> Rows;
		FString Error;
		if (!SurveyRoom(Block, Seed.Key, Rows, Error)) { continue; }
		TArray<TPair<uint32, FString>> Groups;
		const FJsonObject* Bank = nullptr;
		FFrame Frame;
		FString Layout;
		if (!bClosedBank || !Inputs->Galleries.SelectGallery(Rows, Seed.Key, Groups))
		{
			if (bClosedBank || bOffsetBank)
			{
				Bank = Inputs->Galleries.MatchBank(Rows, Seed.Key, bClosedBank, Frame);
				if (!Bank) { continue; }
			}
			else if (!RoomFrame(Rows, Frame, Error) || !Inputs->Layouts.Match(Rows, Frame, Layout) || Layout.IsEmpty())
			{
				continue;
			}
		}
		Keys.Add(GenerationKey(Rows));
		Seeds.Add({MoveTemp(Rows), MoveTemp(Groups), Bank, Frame, MoveTemp(Layout)});
	}
	const double Surveyed = FPlatformTime::Seconds();
	TArray<bool> bFitted;
	const TArray<TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>> Fits = FitRooms(Session, Keys, [&Seeds, &Inputs](int32 Job)
	{
		const FSeedRoom& Room = Seeds[Job];
		return FitRoom(Room.Rows, *Inputs, [&Room, &Inputs](FOwners& OutOwners, FString& OutError)
		{
			if (!Room.Groups.IsEmpty()) { return FitSingleMouthGallery(Room.Rows, Room.Groups, Inputs->Fit, OutOwners, OutError); }
			if (Room.Bank) { return FitOffsetGallery(Room.Rows, Room.Frame, *Room.Bank, Inputs->Fit, OutOwners, OutError); }
			return FitWideRoom(Room.Rows, Room.Frame, Inputs->Fit, Room.Layout == BankFilletLayout, OutOwners, OutError);
		});
	}, &bFitted);
	if (!Seeds.IsEmpty())
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("OlthoiWideRoom: main loop of %04X: %d seeds surveyed in %.3f s, %d new rooms fitted in %.3f s"),
			Block.Word, Seeds.Num(), Surveyed - Start, Algo::Count(bFitted, true), FPlatformTime::Seconds() - Surveyed);
	}
	TMap<const FRoomFit*, int32> RoomBases;
	TMap<uint32, int32> CellIndex;
	// Seeds in file order; a later room's binding replaces an earlier one's, as the bake's cells dict does.
	for (int32 Job = 0; Job < Seeds.Num(); ++Job)
	{
		const TArray<FRow>& Rows = Seeds[Job].Rows;
		const TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>& Fit = Fits[Job];
		if (!Fit->bFitted) { continue; }
		int32 Base = 0;
		if (const int32* Known = RoomBases.Find(Fit.Get())) { Base = *Known; }
		else
		{
			Base = Result.Records.Num();
			RoomBases.Add(Fit.Get(), Base);
			Result.Records.Append(Fit->Records);
			Result.Levels.Append(Fit->Levels);
		}
		for (int32 Row = 0; Row < Rows.Num(); ++Row)
		{
			if (Fit->RowRecords[Row] == INDEX_NONE) { continue; }
			const int32 Record = Base + Fit->RowRecords[Row];
			if (const int32* Existing = CellIndex.Find(Rows[Row].Cell)) { Result.Cells[*Existing].Record = Record; }
			else { CellIndex.Add(Rows[Row].Cell, Result.Cells.Add({Rows[Row].Cell, Record, {}})); }
		}
	}
	GenerateBridgeHalls(Block, *Inputs, Session, Result);
	GenerateGeneralGalleries(Block, *Inputs, Session, Result);
	GenerateRoutes(Block, *Inputs, Session, Result);
	return Result;
}
}
