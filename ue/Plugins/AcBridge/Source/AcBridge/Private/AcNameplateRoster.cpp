#include "AcNameplateRoster.h"

#include "Containers/StringConv.h"
#include "Math/UnrealMathUtility.h"

EAcNameplateRelation AcNameplateRoster::RelationFromFlags(uint32 Flags)
{
	if ((Flags & AC_NAMEPLATE_RELATION_VALID) == 0u)
	{
		return EAcNameplateRelation::Unknown;
	}
	if ((Flags & AC_NAMEPLATE_ATTACKABLE) != 0u)
	{
		return EAcNameplateRelation::Hostile;
	}
	return (Flags & AC_NAMEPLATE_PLAYER) != 0u ? EAcNameplateRelation::Player : EAcNameplateRelation::Npc;
}

void AcNameplateRoster::CopyFrame(const AcNameplateFrame& Source, FAcNameplateRoster& Out)
{
	if ((Source.flags & AC_NAMEPLATE_FRAME_VALID) == 0u)
	{
		Out = FAcNameplateRoster();
		return;
	}
	Out.bValid = true;
	Out.bTruncated = (Source.flags & AC_NAMEPLATE_FRAME_TRUNCATED) != 0u;
	Out.CandidateCount = static_cast<int32>(FMath::Min<uint32>(Source.candidate_count, MAX_int32));
	Out.MaxRangeMeters = Source.max_range;
	const uint32 Count = FMath::Min(Source.count, AC_NAMEPLATE_MAX_ENTRIES);
	Out.Entries.SetNum(static_cast<int32>(Count));
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcNameplateEntry& Entry = Source.entries[Index];
		FAcNameplate& Plate = Out.Entries[static_cast<int32>(Index)];
		Plate.ObjectIid = Entry.object_id;
		Plate.DistanceMeters = Entry.distance;
		Plate.Relation = RelationFromFlags(Entry.flags);
		Plate.bPlayer = (Entry.flags & AC_NAMEPLATE_RELATION_VALID) != 0u && (Entry.flags & AC_NAMEPLATE_PLAYER) != 0u;
		Plate.Name.Reset();
		if ((Entry.flags & AC_NAMEPLATE_NAME_VALID) != 0u)
		{
			int32 NameBytes = 0;
			while (NameBytes < static_cast<int32>(AC_NAMEPLATE_NAME_MAX) && Entry.name[NameBytes] != '\0')
			{
				++NameBytes;
			}
			const FUTF8ToTCHAR ConvertedName(Entry.name, NameBytes);
			Plate.Name = FString(ConvertedName.Length(), ConvertedName.Get());
		}
	}
}
