// Issue #2804: every saved authored mesh cooks the triangles the follow camera traces, so Remastered
// art stops the camera in a packaged build as it does in the editor. The rule runs here on a probe
// mesh; saved content is held to it where it is written (the save-time validator and the save hook
// that applies the collision LOD), and `ue/Tools/collision_lod.py` sweeps the whole content set on
// demand. Loading every saved mesh here took the editor suite tens of minutes on a cold DDC (#4466).

#include "AcAuthoredMeshCollision.h"
#include "AcHoltburgPreviewLibrary.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredMeshCollisionRuleTest,
	"Mattekar.Rendering.Presentation.AuthoredMeshCollision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredMeshCollisionRuleTest::RunTest(const FString&)
{
	TestTrue(TEXT("world art is in scope"),
		AcAuthoredMeshCollision::IsInScope(TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/SM_hall")));
	TestFalse(TEXT("content outside Rendition is out of scope"),
		AcAuthoredMeshCollision::IsInScope(TEXT("/Game/Elsewhere/SM_Probe")));

	// The rule on a throwaway one-triangle mesh, one cook-dropping setting at a time.
	const FLinearColor White = FLinearColor::White;
	UStaticMesh* Probe = UAcHoltburgPreviewLibrary::CreateGrassMesh(
		{FVector(0, 0, 0), FVector(100, 0, 0), FVector(0, 100, 0)}, {0, 1, 2}, {White, White, White},
		{FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1)}, UMaterial::GetDefaultMaterial(MD_Surface), FString());
	if (!TestNotNull(TEXT("probe mesh builds"), Probe) || !TestNotNull(TEXT("probe body setup"), Probe->GetBodySetup()))
	{
		return false;
	}
	UBodySetup& BodySetup = *Probe->GetBodySetup();
	TestTrue(TEXT("a mesh that cooks its render triangles passes"), AcAuthoredMeshCollision::Check(*Probe).IsEmpty());

	// #4807: an authored mesh drops its navigation data, and its camera body stays.
	TestTrue(TEXT("RuntimeContent is in navigation scope"),
		AcAuthoredMeshCollision::IsInNavigationScope(TEXT("/Game/Mattekar/RuntimeContent/SM_Probe")));
	TestFalse(TEXT("content outside Mattekar is not"), AcAuthoredMeshCollision::IsInNavigationScope(TEXT("/Game/Elsewhere/SM_Probe")));
	Probe->bHasNavigationData = true;
	TestTrue(TEXT("navigation data is cleared"), AcAuthoredMeshCollision::ClearNavigationData(*Probe));
	TestTrue(TEXT("and gone"), !Probe->bHasNavigationData && !Probe->GetNavCollision());
	TestFalse(TEXT("clearing again changes nothing"), AcAuthoredMeshCollision::ClearNavigationData(*Probe));
	TestTrue(TEXT("the camera body is untouched"), AcAuthoredMeshCollision::Check(*Probe).IsEmpty());
	BodySetup.CollisionTraceFlag = CTF_UseSimpleAsComplex;
	TestTrue(TEXT("empty simple-as-complex is refused"), AcAuthoredMeshCollision::Check(*Probe).Contains(TEXT("without a simple camera body")));
	FKSphylElem& Core = BodySetup.AggGeom.SphylElems.AddDefaulted_GetRef();
	Core.Radius = 25.0f;
	Core.Length = 100.0f;
	TestTrue(TEXT("an authored capsule core passes"), AcAuthoredMeshCollision::Check(*Probe).IsEmpty());
	BodySetup.AggGeom.EmptyElements();
	BodySetup.CollisionTraceFlag = CTF_UseComplexAsSimple;
	BodySetup.bNeverNeedsCookedCollisionData = true;
	TestTrue(TEXT("a body that never cooks is refused"), AcAuthoredMeshCollision::Check(*Probe).Contains(TEXT("never to need")));
	BodySetup.bNeverNeedsCookedCollisionData = false;
	FMeshSectionInfo Section = Probe->GetSectionInfoMap().Get(0, 0);
	Section.bEnableCollision = false;
	Probe->GetSectionInfoMap().Set(0, 0, Section);
	TestTrue(TEXT("a collision LOD without collision triangles is refused"),
		AcAuthoredMeshCollision::Check(*Probe).Contains(TEXT("collision LOD")));

	// #3510, #4807: the camera body comes from the deepest LOD keeping a twentieth of LOD0, never finer than chosen.
	TestEqual(TEXT("deepest LOD with a twentieth of the triangles"),
		AcAuthoredMeshCollision::WantedCollisionLod({100000, 60000, 25000, 1000}, 0), 2);
	TestEqual(TEXT("a LOD at a tenth of the triangles qualifies"),
		AcAuthoredMeshCollision::WantedCollisionLod({100000, 25000, 10000, 1000}, 0), 2);
	TestEqual(TEXT("a distant bake never becomes the body"),
		AcAuthoredMeshCollision::WantedCollisionLod({100000, 1000}, 0), 0);
	TestEqual(TEXT("a coarser LOD already chosen is kept"),
		AcAuthoredMeshCollision::WantedCollisionLod({100000, 60000, 25000, 1000}, 3), 3);
	TestEqual(TEXT("a LOD whose sections cook no collision triangles is never chosen"),
		AcAuthoredMeshCollision::WantedCollisionLod({100000, 60000, 0, 0}, 0), 1);
	TestEqual(TEXT("a small mesh keeps its body"),
		AcAuthoredMeshCollision::WantedCollisionLod({9999, 5000, 2000}, 0), 0);

	// #3891 needs one saved mesh the rule gives a coarser body. The registry's LOD and triangle tags
	// narrow that to meshes with a second LOD and a big enough LOD0 (WantedCollisionLod on two equal
	// LODs is the rule's size threshold), smallest first, so only a few candidates load.
	FARFilter Filter;
	Filter.PackagePaths = {TEXT("/Game/Mattekar/Rendition")};
	Filter.bRecursivePaths = true;
	Filter.ClassPaths.Add(UStaticMesh::StaticClass()->GetClassPathName());
	TArray<FAssetData> Found;
	FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Found);
	TArray<TPair<int32, FAssetData>> Candidates;
	for (const FAssetData& Data : Found)
	{
		int32 Lods = 0;
		int32 Triangles = 0;
		if (AcAuthoredMeshCollision::IsInScope(Data.PackageName.ToString()) && Data.GetTagValue(TEXT("LODs"), Lods) &&
			Data.GetTagValue(TEXT("Triangles"), Triangles) && Lods > 1 &&
			AcAuthoredMeshCollision::WantedCollisionLod({Triangles, Triangles}, 0) > 0)
		{
			Candidates.Emplace(Triangles, Data);
		}
	}
	Candidates.Sort([](const TPair<int32, FAssetData>& Left, const TPair<int32, FAssetData>& Right)
	{
		return Left.Key < Right.Key;
	});
	// The copy below is rebuilt with UE's plain reducer, which can drop a small section from a reduced LOD,
	// and the reduced-LOD save guard refuses such a mesh under Rendition (#4543). One material slot has no
	// section to drop.
	const UStaticMesh* SmallestCoarseBody = nullptr;
	for (const TPair<int32, FAssetData>& Candidate : Candidates)
	{
		const UStaticMesh* Mesh = Cast<UStaticMesh>(Candidate.Value.GetAsset());
		if (Mesh && Mesh->GetStaticMaterials().Num() == 1 &&
			AcAuthoredMeshCollision::WantedCollisionLod(AcAuthoredMeshCollision::CollisionTrianglesPerLod(*Mesh), 0) > 0)
		{
			SmallestCoarseBody = Mesh;
			break;
		}
	}

	// #3891: a rebuild that recreates a mesh at LOD 0 saves it with the rule's LOD anyway. A rebuilt copy of
	// that mesh, at LOD 0 and saved to a scratch file, saves coarser.
	if (!TestNotNull(TEXT("a saved one-material mesh is big enough for a coarser camera body"), SmallestCoarseBody))
	{
		return false;
	}
	const FString PackageName = TEXT("/Game/Mattekar/Rendition/CollisionLodSaveTest_") + FGuid::NewGuid().ToString();
	UPackage* Package = CreatePackage(*PackageName);
	UStaticMesh* Copy = DuplicateObject<UStaticMesh>(SmallestCoarseBody, Package, FName(TEXT("SM_CollisionLodSaveTest")));
	const FString Filename = FPaths::ProjectSavedDir() / TEXT("CollisionLodSaveTest_") + FGuid::NewGuid().ToString() +
		FPackageName::GetAssetPackageExtension();
	ON_SCOPE_EXIT
	{
		ForEachObjectWithOuter(Package, [](UObject* Object)
		{
			Object->ClearFlags(RF_Public | RF_Standalone);
			Object->MarkAsGarbage();
		}, true);
		Package->SetDirtyFlag(false);
		Package->MarkAsGarbage();
		IFileManager::Get().Delete(*Filename);
	};
	if (!TestNotNull(TEXT("the mesh copies"), Copy))
	{
		return false;
	}
	// A duplicate carries the source models, not the built render data the rule counts.
	Copy->LODForCollision = 0;
	Copy->Build(true);
	const int32 Wanted = AcAuthoredMeshCollision::WantedCollisionLod(*Copy);
	if (!TestTrue(TEXT("the rule wants a coarser body for the rebuilt copy"), Wanted > 0))
	{
		return false;
	}
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	Args.bSlowTask = false;
	if (!TestTrue(TEXT("the copy saves"), UPackage::SavePackage(Package, Copy, *Filename, Args)))
	{
		return false;
	}
	TestEqual(FString::Printf(TEXT("%s's copy saved at LOD 0 cooks its body from LOD %d"),
		*SmallestCoarseBody->GetName(), Wanted), Copy->LODForCollision, Wanted);
	return true;
}

#endif
