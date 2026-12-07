#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeSessionWorker.h"
#include "AcNativeTitles.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTitleFlowTest,
	"Mattekar.NativeCore.Gameplay.Titles.NativeSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeTitleFlowTest>
{
	static bool Run(FAcNativeTitleFlowTest& Test, const FString& Parameters);
};

bool FAcNativeTitleFlowTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeTitleFlowTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeTitleFlowTest>::Run(FAcNativeTitleFlowTest& Test, const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234u;
	FString Password;
	FAcNativeSessionWorker Worker(*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM),
		TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
	Worker.PlayerId = Player;
	Worker.Publish(EAcNativeSessionPhase::Entering);
	const auto Receive = [&Worker](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	};
	Receive({0xF746u, Player});
	Receive({0xF7B0u, Player, 1u, AcCore::CharacterTitleTableEventType, 1u, 11u, 2u, 11u, 14u});

	uint32 Revision = 0;
	FAcNativeTitleSnapshot Snapshot;
	Test.TestFalse(TEXT("Entering cannot expose the title table"), Worker.CopyTitles(Revision, Snapshot));
	Worker.Publish(EAcNativeSessionPhase::InWorld);
	if (!Test.TestTrue(TEXT("The server table publishes on world entry"), Worker.CopyTitles(Revision, Snapshot)))
	{
		return false;
	}
	Test.TestEqual(TEXT("Character identity"), Snapshot.PlayerId, Player);
	Test.TestEqual(TEXT("Initial displayed title"), Snapshot.DisplayTitleId, 11u);
	Test.TestTrue(TEXT("The initial list contains both earned titles"), Snapshot.TitleIds == TArray<uint32>({11u, 14u}));
	const uint32 InitialRevision = Revision;
	Receive({0xF7B0u, Player, 2u, AcCore::AddOrSetCharacterTitleEventType, 15u, 0u});
	Test.TestTrue(TEXT("An earned title publishes without reopening the page"), Worker.CopyTitles(Revision, Snapshot));
	Test.TestTrue(TEXT("The new title is first"), Snapshot.TitleIds == TArray<uint32>({15u, 11u, 14u}));
	Test.TestEqual(TEXT("An earned-only update keeps the displayed title"), Snapshot.DisplayTitleId, 11u);
	Receive({0xF7B0u, Player + 1u, 3u, AcCore::AddOrSetCharacterTitleEventType, 16u, 1u});
	Test.TestFalse(TEXT("A different player's event cannot publish"), Worker.CopyTitles(Revision, Snapshot));

	Test.TestFalse(TEXT("A stale request cannot select"), Worker.RequestTitle(Player, InitialRevision, 14u));
	Test.TestFalse(TEXT("An unearned title cannot be selected"), Worker.RequestTitle(Player, Revision, 16u));
	Test.TestFalse(TEXT("The current title cannot be selected again"), Worker.RequestTitle(Player, Revision, 11u));
	Test.TestTrue(TEXT("An earned title enters the action queue"), Worker.RequestTitle(Player, Revision, 14u));
	Test.TestFalse(TEXT("Only one title selection can queue"), Worker.RequestTitle(Player, Revision, 15u));
	Test.TestFalse(TEXT("A local request cannot publish a display change"), Worker.CopyTitles(Revision, Snapshot));

	Receive({0xF7B0u, Player, 4u, AcCore::AddOrSetCharacterTitleEventType, 14u, 1u});
	Test.TestTrue(TEXT("The server response publishes the display change"), Worker.CopyTitles(Revision, Snapshot));
	Test.TestEqual(TEXT("The display follows the server"), Snapshot.DisplayTitleId, 14u);
	Test.TestTrue(TEXT("Selecting an earned title cannot duplicate it"), Snapshot.TitleIds == TArray<uint32>({15u, 11u, 14u}));
	Worker.Publish(EAcNativeSessionPhase::Closing);
	Revision = 0;
	Test.TestFalse(TEXT("Closing cannot expose the title table"), Worker.CopyTitles(Revision, Snapshot));
	return true;
}

#endif
