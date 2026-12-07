#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcLoginMessages.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

#include <utility>
#include <vector>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeFriendRemovalTest,
	"Mattekar.NativeCore.Gameplay.FriendRemoval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeFriendRemovalTest>
{
	static bool Run(FAcNativeFriendRemovalTest& Test, const FString& Parameters);
};

bool FAcNativeFriendRemovalTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeFriendRemovalTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeFriendRemovalTest>::Run(FAcNativeFriendRemovalTest& Test, const FString& Parameters)
{
	constexpr uint32 Player = 0x50000010u;
	constexpr uint32 FirstFriend = 0x50000020u;
	constexpr uint32 SecondFriend = 0x50000021u;
	FString Password;
	TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
		*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
		TEXT("fixture"), Password, FString());
	Worker->PlayerId = Player;

	const auto Entry = [](uint32 CharacterId, const char* Name) -> AcCore::FFriendData
	{
		AcCore::FFriendData Friend;
		Friend.CharacterId = CharacterId;
		Friend.Name = Name;
		return Friend;
	};
	const auto Publish = [&Worker, Player](uint32 UpdateType, std::vector<AcCore::FFriendData> Friends)
	{
		AcCore::FFriendsUpdate Update;
		Update.Envelope.emplace().ObjectId = Player;
		Update.UpdateType = UpdateType;
		Update.Friends = std::move(Friends);
		AcCore::FInboundMessage Message;
		Message.Payload = std::move(Update);
		Worker->ObserveSocial(Message);
	};

	uint32 Revision = 0;
	FAcNativeSocialSnapshot Snapshot;
	Publish(0, {Entry(FirstFriend, "First Friend"), Entry(SecondFriend, "+Second Friend")});
	Publish(3, {Entry(FirstFriend, "+Different Friend")});
	Publish(3, {Entry(0x50000022u, "+First Friend")});
	Test.TestTrue(TEXT("unrelated removal updates preserve both roster entries"),
		Worker->CopySocial(Revision, Snapshot) && Snapshot.Friends.size() == 2);

	Publish(3, {Entry(FirstFriend, "+First Friend")});
	Test.TestTrue(TEXT("a marked removal clears the matching unmarked login entry"),
		Worker->CopySocial(Revision, Snapshot) && Snapshot.Friends.size() == 1 &&
		Snapshot.Friends.front().CharacterId == SecondFriend);

	Publish(2, {Entry(SecondFriend, "Second Friend")});
	Test.TestTrue(TEXT("an unmarked removal also clears a matching marked entry"),
		Worker->CopySocial(Revision, Snapshot) && Snapshot.Friends.empty());
	return true;
}

#endif
