#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h" // the IPC contract (shared/include)
THIRD_PARTY_INCLUDES_END

/** The client's own relation for one nameplate (protocol v128, #2340). */
enum class EAcNameplateRelation : uint8
{
	/** The bridge could not read the relation this frame (no AC_NAMEPLATE_RELATION_VALID). */
	Unknown,
	/** ClientCombatSystem::ObjectIsAttackable (a PK player included). */
	Hostile,
	/** A player that is not attackable. */
	Player,
	/** A creature that is neither. */
	Npc,
};

/** One roster entry, nearest first. Fellows are not marked here: the social snapshot has them. */
struct FAcNameplate
{
	uint32 ObjectIid = 0;
	/** Empty when the bridge could not read the name. */
	FString Name;
	/** Meters from the player, 3D, in client player space. */
	float DistanceMeters = 0.0f;
	EAcNameplateRelation Relation = EAcNameplateRelation::Unknown;
	/** A player (AC_NAMEPLATE_PLAYER), attackable or not (#2345 S2: only debuffs are estimated on players). */
	bool bPlayer = false;
};

/**
 * The v128 nameplate roster: the radar-showable creatures the client keeps loaded nearest the
 * player, out to MaxRangeMeters (past the radar's 75 m). Not a Blueprint surface; the nameplate
 * domain reads it from UAcUiModel::GetNameplates.
 */
struct FAcNameplateRoster
{
	/** False out of world or before the first roster; presentation hides. */
	bool bValid = false;
	/** More creatures were in range than the bridge publishes (AC_NAMEPLATE_MAX_ENTRIES). */
	bool bTruncated = false;
	int32 CandidateCount = 0;
	float MaxRangeMeters = 0.0f;
	TArray<FAcNameplate> Entries;
};

namespace AcNameplateRoster
{
	/** The reader classification of one entry's AcNameplateEntryFlags. */
	EAcNameplateRelation RelationFromFlags(uint32 Flags);

	/** Copy a published roster (already seqlock-validated) into UE types, bounded by its count. */
	void CopyFrame(const AcNameplateFrame& Source, FAcNameplateRoster& Out);
}
