#include "AcNativeFellowshipChat.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

static AcCore::FFellowshipMember MakeFellow(uint32 CharacterId, const char* Name)
{
	AcCore::FFellowshipMember Member;
	Member.CharacterId = CharacterId;
	Member.Name = Name;
	return Member;
}

static AcCore::FFellowshipFullUpdate MakeFellowship(uint32 LeaderId, std::vector<AcCore::FFellowshipMember> Members)
{
	AcCore::FFellowshipFullUpdate Fellowship;
	Fellowship.Name = "Testers";
	Fellowship.LeaderId = LeaderId;
	Fellowship.Members = MoveTemp(Members);
	return Fellowship;
}

// The events as the session sees them: the world state has already taken their names and members.
static AcCore::FSocialEvent MakeFullUpdate()
{
	AcCore::FSocialEvent Event;
	Event.Envelope.EventType = AcCore::FellowshipFullUpdateEventType;
	Event.Payload = AcCore::FFellowshipFullUpdate{};
	return Event;
}

static AcCore::FSocialEvent MakeFellowUpdate(uint32 CharacterId)
{
	AcCore::FSocialEvent Event;
	Event.Envelope.EventType = AcCore::FellowshipUpdateFellowEventType;
	Event.Payload = AcCore::FFellowshipMemberUpdate{MakeFellow(CharacterId, ""), 1};
	return Event;
}

static AcCore::FSocialEvent MakeNotice(uint32 EventType, uint32 CharacterId)
{
	AcCore::FSocialEvent Event;
	Event.Envelope.EventType = EventType;
	Event.Payload = AcCore::FFellowshipCharacterNotice{CharacterId};
	return Event;
}

static AcCore::FSocialEvent MakeDisband()
{
	AcCore::FSocialEvent Event;
	Event.Envelope.EventType = AcCore::FellowshipDisbandEventType;
	return Event;
}

static FString JoinLines(const TArray<FString>& Lines)
{
	return FString::Join(Lines, TEXT("|"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeFellowshipChatTest,
	"Mattekar.NativeCore.Social.FellowshipChatLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeFellowshipChatTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 Leader = 0x50000102u;
	constexpr uint32 Member = 0x50000103u;
	constexpr uint32 Third = 0x50000104u;
	const AcCore::FFellowshipFullUpdate Alone = MakeFellowship(Leader, {MakeFellow(Leader, "+Kadaruna")});
	const AcCore::FFellowshipFullUpdate Pair = MakeFellowship(Leader,
		{MakeFellow(Leader, "+Kadaruna"), MakeFellow(Member, "Garomelug")});
	const AcCore::FFellowshipFullUpdate Three = MakeFellowship(Leader,
		{MakeFellow(Leader, "+Kadaruna"), MakeFellow(Member, "Garomelug"), MakeFellow(Third, "Natepive")});

	// The leader's client: create, a fellow joins (and its stats repeat), the leader dismisses one, another quits, disband.
	{
		FAcNativeFellowshipChat Chat;
		TestEqual(TEXT("Leader creates"), JoinLines(Chat.Observe(MakeFullUpdate(), &Alone, Leader)),
			FString(TEXT("You have created the Fellowship of Testers.")));
		TestEqual(TEXT("A new fellow is announced"), JoinLines(Chat.Observe(MakeFellowUpdate(Member), &Pair, Leader)),
			FString(TEXT("Garomelug is now a member of your Fellowship.")));
		TestEqual(TEXT("A fellow's repeat update says nothing"),
			JoinLines(Chat.Observe(MakeFellowUpdate(Member), &Pair, Leader)), FString());
		TestEqual(TEXT("A full update of the same fellowship says nothing"),
			JoinLines(Chat.Observe(MakeFullUpdate(), &Three, Leader)), FString());
		TestEqual(TEXT("The leader dismisses"),
			JoinLines(Chat.Observe(MakeNotice(AcCore::FellowshipDismissEventType, Member), &Three, Leader)),
			FString(TEXT("You dismiss Garomelug from your Fellowship.")));
		TestEqual(TEXT("A fellow quits"),
			JoinLines(Chat.Observe(MakeNotice(AcCore::FellowshipQuitEventType, Third), &Alone, Leader)),
			FString(TEXT("Natepive has left your Fellowship.")));
		TestEqual(TEXT("A quit for someone not in it says nothing"),
			JoinLines(Chat.Observe(MakeNotice(AcCore::FellowshipQuitEventType, Third), &Alone, Leader)), FString());
		TestEqual(TEXT("The leader disbands"), JoinLines(Chat.Observe(MakeDisband(), nullptr, Leader)),
			FString(TEXT("You have disbanded your Fellowship.")));
		TestEqual(TEXT("Out of a fellowship, a disband says nothing"),
			JoinLines(Chat.Observe(MakeDisband(), nullptr, Leader)), FString());
	}

	// A member's client: recruited (the leader's update follows), another member dismissed, then the member is
	// dismissed; recruited again, quits; again, disbanded.
	{
		FAcNativeFellowshipChat Chat;
		TestEqual(TEXT("Recruited"), JoinLines(Chat.Observe(MakeFullUpdate(), &Three, Member)),
			FString(TEXT("You have been recruited into the Testers fellowship, a fellowship led by +Kadaruna.")));
		TestEqual(TEXT("A known fellow's update after the recruit says nothing"),
			JoinLines(Chat.Observe(MakeFellowUpdate(Leader), &Three, Member)), FString());
		TestEqual(TEXT("Another member dismissed"),
			JoinLines(Chat.Observe(MakeNotice(AcCore::FellowshipDismissEventType, Third), &Pair, Member)),
			FString(TEXT("Natepive has been dismissed from the Fellowship.")));
		TestEqual(TEXT("Dismissed"),
			JoinLines(Chat.Observe(MakeNotice(AcCore::FellowshipDismissEventType, Member), nullptr, Member)),
			FString(TEXT("+Kadaruna has dismissed you from the Fellowship.")));
		Chat.Observe(MakeFullUpdate(), &Three, Member);
		TestEqual(TEXT("Quit"),
			JoinLines(Chat.Observe(MakeNotice(AcCore::FellowshipQuitEventType, Member), nullptr, Member)),
			FString(TEXT("You are no longer a member of the Testers Fellowship.")));
		Chat.Observe(MakeFullUpdate(), &Three, Member);
		TestEqual(TEXT("Disbanded by the leader"), JoinLines(Chat.Observe(MakeDisband(), nullptr, Member)),
			FString(TEXT("+Kadaruna has disbanded your Fellowship.")));
	}
	return true;
}

#endif
