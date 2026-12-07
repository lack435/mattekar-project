#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcNativeMovementTestFixture.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <bit>

namespace
{
	struct FViewerTestDat
	{
		const std::filesystem::path Folder{*(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) /
			TEXT("Automation") / FGuid::NewGuid().ToString(EGuidFormats::Digits))};

		~FViewerTestDat()
		{
			std::error_code Error;
			std::filesystem::remove_all(Folder, Error);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeViewerFollowTest, "Mattekar.Camera.OriginalView.TransportFollow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeViewerFollowTest>
{
	static bool Run(FAcNativeViewerFollowTest& Test, const FString& Parameters);
};

bool FAcNativeViewerFollowTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeViewerFollowTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeViewerFollowTest>::Run(FAcNativeViewerFollowTest& Test, const FString& Parameters)
{
	(void)Parameters;
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Test.TestNotNull(TEXT("socket subsystem"), Sockets))
	{
		return false;
	}
	FString Password;
	const FViewerTestDat Dat;
	const TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
		*Sockets, TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
	Worker->Update.Phase = EAcNativeSessionPhase::InWorld;
	Worker->Update.WorldEntrySequence = 1;
	if (!Test.TestTrue(TEXT("open a grounded player in the generated movement DATs"), AcOpenNativeMovementTestFixture(*Worker, Dat.Folder)))
	{
		return false;
	}
	AcCore::FPlayerMovementSnapshot Player = Worker->PlayerMovement.GetSnapshot();
	const uint32 Cell = Player.Position.CellId;
	Player.Position.Origin = {10.0f, 20.0f, 30.0f};
	Worker->MovementSnapshot = Player;

	FAcNativeViewerControls Controls{};
	Controls.Offset = FVector(-275.0, 0.0, 50.0);
	Controls.HeadingOffset = -90.0f;
	Worker->SetViewer(1, 0, 2, &Controls, 15);
	const TOptional<FAcNativeViewerPose> Before = Worker->ResolveViewer(Player, {}, 1.0);
	constexpr float HalfRootTwo = 0.70710678f;
	Player.Position.Rotation = {HalfRootTwo, 0.0f, 0.0f, HalfRootTwo};
	// A turn without another renderer submission still updates this physics step's target.
	const TOptional<FAcNativeViewerPose> During = Worker->ResolveViewer(Player, {}, 1.04);
	if (!Test.TestTrue(TEXT("the worker retains controls and finds a viewer cell across physics steps"),
		Before.IsSet() && Before->Cell != 0 && During.IsSet() && During->Cell != 0))
	{
		return false;
	}
	Test.TestEqual(TEXT("the resolved pose carries the control generation"), During->Generation, 2u);
	Test.TestEqual(TEXT("no extra render request is needed to update the camera"), During->RequestFrame, uint64(15));
	Test.TestTrue(TEXT("this physics step's new player heading enters the stock blend once"),
		FMath::IsNearlyEqual(During->Realized.Rotator().Yaw, -106.2, 0.01));

	Player.TeleportStamp = 1;
	Player.Position.Origin.Y = 21.0f;
	Player.ViewerResetPosition = Player.Position;
	Player.ViewerResetSequence = 1;
	Test.TestFalse(TEXT("the old control generation cannot publish in a new teleport epoch"), Worker->ResolveViewer(Player, {}, 1.08).IsSet());
	Worker->MovementSnapshot = Player;
	Worker->SetViewer(1, 1, 3, &Controls, 16);
	const TOptional<FAcNativeViewerPose> After = Worker->ResolveViewer(Player, {}, 1.12);
	const FVector Arrival(((Cell >> 24) * 19200.0) + 1000.0, -(((Cell >> 16) & 0xFF) * 19200.0) - 2100.0, 3000.0);
	Test.TestTrue(TEXT("the new epoch blends from the destination player pose using the retained clock"), After.IsSet() && After->Cell != 0 &&
		After->Realized.GetLocation().Equals(Arrival + FVector(99.0, 0.0, 72.0), 0.01) &&
		FMath::IsNearlyEqual(After->Realized.Rotator().Yaw, -122.4, 0.01));

	// None of the generated cells is indoors. Both camera queries fail from this unmounted room,
	// then recover when the camera is fed the outdoor cell at the same world position.
	Player.Position.CellId = (Cell & 0xFFFF0000) | 0x0100;
	const TOptional<FAcNativeViewerPose> Exhausted = Worker->ResolveViewer(Player, {}, 1.16);
	Test.TestTrue(TEXT("exhausted camera queries publish the exact player pose without a viewer cell"), Exhausted.IsSet() &&
		Exhausted->Cell == 0 && Exhausted->Realized.GetLocation().Equals(Arrival, 0.01) &&
		Exhausted->Realized.GetRotation().Equals(FRotator(0.0, -90.0, 0.0).Quaternion(), 0.0001));

	Player.Position.CellId = Cell;
	const TOptional<FAcNativeViewerPose> Recovered = Worker->ResolveViewer(Player, {}, 1.20);
	Test.TestTrue(TEXT("the next valid frame blends from the reset pose with one physics step of elapsed time"),
		Recovered.IsSet() && Recovered->Cell != 0 &&
		Recovered->Realized.GetLocation().Equals(Arrival + FVector(49.5, 0.0, 36.0), 0.01) &&
		FMath::IsNearlyEqual(Recovered->Realized.Rotator().Yaw, -106.2, 0.01));

	Player.Position.Origin.Z += 100.0f;
	Player.ViewerResetPosition = Player.Position;
	Player.ViewerResetSequence = 2;
	const TOptional<FAcNativeViewerPose> Forced = Worker->ResolveViewer(Player, {}, 1.24);
	Test.TestTrue(TEXT("a large correction reseeds the eye even without a teleport stamp change"), Forced.IsSet() &&
		Forced->Cell == 0 && Forced->Realized.GetLocation().Equals(Arrival + FVector(0.0, 0.0, 10000.0), 0.01) &&
		FMath::IsNearlyEqual(Forced->Realized.Rotator().Yaw, -90.0, 0.01));
	Worker->SetViewer(1, 1, 3, nullptr, 0);
	Test.TestFalse(TEXT("leaving Original View clears the retained controls"), Worker->ResolveViewer(Player, {}, 1.28).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCombatCameraTest, "Mattekar.Camera.OriginalView.CombatTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCombatCameraTest>
{
	static bool Run(FAcNativeCombatCameraTest& Test, const FString& Parameters);
};

bool FAcNativeCombatCameraTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeCombatCameraTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeCombatCameraTest>::Run(FAcNativeCombatCameraTest& Test, const FString&)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Test.TestNotNull(TEXT("socket subsystem"), Sockets))
	{
		return false;
	}
	constexpr uint32 CreatureId = 0x80004321;
	constexpr uint32 PassiveId = 0x80004322;
	FString Password;
	const FViewerTestDat Dat;
	const TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
		*Sockets, TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
	Worker->Update.Phase = EAcNativeSessionPhase::InWorld;
	Worker->Update.WorldEntrySequence = 1;
	if (!Test.TestTrue(TEXT("open a grounded player in the generated movement DATs"), AcOpenNativeMovementTestFixture(*Worker, Dat.Folder)))
	{
		return false;
	}
	const AcCore::FPlayerMovementSnapshot Player = Worker->PlayerMovement.GetSnapshot();
	const uint32 PlayerId = Player.ObjectId;
	const uint32 Cell = Player.Position.CellId;
	Worker->PlayerId = PlayerId;
	Worker->PlayerState.emplace(AcCore::FPlayerDescriptionOptions{});
	const auto Deliver = [&](const TArray<uint32>& Words)
	{
		AcCore::FInboundMessage Message;
		Test.TestTrue(TEXT("the fixture message decodes"), Worker->WorldState.Consume(
			reinterpret_cast<const uint8*>(Words.GetData()), Words.Num() * sizeof(uint32), Message) == AcCore::EInboundDecode::Decoded);
	};
	const auto Place = [&](uint32 Id, float East, uint32 DescriptionFlags)
	{
		Deliver({AcCore::CreateObjectMessageType, Id, 0x11,
			AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
			Cell, std::bit_cast<uint32>(East), std::bit_cast<uint32>(Player.Position.Origin.Y), 0,
			0x3F800000, 0, 0, 0, 0x02000001,
			0, 0, 0, 0, 1, (1u << 20) | (1u << 23), 0, 1, 0x10, DescriptionFlags, 0});
	};
	const auto SetStance = [&](uint32 Sequence, AcCore::ECombatMode Mode)
	{
		// Private integer quality, packed with its one-byte update sequence.
		const uint32 Words[] = {0xF7B0, PlayerId, Sequence, 0x02CD, Sequence | (0x28u << 8), static_cast<uint32>(Mode) << 8, 0};
		AcCore::FInboundMessage Message;
		Test.TestTrue(TEXT("the fixture stance decodes"), Worker->WorldState.Consume(
			reinterpret_cast<const uint8*>(Words), sizeof(Words) - 3, Message) == AcCore::EInboundDecode::Decoded);
		Test.TestEqual(TEXT("the fixture reports the requested stance"), AcCore::GetPlayerCombatMode(Worker->WorldState), Mode);
	};
	Deliver({0xF7B0, PlayerId, 1, 0x13, 0, 1, 0, PlayerId, 0, 0, 0, 0, 0});
	Place(CreatureId, Player.Position.Origin.X + 10.0f, 0x10);
	Place(PassiveId, Player.Position.Origin.X + 10.0f, 0);
	Worker->SetSelection(CreatureId);

	Worker->MovementSnapshot = Player;
	FAcNativeViewerControls Controls{};
	Controls.Offset = FVector(-275.0, 0.0, 50.0);
	Controls.HeadingOffset = -90.0f;
	Worker->SetViewer(1, 0, 1, &Controls, 21);
	std::vector<AcCore::FRemoteMovementSnapshot> Remote;
	double Now = 1.0;
	const auto Step = [&](double Elapsed = 0.25)
	{
		Now += Elapsed;
		const TOptional<FAcNativeViewerPose> Pose = Worker->ResolveViewer(Player, Remote, Now);
		if (!Test.TestTrue(TEXT("the step resolves the submitted viewer in the fixture"), Pose.IsSet() && Pose->Cell != 0))
		{
			return FTransform::Identity;
		}
		return Pose->Realized;
	};
	const auto CheckYaw = [&](const TCHAR* Label, double Expected)
	{
		Test.TestTrue(Label, FMath::IsNearlyEqual(Step().Rotator().Yaw, Expected, 0.001));
	};

	Worker->PlayerState->SetPlayerOption(AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW, true, Now);
	CheckYaw(TEXT("peace ignores the selected creature"), -90.0);
	SetStance(2, AcCore::ECombatMode::Melee);
	Test.TestTrue(TEXT("target acquisition advances from the previous viewer at the existing stiffness"),
		FMath::IsNearlyEqual(Step(0.04).Rotator().Yaw, -73.8, 0.2));
	const FTransform Tracked = Step();
	const FVector Eye(((Cell >> 24) * 192.0 + Player.Position.Origin.X) * 100.0,
		-(((Cell >> 16) & 0xff) * 192.0 + Player.Position.Origin.Y) * 100.0,
		Player.Position.Origin.Z * 100.0 + AcOriginalView::EyeHeightCm);
	Test.TestTrue(TEXT("the raised target frames the offset but the viewer points at the player"),
		(Tracked.GetLocation() - Eye).Equals(FVector(-268.660, 0.0, 77.115), 0.01) &&
		Tracked.GetRotation().GetForwardVector().Equals((Eye - Tracked.GetLocation()).GetSafeNormal(), 0.001));

	SetStance(3, AcCore::ECombatMode::Missile);
	Remote.emplace_back();
	Remote.back().ObjectId = CreatureId;
	Remote.back().Instance = Worker->WorldState.GetObjects().at(CreatureId).Description.Physics.Timestamps[8];
	Remote.back().Position = {Cell, {Player.Position.Origin.X, Player.Position.Origin.Y - 10.0f, 0.0f},
		{1.0f, 0.0f, 0.0f, 0.0f}};
	CheckYaw(TEXT("missile follows the current predicted pose without a new view request"), 90.0);
	Remote.back().bPlacementParked = true;
	CheckYaw(TEXT("a parked target releases the viewer"), -90.0);
	Remote.clear();

	Controls.View = EAcCameraView::FirstPerson;
	Worker->SetViewer(1, 0, 1, &Controls, 22);
	CheckYaw(TEXT("in-head keeps player-relative aim"), -90.0);
	Controls.View = EAcCameraView::Follow;
	Worker->SetViewer(1, 0, 1, &Controls, 23);
	CheckYaw(TEXT("returning to follow resumes tracking the selection"), 0.0);
	Worker->PlayerState->SetPlayerOption(AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW, false, Now);
	CheckYaw(TEXT("switching off the option releases the camera"), -90.0);
	Worker->PlayerState->SetPlayerOption(AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW, true, Now);
	Worker->SetSelection(PassiveId);
	CheckYaw(TEXT("a nonattackable creature is not a tracked target"), -90.0);
	Worker->SetSelection(CreatureId);
	SetStance(4, AcCore::ECombatMode::Magic);
	CheckYaw(TEXT("magic ignores the selected creature"), -90.0);
	return true;
}

#endif
