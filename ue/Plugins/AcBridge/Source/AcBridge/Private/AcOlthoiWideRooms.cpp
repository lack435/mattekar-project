#include "AcOlthoiWideRooms.h"

#include "AcBridgeLog.h"
#include "AcDungeonGenerationService.h"
#include "AcOlthoiHive.h"
#include "AcOlthoiWholeRoom.h"
#include "AcOlthoiWideRoomLights.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "GameFramework/Actor.h"

static const FName WideRoomTag(TEXT("MattekarOlthoiWideRoom"));

static bool WideFlag(const FJsonObject& Object, const TCHAR* Field)
{
	bool bValue = false;
	Object.TryGetBoolField(Field, bValue);
	return bValue;
}

FAcOlthoiWideRoomFamily::FAcOlthoiWideRoomFamily()
{
	Load();
}

void FAcOlthoiWideRoomFamily::Reload()
{
	RoomsNeedingRoutes.Reset();
	Load();
}

void FAcOlthoiWideRoomFamily::Load()
{
	Session = MakeShared<AcOlthoiWideRoomGenerator::FGenerationCache, ESPMode::ThreadSafe>();
	Recipe = MakeShared<FAcOlthoiWideRoomRecipe, ESPMode::ThreadSafe>();
	const FString RecipePath = FAcOlthoiWideRoomRecipe::DefaultPath();
	if (!Recipe->Load(RecipePath))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("OlthoiWideRoom: no recipe payload at %s; keeping native rooms"), *RecipePath);
		Recipe.Reset();
	}
}

IAcDungeonGenerationFamily::FJob FAcOlthoiWideRoomFamily::MakeJob(
	const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>& Block)
{
	if (!Recipe || !AcOlthoiWideRoomGenerator::HasSeed(*Block)) { return {}; }
	return [Block, Source = Recipe, Rooms = Session]()
	{
		return AcOlthoiWideRoomGenerator::GenerateBlock(*Block, Source.Get(), Rooms.Get());
	};
}

void FAcOlthoiWideRoomFamily::ForgetFits()
{
	RoomsNeedingRoutes.Reset();
	if (Session) { Session = MakeShared<AcOlthoiWideRoomGenerator::FGenerationCache, ESPMode::ThreadSafe>(); }
}

void FAcOlthoiWideRoomFamily::Reset()
{
	Recipe.Reset();
	Session.Reset();
	RoomsNeedingRoutes.Reset();
}

void FAcOlthoiWideRoomFamily::Dress(UAcDungeonGenerationService& Service, UStaticMeshComponent& Shell, const FAcEnvCell& Cell,
	uint32 FullCellId, int32 Record, const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FJsonObject& Specification = *Service.FindRecord(Record);
	for (const int32 Routes : Service.ExtraRecords(FullCellId))
	{
		if (NeedsRoutes(*Service.FindRecord(Routes), FullCellId, FindCell)) { Service.Request(Shell, Routes); }
	}
	if (!WideFlag(Specification, TEXT("whole_room")))
	{
		// Existing room modules take priority over a general gallery fit.
		// A bespoke adjoining tunnel can still carry additional fitted pieces.
		if (AcOlthoiHive::Attach(Shell, Cell, Slots, FindCell) && WideFlag(Specification, TEXT("gallery_fallback")))
		{
			return;
		}
	}
	if (!Specification.HasField(TEXT("route_hosts")) || NeedsRoutes(Specification, FullCellId, FindCell))
	{
		Service.Request(Shell, Record);
	}
}

bool FAcOlthoiWideRoomFamily::NeedsRoutes(const FJsonObject& Record, uint32 FullCellId,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const TArray<TSharedPtr<FJsonValue>>* Hosts = nullptr;
	if (!Record.TryGetArrayField(TEXT("route_hosts"), Hosts) || Hosts->IsEmpty()) { return false; }
	const uint32 Room = (FullCellId & 0xffff0000u) | static_cast<uint16>((*Hosts)[0]->AsNumber());
	if (const bool* Known = RoomsNeedingRoutes.Find(Room)) { return *Known; }
	// A fully authored gallery already carries its own connected network.
	for (const TSharedPtr<FJsonValue>& Host : *Hosts)
	{
		const FAcEnvCell* Cell = FindCell(static_cast<uint16>(Host->AsNumber()));
		if (!Cell) { return false; }
		const FName Group = AcOlthoiHive::Select(*Cell, FindCell);
		if (Group.IsNone() || Group == AcOlthoiHive::FlatCrown) { RoomsNeedingRoutes.Add(Room, true); return true; }
	}
	RoomsNeedingRoutes.Add(Room, false);
	return false;
}

FName FAcOlthoiWideRoomFamily::GetPieceTag() const
{
	return WideRoomTag;
}

FName FAcOlthoiWideRoomFamily::GetBindingTag(const FJsonObject& Record, int32 Index) const
{
	return Record.HasField(TEXT("route_hosts")) ? FName(*FString::Printf(TEXT("OlthoiGalleryRoute.%d"), Index)) : WideRoomTag;
}

void FAcOlthoiWideRoomFamily::OnAttached(UStaticMeshComponent& Shell, const FJsonObject& Record,
	const TArray<UStaticMeshComponent*>& Pieces)
{
	if (!Record.GetArrayField(TEXT("lights")).IsEmpty() || Record.GetArrayField(TEXT("pieces")).ContainsByPredicate(
		[](const TSharedPtr<FJsonValue>& Piece) { return WideFlag(*Piece->AsObject(), TEXT("motion")); }))
	{
		UAcOlthoiWideRoomLights* Lights = NewObject<UAcOlthoiWideRoomLights>(Shell.GetOwner());
		Lights->Initialize(Shell, Record, Pieces);
		Lights->RegisterComponent();
	}
	if (WideFlag(Record, TEXT("whole_room"))) { AcOlthoiWholeRoom::Mark(Shell); }
}
