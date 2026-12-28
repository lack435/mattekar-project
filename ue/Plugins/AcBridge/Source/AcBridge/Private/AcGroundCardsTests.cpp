#include "AcGroundCards.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamerTerrainMeshRep.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshCardBuild.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "Util/AcConsoleVariableOverride.h"

/** A landblock's worth of flat ground with Lumen cards, its near edge EastCm from the origin, spawned as the streamer does. */
static UStaticMeshComponent* SpawnCardTestBlock(UWorld& World, double EastCm, UMaterialInterface& Parent)
{
	FString Error;
	UStaticMesh* Mesh = AcTerrainMeshRep::BuildTerrainStaticMesh(&World,
		{FVector(0, 0, 0), FVector(19200, 0, 0), FVector(0, 19200, 0)},
		{FVector::UpVector, FVector::UpVector, FVector::UpVector},
		{FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1)},
		{FLinearColor::White, FLinearColor::White, FLinearColor::White}, {0, 2, 1}, 0.0f, Error, nullptr, 0.0f);
	if (!Mesh)
	{
		return nullptr;
	}
	Mesh->GetRenderData()->LODResources[0].CardRepresentationData = new FCardRepresentationData();
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Block = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Block);
	Block->SetStaticMesh(Mesh);
	Block->bAffectDynamicIndirectLighting = false;
	Block->SetWorldLocation(FVector(EastCm, 0, 0));
	Block->RegisterComponent();
	Block->SetMaterial(0, UMaterialInstanceDynamic::Create(&Parent, Block));
	return Block;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGroundCardsTest,
	"Mattekar.WorldStreamer.GroundCards",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGroundCardsTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	FAcConsoleVariableOverride NearOnly;
	FAcConsoleVariableOverride Indirect;
	FAcConsoleVariableOverride Reflections;
	ON_SCOPE_EXIT { NearOnly.Restore(); Indirect.Restore(); Reflections.Restore(); };
	NearOnly.Apply(TEXT("ac.Terrain.NearGroundCards"), TEXT("1"));
	Indirect.Apply(TEXT("r.Lumen.DiffuseIndirect.Allow"), TEXT("0"));
	Reflections.Apply(TEXT("r.Lumen.Reflections.Allow"), TEXT("0"));

	UMaterialInterface* NearGround = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
	UMaterialInterface* FarGround = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!TestNotNull(TEXT("near ground"), NearGround) || !TestNotNull(TEXT("far ground"), FarGround))
	{
		return false;
	}
	UStaticMeshComponent* Near = SpawnCardTestBlock(*World, 5000.0, *NearGround);
	UStaticMeshComponent* Far = SpawnCardTestBlock(*World, FAcGroundCards::AheadCm + 100.0, *FarGround);
	if (!TestTrue(TEXT("blocks"), Near && Far))
	{
		return false;
	}
	TArray<UStaticMeshComponent*> Blocks{Far, Near};
	FAcGroundCards Cards;
	Cards.Update(Blocks, FVector::ZeroVector);
	TestTrue(TEXT("a quality without Lumen asks for nothing"), Cards.Grounds.IsEmpty());

	Indirect.Restore();
	Indirect.Apply(TEXT("r.Lumen.DiffuseIndirect.Allow"), TEXT("1"));
	const FGraphEventRef Pipeline = FGraphEvent::CreateGraphEvent();
	Cards.Grounds.Add(NearGround).Compiling.Add(Pipeline);
	Cards.Update(Blocks, FVector::ZeroVector);
	TestFalse(TEXT("a near block stays out of Lumen while its pipeline compiles"), Near->bAffectDynamicIndirectLighting);
	Pipeline->DispatchSubsequents();
	Cards.Update(Blocks, FVector::ZeroVector);
	TestTrue(TEXT("and joins once it is ready"), Near->bAffectDynamicIndirectLighting);
	TestFalse(TEXT("a far block stays out"), Far->bAffectDynamicIndirectLighting);
	TestFalse(TEXT("and nothing is asked for it"), Cards.Grounds.Contains(FarGround));

	Cards.PrepareChange(*Near, {NearGround});
	TestTrue(TEXT("a ready ground keeps the block in Lumen"), Near->bAffectDynamicIndirectLighting);
	Cards.PrepareChange(*Near, {NearGround, FarGround});
	TestFalse(TEXT("one still to compile takes it out"), Near->bAffectDynamicIndirectLighting);

	// The camera comes near: the ground is asked for before its cards are built, and joins only with them.
	FStaticMeshLODResources& FarLod = Far->GetStaticMesh()->GetRenderData()->LODResources[0];
	FCardRepresentationData* const FarCards = FarLod.CardRepresentationData;
	FarLod.CardRepresentationData = nullptr;
	Blocks = {Far};
	Cards.Update(Blocks, FVector(FAcGroundCards::AheadCm, 0.0, 0.0));
	FAcGroundCards::FGround* Asked = Cards.Grounds.Find(FarGround);
	if (TestNotNull(TEXT("a ground that comes near is asked for"), Asked))
	{
		Asked->Compiling.Reset();
		Asked->bReady = true;
		Cards.Update(Blocks, FVector(FAcGroundCards::AheadCm, 0.0, 0.0));
		TestFalse(TEXT("a block without cards stays out of Lumen"), Far->bAffectDynamicIndirectLighting);
	}
	FarLod.CardRepresentationData = FarCards;
	Cards.Update(Blocks, FVector(FAcGroundCards::AheadCm, 0.0, 0.0));
	TestTrue(TEXT("and joins with them"), Far->bAffectDynamicIndirectLighting);
	return true;
}
#endif
