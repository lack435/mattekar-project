// ac.DungeonLightRuleSurvey: every light the dungeon light rules would place across the Local export, one CSV row per
// light, so a change to the rules (or their port to recipe data) can be diffed world-wide before it is looked at in play.
#include "AcPrefabLightService.h"

#include "AcAuthoredPropPolicy.h"
#include "AcBridgeSubsystem.h"
#include "AcDrudgeCitadel.h"
#include "AcDungeonDressing.h"
#include "AcEnvCellPatch.h"
#include "AcDrudgeHall.h"
#include "AcDungeonLightRules.h"
#include "AcPrefabLightSlots.h"
#include "AcWallTorchComponent.h"
#include "AcWorldStreamer.h"
#include "Components/LightComponent.h"
#include "Components/LocalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "UObject/UObjectIterator.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"

#if WITH_EDITOR

/** A point in a cell's frame, UE centimetres, as cell-local AC metres (AC's Y points the other way). */
static FVector AcUeToAcMetres(const FVector& Ue)
{
	return FVector(Ue.X / 100.0, -Ue.Y / 100.0, Ue.Z / 100.0);
}

/** The slot-table finish room a cell of this shape and finish could belong to, or empty. */
static FString TableRoomOf(const FAcEnvCell& Cell)
{
	TArray<uint32> Surfaces(Cell.Surfaces);
	Surfaces.Sort();
	const FAcPrefabLightTable& Table = FAcPrefabLightTable::Shipped();
	for (int32 Index = 0; Index < Table.NumRooms(); ++Index)
	{
		const FAcLightRoom* Room = Table.GetRoom(Index);
		if (Room && Room->FinishCells.ContainsByPredicate([&](const FAcLightRoomFinishCell& Finish) { return Finish.Matches(Cell.ShapeKey, Surfaces); }))
		{
			return Room->Prefab + TEXT("/") + Room->Name;
		}
	}
	return FString();
}

void UAcPrefabLightService::SurveyRuleLights(FOutputDevice& Output) const
{
	const UAcWorldStreamer* Streamer = Cast<UAcWorldStreamer>(GetOuter());
	if (!Streamer)
	{
		Output.Log(TEXT("Dungeon light rule survey needs PIE with the Local export."));
		return;
	}
	const UAcDungeonDressing* Dressing = Streamer->GetDungeonDressing();
	const TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>> RuleSets = Dressing ? Dressing->GetLightRules() : TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>>();
	TArray<FString> Rows{TEXT("cell,rule,kind,x_cm,y_cm,z_cm,yaw,cell_has_light,lit_above,nearest_visible_m,markers,table_room,")
		TEXT("nearest_chandelier_m,chandelier_from")};
	// The kit's lined rooms and the light statics retail placed in each: where retail mounts a room's torches, and which
	// rooms it left without. Cell-local AC metres; facing is the static's +Y in the cell's frame.
	TArray<FString> RoomRows{TEXT("cell,layout,model,wall_torch,visible,x_m,y_m,z_m,facing_deg")};
	const FAcPrefabLightTable& Table = FAcPrefabLightTable::Shipped();
	auto SurveyChandeliers = [&Table](uint32 Word, const TMap<uint32, FAcEnvCell>& BlockCells)
	{
		TArray<TPair<FVector, FString>> Chandeliers;
		auto FindFinishCell = [&BlockCells, Word](uint32 CellId, AcPrefabLightSlots::FFinishCellData& OutCell)
		{
			const FAcEnvCell* Data = (CellId >> 16) == Word ? BlockCells.Find(CellId) : nullptr;
			if (!Data) { return false; }
			OutCell.ShapeKey = Data->ShapeKey;
			OutCell.Surfaces = Data->Surfaces;
			for (const FAcEnvCellPortal& Portal : Data->Portals)
			{
				if (Portal.OtherCell != 0xFFFF) { OutCell.Neighbours.Add((Word << 16) | Portal.OtherCell); }
			}
			return true;
		};
		for (const TPair<uint32, FAcEnvCell>& Pair : BlockCells)
		{
			const FAcEnvCell& Cell = Pair.Value;
			TArray<uint32> Surfaces(Cell.Surfaces);
			Surfaces.Sort();
			const FAcLightRoom* Room = Table.FindFinishAnchor(Cell.ShapeKey, Surfaces);
			TSet<uint32> Copy;
			if (!Room || !AcPrefabLightSlots::GroupFinishCopy(*Room, Pair.Key, FindFinishCell, Copy)) { continue; }
			for (const FAcLightSlot& Slot : Room->Slots)
			{
				if (Slot.Kind == EAcLightSlotKind::Fixture && AcAuthoredProp::Role(Slot.FixtureSetup) == AcAuthoredProp::ERole::Chandelier)
				{
					Chandeliers.Add({Cell.AcPos + Cell.AcRot.RotateVector(AcUeToAcMetres(Slot.LightLocation())), Room->Name});
				}
			}
		}
		return Chandeliers;
	};
	int32 Blocks = 0;
	int32 Lights = 0;
	const bool bRead = Streamer->VisitAllEnvCellBlocks([&](uint32 Word, const TMap<uint32, FAcEnvCell>& BlockCells)
	{
		++Blocks;
		auto FindCell = [&BlockCells, Word](uint16 Index) { return BlockCells.Find((Word << 16) | Index); };
		// Every candidate, a hall torch under a lit upper bay too (lit_above records it): the geometry diffs whole.
		auto Unlit = [](const FAcEnvCell&) { return false; };
		// The chandeliers a rule slot with covers_chandelier_cm gives way to, in landblock AC metres: every chandelier slot
		// of the finish rooms anchored in the block, as if lit (in play only a lit one counts, and only from a finish room
		// whose cells the slot's room reaches). Retail's do not count: a rule slot over one replaces it.
		const TArray<TPair<FVector, FString>> BlockChandeliers = SurveyChandeliers(Word, BlockCells);
		for (const TPair<uint32, FAcEnvCell>& Pair : BlockCells)
		{
			const FAcEnvCell& Cell = Pair.Value;
			if (const FName Layout = AcDrudgeCitadel::LinedRoomShell(Cell, FindCell); !Layout.IsNone())
			{
				int32 RoomLights = 0;
				for (const FAcScenePlacement& Static : Cell.Statics)
				{
					if (!IsLightSource(Static.ModelId)) { continue; }
					const FVector Local = Cell.AcRot.UnrotateVector(Static.AcPos - Cell.AcPos);
					const FVector Facing = (Cell.AcRot.Inverse() * Static.AcRot).RotateVector(FVector(0, 1, 0));
					RoomRows.Add(FString::Printf(TEXT("%08X,%s,%08X,%d,%d,%.2f,%.2f,%.2f,%.0f"), Pair.Key, *Layout.ToString(), Static.ModelId,
						UAcWallTorchComponent::IsWallTorchSetup(Static.ModelId) ? 1 : 0, IsVisibleFixture(Static.ModelId) ? 1 : 0,
						Local.X, Local.Y, Local.Z, FMath::RadiansToDegrees(FMath::Atan2(Facing.Y, Facing.X))));
					++RoomLights;
				}
				if (RoomLights == 0)
				{
					RoomRows.Add(FString::Printf(TEXT("%08X,%s,none,0,0,0,0,0,0"), Pair.Key, *Layout.ToString()));
				}
			}
			TArray<AcDungeonLightRules::FRuleRoom> RuleRooms;
			for (const TSharedPtr<const AcDungeonLightRules::FRuleSet>& Rules : RuleSets)
			{
				AcDungeonLightRules::Generate(*Rules, Cell, FindCell, Unlit, RuleRooms);
			}
			const bool bCellHasLight = Cell.Statics.ContainsByPredicate([this](const FAcScenePlacement& Static) { return IsLightSource(Static.ModelId); });
			const bool bLitAbove = Cell.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Portal)
			{
				const FAcEnvCell* Above = Portal.OtherCell != 0xFFFF ? FindCell(Portal.OtherCell) : nullptr;
				return Above && Above->AcPos.Equals(Cell.AcPos + FVector(0, 0, 6), .05) &&
					Above->Statics.ContainsByPredicate([this](const FAcScenePlacement& Static) { return IsLightSource(Static.ModelId); });
			});
			for (const AcDungeonLightRules::FRuleRoom& RuleRoom : RuleRooms)
			{
				for (const FAcLightSlot& Slot : RuleRoom.Room.Slots)
				{
					const FVector Location = Slot.Mount.GetLocation();
					// The cell's own light statics: how far the nearest one that shows anything stands from the mount, and how
					// many are bare light markers (a light with no mesh or particles of its own).
					const FVector MountAc(Location.X / 100.0, -Location.Y / 100.0, Location.Z / 100.0);
					double NearestVisible = -1.0;
					int32 Markers = 0;
					for (const FAcScenePlacement& Static : Cell.Statics)
					{
						if (!IsLightSource(Static.ModelId)) { continue; }
						if (!IsVisibleFixture(Static.ModelId))
						{
							++Markers;
							continue;
						}
						const double Distance = FVector::Dist(Cell.AcRot.UnrotateVector(Static.AcPos - Cell.AcPos), MountAc);
						NearestVisible = NearestVisible < 0.0 ? Distance : FMath::Min(NearestVisible, Distance);
					}
					const FVector LightAc = Cell.AcPos + Cell.AcRot.RotateVector(AcUeToAcMetres(Slot.LightLocation()));
					double NearestChandelier = -1.0;
					const FString* ChandelierFrom = nullptr;
					for (const TPair<FVector, FString>& Chandelier : BlockChandeliers)
					{
						const double Distance = FVector::Dist2D(Chandelier.Key, LightAc);
						if (NearestChandelier < 0.0 || Distance < NearestChandelier)
						{
							NearestChandelier = Distance;
							ChandelierFrom = &Chandelier.Value;
						}
					}
					Rows.Add(FString::Printf(TEXT("%08X,%s,%s,%.0f,%.0f,%.0f,%.0f,%d,%d,%.1f,%d,%s,%.1f,%s"), Pair.Key, *Slot.Id,
						Slot.Kind == EAcLightSlotKind::Fixture ? TEXT("fixture") : TEXT("wall_torch"), Location.X, Location.Y, Location.Z,
						Slot.Mount.Rotator().Yaw, bCellHasLight ? 1 : 0, bLitAbove ? 1 : 0, NearestVisible, Markers, *TableRoomOf(Cell),
						NearestChandelier, ChandelierFrom ? **ChandelierFrom : TEXT("")));
					++Lights;
				}
			}
		}
	});
	if (!bRead)
	{
		Output.Log(TEXT("Dungeon light rule survey: the EnvCells are not bin-backed."));
		return;
	}
	// Sorted, so two runs diff line for line.
	TArray<FString> Body(Rows.GetData() + 1, Rows.Num() - 1);
	Body.Sort();
	Rows.SetNum(1);
	Rows.Append(Body);
	const FString Csv = FPaths::ProjectSavedDir() / TEXT("DungeonLightRules") / (FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")) + TEXT(".csv"));
	if (!FFileHelper::SaveStringArrayToFile(Rows, *Csv, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Output.Logf(TEXT("Dungeon light rule survey: could not write %s."), *Csv);
		return;
	}
	TArray<FString> RoomBody(RoomRows.GetData() + 1, RoomRows.Num() - 1);
	RoomBody.Sort();
	RoomRows.SetNum(1);
	RoomRows.Append(RoomBody);
	const FString RoomCsv = FPaths::ChangeExtension(Csv, TEXT("")) + TEXT("-rooms.csv");
	if (!FFileHelper::SaveStringArrayToFile(RoomRows, *RoomCsv, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Output.Logf(TEXT("Dungeon light rule survey: could not write %s."), *RoomCsv);
		return;
	}
	Output.Logf(TEXT("AC_DUNGEON_LIGHT_RULES blocks=%d lights=%d csv=%s rooms=%s"), Blocks, Lights, *FPaths::ConvertRelativePathToFull(Csv),
		*FPaths::ConvertRelativePathToFull(RoomCsv));
}

static FString AcMapPoint(const FVector& Point)
{
	return FString::Printf(TEXT("[%.2f,%.2f,%.2f]"), Point.X, Point.Y, Point.Z);
}

void UAcPrefabLightService::MapDungeonCells(uint32 Landblock, FOutputDevice& Output) const
{
	const UAcWorldStreamer* Streamer = Cast<UAcWorldStreamer>(GetOuter());
	const UAcDungeonDressing* Dressing = Streamer ? Streamer->GetDungeonDressing() : nullptr;
	if (!Dressing)
	{
		Output.Log(TEXT("Dungeon cell map needs PIE with the Local export."));
		return;
	}
	const TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>> RuleSets = Dressing->GetLightRules();
	TMap<uint32, FAcEnvCell> Block;
	Streamer->VisitAllEnvCellBlocks([&Block, Landblock](uint32 Word, const TMap<uint32, FAcEnvCell>& BlockCells)
	{
		if (Word == Landblock) { Block = BlockCells; }
	});
	if (Block.IsEmpty())
	{
		Output.Logf(TEXT("Dungeon cell map: no cells for landblock %04X."), Landblock);
		return;
	}
	auto FindCell = [&Block, Landblock](uint16 Index) { return Block.Find((Landblock << 16) | Index); };
	auto Unlit = [](const FAcEnvCell&) { return false; };
	TArray<FString> CellRows;
	for (const TPair<uint32, FAcEnvCell>& Pair : Block)
	{
		const FAcEnvCell& Cell = Pair.Value;
		auto ToBlock = [&Cell](const FVector& Local) { return Cell.AcPos + Cell.AcRot.RotateVector(Local); };
		TArray<FString> Floors;
		TArray<FString> Walls;
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
			const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
			TArray<FString> Points;
			for (const FVector2D& Point : Patch.Outline)
			{
				Points.Add(AcMapPoint(ToBlock(Patch.Normal * Patch.Distance + Along * Point.X + Up * Point.Y)));
			}
			const FString Polygon = TEXT("[") + FString::Join(Points, TEXT(",")) + TEXT("]");
			if (Patch.Normal.Z > 0.7) { Floors.Add(Polygon); }
			else if (FMath::Abs(Patch.Normal.Z) < 0.3) { Walls.Add(Polygon); }
		}
		TArray<FString> Lights;
		for (const FAcScenePlacement& Static : Cell.Statics)
		{
			if (IsLightSource(Static.ModelId))
			{
				Lights.Add(FString::Printf(TEXT("{\"p\":%s,\"model\":\"%08X\",\"visible\":%d}"), *AcMapPoint(Static.AcPos), Static.ModelId,
					IsVisibleFixture(Static.ModelId) ? 1 : 0));
			}
		}
		TArray<FString> Slots;
		TArray<AcDungeonLightRules::FRuleRoom> RuleRooms;
		for (const TSharedPtr<const AcDungeonLightRules::FRuleSet>& Rules : RuleSets)
		{
			AcDungeonLightRules::Generate(*Rules, Cell, FindCell, Unlit, RuleRooms);
		}
		for (const AcDungeonLightRules::FRuleRoom& RuleRoom : RuleRooms)
		{
			for (const FAcLightSlot& Slot : RuleRoom.Room.Slots)
			{
				// A slot's mount stands in the cell's frame, UE centimetres.
				const FVector Mount = Slot.Mount.GetLocation();
				Slots.Add(FString::Printf(TEXT("{\"p\":%s,\"rule\":\"%s\",\"slot\":\"%s\"}"),
					*AcMapPoint(ToBlock(FVector(Mount.X / 100.0, -Mount.Y / 100.0, Mount.Z / 100.0))), *RuleRoom.Room.Name, *Slot.Id));
			}
		}
		CellRows.Add(FString::Printf(TEXT("{\"cell\":\"%08X\",\"shape\":\"%08X\",\"pos\":%s,\"styled\":%u,\"floor\":%u,\"ceiling\":%u,\"upper\":%u,")
			TEXT("\"floors\":[%s],\"walls\":[%s],\"lights\":[%s],\"slots\":[%s]}"), Pair.Key, Cell.ShapeKey, *AcMapPoint(Cell.AcPos),
			AcDrudgeHall::StyledSlots(Cell), AcDrudgeHall::FloorSlots(Cell), AcDrudgeHall::CeilingSlots(Cell), AcDrudgeHall::UpperSlots(Cell),
			*FString::Join(Floors, TEXT(",")), *FString::Join(Walls, TEXT(",")), *FString::Join(Lights, TEXT(",")), *FString::Join(Slots, TEXT(","))));
	}
	// What the world draws now: every light component, placed in the landblock's frame through a streamed cell's shell.
	TArray<FString> Live;
	const FAcEnvCell* AnchorCell = nullptr;
	const UStaticMeshComponent* AnchorShell = nullptr;
	for (const TPair<uint32, FCellState>& Pair : Cells)
	{
		if ((Pair.Key >> 16) == Landblock && Pair.Value.Shell.IsValid() && Block.Contains(Pair.Key))
		{
			AnchorCell = Block.Find(Pair.Key);
			AnchorShell = Pair.Value.Shell.Get();
			break;
		}
	}
	if (AnchorCell && AnchorShell)
	{
		const FTransform ShellFrame = AnchorShell->GetComponentTransform();
		for (TObjectIterator<ULightComponent> It; It; ++It)
		{
			const ULightComponent* Light = *It;
			if (!Light || Light->GetWorld() != GetWorld() || !Light->IsRegistered() || !Light->IsVisible() || Light->Intensity <= 0.0f)
			{
				continue;
			}
			const FVector Local = ShellFrame.InverseTransformPositionNoScale(Light->GetComponentLocation());
			const FVector Ac = AnchorCell->AcPos + AnchorCell->AcRot.RotateVector(FVector(Local.X / 100.0, -Local.Y / 100.0, Local.Z / 100.0));
			if (Ac.X < -50.0 || Ac.X > 250.0 || Ac.Y < -250.0 || Ac.Y > 250.0)
			{
				continue;
			}
			const AActor* Owner = Light->GetOwner();
			const ULocalLightComponent* LocalLight = Cast<ULocalLightComponent>(Light);
			Live.Add(FString::Printf(TEXT("{\"p\":%s,\"class\":\"%s\",\"owner\":\"%s\",\"intensity\":%.1f,\"radius\":%.0f}"), *AcMapPoint(Ac),
				*Light->GetClass()->GetName(), Owner ? *Owner->GetName() : TEXT(""), Light->Intensity,
				LocalLight ? LocalLight->AttenuationRadius : 0.0f));
		}
	}
	const FString Json = FString::Printf(TEXT("{\"landblock\":\"%04X\",\"cells\":[%s],\"live\":[%s]}"), Landblock,
		*FString::Join(CellRows, TEXT(",\n")), *FString::Join(Live, TEXT(",\n")));
	const FString Path = FPaths::ProjectSavedDir() / TEXT("DungeonLightRules") / FString::Printf(TEXT("map-%04X.json"), Landblock);
	if (!FFileHelper::SaveStringToFile(Json, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Output.Logf(TEXT("Dungeon cell map: could not write %s."), *Path);
		return;
	}
	Output.Logf(TEXT("AC_DUNGEON_CELL_MAP cells=%d live=%d json=%s"), CellRows.Num(), Live.Num(), *FPaths::ConvertRelativePathToFull(Path));
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GDungeonCellMap(
	TEXT("ac.DungeonCellMap"),
	TEXT("ac.DungeonCellMap <landblock hex>: one dungeon's cells, retail lights, rule candidates and drawn lights, as JSON under Saved/DungeonLightRules."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
		const UAcPrefabLightService* Service = Streamer ? Streamer->GetPrefabLightService() : nullptr;
		uint32 Landblock = 0;
		if (Args.Num() != 1 || !AcPrefabLightSlots::ReadHexId(Args[0], Landblock) || Landblock > 0xFFFF)
		{
			Output.Log(TEXT("Usage: ac.DungeonCellMap <landblock hex, e.g. 01E3>"));
		}
		else if (Service)
		{
			Service->MapDungeonCells(Landblock, Output);
		}
		else
		{
			Output.Log(TEXT("Dungeon cell map needs PIE with the Local export."));
		}
	}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GDungeonLightRuleSurvey(
	TEXT("ac.DungeonLightRuleSurvey"),
	TEXT("Write every light the dungeon light rules would place across the Local export to a CSV under Saved/DungeonLightRules."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>&, UWorld* World, FOutputDevice& Output)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
		const UAcPrefabLightService* Service = Streamer ? Streamer->GetPrefabLightService() : nullptr;
		if (Service) { Service->SurveyRuleLights(Output); }
		else { Output.Log(TEXT("Dungeon light rule survey needs PIE with the Local export.")); }
	}));

#else

void UAcPrefabLightService::SurveyRuleLights(FOutputDevice&) const {}
void UAcPrefabLightService::MapDungeonCells(uint32, FOutputDevice&) const {}

#endif
