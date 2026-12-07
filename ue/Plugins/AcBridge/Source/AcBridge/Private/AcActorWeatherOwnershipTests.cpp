// One actor's surface weather reaches no other actor (#7384): a shared cached material left on an actor's mesh
// becomes a copy of its own before the actor's snow history is written, and the shared one is never written.

#include "AcAssetLibrary.h"
#include "AcWorldStreamer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActorWeatherOwnershipTest,
	"Mattekar.SurfaceResponse.ActorWeatherOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static float OwnershipScalar(const UMaterialInterface* Material, const TCHAR* Name)
{
	float Value = -1.0f;
	if (Material)
	{
		Material->GetScalarParameterValue(FName(Name), Value);
	}
	return Value;
}

static UStaticMeshComponent* OwnershipPart(AActor& Actor, UMaterialInterface& Finish)
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(&Actor);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(&Finish));
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(&Actor);
	Actor.AddInstanceComponent(Part);
	Part->SetupAttachment(Actor.GetRootComponent());
	Part->SetStaticMesh(Mesh);
	Part->RegisterComponent();
	return Part;
}

bool FAcActorWeatherOwnershipTest::RunTest(const FString&)
{
	UMaterialInterface* RuntimeOpaque = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"));
	if (!TestNotNull(TEXT("runtime content master"), RuntimeOpaque))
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
	TStrongObjectPtr<UAcAssetLibrary> Assets(NewObject<UAcAssetLibrary>());
	Assets->LoadSurfaceShaderVariants();
	Assets->SetSurfaceShaderTier(2);
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	Streamer->Assets = Assets.Get();

	// The runtime content cache's instance, as two actors in the same armour wear it.
	UMaterialInstanceDynamic* Shared = UMaterialInstanceDynamic::Create(RuntimeOpaque, GetTransientPackage());
	Shared->SetScalarParameterValue(TEXT("DiffuseScale"), 0.5f);
	AStaticMeshActor* Snowy = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	AStaticMeshActor* Indoor = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	UStaticMeshComponent* SnowyPart = OwnershipPart(*Snowy, *Shared);
	UStaticMeshComponent* IndoorPart = OwnershipPart(*Indoor, *Shared);
	TestFalse(TEXT("a shared cached instance is no actor's to write"),
		UAcWorldStreamer::IsActorSurfaceWeatherMaterial(*Shared, *Snowy));

	Streamer->OwnSharedSurfaceWeatherMaterials(*SnowyPart, *Snowy);
	UMaterialInterface* Own = SnowyPart->GetMaterial(0);
	TestTrue(TEXT("the actor wears a copy of its own"), Own != Shared && Own && Own->GetOuter() == Snowy);
	TestTrue(TEXT("the copy is the actor's to write"), Own && UAcWorldStreamer::IsActorSurfaceWeatherMaterial(*Own, *Snowy));
	TestEqual(TEXT("the copy keeps the dress"), OwnershipScalar(Own, TEXT("DiffuseScale")), 0.5f);
	TestEqual(TEXT("the other actor still wears the shared one"), IndoorPart->GetMaterial(0),
		static_cast<UMaterialInterface*>(Shared));

	if (UMaterialInstanceDynamic* OwnDynamic = Cast<UMaterialInstanceDynamic>(Own))
	{
		OwnDynamic->SetScalarParameterValue(TEXT("SurfaceSnowHistory"), 0.9f);
	}
	TestEqual(TEXT("one actor's snow stays on it"), OwnershipScalar(Shared, TEXT("SurfaceSnowHistory")), 0.0f);

	Streamer->OwnSharedSurfaceWeatherMaterials(*SnowyPart, *Snowy);
	TestEqual(TEXT("a second pass keeps the actor's copy"), SnowyPart->GetMaterial(0), Own);

	// The copy wears the current surface shader tier, and follows a tier change as a wrapper does.
	UMaterialInstanceDynamic* OwnDynamic = Cast<UMaterialInstanceDynamic>(Own);
	TestEqual(TEXT("the copy is on the current tier's variant"),
		OwnDynamic ? OwnDynamic->Parent.Get() : nullptr, Assets->ResolveSurfaceShaderVariant(Shared));
	UMaterialInterface* HighParent = OwnDynamic ? OwnDynamic->Parent.Get() : nullptr;
	Assets->SetSurfaceShaderTier(3);
	Streamer->RefreshSurfaceWeatherMaterialsForTier(SnowyPart);
	UMaterialInstanceDynamic* Rebased = Cast<UMaterialInstanceDynamic>(SnowyPart->GetMaterial(0));
	TestTrue(TEXT("a tier change rebases the copy"), Rebased && Rebased->Parent.Get() != HighParent &&
		Rebased->Parent.Get() == Assets->ResolveSurfaceShaderVariant(Shared));
	TestTrue(TEXT("the rebased copy is still the actor's"), Rebased && Rebased->GetOuter() == Snowy);
	TestEqual(TEXT("the rebased copy keeps the actor's snow"), OwnershipScalar(Rebased, TEXT("SurfaceSnowHistory")), 0.9f);

	// A component's own instance is its owner's to drive.
	UMaterialInstanceDynamic* ComponentOwned = UMaterialInstanceDynamic::Create(RuntimeOpaque, IndoorPart);
	IndoorPart->SetMaterial(0, ComponentOwned);
	Streamer->OwnSharedSurfaceWeatherMaterials(*IndoorPart, *Indoor);
	TestEqual(TEXT("a component-owned instance stays"), IndoorPart->GetMaterial(0),
		static_cast<UMaterialInterface*>(ComponentOwned));
	return true;
}
#endif
