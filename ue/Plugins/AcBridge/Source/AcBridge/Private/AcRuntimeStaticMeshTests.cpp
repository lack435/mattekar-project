#include "AcRuntimeStaticMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgDetailMesh.h"
#include "Async/Async.h"
#include "Engine/StaticMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"

// A bumpy sheet in two sections whose tangents, UV seams and hard edges differ from corner to corner.
static FAcRuntimeStaticMeshData BuildSheet(int32 Side)
{
	FAcRuntimeStaticMeshData Data;
	for (int32 Row = 0; Row <= Side; ++Row)
	{
		for (int32 Column = 0; Column <= Side; ++Column)
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = FVector3f(Column * 50.0f, Row * 50.0f, 20.0f * FMath::Sin(Row * 1.7f + Column));
			Vertex.Normal = FVector3f(0.2f * FMath::Cos(Row + Column * 1.0f), 0.1f, 1.0f).GetSafeNormal();
			Vertex.Uv = FVector2f(Column * 0.37f, Row * (Column < Side / 2 ? 0.21f : -0.4f));
		}
	}
	for (uint32 Section = 0; Section < 2; ++Section)
	{
		const uint32 First = Data.Indices.Num();
		for (int32 Row = 0; Row < Side; ++Row)
		{
			for (int32 Column = Section * Side / 2; Column < static_cast<int32>(Section + 1) * Side / 2; ++Column)
			{
				const uint32 Corner = Row * (Side + 1) + Column;
				const uint32 Above = Corner + Side + 1;
				Data.Indices.Append({Corner, Corner + 1, Above, Corner + 1, Above + 1, Above});
			}
		}
		Data.Sections.Add({0x08000001u + Section, First, Data.Indices.Num() - First});
	}
	return Data;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeStaticMeshPreparedTest,
	"AcBridge.RuntimeContent.PreparedMeshMatchesTransient",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeStaticMeshPreparedTest::RunTest(const FString&)
{
	// #9650: the slow half of a runtime mesh moved to a worker. What draws must be exactly what drew before.
	UMaterialInterface* const Default = UMaterial::GetDefaultMaterial(MD_Surface);
	UMaterialInterface* const Materials[] = {Default, Default};
	FString Error;
	AcHoltburgDetailMesh::FRenderData Refused;
	TestFalse(TEXT("empty data prepares nothing"), FAcRuntimeStaticMesh::Prepare(FAcRuntimeStaticMeshData(), false, Refused));
	for (const bool bFullPrecisionUVs : {false, true})
	{
		const FAcRuntimeStaticMeshData Data = BuildSheet(40);
		AcHoltburgDetailMesh::FRenderData RenderData;
		const bool bPrepared = Async(EAsyncExecution::ThreadPool, [&Data, &RenderData, bFullPrecisionUVs]()
		{
			return FAcRuntimeStaticMesh::Prepare(Data, bFullPrecisionUVs, RenderData);
		}).Get();
		if (!TestTrue(TEXT("prepares on a worker"), bPrepared)) { return false; }
		const uint64 WithCollision = RenderData.GetBytes();
		const TSharedPtr<AcHoltburgDetailMesh::FCollision, ESPMode::ThreadSafe> Cooked = MoveTemp(RenderData.Collision);
		RenderData.Collision.Reset();
		const uint64 Buffers = RenderData.GetBytes();
		RenderData.Collision = Cooked;
		// Every vertex has at least a position, a tangent basis and a UV.
		TestTrue(TEXT("the pool counts the built buffers"), Buffers >= Data.Vertices.Num() * 24ull + Data.Indices.Num() * 2ull);
		TestTrue(TEXT("and the cooked collision"), WithCollision > Buffers);
		UStaticMesh* const Ours = FAcRuntimeStaticMesh::CreatePrepared(nullptr, MoveTemp(RenderData), Data.Sections, Materials, Error);
		UStaticMesh* const Theirs = FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, Materials, Error, bFullPrecisionUVs);
		if (!TestNotNull(TEXT("the prepared mesh"), Ours) || !TestNotNull(TEXT("the reference mesh"), Theirs)) { return false; }
		const FStaticMeshLODResources& Mine = Ours->GetRenderData()->LODResources[0];
		const FStaticMeshLODResources& Reference = Theirs->GetRenderData()->LODResources[0];
		TestEqual(TEXT("UV precision"), Mine.VertexBuffers.StaticMeshVertexBuffer.GetUseFullPrecisionUVs(),
			Reference.VertexBuffers.StaticMeshVertexBuffer.GetUseFullPrecisionUVs());
		TestTrue(TEXT("bounds"), Ours->GetBounds().GetBox().Equals(Theirs->GetBounds().GetBox(), 0.0));
		if (!TestEqual(TEXT("corners"), Mine.IndexBuffer.GetNumIndices(), Reference.IndexBuffer.GetNumIndices()) ||
			!TestEqual(TEXT("sections"), Mine.Sections.Num(), Reference.Sections.Num()))
		{
			return false;
		}
		int32 Different = 0;
		for (int32 Corner = 0; Corner < Mine.IndexBuffer.GetNumIndices(); ++Corner)
		{
			const uint32 A = Mine.IndexBuffer.GetIndex(Corner);
			const uint32 B = Reference.IndexBuffer.GetIndex(Corner);
			const FStaticMeshVertexBuffer& Left = Mine.VertexBuffers.StaticMeshVertexBuffer;
			const FStaticMeshVertexBuffer& Right = Reference.VertexBuffers.StaticMeshVertexBuffer;
			const bool bSame = Mine.VertexBuffers.PositionVertexBuffer.VertexPosition(A) == Reference.VertexBuffers.PositionVertexBuffer.VertexPosition(B) &&
				Left.VertexTangentX(A) == Right.VertexTangentX(B) && Left.VertexTangentY(A) == Right.VertexTangentY(B) &&
				Left.VertexTangentZ(A) == Right.VertexTangentZ(B) && Left.GetVertexUV(A, 0) == Right.GetVertexUV(B, 0) &&
				Mine.VertexBuffers.ColorVertexBuffer.VertexColor(A) == Reference.VertexBuffers.ColorVertexBuffer.VertexColor(B);
			Different += bSame ? 0 : 1;
		}
		TestEqual(TEXT("corners that draw differently"), Different, 0);
		for (int32 Section = 0; Section < Mine.Sections.Num(); ++Section)
		{
			const FStaticMeshSection& Left = Mine.Sections[Section];
			const FStaticMeshSection& Right = Reference.Sections[Section];
			TestTrue(TEXT("section range, collision and shadow"), Left.MaterialIndex == Right.MaterialIndex && Left.FirstIndex == Right.FirstIndex &&
				Left.NumTriangles == Right.NumTriangles && Left.bEnableCollision == Right.bEnableCollision && Left.bCastShadow == Right.bCastShadow);
			const FStaticMaterial& Slot = Ours->GetStaticMaterials()[Section];
			const FStaticMaterial& ReferenceSlot = Theirs->GetStaticMaterials()[Section];
			TestEqual(TEXT("slot name"), Slot.MaterialSlotName, ReferenceSlot.MaterialSlotName);
			TestEqual(TEXT("slot texture density"), Slot.UVChannelData.LocalUVDensities[0], ReferenceSlot.UVChannelData.LocalUVDensities[0]);
		}
		const UBodySetup* const Body = Ours->GetBodySetup();
		TestTrue(TEXT("a big mesh brings its collision"), Body->bCreatedPhysicsMeshes && Body->TriMeshGeometries.Num() == 1);
		TestTrue(TEXT("the body's settings"), Body->CollisionTraceFlag == Theirs->GetBodySetup()->CollisionTraceFlag &&
			Body->bDoubleSidedGeometry == Theirs->GetBodySetup()->bDoubleSidedGeometry);
	}
	const FAcRuntimeStaticMeshData Small = BuildSheet(2);
	AcHoltburgDetailMesh::FRenderData SmallData;
	TestTrue(TEXT("a small mesh prepares"), FAcRuntimeStaticMesh::Prepare(Small, false, SmallData));
	TestFalse(TEXT("and cooks when asked"), SmallData.Collision.IsValid());
	TestNull(TEXT("a section without a material creates nothing"), FAcRuntimeStaticMesh::CreatePrepared(nullptr, MoveTemp(SmallData),
		Small.Sections, MakeArrayView(Materials, 1), Error));
	return true;
}
#endif
