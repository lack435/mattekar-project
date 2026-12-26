#include "AcRuntimeSkeletalMesh.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Tasks/Task.h"

// A two-bone strip of Quads quads along X, every vertex on bone 1, drawn with material slot 0.
static FAcRuntimeSkeletalMeshData AcMakeLodStrip(int32 Quads)
{
	FAcRuntimeSkeletalMeshData Data;
	Data.Bones = {{TEXT("Root"), INDEX_NONE, FTransform::Identity}, {TEXT("Part00"), 0, FTransform::Identity}};
	for (int32 Column = 0; Column <= Quads; ++Column)
	{
		for (int32 Row = 0; Row < 2; ++Row)
		{
			FAcRuntimeSkinnedVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = FVector3f(static_cast<float>(Column), static_cast<float>(Row), 0.0f);
			Vertex.BoneIndex = 1;
		}
	}
	for (int32 Column = 0; Column < Quads; ++Column)
	{
		const uint32 First = static_cast<uint32>(Column * 2);
		Data.Indices.Append({First, First + 2, First + 1, First + 1, First + 2, First + 3});
	}
	return Data;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSkeletalMeshLodTest, "AcBridge.Characters.RuntimeSkeletalLods",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcRuntimeSkeletalMeshLodTest::RunTest(const FString& Parameters)
{
	const FAcRuntimeSkeletalMeshData Detail = AcMakeLodStrip(8);
	const FAcRuntimeSkeletalMeshData Coarse = AcMakeLodStrip(2);
	USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
	FString Error;
	const FAcRuntimeSkeletalMeshLod Lod{&Coarse, 0.3f};
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::BuildWithSkeleton(Detail, TConstArrayView<FAcRuntimeSkeletalMeshLod>(&Lod, 1),
		{}, *Skeleton, Error);
	if (!TestNotNull(*FString::Printf(TEXT("a coarse level builds (%s)"), *Error), Mesh))
	{
		return false;
	}
	TestEqual(TEXT("two levels"), Mesh->GetLODNum(), 2);
	TestEqual(TEXT("two levels of render data"), Mesh->GetResourceForRendering()->LODRenderData.Num(), 2);
	TestEqual(TEXT("the coarse level draws below its screen size"), Mesh->GetLODInfo(1)->ScreenSize.Default, 0.3f);
	TestEqual(TEXT("the coarse level keeps its own triangles"),
		static_cast<int32>(Mesh->GetResourceForRendering()->LODRenderData[1].GetTotalFaces()), 4);
	TestEqual(TEXT("the levels share one material slot"), Mesh->GetMaterials().Num(), 1);

	// #9362: a mesh whose levels were filled on a worker holds each level's vertices, weights and triangles as given.
	FAcRuntimeSkeletalMeshData Fine = AcMakeLodStrip(8);
	for (int32 Index = 0; Index < Fine.Vertices.Num(); ++Index)
	{
		FAcRuntimeSkinnedVertex& Vertex = Fine.Vertices[Index];
		Vertex.UV = FVector2f(Index * 0.0625f, 1.0f - Index * 0.0625f);
		Vertex.BoneWeights[0] = 0.75f;
		Vertex.BoneWeights[1] = 0.25f;
	}
	FAcRuntimeSkeletalMeshData Middle = AcMakeLodStrip(4);
	// The middle level reaches past the finest, so the bounds must cover every level.
	Middle.Vertices[0].Position = FVector3f(-20.0f, 0.0f, 0.0f);
	const FAcRuntimeSkeletalMeshLod Coarser[] = {{&Middle, 0.3f}, {&Coarse, 0.1f}};
	FString WorkerError;
	const TSharedPtr<FAcRuntimeSkeletalPrepared> Prepared = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Fine, &Coarser, &WorkerError]()
	{
		return FAcRuntimeSkeletalMesh::Prepare(Fine, Coarser, WorkerError);
	}).GetResult();
	USkeleton* WorkerSkeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
	USkeletalMesh* Threaded = Prepared ? FAcRuntimeSkeletalMesh::BuildPrepared(Fine, *Prepared, {}, *WorkerSkeleton, WorkerError) : nullptr;
	if (TestNotNull(*FString::Printf(TEXT("levels filled on a worker build (%s)"), *WorkerError), Threaded) &&
		TestEqual(TEXT("with every level"), Threaded->GetResourceForRendering()->LODRenderData.Num(), 3))
	{
		TestTrue(TEXT("bounds cover every level"), Threaded->GetImportedBounds().GetBox().Equals(FBox(FVector(-20, 0, 0), FVector(8, 1, 0))));
		const FAcRuntimeSkeletalMeshData* Levels[] = {&Fine, &Middle, &Coarse};
		const float ScreenSizes[] = {1.0f, 0.3f, 0.1f};
		for (int32 Level = 0; Level < 3; ++Level)
		{
			const FAcRuntimeSkeletalMeshData& Source = *Levels[Level];
			const FSkeletalMeshLODRenderData& Drawn = Threaded->GetResourceForRendering()->LODRenderData[Level];
			TestEqual(FString::Printf(TEXT("level %d screen size"), Level), Threaded->GetLODInfo(Level)->ScreenSize.Default, ScreenSizes[Level]);
			TArray<uint32> Indices;
			Drawn.MultiSizeIndexContainer.GetIndexBuffer(Indices);
			TestTrue(FString::Printf(TEXT("level %d triangles"), Level), Indices == Source.Indices);
			bool bSame = Drawn.GetNumVertices() == static_cast<uint32>(Source.Vertices.Num());
			for (int32 Index = 0; bSame && Index < Source.Vertices.Num(); ++Index)
			{
				const FAcRuntimeSkinnedVertex& Vertex = Source.Vertices[Index];
				const FSkinWeightInfo Weights = Drawn.SkinWeightVertexBuffer.GetVertexSkinWeights(Index);
				bSame = Drawn.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Index) == Vertex.Position &&
					Drawn.StaticVertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Index, 0).Equals(Vertex.UV, 0.001f) &&
					Weights.InfluenceBones[0] == Vertex.BoneIndex &&
					FMath::Abs(Weights.InfluenceWeights[0] / 65535.0f - Vertex.BoneWeights[0]) < 0.005f &&
					FMath::Abs(Weights.InfluenceWeights[1] / 65535.0f - Vertex.BoneWeights[1]) < 0.005f;
			}
			TestTrue(FString::Printf(TEXT("level %d vertices and weights"), Level), bSame);
		}
	}

	// #9608: a mesh nothing reads is marked so that a packaged game frees every buffer's own copy once it is uploaded.
	// The editor keeps the data either way, so what was filled can be compared here.
	for (const bool bKeepGeometry : {true, false})
	{
		const TCHAR* What = bKeepGeometry ? TEXT("kept geometry") : TEXT("geometry to free");
		const TSharedPtr<FAcRuntimeSkeletalPrepared> Filled = FAcRuntimeSkeletalMesh::Prepare(Fine, {}, Error, bKeepGeometry);
		USkeleton* OwnSkeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
		USkeletalMesh* Built = Filled ? FAcRuntimeSkeletalMesh::BuildPrepared(Fine, *Filled, {}, *OwnSkeleton, Error) : nullptr;
		if (!TestNotNull(What, Built))
		{
			return false;
		}
		const FSkeletalMeshLODRenderData& Drawn = Built->GetResourceForRendering()->LODRenderData[0];
		TestEqual(FString::Printf(TEXT("%s: positions"), What),
			Drawn.StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess(), bKeepGeometry);
		TestEqual(FString::Printf(TEXT("%s: tangents and UVs"), What),
			Drawn.StaticVertexBuffers.StaticMeshVertexBuffer.GetAllowCPUAccess(), bKeepGeometry);
		TestEqual(FString::Printf(TEXT("%s: colours"), What),
			Drawn.StaticVertexBuffers.ColorVertexBuffer.GetAllowCPUAccess(), bKeepGeometry);
		TestEqual(FString::Printf(TEXT("%s: weights"), What), Drawn.SkinWeightVertexBuffer.GetNeedsCPUAccess(), bKeepGeometry);
		TestEqual(FString::Printf(TEXT("%s: triangles"), What),
			Drawn.MultiSizeIndexContainer.GetIndexBuffer()->GetNeedsCPUAccess(), bKeepGeometry);
		TestEqual(FString::Printf(TEXT("%s: index size"), What),
			static_cast<int32>(Drawn.MultiSizeIndexContainer.GetDataTypeSize()), static_cast<int32>(sizeof(uint32)));
		TArray<uint32> Indices;
		Drawn.MultiSizeIndexContainer.GetIndexBuffer(Indices);
		TestTrue(FString::Printf(TEXT("%s: the triangles are the source's"), What), Indices == Fine.Indices);
		TestTrue(FString::Printf(TEXT("%s: the colours are white"), What),
			Drawn.StaticVertexBuffers.ColorVertexBuffer.VertexColor(Fine.Vertices.Num() - 1) == FColor::White);
	}

	FAcRuntimeSkeletalMeshData OtherBones = Coarse;
	OtherBones.Bones.Add({TEXT("Part01"), 0, FTransform::Identity});
	const FAcRuntimeSkeletalMeshLod Mismatched{&OtherBones, 0.3f};
	USkeleton* Second = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
	TestNull(TEXT("a level on other bones is refused"), FAcRuntimeSkeletalMesh::BuildWithSkeleton(Detail,
		TConstArrayView<FAcRuntimeSkeletalMeshLod>(&Mismatched, 1), {}, *Second, Error));
	const FAcRuntimeSkeletalMeshLod Larger{&Coarse, 1.5f};
	TestNull(TEXT("a level must draw below the finer one's screen size"), FAcRuntimeSkeletalMesh::BuildWithSkeleton(Detail,
		TConstArrayView<FAcRuntimeSkeletalMeshLod>(&Larger, 1), {}, *Second, Error));
	return true;
}

#endif
