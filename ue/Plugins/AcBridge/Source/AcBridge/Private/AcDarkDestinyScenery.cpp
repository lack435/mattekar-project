#include "AcDarkDestinyScenery.h"

#include "AcPrimitiveDataSlots.h"
#include "AcWorldSet.h"
#include "Util/AcSceneryExactAliases.h"
#include "Util/AcSeasonVegetation.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

// Dark Destiny numbers its copy of retail Setup 0x02000xxx / 0x02001xxx as 0x02002xxx / 0x02003xxx.
static constexpr uint32 DarkDestinySetupOffset = 0x2000;

namespace
{
	struct FSpringTree
	{
		uint32 SetupId;
		FName MeshName;
		FVector Scale;
	};
}

static const FSpringTree* FindSpringTree(uint32 SetupId)
{
	// Fit in the mesh's local axes. The later twin trunks grew much wider, and two very
	// different early silhouettes now share the small twin. Keep the placement's own scale.
	static const FSpringTree Trees[] = {
		{0x02002251, TEXT("temperate-twin-trunk-broadleaf"), FVector(0.38, 0.38, 0.66)},
		{0x020022D7, TEXT("temperate-small-twin-broadleaf"), FVector(0.44, 0.44, 0.69)},
		{0x020022DC, TEXT("temperate-small-twin-broadleaf"), FVector(0.74, 0.74, 2.10)},
		{0x0200262B, TEXT("temperate-autumn-birch"), FVector::OneVector},
		{0x0200262C, TEXT("temperate-green-birch"), FVector::OneVector},
	};
	for (const FSpringTree& Tree : Trees)
	{
		if (Tree.SetupId == SetupId)
		{
			return &Tree;
		}
	}
	return nullptr;
}

uint32 AcDarkDestinyScenery::FindRetailSetup(uint32 SetupId)
{
	switch (SetupId)
	{
	// Firs and saplings: the earlier low-poly cards of the same trees, so the retail remasters keep their winter
	// response.
	case 0x02002256: case 0x02002257: case 0x02002258: case 0x020022D3: case 0x020022D8:
	case 0x020022D9: case 0x020022DA: case 0x020022DB: case 0x020023A1:
	case 0x020023A2: case 0x020023A3: case 0x020023A4: case 0x020023A7:
	case 0x020024C7:
	// The earlier art of the same green plant at a similar size: the open, round and wide broadleafs, the cattails,
	// the two cacti, the apple tree and the giant desert shrub; and the two rock vignettes (ferns, and a shrub).
	case 0x020022F2: case 0x020022F5: case 0x020022F4: case 0x020023D3: case 0x02002247:
	case 0x0200232C: case 0x02002322: case 0x020022F6:
	case 0x02003065: case 0x0200235F:
	// Earlier art the auditions matched to a retail remaster: the low and short wetland trees, the large swamp tree,
	// the forked weeping tree and the two bent evergreens.
	case 0x020023ED: case 0x020023EF: case 0x020023EE: case 0x020024BE: case 0x020023EA: case 0x020023EB:
	// Same geometry as retail (five retextured: the sparse grass, the world fern, the cave boulder, the palm and
	// the yellow wildflower).
	case 0x02002241: case 0x0200243F: case 0x020023D1: case 0x020023D2: case 0x020023E3:
	case 0x020023F7: case 0x020023F8: case 0x020024B1: case 0x020024B2: case 0x020024BB:
	case 0x020024BC: case 0x02002586: case 0x020025C9: case 0x020025CE: case 0x0200268B:
	case 0x020026C8: case 0x020026C9: case 0x0200271F: case 0x020027A6: case 0x02002847:
	case 0x02002A38: case 0x02002B38: case 0x02002B39: case 0x02002B3A: case 0x02002B3B:
	case 0x02002C68: case 0x02002C69: case 0x02002C6A: case 0x02002C6B: case 0x02002CA4:
	case 0x02002CA5: case 0x02002CA6: case 0x02002D66: case 0x02002D67: case 0x02002D68:
	case 0x02003063: case 0x02003064:
	// Orange groundcover and the amber, pink, purple and vermilion moss blooms.
	// DD renumbered the surfaces but retained the meshes, textures and material settings.
	case 0x020027A5: case 0x02002A37: case 0x02002B2D: case 0x02002B2E: case 0x02002B2F:
	// Marsh: the three weeping snags, the dry, crimson and patch rushes, the cattails, the cycad, and the two
	// parasols and two spires. The same meshes and textures.
	case 0x020030C5: case 0x020030C7: case 0x020030CD:
	case 0x020030C6: case 0x020030CC: case 0x020030D0:
	case 0x020030C4: case 0x020030CB: case 0x020030C9: case 0x020030CF: case 0x020030C8: case 0x020030CE:
		return SetupId - DarkDestinySetupOffset;
	default:
		return FindSpringTree(SetupId) ? SetupId - DarkDestinySetupOffset : 0;
	}
}

void AcDarkDestinyScenery::ApplySpringTree(uint32 SetupId, UInstancedStaticMeshComponent& Component,
	TArrayView<FTransform> VisualTransforms)
{
	const FSpringTree* Tree = FindSpringTree(SetupId);
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	// PresentationSetup identifies the mapping even in Classic and when a remaster fails to
	// load. Only the auditioned asset gets the fit. A fallback keeps its native dimensions.
	if (!Tree || !Mesh)
	{
		return;
	}
	if (Mesh->GetFName() != Tree->MeshName && Mesh->GetName() != Tree->MeshName.ToString() + TEXT("-east"))
	{
		return;
	}
	if (Component.GetInstanceCount() == 0)
	{
		Component.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::SpringPalette, 1.0f);
	}
	for (FTransform& Transform : VisualTransforms)
	{
		Transform.MultiplyScale3D(Tree->Scale);
	}
}

uint32 AcDarkDestinyScenery::FindRetailSetupForWorld(uint32 SetupId)
{
	const uint32 RetailSetup = FindRetailSetup(SetupId);
	return RetailSetup != 0 && AcWorldSet::IsDarkDestinyWorld() ? RetailSetup : 0;
}

uint32 AcDarkDestinyScenery::PresentationSetup(uint32 SetupId)
{
	const uint32 RetailSetup = FindRetailSetupForWorld(SetupId);
	const uint32 Model = RetailSetup != 0 ? RetailSetup : SetupId;
	const uint32 Donor = AcSceneryExactAliases::FindDonor(Model);
	return Donor != 0 ? Donor : Model;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDarkDestinySceneryTest, "Mattekar.WorldArt.DarkDestinyScenery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDarkDestinySceneryTest::RunTest(const FString&)
{
	using namespace AcDarkDestinyScenery;
	TestEqual(TEXT("fir maps to retail"), FindRetailSetup(0x020022D3), 0x020002D3u);
	TestEqual(TEXT("second Setup page maps to retail"), FindRetailSetup(0x02003063), 0x02001063u);
	TestEqual(TEXT("flowering shrub keeps its own art"), FindRetailSetup(0x02002246), 0u);
	TestEqual(TEXT("small flowering shrub keeps its own art"), FindRetailSetup(0x02002240), 0u);
	TestEqual(TEXT("flowering bush keeps its own art"), FindRetailSetup(0x020027A3), 0u);
	TestTrue(TEXT("mapped orange groundcover keeps the ground flower response"),
		AcSeasonVegetation::IsGroundFlower(FindRetailSetup(0x020027A5)));
	TestEqual(TEXT("pink moss bloom keeps its colour"), FindRetailSetup(0x02002B2D), 0x02000B2Du);
	TestTrue(TEXT("mapped marsh rush keeps the standing frost"),
		AcSeasonVegetation::IsWinterResponsiveScenery(FindRetailSetup(0x020030D0)));
	TestEqual(TEXT("marsh parasol maps to retail"), FindRetailSetup(0x020030C9), 0x020010C9u);
	TestTrue(TEXT("mapped marsh cycad keeps the standing frost"),
		AcSeasonVegetation::IsWinterResponsiveScenery(FindRetailSetup(0x020030CB)));
	TestEqual(TEXT("retail Setup is not remapped"), FindRetailSetup(0x020002D3), 0u);
	TestTrue(TEXT("mapped fir keeps the winter response"),
		AcSeasonVegetation::IsWinterResponsiveScenery(FindRetailSetup(0x020022D3)));
	TestTrue(TEXT("mapped green broadleaf gains the winter response"),
		AcSeasonVegetation::IsWinterResponsiveScenery(FindRetailSetup(0x020022F2)));
	TestTrue(TEXT("pinned birch keeps winter cover"),
		AcSeasonVegetation::IsWinterResponsiveScenery(FindRetailSetup(0x0200262B)));

	UInstancedStaticMeshComponent* Trees = NewObject<UInstancedStaticMeshComponent>();
	Trees->NumCustomDataFloats = 3;
	const FVector Anchor(110.0, 205.0, 50.0);
	FTransform Visual(FQuat::Identity, Anchor, FVector(0.8));
	const TArrayView<FTransform> Batch(&Visual, 1);
	Trees->SetStaticMesh(NewObject<UStaticMesh>(Trees));
	ApplySpringTree(0x020022D7, *Trees, Batch);
	TestTrue(TEXT("native fallback keeps placement size"), Visual.GetScale3D().Equals(FVector(0.8)));
	Trees->SetStaticMesh(NewObject<UStaticMesh>(Trees, TEXT("temperate-small-twin-broadleaf")));
	ApplySpringTree(0x020002D7, *Trees, Batch);
	TestTrue(TEXT("retail and fallback leave palette alone"), Trees->GetCustomPrimitiveData().Data.IsEmpty());
	ApplySpringTree(0x020022D7, *Trees, Batch);
	const TArray<float>& PrimitiveData = Trees->GetCustomPrimitiveData().Data;
	constexpr int32 Palette = AcPrimitiveDataSlots::SpringPalette;
	TestTrue(TEXT("early twin pins spring independently of the season"),
		PrimitiveData.IsValidIndex(Palette) && PrimitiveData[Palette] == 1.0f);
	TestTrue(TEXT("fit keeps the root and narrows the crown"),
		Visual.GetTranslation().Equals(Anchor) && Visual.GetScale3D().X < 0.8);
	TestEqual(TEXT("no new instance floats"), Trees->NumCustomDataFloats, 3);

	UInstancedStaticMeshComponent* Alternate = NewObject<UInstancedStaticMeshComponent>();
	Alternate->SetStaticMesh(NewObject<UStaticMesh>(Alternate, TEXT("temperate-twin-trunk-broadleaf-east")));
	Visual = FTransform(FQuat::Identity, Anchor, FVector::OneVector);
	ApplySpringTree(0x02002251, *Alternate, Batch);
	TestTrue(TEXT("early elder alternate retains fit"), Visual.GetTranslation().Equals(Anchor)
		&& Visual.GetScale3D().Equals(FVector(0.38, 0.38, 0.66)));
	const TArray<float>& AlternateData = Alternate->GetCustomPrimitiveData().Data;
	TestTrue(TEXT("alternate elder retains palette"), AlternateData.IsValidIndex(Palette) && AlternateData[Palette] == 1.0f);

	// Retail exact aliases present as their donors (a retail session here: no Dark Destiny mapping applies).
	TestEqual(TEXT("bent evergreen alias presents as the small one, not the large"),
		PresentationSetup(0x020007D9), 0x020003EBu);
	TestTrue(TEXT("alias keeps the conifer dusting"), AcSeasonVegetation::IsDustedConifer(PresentationSetup(0x020007D9)));
	TestEqual(TEXT("fern alias takes the world fern's stand data"), PresentationSetup(0x02001067),
		AcSeasonVegetation::WorldFern);
	TestTrue(TEXT("broadleaf alias sheds in winter"),
		AcSeasonVegetation::IsWinterBroadleaf(PresentationSetup(0x02001C36)));
	TestEqual(TEXT("GfxObj alias presents as its Setup donor"), PresentationSetup(0x01001085), 0x020003E3u);
	TestEqual(TEXT("a donor is itself"), PresentationSetup(0x020003EB), 0x020003EBu);
	TestEqual(TEXT("an unrelated model is itself"), PresentationSetup(0x020003EA), 0x020003EAu);
	return true;
}
#endif
