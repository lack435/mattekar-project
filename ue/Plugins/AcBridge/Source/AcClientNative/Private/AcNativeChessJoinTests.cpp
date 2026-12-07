#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

#include <initializer_list>

// A refused chess join (#5793): retail's gmMiniGameUI says so on the window's info line and keeps the window up, so
// the native session keeps it shown and publishes the outcome once.

using FAcNativeChessJoinTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeChessJoinTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeChessJoinTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Board = 0x70005678;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static bool Join(FAcNativeSessionWorker& Worker)
	{
		return Worker.Chess.Begin(Board, 1, [](const uint8*, size_t) { return true; });
	}

	static void ChessEvent(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.ObserveChess(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32));
	}

	static bool IsWindowShown(const FAcNativeSessionWorker& Worker) { return Worker.Chess.IsVisible(); }
	static uint32 Outcome(const FAcNativeSessionWorker& Worker) { return Worker.ChessState.outcome; }
	static uint32 OutcomeGeneration(const FAcNativeSessionWorker& Worker) { return Worker.ChessState.outcome_generation; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeChessRefusedJoinTest,
	"Mattekar.NativeCore.Gameplay.ChessRefusedJoin", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeChessRefusedJoinTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeChessJoinTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("using the board opens the window and asks to join"), Access::Join(*Worker)))
	{
		return false;
	}
	const uint32 Generation = Access::OutcomeGeneration(*Worker);
	Access::ChessEvent(*Worker, {0xF7B0, Access::Player, 1, 0x0281, Access::Board, 0xFFFFFFFFu});
	TestTrue(TEXT("a refused join keeps the window up"), Access::IsWindowShown(*Worker));
	TestEqual(TEXT("and publishes the refusal"), Access::Outcome(*Worker), static_cast<uint32>(AC_MINIGAME_OUTCOME_JOIN_REFUSED));
	TestEqual(TEXT("once"), Access::OutcomeGeneration(*Worker), Generation + 1);
	return true;
}

#endif
