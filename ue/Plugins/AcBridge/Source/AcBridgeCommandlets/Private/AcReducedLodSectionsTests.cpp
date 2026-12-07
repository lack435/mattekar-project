// Issues #3419 and #3424: reduced LODs of saved Rendition meshes keep every LOD0 material, so a building
// keeps its stone frames and mortar, and a fern its fronds, at distance. #3548: a mesh marked as authored
// with a surface atlas per LOD draws one atlas of its own at each LOD instead. Saved meshes are held to
// the rule by UAcReducedLodSectionsValidator when they are saved; loading every saved mesh here took the
// editor suite minutes (#4466).

#include "AcReducedLodSections.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcReducedLodSectionsTest,
	"Mattekar.Rendering.Presentation.ReducedLodsKeepSections",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcReducedLodSectionsTest::RunTest(const FString&)
{
	const TArray<FName> Names = {TEXT("GH_stone"), TEXT("GH_mortar"), TEXT("GH_plaster"), TEXT("GH_Distant_Bazaar"),
		TEXT("SHO_Distant_ScribeExterior"), TEXT("SHO_bamboo")};
	const TArray<int32> Full = {0, 1, 2};
	using FLods = TArray<TArray<int32>>;
	TestTrue(TEXT("matching LODs pass"), AcReducedLodSections::Check(TEXT("Probe"), FLods{Full, Full, Full}, Names).IsEmpty());
	TestFalse(TEXT("a dropped section is refused"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{Full, Full, {0, 2}}, Names).IsEmpty());
	TestFalse(TEXT("a stale section map is refused"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{Full, {0, 2, 1}}, Names).IsEmpty());
	TestTrue(TEXT("an authored LOD splitting one material into sections passes"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{{0, 0}, {0, 0, 0}}, Names).IsEmpty());
	TestFalse(TEXT("a stale map reordering a repeated material is refused"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{{0, 1, 0}, {0, 0, 1}}, Names).IsEmpty());
	TestTrue(TEXT("a last-LOD distant proxy passes"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{Full, Full, {3}}, Names).IsEmpty());
	TestTrue(TEXT("a last-LOD Sho distant proxy passes"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{Full, Full, {4}}, Names).IsEmpty());
	TestFalse(TEXT("an ordinary Sho slot is no proxy"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{Full, Full, {5}}, Names).IsEmpty());
	TestFalse(TEXT("a distant proxy before the last LOD is refused"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{Full, {3}, Full}, Names).IsEmpty());
	TestFalse(TEXT("a merged last LOD that is not a proxy is refused"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{Full, Full, {2}}, Names).IsEmpty());
	// Issue #3548: authored LODs with a surface atlas each (the cloud scenery plants), declared per mesh.
	const FLods Atlases{{0}, {1}, {2}, {3}};
	TestFalse(TEXT("per-LOD atlases are refused without the mesh's marker"),
		AcReducedLodSections::Check(TEXT("Probe"), Atlases, Names).IsEmpty());
	TestTrue(TEXT("a marked mesh with an atlas per LOD passes"),
		AcReducedLodSections::Check(TEXT("Probe"), Atlases, Names, true).IsEmpty());
	TestFalse(TEXT("a marked LOD drawing two slots is refused"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{{0}, {1, 2}}, Names, true).IsEmpty());
	TestFalse(TEXT("a marked LOD reusing another LOD's atlas is refused"),
		AcReducedLodSections::Check(TEXT("Probe"), FLods{{0}, {1}, {1}}, Names, true).IsEmpty());

	return true;
}

#endif
