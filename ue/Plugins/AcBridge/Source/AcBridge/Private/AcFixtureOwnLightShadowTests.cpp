#include "AcRuntimeContentCachePrepare.h"

#include "Math/Box.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

#if WITH_DEV_AUTOMATION_TESTS

// A box of its own surface; bClosed false leaves only the side facing +X.
static void AddBox(AcRuntimeContentCachePrivate::FPreparedBoundMesh& Mesh, const FBox3f& Box, float Luminosity, bool bClosed)
{
	const uint32 FirstVertex = Mesh.Mesh.Vertices.Num();
	const uint32 FirstIndex = Mesh.Mesh.Indices.Num();
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		FAcRuntimeStaticMeshVertex& Vertex = Mesh.Mesh.Vertices.AddDefaulted_GetRef();
		Vertex.Position = FVector3f((Corner & 1) ? Box.Max.X : Box.Min.X, (Corner & 2) ? Box.Max.Y : Box.Min.Y,
			(Corner & 4) ? Box.Max.Z : Box.Min.Z);
		Vertex.Normal = (Vertex.Position - Box.GetCenter()).GetSafeNormal();
		Vertex.Uv = FVector2f((Corner & 1) ? 1.0f : 0.0f, (Corner & 4) ? 1.0f : 0.0f);
	}
	const uint32 Faces[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {0, 1, 5, 4}, {2, 6, 7, 3}, {4, 5, 7, 6}, {0, 2, 3, 1}};
	for (int32 Face = 0; Face < (bClosed ? 6 : 1); ++Face)
	{
		const uint32* const Corners = Faces[Face];
		for (const uint32 Corner : {Corners[0], Corners[1], Corners[2], Corners[0], Corners[2], Corners[3]})
		{
			Mesh.Mesh.Indices.Add(FirstVertex + Corner);
		}
	}
	const uint32 SurfaceId = 0x08000001u + Mesh.Mesh.Sections.Num();
	Mesh.Mesh.Sections.Add({SurfaceId, FirstIndex, Mesh.Mesh.Indices.Num() - FirstIndex});
	AcRuntimeContentCachePrivate::FPreparedMaterial& Material = Mesh.Materials.AddDefaulted_GetRef();
	Material.Binding.SurfaceId = SurfaceId;
	Material.Binding.Luminosity = Luminosity;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFixtureOwnLightShadowTest,
	"Mattekar.Lighting.FixtureGlowLetsItsOwnLightOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFixtureOwnLightShadowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A brazier 4 m tall: a stone pillar under a closed flame, with the light in the flame (#10022).
	const FBox3f Pillar(FVector3f(-40.0f, -40.0f, 0.0f), FVector3f(40.0f, 40.0f, 280.0f));
	const FBox3f Flame(FVector3f(-60.0f, -60.0f, 300.0f), FVector3f(60.0f, 60.0f, 400.0f));
	const FVector3f InFlame = Flame.GetCenter() + FVector3f(3.0f, 5.0f, 2.0f);
	const auto Casts = [&](float FlameLuminosity, bool bClosed, const FVector3f& Light)
	{
		AcRuntimeContentCachePrivate::FPreparedBoundMesh Brazier;
		AddBox(Brazier, Pillar, 0.0f, true);
		AddBox(Brazier, Flame, FlameLuminosity, bClosed);
		AcRuntimeContentCachePrivate::ApplyOwnLightShadowPolicy(MakeArrayView(&Light, 1), Brazier);
		TArray<bool> Result;
		AcHoltburgDetailMesh::FRenderData RenderData;
		if (TestTrue(TEXT("the brazier builds"), FAcRuntimeStaticMesh::Prepare(Brazier.Mesh, false, RenderData)))
		{
			Result.Init(false, 2);
			for (const FStaticMeshSection& Section : RenderData.Mesh->LODResources[0].Sections)
			{
				Result[Section.MaterialIndex] = Section.bCastShadow;
			}
		}
		return Result;
	};
	TestTrue(TEXT("the closed flame lets its light out and the pillar still casts"),
		Casts(1.0f, true, InFlame) == TArray<bool>({true, false}));
	TestTrue(TEXT("an open flame card keeps its shadow"), Casts(1.0f, false, InFlame) == TArray<bool>({true, true}));
	TestTrue(TEXT("a closed housing that does not glow keeps its shadow"), Casts(0.0f, true, InFlame) == TArray<bool>({true, true}));
	TestTrue(TEXT("a flame beside the light keeps its shadow"),
		Casts(1.0f, true, FVector3f(300.0f, 0.0f, 350.0f)) == TArray<bool>({true, true}));
	return true;
}

#endif
