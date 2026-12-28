// Floating-construct Shattered Stone Anatomy (fx-7 bindings): graduated articulated fractured granite
// chunks with reciprocal inner-core bounce lighting, recessed volumetric amber crack-glow cores,
// sparse inner sparks, and velocity-gated falling stone dust (AcCreatureBindings.h).

#include "AcCreaturePilotBindingsInternal.h"
#include "AcCreaturePilotComponent.h"
#include "AcCreaturePilotMaterial.h"
#include "AcBridgeLog.h"
#include "AcHoltburgDetailMesh.h"
#include "AcPresentationFrameDomain.h"
#include "AcWorldPick.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "MeshDescription.h"
#include "ProceduralMeshComponent.h"
#include "UObject/Package.h"

static const TCHAR* const BindingSpherePath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
static const TCHAR* const BindingFilamentMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreatureBinding.M_CreatureBinding");
static const TCHAR* const BindingMagicMoteMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreatureMagicMote.M_CreatureMagicMote");
static const TCHAR* const BindingStoneChipMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreatureStoneChip.M_CreatureStoneChip");
static const TCHAR* const BindingMagmaBridgeMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreatureMagmaBridge.M_CreatureMagmaBridge");
static const TCHAR* const BindingMagmaSpatterMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreatureMagmaSpatter.M_CreatureMagmaSpatter");
static const TCHAR* const BindingStoneDustMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreatureStoneDust.M_CreatureStoneDust");
static const TCHAR* const BindingsWeatherCollectionPath =
	TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather");

// BasicShapes sphere is 100 cm across (radius 50 cm); cleaved procedural stone chip mesh is ~62 cm across.
static constexpr double UnitMeshExtentCm = AcCreatureBindingsInternal::UnitMeshExtentCm;
static constexpr double ChipMeshExtentCm = 62.0;
static constexpr double DustWindAccelerationCm = 140.0;
static constexpr double MaxBindingsDistanceSqCm = 2400.0 * 2400.0;
static constexpr uint32 CorpseWeenieClassId = 21;

static TAutoConsoleVariable<int32> CVarCreatureBindings(
	TEXT("ac.CreatureBindings"), 1,
	TEXT("1 draws authored creatures' fx.json bindings (filaments, orbiting pebbles, falling dust); 0 hides them."));

static TWeakObjectPtr<UStaticMesh> CachedChipMesh;
static TWeakObjectPtr<UStaticMesh> CachedMagmaGlobMesh;

// Lightweight smooth 320-triangle unit icosphere (radius 50 cm, diameter 100 cm) for instanced molten magma globs
// and ground splatter puddles (3x fewer triangles than /Engine/BasicShapes/Sphere).
UStaticMesh* AcCreatureBindingsInternal::GetOrCreateLiquidGlobMesh(UMaterialInterface* FallbackMaterial)
{
	if (UStaticMesh* Existing = CachedMagmaGlobMesh.Get())
	{
		return Existing;
	}
	const double Phi = 0.5 * (1.0 + FMath::Sqrt(5.0));
	TArray<FVector> Verts = {
		{-1, Phi, 0}, {1, Phi, 0}, {-1, -Phi, 0}, {1, -Phi, 0},
		{0, -1, Phi}, {0, 1, Phi}, {0, -1, -Phi}, {0, 1, -Phi},
		{Phi, 0, -1}, {Phi, 0, 1}, {-Phi, 0, -1}, {-Phi, 0, 1}
	};
	for (FVector& V : Verts) { V = V.GetSafeNormal(); }

	struct FTri { int32 A, B, C; };
	TArray<FTri> Faces = {
		{0,11,5}, {0,5,1}, {0,1,7}, {0,7,10}, {0,10,11},
		{1,5,9}, {5,11,4}, {11,10,2}, {10,7,6}, {7,1,8},
		{3,9,4}, {3,4,2}, {3,2,6}, {3,6,8}, {3,8,9},
		{4,9,5}, {2,4,11}, {6,2,10}, {8,6,7}, {9,8,1}
	};
	for (int32 SubPass = 0; SubPass < 2; ++SubPass)
	{
		TMap<uint64, int32> MidCache;
		auto GetMid = [&](int32 I0, int32 I1) -> int32
		{
			const uint64 Key = (static_cast<uint64>(FMath::Min(I0,I1)) << 32) | static_cast<uint64>(FMath::Max(I0,I1));
			if (const int32* Found = MidCache.Find(Key)) { return *Found; }
			const int32 NewIdx = Verts.Add((Verts[I0] + Verts[I1]).GetSafeNormal());
			MidCache.Add(Key,NewIdx);
			return NewIdx;
		};
		TArray<FTri> NextFaces;
		NextFaces.Reserve(Faces.Num() * 4);
		for (const FTri& F : Faces)
		{
			const int32 M01 = GetMid(F.A,F.B);
			const int32 M12 = GetMid(F.B,F.C);
			const int32 M20 = GetMid(F.C,F.A);
			NextFaces.Add({F.A, M01, M20});
			NextFaces.Add({F.B, M12, M01});
			NextFaces.Add({F.C, M20, M12});
			NextFaces.Add({M01, M12, M20});
		}
		Faces = MoveTemp(NextFaces);
	}

	FProcMeshSection Section;
	Section.bEnableCollision = false;
	Section.bSectionVisible = true;
	Section.ProcVertexBuffer.Reserve(Verts.Num());
	Section.ProcIndexBuffer.Reserve(Faces.Num() * 3);
	for (const FVector& UnitDir : Verts)
	{
		FProcMeshVertex& Vertex = Section.ProcVertexBuffer.AddDefaulted_GetRef();
		Vertex.Position = UnitDir * 50.0;
		Vertex.Normal = UnitDir;
		const FVector Ref = (FMath::Abs(UnitDir.Z) < 0.9) ? FVector::UpVector : FVector::ForwardVector;
		Vertex.Tangent = FProcMeshTangent(FVector::CrossProduct(UnitDir,Ref).GetSafeNormal(),false);
		Vertex.UV0 = FVector2D(0.5 + FMath::Atan2(UnitDir.Y,UnitDir.X) / (2.0 * UE_DOUBLE_PI), 0.5 - UnitDir.Z * 0.5);
		Vertex.Color = FColor::White;
	}
	for (const FTri& F : Faces)
	{
		int32 I0 = F.A;
		int32 I1 = F.B;
		int32 I2 = F.C;
		const FVector FaceN = FVector::CrossProduct(Verts[I2] - Verts[I0],Verts[I1] - Verts[I0]);
		if (FVector::DotProduct(FaceN,Verts[I0] + Verts[I1] + Verts[I2]) < 0.0)
		{
			Swap(I1,I2);
		}
		Section.ProcIndexBuffer.Add(static_cast<uint32>(I0));
		Section.ProcIndexBuffer.Add(static_cast<uint32>(I1));
		Section.ProcIndexBuffer.Add(static_cast<uint32>(I2));
	}
	Section.SectionLocalBox = FBox(FVector(-50.0),FVector(50.0));
	FMeshDescription Description;
	if (!AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Section,1),Description)) { return nullptr; }
	AcHoltburgDetailMesh::FRenderData RenderData = AcHoltburgDetailMesh::BuildRenderData(Description,1);
	if (!RenderData.IsValid()) { return nullptr; }
	UMaterialInterface* SlotMaterials[1] = {FallbackMaterial};
	UStaticMesh* Built = AcHoltburgDetailMesh::Create(GetTransientPackage(),MoveTemp(RenderData),SlotMaterials,false);
	CachedMagmaGlobMesh = Built;
	return Built;
}

// Craggy, flat-faceted cleaved granite shard (80 triangles, radius ~50 cm) with outward UE left-handed
// front-facing winding and crisp per-face normals so orbiting chips read as real broken granite splinters.
static UStaticMesh* GetOrCreateStoneChipMesh(UMaterialInterface* FallbackMaterial)
{
	if (UStaticMesh* Existing = CachedChipMesh.Get())
	{
		return Existing;
	}
	const double Phi = 0.5 * (1.0 + FMath::Sqrt(5.0));
	TArray<FVector> Verts = {
		{-1, Phi, 0}, {1, Phi, 0}, {-1, -Phi, 0}, {1, -Phi, 0},
		{0, -1, Phi}, {0, 1, Phi}, {0, -1, -Phi}, {0, 1, -Phi},
		{Phi, 0, -1}, {Phi, 0, 1}, {-Phi, 0, -1}, {-Phi, 0, 1}
	};
	for (FVector& V : Verts) { V = V.GetSafeNormal(); }

	struct FTri { int32 A, B, C; };
	TArray<FTri> Faces = {
		{0,11,5}, {0,5,1}, {0,1,7}, {0,7,10}, {0,10,11},
		{1,5,9}, {5,11,4}, {11,10,2}, {10,7,6}, {7,1,8},
		{3,9,4}, {3,4,2}, {3,2,6}, {3,6,8}, {3,8,9},
		{4,9,5}, {2,4,11}, {6,2,10}, {8,6,7}, {9,8,1}
	};
	// Subdivide twice (20 -> 80 -> 320 triangles) so larger 10-16 cm fractured chunks read as carved granite, not origami.
	for (int32 SubPass = 0; SubPass < 2; ++SubPass)
	{
		TMap<uint64, int32> MidCache;
		auto GetMid = [&](int32 I0, int32 I1) -> int32
		{
			const uint64 Key = (static_cast<uint64>(FMath::Min(I0,I1)) << 32) | static_cast<uint64>(FMath::Max(I0,I1));
			if (const int32* Found = MidCache.Find(Key)) { return *Found; }
			const int32 NewIdx = Verts.Add((Verts[I0] + Verts[I1]).GetSafeNormal());
			MidCache.Add(Key,NewIdx);
			return NewIdx;
		};
		TArray<FTri> NextFaces;
		NextFaces.Reserve(Faces.Num() * 4);
		for (const FTri& F : Faces)
		{
			const int32 M01 = GetMid(F.A,F.B);
			const int32 M12 = GetMid(F.B,F.C);
			const int32 M20 = GetMid(F.C,F.A);
			NextFaces.Add({F.A, M01, M20});
			NextFaces.Add({F.B, M12, M01});
			NextFaces.Add({F.C, M20, M12});
			NextFaces.Add({M01, M12, M20});
		}
		Faces = MoveTemp(NextFaces);
	}
	const TArray<FTri>& SubFaces = Faces;

	// Deterministic jagged rock displacement + angular cleavage planes.
	const FVector CleaveN[4] = {
		FVector(0.68, 0.52, 0.52).GetSafeNormal(),
		FVector(-0.74, 0.34, -0.58).GetSafeNormal(),
		FVector(0.16, -0.84, 0.52).GetSafeNormal(),
		FVector(-0.35, -0.45, -0.82).GetSafeNormal()
	};
	const double CleaveD[4] = {30.0, 32.0, 31.0, 34.0};
	for (FVector& Dir : Verts)
	{
		const double R1 = FMath::Sin(Dir.X * 5.7 + Dir.Y * 3.1 - Dir.Z * 4.3);
		const double R2 = FMath::Cos(Dir.Y * 8.3 - Dir.Z * 6.7 + Dir.X * 2.9);
		const double R3 = FMath::Sin(Dir.Z * 11.1 + Dir.X * 9.4 + Dir.Y * 7.2);
		const double Radius = 44.0 + 11.0 * R1 + 6.5 * R2 + 3.5 * R3;
		FVector P = Dir * Radius;
		for (int32 Plane = 0; Plane < 4; ++Plane)
		{
			const double Dist = FVector::DotProduct(P,CleaveN[Plane]);
			if (Dist > CleaveD[Plane]) { P -= CleaveN[Plane] * (Dist - CleaveD[Plane]); }
		}
		Dir = P;
	}

	// Compute area-weighted smooth vertex normals and blend 55/45 with cleaved face normals so 10-15 cm chunks
	// read as chiseled weathered granite instead of flat-shaded low-poly facets.
	TArray<FVector> SmoothNormals;
	SmoothNormals.Init(FVector::ZeroVector,Verts.Num());
	for (const FTri& F : SubFaces)
	{
		FVector V0 = Verts[F.A];
		FVector V1 = Verts[F.B];
		FVector V2 = Verts[F.C];
		FVector FaceN = FVector::CrossProduct(V2 - V0,V1 - V0);
		if (FVector::DotProduct(FaceN,V0 + V1 + V2) < 0.0) { FaceN = -FaceN; }
		SmoothNormals[F.A] += FaceN;
		SmoothNormals[F.B] += FaceN;
		SmoothNormals[F.C] += FaceN;
	}
	for (FVector& N : SmoothNormals) { N = N.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector); }

	FProcMeshSection Section;
	Section.bEnableCollision = false;
	Section.bSectionVisible = true;
	Section.ProcVertexBuffer.Reserve(SubFaces.Num() * 3);
	Section.ProcIndexBuffer.Reserve(SubFaces.Num() * 3);
	FBox Bounds(ForceInit);
	for (const FTri& F : SubFaces)
	{
		int32 Idx[3] = {F.A, F.B, F.C};
		FVector V0 = Verts[Idx[0]];
		FVector V1 = Verts[Idx[1]];
		FVector V2 = Verts[Idx[2]];
		// UE left-handed front-facing winding: Cross(V2 - V0, V1 - V0) points outward.
		FVector Normal = FVector::CrossProduct(V2 - V0,V1 - V0).GetSafeNormal();
		if (FVector::DotProduct(Normal,V0 + V1 + V2) < 0.0)
		{
			Normal = -Normal;
			Swap(V1,V2);
			Swap(Idx[1],Idx[2]);
		}
		const FVector TangentVec = (V1 - V0).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
		const uint32 BaseIndex = static_cast<uint32>(Section.ProcVertexBuffer.Num());
		const FVector Tri[3] = {V0, V1, V2};
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			FProcMeshVertex& Vertex = Section.ProcVertexBuffer.AddDefaulted_GetRef();
			Vertex.Position = Tri[Corner];
			Vertex.Normal = (SmoothNormals[Idx[Corner]] * 0.55 + Normal * 0.45).GetSafeNormal();
			Vertex.Tangent = FProcMeshTangent(TangentVec,false);
			Vertex.UV0 = FVector2D((Tri[Corner].X + 65.0) / 130.0,(Tri[Corner].Z + 65.0) / 130.0);
			// Pack normalized local 3D position into vertex colour for seamless 3D granite grain in M_CreatureStoneChip.
			Vertex.Color = FColor(
				static_cast<uint8>(FMath::Clamp((Tri[Corner].X + 65.0) / 130.0,0.0,1.0) * 255.0),
				static_cast<uint8>(FMath::Clamp((Tri[Corner].Y + 65.0) / 130.0,0.0,1.0) * 255.0),
				static_cast<uint8>(FMath::Clamp((Tri[Corner].Z + 65.0) / 130.0,0.0,1.0) * 255.0),
				255);
			Bounds += Tri[Corner];
			Section.ProcIndexBuffer.Add(BaseIndex + Corner);
		}
	}
	Section.SectionLocalBox = Bounds;
	FMeshDescription Description;
	if (!AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Section,1),Description)) { return nullptr; }
	AcHoltburgDetailMesh::FRenderData RenderData = AcHoltburgDetailMesh::BuildRenderData(Description,1);
	if (!RenderData.IsValid()) { return nullptr; }
	UMaterialInterface* SlotMaterials[1] = {FallbackMaterial};
	UStaticMesh* Built = AcHoltburgDetailMesh::Create(GetTransientPackage(),MoveTemp(RenderData),SlotMaterials,false);
	CachedChipMesh = Built;
	return Built;
}

UInstancedStaticMeshComponent* AcCreatureBindingsInternal::CreateBindingIsm(UObject* Outer, UStaticMesh* StaticMesh,
	UMaterialInterface* Material, int32 CustomDataFloats)
{
	UInstancedStaticMeshComponent* Mesh = NewObject<UInstancedStaticMeshComponent>(Outer);
	Mesh->SetFlags(RF_Transient);
	Mesh->SetStaticMesh(StaticMesh);
	Mesh->SetMaterial(0,Material);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(false);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetUsingAbsoluteLocation(true);
	Mesh->SetUsingAbsoluteRotation(true);
	Mesh->SetUsingAbsoluteScale(true);
	Mesh->NumCustomDataFloats = CustomDataFloats;
	// An effect on the creature, not its body: never pick geometry (#3517).
	Mesh->ComponentTags.Add(AcWorldPick::NoPickTag);
	Mesh->RegisterComponent();
	Mesh->SetWorldTransform(FTransform::Identity);
	return Mesh;
}

void AcCreatureBindingsInternal::UploadBindingInstances(UInstancedStaticMeshComponent* Mesh, const TArray<FTransform>& Transforms,
	const TArray<float>& CustomData, int32 CustomDataFloats)
{
	if (!Mesh) { return; }
	const int32 Count = Transforms.Num();
	if (Count == 0)
	{
		if (Mesh->GetInstanceCount() > 0) { Mesh->ClearInstances(); }
		Mesh->SetVisibility(false);
		return;
	}
	if (Mesh->GetInstanceCount() == Count)
	{
		Mesh->BatchUpdateInstancesTransforms(0,Transforms,true,false);
	}
	else
	{
		Mesh->ClearInstances();
		Mesh->AddInstances(Transforms,false,true);
	}
	if (CustomDataFloats > 0)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float* Slice = CustomData.GetData() + Index * CustomDataFloats;
			Mesh->SetCustomData(Index,TArrayView<const float>(Slice,CustomDataFloats),Index + 1 == Count);
		}
	}
	else
	{
		Mesh->MarkRenderStateDirty();
	}
	Mesh->SetVisibility(true);
}

UProceduralMeshComponent* AcCreatureBindingsInternal::CreateBridgeMesh(UObject* Outer, UMaterialInterface* Material)
{
	UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Outer);
	Mesh->SetFlags(RF_Transient);
	Mesh->bUseComplexAsSimpleCollision = false;
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(true);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetUsingAbsoluteLocation(true);
	Mesh->SetUsingAbsoluteRotation(true);
	Mesh->SetUsingAbsoluteScale(true);
	Mesh->SetMaterial(0,Material);
	Mesh->ComponentTags.Add(AcWorldPick::NoPickTag);
	Mesh->RegisterComponent();
	Mesh->SetWorldTransform(FTransform::Identity);
	return Mesh;
}

static void UpdateMagmaBridgeMesh(UProceduralMeshComponent* Mesh,
	TConstArrayView<FAcCreatureBindingsSim::FMagmaStrand> Strands, int32& InOutBuiltStrandCount)
{
	if (!Mesh) { return; }
	const int32 StrandCount = Strands.Num();
	if (StrandCount == 0)
	{
		Mesh->SetVisibility(false);
		return;
	}

	static constexpr int32 LengthSegments = 10;
	static constexpr int32 RingsPerStrand = LengthSegments + 1;
	static constexpr int32 RadialSides = 8;
	static constexpr int32 VertsPerRing = RadialSides + 1;
	static constexpr int32 VertsPerStrand = RingsPerStrand * VertsPerRing;
	static constexpr int32 IndicesPerStrand = LengthSegments * RadialSides * 6;

	const int32 TotalVerts = StrandCount * VertsPerStrand;
	TArray<FVector> Positions;
	TArray<FVector> Normals;
	TArray<FVector2D> Uvs;
	TArray<FLinearColor> Colors;
	TArray<FProcMeshTangent> Tangents;
	Positions.SetNumUninitialized(TotalVerts);
	Normals.SetNumUninitialized(TotalVerts);
	Uvs.SetNumUninitialized(TotalVerts);
	Colors.SetNumUninitialized(TotalVerts);
	Tangents.SetNumUninitialized(TotalVerts);

	int32 VertCursor = 0;
	for (const FAcCreatureBindingsSim::FMagmaStrand& Strand : Strands)
	{
		const double FlowScale = FMath::Max(Strand.FlowLengthCm,8.0) / 26.0;
		const float StretchHeat = FMath::Clamp((Strand.Stretch - 0.85f) / 1.15f,0.0f,1.0f);
		const double Time = Strand.ElapsedSeconds;
		const double Phase = static_cast<double>(Strand.Seed) * 6.2831853;

		FVector PrevTangent = (Strand.ControlMid - Strand.Start).GetSafeNormal(UE_SMALL_NUMBER,FVector::DownVector);
		// Derive the tube's initial radial frame from the link's parallel-transported BaseRight so the tube seam
		// never snaps 90 deg when an arm or leg swings past vertical.
		FVector FrameRight = Strand.BaseRight - PrevTangent * FVector::DotProduct(Strand.BaseRight,PrevTangent);
		if (FrameRight.SizeSquared() > 1e-6)
		{
			FrameRight.Normalize();
		}
		else
		{
			const FVector Ref = (FMath::Abs(PrevTangent.Z) < 0.9) ? FVector::UpVector : FVector::ForwardVector;
			FrameRight = FVector::CrossProduct(PrevTangent,Ref).GetSafeNormal();
		}
		FVector FrameForward = FVector::CrossProduct(FrameRight,PrevTangent).GetSafeNormal();
		const FVector BaseRight = FrameRight;
		const FVector BaseForward = FrameForward;
		const double SnakeAmp = FMath::Clamp(Strand.NeckRadiusCm * 0.55 / FMath::Max(static_cast<double>(Strand.Stretch),1.0),
			0.8,3.6);

		for (int32 Ring = 0; Ring < RingsPerStrand; ++Ring)
		{
			const double U = static_cast<double>(Ring) / static_cast<double>(LengthSegments);
			const double InvU = 1.0 - U;
			const double MidWeight = FMath::Sin(UE_DOUBLE_PI * U);
			const FVector SnakeOffset = (BaseRight * FMath::Sin(U * 5.6 - Time * 1.95 + Phase) +
				BaseForward * FMath::Cos(U * 4.4 - Time * 1.45 + Phase * 1.7)) * (SnakeAmp * MidWeight);
			const FVector Center = Strand.Start * (InvU * InvU) +
				Strand.ControlMid * (2.0 * InvU * U) +
				Strand.End * (U * U) + SnakeOffset;
			const FVector Tangent = ((Strand.ControlMid - Strand.Start) * (2.0 * InvU) +
				(Strand.End - Strand.ControlMid) * (2.0 * U)).GetSafeNormal(UE_SMALL_NUMBER,PrevTangent);

			// Parallel-transport the tube frame so swinging limbs never twist-flip the molten bridge.
			const FQuat StepRot = FQuat::FindBetweenNormals(PrevTangent,Tangent);
			FrameRight = (StepRot.RotateVector(FrameRight) - Tangent * FVector::DotProduct(StepRot.RotateVector(FrameRight),Tangent))
				.GetSafeNormal(UE_SMALL_NUMBER,FrameRight);
			FrameForward = FVector::CrossProduct(FrameRight,Tangent).GetSafeNormal();
			PrevTangent = Tangent;

			// Wide molten meniscus flare at both rock exits + viscous hourglass neck + chunky traveling lava globs.
			const double EndFlare = FMath::Pow(FMath::Clamp(1.0 - MidWeight,0.0,1.0),1.45);
			const double BaseRadius = FMath::Lerp(Strand.NeckRadiusCm,Strand.SocketRadiusCm,EndFlare);
			const double Surge1 = FMath::Sin(U * 8.5 - Time * 2.65 + Phase);
			const double Surge2 = FMath::Sin(U * 14.5 - Time * 4.25 + Phase * 2.13);
			const double Bulge = 1.0 + MidWeight * (0.36 * FMath::Max(0.0,Surge1) + 0.18 * Surge2);
			const double RingRadius = FMath::Max(BaseRadius * Bulge,0.35);

			const float NeckHeat = static_cast<float>(FMath::Pow(MidWeight,0.80));
			const FLinearColor VertexColor(NeckHeat,Strand.Seed,StretchHeat,Strand.ThicknessClass);

			for (int32 Side = 0; Side <= RadialSides; ++Side)
			{
				const double SFrac = static_cast<double>(Side) / static_cast<double>(RadialSides);
				const double Theta = SFrac * 2.0 * UE_DOUBLE_PI;
				const double CosT = FMath::Cos(Theta);
				const double SinT = FMath::Sin(Theta);
				// Organic molten cross-section ridges so streams read as lumpy liquid magma, never smooth pipes.
				const double Ridge = 1.0 + 0.18 * MidWeight * FMath::Cos(2.0 * Theta + U * 4.8 - Time * 1.65 + Phase) +
					0.08 * MidWeight * FMath::Sin(3.0 * Theta - U * 6.2 + Time * 2.1 + Phase);
				const FVector OutNormal = (FrameRight * CosT + FrameForward * SinT).GetSafeNormal();
				const FVector Pos = Center + OutNormal * (RingRadius * Ridge);

				Positions[VertCursor] = Pos;
				Normals[VertCursor] = OutNormal;
				Uvs[VertCursor] = FVector2D(SFrac,U * FlowScale);
				Colors[VertCursor] = VertexColor;
				Tangents[VertCursor] = FProcMeshTangent(Tangent,false);
				++VertCursor;
			}
		}
	}

	if (InOutBuiltStrandCount != StrandCount)
	{
		TArray<int32> Triangles;
		Triangles.SetNumUninitialized(StrandCount * IndicesPerStrand);
		int32 TriCursor = 0;
		for (int32 S = 0; S < StrandCount; ++S)
		{
			const int32 BaseV = S * VertsPerStrand;
			for (int32 Ring = 0; Ring < LengthSegments; ++Ring)
			{
				const int32 Row0 = BaseV + Ring * VertsPerRing;
				const int32 Row1 = Row0 + VertsPerRing;
				for (int32 Side = 0; Side < RadialSides; ++Side)
				{
					const int32 V00 = Row0 + Side;
					const int32 V01 = Row0 + Side + 1;
					const int32 V10 = Row1 + Side;
					const int32 V11 = Row1 + Side + 1;
					// UE left-handed front-facing winding verified: Cross(V10 - V00, V01 - V00) points outward.
					Triangles[TriCursor++] = V00;
					Triangles[TriCursor++] = V01;
					Triangles[TriCursor++] = V10;
					Triangles[TriCursor++] = V10;
					Triangles[TriCursor++] = V01;
					Triangles[TriCursor++] = V11;
				}
			}
		}
		Mesh->CreateMeshSection_LinearColor(0,Positions,Triangles,Normals,Uvs,Colors,Tangents,false);
		InOutBuiltStrandCount = StrandCount;
	}
	else
	{
		Mesh->UpdateMeshSection_LinearColor(0,Positions,Normals,Uvs,Colors,Tangents);
	}
	Mesh->SetVisibility(true);
}

static bool IsWithinCreatureBindingDistance(const UAcCreaturePilotComponent& Pilot)
{
	const UWorld* World = Pilot.GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	return !Camera || FVector::DistSquared(Pilot.GetComponentLocation(), Camera->GetCameraLocation()) <= MaxBindingsDistanceSqCm;
}

void UAcCreaturePilotComponent::UpdateBindings(float DeltaTime)
{
	LoadFx();
	if (!Fx || !Fx->Bindings.IsSet() || (BindingLinks.IsEmpty() && BindingWaterRims.IsEmpty()))
	{
		return;
	}
	const FAcCreaturePilotBindings& Config = *Fx->Bindings;
	const auto Frame = Presentation.IsValid() ? Presentation->GetPresentationFrame() : nullptr;
	const bool bDying = Frame.IsValid() && Frame->DyingCreatures.Contains(TargetObjectId);
	const bool bAlive = (TargetClassId != CorpseWeenieClassId) && !bDying;
	if (!bAlive && WaterPose)
	{
		WaterPose.Reset();
		bReviewDirty = true;
	}
	if (!bAlive && !bFailed && IsVisible())
	{
		// Extinguish baked socket glow and eyes on this dying instance alone (never mutate a shared payload MID).
		// Defer cloning while creature review owns slot 0 (contrast overlays); clone from GetMaterial(0) once live
		// so any per-pilot overrides on slot 0 are preserved while unwrapping the shared MID.
		if (!TintMaterial && !bReviewRecording)
		{
			if (UMaterialInstanceDynamic* Cloned = AcCloneCreaturePilotMaterialInstance(GetMaterial(0), this))
			{
				TintMaterial = Cloned;
				SetMaterial(0, TintMaterial);
			}
		}
		if (TintMaterial)
		{
			TintMaterial->SetScalarParameterValue(TEXT("EmissiveStrength"), 0.0f);
		}
	}

	const bool bDraw = IsWithinCreatureBindingDistance(*this) && !bFailed && IsVisible() && !LastPose.IsEmpty() &&
		CVarCreatureBindings.GetValueOnGameThread() != 0;
	if (!bDraw)
	{
		bBindingsLive = false;
		if (BindingFilamentMesh) { BindingFilamentMesh->SetVisibility(false); }
		if (BindingMoteMesh) { BindingMoteMesh->SetVisibility(false); }
		if (BindingPebbleMesh) { BindingPebbleMesh->SetVisibility(false); }
		if (BindingDustMesh) { BindingDustMesh->SetVisibility(false); }
		if (BindingMagmaMesh) { BindingMagmaMesh->SetVisibility(false); }
		if (BindingWaterBasinMesh) { BindingWaterBasinMesh->SetVisibility(false); }
		if (BindingCausticDecal) { BindingCausticDecal->SetVisibility(false); }
		PushWaterAuraSources(GetComponentLocation().Z, false);
		return;
	}

	const double Scale = FMath::Max(GetComponentScale().X,0.05);

	UObject* Outer = GetOwner() ? static_cast<UObject*>(GetOwner()) : static_cast<UObject*>(this);
	const double GroundZCm = GetComponentLocation().Z;

	// The water outlets drive both the surface and the ground impacts.
	if (Config.Style == EAcCreatureBindingStyle::Water)
	{
		if (!bBindingsLive)
		{
			WaterBasinSim.Reset(static_cast<int32>(TargetObjectId));
			bBindingsLive = true;
		}
		UpdateWaterBindings(DeltaTime, Config, Outer, Scale, GroundZCm, bAlive);
		return;
	}

	TArray<FAcCreatureBindingsSim::FLinkPose, TInlineAllocator<FAcCreaturePilotFx::MaxBindingLinks>> LinkPoses;
	for (const FAcCreaturePilotBindingLink& Link : BindingLinks)
	{
		FAcCreatureBindingsSim::FLinkPose& Pose = LinkPoses.AddDefaulted_GetRef();
		Pose.PointA = GetSocketTransform(Link.BoneA,RTS_World).TransformPosition(Link.PositionA);
		Pose.PointB = GetSocketTransform(Link.BoneB,RTS_World).TransformPosition(Link.PositionB);
		Pose.RestLengthCm = Link.RestLengthCm * Scale;
	}

	// Crystal style: whisper-thin prismatic diffraction rays across floating joints + ground-projected rainbow caustics.
	if (Config.Style == EAcCreatureBindingStyle::Crystal)
	{
		UpdateCrystalBindings(DeltaTime, Config, LinkPoses, Outer, Scale, GroundZCm, bAlive);
		return;
	}

	if (BindingCausticDecal) { BindingCausticDecal->SetVisibility(false); }

	TArray<FAcCreatureBindingsSim::FDustSource, TInlineAllocator<FAcCreaturePilotFx::MaxBindingDustPoints>> DustSources;
	for (const FAcCreaturePilotDustPoint& Point : BindingDustPoints)
	{
		FAcCreatureBindingsSim::FDustSource& DustSource = DustSources.AddDefaulted_GetRef();
		DustSource.Position = GetSocketTransform(Point.Bone,RTS_World).TransformPosition(Point.Position);
		DustSource.RadiusCm = Point.RadiusCm;
	}

	if (!bBindingsLive)
	{
		BindingsSim.Reset(LinkPoses,DustSources,Config.PebbleCount,Config.Strands,Scale,
			static_cast<int32>(TargetObjectId),bAlive);
		bBindingsLive = true;
	}
	if (!WeatherCollection)
	{
		WeatherCollection = LoadObject<UMaterialParameterCollection>(nullptr,BindingsWeatherCollectionPath);
	}
	FLinearColor Wind(0.0f,0.0f,0.0f,0.0f);
	if (WeatherCollection && GetWorld())
	{
		if (const UMaterialParameterCollectionInstance* Weather = GetWorld()->GetParameterCollectionInstance(WeatherCollection))
		{
			Weather->GetVectorParameterValue(TEXT("BiomeWind"),Wind);
		}
	}
	const bool bIsMagma = (Config.Style == EAcCreatureBindingStyle::Magma);
	BindingsSim.Step(LinkPoses,DustSources,FVector(Wind.R,Wind.G,0.0) * DustWindAccelerationCm,
		Config.DustRate,Config.PebbleCount,Config.Strands,Scale,DeltaTime,bAlive,bIsMagma,GroundZCm);

	// Magma style: continuous viscous flowing molten-rock bridges with tearing outer threads, plus flung molten
	// lava globs that arc off swinging limbs/snapping threads and splatter/cool on the ground.
	if (bIsMagma)
	{
		if (BindingFilamentMesh) { BindingFilamentMesh->SetVisibility(false); }
		if (BindingMoteMesh) { BindingMoteMesh->SetVisibility(false); }
		if (BindingPebbleMesh) { BindingPebbleMesh->SetVisibility(false); }
		if (Config.Strength > 0.0f)
		{
			if (!BindingMagmaMesh)
			{
				UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr,BindingMagmaBridgeMaterialPath);
				if (BaseMaterial)
				{
					UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(BaseMaterial,Outer);
					Mid->SetScalarParameterValue(TEXT("BridgeGlow"),Config.Strength);
					BindingMagmaMaterial = Mid;
					BindingMagmaMesh = AcCreatureBindingsInternal::CreateBridgeMesh(Outer,Mid);
				}
				else
				{
					UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X: no magma bridge material (%s)"),
						TargetObjectId,BindingMagmaBridgeMaterialPath);
					BindingLinks.Reset();
					return;
				}
			}
			if (BindingMagmaMesh)
			{
				TArray<FAcCreatureBindingsSim::FMagmaStrand> Strands;
				BindingsSim.GetMagmaStrands(Config.WidthCm,Scale,Strands);
				UpdateMagmaBridgeMesh(BindingMagmaMesh,Strands,MagmaBuiltStrandCount);
			}
			TArray<FAcCreatureBindingsSim::FMagmaGlobInstance> Globs;
			BindingsSim.GetMagmaGlobs(Globs);
			if (!Globs.IsEmpty() && !BindingDustMesh)
			{
				UMaterialInterface* SpatterMat = LoadObject<UMaterialInterface>(nullptr,BindingMagmaSpatterMaterialPath);
				UStaticMesh* GlobMesh = SpatterMat ? AcCreatureBindingsInternal::GetOrCreateLiquidGlobMesh(SpatterMat) : nullptr;
				if (GlobMesh && SpatterMat)
				{
					UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(SpatterMat,Outer);
					Mid->SetScalarParameterValue(TEXT("SpatterGlow"),Config.Strength);
					BindingDustMaterial = Mid;
					BindingDustMesh = AcCreatureBindingsInternal::CreateBindingIsm(Outer,GlobMesh,Mid,4);
				}
			}
			if (BindingDustMesh)
			{
				TArray<FTransform> Transforms;
				TArray<float> CustomData;
				Transforms.Reserve(Globs.Num());
				CustomData.Reserve(Globs.Num() * 4);
				for (const FAcCreatureBindingsSim::FMagmaGlobInstance& Glob : Globs)
				{
					Transforms.Emplace(Glob.Rotation,Glob.Center,Glob.ScaleCm / UnitMeshExtentCm);
					CustomData.Add(Glob.Heat);
					CustomData.Add(Glob.Seed);
					CustomData.Add(Glob.Grounded);
					CustomData.Add(Glob.NormalizedAge);
				}
				AcCreatureBindingsInternal::UploadBindingInstances(BindingDustMesh,Transforms,CustomData,4);
			}
		}
		else
		{
			if (BindingMagmaMesh) { BindingMagmaMesh->SetVisibility(false); }
			if (BindingDustMesh) { BindingDustMesh->SetVisibility(false); }
		}
		return;
	}

	// 1. Recessed volumetric amber core puffs shining through the fractured stone seams + sparse inner sparks.
	if (Config.Strength > 0.0f)
	{
		if (!BindingFilamentMesh)
		{
			UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr,BindingSpherePath);
			UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr,BindingFilamentMaterialPath);
			if (Sphere && BaseMaterial)
			{
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(BaseMaterial,Outer);
				Mid->SetVectorParameterValue(TEXT("BindingColour"),Config.Colour);
				Mid->SetScalarParameterValue(TEXT("BindingStrength"),Config.Strength);
				BindingFilamentMaterial = Mid;
				BindingFilamentMesh = AcCreatureBindingsInternal::CreateBindingIsm(Outer,Sphere,Mid,4);
			}
			else
			{
				UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X: no binding core material (%s)"),
					TargetObjectId,BindingFilamentMaterialPath);
				BindingLinks.Reset();
				return;
			}
		}
		if (BindingFilamentMesh)
		{
			TArray<FAcCreatureBindingsSim::FVortexRibbonInstance> CorePuffs;
			BindingsSim.GetVortexRibbons(Config.WidthCm,Scale,CorePuffs);
			TArray<FTransform> Transforms;
			TArray<float> CustomData;
			Transforms.Reserve(CorePuffs.Num());
			CustomData.Reserve(CorePuffs.Num() * 4);
			for (const FAcCreatureBindingsSim::FVortexRibbonInstance& Puff : CorePuffs)
			{
				const double DiameterScale = (2.0 * Puff.RadiusCm) / UnitMeshExtentCm;
				Transforms.Emplace(FQuat::Identity,Puff.Center,FVector(DiameterScale));
				CustomData.Add(Puff.Alpha);
				CustomData.Add(Puff.Seed);
				CustomData.Add(Puff.CoreHeat);
				CustomData.Add(Puff.PulsePhase);
			}
			AcCreatureBindingsInternal::UploadBindingInstances(BindingFilamentMesh,Transforms,CustomData,4);
		}
		if (!BindingMoteMesh)
		{
			UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr,BindingSpherePath);
			UMaterialInterface* MoteMat = LoadObject<UMaterialInterface>(nullptr,BindingMagicMoteMaterialPath);
			if (Sphere && MoteMat)
			{
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(MoteMat,Outer);
				Mid->SetVectorParameterValue(TEXT("MoteColour"),Config.Colour);
				Mid->SetScalarParameterValue(TEXT("MoteStrength"),Config.Strength);
				BindingMoteMaterial = Mid;
				BindingMoteMesh = AcCreatureBindingsInternal::CreateBindingIsm(Outer,Sphere,Mid,2);
			}
			else
			{
				UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X: no magic mote material (%s)"),
					TargetObjectId,BindingMagicMoteMaterialPath);
				BindingLinks.Reset();
				return;
			}
		}
		if (BindingMoteMesh)
		{
			TArray<FAcCreatureBindingsSim::FVortexMoteInstance> Motes;
			BindingsSim.GetVortexMotes(Scale,Motes);
			TArray<FTransform> Transforms;
			TArray<float> CustomData;
			Transforms.Reserve(Motes.Num());
			CustomData.Reserve(Motes.Num() * 2);
			for (const FAcCreatureBindingsSim::FVortexMoteInstance& Mote : Motes)
			{
				const double DiameterScale = (2.0 * Mote.RadiusCm) / UnitMeshExtentCm;
				Transforms.Emplace(FQuat::Identity,Mote.Center,FVector(DiameterScale));
				CustomData.Add(Mote.Alpha);
				CustomData.Add(Mote.Seed);
			}
			AcCreatureBindingsInternal::UploadBindingInstances(BindingMoteMesh,Transforms,CustomData,2);
		}
	}

	TArray<FAcCreatureBindingsSim::FDustInstance> AllDust;
	if (Config.DustRate > 0.0f && !BindingDustPoints.IsEmpty())
	{
		BindingsSim.GetDust(AllDust);
	}

	// 2. Articulated fractured granite chunks forming the shattered joints, plus real 3D falling granite crumbs/grit.
	if (Config.PebbleCount > 0 || !AllDust.IsEmpty())
	{
		if (!BindingPebbleMesh)
		{
			UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr,BindingStoneChipMaterialPath);
			UStaticMesh* ChipMesh = BaseMaterial ? GetOrCreateStoneChipMesh(BaseMaterial) : nullptr;
			if (ChipMesh && BaseMaterial)
			{
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(BaseMaterial,Outer);
				Mid->SetVectorParameterValue(TEXT("PebbleColour"),Config.PebbleColour);
				Mid->SetVectorParameterValue(TEXT("CoreGlowColour"),Config.Colour);
				BindingPebbleMaterial = Mid;
				BindingPebbleMesh = AcCreatureBindingsInternal::CreateBindingIsm(Outer,ChipMesh,Mid,4);
			}
			else
			{
				UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X: no stone chip material (%s)"),
					TargetObjectId,BindingStoneChipMaterialPath);
				BindingLinks.Reset();
				return;
			}
		}
		if (BindingPebbleMesh)
		{
			TArray<FAcCreatureBindingsSim::FPebbleInstance> Chips;
			if (Config.PebbleCount > 0)
			{
				BindingsSim.GetPebbles(Scale,Chips);
			}
			TArray<FTransform> Transforms;
			TArray<float> CustomData;
			Transforms.Reserve(Chips.Num() + AllDust.Num());
			CustomData.Reserve((Chips.Num() + AllDust.Num()) * 4);
			for (const FAcCreatureBindingsSim::FPebbleInstance& Chip : Chips)
			{
				Transforms.Emplace(Chip.Rotation,Chip.Center,Chip.ScaleCm / ChipMeshExtentCm);
				CustomData.Add(Chip.Seed);
				CustomData.Add(static_cast<float>(Chip.CoreGlowLocal.X));
				CustomData.Add(static_cast<float>(Chip.CoreGlowLocal.Y));
				CustomData.Add(static_cast<float>(Chip.CoreGlowLocal.Z));
			}
			for (const FAcCreatureBindingsSim::FDustInstance& Puff : AllDust)
			{
				if (Puff.GritFactor <= 0.5f) { continue; }
				const double Shrink = FMath::Clamp((1.0 - static_cast<double>(Puff.NormalizedAge)) / 0.25,0.0,1.0);
				if (Shrink <= 0.02) { continue; }
				const double D = 2.0 * Puff.RadiusCm * Shrink;
				const double AspectY = 0.62 + 0.34 * FMath::Frac(Puff.Seed * 7.31);
				const double AspectZ = 0.42 + 0.36 * FMath::Frac(Puff.Seed * 13.17);
				const FVector CrumbScale(D / ChipMeshExtentCm, (D * AspectY) / ChipMeshExtentCm,
					(D * AspectZ) / ChipMeshExtentCm);
				const FVector Axis(
					FMath::Sin(Puff.Seed * 19.3),
					FMath::Cos(Puff.Seed * 31.7),
					FMath::Sin(Puff.Seed * 43.1));
				const FQuat Tumble(Axis.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector),Puff.RollRadians);
				Transforms.Emplace(Tumble,Puff.Center,CrumbScale);
				CustomData.Add(Puff.Seed);
				CustomData.Add(0.0f);
				CustomData.Add(0.0f);
				CustomData.Add(0.0f);
			}
			AcCreatureBindingsInternal::UploadBindingInstances(BindingPebbleMesh,Transforms,CustomData,4);
		}
	}

	// 3. F1 velocity-gated lacy stone-powder wisps shedding off undersides (world-space torn haze, non-grit only).
	if (Config.DustRate > 0.0f && !BindingDustPoints.IsEmpty())
	{
		if (!BindingDustMesh)
		{
			UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr,BindingSpherePath);
			UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr,BindingStoneDustMaterialPath);
			if (Sphere && BaseMaterial)
			{
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(BaseMaterial,Outer);
				Mid->SetVectorParameterValue(TEXT("DustColour"),Config.DustColour);
				BindingDustMaterial = Mid;
				BindingDustMesh = AcCreatureBindingsInternal::CreateBindingIsm(Outer,Sphere,Mid,4);
			}
			else
			{
				UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X: no stone dust material (%s)"),
					TargetObjectId,BindingStoneDustMaterialPath);
				BindingDustPoints.Reset();
				return;
			}
		}
		if (BindingDustMesh)
		{
			TArray<FTransform> Transforms;
			TArray<float> CustomData;
			Transforms.Reserve(AllDust.Num());
			CustomData.Reserve(AllDust.Num() * 4);
			for (const FAcCreatureBindingsSim::FDustInstance& Puff : AllDust)
			{
				if (Puff.GritFactor > 0.5f) { continue; }
				const double DiameterScale = (2.0 * Puff.RadiusCm) / UnitMeshExtentCm;
				const FVector PuffScale(DiameterScale, DiameterScale, DiameterScale * 1.15);
				const FQuat Spin(FVector::UpVector,Puff.RollRadians);
				Transforms.Emplace(Spin,Puff.Center,PuffScale);
				CustomData.Add(Puff.NormalizedAge);
				CustomData.Add(Puff.Seed);
				CustomData.Add(Puff.Opacity);
				CustomData.Add(Puff.GritFactor);
			}
			AcCreatureBindingsInternal::UploadBindingInstances(BindingDustMesh,Transforms,CustomData,4);
		}
	}
}

void UAcCreaturePilotComponent::DestroyBindings()
{
	if (BindingFilamentMesh) { BindingFilamentMesh->DestroyComponent(); BindingFilamentMesh = nullptr; }
	if (BindingMoteMesh) { BindingMoteMesh->DestroyComponent(); BindingMoteMesh = nullptr; }
	if (BindingPebbleMesh) { BindingPebbleMesh->DestroyComponent(); BindingPebbleMesh = nullptr; }
	if (BindingDustMesh) { BindingDustMesh->DestroyComponent(); BindingDustMesh = nullptr; }
	if (BindingMagmaMesh) { BindingMagmaMesh->DestroyComponent(); BindingMagmaMesh = nullptr; }
	if (BindingWaterBasinMesh) { BindingWaterBasinMesh->DestroyComponent(); BindingWaterBasinMesh = nullptr; }
	if (BindingCausticDecal) { BindingCausticDecal->DestroyComponent(); BindingCausticDecal = nullptr; }
	BindingFilamentMaterial = nullptr;
	BindingMoteMaterial = nullptr;
	BindingPebbleMaterial = nullptr;
	BindingDustMaterial = nullptr;
	BindingMagmaMaterial = nullptr;
	BindingWaterBasinMaterial = nullptr;
	BindingCausticMaterial = nullptr;
	MagmaBuiltStrandCount = 0;
	WaterBasinBuiltSignature = 0;
	WaterBasinBuffers.TopologySignature = 0;
	bWaterBasinShadersRequested = false;
	CachedWaterAura.Reset();
	CrystalMotionPhase = 0.0f;
	CrystalSmoothLegL = FVector2D::ZeroVector;
	CrystalSmoothLegR = FVector2D::ZeroVector;
	CrystalSmoothArmL = FVector2D::ZeroVector;
	CrystalSmoothArmR = FVector2D::ZeroVector;
	CrystalSmoothTorso = FVector2D::ZeroVector;
	CrystalArmLEnergy = 0.0f;
	CrystalArmREnergy = 0.0f;
	CrystalTorsoEnergy = 0.0f;
	CrystalArmLAngle = 0.7f;
	CrystalArmRAngle = -0.7f;
	CrystalTorsoAngle = 0.0f;
	bHasCrystalLastLocation = false;
	bHasCrystalSmoothState = false;
	bCausticShadersRequested = false;
	bBindingsLive = false;
}
