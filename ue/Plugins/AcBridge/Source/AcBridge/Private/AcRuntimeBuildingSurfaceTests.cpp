#include "AcRuntimeContentCachePrepare.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeBuildingSurfaceTest,
	"Mattekar.Distribution.BuildingSurfaceVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeBuildingSurfaceTest::RunTest(const FString&)
{
	AcRuntimeContentCachePrivate::FPreparedBoundMesh Prepared{};
	const uint32 SurfaceTypes[] = { 0x1u, 0x2u, 0x1u, 0x104u };
	for (uint32 SectionIndex = 0; SectionIndex < UE_ARRAY_COUNT(SurfaceTypes); ++SectionIndex)
	{
		const uint32 SurfaceId = 0x08000001u + SectionIndex;
		Prepared.Mesh.Sections.Add({ SurfaceId, SectionIndex * 3, 3 });
		for (uint32 Corner = 0; Corner < 3; ++Corner)
		{
			Prepared.Mesh.Indices.Add(SectionIndex * 3 + Corner);
		}
		AcRuntimeContentCachePrivate::FPreparedMaterial& Material = Prepared.Materials.AddDefaulted_GetRef();
		Material.Binding.SurfaceId = SurfaceId;
		Material.Binding.SurfaceType = SurfaceTypes[SectionIndex];
		Material.Binding.ColorArgb = SectionIndex < 2 ? 0xFF000000u : 0xFFFF0000u;
		Material.TextureIndex = static_cast<int32>(SectionIndex);
	}
	const TArray<uint32> OriginalIndices = Prepared.Mesh.Indices;
	AcRuntimeContentCachePrivate::ApplyBuildingSurfacePolicy(false, Prepared);
	TestEqual(TEXT("ordinary objects keep solid-colour sections"), Prepared.Mesh.Sections.Num(), 4);
	TestTrue(TEXT("ordinary object triangles remain unchanged"), Prepared.Mesh.Indices == OriginalIndices);

	AcRuntimeContentCachePrivate::ApplyBuildingSurfacePolicy(true, Prepared);
	TestEqual(TEXT("building keeps image and clipmap sections"), Prepared.Mesh.Sections.Num(), 2);
	TestTrue(TEXT("helper triangles leave the shared render/collision/meshrep input"),
		Prepared.Mesh.Indices == TArray<uint32>({ 3, 4, 5, 9, 10, 11 }));
	if (Prepared.Mesh.Sections.Num() == 2 && Prepared.Materials.Num() == 2)
	{
		TestEqual(TEXT("black image survives"), Prepared.Mesh.Sections[0].SurfaceId, 0x08000002u);
		TestEqual(TEXT("image offset compacted"), Prepared.Mesh.Sections[0].FirstIndex, 0u);
		TestEqual(TEXT("clipmap offset compacted"), Prepared.Mesh.Sections[1].FirstIndex, 3u);
		TestEqual(TEXT("image binding follows section"), Prepared.Materials[0].Binding.SurfaceId, 0x08000002u);
		TestEqual(TEXT("clipmap binding follows section"), Prepared.Materials[1].Binding.SurfaceId, 0x08000004u);
		TestEqual(TEXT("texture references survive compaction"), Prepared.Materials[1].TextureIndex, 3);
	}
	const TArray<uint32> VisibleIndices = Prepared.Mesh.Indices;
	AcRuntimeContentCachePrivate::ApplyBuildingSurfacePolicy(true, Prepared);
	TestTrue(TEXT("an already drawable building stays unchanged"), Prepared.Mesh.Indices == VisibleIndices);
	TestTrue(TEXT("drawable building has no error"), Prepared.Error.IsEmpty());
	for (AcRuntimeContentCachePrivate::FPreparedMaterial& Material : Prepared.Materials)
	{
		Material.Binding.SurfaceType = 0x1u;
	}
	AcRuntimeContentCachePrivate::ApplyBuildingSurfacePolicy(true, Prepared);
	TestTrue(TEXT("helper-only source produces no visible or collision triangles"), Prepared.Mesh.Indices.IsEmpty());
	TestFalse(TEXT("helper-only source cannot commit an empty mesh"), Prepared.Error.IsEmpty());
	return true;
}

#endif
