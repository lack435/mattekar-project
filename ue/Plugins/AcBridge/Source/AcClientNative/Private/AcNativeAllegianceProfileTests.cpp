#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAllegianceProfileTest,
	"Mattekar.NativeCore.Gameplay.AllegianceProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeAllegianceProfileTest>
{
	static bool Run(FAcNativeAllegianceProfileTest& Test, const FString& Parameters);
};

bool FAcNativeAllegianceProfileTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeAllegianceProfileTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeAllegianceProfileTest>::Run(FAcNativeAllegianceProfileTest& Test, const FString& Parameters)
{
	constexpr uint32 Player = 0x50000010u;
	constexpr uint32 Subject = 0x50000020u;
	constexpr uint32 Patron = 0x50000021u;
	constexpr uint32 Vassal = 0x50000022u;
	FString Password;
	TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
		*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
		TEXT("fixture"), Password, FString());
	Worker->PlayerId = Player;

	FAcNativeSocialCommand Command;
	Test.TestTrue(TEXT("info command uses the shared typed route"),
		AcParseNativeSocialCommand(TEXT("/all info \"One Name\""), Command));
	Test.TestTrue(TEXT("info command preserves the joined name"),
		Command.Action.Type == AcCore::ESocialActionType::QueryAllegianceMember && Command.Action.Text == "One Name");

	AcCore::FInboundMessage Message;
	Message.ObjectId = Player;
	Message.Payload = AcCore::FPlayerDescription{};
	Worker->ObserveSocial(Message);
	Test.TestTrue(TEXT("initial player description requests a profile with no panel open"), Worker->bAllegianceRefreshQueued);
	Worker->bAllegianceRefreshQueued = false;
	AcCore::FQualityDelta Relationship;
	Relationship.Type = AcCore::EQualityDeltaType::PublicInstanceId;
	Relationship.Key = 25;
	Relationship.ObjectId = Vassal;
	Message.Payload = Relationship;
	Worker->ObserveSocial(Message);
	Test.TestFalse(TEXT("a different character's relationship does not request a profile"), Worker->bAllegianceRefreshQueued);
	Relationship.ObjectId = Player;
	Message.Payload = Relationship;
	Worker->ObserveSocial(Message);
	Test.TestTrue(TEXT("a local patron change requests a fresh profile"), Worker->bAllegianceRefreshQueued);

	AcCore::FAllegianceInfoResponse Info;
	Info.CharacterId = Subject;
	const auto AddNode = [&Info](uint32 Id, uint32 ParentId, const char* Name, uint32 Flags = 0)
	{
		AcCore::FAllegianceNode& Node = Info.Profile.Nodes.emplace_back();
		Node.CharacterId = Id;
		Node.ParentId = ParentId;
		Node.Flags = Flags;
		Node.Name = Name;
	};
	AddNode(Patron, 0, "Patron");
	AddNode(Subject, Patron, "Subject", 1);
	AddNode(Vassal, Subject, "Child");
	AddNode(0x50000023u, Vassal, "Grandchild");

	AcCore::FSocialEvent Event;
	Event.Envelope.EventType = AcCore::AllegianceInfoResponseEventType;
	Event.Envelope.ObjectId = Vassal;
	Event.Payload = Info;
	Message.Payload = Event;
	Worker->ObserveSocial(Message);
	Test.TestTrue(TEXT("an info reply for another player is ignored"), Worker->UiEvents.IsEmpty());
	Event.Envelope.ObjectId = Player;
	Message.Payload = Event;
	Worker->ObserveSocial(Message);

	TArray<FString> Messages;
	for (const FAcNativeUiEvent& Notice : Worker->UiEvents)
	{
		if (const auto* Chat = std::get_if<FAcNativeGameplayText>(&Notice.Payload))
		{
			Messages.Add(Chat->Text);
		}
	}
	const TArray<FString> Expected({
		TEXT("Note: An asterisk (*) indicates that the character is currently online."),
		TEXT("Allegiance information for Subject *:"), TEXT("   Patron: Patron"),
		TEXT("   Vassals: "), TEXT("      Child")});
	Test.TestTrue(TEXT("info reports the subject, patron and one level of vassals in chat"), Messages == Expected);
	Test.TestFalse(TEXT("query data does not establish the local allegiance"), Worker->WorldState.GetAllegiance().has_value());
	return true;
}

#endif
