#include "AcGroundStandIns.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_WITH_PSO_PRECACHING
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGroundStandInTest,
	"Mattekar.Streaming.GroundStandIn.OneChangePerBlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGroundStandInTest::RunTest(const FString&)
{
	using EKind = FAcGroundStandIns::EKind;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	constexpr uint32 Plains = 0xA9B4u;
	constexpr uint32 Volcano = 0xB9EEu;
	TMap<uint32, TWeakObjectPtr<AActor>> Terrain;
	const auto AddHole = [World, &Terrain](uint32 Landblock)
	{
		// No mesh, so nothing draws it; the finished job set differs from the asked-for one, so it counts as compiling.
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Surface = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Surface);
		Surface->RegisterComponent();
		Surface->GetPSOPrecacheComponentData().SetLatestJobSetCompleted(MAX_int32);
		Terrain.Add(Landblock, Actor);
		return Surface;
	};
	UStaticMeshComponent* Surface = AddHole(Plains);
	AddHole(Volcano);
	if (!TestTrue(TEXT("the test's blocks are holes"), FAcGroundStandIns::IsHole(*Surface)))
	{
		return false;
	}
	UMaterialInterface* Plain = UMaterial::GetDefaultMaterial(MD_Surface);
	const auto IsVolcanic = [](uint32 Landblock) { return Landblock == Volcano; };

	FAcGroundStandIns StandIns;
	StandIns.Update(Terrain, {nullptr, false, IsVolcanic}, true, 1.0);
	TestFalse(TEXT("nothing is ready: portal space has a reason to stay"), StandIns.CoversHoles());

	StandIns.Update(Terrain, {nullptr, true, IsVolcanic}, true, 2.0);
	TestTrue(TEXT("the distant ground fills holes while the plain one compiles"), StandIns.CoversHoles());
	TestTrue(TEXT("on the plains"), StandIns.Find(Plains) == EKind::Distant);

	const uint64 Revision = StandIns.GetDistantRevision();
	StandIns.Update(Terrain, {Plain, true, IsVolcanic}, true, 3.0);
	TestTrue(TEXT("behind portal space the plain ground takes over"), StandIns.Find(Plains) == EKind::Plain);
	TestTrue(TEXT("but not on a volcano"), StandIns.Find(Volcano) == EKind::Distant);
	TestTrue(TEXT("and the distant ground hears of it"), StandIns.GetDistantRevision() != Revision);
	TestTrue(TEXT("the block's own surface is untouched"), Surface->IsVisible() && Surface->GetNumMaterials() == 0);

	StandIns.Reset();
	StandIns.Update(Terrain, {nullptr, true, IsVolcanic}, false, 4.0);
	TestTrue(TEXT("in plain sight, a hole of one frame is left alone"), StandIns.Find(Plains) == EKind::None);
	TestFalse(TEXT("but is no covered one"), StandIns.CoversHoles());
	StandIns.Update(Terrain, {nullptr, true, IsVolcanic}, false, 4.1);
	TestTrue(TEXT("until it is filled"), StandIns.CoversHoles());
	TestTrue(TEXT("a longer one is filled"), StandIns.Find(Plains) == EKind::Distant);
	StandIns.Update(Terrain, {Plain, true, IsVolcanic}, false, 5.0);
	TestTrue(TEXT("what the player sees waits for the block's own ground"), StandIns.Find(Plains) == EKind::Distant);

	Surface->SetVisibility(false);
	StandIns.Update(Terrain, {Plain, true, IsVolcanic}, false, 6.0);
	TestTrue(TEXT("a block that is no hole has no stand-in"), StandIns.Find(Plains) == EKind::None);
	TestTrue(TEXT("a volcano without the distant ground takes the plain one"), FAcGroundStandIns::Choose(true, true, false) == EKind::Plain);
	StandIns.Reset();

	constexpr uint8 Grass = 1;
	constexpr uint8 Snow = 2;
	constexpr uint8 Obsidian = 6;
	constexpr uint8 Ash = 26;
	TestTrue(TEXT("ash and obsidian make a volcano"), FAcGroundStandIns::IsMostlyVolcanic({Ash, Obsidian, Ash, Snow}));
	TestFalse(TEXT("a strip of ash does not"), FAcGroundStandIns::IsMostlyVolcanic({Ash, Grass, Grass, Snow}));
	TestFalse(TEXT("nor does snow"), FAcGroundStandIns::IsMostlyVolcanic({Snow, Snow, Snow, Ash}));
	TestFalse(TEXT("nor ground nobody knows"), FAcGroundStandIns::IsMostlyVolcanic({}));
	return true;
}
#endif
