#include "AcDungeonLightRules.h"

#include "AcDarkChamber.h"
#include "AcDrudgeCitadel.h"
#include "AcDrudgeGallery.h"
#include "AcDrudgeHall.h"
#include "AcEarthDoorReducer.h"
#include "AcEnvCellPatch.h"
#include "AcExcavatedPassageMesh.h"
#include "AcMineShoring.h"
#include "AcMineShaft.h"
#include "AcNarrowPassage.h"
#include "AcVaultedChamber.h"
#include "AcWallTorchComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcDungeonLightRulesSchema = TEXT("mattekar.dungeon-light-rules.v1");

/** Every key of Object is one of Allowed: a misspelt field is an error, not a silent default. */
static bool AcOnlyKeys(const FJsonObject& Object, std::initializer_list<const TCHAR*> Allowed, const FString& Where, FString& OutError)
{
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Object.Values)
	{
		bool bKnown = false;
		for (const TCHAR* Key : Allowed) { bKnown |= Pair.Key == Key; }
		if (!bKnown)
		{
			OutError = FString::Printf(TEXT("%s: unknown field %s"), *Where, *Pair.Key);
			return false;
		}
	}
	return true;
}

/** An optional number of at least Minimum (exclusive when bAboveMinimum); absent keeps OutValue. */
static bool AcReadNumber(const FJsonObject& Object, const TCHAR* Field, double Minimum, bool bAboveMinimum, double& OutValue,
	const FString& Where, FString& OutError)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value) { return true; }
	double Number = 0.0;
	if (Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number) ||
		(bAboveMinimum ? Number <= Minimum : Number < Minimum))
	{
		OutError = FString::Printf(TEXT("%s: %s must be a number %s %g"), *Where, Field, bAboveMinimum ? TEXT("above") : TEXT("of at least"), Minimum);
		return false;
	}
	OutValue = Number;
	return true;
}

/** An optional boolean, by its JSON type (the string "false" is no boolean). */
static bool AcReadBool(const FJsonObject& Object, const TCHAR* Field, bool& OutValue, const FString& Where, FString& OutError)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value) { return true; }
	if (Value->Type != EJson::Boolean)
	{
		OutError = FString::Printf(TEXT("%s: %s must be true or false"), *Where, Field);
		return false;
	}
	OutValue = Value->AsBool();
	return true;
}

static bool AcOptionalObject(const FJsonObject& Object, const TCHAR* Field, const TSharedPtr<FJsonObject>*& OutValue,
	const FString& Where, FString& OutError);

/** A slot's fields are the slot table's; a rule that places its slot itself takes no location or yaw. */
static bool AcSlotKeys(const FJsonObject& Slot, bool bPlaced, const FString& Where, FString& OutError)
{
	const bool bKnown = bPlaced
		? AcOnlyKeys(Slot, {TEXT("id"), TEXT("kind"), TEXT("priority"), TEXT("location"), TEXT("yaw"), TEXT("setup"), TEXT("clearance"),
			TEXT("covers_cm"), TEXT("covers_chandelier_cm"), TEXT("required"), TEXT("gloomy"), TEXT("rock"), TEXT("broad_chandelier"),
			TEXT("chain")}, Where, OutError)
		: AcOnlyKeys(Slot, {TEXT("id"), TEXT("kind"), TEXT("priority"), TEXT("setup"), TEXT("clearance"), TEXT("covers_cm"),
			TEXT("covers_chandelier_cm"), TEXT("required"), TEXT("gloomy"), TEXT("rock"), TEXT("broad_chandelier"), TEXT("chain")},
			Where, OutError);
	const TSharedPtr<FJsonObject>* Clearance = nullptr;
	return bKnown && AcOptionalObject(Slot, TEXT("clearance"), Clearance, Where, OutError) &&
		(!Clearance || AcOnlyKeys(**Clearance, {TEXT("min"), TEXT("max")}, Where + TEXT(".clearance"), OutError));
}

/** An optional object field: absent is fine, present must be an object. */
static bool AcOptionalObject(const FJsonObject& Object, const TCHAR* Field, const TSharedPtr<FJsonObject>*& OutValue,
	const FString& Where, FString& OutError)
{
	OutValue = nullptr;
	if (!Object.HasField(Field)) { return true; }
	if (!Object.TryGetObjectField(Field, OutValue))
	{
		OutError = FString::Printf(TEXT("%s: %s must be an object"), *Where, Field);
		return false;
	}
	return true;
}

/** A rule's "slot": a slot the rule places itself (no location), of the kind the rule needs. */
static bool AcReadRuleSlot(const FJsonObject& Part, EAcLightSlotKind Kind, const FString& Where, FAcLightSlot& OutSlot, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Slot = nullptr;
	if (!Part.TryGetObjectField(TEXT("slot"), Slot))
	{
		OutError = FString::Printf(TEXT("%s: needs a slot"), *Where);
		return false;
	}
	if ((*Slot)->HasField(TEXT("location")) || (*Slot)->HasField(TEXT("yaw")))
	{
		OutError = FString::Printf(TEXT("%s: the rule places its slot; it takes no location or yaw"), *Where);
		return false;
	}
	if (!AcSlotKeys(**Slot, /*bPlaced*/ false, Where + TEXT(".slot"), OutError)) { return false; }
	if (!AcPrefabLightSlots::ReadSlot(**Slot, OutSlot, OutError, /*bNeedsLocation*/ false))
	{
		OutError = FString::Printf(TEXT("%s: %s"), *Where, *OutError);
		return false;
	}
	if (OutSlot.Kind != Kind)
	{
		OutError = FString::Printf(TEXT("%s: the slot must be a %s"), *Where, Kind == EAcLightSlotKind::Fixture ? TEXT("fixture") : TEXT("wall_torch"));
		return false;
	}
	return true;
}

static bool AcReadHall(const FJsonObject& Object, const FString& Where, AcDungeonLightRules::FRule& OutRule, FString& OutError)
{
	if (!AcOnlyKeys(Object, {TEXT("id"), TEXT("selector"), TEXT("visible_lights_only"), TEXT("fixture"), TEXT("torch")}, Where, OutError))
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* Fixture = nullptr;
	const TSharedPtr<FJsonObject>* Torch = nullptr;
	if (!AcOptionalObject(Object, TEXT("fixture"), Fixture, Where, OutError) || !AcOptionalObject(Object, TEXT("torch"), Torch, Where, OutError))
	{
		return false;
	}
	if (Fixture)
	{
		const FString Part = Where + TEXT(".fixture");
		FAcLightSlot Slot;
		AcDrudgeHall::FHangingRule& Hanging = OutRule.Hanging;
		const TSharedPtr<FJsonObject>* Tall = nullptr;
		if (!AcOnlyKeys(**Fixture, {TEXT("slot"), TEXT("clear_radius_m"), TEXT("standing_m"), TEXT("travel_m"), TEXT("meetings"), TEXT("open_bays"),
				TEXT("min_spacing_m"), TEXT("tall_bays")}, Part, OutError) || !AcOptionalObject(**Fixture, TEXT("tall_bays"), Tall, Part, OutError) ||
			!AcReadRuleSlot(**Fixture, EAcLightSlotKind::Fixture, Part, Slot, OutError) ||
			!AcReadNumber(**Fixture, TEXT("clear_radius_m"), 0.0, true, Hanging.ClearRadius, Part, OutError) ||
			!AcReadNumber(**Fixture, TEXT("standing_m"), 0.0, true, Hanging.Standing, Part, OutError) ||
			!AcReadNumber(**Fixture, TEXT("travel_m"), 0.0, false, Hanging.Travel, Part, OutError) ||
			!AcReadBool(**Fixture, TEXT("meetings"), Hanging.bMeetings, Part, OutError) ||
			!AcReadBool(**Fixture, TEXT("open_bays"), Hanging.bOpenBays, Part, OutError) ||
			!AcReadNumber(**Fixture, TEXT("min_spacing_m"), 0.0, false, Hanging.MinSpacing, Part, OutError))
		{
			return false;
		}
		// The fixture hangs on the chain its slot names, and the rule clears the ceiling for that chain.
		Hanging.Chain = Slot.Chain;
		OutRule.Fixture = Slot;
		if (Tall)
		{
			const FString TallPart = Part + TEXT(".tall_bays");
			FAcLightSlot TallSlot;
			AcDrudgeHall::FTallBayRule& TallRule = OutRule.TallBayRule;
			double TallSpacing = TallRule.Spacing;
			if (!AcOnlyKeys(**Tall, {TEXT("slot"), TEXT("min_height_m"), TEXT("spacing")}, TallPart, OutError) ||
				!AcReadRuleSlot(**Tall, EAcLightSlotKind::Fixture, TallPart, TallSlot, OutError) ||
				!AcReadNumber(**Tall, TEXT("min_height_m"), 0.0, true, TallRule.MinHeight, TallPart, OutError) ||
				!AcReadNumber(**Tall, TEXT("spacing"), 1.0, false, TallSpacing, TallPart, OutError))
			{
				return false;
			}
			if (TallSpacing != 1.0 && TallSpacing != 2.0)
			{
				OutError = FString::Printf(TEXT("%s: spacing is 1 (every cell) or 2 (every other cell)"), *TallPart);
				return false;
			}
			TallRule.Spacing = static_cast<int32>(TallSpacing);
			TallRule.Chain = TallSlot.Chain;
			OutRule.TallBay = TallSlot;
		}
	}
	if (Torch)
	{
		const FString Part = Where + TEXT(".torch");
		FAcLightSlot Slot;
		AcDrudgeHall::FTorchRule& Rule = OutRule.TorchRule;
		double Spacing = Rule.Spacing;
		if (!AcOnlyKeys(**Torch, {TEXT("slot"), TEXT("height_m"), TEXT("clearance_m"), TEXT("standoff_m"), TEXT("spacing"), TEXT("hand_off"),
				TEXT("row_search_m"), TEXT("row_covers_m"), TEXT("skip_lit_above"), TEXT("doorway_flank_m")}, Part, OutError) ||
			!AcReadRuleSlot(**Torch, EAcLightSlotKind::WallTorch, Part, Slot, OutError) ||
			!AcReadNumber(**Torch, TEXT("height_m"), 0.0, true, Rule.Height, Part, OutError) ||
			!AcReadNumber(**Torch, TEXT("clearance_m"), 0.0, false, Rule.Clearance, Part, OutError) ||
			!AcReadNumber(**Torch, TEXT("standoff_m"), 0.0, false, Rule.StandOff, Part, OutError) ||
			!AcReadNumber(**Torch, TEXT("spacing"), 1.0, false, Spacing, Part, OutError) ||
			!AcReadBool(**Torch, TEXT("hand_off"), Rule.bHandOff, Part, OutError) ||
			!AcReadNumber(**Torch, TEXT("row_search_m"), 0.0, false, Rule.RowSearch, Part, OutError) ||
			!AcReadNumber(**Torch, TEXT("row_covers_m"), 0.0, false, Rule.RowCovers, Part, OutError) ||
			!AcReadNumber(**Torch, TEXT("doorway_flank_m"), 0.0, false, Rule.DoorwayFlank, Part, OutError) ||
			!AcReadBool(**Torch, TEXT("skip_lit_above"), OutRule.bSkipLitAbove, Part, OutError))
		{
			return false;
		}
		if (Spacing != 1.0 && Spacing != 2.0)
		{
			OutError = FString::Printf(TEXT("%s: spacing is 1 (every cell) or 2 (every other cell)"), *Part);
			return false;
		}
		Rule.Spacing = static_cast<int32>(Spacing);
		OutRule.Torch = Slot;
	}
	if (!OutRule.Fixture && !OutRule.Torch)
	{
		OutError = FString::Printf(TEXT("%s: a hall rule needs a fixture, a torch or both"), *Where);
		return false;
	}
	return true;
}

/** A room of placed slots lit to its minimum: the corner passage (which may move a slot onto an inner corner) and the room. */
static bool AcReadSlotRoom(const FJsonObject& Object, const FString& Where, bool bInnerCorner, AcDungeonLightRules::FRule& OutRule,
	FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
	double Minimum = OutRule.Minimum;
	const bool bKnown = bInnerCorner
		? AcOnlyKeys(Object, {TEXT("id"), TEXT("selector"), TEXT("visible_lights_only"), TEXT("minimum"), TEXT("slots"), TEXT("inner_corner")}, Where, OutError)
		: AcOnlyKeys(Object, {TEXT("id"), TEXT("selector"), TEXT("visible_lights_only"), TEXT("minimum"), TEXT("slots")}, Where, OutError);
	if (!bKnown || !AcReadNumber(Object, TEXT("minimum"), 0.0, false, Minimum, Where, OutError))
	{
		return false;
	}
	if (!Object.TryGetArrayField(TEXT("slots"), Slots) || Slots->IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s: needs slots"), *Where);
		return false;
	}
	OutRule.Minimum = FMath::FloorToInt32(Minimum);
	for (const TSharedPtr<FJsonValue>& Value : *Slots)
	{
		const TSharedPtr<FJsonObject>* SlotObject = nullptr;
		FAcLightSlot Slot;
		if (!Value->TryGetObject(SlotObject))
		{
			OutError = FString::Printf(TEXT("%s: a slot must be an object"), *Where);
			return false;
		}
		if (!AcSlotKeys(**SlotObject, /*bPlaced*/ true, Where + TEXT(".slots"), OutError)) { return false; }
		if (!AcPrefabLightSlots::ReadSlot(**SlotObject, Slot, OutError))
		{
			OutError = FString::Printf(TEXT("%s: %s"), *Where, *OutError);
			return false;
		}
		if (OutRule.Slots.ContainsByPredicate([&Slot](const FAcLightSlot& Other) { return Other.Id == Slot.Id; }))
		{
			OutError = FString::Printf(TEXT("%s: slot %s twice"), *Where, *Slot.Id);
			return false;
		}
		OutRule.Slots.Add(Slot);
	}
	const TSharedPtr<FJsonObject>* Inner = nullptr;
	if (!AcOptionalObject(Object, TEXT("inner_corner"), Inner, Where, OutError)) { return false; }
	if (Inner)
	{
		const FString Part = Where + TEXT(".inner_corner");
		const TArray<TSharedPtr<FJsonValue>>* Offset = nullptr;
		if (!AcOnlyKeys(**Inner, {TEXT("slot"), TEXT("offset")}, Part, OutError)) { return false; }
		if (!(*Inner)->TryGetStringField(TEXT("slot"), OutRule.InnerCornerSlot) ||
			!OutRule.Slots.ContainsByPredicate([&OutRule](const FAcLightSlot& Slot) { return Slot.Id == OutRule.InnerCornerSlot; }) ||
			!(*Inner)->TryGetArrayField(TEXT("offset"), Offset) || Offset->Num() != 3)
		{
			OutError = FString::Printf(TEXT("%s: needs one of the rule's slots and an offset of three numbers"), *Part);
			return false;
		}
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			double Value = 0.0;
			if (!(*Offset)[Axis]->TryGetNumber(Value) || !FMath::IsFinite(Value))
			{
				OutError = FString::Printf(TEXT("%s: the offset must be three numbers"), *Part);
				return false;
			}
			OutRule.InnerCornerOffset[Axis] = Value;
		}
	}
	return true;
}

static bool AcReadFinishRoom(const FJsonObject& Object, const FString& Set, const FString& Where, AcDungeonLightRules::FRule& OutRule,
	FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
	if (!AcOnlyKeys(Object, {TEXT("id"), TEXT("selector"), TEXT("finish_cells"), TEXT("minimum"), TEXT("gloomy_minimum"), TEXT("exposure"),
			TEXT("slots"), TEXT("visible_lights_only")}, Where, OutError))
	{
		return false;
	}
	if (!Object.HasField(TEXT("finish_cells")))
	{
		OutError = FString::Printf(TEXT("%s: a finish room needs finish_cells"), *Where);
		return false;
	}
	if (Object.TryGetArrayField(TEXT("slots"), Slots))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Slots)
		{
			const TSharedPtr<FJsonObject>* Slot = nullptr;
			if (Value->TryGetObject(Slot) && !AcSlotKeys(**Slot, /*bPlaced*/ true, Where + TEXT(".slots"), OutError)) { return false; }
		}
	}
	if (!AcPrefabLightSlots::ReadRoom(Object, Set, OutRule.Id, OutRule.Room, OutError)) { return false; }
	// A bare light marker (a light with nothing to draw) does not light a dungeon room for the eye, so by default it
	// does not meet the room's minimum either (#4618), as with the rule rooms.
	OutRule.Room.bVisibleLightsOnly = OutRule.bVisibleLightsOnly;
	return true;
}

TArray<FAcLightRoom> AcDungeonLightRules::FinishRooms(const FRuleSet& Rules)
{
	TArray<FAcLightRoom> Rooms;
	for (const FRule& Rule : Rules.Rules)
	{
		if (Rule.Selector == ESelector::FinishRoom) { Rooms.Add(Rule.Room); }
	}
	return Rooms;
}

/** The doorway rule's slots: placed in the doorway's frame (a location), turned to look out of the face (no yaw). */
static bool AcReadDoorways(const FJsonObject& Object, const FString& Where, AcDungeonLightRules::FRule& OutRule, FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
	if (!AcOnlyKeys(Object, {TEXT("id"), TEXT("selector"), TEXT("visible_lights_only"), TEXT("slots")}, Where, OutError))
	{
		return false;
	}
	if (!Object.TryGetArrayField(TEXT("slots"), Slots) || Slots->IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s: needs slots"), *Where);
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Slots)
	{
		const TSharedPtr<FJsonObject>* SlotObject = nullptr;
		FAcLightSlot Slot;
		if (!Value->TryGetObject(SlotObject))
		{
			OutError = FString::Printf(TEXT("%s: a slot must be an object"), *Where);
			return false;
		}
		if ((*SlotObject)->HasField(TEXT("yaw")))
		{
			OutError = FString::Printf(TEXT("%s: a doorway slot looks out of the face; it takes no yaw"), *Where);
			return false;
		}
		if (!AcSlotKeys(**SlotObject, /*bPlaced*/ true, Where + TEXT(".slots"), OutError)) { return false; }
		if (!AcPrefabLightSlots::ReadSlot(**SlotObject, Slot, OutError))
		{
			OutError = FString::Printf(TEXT("%s: %s"), *Where, *OutError);
			return false;
		}
		if (OutRule.Slots.ContainsByPredicate([&Slot](const FAcLightSlot& Other) { return Other.Id == Slot.Id; }))
		{
			OutError = FString::Printf(TEXT("%s: slot %s twice"), *Where, *Slot.Id);
			return false;
		}
		OutRule.Slots.Add(Slot);
	}
	return true;
}

bool AcDungeonLightRules::Parse(const FString& Json, FRuleSet& OutRules, FString& OutError)
{
	OutRules.Rules.Reset();
	OutRules.ShaftBays.Reset();
	OutRules.bRetailLightsFirst = false;
	if (Json.TrimStartAndEnd().IsEmpty()) { return true; }
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	FString Schema;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || !Root->TryGetStringField(TEXT("schema"), Schema) ||
		Schema != AcDungeonLightRulesSchema)
	{
		OutError = FString::Printf(TEXT("not %s light rules"), AcDungeonLightRulesSchema);
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Rules = nullptr;
	if (!AcOnlyKeys(*Root, {TEXT("schema"), TEXT("rules"), TEXT("retail_lights_first")}, TEXT("lighting"), OutError) ||
		!AcReadBool(*Root, TEXT("retail_lights_first"), OutRules.bRetailLightsFirst, TEXT("lighting"), OutError)) { return false; }
	if (!Root->TryGetArrayField(TEXT("rules"), Rules))
	{
		OutError = TEXT("lighting: needs rules");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Rules)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FRule Rule;
		FString Selector;
		if (!Value->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("id"), Rule.Id) || Rule.Id.IsEmpty() ||
			!(*Object)->TryGetStringField(TEXT("selector"), Selector))
		{
			OutError = TEXT("lighting: a rule needs an id and a selector");
			return false;
		}
		const FString Where = TEXT("rule ") + Rule.Id;
		if (OutRules.Rules.ContainsByPredicate([&Rule](const FRule& Other) { return Other.Id == Rule.Id; }))
		{
			OutError = FString::Printf(TEXT("%s: the id is used twice"), *Where);
			return false;
		}
		if (!AcReadBool(**Object, TEXT("visible_lights_only"), Rule.bVisibleLightsOnly, Where, OutError)) { return false; }
		if (Selector == TEXT("finish_room"))
		{
			Rule.Selector = ESelector::FinishRoom;
			if (!AcReadFinishRoom(**Object, OutRules.Name, Where, Rule, OutError)) { return false; }
			Rule.Room.bRetailLightsFirst = OutRules.bRetailLightsFirst;
			OutRules.Rules.Add(MoveTemp(Rule));
			continue;
		}
		if (Selector == TEXT("stone_timber_hall"))
		{
			Rule.Selector = ESelector::StoneTimberHall;
			if (!AcReadHall(**Object, Where, Rule, OutError)) { return false; }
		}
		else if (Selector == TEXT("mine_shaft"))
		{
			Rule.Selector = ESelector::MineShaft;
			if (!AcReadSlotRoom(**Object, Where, false, Rule, OutError)) { return false; }
			for (const FAcLightSlot& Slot : Rule.Slots)
			{
				if (!Slot.Id.StartsWith(TEXT("foot-")) && Slot.Id != TEXT("lip") && Slot.Id != TEXT("cap") &&
					!(Slot.Id == TEXT("cap-wall") && Slot.Kind == EAcLightSlotKind::MineBracketLantern) &&
					!(Slot.Id == TEXT("corner") && Slot.Kind == EAcLightSlotKind::MineHoistLantern))
				{
					OutError = Where + TEXT(" expects foot-*, lip, cap, cap-wall bracket or a corner hoist");
					return false;
				}
			}
		}
		else if (Selector == TEXT("narrow_passage") || Selector == TEXT("small_earth_chamber") ||
			Selector == TEXT("dark_earth_chamber") || Selector == TEXT("vaulted_earth_chamber"))
		{
			Rule.Selector = Selector == TEXT("narrow_passage") ? ESelector::NarrowPassage :
				Selector == TEXT("vaulted_earth_chamber") ? ESelector::VaultedEarthChamber :
				Selector == TEXT("dark_earth_chamber") ? ESelector::DarkEarthChamber : ESelector::SmallEarthChamber;
			if (!AcReadSlotRoom(**Object, Where, false, Rule, OutError)) { return false; }
			if (Rule.Slots.Num() != 1 || Rule.Slots[0].Kind != EAcLightSlotKind::QuartzPocket)
			{
				OutError = Where + TEXT(" needs one quartz pocket");
				return false;
			}
		}
		else if (Selector == TEXT("stone_timber_corner_passage"))
		{
			Rule.Selector = ESelector::StoneTimberCornerPassage;
			if (!AcReadSlotRoom(**Object, Where, /*bInnerCorner*/ true, Rule, OutError)) { return false; }
		}
		else if (Selector == TEXT("stone_timber_room_doorways"))
		{
			Rule.Selector = ESelector::StoneTimberRoomDoorways;
			if (!AcReadDoorways(**Object, Where, Rule, OutError)) { return false; }
		}
		else if (Selector == TEXT("stone_timber_room"))
		{
			Rule.Selector = ESelector::StoneTimberRoom;
			if (!AcReadSlotRoom(**Object, Where, /*bInnerCorner*/ false, Rule, OutError)) { return false; }
		}
		else
		{
			OutError = FString::Printf(TEXT("%s: unknown selector %s"), *Where, *Selector);
			return false;
		}
		OutRules.Rules.Add(MoveTemp(Rule));
	}
	return true;
}

/** Every cell the anchor opens onto. */
static void AcPortalReach(const FAcEnvCell& Cell, TArray<uint16>& OutReach)
{
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (Portal.OtherCell != 0xFFFF) { OutReach.AddUnique(Portal.OtherCell); }
	}
}

// In a three-bay wall with brazier-lit corners (017F0166), both corner
// torches stand down. Give the intervening wall its own normal torch mount.
static bool AcIsWallBetweenBraziers(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Cell.ShapeKey != 0x00D80000) { return false; }
	int32 BrazierCorners = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Corner = FindCell(Portal.OtherCell);
		if (Corner && Corner->ShapeKey == 0x00940000 && Corner->Surfaces == Cell.Surfaces &&
			Corner->Statics.ContainsByPredicate([](const FAcScenePlacement& Prop) { return Prop.ModelId == 0x02000627; }))
		{
			++BrazierCorners;
		}
	}
	return BrazierCorners == 2;
}

// The tall three-bay hall has lamps on its upper storey, but its walking floor needs its own row.
static bool AcIsThreeBayHallFloor(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	constexpr uint32 MiddleShape = 0x00BD0000;
	constexpr uint32 EndShape = 0x00440000;
	const FAcEnvCell* Middle = &Cell;
	if (Cell.ShapeKey == EndShape)
	{
		Middle = nullptr;
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const FAcEnvCell* Other = FindCell(Portal.OtherCell);
			if (Other && Other->ShapeKey == MiddleShape && FMath::IsNearlyEqual(Other->AcPos.Z, Cell.AcPos.Z))
			{
				Middle = Other;
				break;
			}
		}
	}
	if (!Middle || Middle->ShapeKey != MiddleShape) { return false; }
	TSet<uint16> Ends;
	for (const FAcEnvCellPortal& Portal : Middle->Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (Other && Other->ShapeKey == EndShape && FMath::IsNearlyEqual(Other->AcPos.Z, Middle->AcPos.Z) &&
			AcDrudgeHall::FloorSlots(*Other))
		{
			Ends.Add(Portal.OtherCell);
		}
	}
	return Ends.Num() == 2 && AcDrudgeHall::FloorSlots(*Middle);
}

// Thin crowded rule chandeliers across one connected open hall (#10372): keep at least Rule.Hanging.MinSpacing
// horizontally between kept rule chandeliers and any retail chandelier (retail chandeliers are never removed).
// Tall-bay floor chandeliers take precedence over upper-storey meeting chandeliers when both occupy the same hall.
static bool AcIsOpenHallPortal(const FAcEnvCellPortal& Portal)
{
	if (!Portal.bHasBounds)
	{
		return false;
	}
	const FVector Extent = Portal.Max - Portal.Min;
	if (Extent.Z < 0.05)
	{
		return Extent.X >= 9.9 && Extent.Y >= 9.9;
	}
	return Extent.Z >= 3.5 && Extent.Size2D() >= 8.0;
}

static FVector AcMountToAcMetres(const FAcEnvCell& Cell, const FVector& MountCm)
{
	return Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(FVector(MountCm.X, -MountCm.Y, MountCm.Z) / 100.0);
}

static FVector AcChandelierPlateAcMetres(const FAcEnvCell& Cell, const FVector& MountCm, EAcChandelierChain Chain)
{
	const double Rise = AcChandelierChain::PlateAboveMountCm + AcChandelierChain::SectionCm * AcChandelierChain::Sections(Chain);
	const FVector LocalPlate(MountCm.X, -MountCm.Y, MountCm.Z + Rise);
	return Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(LocalPlate / 100.0);
}

static bool AcKeepSpacedChandelier(const AcDungeonLightRules::FRule& Rule, const FAcEnvCell& TargetCell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, bool bTargetTallBay)
{
	const double MinSpacing = Rule.Hanging.MinSpacing;
	if (MinSpacing <= 0.0)
	{
		return true;
	}
	constexpr double MaxVerticalBandMeters = 10.0;
	const double MinSpacingSq = FMath::Square(MinSpacing);

	// Traverse the entire connected open hall over symmetric open-hall portals (both outgoing and reverse portals
	// must classify as open, making the graph undirected) so every cell sees the exact same component.
	TArray<const FAcEnvCell*> Hall;
	TSet<const FAcEnvCell*> Visited;
	Hall.Add(&TargetCell);
	Visited.Add(&TargetCell);
	for (int32 Index = 0; Index < Hall.Num(); ++Index)
	{
		const FAcEnvCell* Bay = Hall[Index];
		for (const FAcEnvCellPortal& Portal : Bay->Portals)
		{
			if (Portal.OtherCell == 0xFFFF || !AcIsOpenHallPortal(Portal)) { continue; }
			const FAcEnvCell* Other = FindCell(Portal.OtherCell);
			if (!Other || Visited.Contains(Other)) { continue; }
			const bool bSymmetricOpen = Other->Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Reverse)
			{
				return Reverse.OtherCell != 0xFFFF && AcIsOpenHallPortal(Reverse) && FindCell(Reverse.OtherCell) == Bay;
			});
			if (!bSymmetricOpen) { continue; }
			Visited.Add(Other);
			Hall.Add(Other);
		}
	}

	const uint32 ChandelierSetup = Rule.Fixture ? Rule.Fixture->FixtureSetup : (Rule.TallBay ? Rule.TallBay->FixtureSetup : 0u);
	struct FRetailAnchor
	{
		FVector AcPos = FVector::ZeroVector;
		FVector PlateAcPos = FVector::ZeroVector;
	};
	TArray<FRetailAnchor> RetailAnchors;
	struct FCandidate
	{
		const FAcEnvCell* Cell = nullptr;
		bool bTallBay = false;
		bool bReplacesRetail = false;
		FVector AcPos = FVector::ZeroVector;
		FVector PlateAcPos = FVector::ZeroVector;
	};
	TArray<FCandidate> Candidates;

	for (const FAcEnvCell* Bay : Hall)
	{
		if (ChandelierSetup != 0u)
		{
			for (const FAcScenePlacement& Static : Bay->Statics)
			{
				if (Static.ModelId == ChandelierSetup)
				{
					const FVector Plate = Static.AcPos + Static.AcRot.GetNormalized().RotateVector(
						FVector(0.0, 0.0, AcChandelierChain::PlateAboveMountCm / 100.0));
					RetailAnchors.Add({Static.AcPos, Plate});
				}
			}
		}
		if (Rule.TallBay)
		{
			FVector TallHang{FVector::ZeroVector};
			EAcChandelierChain TallChain = Rule.TallBayRule.Chain;
			if (AcDrudgeHall::TallBayMount(*Bay, FindCell, Rule.Hanging, Rule.TallBayRule, TallHang, TallChain))
			{
				Candidates.Add({Bay, true, false, AcMountToAcMetres(*Bay, TallHang),
					AcChandelierPlateAcMetres(*Bay, TallHang, TallChain)});
			}
		}
		if (Rule.Fixture)
		{
			AcDrudgeHall::FHangingRule Hanging = Rule.Hanging;
			const FAcEnvCell* CentreCap = Hanging.bOpenBays ? AcDrudgeHall::ShortChandelierCap(*Bay, FindCell) : nullptr;
			if (CentreCap || AcDrudgeGallery::IsDiagonalMouth(*Bay)) { Hanging.Chain = EAcChandelierChain::Short; }
			FVector Hang{FVector::ZeroVector};
			if (AcDrudgeHall::ChandelierMount(*Bay, FindCell, Hanging, Hang, CentreCap))
			{
				Candidates.Add({Bay, false, false, AcMountToAcMetres(*Bay, Hang),
					AcChandelierPlateAcMetres(*Bay, Hang, Hanging.Chain)});
			}
		}
	}

	// A rule chandelier whose 3D ceiling plate sits within 0.5 m of a retail chandelier's ceiling plate is
	// AcDungeonChandelierFit's remastered replacement for that fixture, not crowding: keep it as the anchor.
	constexpr double CoincidentPlateSq = 0.5 * 0.5;
	for (FCandidate& Candidate : Candidates)
	{
		Candidate.bReplacesRetail = RetailAnchors.ContainsByPredicate([&](const FRetailAnchor& Anchor)
		{
			return FVector::DistSquared(Candidate.PlateAcPos, Anchor.PlateAcPos) <= CoincidentPlateSq;
		});
	}

	auto TooClose = [MinSpacingSq, MaxVerticalBandMeters](const FVector& A, const FVector& B)
	{
		return FMath::Abs(A.Z - B.Z) <= MaxVerticalBandMeters && FVector::DistSquared2D(A, B) < MinSpacingSq;
	};

	Candidates.Sort([](const FCandidate& A, const FCandidate& B)
	{
		if (A.bReplacesRetail != B.bReplacesRetail) { return A.bReplacesRetail; }
		if (A.bTallBay != B.bTallBay) { return A.bTallBay; }
		auto Key = [](const FVector& P)
		{
			return TTuple<int32, int32, int32>(
				FMath::RoundToInt(P.X * 100.0), FMath::RoundToInt(P.Y * 100.0), FMath::RoundToInt(P.Z * 100.0));
		};
		const auto KeyA = Key(A.AcPos);
		const auto KeyB = Key(B.AcPos);
		if (KeyA != KeyB) { return KeyA < KeyB; }
		return Key(A.Cell->AcPos) < Key(B.Cell->AcPos);
	});

	TArray<FCandidate> KeptRule;
	for (const FCandidate& Candidate : Candidates)
	{
		const bool bCrowdedByRule = KeptRule.ContainsByPredicate([&](const FCandidate& Existing)
		{
			if (Candidate.bReplacesRetail)
			{
				return FVector::DistSquared(Candidate.PlateAcPos, Existing.PlateAcPos) <= CoincidentPlateSq;
			}
			return TooClose(Candidate.AcPos, Existing.AcPos);
		});
		const bool bCrowdedByRetail = !Candidate.bReplacesRetail && RetailAnchors.ContainsByPredicate([&](const FRetailAnchor& Anchor)
		{
			return TooClose(Candidate.AcPos, Anchor.AcPos);
		});
		if (bCrowdedByRule || bCrowdedByRetail) { continue; }
		KeptRule.Add(Candidate);
		if (Candidate.Cell == &TargetCell && Candidate.bTallBay == bTargetTallBay)
		{
			return true;
		}
	}
	return false;
}

static void AcGenerateHall(const FString& Set, const AcDungeonLightRules::FRule& Rule, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TFunctionRef<bool(const FAcEnvCell&)> IsLit,
	TArray<AcDungeonLightRules::FRuleRoom>& OutRooms)
{
	// One light per cell: the hanging fixture first, so a meeting's owner takes no torch as well.
	FAcLightSlot Slot;
	TArray<FAcLightSlot> MoreTorches;
	TArray<FTransform> More;
	FVector Hang{FVector::ZeroVector};
	AcDrudgeHall::FTorchRule TorchRule = Rule.TorchRule;
	bool bLightWalkingLevel = false;
	if (Rule.Torch && AcIsWallBetweenBraziers(Cell, FindCell)) { TorchRule.Spacing = 1; }
	AcDrudgeHall::FHangingRule Hanging = Rule.Hanging;
	// A meeting owned by a diagonal arch mouth has its walking floor in the same six-metre storey as its cap.
	const FAcEnvCell* CentreCap = Rule.Fixture && Hanging.bOpenBays ? AcDrudgeHall::ShortChandelierCap(Cell, FindCell) : nullptr;
	if (CentreCap || (Rule.Fixture && AcDrudgeGallery::IsDiagonalMouth(Cell))) { Hanging.Chain = EAcChandelierChain::Short; }
	if (Rule.Fixture && AcDrudgeHall::ChandelierMount(Cell, FindCell, Hanging, Hang, CentreCap))
	{
		if (AcKeepSpacedChandelier(Rule, Cell, FindCell, false))
		{
			Slot = *Rule.Fixture;
			Slot.Chain = Hanging.Chain;
			Slot.Mount = FTransform(Hang);
		}
	}
	else if (FTransform Mount{FTransform::Identity}; Rule.Torch && AcDrudgeHall::TorchMount(Cell, FindCell, TorchRule, Mount, &More))
	{
		const bool bLitAbove = Rule.bSkipLitAbove && Cell.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Portal)
		{
			const FAcEnvCell* Above = Portal.OtherCell != 0xFFFF ? FindCell(Portal.OtherCell) : nullptr;
			return Above && Above->AcPos.Equals(Cell.AcPos + FVector(0, 0, 6), .05) && IsLit(*Above);
		});
		bLightWalkingLevel = bLitAbove && AcIsThreeBayHallFloor(Cell, FindCell);
		if (!bLitAbove || bLightWalkingLevel)
		{
			Slot = *Rule.Torch;
			Slot.Mount = Mount;
			// A cell alone on its level lights each of its whole walls.
			for (int32 Index = 0; Index < More.Num(); ++Index)
			{
				FAcLightSlot& Other = MoreTorches.Add_GetRef(*Rule.Torch);
				Other.Id = FString::Printf(TEXT("%s-%d"), *Rule.Torch->Id, Index + 2);
				Other.Mount = More[Index];
			}
		}
	}
	else
	{
		Slot.Id.Reset();
	}
	// Over a floor open several storeys up, a fixture hangs from the ceiling far above too: the cell's light at hand
	// leaves the bay over it dark.
	FAcLightSlot TallSlot;
	EAcChandelierChain TallChain = Rule.TallBayRule.Chain;
	if (FVector TallHang{FVector::ZeroVector}; Rule.TallBay && AcDrudgeHall::TallBayMount(Cell, FindCell, Rule.Hanging, Rule.TallBayRule, TallHang, TallChain))
	{
		if (AcKeepSpacedChandelier(Rule, Cell, FindCell, true))
		{
			TallSlot = *Rule.TallBay;
			TallSlot.Chain = TallChain;
			TallSlot.Mount = FTransform(TallHang);
		}
	}
	// A floor doorway in a lower hall wall takes a torch beside it, unless the cell's own torch already stands by it.
	const bool bBridgeDeck = Rule.Torch && AcDrudgeHall::IsRaisedHallBridge(Cell, FindCell);
	if (Rule.Torch)
	{
		TArray<FTransform> Flanks;
		AcDrudgeHall::FTorchRule DoorTorch = Rule.TorchRule;
		// The rope bridge rails meet the wall at 2.3 m from the door centre. Leave room for the mounting plate.
		if (bBridgeDeck && DoorTorch.DoorwayFlank > 0.0) { DoorTorch.DoorwayFlank = FMath::Max(DoorTorch.DoorwayFlank, 3.65); }
		AcDrudgeHall::DoorwayTorchMounts(Cell, FindCell, DoorTorch, Flanks, bBridgeDeck);
		for (const FTransform& Flank : Flanks)
		{
			const bool bNearOwn = (!Slot.Id.IsEmpty() && FVector::Dist(Slot.Mount.GetLocation(), Flank.GetLocation()) < 400.0) ||
				MoreTorches.ContainsByPredicate([&Flank](const FAcLightSlot& Other) { return FVector::Dist(Other.Mount.GetLocation(), Flank.GetLocation()) < 400.0; });
			if (bNearOwn) { continue; }
			FAcLightSlot& Door = MoreTorches.Add_GetRef(*Rule.Torch);
			Door.Id = FString::Printf(TEXT("%s-door-%d"), *Rule.Torch->Id, MoreTorches.Num());
			Door.Mount = Flank;
		}
	}
	if (Slot.Id.IsEmpty() && TallSlot.Id.IsEmpty() && MoreTorches.IsEmpty())
	{
		return;
	}
	AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
	Out.Key = Set + TEXT("/") + Rule.Id;
	Out.Room.Prefab = Set;
	Out.Room.Name = Rule.Id;
	// Every slot that is neither stood down nor blocked lights: a hall cell has no minimum to meet, only its rule.
	Out.Room.Minimum = TNumericLimits<int32>::Max();
	if (!Slot.Id.IsEmpty()) { Out.Room.Slots.Add(Slot); }
	Out.Room.Slots.Append(MoreTorches);
	if (!TallSlot.Id.IsEmpty()) { Out.Room.Slots.Add(TallSlot); }
	Out.bVisibleLightsOnly = Rule.bVisibleLightsOnly;
	AcPortalReach(Cell, Out.Reach);
	Out.LightReach = Out.Reach;
	if (bBridgeDeck)
	{
		// Lights behind closed doors or below the bridge cannot light its walking surface.
		Out.LightReach.RemoveAll([&](uint16 Index)
		{
			const FAcEnvCell* Other = FindCell(Index);
			return !Other || !FMath::IsNearlyEqual(Other->AcPos.Z, Cell.AcPos.Z, .05) || !AcDrudgeHall::IsRaisedHallBridge(*Other, FindCell);
		});
	}
	if (bLightWalkingLevel)
	{
		// Upper-storey lamp bases sit within the ordinary stand-down radius, well below their flames.
		// Keep their props in reach, but count lights on the walking level for these wall mounts.
		Out.LightReach.RemoveAll([&](uint16 Index)
		{
			const FAcEnvCell* Other = FindCell(Index);
			return Other && Other->AcPos.Z > Cell.AcPos.Z + .05;
		});
	}
}

// A blocked fissure can move along the same bank. Keep both seats
// inside one convex patch, clear of its ends, jump lips and doorways.
static bool CanShiftVein(const FAcEnvCell& Cell, const FTransform& Mount, const FVector& Shift)
{
	const FVector Mirror(1., -1., 1.);
	const FVector Normal = Mount.GetUnitAxis(EAxis::Y) * Mirror;
	const FVector Start = Mount.GetTranslation() * Mirror * .01;
	const FVector End = Start + Shift * Mirror * .01;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Outline.Num() < 3 || FVector::DotProduct(Patch.Normal, Normal) < .999 ||
			FMath::Abs(FVector::DotProduct(Start, Patch.Normal) - Patch.Distance) > .55) { continue; }
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		const auto Inside = [&](const FVector& Point)
		{
			const FVector2D Chart(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up));
			double Sign = 0.;
			FVector2D Previous = Patch.Outline.Last();
			for (const FVector2D& Corner : Patch.Outline)
			{
				const FVector2D Edge = (Corner - Previous).GetSafeNormal();
				const double Distance = FVector2D::CrossProduct(Edge, Chart - Previous);
				if (FMath::Abs(Distance) < .8 || Sign * Distance < 0.) { return false; }
				Sign = Distance;
				Previous = Corner;
			}
			return true;
		};
		if (Inside(Start) && Inside(End)) { return true; }
	}
	return false;
}

static void AcGenerateEarthChamber(const FString& Set, const AcDungeonLightRules::FRule& Rule, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TArray<AcDungeonLightRules::FRuleRoom>& OutRooms,
	AcDarkChamber::FChamberSurvey* ChamberSurvey)
{
	TArray<uint16> Members;
	const bool bDark = Rule.Selector == AcDungeonLightRules::ESelector::DarkEarthChamber;
	const bool bVault = Rule.Selector == AcDungeonLightRules::ESelector::VaultedEarthChamber;
	bool bVisibleLightsOnly = false;
	bool bCeiling = false;
	bool bRecessed = bDark || bVault;
	FTransform Mount = Rule.Slots[0].Mount;
	if (bVault)
	{
		// Anchor on the lid, where the shader draws the mineral. Count
		// lamps in the room below and all its short doorway returns.
		if ((Cell.ShapeKey & 0xffff) != 1 || Cell.Portals.Num() != 1) { return; }
		const uint16 Below = Cell.Portals[0].OtherCell;
		const FAcEnvCell* Body = FindCell(Below);
		AcVaultedChamber::FRoom Room;
		if (!Body || !AcVaultedChamber::Measure(*Body, FindCell, Room)) { return; }
		uint16* Lid = Room.Members.FindByPredicate([&](uint16 Id) { return FindCell(Id) == &Cell; });
		if (!Lid) { return; }
		*Lid = Below;
		Mount = AcVaultedChamber::Pocket(Room);
		bCeiling = true;
		Members = MoveTemp(Room.Members);
	}
	else if (bDark)
	{
		if (!AcExcavatedPassageMesh::FindSideChamberLight(Cell, FindCell, Mount, bCeiling, Members) &&
			!AcDarkChamber::FindPocket(Cell, FindCell, Mount, bCeiling, Members, ChamberSurvey, &bVisibleLightsOnly)) { return; }
	}
	else
	{
		if (!AcExcavatedPassageMesh::FindSmallChamberLight(Cell, FindCell, Mount, bCeiling, bRecessed, Members))
		{
			return;
		}
	}
	AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
	Out.Key = Set + TEXT("/") + Rule.Id;
	Out.Room.Prefab = Set;
	Out.Room.Name = Rule.Id;
	Out.Room.Minimum = Rule.Minimum;
	Out.Room.Slots = Rule.Slots;
	FAcLightSlot& Pocket = Out.Room.Slots[0];
	Pocket.bChamberQuartz = true;
	Pocket.bRecessedQuartz = bRecessed;
	if (!bDark && !bVault && bRecessed)
	{
		Pocket.Id = bCeiling ? TEXT("crown-seam") : TEXT("opposite-bank");
	}
	Pocket.bCeilingQuartz = bCeiling;
	Pocket.Mount = Mount;
	if (bDark && Rule.Minimum == 1 && !Pocket.bRequired)
	{
		// The standard resolver tries these only when the first position
		// is obstructed. They share its budget and retail light reach.
		const auto AddAlternate = [&](const FVector& Shift, const TCHAR* Suffix)
		{
			if (!CanShiftVein(Cell, Mount, Shift)) { return; }
			FAcLightSlot Alternate = Out.Room.Slots[0];
			Alternate.Id += Suffix;
			Alternate.Priority += Out.Room.Slots.Num();
			Alternate.Mount.AddToTranslation(Shift);
			Out.Room.Slots.Add(MoveTemp(Alternate));
		};
		const FVector Along = Mount.GetUnitAxis(EAxis::X);
		AddAlternate(Along * -286., TEXT("-left"));
		AddAlternate(Along * 286., TEXT("-right"));
		// Long props can span the whole row. Try the other direction
		// on a broad cap, or climb the same wall above an obstruction.
		if (bCeiling)
		{
			const FVector Across = Mount.GetUnitAxis(EAxis::Z);
			AddAlternate(Across * -235., TEXT("-near"));
			AddAlternate(Across * 235., TEXT("-far"));
		}
		else if (FMath::Abs(Mount.GetUnitAxis(EAxis::Y).Z) < .001)
		{
			AddAlternate(FVector::UpVector * 168., TEXT("-upper"));
		}
	}
	Out.bVisibleLightsOnly = Rule.bVisibleLightsOnly || bVisibleLightsOnly;
	Out.Reach = Members;
	Out.LightReach = MoveTemp(Members);
}

static void AcGenerateNarrowPassage(const FString& Set, const AcDungeonLightRules::FRule& Rule, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TArray<AcDungeonLightRules::FRuleRoom>& OutRooms)
{
	AcNarrowPassage::FRun Run;
	// A different kit can own the rectangular throat. Only then move
	// the pocket to the taper. Count fixtures throughout the five
	// pieces, stopping short of the room on either side of the door.
	if (Cell.ShapeKey == 0x017F0000)
	{
		for (const FAcEnvCellPortal& Link : Cell.Portals)
		{
			const FAcEnvCell* Throat = FindCell(Link.OtherCell);
			if (!Throat || Throat->ShapeKey != 0x017F0003) { continue; }
			if (AcNarrowPassage::Measure(*Throat, Run)) { return; }
			for (const FAcEnvCellPortal& Back : Throat->Portals)
			{
				AcEarthDoorReducer::FPassage Passage;
				if (FindCell(Back.OtherCell) != &Cell || !AcEarthDoorReducer::Measure(Back.OtherCell, FindCell, Passage) ||
					Passage.Throat != Link.OtherCell) { continue; }
				AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
				Out.Key = Set + TEXT("/") + Rule.Id;
				Out.Room.Prefab = Set;
				Out.Room.Name = Rule.Id + TEXT("-end");
				Out.Room.Minimum = Rule.Minimum;
				Out.Room.Slots = Rule.Slots;
				// The reducer opens from 333 to 461 cm. Seat the root
				// three centimetres inside its slanted bank at mid-run.
				const FVector Inward = FVector(-1., -.191, 0.).GetSafeNormal();
				Out.Room.Slots[0].Mount = FTransform(FRotator(0., Inward.Rotation().Yaw - 90., 0.),
					FVector(198.5, 0., 222.) - 3. * Inward);
				if (Rule.Minimum == 1 && !Out.Room.Slots[0].bRequired)
				{
					FAcLightSlot Opposite = Out.Room.Slots[0];
					Opposite.Id += TEXT("-opposite");
					++Opposite.Priority;
					const FVector Mirror(-1., 1., 1.);
					Opposite.Mount = FTransform(FRotator(0., (Inward * Mirror).Rotation().Yaw - 90., 0.),
						Opposite.Mount.GetLocation() * Mirror);
					Out.Room.Slots.Add(MoveTemp(Opposite));
					// A double gate can occupy both sides of the taper. The
					// measured broad mouth resumes the straight bank between
					// -500 and -167 cm. Keep the alternatives behind both
					// taper seats so a clear doorway still gets its usual light.
					for (const double Side : {1., -1.})
					{
						FAcLightSlot Mouth = Out.Room.Slots[0];
						Mouth.Id += Side > 0. ? TEXT("-mouth-right") : TEXT("-mouth-left");
						Mouth.Priority += Side > 0. ? 2 : 3;
						Mouth.Mount = FTransform(FRotator(0., Side * 90., 0.), FVector(Side * 265., -310., 240.));
						Out.Room.Slots.Add(MoveTemp(Mouth));
					}
				}
				Out.bVisibleLightsOnly = Rule.bVisibleLightsOnly;
				AcPortalReach(Cell, Out.Reach);
				Out.LightReach = Out.Reach;
				return;
			}
		}
		return;
	}
	if (!AcNarrowPassage::Measure(Cell, Run) || (!Run.bHub && !Run.bFan && Run.Count > 2)) { return; }
	// A turn or fork lights from its interior pieces. A neighboring
	// room can use the same frame without being part of the passage.
	TArray<uint16> Members;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		AcNarrowPassage::FRun Neighbor;
		if (Other && Cell.AcPos.Equals(Other->AcPos, .01) && Cell.AcRot.Equals(Other->AcRot, .001) &&
			AcNarrowPassage::Measure(*Other, Neighbor) && Neighbor.Count > 1)
		{
			Members.Add(Portal.OtherCell);
		}
	}
	if (!Run.bHub && Run.Count == 2 && Members.Num() == 1) { return; }
	AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
	Out.Key = Set + TEXT("/") + Rule.Id;
	Out.Room.Prefab = Set;
	Out.Room.Name = Run.Count == 1 ? Rule.Id + TEXT("-end") : Rule.Id;
	Out.Room.Minimum = Rule.Minimum;
	Out.Room.Slots = Rule.Slots;
	Out.Room.Slots[0].Mount = AcNarrowPassage::QuartzMount(Run);
	// On a blind end or straight grade, either bank has the same
	// profile at this station. A prop can block one without forcing
	// the other into darkness. A turn has no such symmetry.
	if (!Run.bHub && !Run.bFan && Rule.Minimum == 1 && !Out.Room.Slots[0].bRequired &&
		(Run.Count == 1 || Run.Ends[0].HalfSpan.Equals(Run.Ends[1].HalfSpan, .01)))
	{
		FAcLightSlot Opposite = Out.Room.Slots[0];
		const FVector Across = Run.Ends[0].HalfSpan.GetSafeNormal();
		const double Lateral = FVector::DotProduct(Opposite.Mount.GetLocation() - Run.Ends[0].Center, Across);
		Opposite.Id += TEXT("-opposite");
		++Opposite.Priority;
		Opposite.Mount.AddToTranslation(-2. * Lateral * Across);
		Opposite.Mount.SetRotation(FRotator(0., Opposite.Mount.Rotator().Yaw + 180., 0.).Quaternion());
		Out.Room.Slots.Add(MoveTemp(Opposite));
		// Paired supports can block both midpoints. Try the gaps to either
		// side on long level runs, keeping the same one-light budget.
		if (Run.Count == 2 && !Run.bGrade)
		{
			const FVector Span = Run.Ends[1].Center - Run.Ends[0].Center;
			if (Span.Size2D() >= 800.)
			{
				for (const double Direction : {-1., 1.})
				{
					for (int32 Bank = 0; Bank < 2; ++Bank)
					{
						FAcLightSlot Alternate = Out.Room.Slots[Bank];
						Alternate.Id += Direction < 0. ? TEXT("-near") : TEXT("-far");
						Alternate.Priority = Out.Room.Slots[0].Priority + Out.Room.Slots.Num();
						Alternate.Mount.AddToTranslation(Span * (Direction / 6.));
						Out.Room.Slots.Add(MoveTemp(Alternate));
					}
				}
			}
		}
	}
	Out.bVisibleLightsOnly = Rule.bVisibleLightsOnly;
	AcPortalReach(Cell, Out.Reach);
	// A lamp in the flare already lights the short throat. Do not count a
	// fixture through the door, even if that cell is also a narrow passage.
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		AcEarthDoorReducer::FPassage Passage;
		if (Cell.ShapeKey == 0x017F0003 && AcEarthDoorReducer::Measure(Portal.OtherCell, FindCell, Passage) &&
			FindCell(Passage.Throat) == &Cell)
		{
			Members.AddUnique(Portal.OtherCell);
			Members.AddUnique(Passage.Mouth);
			Members.Append(Passage.Banks);
			Out.Reach.AddUnique(Passage.Mouth);
			Out.Reach.Append(Passage.Banks);
			break;
		}
	}
	Out.LightReach = MoveTemp(Members);
}

static void AcGenerateCornerPassage(const FString& Set, const AcDungeonLightRules::FRule& Rule, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TArray<AcDungeonLightRules::FRuleRoom>& OutRooms)
{
	const TOptional<uint16> Branch = AcDrudgeCitadel::CornerPassageBranch(Cell, FindCell);
	if (!Branch) { return; }
	AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
	Out.Key = Set + TEXT("/") + Rule.Id;
	Out.Room.Prefab = Set;
	Out.Room.Name = Rule.Id;
	Out.Room.Minimum = Rule.Minimum;
	Out.Room.Slots = Rule.Slots;
	// On the elbow that carries the flags across a double turn, the sconce moves one passage width onto the return.
	if (!Rule.InnerCornerSlot.IsEmpty() && AcDrudgeCitadel::UsesInnerCornerTorch(Cell, FindCell))
	{
		for (FAcLightSlot& Slot : Out.Room.Slots)
		{
			if (Slot.Id == Rule.InnerCornerSlot) { Slot.Mount.AddToTranslation(Rule.InnerCornerOffset); }
		}
	}
	Out.bVisibleLightsOnly = Rule.bVisibleLightsOnly;
	Out.Reach.Add(*Branch);
	AcPortalReach(Cell, Out.Reach);
	// Its minimum is the passage's own: only its two cells' lights count toward it.
	Out.LightReach = {*Branch};
}

static void AcGenerateRoom(const FString& Set, const AcDungeonLightRules::FRule& Rule, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TArray<AcDungeonLightRules::FRuleRoom>& OutRooms)
{
	if (AcDrudgeCitadel::LinedRoomShell(Cell, FindCell).IsNone()) { return; }
	AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
	Out.Key = Set + TEXT("/") + Rule.Id;
	Out.Room.Prefab = Set;
	Out.Room.Name = Rule.Id;
	Out.Room.Minimum = Rule.Minimum;
	Out.Room.Slots = Rule.Slots;
	Out.bVisibleLightsOnly = Rule.bVisibleLightsOnly;
	AcPortalReach(Cell, Out.Reach);
	// Its minimum is the room's own: a light in its roof or a doorway mouth counts, one in the hall outside does not.
	Out.LightReach = AcDrudgeCitadel::LinedRoomParts(Cell, FindCell);
}

/** A point in the landblock's frame (AC metres) as a mount in Cell's frame (UE centimetres), and back. */
static FVector AcBlockToSlot(const FAcEnvCell& Cell, const FVector& Block)
{
	const FVector Local = Cell.AcRot.GetNormalized().UnrotateVector(Block - Cell.AcPos);
	return FVector(Local.X * 100.0, -Local.Y * 100.0, Local.Z * 100.0);
}

/** A torch looking along +Y that faces Out (a horizontal AC direction in the cell's frame): its yaw in UE's frame. */
static double AcYawFacing(const FVector& Out)
{
	return FMath::RadiansToDegrees(FMath::Atan2(-Out.X, -Out.Y));
}

static void AcGenerateHallDoorways(const AcDungeonLightRules::FRuleSet& Rules, const AcDungeonLightRules::FRule& Rule,
	const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TArray<AcDungeonLightRules::FRuleRoom>& OutRooms)
{
	if (!AcDrudgeHall::IsLowerHallFloor(Cell))
	{
		return;
	}
	// This cell's own hall torch may stand on the same face: a doorway slot that near it stays out. Its mount, not whether
	// it lights: under a lit upper bay the face is lit from above, and the slot stays out the same in every survey.
	TArray<FVector> HallTorches;
	for (const AcDungeonLightRules::FRule& Other : Rules.Rules)
	{
		if (Other.Selector == AcDungeonLightRules::ESelector::StoneTimberHall)
		{
			TArray<AcDungeonLightRules::FRuleRoom> HallRooms;
			AcGenerateHall(Rules.Name, Other, Cell, FindCell, [](const FAcEnvCell&) { return false; }, HallRooms);
			for (const AcDungeonLightRules::FRuleRoom& Hall : HallRooms)
			{
				for (const FAcLightSlot& Slot : Hall.Room.Slots)
				{
					HallTorches.Add(Slot.Mount.GetLocation());
				}
			}
		}
	}
	const FQuat CellTurn = Cell.AcRot.GetNormalized();
	auto IsThisCell = [&Cell](const FAcEnvCell* Other) { return Other && Other->ShapeKey == Cell.ShapeKey && Other->AcPos.Equals(Cell.AcPos, .01); };
	TArray<FAcLightSlot> Slots;
	TArray<const FAcEnvCell*> Seen;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Mouth = Portal.OtherCell != 0xFFFF ? FindCell(Portal.OtherCell) : nullptr;
		if (!Mouth)
		{
			continue;
		}
		for (const FAcEnvCellPortal& Inner : Mouth->Portals)
		{
			const FAcEnvCell* Room = Inner.OtherCell != 0xFFFF ? FindCell(Inner.OtherCell) : nullptr;
			if (!Room || IsThisCell(Room) || Seen.Contains(Room))
			{
				continue;
			}
			Seen.Add(Room);
			for (const AcDrudgeCitadel::FRoomDoorway& Doorway : AcDrudgeCitadel::LinedRoomDoorways(*Room, FindCell))
			{
				if (Doorway.Mouth != Portal.OtherCell || !IsThisCell(FindCell(Doorway.Outside)))
				{
					continue;
				}
				// The doorway's frame, in the room's: X along the face (to the left looking out), Y out of it, Z up from the floor.
				const FQuat RoomTurn = Room->AcRot.GetNormalized();
				const FVector Along(-Doorway.Outward.Y, Doorway.Outward.X, 0.0);
				const FVector Out = CellTurn.UnrotateVector(RoomTurn.RotateVector(Doorway.Outward));
				const TCHAR* Side = Out.X > 0.5 ? TEXT("e") : Out.X < -0.5 ? TEXT("w") : Out.Y > 0.5 ? TEXT("n") : TEXT("s");
				// Retail's own torches flanking this doorway, in its frame (metres; Y from the face to the setup's pivot).
				TArray<FVector, TInlineAllocator<4>> Flanks;
				auto FindFlanks = [&](const FAcEnvCell& Holder)
				{
					for (const FAcScenePlacement& Static : Holder.Statics)
					{
						if (!UAcWallTorchComponent::IsWallTorchSetup(Static.ModelId)) { continue; }
						const FVector Local = RoomTurn.UnrotateVector(Static.AcPos - Room->AcPos);
						const FVector Frame(FVector::DotProduct(Local, Along), FVector::DotProduct(Local, Doorway.Outward) - Doorway.Face, Local.Z);
						if (Frame.Y > -0.1 && Frame.Y < 0.6 && FMath::Abs(Frame.X) > 1.5 && FMath::Abs(Frame.X) < 5.0 && Frame.Z > 0.5 && Frame.Z < 5.0)
						{
							Flanks.Add(Frame);
						}
					}
				};
				FindFlanks(Cell);
				for (const FAcEnvCellPortal& Near : Cell.Portals)
				{
					const FAcEnvCell* Other = Near.OtherCell != 0xFFFF ? FindCell(Near.OtherCell) : nullptr;
					if (Other && Other != Room) { FindFlanks(*Other); }
				}
				const bool bLeftLit = Flanks.ContainsByPredicate([](const FVector& Flank) { return Flank.X > 0.0; });
				const bool bRightLit = Flanks.ContainsByPredicate([](const FVector& Flank) { return Flank.X < 0.0; });
				if (bLeftLit && bRightLit)
				{
					continue;
				}
				// A doorway retail lights on one side takes its pair's twin on the other, mirrored across the doorway: the
				// rule's own pair would stand beside retail's torch at another height and spacing. The kit seats its plate
				// 17.25 cm behind a retail torch's pivot (UAcWallTorchComponent::MountOffset).
				struct FPlacement
				{
					FAcLightSlot Template;
					FVector Doorframe = FVector::ZeroVector;
					FString Id;
				};
				TArray<FPlacement, TInlineAllocator<2>> Placements;
				if (bLeftLit || bRightLit)
				{
					const FVector& Retail = Flanks[0];
					FPlacement Twin{Rule.Slots[0], FVector(-Retail.X, Retail.Y + UAcWallTorchComponent::MountOffset().Y / 100.0, Retail.Z),
						Rule.Slots[0].Id + TEXT("-twin")};
					// Its twin burns twice the offset away: it must not stand the mirror down.
					Twin.Template.CoversCm = FMath::Min(Twin.Template.CoversCm, float(FMath::Abs(Retail.X) * 2.0 * 100.0 * 0.8));
					Placements.Add(MoveTemp(Twin));
				}
				else
				{
					for (const FAcLightSlot& Template : Rule.Slots)
					{
						Placements.Add({Template, Template.Mount.GetLocation() / 100.0, Template.Id});
					}
				}
				for (const FPlacement& Placement : Placements)
				{
					const FAcLightSlot& Template = Placement.Template;
					const FVector& Doorframe = Placement.Doorframe;
					const FVector InRoom = Doorway.Outward * (Doorway.Face + Doorframe.Y) + Along * Doorframe.X + FVector(0, 0, Doorframe.Z);
					FAcLightSlot Slot = Template;
					Slot.Id = Placement.Id + TEXT("-") + Side;
					Slot.Mount = FTransform(FRotator(0.0, AcYawFacing(Out), 0.0), AcBlockToSlot(Cell, Room->AcPos + RoomTurn.RotateVector(InRoom)));
					const double Keep = FMath::Max(double(Template.CoversCm), 100.0);
					if (!HallTorches.ContainsByPredicate([&Slot, Keep](const FVector& Torch) { return FVector::Dist(Torch, Slot.Mount.GetLocation()) < Keep; }) &&
						!Slots.ContainsByPredicate([&Slot](const FAcLightSlot& Placed) { return Placed.Id == Slot.Id; }))
					{
						Slots.Add(MoveTemp(Slot));
					}
				}
			}
		}
	}
	if (Slots.IsEmpty())
	{
		return;
	}
	AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
	Out.Key = Rules.Name + TEXT("/") + Rule.Id;
	Out.Room.Prefab = Rules.Name;
	Out.Room.Name = Rule.Id;
	// Every slot that is neither stood down nor blocked lights, as a hall's torches do. The room behind the face is not in
	// reach: its own torches stand behind the wall.
	Out.Room.Minimum = TNumericLimits<int32>::Max();
	Out.Room.Slots = MoveTemp(Slots);
	Out.bVisibleLightsOnly = Rule.bVisibleLightsOnly;
	AcPortalReach(Cell, Out.Reach);
	Out.LightReach = Out.Reach;
}

static void GenerateMineShaft(const AcDungeonLightRules::FRuleSet& Rules, const AcDungeonLightRules::FRule& Rule,
	const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TArray<AcDungeonLightRules::FRuleRoom>& OutRooms)
{
	if (!Rules.ShaftBays) { return; }
	using AcMineShaft::EPart;
	const EPart Part = AcMineShaft::Measure(*Rules.ShaftBays, Cell, FindCell);
	if (Part == EPart::None) { return; }
	// The four-metre upper storey can end in a blind roof or one or two
	// passages. Keep chains out of the crossing and light its door posts.
	EPart Mount = Part;
	if (Part == EPart::Cap)
	{
		int32 Doors = 0;
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (AcMineShaft::IsDoor(Portal)) { ++Doors; }
		}
		if (Doors > 0) { Mount = Doors == 1 ? EPart::Lip : EPart::Foot; }
	}
	TArray<FAcLightSlot> Slots = Rule.Slots.FilterByPredicate([Mount](const FAcLightSlot& Slot)
	{
		if (Mount == EPart::Foot) { return Slot.Id.StartsWith(TEXT("foot-")); }
		if (Mount == EPart::Wall) { return Slot.Id == TEXT("corner"); }
		return Slot.Id == (Mount == EPart::Lip ? TEXT("lip") : TEXT("cap"));
	});
	if (Slots.IsEmpty()) { return; }
	const int32 Minimum = FMath::Min(Rule.Minimum, Slots.Num());
	if (Part == EPart::Cap)
	{
		const double Height = AcDungeonFeatures::Extract(Cell).Bounds.Max.Z;
		if (Mount == EPart::Cap)
		{
			Slots[0].Mount.AddToTranslation(FVector::UpVector * (Height * 100.));
		}
		// The four retail timber corners can block both jambs or the hoist.
		// Offer a clear wall seat without raising the lighting target.
		if (Height > .01)
		{
			if (const FAcLightSlot* Reserve = Rule.Slots.FindByPredicate([](const FAcLightSlot& Slot)
				{ return Slot.Id == TEXT("cap-wall"); }))
			{
				Slots.Add(*Reserve);
			}
		}
	}
	if (Part == EPart::Wall)
	{
		const TOptional<AcMineShaft::FCornerHoist> Hoist = AcMineShaft::CornerHoist(*Rules.ShaftBays, Cell, FindCell);
		if (!Hoist) { return; }
		Slots[0].Mount *= Hoist->LanternSeat();
	}
	AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
	Out.Key = Rules.Name + TEXT("/") + Rule.Id;
	Out.Room.Prefab = Rules.Name;
	Out.Room.Name = Rule.Id;
	Out.Room.Minimum = Minimum;
	Out.Room.Slots = MoveTemp(Slots);
	Out.bVisibleLightsOnly = Rule.bVisibleLightsOnly;
	AcPortalReach(Cell, Out.Reach);
}

static void GenerateMineShoring(const AcDungeonLightRules::FRuleSet& Rules, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TArray<AcDungeonLightRules::FRuleRoom>& OutRooms,
	AcDarkChamber::FChamberSurvey* ChamberSurvey)
{
	if (Cell.ShapeKey != 0x01E70002 && Cell.ShapeKey != 0x01E70001 &&
		(!Cell.Surfaces.Contains(0x0800013Au) || !AcDarkChamber::IsBankedRoomCandidate(Cell))) { return; }
	AcDarkChamber::FChamberSurvey Local;
	AcDarkChamber::FTile Tile;
	if (!(ChamberSurvey ? *ChamberSurvey : Local).MeasureBankedRoom(Cell, FindCell, Tile) ||
		Tile.Gallery != AcDarkChamber::EGallery::MineRock) { return; }
	const AcMineShoring::FRun Run = AcMineShoring::FindRun(Cell);
	const TArray<AcMineShoring::FCutSide> Cut = AcMineShoring::CutSides(Cell, FindCell);
	const TOptional<FTransform> Descent = AcMineShoring::DescentLantern(Cell);
	if (!Descent && Cut.IsEmpty() && Run.Normal.IsZero() && Run.Opening.IsZero() && !Run.CanHangCornerLantern()) { return; }
	// The overhead bracket and the fallen cage can share a bank cell.
	// Both defer to the gallery's retail lighting and prop checks.
	for (const AcDungeonLightRules::FRule& Rule : Rules.Rules)
	{
		const FAcLightSlot* Bracket = Rule.Room.Slots.FindByPredicate([](const FAcLightSlot& Slot)
		{
			return Slot.Kind == EAcLightSlotKind::MineBracketLantern;
		});
		if (!Bracket) { continue; }
		AcDungeonLightRules::FRuleRoom& Out = OutRooms.AddDefaulted_GetRef();
		Out.Room.Prefab = Rules.Name;
		Out.Room.Name = TEXT("mine-shoring");
		Out.Key = Rules.Name + TEXT("/") + Out.Room.Name;
		if (Descent)
		{
			FAcLightSlot& Lamp = Out.Room.Slots.Add_GetRef(*Bracket);
			Lamp.Id = TEXT("cut-bracket");
			Lamp.Mount = *Descent;
		}
		else if (!Run.Opening.IsZero())
		{
			FAcLightSlot& Lamp = Out.Room.Slots.Add_GetRef(*Bracket);
			Lamp.Id = TEXT("bank-door");
			Lamp.Mount = Run.DoorLantern();
		}
		else if (Run.CanHangCornerLantern())
		{
			FAcLightSlot& Lamp = Out.Room.Slots.Add_GetRef(*Bracket);
			Lamp.Id = TEXT("bank-header");
			Lamp.Mount = Run.CornerLantern();
		}
		if (!Cut.IsEmpty() || !Run.Normal.IsZero())
		{
			FAcLightSlot& Lamp = Out.Room.Slots.Add_GetRef(*Bracket);
			Lamp.Id = Cut.IsEmpty() ? TEXT("bank-lantern") : TEXT("cut-lantern");
			Lamp.Kind = EAcLightSlotKind::MineBankLantern;
			Lamp.Clearance = FBox(FVector(-24., -24., -61.), FVector(24., 24., 10.));
			Lamp.Mount = Cut.IsEmpty() ? Run.Lantern() : Cut[0].FallenLantern();
		}
		Out.Room.Minimum = Out.Room.Slots.Num();
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (FindCell(Portal.OtherCell)) { Out.Reach.AddUnique(Portal.OtherCell); }
		}
		return;
	}
}

void AcDungeonLightRules::Generate(const FRuleSet& Rules, const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TFunctionRef<bool(const FAcEnvCell&)> IsLit, TArray<FRuleRoom>& OutRooms, AcDarkChamber::FChamberSurvey* ChamberSurvey)
{
	const int32 FirstRoom = OutRooms.Num();
	if (Rules.Name == TEXT("Mines")) { GenerateMineShoring(Rules, Cell, FindCell, OutRooms, ChamberSurvey); }
	for (const FRule& Rule : Rules.Rules)
	{
		switch (Rule.Selector)
		{
		case ESelector::StoneTimberHall: AcGenerateHall(Rules.Name, Rule, Cell, FindCell, IsLit, OutRooms); break;
		case ESelector::NarrowPassage: AcGenerateNarrowPassage(Rules.Name, Rule, Cell, FindCell, OutRooms); break;
		case ESelector::SmallEarthChamber:
		case ESelector::VaultedEarthChamber:
		case ESelector::DarkEarthChamber: AcGenerateEarthChamber(Rules.Name, Rule, Cell, FindCell, OutRooms, ChamberSurvey); break;
		case ESelector::StoneTimberCornerPassage: AcGenerateCornerPassage(Rules.Name, Rule, Cell, FindCell, OutRooms); break;
		case ESelector::StoneTimberRoom: AcGenerateRoom(Rules.Name, Rule, Cell, FindCell, OutRooms); break;
		case ESelector::MineShaft: GenerateMineShaft(Rules, Rule, Cell, FindCell, OutRooms); break;
		case ESelector::StoneTimberRoomDoorways: AcGenerateHallDoorways(Rules, Rule, Cell, FindCell, OutRooms); break;
		// A finish room is the slot table's to place (FinishRooms).
		case ESelector::FinishRoom: break;
		}
	}
	for (int32 Index = FirstRoom; Index < OutRooms.Num(); ++Index)
	{
		OutRooms[Index].Room.bRetailLightsFirst = Rules.bRetailLightsFirst;
	}
}
