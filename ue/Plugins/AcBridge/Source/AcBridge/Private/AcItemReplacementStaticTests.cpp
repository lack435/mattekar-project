#include "AcItemReplacementComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcAuthoredPropComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcItemReplacement.h"
#include "Tests/AcItemTestPayload.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementStaticOwnersTest,
	"Mattekar.Rendering.ItemReplacement.StaticOwners",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static UStaticMeshComponent* AcSpawnStatic(UWorld& World, UStaticMesh* Mesh)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Component->SetStaticMesh(Mesh);
	Actor->SetRootComponent(Component);
	Component->RegisterComponent();
	return Component;
}

bool FAcItemReplacementStaticOwnersTest::RunTest(const FString& Parameters)
{
	// A static standing on an item's world Setup (the smith's wall axe, 0x02000125 battle-axe) draws the item
	// (#4291), unless a placed prop or a town remaster already owns it.
	if (!TestFalse(TEXT("the battle-axe is a registered item"), AcItemReplacement::FindPayload(0x02000125).IsEmpty()))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

	UStaticMeshComponent* Axe = AcSpawnStatic(*World, Cube);
	UAcItemReplacementComponent::Attach(*Axe, 0x02000125, 0, false, false);
	TestNotNull(TEXT("a registered item's static gains the item overlay"),
		Axe->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>());
	TestFalse(TEXT("a static no town remaster draws is the item's"), UAcItemReplacementComponent::IsTakenByTownRemaster(*Axe));

	UStaticMeshComponent* Rock = AcSpawnStatic(*World, Cube);
	UAcItemReplacementComponent::Attach(*Rock, 0x02000001, 0, false, false);
	TestNull(TEXT("an unregistered Setup gains none"), Rock->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>());

	// The Sho corners and the Gharu'ndim terrace take a static out of the main pass and draw their own model.
	UStaticMeshComponent* Corner = AcSpawnStatic(*World, Cube);
	Corner->SetRenderInMainPass(false);
	TestTrue(TEXT("a static suppressed by a town remaster is not the item's"),
		UAcItemReplacementComponent::IsTakenByTownRemaster(*Corner));

	// Holtburg's trade props and the Gharu'ndim rooms replace the source with their own model.
	UStaticMeshComponent* TradeProp = AcSpawnStatic(*World, Cube);
	UAcHoltburgPresentationComponent::ReplaceSource(*TradeProp, nullptr, EAcPresentationLighting::RetainSource);
	TestTrue(TEXT("a static a town remaster replaces is not the item's"),
		UAcItemReplacementComponent::IsTakenByTownRemaster(*TradeProp));

	// A placed prop keeps its one-owner claim on a resting static of its Setup (the mug is both).
	UStaticMeshComponent* Mug = AcSpawnStatic(*World, Cube);
	UAcAuthoredPropComponent::Attach(*Mug, 0x020000E9);
	UAcItemReplacementComponent::Attach(*Mug, 0x020000E9, 0, false, false);
	TestTrue(TEXT("a placed prop still owns its resting static"), UAcAuthoredPropComponent::ClaimsRestingSource(*Mug));

	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementMaterialSwitchTest,
	"Mattekar.Rendering.ItemReplacement.MaterialSwitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementMaterialSwitchTest::RunTest(const FString& Parameters)
{
	// A dropped item whose texture overrides have no payload (a Setup with materials, #4293) gets an empty payload
	// from the recolour pass: it hands the source back and wants nothing drawn, until its own textures return.
	const FString Own = AcItemReplacement::FindPayload(0x02000125);
	if (!TestFalse(TEXT("the battle-axe is a registered item"), Own.IsEmpty()))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMeshComponent* Axe = AcSpawnStatic(*World, Cube);
	UAcItemReplacementComponent::Attach(*Axe, 0x02000125, 0, false, false);
	UAcItemReplacementComponent* Overlay = Axe->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>();
	if (TestNotNull(TEXT("the item overlay"), Overlay))
	{
		TestEqual(TEXT("it starts on its own payload"), Overlay->Directory, Own);
		UAcItemReplacementComponent::SetRecolor(*Axe, FString(), {});
		TestTrue(TEXT("a texture set without a payload draws nothing"), Overlay->Directory.IsEmpty());
		TestFalse(TEXT("it is not wanted"), Overlay->IsWanted());
		TestFalse(TEXT("so it draws no payload"), Overlay->bApplied);
		TestTrue(TEXT("and the Classic source stays visible"), Axe->IsVisible());
		UAcItemReplacementComponent::SetRecolor(*Axe, Own, {});
		TestEqual(TEXT("its own textures take its own payload again"), Overlay->Directory, Own);
	}
	UAcItemReplacementComponent::Attach(*Axe, 0x02000125, 0, false, false, false);
	TestNull(TEXT("changed geometry removes the authored overlay"),
		Axe->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>());
	TestTrue(TEXT("the changed geometry can draw"), Axe->IsVisible());
	UAcItemReplacementComponent::Attach(*Axe, 0x02000125, 0, false, false);
	TestNotNull(TEXT("returning to Setup geometry restores the overlay"),
		Axe->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementAsyncLoadTest,
	"Mattekar.Rendering.ItemReplacement.AsyncLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementAsyncLoadTest::RunTest(const FString& Parameters)
{
	if (!HasAcItemTestPayload(*this, 0x02000125u))
	{
		return !HasAnyErrors();
	}
	// A payload's first sight reads it and prepares its mesh off the game thread (#4526): pending first, then the
	// mesh the synchronous build makes, slot for slot, and the same mesh on every later request.
	const FString Directory = AcItemReplacement::FindPayload(0x02000125);
	if (!TestFalse(TEXT("the battle-axe is a registered item"), Directory.IsEmpty()))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Owner = World->SpawnActor<AActor>();
	// The mesh request is the first cold request, so it starts the payload's read and cannot find it done.
	AcItemReplacement::ForgetPayload(Directory);
	bool bPending = false;
	UStaticMesh* Requested = AcItemReplacement::RequestMesh(*Owner, Directory, bPending);
	TestNull(TEXT("a payload not read yet has no mesh"), Requested);
	TestTrue(TEXT("and is pending, not failed"), bPending);
	// The workers finish meanwhile (in a freshly launched editor they queue behind its startup work for many seconds);
	// the game thread then creates the mesh (the first creation of a frame goes ahead).
	const double Deadline = FPlatformTime::Seconds() + 120.0;
	while (!Requested && bPending && FPlatformTime::Seconds() < Deadline)
	{
		FPlatformProcess::Sleep(0.01f);
		Requested = AcItemReplacement::RequestMesh(*Owner, Directory, bPending);
	}
	if (TestNotNull(TEXT("the mesh lands"), Requested))
	{
		int32 FirstSlot = 0;
		int32 SlotCount = 0;
		const TArray<FAcRuntimeStaticMeshData>* Lods = AcItemReplacement::FindPayloadLods(Directory);
		TestTrue(TEXT("the payload is read by then"), AcItemReplacement::RequestPayload(Directory, bPending) && Lods);
		TestEqual(TEXT("it requests the same mesh again"), AcItemReplacement::RequestMesh(*Owner, Directory, bPending), Requested);
		TestEqual(TEXT("FindMesh finds the same mesh"), AcItemReplacement::FindMesh(*Owner, Directory), Requested);
		if (Lods && TestEqual(TEXT("one LOD per payload LOD"), Requested->GetRenderData()->LODResources.Num(), Lods->Num()))
		{
			for (int32 Lod = 0; Lod < Lods->Num(); ++Lod)
			{
				AcItemReplacement::FindLodSlots(Directory, Lod, FirstSlot, SlotCount);
				const FStaticMeshLODResources& Resources = Requested->GetRenderData()->LODResources[Lod];
				TestEqual(FString::Printf(TEXT("LOD%d draws every triangle"), Lod), Resources.GetNumTriangles(),
					(*Lods)[Lod].Indices.Num() / 3);
				for (const FStaticMeshSection& Section : Resources.Sections)
				{
					TestTrue(FString::Printf(TEXT("LOD%d's sections draw its own slots"), Lod),
						Section.MaterialIndex >= FirstSlot && Section.MaterialIndex < FirstSlot + SlotCount);
				}
			}
			TestEqual(TEXT("one slot per section of every LOD"), Requested->GetStaticMaterials().Num(), FirstSlot + SlotCount);
		}
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementRetainedLookTest,
	"Mattekar.Rendering.ItemReplacement.RetainedLook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementRetainedLookTest::RunTest(const FString& Parameters)
{
	if (!HasAcItemTestPayload(*this, 0x02000125u))
	{
		return !HasAnyErrors();
	}
	// A weapon swapped back in comes back as a new actor (#7413): the mesh its last overlay drew must outlive a
	// collection, or the next wield rebuilds it and the hand shows nothing Remastered meanwhile.
	const FString Directory = AcItemReplacement::FindPayload(0x02000125);
	if (!TestFalse(TEXT("the battle-axe is a registered item"), Directory.IsEmpty()))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial"));
	const AActor* Requester = World->SpawnActor<AActor>();
	bool bPending = true;
	UStaticMesh* Mesh = nullptr;
	const double Deadline = FPlatformTime::Seconds() + 120.0;
	while (!Mesh && bPending && FPlatformTime::Seconds() < Deadline)
	{
		Mesh = AcItemReplacement::RequestMesh(*Requester, Directory, bPending);
		FPlatformProcess::Sleep(Mesh ? 0.0f : 0.01f);
	}
	if (!TestNotNull(TEXT("the mesh lands"), Mesh) || !TestNotNull(TEXT("a material to recolour with"), Base))
	{
		World->DestroyWorld(false);
		return false;
	}
	// An overlay drawing the mesh in a recolour, as the mirror leaves it; the item put away destroys it with its actor.
	const auto PutAway = [this, World, Cube, Base, Mesh](bool bHeldByPlayer)
	{
		UStaticMeshComponent* Source = AcSpawnStatic(*World, Cube);
		UAcItemReplacementComponent::Attach(*Source, 0x02000125, 0, false, bHeldByPlayer);
		UAcItemReplacementComponent* Overlay = Source->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>();
		UMaterialInstanceDynamic* Recolor = UMaterialInstanceDynamic::Create(Base, GetTransientPackage());
		if (TestNotNull(TEXT("the item overlay"), Overlay))
		{
			Overlay->Replacement = NewObject<UStaticMeshComponent>(Source->GetOwner());
			Overlay->Replacement->SetStaticMesh(Mesh);
			Overlay->Recolor.Add(Recolor);
		}
		Source->GetOwner()->Destroy();
		return TWeakObjectPtr<UMaterialInstanceDynamic>(Recolor);
	};
	const TWeakObjectPtr<UStaticMesh> WeakMesh(Mesh);
	const TWeakObjectPtr<UMaterialInstanceDynamic> Others = PutAway(false);
	const TWeakObjectPtr<UMaterialInstanceDynamic> Players = PutAway(true);
	Mesh = nullptr;
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("the player's put-away weapon keeps its mesh through a collection"), WeakMesh.IsValid());
	TestTrue(TEXT("and its recolour"), Players.IsValid());
	TestFalse(TEXT("an item the player never held keeps nothing"), Others.IsValid());
	TestEqual(TEXT("the next wield draws the mesh at once"),
		AcItemReplacement::RequestMesh(*Requester, Directory, bPending), WeakMesh.Get());
	TestFalse(TEXT("with nothing pending"), bPending);
	World->DestroyWorld(false);
	return true;
}

#endif
