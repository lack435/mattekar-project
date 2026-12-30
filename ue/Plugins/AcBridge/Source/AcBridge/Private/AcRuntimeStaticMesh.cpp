#include "AcRuntimeStaticMesh.h"

#include "AcHoltburgDetailMesh.h"
#include "AcMeshTextureDensity.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "MeshUVChannelInfo.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/Package.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"

namespace
{
	constexpr uint32 AcsmHeaderBytes = 64;
	constexpr uint32 AcsmSectionBytes = 16;
	constexpr uint32 AcsmVertexBytes = 32;
	constexpr uint32 AcsmMaxVertices = 5000000;
	constexpr uint32 AcsmMaxIndices = 15000000;
	constexpr uint32 AcsmMaxSections = 65536;
	constexpr float AcsmMinimumNormalLengthSquared = 1.0e-12f;

	bool AcsmIsZero(const uint8* Data, uint32 Bytes)
	{
		for (uint32 Index = 0; Index < Bytes; ++Index)
		{
			if (Data[Index] != 0) return false;
		}
		return true;
	}

	uint16 AcsmLittle16(const uint8* Data)
	{
		return static_cast<uint16>(Data[0]) | (static_cast<uint16>(Data[1]) << 8);
	}

	uint32 AcsmLittle32(const uint8* Data)
	{
		return static_cast<uint32>(Data[0]) |
			(static_cast<uint32>(Data[1]) << 8) |
			(static_cast<uint32>(Data[2]) << 16) |
			(static_cast<uint32>(Data[3]) << 24);
	}

	float AcsmFloat(const uint8* Data)
	{
		const uint32 Bits = AcsmLittle32(Data);
		float Value = 0.0f;
		FMemory::Memcpy(&Value, &Bits, sizeof(Value));
		return Value;
	}

	bool AcsmFail(FString& OutError, const FString& Message)
	{
		OutError = Message;
		return false;
	}
}

bool FAcRuntimeStaticMesh::Decode(
	const TArray<uint8>& Payload, FAcRuntimeStaticMeshData& Out, FString& OutError)
{
	Out = {};
	OutError.Reset();
	if (Payload.Num() < static_cast<int32>(AcsmHeaderBytes) ||
		FMemory::Memcmp(Payload.GetData(), "ACSM", 4) != 0)
	{
		return AcsmFail(OutError, TEXT("runtime static mesh header is invalid"));
	}
	const uint8* Header = Payload.GetData();
	const uint32 VertexCount = AcsmLittle32(Header + 20);
	const uint32 IndexCount = AcsmLittle32(Header + 24);
	const uint32 SectionCount = AcsmLittle32(Header + 28);
	const uint32 SectionOffset = AcsmLittle32(Header + 32);
	const uint32 VertexOffset = AcsmLittle32(Header + 36);
	const uint32 IndexOffset = AcsmLittle32(Header + 40);
	if (AcsmLittle16(Header + 4) != 1 || AcsmLittle16(Header + 6) != 0 ||
		AcsmLittle32(Header + 8) != AcsmHeaderBytes ||
		AcsmLittle32(Header + 12) != AcsmSectionBytes ||
		AcsmLittle32(Header + 16) != AcsmVertexBytes || !AcsmIsZero(Header + 44, 20))
	{
		return AcsmFail(OutError, TEXT("runtime static mesh structure is unsupported"));
	}
	if (VertexCount == 0 || VertexCount > AcsmMaxVertices ||
		IndexCount == 0 || IndexCount > AcsmMaxIndices || IndexCount % 3 != 0 ||
		SectionCount == 0 || SectionCount > AcsmMaxSections)
	{
		return AcsmFail(OutError, TEXT("runtime static mesh counts are outside supported bounds"));
	}
	const uint64 ExpectedVertexOffset = AcsmHeaderBytes +
		static_cast<uint64>(SectionCount) * AcsmSectionBytes;
	const uint64 ExpectedIndexOffset = ExpectedVertexOffset +
		static_cast<uint64>(VertexCount) * AcsmVertexBytes;
	const uint64 ExpectedBytes = ExpectedIndexOffset +
		static_cast<uint64>(IndexCount) * sizeof(uint32);
	if (SectionOffset != AcsmHeaderBytes || VertexOffset != ExpectedVertexOffset ||
		IndexOffset != ExpectedIndexOffset || ExpectedBytes != static_cast<uint64>(Payload.Num()))
	{
		return AcsmFail(OutError, TEXT("runtime static mesh extents are invalid"));
	}

	Out.Sections.Reserve(static_cast<int32>(SectionCount));
	uint32 ExpectedFirstIndex = 0;
	uint32 PreviousSurfaceId = 0;
	for (uint32 Number = 0; Number < SectionCount; ++Number)
	{
		const uint8* Source = Header + SectionOffset + Number * AcsmSectionBytes;
		FAcRuntimeStaticMeshSection& Section = Out.Sections.AddDefaulted_GetRef();
		Section.SurfaceId = AcsmLittle32(Source);
		Section.FirstIndex = AcsmLittle32(Source + 4);
		Section.IndexCount = AcsmLittle32(Source + 8);
		if (AcsmLittle32(Source + 12) != 0 || Section.FirstIndex != ExpectedFirstIndex ||
			Section.IndexCount == 0 || Section.IndexCount % 3 != 0 ||
			Section.IndexCount > IndexCount - Section.FirstIndex ||
			(Number > 0 && Section.SurfaceId <= PreviousSurfaceId))
		{
			return AcsmFail(OutError, TEXT("runtime static mesh section table is non-canonical"));
		}
		ExpectedFirstIndex += Section.IndexCount;
		PreviousSurfaceId = Section.SurfaceId;
	}
	if (ExpectedFirstIndex != IndexCount)
	{
		return AcsmFail(OutError, TEXT("runtime static mesh sections do not cover all indices"));
	}

	Out.Vertices.Reserve(static_cast<int32>(VertexCount));
	for (uint32 Number = 0; Number < VertexCount; ++Number)
	{
		const uint8* Source = Header + VertexOffset + Number * AcsmVertexBytes;
		FAcRuntimeStaticMeshVertex& Vertex = Out.Vertices.AddDefaulted_GetRef();
		Vertex.Position = FVector3f(AcsmFloat(Source), AcsmFloat(Source + 4), AcsmFloat(Source + 8));
		Vertex.Normal = FVector3f(AcsmFloat(Source + 12), AcsmFloat(Source + 16), AcsmFloat(Source + 20));
		Vertex.Uv = FVector2f(AcsmFloat(Source + 24), AcsmFloat(Source + 28));
		if (Vertex.Position.ContainsNaN() || Vertex.Normal.ContainsNaN() ||
			Vertex.Uv.ContainsNaN() ||
			Vertex.Normal.SizeSquared() <= AcsmMinimumNormalLengthSquared)
		{
			return AcsmFail(OutError, TEXT("runtime static mesh contains invalid vertex data"));
		}
		Vertex.Normal = Vertex.Normal.GetSafeNormal(AcsmMinimumNormalLengthSquared);
	}
	Out.Indices.Reserve(static_cast<int32>(IndexCount));
	for (uint32 Number = 0; Number < IndexCount; ++Number)
	{
		const uint32 Index = AcsmLittle32(Header + IndexOffset + Number * sizeof(uint32));
		if (Index >= VertexCount)
		{
			return AcsmFail(OutError, TEXT("runtime static mesh index is out of bounds"));
		}
		Out.Indices.Add(Index);
	}
	return true;
}

UObject* FAcRuntimeStaticMesh::RuntimeMeshOuter(const UObject* Owner)
{
	if (Owner != nullptr)
	{
		UWorld* World = Owner->GetWorld();
		return World != nullptr && World->IsGameWorld()
			? static_cast<UObject*>(World) : GetTransientPackage();
	}
	// Ownerless diagnostics only: the first game world, if any.
	if (GEngine != nullptr)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (World != nullptr && World->IsGameWorld())
			{
				return World;
			}
		}
	}
	return GetTransientPackage();
}

UStaticMesh* FAcRuntimeStaticMesh::CreateTransient(
	const UObject* Owner, const FAcRuntimeStaticMeshData& Data,
	UMaterialInterface* Material, FString& OutError)
{
	TArray<UMaterialInterface*> Materials;
	Materials.Init(Material, Data.Sections.Num());
	return CreateTransient(Owner, Data, Materials, OutError);
}

FName FAcRuntimeStaticMesh::SlotName(int32 LodIndex, uint32 SurfaceId)
{
	return LodIndex == 0
		? FName(*FString::Printf(TEXT("surface_0x%08X"), SurfaceId))
		: FName(*FString::Printf(TEXT("lod%d_surface_0x%08X"), LodIndex, SurfaceId));
}

void FAcRuntimeStaticMesh::BuildDescription(const FAcRuntimeStaticMeshData& Data, int32 LodIndex,
	FMeshDescription& Description)
{
	FStaticMeshAttributes Attributes(Description);
	Attributes.Register();
	auto Positions = Attributes.GetVertexPositions();
	auto Normals = Attributes.GetVertexInstanceNormals();
	auto Tangents = Attributes.GetVertexInstanceTangents();
	auto BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
	auto Colors = Attributes.GetVertexInstanceColors();
	auto Uvs = Attributes.GetVertexInstanceUVs();
	auto SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
	Uvs.SetNumChannels(1);
	Description.ReserveNewVertices(Data.Vertices.Num());
	Description.ReserveNewVertexInstances(Data.Indices.Num());
	Description.ReserveNewTriangles(Data.Indices.Num() / 3);
	TArray<FVertexID> VertexIds;
	VertexIds.Reserve(Data.Vertices.Num());
	for (const FAcRuntimeStaticMeshVertex& Source : Data.Vertices)
	{
		const FVertexID VertexId = Description.CreateVertex();
		Positions[VertexId] = Source.Position;
		VertexIds.Add(VertexId);
	}
	TArray<FPolygonGroupID> Groups;
	Groups.Reserve(Data.Sections.Num());
	for (const FAcRuntimeStaticMeshSection& Section : Data.Sections)
	{
		const FPolygonGroupID Group = Description.CreatePolygonGroup();
		SlotNames[Group] = SlotName(LodIndex, Section.SurfaceId);
		Groups.Add(Group);
	}
	for (int32 SectionNumber = 0; SectionNumber < Data.Sections.Num(); ++SectionNumber)
	{
		const FAcRuntimeStaticMeshSection& Section = Data.Sections[SectionNumber];
		for (uint32 Offset = 0; Offset < Section.IndexCount; Offset += 3)
		{
			const uint32 Index0 = Data.Indices[Section.FirstIndex + Offset];
			const uint32 Index1 = Data.Indices[Section.FirstIndex + Offset + 1];
			const uint32 Index2 = Data.Indices[Section.FirstIndex + Offset + 2];
			const FAcRuntimeStaticMeshVertex& Vertex0 = Data.Vertices[Index0];
			const FAcRuntimeStaticMeshVertex& Vertex1 = Data.Vertices[Index1];
			const FAcRuntimeStaticMeshVertex& Vertex2 = Data.Vertices[Index2];
			const FVector3f Edge1 = Vertex1.Position - Vertex0.Position;
			const FVector3f Edge2 = Vertex2.Position - Vertex0.Position;
			const FVector2f Uv1 = Vertex1.Uv - Vertex0.Uv;
			const FVector2f Uv2 = Vertex2.Uv - Vertex0.Uv;
			const float Determinant = Uv1.X * Uv2.Y - Uv1.Y * Uv2.X;
			const FVector3f TriangleTangent = FMath::Abs(Determinant) > UE_SMALL_NUMBER
				? (Edge1 * Uv2.Y - Edge2 * Uv1.Y) / Determinant
				: Edge1;
			const FVector3f TriangleBitangent = FMath::Abs(Determinant) > UE_SMALL_NUMBER
				? (Edge2 * Uv1.X - Edge1 * Uv2.X) / Determinant
				: Edge2;
			TArray<FVertexInstanceID, TFixedAllocator<3>> Triangle;
			for (uint32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 Index = Data.Indices[Section.FirstIndex + Offset + Corner];
				const FAcRuntimeStaticMeshVertex& Source = Data.Vertices[Index];
				const FVertexInstanceID Instance = Description.CreateVertexInstance(VertexIds[Index]);
				Normals[Instance] = Source.Normal;
				FVector3f Tangent = TriangleTangent - Source.Normal *
					FVector3f::DotProduct(Source.Normal, TriangleTangent);
				if (!Tangent.Normalize())
				{
					const FVector3f Up = FMath::Abs(Source.Normal.Z) < 0.99f
						? FVector3f(0, 0, 1) : FVector3f(0, 1, 0);
					Tangent = FVector3f::CrossProduct(Up, Source.Normal).GetSafeNormal();
				}
				Tangents[Instance] = Tangent;
				BinormalSigns[Instance] = FVector3f::DotProduct(
					FVector3f::CrossProduct(Source.Normal, Tangent), TriangleBitangent) < 0.0f
					? -1.0f : 1.0f;
				Colors[Instance] = FVector4f(1, 1, 1, 1);
				Uvs.Set(Instance, 0, Source.Uv);
				Triangle.Add(Instance);
			}
			Description.CreateTriangle(Groups[SectionNumber], Triangle);
		}
	}
	// Match the cooked Interchange path: preserve the authored AC normals, but solve the
	// tangent basis across shared mesh vertices with MikkTSpace instead of retaining the
	// provisional per-triangle tangent above. The provisional values keep every attribute
	// valid while triangles are built; this force-recompute is the authoritative basis.
	FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Description);
	FStaticMeshOperations::ComputeTangentsAndNormals(
		Description, EComputeNTBsFlags::Tangents | EComputeNTBsFlags::UseMikkTSpace |
			EComputeNTBsFlags::IgnoreDegenerateTriangles);
	// No post-MikkTSpace binormal-sign correction. There used to be a blanket
	// `BinormalSigns[Instance] *= -1.0f` here, and it was load-bearing only while the producer
	// reversed the corner order: MikkTSpace reports its sign against the triangle's UV winding,
	// so reversing the corners flipped the reported sign and this undid it. Issue #1426 corrected
	// the corner order in the producer, which removed the thing being compensated -- keeping the
	// flip inverted the basis instead of fixing it.
	//
	// The true handedness does NOT depend on corner order: the tangent/bitangent come from the
	// UV-to-position solve, which is invariant under permuting a triangle's corners (swapping two
	// corners negates both numerator and determinant), and the authored normal is untouched.
	// Measured with `ac.EnvCellShell <cell> faces`, which reports the built LOD0's
	// sign(dot(cross(N, T), B)) per vertex, against the ground truth computed from the ACSM's own
	// positions/UVs/normals: for envcell shape 0x03480000 the ground truth is 87 right-handed /
	// 60 left-handed under BOTH corner orders. With the flip still in, the corrected corpus built
	// 60/87 -- exactly inverted. Without it, 87/60.
}

// Every component of these meshes answers queries with the drawn triangles, from both sides.
static bool ConfigureBody(UStaticMesh& Mesh)
{
	UBodySetup* const BodySetup = Mesh.GetBodySetup();
	if (!BodySetup)
	{
		return false;
	}
	BodySetup->CollisionTraceFlag = CTF_UseComplexAsSimple;
	BodySetup->bDoubleSidedGeometry = true;
	return true;
}

bool FAcRuntimeStaticMesh::Prepare(const FAcRuntimeStaticMeshData& Data, bool bUseFullPrecisionUVs,
	AcHoltburgDetailMesh::FRenderData& OutRenderData)
{
	if (Data.Vertices.IsEmpty() || Data.Indices.IsEmpty() || Data.Sections.IsEmpty())
	{
		return false;
	}
	FMeshDescription Description;
	BuildDescription(Data, 0, Description);
	const FMeshDescription* const Levels[] = {&Description};
	const int32 FirstSlots[] = {0};
	OutRenderData = AcHoltburgDetailMesh::BuildRenderData(Levels, FirstSlots, Data.Sections.Num(),
		AcHoltburgDetailMesh::ECpuCopy::Whole, bUseFullPrecisionUVs);
	if (OutRenderData.IsValid())
	{
		for (FStaticMeshSection& Section : OutRenderData.Mesh->LODResources[0].Sections)
		{
			Section.bCastShadow = Data.Sections[Section.MaterialIndex].bCastShadow;
		}
	}
	// A small mesh cooks in well under a millisecond when a component first asks, and many never collide.
	constexpr int32 LeastTrianglesToCook = 2000;
	if (OutRenderData.IsValid() && Data.Indices.Num() / 3 >= LeastTrianglesToCook)
	{
		AcHoltburgDetailMesh::CookCollision(OutRenderData, 0);
	}
	return OutRenderData.IsValid();
}

UStaticMesh* FAcRuntimeStaticMesh::CreatePrepared(const UObject* Owner, AcHoltburgDetailMesh::FRenderData&& RenderData,
	TConstArrayView<FAcRuntimeStaticMeshSection> Sections, TConstArrayView<UMaterialInterface*> Materials, FString& OutError)
{
	OutError.Reset();
	if (Materials.Num() != Sections.Num() || Materials.Contains(nullptr))
	{
		AcsmFail(OutError, TEXT("runtime static mesh material is unavailable"));
		return nullptr;
	}
	TArray<FName> SlotNames;
	SlotNames.Reserve(Sections.Num());
	for (const FAcRuntimeStaticMeshSection& Section : Sections)
	{
		SlotNames.Add(SlotName(0, Section.SurfaceId));
	}
	UStaticMesh* const Mesh = AcHoltburgDetailMesh::Create(RuntimeMeshOuter(Owner), MoveTemp(RenderData), Materials, true, SlotNames);
	if (!Mesh || !ConfigureBody(*Mesh))
	{
		AcsmFail(OutError, TEXT("runtime static mesh did not build"));
		return nullptr;
	}
	return Mesh;
}

UStaticMesh* FAcRuntimeStaticMesh::CreateTransient(
	const UObject* Owner, const FAcRuntimeStaticMeshData& Data,
	TConstArrayView<UMaterialInterface*> Materials, FString& OutError, bool bUseFullPrecisionUVs)
{
	FAcRuntimeStaticMeshLod Lod;
	Lod.Data = &Data;
	Lod.Materials = TArray<UMaterialInterface*>(Materials);
	return CreateTransient(Owner, MakeArrayView(&Lod, 1), OutError, bUseFullPrecisionUVs);
}

UStaticMesh* FAcRuntimeStaticMesh::CreateTransient(
	const UObject* Owner, TConstArrayView<FAcRuntimeStaticMeshLod> Lods, FString& OutError, bool bUseFullPrecisionUVs)
{
	OutError.Reset();
	if (Lods.IsEmpty() || Lods.Num() > MAX_STATIC_MESH_LODS)
	{
		AcsmFail(OutError, TEXT("runtime static mesh LOD count is unsupported"));
		return nullptr;
	}
	for (int32 LodIndex = 0; LodIndex < Lods.Num(); ++LodIndex)
	{
		const FAcRuntimeStaticMeshLod& Lod = Lods[LodIndex];
		if (!Lod.Data || Lod.Data->Vertices.IsEmpty() || Lod.Data->Indices.IsEmpty() ||
			Lod.Data->Sections.IsEmpty() || Lod.Materials.Num() != Lod.Data->Sections.Num())
		{
			AcsmFail(OutError, TEXT("runtime static mesh data or material mapping is invalid"));
			return nullptr;
		}
		const float Previous = LodIndex > 1 ? Lods[LodIndex - 1].ScreenSize : 1.0f;
		if (LodIndex > 0 && !(Lod.ScreenSize > 0.0f && Lod.ScreenSize < Previous))
		{
			AcsmFail(OutError, TEXT("runtime static mesh LOD screen sizes must fall from LOD to LOD, between 0 and 1"));
			return nullptr;
		}
		for (UMaterialInterface* Material : Lod.Materials)
		{
			if (Material == nullptr)
			{
				AcsmFail(OutError, TEXT("runtime static mesh material is unavailable"));
				return nullptr;
			}
		}
	}
	TArray<FMeshDescription> Descriptions;
	Descriptions.SetNum(Lods.Num());
	for (int32 LodIndex = 0; LodIndex < Lods.Num(); ++LodIndex)
	{
		BuildDescription(*Lods[LodIndex].Data, LodIndex, Descriptions[LodIndex]);
	}
	// Outer = the owner's game world (see RuntimeMeshOuter): without it the packaged player
	// never cooks the complex-as-simple trimesh configured below.
	UStaticMesh* Mesh = NewObject<UStaticMesh>(RuntimeMeshOuter(Owner), NAME_None, RF_Transient);
	for (int32 LodIndex = 0; LodIndex < Lods.Num(); ++LodIndex)
	{
		const FAcRuntimeStaticMeshLod& Lod = Lods[LodIndex];
		for (int32 SectionNumber = 0; SectionNumber < Lod.Data->Sections.Num(); ++SectionNumber)
		{
			FStaticMaterial StaticMaterial(
				Lod.Materials[SectionNumber], SlotName(LodIndex, Lod.Data->Sections[SectionNumber].SurfaceId));
			// The fast build never measures texture density, and a cooked build cannot: the slot
			// carries its section's measured UV density from here, or authored remastered surfaces
			// stream at a fraction of their resolution (#3671). Polygon group N is section N.
			float WeightedDensity = 0.0f;
			float Weight = 0.0f;
			AcMeshTextureDensity::Accumulate(Descriptions[LodIndex], SectionNumber, WeightedDensity, Weight);
			StaticMaterial.UVChannelData = AcMeshTextureDensity::Measured(WeightedDensity, Weight);
			Mesh->GetStaticMaterials().Add(MoveTemp(StaticMaterial));
#if WITH_EDITORONLY_DATA
			// The uncooked editor re-binds every section from this map when the render data initializes
			// (FStaticMeshRenderData::ResolveSectionInfo), and an unmapped section takes the slot of its own
			// index: a later LOD's sections would draw LOD0's materials.
			Mesh->GetSectionInfoMap().Set(LodIndex, SectionNumber,
				FMeshSectionInfo(Mesh->GetStaticMaterials().Num() - 1));
#endif
		}
	}
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bMarkPackageDirty = false;
	Params.bBuildSimpleCollision = false;
	Params.bCommitMeshDescription = false;
	Params.bFastBuild = true;
	if (bUseFullPrecisionUVs)
	{
		Params.PerLODOverrides.SetNum(Lods.Num());
		for (UStaticMesh::FBuildMeshDescriptionsLODParams& LodParams : Params.PerLODOverrides)
		{
			LodParams.bUseFullPrecisionUVs = true;
		}
	}
	// EnableCameraCollision configures these transient meshes as complex-as-simple. Chaos cooks
	// that triangle mesh from LOD0 after the component receives the asset, so the fast-build index
	// buffer must remain CPU-readable. Without this, GetPhysicsTriMeshData fails and every cookless
	// wall/structure silently has no camera, weather, or audio-occlusion collision.
	Params.bAllowCpuAccess = true;
	// Two flags, two checks. The Params flag above only keeps the LOD0 index buffer resident;
	// GetPhysicsTriMeshData first tests the ASSET flag, and in a cooked build (no editor-only
	// data) refuses with "isn't flagged as Allow CPU Access" when it is clear. The editor never
	// takes that branch, so a missing asset flag is invisible until the packaged player has no
	// trimesh collision on any runtime-built mesh (issue #1155). Set it before the build.
	Mesh->bAllowCPUAccess = true;
	TArray<const FMeshDescription*> DescriptionPointers;
	for (const FMeshDescription& Description : Descriptions)
	{
		DescriptionPointers.Add(&Description);
	}
	if (!Mesh->BuildFromMeshDescriptions(DescriptionPointers, Params) ||
		Mesh->GetRenderData() == nullptr || Mesh->GetRenderData()->LODResources.Num() != Lods.Num())
	{
		AcsmFail(OutError, TEXT("runtime static mesh fast build failed"));
		return nullptr;
	}
	for (int32 LodIndex = 0; LodIndex < Lods.Num(); ++LodIndex)
	{
		const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[LodIndex];
		if (Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices() == 0 ||
			Lod.IndexBuffer.GetNumIndices() == 0 || Lod.Sections.IsEmpty())
		{
			AcsmFail(OutError, TEXT("runtime static mesh render buffers are empty"));
			return nullptr;
		}
		for (const FStaticMeshSection& Section : Lod.Sections)
		{
			if (!Mesh->GetStaticMaterials().IsValidIndex(Section.MaterialIndex))
			{
				AcsmFail(OutError, TEXT("runtime static mesh section material mapping is invalid"));
				return nullptr;
			}
		}
		// The fast build spaces LODs by a fixed power series; the caller's thresholds replace it before any
		// component draws the mesh.
		if (LodIndex > 0)
		{
			Mesh->GetRenderData()->ScreenSize[LodIndex].Default = Lods[LodIndex].ScreenSize;
		}
	}
	// BuildFromMeshDescriptions always creates a BodySetup, even when simple collision is disabled.
	// Configure the transient asset once, before any component can create its physics state; the
	// component helper applies the same policy to imported assets and owns per-instance responses.
	if (!ConfigureBody(*Mesh))
	{
		AcsmFail(OutError, TEXT("runtime static mesh body setup is missing"));
		return nullptr;
	}
	return Mesh;
}
