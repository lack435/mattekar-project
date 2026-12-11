#include "AcHoltburgPresentationComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldSet.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTavernPrefabTest,
	"Mattekar.Rendering.TavernPrefab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTavernPrefabTest::RunTest(const FString&)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::Tavern));
	if (!TestTrue(TEXT("Tavern dependencies requested"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(10.0f);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	const auto Spawn = [&](int32 Slots, const FVector& BoundsCenter = FVector::ZeroVector)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		UStaticMesh* Mesh = NewObject<UStaticMesh>(Source);
		for (int32 Slot = 0; Slot < Slots; ++Slot)
		{
			Mesh->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface)));
		}
		Mesh->SetExtendedBounds(FBoxSphereBounds(BoundsCenter, FVector(100), 100));
		Source->SetStaticMesh(Mesh);
		Source->SetWorldTransform(FTransform(FRotator(0, 37, 0), FVector(7000, -12000, 850)));
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		return Source;
	};
	UStaticMeshComponent* Source = Spawn(32);
	const FTransform Transform = Source->GetComponentTransform();
	for (int32 Repeat = 0; Repeat < 2; ++Repeat)
	{
		UAcHoltburgPresentationComponent::Attach(*Source, 0x01000C17, true, 0xAEAD0000);
	}
	TInlineComponentArray<UAcHoltburgPresentationComponent*> Owners(Source->GetOwner());
	TestEqual(TEXT("Exact tavern has one owner outside Holtburg"), Owners.Num(), 1);
	TInlineComponentArray<UStaticMeshComponent*> Geometry(Source->GetOwner());
	TestTrue(TEXT("Complete exterior replaces the deck-only rollout"), Geometry.Num() > 1);
	for (UStaticMeshComponent* Part : Geometry)
	{
		if (Part == Source) { continue; }
		TestTrue(TEXT("Architecture follows the rotated native source"), Part->GetComponentTransform().Equals(Transform));
		TestEqual(TEXT("Added architecture starts without gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	}
	TestEqual(TEXT("Gameplay collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	if (!Owners.IsEmpty())
	{
		Owners[0]->Present(true);
		ExpectCameraBodies(*this, *Source->GetOwner());
	}
	UStaticMeshComponent* OtherBuilding = Spawn(32);
	UAcHoltburgPresentationComponent::Attach(*OtherBuilding, 0x01000C18, true, 0xAEAD0000);
	TestNull(TEXT("Similar building is excluded"), OtherBuilding->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	UStaticMeshComponent* MissingSlots = Spawn(1);
	UAcHoltburgPresentationComponent::Attach(*MissingSlots, 0x01000C17, true, 0xAEAD0000);
	TestNull(TEXT("Incomplete mesh layout retains original presentation"), MissingSlots->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	// Real saved common-room bounds, placed far from its native location: identity, not a UE
	// coordinate box, selects the one painting. A copied room must retain its other dressing.
	for (const uint32 Cell : {0xA9B40169u, 0xA9B40168u, 0xB0C60169u, 0u})
	{
		UStaticMeshComponent* Room = Spawn(32, FVector(-787.5, 205, 155));
		const UStaticMesh* NativeMesh = Room->GetStaticMesh();
		const UBodySetup* NativeBody = Room->GetBodySetup();
		const FTransform NativeTransform = Room->GetComponentTransform();
		UAcHoltburgPresentationComponent::Attach(*Room, 0x034E0018, false, Cell);
		UAcHoltburgPresentationComponent* Owner = Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Room architecture remains attached"), Owner)) { continue; }
		Owner->Present(true);
		int32 NoticePieces = 0;
		int32 PicturePieces = 0;
		int32 OtherPieces = 0;
		for (UStaticMeshComponent* Piece : TInlineComponentArray<UStaticMeshComponent*>(Room->GetOwner()))
		{
			if (Piece == Room || !Piece->GetStaticMesh()) { continue; }
			const FString Name = Piece->GetStaticMesh()->GetName();
			if (Name.StartsWith(TEXT("SM_noticeboard_"))) { ++NoticePieces; }
			else if (Name.StartsWith(TEXT("SM_lifestone_"))) { ++PicturePieces; }
			else { ++OtherPieces; }
		}
		TestEqual(TEXT("Discarded wanted board has no artwork or frame"), NoticePieces, 0);
		TestEqual(TEXT("Redoubt artwork and frame belong only to the exact Holtburg room"),
			PicturePieces, Cell == 0xA9B40169 ? 2 : 0);
		TestTrue(TEXT("Other room dressing and architecture remain"), OtherPieces > 0);
		TestTrue(TEXT("Native room mesh and body remain"), Room->GetStaticMesh() == NativeMesh && Room->GetBodySetup() == NativeBody);
		TestTrue(TEXT("Native room placement remains"), Room->GetComponentTransform().Equals(NativeTransform));
		TestEqual(TEXT("Native room collision remains"), Room->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
