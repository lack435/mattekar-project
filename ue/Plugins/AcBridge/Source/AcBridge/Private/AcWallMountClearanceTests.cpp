#include "AcWallMountClearanceComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcObjectMirror.h"
#include "AcRuntimeStaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Util/AcMeshCollision.h"

// #3962 in miniature: a room whose wall stands at X = 0 with the floor running off to -X, an authored rail
// laid on that wall, and a hanging the client placed flush against the wall, which the rail would cut.

/** Quads given as four corners each; every face looks toward -X or up, so a ray from the room hits it. */
static UStaticMesh* CreateClearanceTestMesh(const TArray<TArray<FVector3f>>& Quads, const FVector3f& Normal)
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	for (const TArray<FVector3f>& Quad : Quads)
	{
		const uint32 First = Data.Vertices.Num();
		for (const FVector3f& Corner : Quad)
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = Corner;
			Vertex.Normal = Normal;
			Vertex.Uv = FVector2f(0.0f, 0.0f);
		}
		Data.Indices.Append({First, First + 2, First + 1, First, First + 3, First + 2});
	}
	Section.IndexCount = Data.Indices.Num();
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

/** A face in the YZ plane at X, spanning Y and Z; it looks toward -X. */
static TArray<FVector3f> AcClearanceFace(float X, float MinY, float MaxY, float MinZ, float MaxZ)
{
	return {FVector3f(X, MinY, MinZ), FVector3f(X, MaxY, MinZ), FVector3f(X, MaxY, MaxZ), FVector3f(X, MinY, MaxZ)};
}

static UStaticMeshComponent* SpawnClearanceTestMesh(UWorld& World, UStaticMesh& Mesh, const FVector& Location)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Component->SetMobility(EComponentMobility::Static);
	Component->SetWorldLocation(Location);
	Component->SetStaticMesh(&Mesh);
	AcUtil::EnableCameraCollision(Component);
	Component->RegisterComponent();
	return Component;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWallMountClearanceTest,
	"Mattekar.Rendering.Presentation.WallMountClearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWallMountClearanceTest::RunTest(const FString& Parameters)
{
	// The room: its wall, and a floor that puts the shell's centre in the room (-X), not on the wall.
	UStaticMesh* RoomMesh = CreateClearanceTestMesh({AcClearanceFace(0, -200, 200, 0, 300),
		{FVector3f(-400, -200, 0), FVector3f(0, -200, 0), FVector3f(0, 200, 0), FVector3f(-400, 200, 0)}}, FVector3f(-1, 0, 0));
	// The rail's face stands 6 cm into the room at 95..105 cm up; a deeper one stands 20 cm out.
	UStaticMesh* RailMesh = CreateClearanceTestMesh({AcClearanceFace(-6, -200, 200, 95, 105)}, FVector3f(-1, 0, 0));
	UStaticMesh* DeepRailMesh = CreateClearanceTestMesh({AcClearanceFace(-20, -200, 200, 95, 105)}, FVector3f(-1, 0, 0));
	// A scroll 7.5 cm deep, 75 wide and 196 tall, back at X = 0; a 50 cm crate is no hanging.
	UStaticMesh* ScrollMesh = CreateClearanceTestMesh({AcClearanceFace(-7.5f, -37.5f, 37.5f, -98, 98),
		AcClearanceFace(0, -37.5f, 37.5f, -98, 98)}, FVector3f(-1, 0, 0));
	UStaticMesh* CrateMesh = CreateClearanceTestMesh({AcClearanceFace(-25, -25, 25, -25, 25),
		AcClearanceFace(25, -25, 25, -25, 25)}, FVector3f(-1, 0, 0));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test meshes build"), RoomMesh) || !RailMesh || !DeepRailMesh || !ScrollMesh || !CrateMesh ||
		!TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	UStaticMeshComponent* Room = SpawnClearanceTestMesh(*World, *RoomMesh, FVector::ZeroVector);
	UStaticMeshComponent* Rail = UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, RailMesh, EAcPresentationLighting::RetainSource);
	UStaticMeshComponent* Scroll = SpawnClearanceTestMesh(*World, *ScrollMesh, FVector(0, 0, 100));
	UStaticMeshComponent* Crate = SpawnClearanceTestMesh(*World, *CrateMesh, FVector(-100, 100, 25));
	if (!TestNotNull(TEXT("The rail attaches as authored relief"), Rail))
	{
		World->DestroyWorld(false);
		return false;
	}

	const TArray<TWeakObjectPtr<AActor>> CellActors{Scroll->GetOwner(), Crate->GetOwner(), Room->GetOwner()};
	UAcWallMountClearanceComponent::AttachCell(*Room->GetOwner(), CellActors);
	UAcWallMountClearanceComponent* Clearance = Scroll->GetOwner()->FindComponentByClass<UAcWallMountClearanceComponent>();
	if (!TestNotNull(TEXT("The scroll is watched as a hanging"), Clearance))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestNull(TEXT("The crate is not a hanging"), Crate->GetOwner()->FindComponentByClass<UAcWallMountClearanceComponent>());
	TestNull(TEXT("The room is not its own hanging"), Room->GetOwner()->FindComponentByClass<UAcWallMountClearanceComponent>());
	TestTrue(TEXT("The scroll faces into the room"),
		Scroll->GetComponentTransform().TransformVectorNoScale(Clearance->OutwardLocal).Equals(-FVector::XAxisVector, 1e-3));

	// Classic: the rail is not drawn, so it has no query body and the scroll stays where the client put it.
	TestNearlyEqual(TEXT("An undrawn rail is no relief"), Clearance->MeasureReliefCm(), 0.0, 0.01);
	// Remastered draws the rail: it stands 6 cm in front of the scroll's back. Relief that starts drawing
	// after a hanging settled (a late addition) has it measure again; relief far away does not.
	Clearance->SettleUntilSeconds = -1.0;
	UStaticMeshComponent* FarRail = UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, RailMesh, EAcPresentationLighting::RetainSource,
		NAME_None, FTransform(FVector(0, 0, 2000)));
	if (TestNotNull(TEXT("A far rail attaches"), FarRail))
	{
		UAcWallMountClearanceComponent::NotifyReliefChanged(*FarRail);
		TestTrue(TEXT("Relief out of reach leaves a settled hanging alone"), Clearance->SettleUntilSeconds < 0.0);
	}
	// A sparse hanging (a bow: two limbs in a wide box) is measured where it is, not by its box: a post
	// standing out between its limbs touches nothing.
	UStaticMesh* BowMesh = CreateClearanceTestMesh({AcClearanceFace(-4, -37.5f, -27.5f, -98, 98),
		AcClearanceFace(0, -37.5f, -27.5f, -98, 98), AcClearanceFace(-4, 27.5f, 37.5f, -98, 98),
		AcClearanceFace(0, 27.5f, 37.5f, -98, 98)}, FVector3f(-1, 0, 0));
	UStaticMesh* PostMesh = CreateClearanceTestMesh({AcClearanceFace(-6, 145, 155, 0, 300)}, FVector3f(-1, 0, 0));
	UStaticMeshComponent* Post = PostMesh ? UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, PostMesh,
		EAcPresentationLighting::RetainSource) : nullptr;
	if (TestNotNull(TEXT("The bow and post build"), BowMesh) && TestNotNull(TEXT("The post attaches"), Post))
	{
		UStaticMeshComponent* Bow = SpawnClearanceTestMesh(*World, *BowMesh, FVector(0, 150, 100));
		UAcWallMountClearanceComponent* BowClearance =
			UAcWallMountClearanceComponent::AttachIfHanging(*Room->GetOwner(), *Bow->GetOwner());
		AcUtil::SetDrawnWithCameraBody(*Post, true);
		if (TestNotNull(TEXT("The bow is watched"), BowClearance))
		{
			TestNearlyEqual(TEXT("A post between a bow's limbs does not push it"), BowClearance->MeasureReliefCm(), 0.0, 0.05);
		}
		AcUtil::SetDrawnWithCameraBody(*Post, false);
	}

	AcUtil::SetDrawnWithCameraBody(*Rail, true);
	UAcWallMountClearanceComponent::NotifyReliefChanged(*Rail);
	TestTrue(TEXT("Relief drawn after the hanging settled has it measure again"),
		Clearance->SettleUntilSeconds > World->GetTimeSeconds());
	TestNearlyEqual(TEXT("The drawn rail stands 6 cm in front of the scroll's back"), Clearance->MeasureReliefCm(), 6.0, 0.05);
	Clearance->Apply(6.5);
	TestTrue(TEXT("The scroll hangs in front of the rail"), Scroll->GetComponentLocation().Equals(FVector(-6.5, 0, 100), 0.01));
	TestNearlyEqual(TEXT("Measuring from its native place, a moved scroll still needs the same push"),
		Clearance->MeasureReliefCm(), 6.0, 0.05);
	Clearance->Apply(0.0);
	TestTrue(TEXT("Classic puts the scroll back where the client placed it"),
		Scroll->GetComponentLocation().Equals(FVector(0, 0, 100), 0.01));

	// Relief far deeper than the hanging measures past the cap; the tick then leaves it in place.
	UStaticMeshComponent* DeepRail = UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, DeepRailMesh, EAcPresentationLighting::RetainSource);
	if (TestNotNull(TEXT("The deep rail attaches"), DeepRail))
	{
		AcUtil::SetDrawnWithCameraBody(*DeepRail, true);
		TestNearlyEqual(TEXT("The deepest drawn relief decides"), Clearance->MeasureReliefCm(), 20.0, 0.05);
	}
	// #3973: a sword on a wall hook hangs long and low, its guard as deep as it is tall. As a room static it
	// is not a hanging; on a wall hook, where it is known to hang, it is.
	UStaticMesh* SwordMesh = CreateClearanceTestMesh({AcClearanceFace(-6, -37.5f, 37.5f, -3, 3),
		AcClearanceFace(0, -37.5f, 37.5f, -3, 3)}, FVector3f(-1, 0, 0));
	if (TestNotNull(TEXT("The sword mesh builds"), SwordMesh))
	{
		UStaticMeshComponent* Sword = SpawnClearanceTestMesh(*World, *SwordMesh, FVector(0, 100, 150));
		TestNull(TEXT("A long, low sword is not a room hanging"),
			UAcWallMountClearanceComponent::AttachIfHanging(*Room->GetOwner(), *Sword->GetOwner()));
		TestNotNull(TEXT("but hangs on a wall hook"),
			UAcWallMountClearanceComponent::AttachIfHanging(*Room->GetOwner(), *Sword->GetOwner(), /*bOnWallHook=*/true));
	}

	// #3973: a hooked item is a mirrored object the mirror settles back to the client transform every tick,
	// so its push goes to the mirror as a presentation override rather than moving the actor.
	UAcObjectMirror* Mirror = NewObject<UAcObjectMirror>(GetTransientPackage(), NAME_None, RF_Transient);
	Clearance->Mirror = Mirror;
	Clearance->MirroredObjectId = 0x7D65A01Eu;
	Clearance->Apply(6.5);
	TestTrue(TEXT("A hooked item's push is the mirror's override"), Mirror->HasPresentationTransformOverride(0x7D65A01Eu));
	TestTrue(TEXT("and the actor is left to the mirror"), Scroll->GetComponentLocation().Equals(FVector(0, 0, 100), 0.01));
	Clearance->Apply(0.0);
	TestFalse(TEXT("Restoring a hooked item clears its override"), Mirror->HasPresentationTransformOverride(0x7D65A01Eu));
	Clearance->Apply(6.5);
	Clearance->DestroyComponent();
	TestFalse(TEXT("A hooked item's watcher lets go of its override when it goes"),
		Mirror->HasPresentationTransformOverride(0x7D65A01Eu));
	Clearance = nullptr;

	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
