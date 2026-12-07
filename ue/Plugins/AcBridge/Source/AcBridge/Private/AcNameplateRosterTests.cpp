#include "AcBridgeReader.h"
#include "AcNameplateRoster.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcUiModelTestAccess.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

static void AcFillNameplateEntry(AcNameplateEntry& Entry, uint32 Iid, uint32 Flags, float Distance, const char* Name)
{
	FMemory::Memzero(Entry);
	Entry.object_id = Iid;
	Entry.flags = Flags;
	Entry.distance = Distance;
	FCStringAnsi::Strncpy(Entry.name, Name, AC_NAMEPLATE_NAME_MAX);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBridgeReaderNameplatePairingTest,
	"Mattekar.Bridge.Reader.NameplateRosterPairsWithFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBridgeReaderNameplatePairingTest::RunTest(const FString&)
{
	// The world buffer is ~6.5 MB; keep it on the heap. Only its header matters here.
	TUniquePtr<AcBridgeFrame> Buffer = MakeUnique<AcBridgeFrame>();
	Buffer->header.seq = 40;
	Buffer->header.frame_index = 9001;
	AcNameplateFrame Source{};
	Source.frame_index = 9001;
	Source.count = 2;
	Source.flags = AC_NAMEPLATE_FRAME_VALID;
	Source.candidate_count = 2;
	Source.max_range = AC_NAMEPLATE_MAX_RANGE_METERS;
	AcFillNameplateEntry(Source.entries[0], 0x80000206u,
		AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE | AC_NAMEPLATE_NAME_VALID, 5.0f, "Drudge Skulker");
	AcFillNameplateEntry(Source.entries[1], 0x80001653u,
		AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_NAME_VALID, 7.0f, "Alcott");
	AcFillNameplateEntry(Source.entries[2], 0xDEADBEEFu, 0u, 1.0f, "past the count");

	AcNameplateFrame Out{};
	FMemory::Memset(&Out.entries[2], 0xAB, sizeof(AcNameplateEntry));
	TestTrue(TEXT("A roster naming the read frame copies"),
		FAcBridgeReader::CopyPublishedNameplates(*Buffer, Source, 9001u, Out));
	TestEqual(TEXT("Count arrives"), Out.count, 2u);
	TestEqual(TEXT("Entries copy to the count"),
		FMemory::Memcmp(Out.entries, Source.entries, 2 * sizeof(AcNameplateEntry)), 0);
	TestTrue(TEXT("Entries past the count are not copied"), Out.entries[2].object_id != 0xDEADBEEFu);

	TestFalse(TEXT("A roster from another frame is torn"),
		FAcBridgeReader::CopyPublishedNameplates(*Buffer, Source, 9000u, Out));
	Source.frame_index = 9000;
	TestFalse(TEXT("A roster that disagrees with its buffer is torn"),
		FAcBridgeReader::CopyPublishedNameplates(*Buffer, Source, 9001u, Out));
	Source.frame_index = 9001;
	Source.count = AC_NAMEPLATE_MAX_ENTRIES + 1u;
	TestFalse(TEXT("An impossible count is refused"),
		FAcBridgeReader::CopyPublishedNameplates(*Buffer, Source, 9001u, Out));
	Source.count = 2;
	Buffer->header.seq = 41;
	TestFalse(TEXT("A buffer mid-write is refused"),
		FAcBridgeReader::CopyPublishedNameplates(*Buffer, Source, 9001u, Out));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateRosterCopyTest,
	"Mattekar.UI.Nameplates.RosterCopiesRelationAndName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateRosterCopyTest::RunTest(const FString&)
{
	using namespace AcNameplateRoster;
	TestTrue(TEXT("Attackable is hostile"),
		RelationFromFlags(AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE) == EAcNameplateRelation::Hostile);
	TestTrue(TEXT("An attackable (PK) player is hostile"),
		RelationFromFlags(AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE | AC_NAMEPLATE_PLAYER) == EAcNameplateRelation::Hostile);
	TestTrue(TEXT("A player that is not attackable is a player"),
		RelationFromFlags(AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_PLAYER) == EAcNameplateRelation::Player);
	TestTrue(TEXT("Neither is an NPC"), RelationFromFlags(AC_NAMEPLATE_RELATION_VALID) == EAcNameplateRelation::Npc);
	TestTrue(TEXT("No relation read is unknown"),
		RelationFromFlags(AC_NAMEPLATE_ATTACKABLE) == EAcNameplateRelation::Unknown);

	AcNameplateFrame Source{};
	Source.frame_index = 7;
	Source.count = 3;
	Source.flags = AC_NAMEPLATE_FRAME_VALID | AC_NAMEPLATE_FRAME_TRUNCATED;
	Source.candidate_count = 80;
	Source.max_range = 150.0f;
	AcFillNameplateEntry(Source.entries[0], 0x80000206u,
		AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE | AC_NAMEPLATE_NAME_VALID, 5.0f, "Drudge Skulker");
	AcFillNameplateEntry(Source.entries[1], 0x50000002u,
		AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_PLAYER | AC_NAMEPLATE_NAME_VALID, 98.5f, "+Retwo");
	AcFillNameplateEntry(Source.entries[2], 0x80001653u, 0u, 120.0f, "unread");

	FAcNameplateRoster Roster;
	CopyFrame(Source, Roster);
	TestTrue(TEXT("Valid"), Roster.bValid);
	TestTrue(TEXT("Truncated"), Roster.bTruncated);
	TestEqual(TEXT("Candidate count"), Roster.CandidateCount, 80);
	TestEqual(TEXT("Max range"), Roster.MaxRangeMeters, 150.0f);
	if (!TestEqual(TEXT("Entry count"), Roster.Entries.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("Iid"), Roster.Entries[0].ObjectIid, 0x80000206u);
	TestEqual(TEXT("Name"), Roster.Entries[0].Name, FString(TEXT("Drudge Skulker")));
	TestTrue(TEXT("Hostile"), Roster.Entries[0].Relation == EAcNameplateRelation::Hostile);
	TestTrue(TEXT("Player"), Roster.Entries[1].Relation == EAcNameplateRelation::Player);
	TestEqual(TEXT("Distance past the radar"), Roster.Entries[1].DistanceMeters, 98.5f);
	TestTrue(TEXT("A name without NAME_VALID is empty"), Roster.Entries[2].Name.IsEmpty());
	TestTrue(TEXT("Unread relation"), Roster.Entries[2].Relation == EAcNameplateRelation::Unknown);

	Source.flags = 0u;
	CopyFrame(Source, Roster);
	TestFalse(TEXT("An invalid roster clears"), Roster.bValid);
	TestEqual(TEXT("and has no entries"), Roster.Entries.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiOtherPlayerTest, "Mattekar.UI.Social.OtherPlayerFromRetailRoster",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiOtherPlayerTest::RunTest(const FString&)
{
	constexpr uint32 OtherPlayer = 0x50000002u;
	constexpr uint32 LocalPlayer = 0x50000001u;
	constexpr uint32 Creature = 0x80000206u;
	AcNameplateFrame Frame{};
	Frame.flags = AC_NAMEPLATE_FRAME_VALID;
	Frame.count = 2;
	AcFillNameplateEntry(Frame.entries[0], OtherPlayer,
		AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_PLAYER | AC_NAMEPLATE_ATTACKABLE, 4.0f, "Player");
	AcFillNameplateEntry(Frame.entries[1], Creature,
		AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE, 5.0f, "Creature");
	UAcUiModel* Model = NewObject<UAcUiModel>();
	FAcUiModelTestAccess::ApplyNameplates(*Model, Frame);

	TestTrue(TEXT("Attackable remote player can be a Social target"), Model->IsOtherPlayer(OtherPlayer));
	TestFalse(TEXT("Attackable creature cannot be a Social target"), Model->IsOtherPlayer(Creature));
	TestFalse(TEXT("Local player is absent from the roster"), Model->IsOtherPlayer(LocalPlayer));
	TestFalse(TEXT("No selection cannot be a Social target"), Model->IsOtherPlayer(0u));
	Frame.flags = 0u;
	FAcUiModelTestAccess::ApplyNameplates(*Model, Frame);
	TestFalse(TEXT("An invalid roster cannot retain a Social target"), Model->IsOtherPlayer(OtherPlayer));
	return true;
}

#endif
