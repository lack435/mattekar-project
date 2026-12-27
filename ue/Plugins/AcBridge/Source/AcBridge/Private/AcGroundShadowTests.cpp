// The ground keeps its shadow pages (#9677), so the one thing that changes its shape, the cutout under a
// dedicated water surface, must have the ground drawn into them again.

#if WITH_DEV_AUTOMATION_TESTS
#include "AcWaterOwnershipService.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGroundShadowWaterCutTest, "AcBridge.GroundShadow.RedrawsWhenWaterCutsIt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGroundShadowWaterCutTest::RunTest(const FString&)
{
	UMaterialInterface* Splat = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_Common_High.MI_AcSurfaceTerrain_Common_High"));
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (!TestNotNull(TEXT("ground material"), Splat) || !TestNotNull(TEXT("ground mesh"), Plane))
	{
		return false;
	}
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};

	AStaticMeshActor* Ground = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	UStaticMeshComponent* Surface = Ground->GetStaticMeshComponent();
	Surface->SetStaticMesh(Plane);
	Surface->SetMaterial(0, UMaterialInstanceDynamic::Create(Splat, Ground));

	FAcWaterTerrainOwnershipBindingV1 Binding;
	Binding.BoundLandblock = 0xA9B4;
	Binding.StreamGeneration = 1;
	Binding.OwnerEpoch = 1;
	Binding.GridSide = 1;
	Binding.MaximumXcm = 19200;
	Binding.MaximumYcm = 19200;
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	Streamer->State().TerrainActors.Add(Binding.BoundLandblock, Ground);
	TStrongObjectPtr<UAcWaterOwnershipService> Water(NewObject<UAcWaterOwnershipService>(Streamer.Get()));
	TStrongObjectPtr<UTexture2D> Plate(UTexture2D::CreateTransient(1, 1));

	// Whether the step had the ground drawn again; ends the frame so that the next step starts clean.
	auto WasRedrawn = [World, Surface]()
	{
		const bool bRedrawn = Surface->IsRenderStateDirty();
		World->SendAllEndOfFrameUpdates();
		return bRedrawn;
	};
	WasRedrawn();
	FString Error;
	TestTrue(TEXT("the water's textures install"), Water->InstallResources(Binding, *Plate, *Plate, *Plate, Error));
	TestFalse(TEXT("textures alone cut nothing, so the ground is not redrawn"), WasRedrawn());
	TestTrue(TEXT("the water takes over"), Water->CommitDedicated(Binding, Error));
	TestTrue(TEXT("the ground is redrawn when the water cuts it"), WasRedrawn());
	TestTrue(TEXT("a repeated commit succeeds"), Water->CommitDedicated(Binding, Error));
	TestFalse(TEXT("a repeated commit does not redraw the ground"), WasRedrawn());
	TestTrue(TEXT("the ground takes the water back"), Water->Restore(Binding, Error));
	TestTrue(TEXT("the ground is redrawn when the cut closes"), WasRedrawn());
	TestTrue(TEXT("the water takes over again"), Water->CommitDedicated(Binding, Error));
	WasRedrawn();
	Water->RemoveResources(Binding.BoundLandblock);
	TestTrue(TEXT("the ground is redrawn when the water leaves"), WasRedrawn());
	return true;
}

#endif
