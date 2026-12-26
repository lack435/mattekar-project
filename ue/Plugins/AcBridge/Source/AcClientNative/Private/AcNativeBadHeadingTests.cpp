#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeWorldFrame.h"
#include "AcCore/AcCreateObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"

#include <bit>
#include <initializer_list>
#include <limits>

// A character ACE stored with a rotation that is not a number still enters the world, as on retail (#9669).

using FAcNativeBadHeadingTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeBadHeadingTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeBadHeadingTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Cell = 0x12340001;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->SelectedId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static void Handle(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0, true);
	}

	static void Describe(FAcNativeSessionWorker& Worker, uint32 Type, float X, float RotationW)
	{
		Handle(Worker, {Type, Player, 0x11,
			AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
			Cell, std::bit_cast<uint32>(X), std::bit_cast<uint32>(10.0f), 0, std::bit_cast<uint32>(RotationW), 0, 0, 0,
			0x02000001, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});
	}

	static void Move(FAcNativeSessionWorker& Worker, float X, float RotationW, uint16 Stamp)
	{
		Handle(Worker, {AcCore::UpdatePositionMessageType, Player, 0, Cell, std::bit_cast<uint32>(X),
			std::bit_cast<uint32>(10.0f), 0, std::bit_cast<uint32>(RotationW), 0, 0, 0,
			static_cast<uint32>(Stamp) << 16, 0});
	}

	static const AcCore::FPhysicsDesc* FindPlayer(FAcNativeSessionWorker& Worker)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		const auto Found = Worker.WorldState.GetObjects().find(Player);
		return Found == Worker.WorldState.GetObjects().end() ? nullptr : &Found->second.Description.Physics;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBadHeadingTest,
	"Mattekar.NativeCore.Gameplay.BadHeading", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBadHeadingTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeBadHeadingTestAccess;
	constexpr float NotANumber = std::numeric_limits<float>::quiet_NaN();
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	AddExpectedMessage(TEXT("a rotation that is not a number"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);

	Access::Describe(*Worker, AcCore::CreateObjectMessageType, 20.0f, NotANumber);
	const AcCore::FPhysicsDesc* Player = Access::FindPlayer(*Worker);
	if (!TestNotNull(TEXT("the player object arrives"), Player))
	{
		return false;
	}
	TestTrue(TEXT("a player with a bad heading can enter the world"),
		AcGetNativePlacementGate(*Player) == EAcNativeFrameGate::Ready);
	TestEqual(TEXT("facing north"), Player->Position.Rotation.W, 1.0f);

	Access::Move(*Worker, 30.0f, NotANumber, 2);
	TestEqual(TEXT("a later move with a bad heading still moves the player"), Player->Position.Origin.X, 30.0f);
	TestEqual(TEXT("facing north too, and logged only once"), Player->Position.Rotation.W, 1.0f);

	Access::Move(*Worker, NotANumber, 1.0f, 3);
	TestEqual(TEXT("a place that is not a number leaves the last good one"), Player->Position.Origin.X, 30.0f);

	Access::Describe(*Worker, AcCore::UpdateObjectMessageType, NotANumber, 1.0f);
	Player = Access::FindPlayer(*Worker);
	if (!TestNotNull(TEXT("the player object stays"), Player))
	{
		return false;
	}
	TestEqual(TEXT("and so does one in a new description of the player"), Player->Position.Origin.X, 30.0f);
	TestTrue(TEXT("which stays in the world"), AcGetNativePlacementGate(*Player) == EAcNativeFrameGate::Ready);
	Access::Move(*Worker, 25.0f, 1.0f, 1);
	TestEqual(TEXT("and a move older than that place is still refused"), Player->Position.Origin.X, 30.0f);
	Access::Describe(*Worker, AcCore::UpdateObjectMessageType, 40.0f, 1.0f);
	Player = Access::FindPlayer(*Worker);
	TestTrue(TEXT("a good place in one is taken"), Player && Player->Position.Origin.X == 40.0f);
	return true;
}

#endif
