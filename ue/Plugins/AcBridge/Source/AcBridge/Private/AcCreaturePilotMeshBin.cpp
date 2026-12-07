#include "AcCreaturePilotMeshBin.h"
#include "AcCreaturePayloadMeshBake.h"
#include "AcCreaturePilotPayloadLoads.h"
#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/Function.h"

// One function per structure serializes both ways, so the reader is always the writer's mirror. Loading checks each
// count against its cap and the bytes left before allocating; the structural checks after loading are in Validate.
static constexpr uint8 GAcMeshBinMagic[4] = {'A', 'C', 'P', 'M'};
static constexpr int32 GAcMeshBinMaxBones = AcCreaturePilotSeams::MaxRenderBones;
static constexpr int32 GAcMeshBinMaxVertices = 2000000;
static constexpr int32 GAcMeshBinMaxIndices = 6000000;
static constexpr int32 GAcMeshBinMaxSections = 4096;
static constexpr int32 GAcMeshBinMaxLevels = 8;

/** Count of Array, written or read; false when a loaded count passes Max or the bytes left cannot hold it. */
template <typename ElementType>
static bool AcMeshBinCount(FArchive& Ar, TArray<ElementType>& Array, int32 Max, int64 MinElementBytes)
{
	int32 Count = Array.Num();
	Ar << Count;
	if (Ar.IsLoading())
	{
		if (Ar.IsError() || Count < 0 || Count > Max || int64(Count) * MinElementBytes > Ar.TotalSize() - Ar.Tell())
		{
			Ar.SetError();
			return false;
		}
		Array.SetNum(Count);
	}
	return true;
}

static void AcMeshBinDouble3(FArchive& Ar, FVector& Value)
{
	double X = Value.X, Y = Value.Y, Z = Value.Z;
	Ar << X << Y << Z;
	Value = FVector(X, Y, Z);
}

static void AcMeshBinTransform(FArchive& Ar, FTransform& Value)
{
	FQuat Rotation = Value.GetRotation();
	double QX = Rotation.X, QY = Rotation.Y, QZ = Rotation.Z, QW = Rotation.W;
	Ar << QX << QY << QZ << QW;
	FVector Translation = Value.GetTranslation(), Scale = Value.GetScale3D();
	AcMeshBinDouble3(Ar, Translation);
	AcMeshBinDouble3(Ar, Scale);
	if (Ar.IsLoading())
	{
		Value = FTransform(FQuat(QX, QY, QZ, QW), Translation, Scale);
	}
}

static void AcMeshBinFloat3(FArchive& Ar, FVector3f& Value) { Ar << Value.X << Value.Y << Value.Z; }
static void AcMeshBinFloat2(FArchive& Ar, FVector2f& Value) { Ar << Value.X << Value.Y; }

static void AcMeshBinVertex(FArchive& Ar, FAcRuntimeSkinnedVertex& Vertex)
{
	AcMeshBinFloat3(Ar, Vertex.Position);
	AcMeshBinFloat3(Ar, Vertex.TangentX);
	AcMeshBinFloat3(Ar, Vertex.TangentZ);
	AcMeshBinFloat2(Ar, Vertex.UV);
	AcMeshBinFloat2(Ar, Vertex.UV1);
	uint32 Color = Vertex.Color.DWColor();
	Ar << Color;
	if (Ar.IsLoading()) { Vertex.Color = FColor(Color); }
	Ar << Vertex.BoneIndex << Vertex.AdditionalBoneIndices[0] << Vertex.AdditionalBoneIndices[1] << Vertex.AdditionalBoneIndices[2];
	Ar << Vertex.BoneWeights[0] << Vertex.BoneWeights[1] << Vertex.BoneWeights[2] << Vertex.BoneWeights[3];
	Ar << Vertex.TangentSign;
}

/** A bone name as a byte length and its UTF-8 bytes; a loaded length past the cap or the bytes left is an error before
 *  anything is allocated. The JSON reader allows 64 characters (the seam split adds a "_Seam<N>" suffix). */
static bool AcMeshBinName(FArchive& Ar, FName& Name)
{
	constexpr int32 MaxBytes = 4 * (64 + 16);
	FTCHARToUTF8 Saved(Ar.IsLoading() ? TEXT("") : *Name.ToString());
	uint16 Length = static_cast<uint16>(FMath::Min(Saved.Length(), MaxBytes + 1));
	Ar << Length;
	if (Ar.IsLoading())
	{
		if (Ar.IsError() || Length == 0 || Length > MaxBytes || Length > Ar.TotalSize() - Ar.Tell()) { Ar.SetError(); return false; }
		TArray<UTF8CHAR, TInlineAllocator<MaxBytes>> Bytes;
		Bytes.SetNumUninitialized(Length);
		Ar.Serialize(Bytes.GetData(), Length);
		const FUTF8ToTCHAR Converted(Bytes.GetData(), Length);
		Name = FName(Converted.Length(), Converted.Get());
		return !Ar.IsError();
	}
	Ar.Serialize(const_cast<void*>(static_cast<const void*>(Saved.Get())), Length);
	return true;
}

/** A skeleton: each bone's name, parent and pose. */
static bool AcMeshBinBones(FArchive& Ar, TArray<FAcRuntimeSkeletalBone>& Bones)
{
	if (!AcMeshBinCount(Ar, Bones, GAcMeshBinMaxBones, 2 + 1 + 4 + 10 * 8)) { return false; }
	for (FAcRuntimeSkeletalBone& Bone : Bones)
	{
		if (!AcMeshBinName(Ar, Bone.Name)) { return false; }
		Ar << Bone.ParentIndex;
		AcMeshBinTransform(Ar, Bone.Pose);
	}
	return !Ar.IsError();
}

/** What the fit reads from the authored surface (FAcCreaturePilotSurface): each side's sole and fist samples, then per
 *  bone (none for a humanoid) a byte of rigid flags and the Local part they were measured under. */
static bool AcMeshBinSurface(FArchive& Ar, FAcCreaturePilotSurface& Surface)
{
	for (int32 Side = 0; Side < 2; ++Side)
	{
		// A sole sample is its influence count and at least one influence: a bone and its weighted rest position.
		if (!AcMeshBinCount(Ar, Surface.Soles[Side], GAcMeshBinMaxVertices, 1 + 4 + 4 * 8)) { return false; }
		for (FAcCreaturePilotSurface::FSoleSample& Sample : Surface.Soles[Side])
		{
			uint8 Count = static_cast<uint8>(Sample.Count);
			Ar << Count;
			if (Ar.IsLoading())
			{
				if (Count < 1 || Count > 4) { Ar.SetError(); return false; }
				Sample.Count = Count;
			}
			for (int32 Influence = 0; Influence < Sample.Count; ++Influence)
			{
				FAcCreaturePilotSurface::FSoleInfluence& Entry = Sample.Influences[Influence];
				Ar << Entry.Bone;
				double X = Entry.WeightedPosition.X, Y = Entry.WeightedPosition.Y, Z = Entry.WeightedPosition.Z;
				double W = Entry.WeightedPosition.W;
				Ar << X << Y << Z << W;
				if (Ar.IsLoading()) { Entry.WeightedPosition = FVector4(X, Y, Z, W); }
			}
		}
		if (!AcMeshBinCount(Ar, Surface.Fists[Side], GAcMeshBinMaxVertices, 4 + 12)) { return false; }
		for (FAcCreaturePilotSurface::FFistSample& Sample : Surface.Fists[Side])
		{
			Ar << Sample.Bone;
			AcMeshBinFloat3(Ar, Sample.Position);
		}
	}
	int32 Bones = Surface.Skinned.Num();
	Ar << Bones;
	if (Ar.IsLoading())
	{
		if (Ar.IsError() || Bones < 0 || Bones > GAcMeshBinMaxBones || int64(Bones) * 5 > Ar.TotalSize() - Ar.Tell()) { Ar.SetError(); return false; }
		Surface.Skinned.Init(false, Bones);
		Surface.Blended.Init(false, Bones);
		Surface.PartOfBone.SetNumZeroed(Bones);
	}
	for (int32 Bone = 0; Bone < Bones; ++Bone)
	{
		uint8 Flags = (Surface.Skinned[Bone] ? 1 : 0) | (Surface.Blended.IsValidIndex(Bone) && Surface.Blended[Bone] ? 2 : 0);
		Ar << Flags;
		if (Ar.IsLoading())
		{
			if (Flags > 3) { Ar.SetError(); return false; }
			Surface.Skinned[Bone] = (Flags & 1) != 0;
			Surface.Blended[Bone] = (Flags & 2) != 0;
		}
		int32 Part = Surface.PartOfBone.IsValidIndex(Bone) ? Surface.PartOfBone[Bone] : INDEX_NONE;
		Ar << Part;
		if (Ar.IsLoading()) { Surface.PartOfBone[Bone] = Part; }
	}
	return !Ar.IsError();
}

static bool AcMeshBinMesh(FArchive& Ar, FAcRuntimeSkeletalMeshData& Mesh)
{
	if (!AcMeshBinBones(Ar, Mesh.Bones)) { return false; }
	// A vertex is 84 bytes on disk (positions, tangents, two UVs, colour, four influences, the tangent sign).
	if (!AcMeshBinCount(Ar, Mesh.Vertices, GAcMeshBinMaxVertices, 84)) { return false; }
	for (FAcRuntimeSkinnedVertex& Vertex : Mesh.Vertices) { AcMeshBinVertex(Ar, Vertex); }
	if (!AcMeshBinCount(Ar, Mesh.Indices, GAcMeshBinMaxIndices, 4)) { return false; }
	for (uint32& Index : Mesh.Indices) { Ar << Index; }
	if (!AcMeshBinCount(Ar, Mesh.Sections, GAcMeshBinMaxSections, 20)) { return false; }
	for (FAcRuntimeSkeletalMeshSection& Section : Mesh.Sections)
	{
		Ar << Section.SurfaceId << Section.FirstIndex << Section.IndexCount << Section.MaterialIndex << Section.PartIndex;
	}
	Ar << Mesh.NumTexCoords;
	uint8 bVertexColors = Mesh.bVertexColors ? 1 : 0;
	Ar << bVertexColors;
	Mesh.bVertexColors = bVertexColors != 0;
	return !Ar.IsError();
}

/** Everything every level shares and no level's geometry: the authored skeleton and surface the fit binds, the LOD rule,
 *  the seam split's state, ghosts and cap starts, and the drawn body's bounds basis. A reader of one level needs this
 *  section and that level's chunk only (ADR 0057). */
static bool AcMeshBinShared(FArchive& Ar, FAcCreaturePilotBakedMesh& Baked)
{
	if (!AcMeshBinBones(Ar, Baked.Bones) || !AcMeshBinSurface(Ar, Baked.Surface)) { return false; }
	FAcCharacterLodRule& Lods = Baked.Split.Lods;
	Ar << Lods.RadiusCm;
	TArray<double> ScreenSizes(Lods.MinScreenSizes);
	if (!AcMeshBinCount(Ar, ScreenSizes, GAcMeshBinMaxLevels, 8)) { return false; }
	for (double& Size : ScreenSizes) { Ar << Size; }
	if (Ar.IsLoading()) { Lods.MinScreenSizes = ScreenSizes; }
	if (!AcMeshBinCount(Ar, Baked.Split.Ghosts, GAcMeshBinMaxBones, 8)) { return false; }
	for (FIntPoint& Ghost : Baked.Split.Ghosts) { Ar << Ghost.X << Ghost.Y; }
	if (!AcMeshBinCount(Ar, Baked.Split.CapStarts, GAcMeshBinMaxLevels, 4)) { return false; }
	for (int32& Start : Baked.Split.CapStarts) { Ar << Start; }
	Ar << Baked.Split.AuthoredBones;
	uint8 bSplit = Baked.Split.bSplit ? 1 : 0;
	Ar << bSplit;
	Baked.Split.bSplit = bSplit != 0;
	FAcRuntimeSkeletalBoundsBasis& Basis = Baked.BoundsBasis;
	if (!AcMeshBinCount(Ar, Basis.ParentIndices, GAcMeshBinMaxBones, 4)) { return false; }
	for (int32& Parent : Basis.ParentIndices) { Ar << Parent; }
	if (!AcMeshBinCount(Ar, Basis.ReferencePoses, GAcMeshBinMaxBones, 10 * 8)) { return false; }
	for (FTransform& Pose : Basis.ReferencePoses) { AcMeshBinTransform(Ar, Pose); }
	if (!AcMeshBinCount(Ar, Basis.BoneBoxes, GAcMeshBinMaxBones, 25)) { return false; }
	for (FBox3f& Box : Basis.BoneBoxes)
	{
		AcMeshBinFloat3(Ar, Box.Min);
		AcMeshBinFloat3(Ar, Box.Max);
		uint8 bValid = Box.IsValid ? 1 : 0;
		Ar << bValid;
		Box.IsValid = bValid;
	}
	return !Ar.IsError();
}

/** Bones' names and parents match, in order: the same skeleton. */
static bool AcMeshBinSameSkeleton(TConstArrayView<FAcRuntimeSkeletalBone> Bones, TConstArrayView<FAcRuntimeSkeletalBone> Other)
{
	if (Bones.Num() != Other.Num()) { return false; }
	for (int32 Index = 0; Index < Bones.Num(); ++Index)
	{
		if (Bones[Index].Name != Other[Index].Name || Bones[Index].ParentIndex != Other[Index].ParentIndex) { return false; }
	}
	return true;
}

/** A skeleton posed from: bones in parent order with finite, unit-rotated, unscaled poses. */
static bool AcMeshBinValidateBones(TConstArrayView<FAcRuntimeSkeletalBone> Bones, FString& OutError)
{
	if (Bones.IsEmpty()) { OutError = TEXT("a skeleton is empty"); return false; }
	for (int32 Index = 0; Index < Bones.Num(); ++Index)
	{
		const FAcRuntimeSkeletalBone& Bone = Bones[Index];
		if (Bone.ParentIndex >= Index || Bone.ParentIndex < INDEX_NONE || (Index == 0) != (Bone.ParentIndex == INDEX_NONE))
		{
			OutError = TEXT("a bone's parent does not precede it"); return false;
		}
		// As AcReadCreaturePilotPayload builds and bounds them: a rotation it has normalized (the bake writes it as it is,
		// so anything off unit length past rounding was not baked), a translation within 100 m, no scale.
		if (Bone.Pose.ContainsNaN() || FMath::Abs(Bone.Pose.GetRotation().SizeSquared() - 1.0) > 1e-12 ||
			Bone.Pose.GetTranslation().GetAbsMax() > 10000.0 || !Bone.Pose.GetScale3D().Equals(FVector::OneVector, 0.0))
		{
			OutError = TEXT("a bone's pose is not finite, unit-rotated, unscaled and within 100 m"); return false;
		}
	}
	return true;
}

/** A mesh drawn from: a valid skeleton, finite vertices whose influences and indices are in range, sections inside the
 *  indices. The JSON reader refuses the same non-finite values. */
static bool AcMeshBinValidateMesh(const FAcRuntimeSkeletalMeshData& Mesh, FString& OutError)
{
	if (Mesh.Vertices.Num() < 3 || Mesh.Indices.IsEmpty() || Mesh.Indices.Num() % 3 != 0 ||
		(Mesh.NumTexCoords != 1 && Mesh.NumTexCoords != 2))
	{
		OutError = TEXT("a mesh is empty or malformed"); return false;
	}
	if (!AcMeshBinValidateBones(Mesh.Bones, OutError)) { return false; }
	for (const FAcRuntimeSkinnedVertex& Vertex : Mesh.Vertices)
	{
		if (Vertex.Position.ContainsNaN() || Vertex.TangentX.ContainsNaN() || Vertex.TangentZ.ContainsNaN() ||
			Vertex.UV.ContainsNaN() || Vertex.UV1.ContainsNaN() || !FMath::IsFinite(Vertex.TangentSign))
		{
			OutError = TEXT("a vertex is not finite"); return false;
		}
		// As the JSON reader: within 100 m, unit tangent frames and a tangent sign of +1 or -1.
		if (Vertex.Position.GetAbsMax() > 10000.0f || !FMath::IsNearlyEqual(Vertex.TangentZ.SizeSquared(), 1.0f, 0.01f) ||
			!FMath::IsNearlyEqual(Vertex.TangentX.SizeSquared(), 1.0f, 0.01f) || FMath::Abs(Vertex.TangentSign) != 1.0f)
		{
			OutError = TEXT("a vertex is past 100 m, its tangent frame not unit length or its sign not +1 or -1"); return false;
		}
		for (int32 Slot = 0; Slot < 4; ++Slot)
		{
			if (Vertex.InfluenceBone(Slot) >= Mesh.Bones.Num()) { OutError = TEXT("a vertex weighs a missing bone"); return false; }
			if (!FMath::IsFinite(Vertex.BoneWeights[Slot]) || Vertex.BoneWeights[Slot] < 0.0f)
			{
				OutError = TEXT("a vertex weight is negative or not finite"); return false;
			}
		}
	}
	for (const uint32 Index : Mesh.Indices)
	{
		if (Index >= static_cast<uint32>(Mesh.Vertices.Num())) { OutError = TEXT("an index is past the vertices"); return false; }
	}
	for (const FAcRuntimeSkeletalMeshSection& Section : Mesh.Sections)
	{
		if (uint64(Section.FirstIndex) + Section.IndexCount > uint64(Mesh.Indices.Num()))
		{
			OutError = TEXT("a section is past the indices"); return false;
		}
	}
	return true;
}

/** Baked read from a mesh.bin of LevelsOnDisk levels: all of them, or with bCoarsestOnly its coarsest alone as Render. */
static bool AcMeshBinValidate(const FAcCreaturePilotBakedMesh& Baked, int32 LevelsOnDisk, bool bCoarsestOnly, FString& OutError)
{
	const FAcCreaturePilotSplit& Split = Baked.Split;
	if (!AcMeshBinValidateBones(Baked.Bones, OutError) || !AcMeshBinValidateMesh(Split.Render, OutError)) { return false; }
	// Every level draws on the render skeleton, whose first bones are the authored rig's (the seam split appends ghosts).
	for (const FAcRuntimeSkeletalMeshData& Level : Split.Coarser)
	{
		if (!AcMeshBinValidateMesh(Level, OutError)) { return false; }
		if (!AcMeshBinSameSkeleton(Level.Bones, Split.Render.Bones)) { OutError = TEXT("a coarser level is not on the render bones"); return false; }
	}
	// The authored rig's names as AcReadCreaturePilotPayload admits them: unique, at most 64 characters, never "Part..."
	// (markings read such a name as a Local part index). Seam ghosts add their suffix in the render skeleton only.
	TSet<FName> AuthoredNames;
	for (const FAcRuntimeSkeletalBone& Bone : Baked.Bones)
	{
		bool bAlreadyNamed = false;
		AuthoredNames.Add(Bone.Name, &bAlreadyNamed);
		const FString Name = Bone.Name.ToString();
		if (bAlreadyNamed || Name.Len() > 64 || Name.StartsWith(TEXT("Part")))
		{
			OutError = TEXT("an authored bone name is repeated, longer than 64 characters or starts with Part"); return false;
		}
	}
	const int32 RenderBones = Split.Render.Bones.Num();
	if (Split.AuthoredBones != Baked.Bones.Num() || Split.Ghosts.Num() != RenderBones - Split.AuthoredBones ||
		!AcMeshBinSameSkeleton(TConstArrayView<FAcRuntimeSkeletalBone>(Split.Render.Bones).Left(Split.AuthoredBones), Baked.Bones))
	{
		OutError = TEXT("the seam split does not match its meshes"); return false;
	}
	for (const FIntPoint& Ghost : Split.Ghosts)
	{
		if (Ghost.X < 0 || Ghost.X >= Split.AuthoredBones || Ghost.Y < 0 || Ghost.Y >= Split.AuthoredBones)
		{
			OutError = TEXT("a ghost names a missing bone"); return false;
		}
	}
	// The render skeleton rests as the fit's authored one: its authored bones carry the authored poses, and each ghost
	// rests where its source bone does, relative to the root (as AcCreaturePilotSeams::Split computes it).
	TArray<FTransform> Reference;
	for (int32 Bone = 0; Bone < Split.AuthoredBones; ++Bone)
	{
		const FAcRuntimeSkeletalBone& Authored = Baked.Bones[Bone];
		if (!Split.Render.Bones[Bone].Pose.Equals(Authored.Pose, 0.0))
		{
			OutError = TEXT("a render bone does not rest as its authored bone"); return false;
		}
		Reference.Add(Authored.ParentIndex >= 0 ? Authored.Pose * Reference[Authored.ParentIndex] : Authored.Pose);
	}
	for (int32 Ghost = 0; Ghost < Split.Ghosts.Num(); ++Ghost)
	{
		const FTransform Rest = Reference[Split.Ghosts[Ghost].X].GetRelativeTransform(Reference[0]);
		if (!Split.Render.Bones[Split.AuthoredBones + Ghost].Pose.Equals(Rest, 1e-9))
		{
			OutError = TEXT("a seam ghost does not rest where its source bone does"); return false;
		}
	}
	// The surface facts name authored bones, with finite rest positions (FAcCreaturePilotSurface::Measure).
	const FAcCreaturePilotSurface& Surface = Baked.Surface;
	bool bSurfaceValid = (Surface.Skinned.IsEmpty() || Surface.Skinned.Num() == Split.AuthoredBones) &&
		Surface.Blended.Num() == Surface.Skinned.Num() && Surface.PartOfBone.Num() == Surface.Skinned.Num();
	for (const int32 Part : Surface.PartOfBone)
	{
		// bones.json's range (AcReadCreaturePilotBoneMap).
		bSurfaceValid = bSurfaceValid && Part >= 0 && Part < 64;
	}
	for (int32 Side = 0; bSurfaceValid && Side < 2; ++Side)
	{
		for (const FAcCreaturePilotSurface::FSoleSample& Sample : Surface.Soles[Side])
		{
			for (int32 Influence = 0; bSurfaceValid && Influence < Sample.Count; ++Influence)
			{
				const FAcCreaturePilotSurface::FSoleInfluence& Entry = Sample.Influences[Influence];
				bSurfaceValid = Entry.Bone >= 0 && Entry.Bone < Split.AuthoredBones && !Entry.WeightedPosition.ContainsNaN() &&
					Entry.WeightedPosition.W > 0.0 && Entry.WeightedPosition.W <= 1.0;
			}
			if (!bSurfaceValid) { break; }
		}
		for (const FAcCreaturePilotSurface::FFistSample& Sample : Surface.Fists[Side])
		{
			bSurfaceValid = bSurfaceValid && Sample.Bone >= 0 && Sample.Bone < Split.AuthoredBones && !Sample.Position.ContainsNaN() &&
				Sample.Position.GetAbsMax() <= 10000.0f;
		}
	}
	if (!bSurfaceValid) { OutError = TEXT("the surface facts name a missing bone or are not finite"); return false; }
	// A cap start per level on disk, each inside the vertices of a level read.
	bool bCapsValid = Split.CapStarts.Num() == LevelsOnDisk && Split.Coarser.Num() + 1 == (bCoarsestOnly ? 1 : LevelsOnDisk);
	for (int32 Level = 0; bCapsValid && Level < Split.CapStarts.Num(); ++Level)
	{
		const FAcRuntimeSkeletalMeshData* LevelMesh = bCoarsestOnly ? (Level == LevelsOnDisk - 1 ? &Split.Render : nullptr)
			: Level == 0 ? &Split.Render : &Split.Coarser[Level - 1];
		bCapsValid = Split.CapStarts[Level] >= 0 && (!LevelMesh || Split.CapStarts[Level] <= LevelMesh->Vertices.Num());
	}
	if (!bCapsValid) { OutError = TEXT("the cap starts do not match the levels"); return false; }
	// As lods.json is read (AcCharacterLod::ReadRule): a positive radius, positive non-increasing floors, one a level.
	const FAcCharacterLodRule& Lods = Split.Lods;
	bool bLodsValid = Lods.MinScreenSizes.Num() == LevelsOnDisk - 1 &&
		(Lods.MinScreenSizes.IsEmpty() || (FMath::IsFinite(Lods.RadiusCm) && Lods.RadiusCm > 0));
	for (int32 Level = 0; bLodsValid && Level < Lods.MinScreenSizes.Num(); ++Level)
	{
		const double Size = Lods.MinScreenSizes[Level];
		bLodsValid = FMath::IsFinite(Size) && Size > 0 && (Level == 0 || Size <= Lods.MinScreenSizes[Level - 1]);
	}
	if (!bLodsValid) { OutError = TEXT("the LOD rule does not match the levels"); return false; }
	// The basis is FAcRuntimeSkeletalMesh::MakeBoundsBasis of the render level: its bones' parents and poses, bone by bone.
	const FAcRuntimeSkeletalBoundsBasis& Basis = Baked.BoundsBasis;
	bool bBasisValid = Basis.ParentIndices.Num() == RenderBones && Basis.ReferencePoses.Num() == RenderBones &&
		Basis.BoneBoxes.Num() == RenderBones;
	for (int32 Bone = 0; bBasisValid && Bone < RenderBones; ++Bone)
	{
		const FAcRuntimeSkeletalBone& Render = Split.Render.Bones[Bone];
		const FBox3f& Box = Basis.BoneBoxes[Bone];
		bBasisValid = Basis.ParentIndices[Bone] == Render.ParentIndex && Basis.ReferencePoses[Bone].Equals(Render.Pose, 0.0) &&
			(!Box.IsValid || (!Box.Min.ContainsNaN() && !Box.Max.ContainsNaN()));
	}
	if (!bBasisValid) { OutError = TEXT("the bounds basis does not match the render bones"); return false; }
	return true;
}

void AcCreaturePilotMeshBin::Write(const FAcCreaturePilotBakedMesh& Mesh, TArray<uint8>& OutBytes)
{
	// Serializing is symmetric and takes a mutable reference; writing reads the copy only.
	FAcCreaturePilotBakedMesh Copy = Mesh;
	TArray<uint8> Shared;
	{
		FMemoryWriter Ar(Shared);
		AcMeshBinShared(Ar, Copy);
	}
	// Levels coarsest first: the last coarser level, ..., the first, then the detail (render) level.
	TArray<FAcRuntimeSkeletalMeshData*> Levels;
	for (int32 Level = Copy.Split.Coarser.Num() - 1; Level >= 0; --Level) { Levels.Add(&Copy.Split.Coarser[Level]); }
	Levels.Add(&Copy.Split.Render);
	TArray<TArray<uint8>> Chunks;
	for (FAcRuntimeSkeletalMeshData* Level : Levels)
	{
		FMemoryWriter Ar(Chunks.AddDefaulted_GetRef());
		AcMeshBinMesh(Ar, *Level);
	}
	const uint64 HeaderBytes = 4 + 4 + 4 + 4 + 16 + 16 * uint64(Chunks.Num());
	OutBytes.Reset();
	FMemoryWriter Ar(OutBytes);
	uint8 Magic[4] = {GAcMeshBinMagic[0], GAcMeshBinMagic[1], GAcMeshBinMagic[2], GAcMeshBinMagic[3]};
	Ar.Serialize(Magic, 4);
	uint32 Format = FormatVersion, Reader = ReaderVersion, LevelCount = Chunks.Num();
	Ar << Format << Reader << LevelCount;
	uint64 SharedOffset = HeaderBytes, SharedSize = Shared.Num();
	Ar << SharedOffset << SharedSize;
	uint64 Offset = SharedOffset + SharedSize;
	for (TArray<uint8>& Chunk : Chunks)
	{
		uint64 ChunkOffset = Offset, ChunkSize = Chunk.Num();
		Ar << ChunkOffset << ChunkSize;
		Offset += ChunkSize;
	}
	Ar.Serialize(Shared.GetData(), Shared.Num());
	for (TArray<uint8>& Chunk : Chunks) { Ar.Serialize(Chunk.GetData(), Chunk.Num()); }
}

/** The bytes at Offset..Offset+Size of a mesh.bin, into OutBytes; false when they are not all there. */
using FAcMeshBinSource = TFunctionRef<bool(uint64 Offset, uint64 Size, TArray<uint8>& OutBytes)>;

/** A mesh.bin of TotalSize bytes from Source: every level, or with bCoarsestOnly the header, the shared section and the
 *  coarsest level's chunk alone, which becomes Render (ADR 0057 Far). */
static bool AcMeshBinReadFrom(FAcMeshBinSource Source, uint64 TotalSize, bool bCoarsestOnly, FAcCreaturePilotBakedMesh& Out,
	FString& OutError)
{
	using namespace AcCreaturePilotMeshBin;
	Out = FAcCreaturePilotBakedMesh();
	constexpr uint64 FixedBytes = 4 + 4 + 4 + 4 + 16;
	TArray<uint8> Fixed;
	if (TotalSize < FixedBytes || !Source(0, FixedBytes, Fixed) || FMemory::Memcmp(Fixed.GetData(), GAcMeshBinMagic, 4) != 0)
	{
		OutError = TEXT("not a mesh.bin"); return false;
	}
	FMemoryReader Header(Fixed);
	Header.Seek(4);
	uint32 Format = 0, Reader = 0, LevelCount = 0;
	uint64 SharedOffset = 0, SharedSize = 0;
	Header << Format << Reader << LevelCount << SharedOffset << SharedSize;
	if (Format != FormatVersion || Reader != ReaderVersion)
	{
		OutError = FString::Printf(TEXT("mesh.bin is format %u reader %u, this build reads format %u reader %u; bake again"),
			Format, Reader, FormatVersion, ReaderVersion);
		return false;
	}
	if (LevelCount < 1 || LevelCount > GAcMeshBinMaxLevels) { OutError = TEXT("mesh.bin has no levels or too many"); return false; }
	TArray<uint8> TableBytes;
	if (!Source(FixedBytes, 16 * uint64(LevelCount), TableBytes)) { OutError = TEXT("mesh.bin header is truncated"); return false; }
	FMemoryReader Table(TableBytes);
	TArray<uint64, TInlineAllocator<GAcMeshBinMaxLevels>> Offsets, Sizes;
	for (uint32 Level = 0; Level < LevelCount; ++Level)
	{
		uint64 Offset = 0, Size = 0;
		Table << Offset << Size;
		Offsets.Add(Offset);
		Sizes.Add(Size);
	}
	// A section is read to its end: false unless Body succeeds and consumes it exactly.
	const auto ReadSection = [&Source, TotalSize](uint64 Offset, uint64 Size, TFunctionRef<bool(FArchive&)> Body)
	{
		if (Offset > TotalSize || Size > TotalSize - Offset || Size > uint64(MAX_int32)) { return false; }
		TArray<uint8> Bytes;
		if (!Source(Offset, Size, Bytes)) { return false; }
		FMemoryReader Ar(Bytes);
		return Body(Ar) && !Ar.IsError() && Ar.Tell() == int64(Size);
	};
	if (!ReadSection(SharedOffset, SharedSize, [&Out](FArchive& Ar) { return AcMeshBinShared(Ar, Out); }))
	{
		OutError = TEXT("mesh.bin shared section is malformed"); return false;
	}
	// Coarsest first on disk: the last level chunk is the render level, the one before it the first coarser level.
	TArray<FAcRuntimeSkeletalMeshData> Levels;
	Levels.SetNum(bCoarsestOnly ? 1 : LevelCount);
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		if (!ReadSection(Offsets[Level], Sizes[Level], [&Levels, Level](FArchive& Ar) { return AcMeshBinMesh(Ar, Levels[Level]); }))
		{
			OutError = FString::Printf(TEXT("mesh.bin level chunk %d is malformed"), Level); return false;
		}
	}
	Out.Split.Render = MoveTemp(Levels.Last());
	for (int32 Level = Levels.Num() - 2; Level >= 0; --Level) { Out.Split.Coarser.Add(MoveTemp(Levels[Level])); }
	if (!AcMeshBinValidate(Out, static_cast<int32>(LevelCount), bCoarsestOnly, OutError)) { return false; }
	// The coarsest level alone keeps its own cap start, and the payload's whole LOD rule (the residency decision and the
	// crowd LOD read it; a one-level mesh draws none of its floors).
	if (bCoarsestOnly) { Out.Split.CapStarts = {Out.Split.CapStarts.Last()}; }
	return true;
}

bool AcCreaturePilotMeshBin::Read(TConstArrayView<uint8> Bytes, FAcCreaturePilotBakedMesh& Out, FString& OutError)
{
	return AcMeshBinReadFrom([Bytes](uint64 Offset, uint64 Size, TArray<uint8>& OutBytes)
	{
		if (Offset > uint64(Bytes.Num()) || Size > uint64(Bytes.Num()) - Offset) { return false; }
		OutBytes = TArray<uint8>(Bytes.GetData() + Offset, static_cast<int32>(Size));
		return true;
	}, Bytes.Num(), false, Out, OutError);
}

bool AcCreaturePilotMeshBin::ReadFile(const FString& Path, bool bCoarsestOnly, FAcCreaturePilotBakedMesh& Out, FString& OutError)
{
	const TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path));
	if (!File) { Out = FAcCreaturePilotBakedMesh(); OutError = TEXT("cannot read mesh.bin"); return false; }
	return AcMeshBinReadFrom([&File](uint64 Offset, uint64 Size, TArray<uint8>& OutBytes)
	{
		if (Size > uint64(MAX_int32) || Offset + Size > uint64(File->TotalSize())) { return false; }
		OutBytes.SetNumUninitialized(static_cast<int32>(Size));
		File->Seek(static_cast<int64>(Offset));
		File->Serialize(OutBytes.GetData(), OutBytes.Num());
		return !File->IsError();
	}, File->TotalSize(), bCoarsestOnly, Out, OutError);
}

bool AcBakeCreaturePayloadMesh(const FString& Directory, int64& OutBytes, FString& OutError)
{
	OutBytes = 0;
	FAcCreaturePilotBakedMesh Baked;
	if (!AcCreaturePilotPayload::ReadMeshSource(Directory, Baked, OutError)) { return false; }
	TArray<uint8> Bytes;
	AcCreaturePilotMeshBin::Write(Baked, Bytes);
	// What the runtime will read back must be what was baked: a bake that does not round-trip is refused here.
	FAcCreaturePilotBakedMesh Check;
	if (!AcCreaturePilotMeshBin::Read(Bytes, Check, OutError)) { OutError = TEXT("baked mesh does not read back: ") + OutError; return false; }
	const FString Path = FPaths::Combine(Directory, AcCreaturePilotMeshBin::FileName);
	if (!FFileHelper::SaveArrayToFile(Bytes, *Path)) { OutError = FString::Printf(TEXT("cannot write %s"), *Path); return false; }
	// And the payload as the game loads it reads the bake, under its bone groups, at either tier.
	FAcCreaturePilotPayloadRead Payload;
	if (!AcCreaturePilotPayload::Read(Directory, Payload, OutError) || !Payload.bBakedMesh ||
		!AcCreaturePilotPayload::Read(Directory, Payload, OutError, EAcCreaturePayloadTier::Far) || !Payload.bBakedMesh)
	{
		IFileManager::Get().Delete(*Path);
		OutError = TEXT("the baked payload does not load: ") + (OutError.IsEmpty() ? FString(TEXT("mesh.bin was not read")) : OutError);
		return false;
	}
	OutBytes = Bytes.Num();
	return true;
}
