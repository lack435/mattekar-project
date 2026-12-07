#include "AcRestingPropSettleComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeStaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Util/AcMeshCollision.h"

// #3966 in miniature: a table top at Z = 75, and props the client placed a little above it.

/** An axis-aligned box from Min to Max, all six faces; collision is two-sided, so winding does not matter. */
static UStaticMesh* CreateSettleTestBox(const FVector3f& Min, const FVector3f& Max)
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	const auto AddQuad = [&Data](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
	{
		const uint32 First = Data.Vertices.Num();
		for (const FVector3f& Corner : {A, B, C, D})
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = Corner;
			Vertex.Normal = FVector3f(0.0f, 0.0f, 1.0f);
			Vertex.Uv = FVector2f(0.0f, 0.0f);
		}
		Data.Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
	};
	const FVector3f L = Min;
	const FVector3f H = Max;
	AddQuad({L.X, L.Y, H.Z}, {H.X, L.Y, H.Z}, {H.X, H.Y, H.Z}, {L.X, H.Y, H.Z});
	AddQuad({L.X, L.Y, L.Z}, {L.X, H.Y, L.Z}, {H.X, H.Y, L.Z}, {H.X, L.Y, L.Z});
	AddQuad({L.X, L.Y, L.Z}, {H.X, L.Y, L.Z}, {H.X, L.Y, H.Z}, {L.X, L.Y, H.Z});
	AddQuad({L.X, H.Y, L.Z}, {L.X, H.Y, H.Z}, {H.X, H.Y, H.Z}, {H.X, H.Y, L.Z});
	AddQuad({L.X, L.Y, L.Z}, {L.X, L.Y, H.Z}, {L.X, H.Y, H.Z}, {L.X, H.Y, L.Z});
	AddQuad({H.X, L.Y, L.Z}, {H.X, H.Y, L.Z}, {H.X, H.Y, H.Z}, {H.X, L.Y, H.Z});
	Section.IndexCount = Data.Indices.Num();
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

static UStaticMeshComponent* SpawnSettleTestMesh(UWorld& World, UStaticMesh& Mesh, const FVector& Location)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRestingPropSettleTest,
	"Mattekar.Rendering.Presentation.RestingPropSettle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRestingPropSettleTest::RunTest(const FString& Parameters)
{
	// A 120 x 120 table 75 cm tall, a 10 cm cup, a 24 cm plate 2 cm thick, and a Remastered top 3.5 cm thick.
	UStaticMesh* TableMesh = CreateSettleTestBox(FVector3f(-60, -60, 0), FVector3f(60, 60, 75));
	UStaticMesh* CupMesh = CreateSettleTestBox(FVector3f(-5, -5, 0), FVector3f(5, 5, 10));
	UStaticMesh* PlateMesh = CreateSettleTestBox(FVector3f(-12, -12, 0), FVector3f(12, 12, 2));
	UStaticMesh* TopMesh = CreateSettleTestBox(FVector3f(-60, -60, 0), FVector3f(60, 60, 3.5f));
	UStaticMesh* ThickTopMesh = CreateSettleTestBox(FVector3f(-60, -60, 0), FVector3f(60, 60, 8.0f));
	UStaticMesh* EffectMesh = CreateSettleTestBox(FVector3f(-150, -150, -150), FVector3f(150, 150, 150));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test meshes build"), TableMesh) || !CupMesh || !PlateMesh || !TopMesh || !ThickTopMesh ||
		!EffectMesh ||
		!TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	UStaticMeshComponent* Table = SpawnSettleTestMesh(*World, *TableMesh, FVector::ZeroVector);
	UStaticMeshComponent* Cup = SpawnSettleTestMesh(*World, *CupMesh, FVector(-30, 0, 77));
	UStaticMeshComponent* Plate = SpawnSettleTestMesh(*World, *PlateMesh, FVector(30, 0, 76));
	UStaticMeshComponent* PlateCup = SpawnSettleTestMesh(*World, *CupMesh, FVector(30, 0, 79.5));
	UStaticMeshComponent* HighCup = SpawnSettleTestMesh(*World, *CupMesh, FVector(-30, 40, 95));
	AActor* Shell = World->SpawnActor<AActor>();

	const TArray<TWeakObjectPtr<AActor>> CellActors{Table->GetOwner(), Cup->GetOwner(), Plate->GetOwner(),
		PlateCup->GetOwner(), HighCup->GetOwner(), Shell};
	UAcRestingPropSettleComponent::AttachCell(*Shell, CellActors);
	UAcRestingPropSettleComponent* CupSettle = Cup->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
	UAcRestingPropSettleComponent* PlateSettle = Plate->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
	UAcRestingPropSettleComponent* PlateCupSettle = PlateCup->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
	UAcRestingPropSettleComponent* HighCupSettle = HighCup->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
	if (!TestNotNull(TEXT("The cup is watched"), CupSettle) || !TestNotNull(TEXT("The plate is watched"), PlateSettle) ||
		!TestNotNull(TEXT("The cup on the plate is watched"), PlateCupSettle) || !TestNotNull(TEXT("The high cup is watched"), HighCupSettle))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestNull(TEXT("A table is furniture, not a resting prop"), Table->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>());

	// The cup floats 2 cm above the table: it is lowered onto it, and measuring from its native place keeps
	// the same answer once it has moved.
	TestNearlyEqual(TEXT("The cup's gap to the table"), CupSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);
	// An effect riding on the cup (#4328: the Snow Pie's glow spheres and falling snow) draws metres across and
	// casts no shadow. It is not the cup's body: counted, its footprint put no column through the cup and
	// measured the table from the effect's underside.
	UStaticMeshComponent* Effect = NewObject<UStaticMeshComponent>(Cup->GetOwner());
	Effect->SetupAttachment(Cup);
	Effect->SetRelativeLocation(FVector(40, 40, 5));
	Effect->SetStaticMesh(EffectMesh);
	Effect->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Effect->SetCastShadow(false);
	Effect->RegisterComponent();
	TestNearlyEqual(TEXT("An effect on the cup does not change its gap"), CupSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);
	Effect->DestroyComponent();
	CupSettle->Apply(-2.0);
	TestTrue(TEXT("The cup rests on the table"), Cup->GetComponentLocation().Equals(FVector(-30, 0, 75), 0.01));
	TestTrue(TEXT("A moved cup is Movable"), Cup->Mobility == EComponentMobility::Movable);
	TestNearlyEqual(TEXT("A moved cup still measures from where the client put it"), CupSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);

	// A Remastered top drawn over the table stands 1.5 cm proud of the cup's native base: the cup is lifted out
	// of it.
	UStaticMeshComponent* Top = SpawnSettleTestMesh(*World, *TopMesh, FVector(0, 0, 75));
	TestNearlyEqual(TEXT("A surface standing proud of the base lifts the cup"), CupSettle->MeasureGapCm().Get(99.0), -1.5, 0.05);
	// Undrawn (and left so for the rest of the test), the same top is no surface.
	Top->SetVisibility(false);
	TestNearlyEqual(TEXT("An undrawn surface is not one"), CupSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);
	// A support proud past the raise limit (its top 6 cm up the cup) is found by its upper face, so the cup is
	// reported, not lifted to sit on the support's underside.
	UStaticMeshComponent* ThickTop = SpawnSettleTestMesh(*World, *ThickTopMesh, FVector(0, 0, 75));
	TestNearlyEqual(TEXT("A deep proud support measures to its upper face"), CupSettle->MeasureGapCm().Get(99.0), -6.0, 0.05);
	ThickTop->SetVisibility(false);
	CupSettle->Apply(0.0);
	TestTrue(TEXT("Putting the cup back restores the client's placement"), Cup->GetComponentLocation().Equals(FVector(-30, 0, 77), 0.01));
	TestTrue(TEXT("and the mobility it streamed with"), Cup->Mobility == EComponentMobility::Static);

	// A stack: the plate floats 1 cm over the table, the cup 1.5 cm over the plate. Settling the plate has the
	// cup measure again, and the cup then closes the larger gap down to the plate's new top.
	TestNearlyEqual(TEXT("The plate's gap to the table"), PlateSettle->MeasureGapCm().Get(-1.0), 1.0, 0.05);
	TestNearlyEqual(TEXT("The cup's gap to the plate"), PlateCupSettle->MeasureGapCm().Get(-1.0), 1.5, 0.05);
	PlateCupSettle->SettleUntilSeconds = -1.0;
	PlateSettle->Apply(-1.0);
	TestTrue(TEXT("A settled plate has the cup on it measure again"), PlateCupSettle->SettleUntilSeconds > World->GetTimeSeconds());
	TestNearlyEqual(TEXT("The cup follows the plate down"), PlateCupSettle->MeasureGapCm().Get(-1.0), 2.5, 0.05);

	// A cup 20 cm above the table is past the drop limit: measured, so the report can name it.
	TestNearlyEqual(TEXT("A wide gap is measured for the report"), HighCupSettle->MeasureGapCm().Get(-1.0), 20.0, 0.05);
	// Nothing within reach below: a prop held up by nothing drawn has no surface at all.
	Table->SetVisibility(false);
	TestFalse(TEXT("No drawn surface below, no gap"), CupSettle->MeasureGapCm().IsSet());
	Table->SetVisibility(true);

	// #4426 outdoors: a bronze gear 42 cm across and 6 thick floats 2 cm over the ground, and its twin is set 3 cm
	// into it. The floating one comes down; the set one is touching, not lifted out of the ground.
	UStaticMesh* GroundMesh = CreateSettleTestBox(FVector3f(-200, -200, -10), FVector3f(200, 200, 0));
	UStaticMesh* GearMesh = CreateSettleTestBox(FVector3f(-21, -21, 0), FVector3f(21, 21, 6));
	if (TestNotNull(TEXT("Outdoor meshes build"), GroundMesh) && GearMesh)
	{
		UStaticMeshComponent* Ground = SpawnSettleTestMesh(*World, *GroundMesh, FVector(500, 0, 0));
		Ground->GetOwner()->Tags.Add(TEXT("AcTerrainSurface"));
		UStaticMeshComponent* Gear = SpawnSettleTestMesh(*World, *GearMesh, FVector(420, 0, 2));
		UStaticMeshComponent* SetGear = SpawnSettleTestMesh(*World, *GearMesh, FVector(580, 0, -3));
		UAcRestingPropSettleComponent::AttachOutdoor(*Gear->GetOwner());
		UAcRestingPropSettleComponent::AttachOutdoor(*SetGear->GetOwner());
		UAcRestingPropSettleComponent::AttachOutdoor(*Ground->GetOwner());
		const UAcRestingPropSettleComponent* GearSettle = Gear->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
		const UAcRestingPropSettleComponent* SetGearSettle = SetGear->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>();
		TestNull(TEXT("The ground is no resting prop"), Ground->GetOwner()->FindComponentByClass<UAcRestingPropSettleComponent>());
		if (TestNotNull(TEXT("The outdoor gear is watched"), GearSettle) && TestNotNull(TEXT("and its set twin"), SetGearSettle))
		{
			TestNearlyEqual(TEXT("The gear's gap to the ground"), GearSettle->MeasureGapCm().Get(-1.0), 2.0, 0.05);
			TestNearlyEqual(TEXT("Ground over a base is contact, not a lift"), SetGearSettle->MeasureGapCm().Get(-1.0), 0.0, 0.05);
			// The same ground as an ordinary static (a Remastered step) still lifts it.
			Ground->GetOwner()->Tags.Remove(TEXT("AcTerrainSurface"));
			TestNearlyEqual(TEXT("A static proud of the base still lifts"), SetGearSettle->MeasureGapCm().Get(99.0), -3.0, 0.05);
		}
	}

	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
