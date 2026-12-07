// Native selector half of tools.world_art.audit_olthoi_coverage. The caller enumerates
// the installed surface slots independently and checks that every requested cell came back.
// The wide-room records are the run-time generator's (ADR 0055), made here for the requested blocks.
#if WITH_EDITOR
#include "AcBridgeSubsystem.h"
#include "AcOlthoiHive.h"
#include "AcOlthoiHiveStyle.h"
#include "AcOlthoiWholeRoom.h"
#include "AcDungeonGeneratedCache.h"
#include "AcOlthoiWideRoomGenerator.h"
#include "AcOlthoiWideRoomRecipe.h"
#include "AcWorldStreamer.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"

static void AuditOlthoiCoverage(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	FGuid RunId;
	if (Arguments.Num() != 1 || !FGuid::ParseExact(Arguments[0], EGuidFormats::Digits, RunId))
	{
		Output.Log(TEXT("Use python -m tools.world_art.audit_olthoi_coverage during PIE."));
		return;
	}
	const FString Prefix = FPaths::ProjectSavedDir() / TEXT("OlthoiCoverage") / Arguments[0];
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	FAcDungeonGeneratedCache Cache;
	FAcOlthoiWideRoomRecipe Recipe;
	TArray<FString> Requested;
	const UAcOlthoiHiveStyle* Style = LoadObject<UAcOlthoiHiveStyle>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/DA_HiveStyle.DA_HiveStyle"));
	if (!Streamer || !FFileHelper::LoadFileToStringArray(Requested, *(Prefix + TEXT(".cells"))) ||
		!Style || !Style->IsComplete() || !Recipe.Load(FAcOlthoiWideRoomRecipe::DefaultPath()))
	{
		Output.Log(TEXT("Coverage audit requires PIE, the request file, the saved hive kit and the wide-room recipe payload."));
		return;
	}
	TSet<uint32> Wanted;
	TSet<uint32> Words;
	for (const FString& Line : Requested)
	{
		const uint32 FullCellId = static_cast<uint32>(FCString::Strtoui64(*Line, nullptr, 16));
		Wanted.Add(FullCellId);
		Words.Add(FullCellId >> 16);
	}
	// Generate each requested block as the stack would, sharing one session cache.
	AcOlthoiWideRoomGenerator::FGenerationCache Session;
	bool bSnapshotted = true;
	for (const uint32 Word : Words)
	{
		AcOlthoiWideRoomGenerator::FBlockSnapshot Block;
		Block.Word = Word;
		if (!Streamer->SnapshotEnvCellBlock(Word, Block.Cells))
		{
			bSnapshotted = false;
			continue;
		}
		Block.Index();
		Cache.AddBlock(Word, AcOlthoiWideRoomGenerator::GenerateBlock(Block, &Recipe, &Session));
	}
	TArray<FString> Rows{TEXT("cell,shape,drawn,neighbors,record,roles,replace_source,underlying,whole,reason")};
	const bool bRead = Streamer->VisitAllEnvCellBlocks([&](uint32 Word, const TMap<uint32, FAcEnvCell>& Cells)
	{
		const auto FindCell = [&](uint16 Index) { return Cells.Find((Word << 16) | Index); };
		for (const TPair<uint32, FAcEnvCell>& Pair : Cells)
		{
			if (!Wanted.Remove(Pair.Key)) { continue; }
			const FAcEnvCell& Cell = Pair.Value;
			TArray<FString> Drawn;
			for (const FAcEnvCellPatch& Patch : Cell.Patches)
			{
				if (Cell.Surfaces.IsValidIndex(Patch.Slot))
				{
					Drawn.AddUnique(FString::Printf(TEXT("%d:%08X"), Patch.Slot, Cell.Surfaces[Patch.Slot]));
				}
			}
			TArray<FString> Neighbors;
			for (const FAcEnvCellPortal& Portal : Cell.Portals)
			{
				Neighbors.Add(FString::Printf(TEXT("%04X"), Portal.OtherCell));
			}
			Drawn.Sort();
			Neighbors.Sort();
			int32 Record = Cache.Find(Pair.Key);
			const FJsonObject* Specification = Cache.FindRecord(Record);
			if (Specification && Specification->HasField(TEXT("route_hosts")))
			{
				// The architecture census leaves independent spine dressing out of shell ownership.
				Specification = nullptr;
				Record = INDEX_NONE;
			}
			bool bGeneratedShell = false;
			bool bReplaceSource = false;
			TArray<FString> Roles;
			if (Specification)
			{
				Specification->TryGetBoolField(TEXT("whole_room"), bGeneratedShell);
				Specification->TryGetBoolField(TEXT("replace_source"), bReplaceSource);
				for (const TSharedPtr<FJsonValue>& Piece : Specification->GetArrayField(TEXT("pieces")))
				{
					const FString Name = Piece->AsObject()->GetStringField(TEXT("name"));
					if (Name == TEXT("floor") || Name == TEXT("wall") || Name == TEXT("crown")) { Roles.AddUnique(Name); }
				}
			}
			bool bRuntimeWhole = false;
			// A generated threshold also asks the runtime kit to fit its underlying tunnel.
			const FString Underlying = bGeneratedShell ? FString() : AcOlthoiWholeRoom::Recognize(Cell, FindCell, bRuntimeWhole);
			bool bGalleryFallback = false;
			if (!Underlying.IsEmpty() && Specification && Specification->TryGetBoolField(TEXT("gallery_fallback"), bGalleryFallback) && bGalleryFallback)
			{
				Record = INDEX_NONE;
				Roles.Reset();
			}
			const TCHAR* Reason = TEXT("");
			if (Record == INDEX_NONE && Underlying.IsEmpty())
			{
				Reason = AcOlthoiHive::Profile(Cell) == AcOlthoiHive::EProfile::None ? TEXT("no-profile") : TEXT("room-context");
			}
			Rows.Add(FString::Printf(TEXT("%08X,%08X,%s,%s,%d,%s,%d,%s,%d,%s"), Pair.Key, Cell.ShapeKey,
				*FString::Join(Drawn, TEXT("|")), *FString::Join(Neighbors, TEXT("|")),
				Record, *FString::Join(Roles, TEXT("|")), bReplaceSource, *Underlying, bGeneratedShell || bRuntimeWhole, Reason));
		}
	});
	if (!bRead || !bSnapshotted || !Wanted.IsEmpty() || !FFileHelper::SaveStringArrayToFile(Rows, *(Prefix + TEXT(".csv")),
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Output.Logf(TEXT("Coverage audit incomplete (%d unread cells); check the Local install."), Wanted.Num());
		return;
	}
	Output.Logf(TEXT("AC_OLTHOI_COVERAGE_COMPLETE cells=%d"), Rows.Num() - 1);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GOlthoiCoverageAudit(
	TEXT("ac.OlthoiCoverageAudit"), TEXT("Run the installed Olthoi coverage survey requested by tools.world_art.audit_olthoi_coverage."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&AuditOlthoiCoverage));
#endif
