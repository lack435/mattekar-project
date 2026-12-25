#include "AcBiomeDressingDomain.h"
#include "AcTerrainGroundCoverage.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeBlockPlanTest,
	"Mattekar.Biome.AsyncBlockPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeBlockPlanTest::RunTest(const FString&)
{
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests/biome/p0/contracts_v1")));
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("dressing fixture loads"), FFileHelper::LoadFileToArray(
		Bytes, *FPaths::Combine(FixtureDirectory, TEXT("biome_dressing.acbd")))))
	{
		return false;
	}
	FString Error;
	auto Artifact = FAcBiomeDressingArtifact::Parse(Bytes, Error);
	if (!TestTrue(TEXT("dressing fixture parses"), Artifact.IsValid())) { return false; }
	UAcBiomeDressingDomain* Domain = NewObject<UAcBiomeDressingDomain>();
	Domain->Artifact = Artifact;
	for (const TCHAR* Species : {TEXT("species/grass-blade"), TEXT("species/fern-clump")})
	{
		FAcBiomeSpeciesBinding& Binding = Domain->SpeciesBindings.AddDefaulted_GetRef();
		Binding.SpeciesKey = Species;
		Binding.MeshCandidateIdentity = Species;
		Binding.MaterialCandidateIdentity = Species;
		Binding.LodPolicy = TEXT("test-static");
	}
	TestFalse(TEXT("dispatch never blocks for completion"), Domain->EnsureBlockPlanReady(0x0F5A));
	if (!TestTrue(TEXT("worker finishes"), Domain->WaitForBlockPlanForTesting())) { return false; }
	TestTrue(TEXT("current result is admitted"), Domain->EnsureBlockPlanReady(0x0F5A));
	TestTrue(TEXT("worker plan succeeds without UObject bindings"), Domain->ReadyBlockPlan->bSucceeded);
	TestEqual(TEXT("High retains both fixture groups"), Domain->ReadyBlockPlan->Groups.Num(), 2);
	for (const auto& Group : Domain->ReadyBlockPlan->Groups)
	{
		TestNull(TEXT("worker retains no live species binding"), Group.Binding);
		TestTrue(TEXT("worker resolves a valid binding index"),
			Domain->SpeciesBindings.IsValidIndex(Group.BindingIndex));
	}

	// Leave a completed old-generation result in the future, as if quality changed
	// between dispatch and the next domain tick. It must not create High-quality actors.
	Domain->ReadyBlockPlan.Reset();
	Domain->EnsureBlockPlanReady(0x0F5A);
	if (!TestTrue(TEXT("old-generation worker finishes"), Domain->WaitForBlockPlanForTesting())) { return false; }
	Domain->SetBiomeDressingQuality(EAcBiomeDressingQuality::Low);
	TestFalse(TEXT("quality change rejects the old result"), Domain->EnsureBlockPlanReady(0x0F5A));
	if (!TestTrue(TEXT("new-generation worker finishes"), Domain->WaitForBlockPlanForTesting())) { return false; }
	TestTrue(TEXT("new quality result is admitted"), Domain->EnsureBlockPlanReady(0x0F5A));
	TestEqual(TEXT("Low contains only the required Micro group"), Domain->ReadyBlockPlan->Groups.Num(), 1);
	TestEqual(TEXT("result carries the current generation"),
		Domain->ReadyBlockPlan->Generation, Domain->BlockPlanGeneration);

	// A teleport can change the requested block without changing the artifact or quality.
	Domain->ReadyBlockPlan.Reset();
	Domain->EnsureBlockPlanReady(0x0F5B);
	if (!TestTrue(TEXT("outgoing block worker finishes"), Domain->WaitForBlockPlanForTesting())) { return false; }
	TestFalse(TEXT("different location rejects the old result"), Domain->EnsureBlockPlanReady(0x0F5A));
	if (!TestTrue(TEXT("destination worker finishes"), Domain->WaitForBlockPlanForTesting())) { return false; }
	TestTrue(TEXT("destination result is admitted"), Domain->EnsureBlockPlanReady(0x0F5A));
	TestEqual(TEXT("result belongs to destination"), Domain->ReadyBlockPlan->Landblock, 0x0F5Au);
	TestTrue(TEXT("outgoing fail-empty result does not poison destination"), Domain->ReadyBlockPlan->bSucceeded);

	// A provider may explicitly omit even a required Micro species. Missing bindings still
	// fail; only the declared omission suppresses it, before density and group allocation.
	UAcBiomeDressingDomain::FBlockPlanInput Input;
	Input.Landblock = 0x0F5A;
	Input.Artifact = Artifact;
	Input.Quality = EAcBiomeDressingQuality::Ultra;
	Input.SpeciesBindings.Add({TEXT("species/grass-blade"), TEXT("omitted"), TEXT("omitted"), TEXT("omitted"), true});
	Input.SpeciesBindings.Add({TEXT("species/fern-clump"), TEXT("fern"), TEXT("fern"), TEXT("test-static")});
	TArray<UAcBiomeDressingDomain::FGroupPlan> Groups;
	TestTrue(TEXT("declared omission produces a valid plan"), Domain->BuildBlockPlan(Input, Groups, Error));
	TestEqual(TEXT("only the non-omitted species creates a group"), Groups.Num(), 1);
	if (!Groups.IsEmpty())
	{
		TestEqual(TEXT("the remaining group uses the fern binding"), Groups[0].BindingIndex, 1);
	}
	Input.SpeciesBindings[1].bOmitted = true;
	Groups.Reset();
	TestTrue(TEXT("an entirely omitted block is valid and empty"), Domain->BuildBlockPlan(Input, Groups, Error));
	TestTrue(TEXT("omissions allocate no groups"), Groups.IsEmpty());
	Input.SpeciesBindings.RemoveAt(0);
	TestFalse(TEXT("undeclared missing Micro remains an error"), Domain->BuildBlockPlan(Input, Groups, Error));

	// The terrain cutout (#3082) keeps each Micro plant's drawn footprint, not just its root, off a
	// building floor: a 10 m floor whose west wall stands at x = 9000 cm. The east neighbour (#3111)
	// has a floor whose west wall stands 40 cm past the shared edge.
	UAcBiomeDressingDomain::FBlockPlanInput Cutout;
	const auto Floor = [](double West, double East)
	{
		TArray<FVector2D> Triangles;
		const auto AddQuad = [&Triangles](double Left, double Bottom, double Right, double Top)
		{
			Triangles.Append({FVector2D(Left, Bottom), FVector2D(Right, Bottom), FVector2D(Right, Top),
				FVector2D(Left, Bottom), FVector2D(Right, Top), FVector2D(Left, Top)});
		};
		AddQuad(0, 0, 19200, 9000);
		AddQuad(0, 10000, 19200, 19200);
		AddQuad(0, 9000, West, 10000);
		AddQuad(East, 9000, 19200, 10000);
		return MakeShared<const FAcTerrainGroundCoverage>(Triangles);
	};
	Cutout.Ground[1][1] = Floor(9000, 10000);
	Cutout.Ground[2][1] = Floor(40, 1040);
	Cutout.SpeciesBindings.Add({TEXT("species/holtburg-fine-grass"), TEXT("tuft"), TEXT("tuft"), TEXT("test-static"),
		false, 60.0f});
	Cutout.SpeciesBindings.Add({TEXT("species/short-grass"), TEXT("grass"), TEXT("grass"), TEXT("test-static"),
		false, 50.0f});
	const auto MakePlacement = [](const TCHAR* Species, int32 Xcm, double Scale, float FieldScale,
		EAcBiomeDressingLayer Layer = EAcBiomeDressingLayer::Micro)
	{
		FAcBiomeDressingPlacement Placement;
		Placement.SpeciesKey = Species;
		Placement.Layer = Layer;
		Placement.LocalXcm = Xcm;
		Placement.LocalYcm = 9500;
		Placement.ScaleQ16_16 = static_cast<uint32>(Scale * 65536.0);
		Placement.FieldScale = FieldScale;
		return Placement;
	};
	TArray<FAcBiomeDressingPlacement> Rows = {
		MakePlacement(TEXT("species/holtburg-fine-grass"), 8960, 0.5, 1.0f),
		MakePlacement(TEXT("species/holtburg-fine-grass"), 8959, 0.5, 2.0f),
		MakePlacement(TEXT("species/holtburg-fine-grass"), 9500, 1.0, 1.0f, EAcBiomeDressingLayer::Meso),
		MakePlacement(TEXT("species/holtburg-fine-grass"), 8995, 1.0, 1.0f, EAcBiomeDressingLayer::Meso),
		MakePlacement(TEXT("species/unbound-weed"), 8990, 1.0, 1.0f),
		MakePlacement(TEXT("species/holtburg-fine-grass"), 19170, 1.0, 1.0f),
		MakePlacement(TEXT("species/holtburg-fine-grass"), 19190, 1.0, 1.0f)};
	TArray<FAcBiomeDressingPlacement> CompactRows = {
		MakePlacement(TEXT("species/short-grass"), 8980, 1.0, 1.0f),
		MakePlacement(TEXT("species/short-grass"), 8000, 1.0, 1.0f)};
	UAcBiomeDressingDomain::ApplyGroundCutout(Cutout, Rows, CompactRows);
	const auto Kept = [](const TArray<FAcBiomeDressingPlacement>& Placements, int32 Xcm)
	{
		return Placements.ContainsByPredicate([Xcm](const FAcBiomeDressingPlacement& Placement)
			{ return Placement.LocalXcm == Xcm; });
	};
	TestTrue(TEXT("a tuft whose scaled reach stops short of the wall stays"), Kept(Rows, 8960));
	TestFalse(TEXT("a field-scaled tuft that reaches the floor is dropped"), Kept(Rows, 8959));
	TestFalse(TEXT("a shrub rooted on the floor is dropped"), Kept(Rows, 9500));
	TestTrue(TEXT("a shrub against the wall stays"), Kept(Rows, 8995));
	TestTrue(TEXT("a species with no reach tests its root alone"), Kept(Rows, 8990));
	TestTrue(TEXT("an edge tuft that stops short of the neighbour's floor stays"), Kept(Rows, 19170));
	TestFalse(TEXT("an edge tuft that reaches the neighbour's floor is dropped"), Kept(Rows, 19190));
	TestFalse(TEXT("short grass beside the wall is dropped"), Kept(CompactRows, 8980));
	TestTrue(TEXT("short grass in the open stays"), Kept(CompactRows, 8000));
	Domain->DestroyAll();
	return true;
}

#endif
