#include "AcCreaturePilotConsole.h"
#include "AcPresentationFrame.h"
#include "Animation/Skeleton.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotTargetTest,
	"AcBridge.CreaturePilot.TargetReadiness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #4385: ac.CreaturePilot names why it cannot bind yet, so a script right after StartPIE can
// tell "not streamed yet, retry" from "wrong target".
bool FAcCreaturePilotTargetTest::RunTest(const FString& Parameters)
{
	constexpr uint32 CreatureId = 0x80001234u;
	FAcCoherentPresentationFrameV1 Frame;
	TestTrue(TEXT("no frame yet: world not streamed"),
		AcClassifyCreaturePilotTarget(nullptr, CreatureId, nullptr) == EAcCreaturePilotTarget::WorldNotStreamed);
	TestTrue(TEXT("incoherent frame: world not streamed"),
		AcClassifyCreaturePilotTarget(&Frame, CreatureId, nullptr) == EAcCreaturePilotTarget::WorldNotStreamed);
	Frame.bCoherent = true;
	Frame.bInWorld = true;
	TestTrue(TEXT("object absent from the current frame"),
		AcClassifyCreaturePilotTarget(&Frame, CreatureId, nullptr) == EAcCreaturePilotTarget::NotInFrame);
	FAcAnimatedObjectPresentationFrameV1& Row = Frame.Objects.AddDefaulted_GetRef();
	Row.Object.object_id = CreatureId;
	Frame.ObjectIndexById.Add(CreatureId, 0);
	TestTrue(TEXT("in the world but not mirrored yet"),
		AcClassifyCreaturePilotTarget(&Frame, CreatureId, nullptr) == EAcCreaturePilotTarget::NotMirrored);

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,
		true,ERHIFeatureLevel::Num,&Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	const AActor* Prop = World->SpawnActor<AActor>(Spawn);
	TestTrue(TEXT("a non-skeletal mirror is not a creature"),
		AcClassifyCreaturePilotTarget(&Frame, CreatureId, Prop) == EAcCreaturePilotTarget::NotSkeletal);
	ASkeletalMeshActor* Creature = World->SpawnActor<ASkeletalMeshActor>(Spawn);
	TestTrue(TEXT("a skeletal mirror without its runtime mesh is not built yet"),
		AcClassifyCreaturePilotTarget(&Frame, CreatureId, Creature) == EAcCreaturePilotTarget::MeshNotBuilt);
	// Only the asset pointer matters here; unregistered, the empty mesh never builds render state.
	Creature->GetSkeletalMeshComponent()->UnregisterComponent();
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(),NAME_None,RF_Transient);
	Mesh->SetSkeleton(NewObject<USkeleton>(GetTransientPackage(),NAME_None,RF_Transient));
	Creature->GetSkeletalMeshComponent()->SetSkeletalMeshAsset(Mesh);
	TestTrue(TEXT("a built skeletal mirror is ready"),
		AcClassifyCreaturePilotTarget(&Frame, CreatureId, Creature) == EAcCreaturePilotTarget::Ready);
	return true;
}
#endif
