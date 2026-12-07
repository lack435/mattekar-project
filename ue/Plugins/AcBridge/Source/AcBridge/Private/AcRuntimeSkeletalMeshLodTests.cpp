#include "AcRuntimeSkeletalMesh.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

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
