#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcTombRoomKit.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#if WITH_EDITOR
#include "StaticMeshCompiler.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTombRoomTest, "AcBridge.TombRoom.StreamAndRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTombRoomTest::RunTest(const FString&)
{
	if (!TestNotNull(TEXT("saved room kit loads"), UAcTombRoomKit::AssetPath().TryLoad())) { return false; }
#if WITH_EDITOR
	// A freshly loaded kit's meshes compile asynchronously, and Attach defers while they do (#6774).
	// Let them finish, so the fit is tested rather than the deferral (#7214).
	FStaticMeshCompilingManager::Get().FinishAllCompilation();
#endif
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Shell);
	Shell->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Shell->ComponentTags.Add(TEXT("MattekarDungeonShell"));
	Shell->RegisterComponent();
	const TArray<FName> Names = Shell->GetMaterialSlotNames();
	if (!TestEqual(TEXT("fixture has one native surface"), Names.Num(), 1)) { return false; }
	UMaterialInterface* Original = Shell->GetMaterial(0);
	const TMap<FName, int32> Slots = {{Names[0], 0}};
	FAcEnvCell Cell{};
	Cell.AcPos = FVector(70, -100, 12);
	Cell.ShapeKey = 0x00CA0000;
	Cell.Surfaces = {0x0800045B};
	const FAcEnvCell Survey = Cell;
	const auto FindSurveyCell = [&Survey](uint16 Index) -> const FAcEnvCell* { return Index == 0x024b ? &Survey : nullptr; };
	FAcEnvCell LowerBay{};
	const auto FindCell = [&LowerBay](uint16 Index) -> const FAcEnvCell* { return Index == 1 ? &LowerBay : nullptr; };
	const auto Attach = [&](uint32 Id)
	{
		return UAcTombRoomKit::Attach(*Shell, Id, Cell, Slots, nullptr, nullptr, FindCell, FindSurveyCell)
			== UAcTombRoomKit::EAttachResult::Attached;
	};
	Cell.Surfaces[0] = 0x08000115;
	TestFalse(TEXT("a different finish stays native"), Attach(0x006E024B));
	TestNull(TEXT("a rejected fit adds no owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	Cell.Surfaces[0] = 0x0800045B;
	Cell.AcPos = FVector(25, -45, 18);
	FAcEnvCellPortal& Opening = Cell.Portals.AddDefaulted_GetRef();
	Opening.OtherCell = 1;
	Opening.bHasBounds = true;
	Opening.Min = FVector(-5, -5, 0);
	Opening.Max = FVector(5, 5, 0);
	LowerBay.Surfaces = {0x08000175, 0x0800045C};
	FAcEnvCellPatch& Wall = LowerBay.Patches.AddDefaulted_GetRef();
	Wall.Normal = FVector::ForwardVector;
	TestFalse(TEXT("a shared coffer over grey masonry stays native"), Attach(0x006E0201));
	Wall.Slot = 1;
	if (!TestTrue(TEXT("another dungeon reuses the surveyed coffer at a different index"), Attach(0x006E0201))) { return false; }
	TestTrue(TEXT("a streamed cell can be revisited"), Attach(0x006E0201));
	TInlineComponentArray<UStaticMeshComponent*> Pieces(Actor);
	Pieces.Remove(Shell);
	if (!TestEqual(TEXT("revisiting keeps one coffer"), Pieces.Num(), 1)) { return false; }
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("presentation owns the coffer"), Owner)) { return false; }
	Owner->Present(true);
	TestTrue(TEXT("Remastered draws the coffer"), Pieces[0]->IsVisible());
	TestEqual(TEXT("the coffer adds no collision"), Pieces[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	USceneComponent* Return = NewObject<USceneComponent>(Actor);
	Return->SetupAttachment(Pieces[0]);
	Return->ComponentTags.Add(TEXT("MattekarTombWallReturn"));
	Return->RegisterComponent();
	Owner->Present(false);
	TestFalse(TEXT("Classic hides the coffer"), Pieces[0]->IsVisible());
	TestFalse(TEXT("Classic hides its streamed return"), Return->IsVisible());
	TestTrue(TEXT("Classic restores the shell finish"), Shell->GetMaterial(0) == Original);
	TestEqual(TEXT("the shell retains camera collision"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	Owner->Present(true);
	TestTrue(TEXT("Remastered restores the return"), Return->IsVisible());
	return true;
}
#endif
