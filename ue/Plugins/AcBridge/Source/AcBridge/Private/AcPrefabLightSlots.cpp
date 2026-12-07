#include "AcPrefabLightSlots.h"

#include "AcAuthoredPropPolicy.h"
#include "AcBridgeLog.h"
#include "Algo/BinarySearch.h"
#include "Containers/BitArray.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcPrefabLightSlotsSchema = TEXT("mattekar.prefab-light-slots.v1");

// Clearances a slot takes when its entry names none, in the slot's frame (cm): the torch kit
// stands out from its wall along +Y; a fixture is a lamp-sized box around its origin.
static const FBox AcWallTorchClearance(FVector(-20.0, 0.0, -30.0), FVector(20.0, 45.0, 80.0));
static const FBox AcFixtureClearance(FVector(-25.0, -25.0, -40.0), FVector(25.0, 25.0, 40.0));
static constexpr float AcDefaultCoversCm = 150.0f;

FVector FAcLightSlot::LightLocation() const
{
	if (Kind == EAcLightSlotKind::QuartzPocket)
	{
		return Mount.TransformPosition(AcQuartzGlowOffset);
	}
	return Kind == EAcLightSlotKind::Fixture
		? Mount.GetLocation()
		: Mount.TransformPosition(AcWallTorchFlameOffset);
}

FBox FAcLightSlot::PrefabClearance() const
{
	return Clearance.TransformBy(Mount);
}

FAcLightSlotResolution AcPrefabLightSlots::Resolve(const FAcLightRoom& Room, TConstArrayView<FVector> Lights,
	TConstArrayView<FBox> Props, bool bGloomy, TConstArrayView<bool> Held, TConstArrayView<FVector> Chandeliers)
{
	FAcLightSlotResolution Result;
	Result.States.Init(EAcLightSlotState::NotNeeded, Room.Slots.Num());
	Result.LightCount = Lights.Num();
	const int32 Minimum = bGloomy && Room.GloomyMinimum >= 0 ? Room.GloomyMinimum : Room.Minimum;
	// A gloomy copy lights only the room's gloomy slots; a room that marks none keeps them all.
	const bool bGloomySubset = bGloomy &&
		Room.Slots.ContainsByPredicate([](const FAcLightSlot& Slot) { return Slot.bGloomy; });
	auto IsUsable = [bGloomySubset](const FAcLightSlot& Slot) { return !bGloomySubset || Slot.bGloomy; };
	TArray<int32> Order;
	for (int32 Index = 0; Index < Room.Slots.Num(); ++Index) { Order.Add(Index); }
	Order.Sort([&Room](int32 A, int32 B)
	{
		const FAcLightSlot& Left = Room.Slots[A];
		const FAcLightSlot& Right = Room.Slots[B];
		return Left.Priority != Right.Priority ? Left.Priority < Right.Priority : Left.Id < Right.Id;
	});
	auto IsBlocked = [Props](const FAcLightSlot& Slot)
	{
		const FBox Clearance = Slot.PrefabClearance();
		for (const FBox& Prop : Props)
		{
			if (IsBlockingProp(Prop) && Prop.Intersect(Clearance)) { return true; }
		}
		return false;
	};
	auto IsCoveredByChandelier = [Chandeliers](const FAcLightSlot& Slot)
	{
		const FVector Location = Slot.LightLocation();
		for (const FVector& Chandelier : Chandeliers)
		{
			if (Slot.CoversChandelierCm > 0.0f &&
				FVector::DistSquared2D(Chandelier, Location) <= FMath::Square(Slot.CoversChandelierCm)) { return true; }
		}
		return false;
	};
	auto IsSuppressed = [Lights, &IsCoveredByChandelier](const FAcLightSlot& Slot)
	{
		const FVector Location = Slot.LightLocation();
		for (const FVector& Light : Lights)
		{
			if (FVector::DistSquared(Light, Location) <= FMath::Square(Slot.CoversCm)) { return true; }
		}
		return IsCoveredByChandelier(Slot);
	};
	for (const int32 Index : Order)
	{
		const FAcLightSlot& Slot = Room.Slots[Index];
		if (!Slot.bRequired || !IsUsable(Slot)) { continue; }
		if (IsBlocked(Slot)) { Result.States[Index] = EAcLightSlotState::Blocked; }
		else
		{
			Result.States[Index] = EAcLightSlotState::Lit;
			++Result.LightCount;
		}
	}
	auto IsHeld = [&Room, Held](int32 Index) { return !Room.bRetailLightsFirst && Held.IsValidIndex(Index) && Held[Index]; };
	for (const int32 Index : Order)
	{
		const FAcLightSlot& Slot = Room.Slots[Index];
		if (Slot.bRequired || !IsUsable(Slot) || !IsHeld(Index)) { continue; }
		// A chandelier the table room lit after this room settled still takes the slot: it lights the same bay, and
		// the rule rooms resolve before the larger table rooms they reach finish loading.
		if (IsCoveredByChandelier(Slot)) { Result.States[Index] = EAcLightSlotState::Suppressed; }
		else if (IsBlocked(Slot)) { Result.States[Index] = EAcLightSlotState::Blocked; }
		else
		{
			Result.States[Index] = EAcLightSlotState::Lit;
			++Result.LightCount;
		}
	}
	for (const int32 Index : Order)
	{
		const FAcLightSlot& Slot = Room.Slots[Index];
		if (Slot.bRequired || !IsUsable(Slot) || IsHeld(Index) || Result.LightCount >= Minimum) { continue; }
		if (IsSuppressed(Slot)) { Result.States[Index] = EAcLightSlotState::Suppressed; }
		else if (IsBlocked(Slot)) { Result.States[Index] = EAcLightSlotState::Blocked; }
		else
		{
			Result.States[Index] = EAcLightSlotState::Lit;
			++Result.LightCount;
		}
	}
	return Result;
}

bool AcPrefabLightSlots::IsBlockingProp(const FBox& Prop)
{
	const FVector Size = Prop.GetSize();
	return Prop.IsValid && Size.Z >= MinBlockingPropHeightCm && Size.X * Size.Y <= MaxBlockingPropFootprintCm2;
}

const TCHAR* AcPrefabLightSlots::StateName(EAcLightSlotState State)
{
	switch (State)
	{
	case EAcLightSlotState::Lit: return TEXT("lit");
	case EAcLightSlotState::Suppressed: return TEXT("suppressed");
	case EAcLightSlotState::Blocked: return TEXT("blocked");
	case EAcLightSlotState::NotNeeded: return TEXT("not_needed");
	}
	return TEXT("unknown");
}

static bool AcHasSorted(TConstArrayView<uint32> Sorted, uint32 Value)
{
	return Algo::BinarySearch(Sorted, Value) != INDEX_NONE;
}

bool FAcLightRoomFinishCell::Matches(uint32 InShapeKey, TConstArrayView<uint32> CellSurfaces) const
{
	if (InShapeKey != ShapeKey) { return false; }
	for (const uint32 Surface : Surfaces)
	{
		if (!CellSurfaces.Contains(Surface)) { return false; }
	}
	for (const uint32 Surface : CellSurfaces)
	{
		if (AcHasSorted(Without, Surface)) { return false; }
	}
	return true;
}

bool AcPrefabLightSlots::CanMatchOneCell(const FAcLightRoomFinishCell& A, const FAcLightRoomFinishCell& B)
{
	if (A.ShapeKey != B.ShapeKey) { return false; }
	// A cell carrying both rules' required surfaces matches both, unless one excludes what the other needs.
	for (const uint32 Surface : A.Surfaces)
	{
		if (AcHasSorted(B.Without, Surface)) { return false; }
	}
	for (const uint32 Surface : B.Surfaces)
	{
		if (AcHasSorted(A.Without, Surface)) { return false; }
	}
	return true;
}

bool AcPrefabLightSlots::GroupFinishCopy(const FAcLightRoom& Room, uint32 Anchor,
	TFunctionRef<bool(uint32 FullCellId, FFinishCellData& OutCell)> FindCell, TSet<uint32>& OutCells)
{
	OutCells.Reset();
	if (Room.FinishCells.IsEmpty()) { return false; }
	FFinishCellData Cell;
	if (!FindCell(Anchor, Cell) || !Room.FinishCells[0].Matches(Cell.ShapeKey, Cell.Surfaces)) { return false; }
	TBitArray<> Covered(false, Room.FinishCells.Num());
	Covered[0] = true;
	TArray<uint32, TInlineAllocator<16>> Open = { Anchor };
	OutCells.Add(Anchor);
	while (!Open.IsEmpty())
	{
		FFinishCellData Current;
		if (!FindCell(Open.Pop(EAllowShrinking::No), Current)) { continue; }
		for (const uint32 Neighbour : Current.Neighbours)
		{
			FFinishCellData Next;
			if (OutCells.Contains(Neighbour) || !FindCell(Neighbour, Next) ||
				Room.FinishCells[0].Matches(Next.ShapeKey, Next.Surfaces))
			{
				continue;
			}
			const int32 Member = Room.FinishCells.IndexOfByPredicate([&Next](const FAcLightRoomFinishCell& Finish)
			{
				return Finish.Matches(Next.ShapeKey, Next.Surfaces);
			});
			if (Member == INDEX_NONE) { continue; }
			Covered[Member] = true;
			OutCells.Add(Neighbour);
			Open.Add(Neighbour);
		}
	}
	if (Covered.Find(false) != INDEX_NONE)
	{
		OutCells.Reset();
		return false;
	}
	return true;
}

bool AcPrefabLightSlots::ReadHexId(const FString& Text, uint32& OutId)
{
	FString Digits = Text;
	if (Digits.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase)) { Digits.RightChopInline(2); }
	if (Digits.IsEmpty() || Digits.Len() > 8) { return false; }
	for (const TCHAR Character : Digits)
	{
		if (!FChar::IsHexDigit(Character)) { return false; }
	}
	OutId = static_cast<uint32>(FCString::Strtoui64(*Digits, nullptr, 16));
	return true;
}

static bool ReadAcVector(const FJsonObject& Object, const TCHAR* Field, FVector& OutVector)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object.TryGetArrayField(Field, Values) || Values->Num() != 3) { return false; }
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double Value = 0.0;
		if (!(*Values)[Axis]->TryGetNumber(Value) || !FMath::IsFinite(Value)) { return false; }
		OutVector[Axis] = Value;
	}
	return true;
}

bool AcPrefabLightSlots::ReadSlot(const FJsonObject& Object, FAcLightSlot& OutSlot, FString& OutError, bool bNeedsLocation)
{
	FString Kind;
	if (!Object.TryGetStringField(TEXT("id"), OutSlot.Id) || OutSlot.Id.IsEmpty() ||
		!Object.TryGetStringField(TEXT("kind"), Kind))
	{
		OutError = TEXT("slot needs an id and a kind");
		return false;
	}
	if (Kind == TEXT("wall_torch")) { OutSlot.Kind = EAcLightSlotKind::WallTorch; }
	else if (Kind == TEXT("oil_lamp")) { OutSlot.Kind = EAcLightSlotKind::PassageOilLamp; }
	else if (Kind == TEXT("quartz_pocket") || Kind == TEXT("ceiling_quartz")) { OutSlot.Kind = EAcLightSlotKind::QuartzPocket; }
	else if (Kind == TEXT("fixture")) { OutSlot.Kind = EAcLightSlotKind::Fixture; }
	else
	{
		OutError = FString::Printf(TEXT("slot %s: unknown kind %s"), *OutSlot.Id, *Kind);
		return false;
	}
	Object.TryGetNumberField(TEXT("priority"), OutSlot.Priority);
	FVector Location = FVector::ZeroVector;
	if ((bNeedsLocation || Object.HasField(TEXT("location"))) && !ReadAcVector(Object, TEXT("location"), Location))
	{
		OutError = FString::Printf(TEXT("slot %s: location must be three numbers"), *OutSlot.Id);
		return false;
	}
	double Yaw = 0.0;
	Object.TryGetNumberField(TEXT("yaw"), Yaw);
	// Quartz grows out along local +Y. Lay its root plane against the vault and aim its glow down.
	OutSlot.bCeilingQuartz = Kind == TEXT("ceiling_quartz");
	const double Roll = OutSlot.bCeilingQuartz ? 90.0 : 0.0;
	OutSlot.Mount = FTransform(FRotator(0.0, Yaw, Roll), Location);
	if (OutSlot.Kind == EAcLightSlotKind::Fixture)
	{
		FString Setup;
		if (!Object.TryGetStringField(TEXT("setup"), Setup) || !AcPrefabLightSlots::ReadHexId(Setup, OutSlot.FixtureSetup) ||
			(OutSlot.FixtureSetup >> 24) != 0x02)
		{
			OutError = FString::Printf(TEXT("slot %s: a fixture needs a 0x02 setup"), *OutSlot.Id);
			return false;
		}
	}
	OutSlot.Clearance = OutSlot.Kind == EAcLightSlotKind::WallTorch ? AcWallTorchClearance : AcFixtureClearance;
	if (OutSlot.Kind == EAcLightSlotKind::PassageOilLamp)
	{
		OutSlot.bStoryTorch = true;
		OutSlot.Clearance = FBox(FVector(-28, -20, 28), FVector(28, 40, 66));
	}
	const TSharedPtr<FJsonObject>* Clearance = nullptr;
	if (Object.TryGetObjectField(TEXT("clearance"), Clearance))
	{
		FVector Min = FVector::ZeroVector;
		FVector Max = FVector::ZeroVector;
		if (!ReadAcVector(**Clearance, TEXT("min"), Min) || !ReadAcVector(**Clearance, TEXT("max"), Max) ||
			Min.X > Max.X || Min.Y > Max.Y || Min.Z > Max.Z)
		{
			OutError = FString::Printf(TEXT("slot %s: clearance needs min <= max"), *OutSlot.Id);
			return false;
		}
		OutSlot.Clearance = FBox(Min, Max);
	}
	double Covers = AcDefaultCoversCm;
	Object.TryGetNumberField(TEXT("covers_cm"), Covers);
	OutSlot.CoversCm = static_cast<float>(FMath::Max(Covers, 0.0));
	if (const TSharedPtr<FJsonValue> CoversChandelier = Object.TryGetField(TEXT("covers_chandelier_cm")))
	{
		if (CoversChandelier->Type != EJson::Number || CoversChandelier->AsNumber() < 0.0)
		{
			OutError = FString::Printf(TEXT("slot %s: covers_chandelier_cm must be a distance in centimetres"), *OutSlot.Id);
			return false;
		}
		OutSlot.CoversChandelierCm = static_cast<float>(CoversChandelier->AsNumber());
	}
	Object.TryGetBoolField(TEXT("required"), OutSlot.bRequired);
	// The JSON type itself: TryGetBoolField would take the string "false" as false, as Python would not.
	if (const TSharedPtr<FJsonValue> Gloomy = Object.TryGetField(TEXT("gloomy")))
	{
		if (Gloomy->Type != EJson::Boolean)
		{
			OutError = FString::Printf(TEXT("slot %s: gloomy must be true or false"), *OutSlot.Id);
			return false;
		}
		OutSlot.bGloomy = Gloomy->AsBool();
	}
	if (const TSharedPtr<FJsonValue> Rock = Object.TryGetField(TEXT("rock")))
	{
		if (Rock->Type != EJson::Boolean || (Rock->AsBool() && OutSlot.Kind != EAcLightSlotKind::WallTorch))
		{
			OutError = FString::Printf(TEXT("slot %s: rock is true or false, and only a wall torch is held from rock"), *OutSlot.Id);
			return false;
		}
		OutSlot.bRock = Rock->AsBool();
	}
	if (const TSharedPtr<FJsonValue> Broad = Object.TryGetField(TEXT("broad_chandelier")))
	{
		if (Broad->Type != EJson::Boolean || OutSlot.Kind != EAcLightSlotKind::Fixture ||
			AcAuthoredProp::Role(OutSlot.FixtureSetup) != AcAuthoredProp::ERole::Chandelier)
		{
			OutError = FString::Printf(TEXT("slot %s: broad_chandelier requires a chandelier fixture and a boolean"), *OutSlot.Id);
			return false;
		}
		OutSlot.bBroadChandelier = Broad->AsBool();
	}
	if (const TSharedPtr<FJsonValue> Chain = Object.TryGetField(TEXT("chain")))
	{
		if (Chain->Type != EJson::String || OutSlot.Kind != EAcLightSlotKind::Fixture ||
			AcAuthoredProp::Role(OutSlot.FixtureSetup) != AcAuthoredProp::ERole::Chandelier ||
			!AcChandelierChain::Parse(Chain->AsString(), OutSlot.Chain))
		{
			OutError = FString::Printf(TEXT("slot %s: expected a chandelier with a short, medium, long or extra-long chain"), *OutSlot.Id);
			return false;
		}
	}
	return true;
}

static bool ReadAcSurfaceSet(const FJsonObject& Object, const TCHAR* Field, bool bRequired, TArray<uint32>& OutSet)
{
	OutSet.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	// Absent is an empty set (when allowed); present but not a list is malformed.
	if (!Object.HasField(Field)) { return !bRequired; }
	if (!Object.TryGetArrayField(Field, Values)) { return false; }
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		uint32 Surface = 0;
		if (Value->Type != EJson::String || !AcPrefabLightSlots::ReadHexId(Value->AsString(), Surface) || OutSet.Contains(Surface)) { return false; }
		OutSet.Add(Surface);
	}
	OutSet.Sort();
	return !bRequired || !OutSet.IsEmpty();
}

bool AcPrefabLightSlots::ReadFinishCell(const FJsonObject& Object, FAcLightRoomFinishCell& OutCell, FString& OutError)
{
	FString Shape;
	OutCell = FAcLightRoomFinishCell();
	if (!Object.TryGetStringField(TEXT("shape"), Shape) || !AcPrefabLightSlots::ReadHexId(Shape, OutCell.ShapeKey) ||
		!ReadAcSurfaceSet(Object, TEXT("surfaces"), true, OutCell.Surfaces) ||
		!ReadAcSurfaceSet(Object, TEXT("without"), false, OutCell.Without))
	{
		OutError = TEXT("a finish cell needs a shape and its surfaces (and optionally the surfaces it is without), each once");
		return false;
	}
	for (const uint32 Surface : OutCell.Surfaces)
	{
		if (OutCell.Without.Contains(Surface))
		{
			OutError = FString::Printf(TEXT("finish cell 0x%08X both needs and excludes 0x%08X"), OutCell.ShapeKey, Surface);
			return false;
		}
	}
	return true;
}

bool AcPrefabLightSlots::ReadExposure(const FJsonObject& Room, FAcRoomExposure& OutExposure, FString& OutError)
{
	OutExposure = FAcRoomExposure();
	const TSharedPtr<FJsonValue> Value = Room.TryGetField(TEXT("exposure"));
	if (!Value) { return true; }
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value->TryGetObject(Object))
	{
		OutError = TEXT("exposure must be an object");
		return false;
	}
	auto Read = [&Object, &OutError](const TCHAR* Field, double Min, double Max, TOptional<float>& OutValue)
	{
		const TSharedPtr<FJsonValue> Number = (*Object)->TryGetField(Field);
		if (!Number) { return true; }
		if (Number->Type != EJson::Number || !FMath::IsFinite(Number->AsNumber()) ||
			Number->AsNumber() < Min || Number->AsNumber() > Max)
		{
			OutError = FString::Printf(TEXT("exposure %s must be a number from %g to %g"), Field, Min, Max);
			return false;
		}
		OutValue = static_cast<float>(Number->AsNumber());
		return true;
	};
	if (!Read(TEXT("range_ev"), 0.0, 4.0, OutExposure.RangeEV) || !Read(TEXT("bias_ev"), -4.0, 4.0, OutExposure.BiasEV))
	{
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Object)->Values)
	{
		if (Field.Key != TEXT("range_ev") && Field.Key != TEXT("bias_ev"))
		{
			OutError = FString::Printf(TEXT("exposure has no field %s"), *Field.Key);
			return false;
		}
	}
	return true;
}

bool AcPrefabLightSlots::ReadRoom(const FJsonObject& Object, const FString& Prefab, const FString& Name, FAcLightRoom& OutRoom,
	FString& OutError)
{
	OutRoom = FAcLightRoom();
	OutRoom.Prefab = Prefab;
	OutRoom.Name = Name;
	const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* FinishCells = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
	// A building room lists its cell shapes; a dungeon room the shape and finish of each cell.
	if (Name.IsEmpty() || Object.HasField(TEXT("cells")) == Object.HasField(TEXT("finish_cells")) ||
		(Object.HasField(TEXT("cells")) && !Object.TryGetArrayField(TEXT("cells"), Cells)) ||
		(Object.HasField(TEXT("finish_cells")) && !Object.TryGetArrayField(TEXT("finish_cells"), FinishCells)) ||
		!Object.TryGetNumberField(TEXT("minimum"), OutRoom.Minimum) ||
		!Object.TryGetArrayField(TEXT("slots"), Slots) || OutRoom.Minimum < 0)
	{
		OutError = FString::Printf(TEXT("%s: a room needs a name, cells or finish_cells (not both), a minimum and slots"), *Prefab);
		return false;
	}
	if (FinishCells)
	{
		for (const TSharedPtr<FJsonValue>& FinishValue : *FinishCells)
		{
			const TSharedPtr<FJsonObject>* FinishObject = nullptr;
			FAcLightRoomFinishCell& Finish = OutRoom.FinishCells.AddDefaulted_GetRef();
			if (!FinishValue->TryGetObject(FinishObject) || !AcPrefabLightSlots::ReadFinishCell(**FinishObject, Finish, OutError))
			{
				OutError = FString::Printf(TEXT("%s/%s: %s"), *Prefab, *Name, *OutError);
				return false;
			}
		}
		// Within a room no cell may match two finish cells: traversal stops at anchors, and a cell covers one
		// finish cell (one finish cell already matches any number).
		bool bOverlaps = OutRoom.FinishCells.IsEmpty();
		for (int32 First = 0; First < OutRoom.FinishCells.Num(); ++First)
		{
			for (int32 Second = First + 1; Second < OutRoom.FinishCells.Num(); ++Second)
			{
				bOverlaps |= AcPrefabLightSlots::CanMatchOneCell(OutRoom.FinishCells[First], OutRoom.FinishCells[Second]);
			}
		}
		if (bOverlaps)
		{
			OutError = FString::Printf(TEXT("%s/%s: finish_cells needs cells no one cell matches two of, and a first cell no cell matches together with another room's first cell (exclude a surface one needs)"),
				*Prefab, *Name);
			return false;
		}
	}
	if (!AcPrefabLightSlots::ReadExposure(Object, OutRoom.Exposure, OutError))
	{
		OutError = FString::Printf(TEXT("%s/%s: %s"), *Prefab, *Name, *OutError);
		return false;
	}
	if (OutRoom.Exposure.IsSet() && OutRoom.FinishCells.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s/%s: only a dungeon room (finish_cells) takes an exposure"), *Prefab, *Name);
		return false;
	}
	if (const TSharedPtr<FJsonValue> GloomyValue = Object.TryGetField(TEXT("gloomy_minimum")))
	{
		const double GloomyMinimum = GloomyValue->Type == EJson::Number ? GloomyValue->AsNumber() : -1.0;
		if (GloomyMinimum < 0.0 || GloomyMinimum > static_cast<double>(MAX_int32) ||
			GloomyMinimum != FMath::FloorToDouble(GloomyMinimum))
		{
			OutError = FString::Printf(TEXT("%s/%s: gloomy_minimum must be a whole number, not negative"), *Prefab, *Name);
			return false;
		}
		OutRoom.GloomyMinimum = static_cast<int32>(GloomyMinimum);
	}
	for (const TSharedPtr<FJsonValue>& Cell : Cells ? *Cells : TArray<TSharedPtr<FJsonValue>>())
	{
		uint32 Shape = 0;
		if (!AcPrefabLightSlots::ReadHexId(Cell->AsString(), Shape) || OutRoom.CellShapes.Contains(Shape))
		{
			OutError = FString::Printf(TEXT("%s/%s: bad or repeated cell %s"), *Prefab, *Name, *Cell->AsString());
			return false;
		}
		OutRoom.CellShapes.Add(Shape);
	}
	for (const TSharedPtr<FJsonValue>& SlotValue : *Slots)
	{
		const TSharedPtr<FJsonObject>* SlotObject = nullptr;
		FAcLightSlot Slot;
		if (!SlotValue->TryGetObject(SlotObject) || !AcPrefabLightSlots::ReadSlot(**SlotObject, Slot, OutError))
		{
			OutError = FString::Printf(TEXT("%s/%s: %s"), *Prefab, *Name, *OutError);
			return false;
		}
		if (OutRoom.Slots.ContainsByPredicate([&Slot](const FAcLightSlot& Other) { return Other.Id == Slot.Id; }))
		{
			OutError = FString::Printf(TEXT("%s/%s: repeated slot %s"), *Prefab, *Name, *Slot.Id);
			return false;
		}
		OutRoom.Slots.Add(MoveTemp(Slot));
	}
	return true;
}

bool FAcPrefabLightTable::AddRoom(FAcLightRoom Room, FString& OutError)
{
	for (const uint32 Shape : Room.CellShapes)
	{
		if (RoomByShape.Contains(Shape))
		{
			OutError = FString::Printf(TEXT("%s/%s: bad or repeated cell 0x%08X"), *Room.Prefab, *Room.Name, Shape);
			return false;
		}
	}
	// The anchor starts a copy wherever it matches, so no cell it matches may match another room's anchor.
	if (!Room.FinishCells.IsEmpty() && FinishRoomIndices.ContainsByPredicate([this, &Room](int32 Index)
		{
			return AcPrefabLightSlots::CanMatchOneCell(Room.FinishCells[0], Rooms[Index].FinishCells[0]);
		}))
	{
		OutError = FString::Printf(TEXT("%s/%s: finish_cells needs cells no one cell matches two of, and a first cell no cell matches together with another room's first cell (exclude a surface one needs)"),
			*Room.Prefab, *Room.Name);
		return false;
	}
	// A copy of a room is keyed by its prefab and name, so two rooms of one prefab need two names.
	if (Rooms.ContainsByPredicate([&Room](const FAcLightRoom& Other) { return Other.Prefab == Room.Prefab && Other.Name == Room.Name; }))
	{
		OutError = FString::Printf(TEXT("%s: repeated room %s"), *Room.Prefab, *Room.Name);
		return false;
	}
	const int32 Index = Rooms.Add(MoveTemp(Room));
	for (const uint32 Shape : Rooms[Index].CellShapes) { RoomByShape.Add(Shape, Index); }
	if (!Rooms[Index].FinishCells.IsEmpty()) { FinishRoomIndices.Add(Index); }
	return true;
}

bool FAcPrefabLightTable::LoadFromString(const FString& Json, FString& OutError)
{
	Rooms.Reset();
	RoomByShape.Reset();
	FinishRoomIndices.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	FString Schema;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcPrefabLightSlotsSchema)
	{
		OutError = TEXT("not a prefab light slot table");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Prefabs = nullptr;
	if (!Root->TryGetArrayField(TEXT("prefabs"), Prefabs))
	{
		OutError = TEXT("missing prefabs");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& PrefabValue : *Prefabs)
	{
		const TSharedPtr<FJsonObject>* Prefab = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* RoomValues = nullptr;
		FString PrefabName;
		if (!PrefabValue->TryGetObject(Prefab) || !(*Prefab)->TryGetStringField(TEXT("name"), PrefabName) ||
			!(*Prefab)->TryGetArrayField(TEXT("rooms"), RoomValues))
		{
			OutError = TEXT("a prefab needs a name and rooms");
			return false;
		}
		// The interior light pass rewrites only generated prefabs (#3091): a marker that is not a
		// boolean would make that call ambiguous, so the table refuses it.
		const TSharedPtr<FJsonValue> Generated = (*Prefab)->TryGetField(TEXT("generated"));
		if (Generated && Generated->Type != EJson::Boolean)
		{
			OutError = FString::Printf(TEXT("%s: generated must be true or false"), *PrefabName);
			return false;
		}
		for (const TSharedPtr<FJsonValue>& RoomValue : *RoomValues)
		{
			const TSharedPtr<FJsonObject>* RoomObject = nullptr;
			FString RoomName;
			FAcLightRoom Room;
			if (!RoomValue->TryGetObject(RoomObject) || !(*RoomObject)->TryGetStringField(TEXT("name"), RoomName))
			{
				OutError = FString::Printf(TEXT("%s: a room needs a name, cells or finish_cells (not both), a minimum and slots"),
					*PrefabName);
				return false;
			}
			if (!AcPrefabLightSlots::ReadRoom(**RoomObject, PrefabName, RoomName, Room, OutError) || !AddRoom(MoveTemp(Room), OutError))
			{
				return false;
			}
		}
	}
	return true;
}

FString FAcPrefabLightTable::ShippedPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Lighting"),
		TEXT("prefab_light_slots_v1.json")) : FString{};
}

bool FAcPrefabLightTable::LoadShipped(FString& OutError)
{
	const FString Path = ShippedPath();
	FString Json;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing prefab light slot table");
		return false;
	}
	return LoadFromString(Json, OutError);
}

const FAcLightRoom* FAcPrefabLightTable::FindRoom(uint32 ShapeKey) const
{
	const int32* Index = RoomByShape.Find(ShapeKey);
	return Index ? &Rooms[*Index] : nullptr;
}

const FAcLightRoom* FAcPrefabLightTable::FindFinishAnchor(uint32 ShapeKey, TConstArrayView<uint32> Surfaces) const
{
	for (const int32 Index : FinishRoomIndices)
	{
		if (Rooms[Index].FinishCells[0].Matches(ShapeKey, Surfaces)) { return &Rooms[Index]; }
	}
	return nullptr;
}

int32 FAcPrefabLightTable::IndexOf(const FAcLightRoom& Room) const
{
	return Rooms.IsEmpty() ? INDEX_NONE : static_cast<int32>(&Room - Rooms.GetData());
}

/** The process-wide tables: the slot table as loaded (or as the slot editor previews it), the rooms the dungeon
 *  recipes light, and what the runtime reads, the two together. */
struct FAcPrefabLightTables
{
	FAcPrefabLightTable Base;
	TArray<FAcLightRoom> RecipeRooms;
	FAcPrefabLightTable Active;

	void Rebuild()
	{
		Active = Base;
		for (const FAcLightRoom& Room : RecipeRooms)
		{
			// The table's own rooms are added first and keep their cells: a hand-placed room overrides a recipe's.
			FString Error;
			if (!Active.AddRoom(Room, Error))
			{
				UE_LOG(LogAcBridge, Warning, TEXT("Recipe light room left out (the slot table's rooms win): %s"), *Error);
			}
		}
	}
};

static FAcPrefabLightTables& AcShippedTables()
{
	static FAcPrefabLightTables Tables = []
	{
		FAcPrefabLightTables Loaded;
		FString Error;
		if (!Loaded.Base.LoadShipped(Error))
		{
			// The legacy torches stay with their owners when no table loads, so nothing goes dark.
			UE_LOG(LogAcBridge, Error, TEXT("Prefab light slots unavailable: %s"), *Error);
			Loaded.Base = FAcPrefabLightTable();
		}
		Loaded.Rebuild();
		return Loaded;
	}();
	return Tables;
}

const FAcPrefabLightTable& FAcPrefabLightTable::Shipped()
{
	return AcShippedTables().Active;
}

void FAcPrefabLightTable::ReplaceShipped(FAcPrefabLightTable Table)
{
	FAcPrefabLightTables& Tables = AcShippedTables();
	Tables.Base = MoveTemp(Table);
	Tables.Rebuild();
}

void FAcPrefabLightTable::SetRecipeRooms(TArray<FAcLightRoom> Rooms)
{
	FAcPrefabLightTables& Tables = AcShippedTables();
	Tables.RecipeRooms = MoveTemp(Rooms);
	Tables.Rebuild();
}
