#include "AcPrefabLightSlotsDocument.h"

#include "AcAuthoredPropPolicy.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcLightSlotsDocumentSchema = TEXT("mattekar.prefab-light-slots.v1");

static FString AcJsonString(const FString& Text)
{
	FString Out = TEXT("\"");
	for (const TCHAR Character : Text)
	{
		switch (Character)
		{
		case TEXT('"'): Out += TEXT("\\\""); break;
		case TEXT('\\'): Out += TEXT("\\\\"); break;
		case TEXT('\n'): Out += TEXT("\\n"); break;
		case TEXT('\r'): Out += TEXT("\\r"); break;
		case TEXT('\t'): Out += TEXT("\\t"); break;
		default:
			if (Character < 0x20) { Out += FString::Printf(TEXT("\\u%04x"), static_cast<int32>(Character)); }
			else { Out.AppendChar(Character); }
		}
	}
	return Out + TEXT("\"");
}

/** Rounded to 0.1 with no trailing ".0" ("-170", "685.1"); never "-0". */
static FString AcJsonNumber(double Value)
{
	const double Rounded = FMath::RoundToDouble(Value * 10.0) / 10.0;
	FString Text = FString::Printf(TEXT("%.1f"), FMath::IsNearlyZero(Rounded) ? 0.0 : Rounded);
	if (Text.EndsWith(TEXT(".0"))) { Text.LeftChopInline(2); }
	return Text;
}

static FString AcJsonVector(const FVector& Value)
{
	return FString::Printf(TEXT("[%s, %s, %s]"), *AcJsonNumber(Value.X), *AcJsonNumber(Value.Y), *AcJsonNumber(Value.Z));
}

static bool AcReadDocumentVector(const FJsonObject& Object, const TCHAR* Field, FVector& OutVector)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object.TryGetArrayField(Field, Values) || Values->Num() != 3) { return false; }
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double Value = 0.0;
		if (!(*Values)[Axis]->TryGetNumber(Value)) { return false; }
		OutVector[Axis] = Value;
	}
	return true;
}

static bool AcReadDocumentSlot(const FJsonObject& Object, FAcLightSlotEntry& OutSlot)
{
	if (!Object.TryGetStringField(TEXT("id"), OutSlot.Id) || !Object.TryGetStringField(TEXT("kind"), OutSlot.Kind) ||
		!AcReadDocumentVector(Object, TEXT("location"), OutSlot.Location))
	{
		return false;
	}
	Object.TryGetNumberField(TEXT("priority"), OutSlot.Priority);
	Object.TryGetNumberField(TEXT("yaw"), OutSlot.Yaw);
	Object.TryGetStringField(TEXT("setup"), OutSlot.Setup);
	const TSharedPtr<FJsonObject>* Clearance = nullptr;
	if (Object.TryGetObjectField(TEXT("clearance"), Clearance))
	{
		OutSlot.bHasClearance = AcReadDocumentVector(**Clearance, TEXT("min"), OutSlot.ClearanceMin) &&
			AcReadDocumentVector(**Clearance, TEXT("max"), OutSlot.ClearanceMax);
		if (!OutSlot.bHasClearance) { return false; }
	}
	OutSlot.bHasCovers = Object.TryGetNumberField(TEXT("covers_cm"), OutSlot.CoversCm);
	Object.TryGetBoolField(TEXT("required"), OutSlot.bRequired);
	// The JSON type itself, as FAcPrefabLightTable reads it: the getters would coerce "false".
	if (const TSharedPtr<FJsonValue> Gloomy = Object.TryGetField(TEXT("gloomy")))
	{
		if (Gloomy->Type != EJson::Boolean) { return false; }
		OutSlot.bGloomy = Gloomy->AsBool();
	}
	if (const TSharedPtr<FJsonValue> Rock = Object.TryGetField(TEXT("rock")))
	{
		// As FAcPrefabLightTable reads it: only a wall torch is held from rock.
		if (Rock->Type != EJson::Boolean || (Rock->AsBool() && OutSlot.Kind != TEXT("wall_torch"))) { return false; }
		OutSlot.bRock = Rock->AsBool();
	}
	Object.TryGetBoolField(TEXT("broad_chandelier"), OutSlot.bBroadChandelier);
	if (const TSharedPtr<FJsonValue> Chain = Object.TryGetField(TEXT("chain")))
	{
		// As FAcPrefabLightTable reads it: a known length, on a chandelier.
		EAcChandelierChain Parsed = EAcChandelierChain::Short;
		uint32 Setup = 0;
		if (Chain->Type != EJson::String || OutSlot.Kind != TEXT("fixture") || !AcPrefabLightSlots::ReadHexId(OutSlot.Setup, Setup) ||
			AcAuthoredProp::Role(Setup) != AcAuthoredProp::ERole::Chandelier || !AcChandelierChain::Parse(Chain->AsString(), Parsed))
		{
			return false;
		}
		OutSlot.Chain = Chain->AsString();
	}
	if (const TSharedPtr<FJsonValue> Fixing = Object.TryGetField(TEXT("fixing")))
	{
		EAcLanternFixing Parsed = EAcLanternFixing::None;
		uint32 Setup = 0;
		if (OutSlot.Kind != TEXT("fixture") || !AcPrefabLightSlots::ReadHexId(OutSlot.Setup, Setup) ||
			!AcPrefabLightSlots::ReadFixing(*Fixing, Setup, Parsed))
		{
			return false;
		}
		OutSlot.Fixing = Fixing->AsString();
	}
	if (const TSharedPtr<FJsonValue> Warm = Object.TryGetField(TEXT("warm")))
	{
		uint32 Setup = 0;
		if (Warm->Type != EJson::Boolean || OutSlot.Kind != TEXT("fixture") || !AcPrefabLightSlots::ReadHexId(OutSlot.Setup, Setup) ||
			AcAuthoredProp::Role(Setup) != AcAuthoredProp::ERole::WallLantern)
		{
			return false;
		}
		OutSlot.bWarm = Warm->AsBool();
	}
	return true;
}

bool FAcPrefabLightSlotsDocument::Parse(const FString& Json, FString& OutError)
{
	*this = FAcPrefabLightSlotsDocument();
	TSharedPtr<FJsonObject> Root;
	FString Schema;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcLightSlotsDocumentSchema)
	{
		OutError = TEXT("not a prefab light slot table");
		return false;
	}
	Root->TryGetStringField(TEXT("about"), About);
	const TArray<TSharedPtr<FJsonValue>>* PrefabValues = nullptr;
	if (!Root->TryGetArrayField(TEXT("prefabs"), PrefabValues))
	{
		OutError = TEXT("missing prefabs");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& PrefabValue : *PrefabValues)
	{
		const TSharedPtr<FJsonObject>* PrefabObject = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* RoomValues = nullptr;
		FAcLightPrefabEntry& Prefab = Prefabs.AddDefaulted_GetRef();
		if (!PrefabValue->TryGetObject(PrefabObject) || !(*PrefabObject)->TryGetStringField(TEXT("name"), Prefab.Name) ||
			!(*PrefabObject)->TryGetArrayField(TEXT("rooms"), RoomValues))
		{
			OutError = TEXT("a prefab needs a name and rooms");
			return false;
		}
		(*PrefabObject)->TryGetStringField(TEXT("exterior"), Prefab.Exterior);
		if (const TSharedPtr<FJsonValue> Generated = (*PrefabObject)->TryGetField(TEXT("generated")))
		{
			if (Generated->Type != EJson::Boolean)
			{
				OutError = FString::Printf(TEXT("%s: generated must be true or false"), *Prefab.Name);
				return false;
			}
			Prefab.bGenerated = Generated->AsBool();
		}
		for (const TSharedPtr<FJsonValue>& RoomValue : *RoomValues)
		{
			const TSharedPtr<FJsonObject>* RoomObject = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* CellValues = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* FinishValues = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* SlotValues = nullptr;
			FAcLightRoomEntry& Room = Prefab.Rooms.AddDefaulted_GetRef();
			if (!RoomValue->TryGetObject(RoomObject) || !(*RoomObject)->TryGetStringField(TEXT("name"), Room.Name) ||
				(*RoomObject)->HasField(TEXT("cells")) == (*RoomObject)->HasField(TEXT("finish_cells")) ||
				((*RoomObject)->HasField(TEXT("cells")) && !(*RoomObject)->TryGetArrayField(TEXT("cells"), CellValues)) ||
				((*RoomObject)->HasField(TEXT("finish_cells")) && !(*RoomObject)->TryGetArrayField(TEXT("finish_cells"), FinishValues)) ||
				!(*RoomObject)->TryGetNumberField(TEXT("minimum"), Room.Minimum) ||
				!(*RoomObject)->TryGetArrayField(TEXT("slots"), SlotValues))
			{
				OutError = FString::Printf(TEXT("%s: a room needs a name, cells or finish_cells (not both), a minimum and slots"),
					*Prefab.Name);
				return false;
			}
			for (const TSharedPtr<FJsonValue>& FinishValue : FinishValues ? *FinishValues : TArray<TSharedPtr<FJsonValue>>())
			{
				const TSharedPtr<FJsonObject>* FinishObject = nullptr;
				if (!FinishValue->TryGetObject(FinishObject) ||
					!AcPrefabLightSlots::ReadFinishCell(**FinishObject, Room.FinishCells.AddDefaulted_GetRef(), OutError))
				{
					OutError = FString::Printf(TEXT("%s/%s: %s"), *Prefab.Name, *Room.Name, *OutError);
					return false;
				}
			}
			if (!AcPrefabLightSlots::ReadExposure(**RoomObject, Room.Exposure, OutError))
			{
				OutError = FString::Printf(TEXT("%s/%s: %s"), *Prefab.Name, *Room.Name, *OutError);
				return false;
			}
			if (const TSharedPtr<FJsonValue> GloomyValue = (*RoomObject)->TryGetField(TEXT("gloomy_minimum")))
			{
				const double GloomyMinimum = GloomyValue->Type == EJson::Number ? GloomyValue->AsNumber() : -1.0;
				if (GloomyMinimum < 0.0 || GloomyMinimum > static_cast<double>(MAX_int32) ||
					GloomyMinimum != FMath::FloorToDouble(GloomyMinimum))
				{
					OutError = FString::Printf(TEXT("%s/%s: gloomy_minimum must be a whole number, not negative"),
						*Prefab.Name, *Room.Name);
					return false;
				}
				Room.GloomyMinimum = static_cast<int32>(GloomyMinimum);
			}
			for (const TSharedPtr<FJsonValue>& Cell : CellValues ? *CellValues : TArray<TSharedPtr<FJsonValue>>()) { Room.Cells.Add(Cell->AsString()); }
			for (const TSharedPtr<FJsonValue>& SlotValue : *SlotValues)
			{
				const TSharedPtr<FJsonObject>* SlotObject = nullptr;
				FAcLightSlotEntry& Slot = Room.Slots.AddDefaulted_GetRef();
				if (!SlotValue->TryGetObject(SlotObject) || !AcReadDocumentSlot(**SlotObject, Slot))
				{
					OutError = FString::Printf(TEXT("%s/%s: a slot needs an id, a kind and a location"), *Prefab.Name, *Room.Name);
					return false;
				}
			}
		}
	}
	// The editor saves what it reads, so it takes no table the runtime would refuse (a dungeon room's
	// anchor rules, an exposure on a building room): the runtime loader judges the same text.
	FAcPrefabLightTable Table;
	if (!Table.LoadFromString(Json, OutError))
	{
		*this = FAcPrefabLightSlotsDocument();
		return false;
	}
	return true;
}

/** One prefab's block, from its "{" line to its closing "}" (no separator). */
static FString AcWritePrefab(const FAcLightPrefabEntry& Prefab)
{
	FString Text = TEXT("    {\n");
	Text += FString::Printf(TEXT("      \"name\": %s,\n"), *AcJsonString(Prefab.Name));
	if (!Prefab.Exterior.IsEmpty()) { Text += FString::Printf(TEXT("      \"exterior\": %s,\n"), *AcJsonString(Prefab.Exterior)); }
	if (Prefab.bGenerated) { Text += TEXT("      \"generated\": true,\n"); }
	Text += TEXT("      \"rooms\": [\n");
	for (int32 RoomIndex = 0; RoomIndex < Prefab.Rooms.Num(); ++RoomIndex)
	{
		const FAcLightRoomEntry& Room = Prefab.Rooms[RoomIndex];
		Text += TEXT("        {\n");
		Text += FString::Printf(TEXT("          \"name\": %s,\n"), *AcJsonString(Room.Name));
		if (Room.FinishCells.IsEmpty())
		{
			TArray<FString> Cells;
			for (const FString& Cell : Room.Cells) { Cells.Add(AcJsonString(Cell)); }
			Text += FString::Printf(TEXT("          \"cells\": [%s],\n"), *FString::Join(Cells, TEXT(", ")));
		}
		else
		{
			// One finish cell per line, its surface sets in ascending order.
			auto Ids = [](TConstArrayView<uint32> Values)
			{
				TArray<FString> Out;
				for (const uint32 Value : Values) { Out.Add(AcJsonString(FAcPrefabLightSlotsDocument::ShapeText(Value))); }
				return FString::Join(Out, TEXT(", "));
			};
			Text += TEXT("          \"finish_cells\": [\n");
			for (int32 FinishIndex = 0; FinishIndex < Room.FinishCells.Num(); ++FinishIndex)
			{
				const FAcLightRoomFinishCell& Finish = Room.FinishCells[FinishIndex];
				FString Line = FString::Printf(TEXT("{\"shape\": %s, \"surfaces\": [%s]"),
					*AcJsonString(FAcPrefabLightSlotsDocument::ShapeText(Finish.ShapeKey)), *Ids(Finish.Surfaces));
				if (!Finish.Without.IsEmpty()) { Line += FString::Printf(TEXT(", \"without\": [%s]"), *Ids(Finish.Without)); }
				Text += FString::Printf(TEXT("            %s}%s\n"), *Line, FinishIndex + 1 < Room.FinishCells.Num() ? TEXT(",") : TEXT(""));
			}
			Text += TEXT("          ],\n");
		}
		Text += FString::Printf(TEXT("          \"minimum\": %d,\n"), Room.Minimum);
		if (Room.GloomyMinimum >= 0) { Text += FString::Printf(TEXT("          \"gloomy_minimum\": %d,\n"), Room.GloomyMinimum); }
		if (Room.Exposure.IsSet())
		{
			TArray<FString> Fields;
			if (Room.Exposure.RangeEV.IsSet()) { Fields.Add(FString::Printf(TEXT("\"range_ev\": %s"), *AcJsonNumber(*Room.Exposure.RangeEV))); }
			if (Room.Exposure.BiasEV.IsSet()) { Fields.Add(FString::Printf(TEXT("\"bias_ev\": %s"), *AcJsonNumber(*Room.Exposure.BiasEV))); }
			Text += FString::Printf(TEXT("          \"exposure\": {%s},\n"), *FString::Join(Fields, TEXT(", ")));
		}
		Text += Room.Slots.IsEmpty() ? TEXT("          \"slots\": []\n") : TEXT("          \"slots\": [\n");
		for (int32 SlotIndex = 0; SlotIndex < Room.Slots.Num(); ++SlotIndex)
		{
			const FAcLightSlotEntry& Slot = Room.Slots[SlotIndex];
			TArray<FString> Fields;
			Fields.Add(FString::Printf(TEXT("\"id\": %s"), *AcJsonString(Slot.Id)));
			Fields.Add(FString::Printf(TEXT("\"kind\": %s"), *AcJsonString(Slot.Kind)));
			if (!Slot.Setup.IsEmpty()) { Fields.Add(FString::Printf(TEXT("\"setup\": %s"), *AcJsonString(Slot.Setup))); }
			Fields.Add(FString::Printf(TEXT("\"priority\": %d"), Slot.Priority));
			Fields.Add(FString::Printf(TEXT("\"location\": %s"), *AcJsonVector(Slot.Location)));
			Fields.Add(FString::Printf(TEXT("\"yaw\": %s"), *AcJsonNumber(FRotator::NormalizeAxis(Slot.Yaw))));
			if (Slot.bHasClearance)
			{
				Fields.Add(FString::Printf(TEXT("\"clearance\": {\"min\": %s, \"max\": %s}"),
					*AcJsonVector(Slot.ClearanceMin), *AcJsonVector(Slot.ClearanceMax)));
			}
			if (Slot.bHasCovers) { Fields.Add(FString::Printf(TEXT("\"covers_cm\": %s"), *AcJsonNumber(Slot.CoversCm))); }
			if (Slot.bRequired) { Fields.Add(TEXT("\"required\": true")); }
			if (Slot.bGloomy) { Fields.Add(TEXT("\"gloomy\": true")); }
			if (Slot.bRock) { Fields.Add(TEXT("\"rock\": true")); }
			if (Slot.bBroadChandelier) { Fields.Add(TEXT("\"broad_chandelier\": true")); }
			if (!Slot.Chain.IsEmpty()) { Fields.Add(FString::Printf(TEXT("\"chain\": %s"), *AcJsonString(Slot.Chain))); }
			if (!Slot.Fixing.IsEmpty()) { Fields.Add(FString::Printf(TEXT("\"fixing\": %s"), *AcJsonString(Slot.Fixing))); }
			if (Slot.bWarm) { Fields.Add(TEXT("\"warm\": true")); }
			Text += FString::Printf(TEXT("            {%s}%s\n"), *FString::Join(Fields, TEXT(", ")),
				SlotIndex + 1 < Room.Slots.Num() ? TEXT(",") : TEXT(""));
		}
		if (!Room.Slots.IsEmpty()) { Text += TEXT("          ]\n"); }
		Text += RoomIndex + 1 < Prefab.Rooms.Num() ? TEXT("        },\n") : TEXT("        }\n");
	}
	Text += TEXT("      ]\n");
	return Text + TEXT("    }");
}

FString FAcPrefabLightSlotsDocument::Write() const
{
	FString Text = TEXT("{\n");
	Text += FString::Printf(TEXT("  \"schema\": %s,\n"), *AcJsonString(AcLightSlotsDocumentSchema));
	Text += FString::Printf(TEXT("  \"about\": %s,\n"), *AcJsonString(About));
	Text += TEXT("  \"prefabs\": [\n");
	for (int32 PrefabIndex = 0; PrefabIndex < Prefabs.Num(); ++PrefabIndex)
	{
		Text += AcWritePrefab(Prefabs[PrefabIndex]) + (PrefabIndex + 1 < Prefabs.Num() ? TEXT(",\n") : TEXT("\n"));
	}
	Text += TEXT("  ]\n}\n");
	return Text;
}

void FAcPrefabLightSlotsDocument::AdoptEditedPrefabs(const FAcPrefabLightSlotsDocument& Before)
{
	for (FAcLightPrefabEntry& Prefab : Prefabs)
	{
		if (!Prefab.bGenerated) { continue; }
		const FAcLightPrefabEntry* Old = Before.Prefabs.FindByPredicate(
			[&Prefab](const FAcLightPrefabEntry& Each) { return Each.Name == Prefab.Name; });
		if (!Old || AcWritePrefab(*Old) != AcWritePrefab(Prefab)) { Prefab.bGenerated = false; }
	}
}

FString FAcPrefabLightSlotsDocument::ShapeText(uint32 ShapeKey)
{
	return FString::Printf(TEXT("0x%08X"), ShapeKey);
}

FAcLightRoomEntry* FAcPrefabLightSlotsDocument::FindRoomForShape(uint32 ShapeKey, FAcLightPrefabEntry** OutPrefab)
{
	const FString Shape = ShapeText(ShapeKey);
	for (FAcLightPrefabEntry& Prefab : Prefabs)
	{
		for (FAcLightRoomEntry& Room : Prefab.Rooms)
		{
			if (Room.Cells.ContainsByPredicate([&Shape](const FString& Cell) { return Cell.Equals(Shape, ESearchCase::IgnoreCase); }))
			{
				if (OutPrefab) { *OutPrefab = &Prefab; }
				return &Room;
			}
		}
	}
	return nullptr;
}

FAcLightRoomEntry* FAcPrefabLightSlotsDocument::FindRoom(const FString& PrefabName, const FString& RoomName,
	FAcLightPrefabEntry** OutPrefab)
{
	for (FAcLightPrefabEntry& Prefab : Prefabs)
	{
		if (Prefab.Name != PrefabName) { continue; }
		for (FAcLightRoomEntry& Room : Prefab.Rooms)
		{
			if (Room.Name != RoomName) { continue; }
			if (OutPrefab) { *OutPrefab = &Prefab; }
			return &Room;
		}
	}
	return nullptr;
}

FAcLightPrefabEntry& FAcPrefabLightSlotsDocument::FindOrAddPrefab(const FString& Name)
{
	for (FAcLightPrefabEntry& Prefab : Prefabs)
	{
		if (Prefab.Name == Name) { return Prefab; }
	}
	FAcLightPrefabEntry& Prefab = Prefabs.AddDefaulted_GetRef();
	Prefab.Name = Name;
	return Prefab;
}

FString FAcPrefabLightSlotsDocument::UniqueSlotId(const FAcLightRoomEntry& Room, const FString& Stem)
{
	auto IsUsed = [&Room](const FString& Id) { return Room.Slots.ContainsByPredicate([&Id](const FAcLightSlotEntry& Slot) { return Slot.Id == Id; }); };
	if (!IsUsed(Stem)) { return Stem; }
	for (int32 Suffix = 2;; ++Suffix)
	{
		const FString Candidate = FString::Printf(TEXT("%s-%d"), *Stem, Suffix);
		if (!IsUsed(Candidate)) { return Candidate; }
	}
}
