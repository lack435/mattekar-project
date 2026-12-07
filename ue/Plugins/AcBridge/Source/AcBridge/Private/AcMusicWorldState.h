#pragma once

#include "AcMusicParameters.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"

struct FAcNameplateRoster;
struct FAcUiRadarState;
struct FAcUiVitals;
struct FAcUiActionBarState;

struct FAcMusicWorldState
{
	float Danger = 0.0f;
	EAcMusicCreature Creature = EAcMusicCreature::None;
	EAcMusicCreature Servant = EAcMusicCreature::None;
	int32 Hostiles = 0;
};

// Weenie class id -> AC CreatureType, generated from the ACE world database by
// tools/music/build_creature_types.py. The client never receives CreatureType for an
// unappraised creature, and display names often omit the species.
class FAcMusicCreatureTable final
{
public:
	bool LoadShipped(FString& OutError);
	// INDEX_NONE when the class id is unknown, for example custom server content.
	int32 FindCreatureType(uint32 WeenieClassId) const;

private:
	TMap<uint32, int32> CreatureTypes;
};

// The music family of an AC CreatureType, or None when the type has no motif family of its own.
EAcMusicCreature MusicFamilyForCreatureType(int32 CreatureType);
// Hostile on radar but with no music of its own (objects, harmless critters, NPC-only types).
bool IsSilentCreatureType(int32 CreatureType);
// AC's Human CreatureType: hostile ones play the Outlaw cue, most of the type's weenies are NPCs.
inline constexpr int32 AcMusicHumanCreatureType = 31;

// Whether any CreatureType of this family serves a leader, so its accent can sound under a cue.
bool CanAcMusicCreatureServe(EAcMusicCreature Family);

// The weenie class id when known, then the display name as the fallback.
EAcMusicCreature ResolveAcMusicCreature(const FAcMusicCreatureTable& Creatures, uint32 WeenieClassId, const FString& Name);

// The domain's presentation smoothing, shared with the offline audition so both hear
// the same response: danger rises promptly and settles slowly; town activity eases.
float SmoothAcMusicDanger(float Current, float Target, float DeltaSeconds);
float SmoothAcMusicTownActivity(float Current, float Target, float DeltaSeconds);

// Presentation heuristic over the radar, not an aggro or combat authority. A contact is a
// threat by the client's attackable relation when Nameplates carries it, else by its warm
// pip colour. FindWeenieClassId returns 0 when a radar contact's class id is not published.
// Previous is the last resolved state: the leading and servant families hold until clearly
// outranked.
FAcMusicWorldState ResolveAcMusicWorldState(const FAcUiRadarState& Radar,
	const FAcNameplateRoster& Nameplates, const FAcUiVitals& Vitals, const FAcUiActionBarState& ActionBar,
	const FAcMusicCreatureTable& Creatures, TFunctionRef<uint32(int64 ObjectIid)> FindWeenieClassId,
	const FAcMusicWorldState& Previous);

// Being attacked raises tension even at high health, then fades over about eight seconds. An
// attack shows as a drop in health, or as bAttacked: the bridge's combat record of an attack on the
// character since the last sample, landed or evaded (an evading character loses no health, yet
// is fighting all the same).
float UpdateAcMusicDamageDanger(float Current, int32 PreviousHealth, int32 Health, bool bAttacked, float DeltaSeconds);
