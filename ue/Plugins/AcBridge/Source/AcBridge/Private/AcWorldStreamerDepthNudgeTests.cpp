#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"
#include "AcShoArcanum.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerDepthNudgeTest,
	"Mattekar.Streaming.WorldStreamer.DepthNudgeKeepsAuthoredJoins",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Live ac.EnvCellDepthNudgeMm tuning reposes resident shells; the Sho Arcanum's authored joins
// must stay on the unshrunk building frame through it, across a world-origin rebase (#3685).
bool FAcWorldStreamerDepthNudgeTest::RunTest(const FString&)
{
	IConsoleVariable* Nudge = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.EnvCellDepthNudgeMm"));
	if (!TestNotNull(TEXT("depth nudge setting"), Nudge)) { return false; }
	const float PreviousNudge = Nudge->GetFloat();
	const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(Nudge->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT { Nudge->Set(PreviousNudge, SetBy); };
	for (const FSoftObjectPath& Path : AcShoArcanum::InteriorAssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("shell mesh"), Cube) || !TestNotNull(TEXT("decoy mesh"), Sphere) ||
		!TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	constexpr float NudgeMm = 0.3f;
	const float NudgedScale = 1.0f - NudgeMm * 0.1f / static_cast<float>(Cube->GetBounds().SphereRadius);

	// A rotated, scaled shell as PlaceMesh leaves it: a Static root with its unshrunk frame
	// recorded, plus an attached static mesh of different bounds created BEFORE the root, so a
	// by-class component lookup would find it instead of the shell.
	const auto MakeRoom = [&](const FTransform& Frame) -> TPair<UStaticMeshComponent*, USceneComponent*>
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Decoy = NewObject<UStaticMeshComponent>(Actor);
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Actor->AddInstanceComponent(Shell);
		Actor->SetActorTransform(Frame);
		Shell->SetMobility(EComponentMobility::Static);
		Shell->SetStaticMesh(Cube);
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->RegisterComponent();
		Actor->AddInstanceComponent(Decoy);
		Decoy->SetupAttachment(Shell);
		Decoy->SetMobility(EComponentMobility::Static);
		Decoy->SetStaticMesh(Sphere);
		Decoy->RegisterComponent();
		Streamer->RecordShellSpawnTransform(*Actor, Frame);
		FTransform Unshrunk{FTransform::Identity};
		TestTrue(TEXT("recorded frame reads back"), Streamer->FindShellSpawnTransform(*Actor, Unshrunk));
		AcShoArcanum::AttachRoom(*Shell, 0x04C30000, {}, {}, Unshrunk);
		USceneComponent* Join = nullptr;
		for (USceneComponent* Child : Shell->GetAttachChildren())
		{
			if (Child && Child->ComponentHasTag(TEXT("ShoArcanumAuthored")))
			{
				Join = Child;
			}
		}
		return {Shell, Join};
	};
	const auto Expect = [&](const TCHAR* Step, const TPair<UStaticMeshComponent*, USceneComponent*>& Room,
		const FTransform& Frame, bool bNudged)
	{
		const FTransform ShellNow = Room.Key->GetComponentTransform();
		TestEqual(FString::Printf(TEXT("%s: the root shell takes exactly its own nudge"), Step),
			ShellNow.GetScale3D().X, bNudged ? double(NudgedScale) : Frame.GetScale3D().X, 1.e-5);
		TestTrue(FString::Printf(TEXT("%s: shell stays within a millimetre of its frame"), Step),
			ShellNow.GetLocation().Equals(Frame.GetLocation(), 0.1));
		TestTrue(FString::Printf(TEXT("%s: authored join keeps the unshrunk frame"), Step),
			Room.Value->GetComponentTransform().Equals(Frame, 1.e-3));
		TestEqual(FString::Printf(TEXT("%s: shell is Static again"), Step), Room.Key->GetMobility(), EComponentMobility::Static);
		TestEqual(FString::Printf(TEXT("%s: join is Static again"), Step), Room.Value->GetMobility(), EComponentMobility::Static);
	};

	FTransform FrameA(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
	const TPair<UStaticMeshComponent*, USceneComponent*> RoomA = MakeRoom(FrameA);
	if (!TestNotNull(TEXT("room join attached"), RoomA.Value)) { return false; }
	Nudge->Set(NudgeMm, SetBy);
	Streamer->ReapplyEnvCellDepthNudge();
	Expect(TEXT("default nudge"), RoomA, FrameA, true);
	Nudge->Set(0.0f, SetBy);
	Streamer->ReapplyEnvCellDepthNudge();
	Expect(TEXT("nudge off"), RoomA, FrameA, false);

	// Room A stays resident across the rebase; room B streams in after it, at a nonzero origin.
	if (!TestTrue(TEXT("world origin rebases"), World->SetNewWorldOrigin(FIntVector(50000, 20000, 0)))) { return false; }
	FrameA.AddToTranslation(FVector(-50000, -20000, 0));
	const FTransform FrameB(FRotator(0, -112, 0), FVector(-3300, 4100, 900), FVector(0.9));
	const TPair<UStaticMeshComponent*, USceneComponent*> RoomB = MakeRoom(FrameB);
	if (!TestNotNull(TEXT("room join attached after rebase"), RoomB.Value)) { return false; }
	Nudge->Set(NudgeMm, SetBy);
	Streamer->ReapplyEnvCellDepthNudge();
	Expect(TEXT("resident room after rebase"), RoomA, FrameA, true);
	Expect(TEXT("room spawned after rebase"), RoomB, FrameB, true);
	Nudge->Set(0.0f, SetBy);
	Streamer->ReapplyEnvCellDepthNudge();
	Expect(TEXT("resident room restored after rebase"), RoomA, FrameA, false);
	Expect(TEXT("later room restored"), RoomB, FrameB, false);
	return true;
}
#endif
