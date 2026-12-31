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
#include "UObject/Package.h"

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
	FAcItemReplacementPlacedGfxObjTest,
	"Mattekar.Rendering.ItemReplacement.PlacedGfxObj",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementPlacedGfxObjTest::RunTest(const FString& Parameters)
{
	// A dungeon wall hangs the bare part, not the item's Setup (#9069): the payload, authored in the Setup's resting
	// frame, must land where the part draws.
	struct FPlaced
	{
		uint32 GfxObjId = 0;
		uint32 SetupId = 0;
		bool bLowerLod = false;
	};
	for (const FPlaced& Placed : {FPlaced{0x01000305, 0x02000164, false}, FPlaced{0x010002EB, 0x02000146, false},
		FPlaced{0x010002DB, 0x02000164, true}, FPlaced{0x010002AE, 0x0200012F, true}})
	{
		const FString Name = FString::Printf(TEXT("0x%08X"), Placed.GfxObjId);
		const FAcRuntimeStaticMeshData* Item = AcItemReplacement::FindClassicMesh(Placed.SetupId);
		const FAcRuntimeStaticMeshData* Part = AcItemReplacement::FindClassicMesh(Placed.GfxObjId);
		FTransform Pose = FTransform::Identity;
		if (!TestNotNull(*(Name + TEXT(": the item's Classic mesh")), Item) ||
			!TestNotNull(*(Name + TEXT(": the placed part's Classic mesh")), Part) ||
			!TestTrue(Name + TEXT(": it has a pose"), AcItemReplacement::FindPlacedPose(Placed.GfxObjId, Pose)))
		{
			continue;
		}
		FBox ItemBox(ForceInit);
		FBox PartBox(ForceInit);
		for (const FAcRuntimeStaticMeshVertex& Vertex : Item->Vertices)
		{
			ItemBox += Pose.TransformPosition(FVector(Vertex.Position));
		}
		for (const FAcRuntimeStaticMeshVertex& Vertex : Part->Vertices)
		{
			PartBox += FVector(Vertex.Position);
		}
		// A lower LOD drops the dome of a shield (9 cm), so only the full mesh agrees on every side.
		const double ToleranceCm = Placed.bLowerLod ? 10.0 : 0.01;
		TestTrue(FString::Printf(TEXT("%s: the item stands where the part does (%s against %s)"), *Name,
			*ItemBox.ToString(), *PartBox.ToString()),
			ItemBox.Min.Equals(PartBox.Min, ToleranceCm) && ItemBox.Max.Equals(PartBox.Max, ToleranceCm));
	}

	// The hand axe's payload is fitted askew in its Setup: its row turns it so the haft hangs upright, as retail's. The
	// haft's foot is where the lean shows (4 cm to the side).
	const FAcRuntimeStaticMeshData* HandAxe =
		AcItemReplacement::FindPayloadMesh(AcItemReplacement::FindPayload(0x02000127), 0);
	const FAcRuntimeStaticMeshData* RetailHandAxe = AcItemReplacement::FindClassicMesh(0x010002A1);
	FTransform HandAxePose = FTransform::Identity;
	if (TestNotNull(TEXT("the hand axe's payload"), HandAxe) &&
		TestNotNull(TEXT("the hand axe's Classic mesh"), RetailHandAxe) &&
		TestTrue(TEXT("the hand axe has a pose"), AcItemReplacement::FindPlacedPose(0x010002A1, HandAxePose)))
	{
		const auto FootOf = [](const FAcRuntimeStaticMeshData& Mesh, const FTransform& Pose)
		{
			double Bottom = TNumericLimits<double>::Max();
			for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh.Vertices)
			{
				Bottom = FMath::Min(Bottom, Pose.TransformPosition(FVector(Vertex.Position)).Z);
			}
			FBox Foot(ForceInit);
			for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh.Vertices)
			{
				const FVector Point = Pose.TransformPosition(FVector(Vertex.Position));
				if (Point.Z < Bottom + 2.0)
				{
					Foot += Point;
				}
			}
			return Foot.GetCenter();
		};
		const FVector Foot = FootOf(*HandAxe, HandAxePose);
		const FVector RetailFoot = FootOf(*RetailHandAxe, FTransform::Identity);
		TestTrue(FString::Printf(TEXT("the hand axe's haft hangs on retail's (%s against %s)"), *Foot.ToString(),
			*RetailFoot.ToString()), FMath::Abs(Foot.Y - RetailFoot.Y) < 1.0);
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMeshComponent* Shield = AcSpawnStatic(*World, Cube);
	UAcItemReplacementComponent::AttachStatic(*Shield, 0x010002DB);
	UAcItemReplacementComponent* Overlay = Shield->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>();
	if (TestNotNull(TEXT("a listed part gains the item overlay"), Overlay))
	{
		TestEqual(TEXT("it draws its item's payload"), Overlay->Directory, AcItemReplacement::FindPayload(0x02000164));
		// An install without the payload keeps the retail shield on the wall.
		Overlay->SwitchPayload(TEXT("Z:/no-such-item-payload"));
		const double Deadline = FPlatformTime::Seconds() + 30.0;
		do
		{
			Overlay->Present();
			FPlatformProcess::Sleep(0.01f);
		}
		while (Overlay->MeshPendingSinceSeconds >= 0.0 && FPlatformTime::Seconds() < Deadline);
		TestTrue(TEXT("a missing payload leaves the retail part drawn"), Shield->IsVisible() && !Overlay->bApplied);
	}

	// No row, no guess: the Sword of Lost Light has no remaster, the arrow's part is shared by a dozen different arrows,
	// and the long sword's wall copy belongs to its placed prop.
	for (const uint32 Unlisted : {0x01001766u, 0x0100029Fu, 0x010002E9u})
	{
		UStaticMeshComponent* Retail = AcSpawnStatic(*World, Cube);
		UAcItemReplacementComponent::AttachStatic(*Retail, Unlisted);
		TestNull(*FString::Printf(TEXT("0x%08X gains no overlay"), Unlisted),
			Retail->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>());
	}
	// An item's own Setup still draws its item (#4291).
	UStaticMeshComponent* Axe = AcSpawnStatic(*World, Cube);
	UAcItemReplacementComponent::AttachStatic(*Axe, 0x02000125);
	TestNotNull(TEXT("a Setup static keeps its overlay"), Axe->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcItemReplacementRestingVelocityTest,
	"Mattekar.Rendering.ItemReplacement.RestingVelocity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemReplacementRestingVelocityTest::RunTest(const FString& Parameters)
{
	if (!HasAcItemTestPayload(*this, 0x02000125u))
	{
		return !HasAnyErrors();
	}
	// Evaluated offsets redraw a still item in the velocity pass every frame (#9226): a Setup item leaves them off,
	// through a trip to Classic and back. That is only right while its materials use none.
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMeshComponent* Axe = AcSpawnStatic(*World, Cube);
	UAcItemReplacementComponent::Attach(*Axe, 0x02000125, 0, false, true);
	UAcItemReplacementComponent* Overlay = Axe->GetOwner()->FindComponentByClass<UAcItemReplacementComponent>();
	if (TestNotNull(TEXT("the item overlay"), Overlay))
	{
		const auto PresentLoaded = [Overlay]()
		{
			const double Deadline = FPlatformTime::Seconds() + 30.0;
			do
			{
				Overlay->Present();
				FPlatformProcess::Sleep(0.01f);
			}
			while (!Overlay->Replacement && FPlatformTime::Seconds() < Deadline);
		};
		PresentLoaded();
		if (TestNotNull(TEXT("the drawn item"), Overlay->Replacement.Get()))
		{
			TestFalse(TEXT("a Setup item does not evaluate offsets"), Overlay->Replacement->bEvaluateWorldPositionOffset);
			TestTrue(TEXT("it can move, so its transform still writes velocity"),
				Overlay->Replacement->Mobility == EComponentMobility::Movable);
			for (const UMaterialInterface* Material : Overlay->Replacement->GetMaterials())
			{
				for (const TCHAR* Offset : {TEXT("FurSway"), TEXT("MagmaFlow")})
				{
					float Value = 0.0f;
					TestTrue(FString::Printf(TEXT("its material leaves %s at 0"), Offset), Material &&
						Material->GetScalarParameterValue(FMaterialParameterInfo(Offset), Value) && Value == 0.0f);
				}
			}
			Overlay->Restore();
			PresentLoaded();
			TestFalse(TEXT("nor after Classic drew in between"), Overlay->Replacement->bEvaluateWorldPositionOffset);
		}
	}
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
