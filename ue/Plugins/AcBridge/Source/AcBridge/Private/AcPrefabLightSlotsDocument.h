#pragma once

#include "AcPrefabLightSlots.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"

// The editable form of the prefab light slot table (#2928): what the in-PIE slot editor changes
// and saves. It holds the file's fields as written, so a save keeps every optional field the
// author set, and Write emits the one canonical layout (a slot per line), so a saved edit
// diffs as the slots it changed. FAcPrefabLightTable loads the written text, so the editor's
// live preview and the saved file are the same table.

struct FAcLightSlotEntry
{
	FString Id;
	FString Kind;
	int32 Priority = 0;
	FVector Location = FVector::ZeroVector;
	double Yaw = 0.0;
	/** "0x020001BD"-style setup id for a fixture, empty for a wall torch. */
	FString Setup;
	bool bHasClearance = false;
	FVector ClearanceMin = FVector::ZeroVector;
	FVector ClearanceMax = FVector::ZeroVector;
	bool bHasCovers = false;
	double CoversCm = 0.0;
	bool bRequired = false;
	bool bGloomy = false;
	bool bRock = false;
	bool bBroadChandelier = false;
	/** A fixture's chain as written ("medium", "long", "extra-long"); empty for none, which is short. */
	FString Chain;
	/** A wall lantern's ironwork as written ("bracket", "chain", "ceiling_chain"); empty for none. */
	FString Fixing;
	bool bWarm = false;
};

struct FAcLightRoomEntry
{
	FString Name;
	/** EnvCell shape keys as written ("0x034E0004"): a building room. */
	TArray<FString> Cells;
	/** Or a dungeon room's shape and finish per cell (#3356), the first its anchor. */
	TArray<FAcLightRoomFinishCell> FinishCells;
	/** Dungeon rooms only; unset values inherit. */
	FAcRoomExposure Exposure;
	int32 Minimum = 0;
	/** Negative when the room names none. */
	int32 GloomyMinimum = -1;
	TArray<FAcLightSlotEntry> Slots;
};

struct FAcLightPrefabEntry
{
	FString Name;
	FString Exterior;
	/** Written by tools/lighting's interior light pass (#3091), which may rewrite it; an edit adopts it. */
	bool bGenerated = false;
	TArray<FAcLightRoomEntry> Rooms;
};

struct FAcPrefabLightSlotsDocument
{
	FString About;
	TArray<FAcLightPrefabEntry> Prefabs;

	bool Parse(const FString& Json, FString& OutError);
	/** The canonical text: two-space indent, one slot per line, numbers rounded to 0.1. */
	FString Write() const;
	/** Clear the generated mark of every prefab that differs from Before: an edit makes it hand-authored,
	 *  so the generator no longer rewrites it. */
	void AdoptEditedPrefabs(const FAcPrefabLightSlotsDocument& Before);

	/** The room listing ShapeKey, or null; OutPrefab is its prefab. */
	FAcLightRoomEntry* FindRoomForShape(uint32 ShapeKey, FAcLightPrefabEntry** OutPrefab = nullptr);
	/** The room PrefabName/RoomName, or null; OutPrefab is its prefab. */
	FAcLightRoomEntry* FindRoom(const FString& PrefabName, const FString& RoomName, FAcLightPrefabEntry** OutPrefab = nullptr);
	/** The prefab with this name, added (with no rooms) when absent. */
	FAcLightPrefabEntry& FindOrAddPrefab(const FString& Name);
	/** A slot id unused in Room, built from Stem ("torch", "torch-2", ...). */
	static FString UniqueSlotId(const FAcLightRoomEntry& Room, const FString& Stem);

	/** The "0x034E0004" form of a shape key. */
	static FString ShapeText(uint32 ShapeKey);
};
