#include "AcRestoredCharacterParts.h"

#include "ReferenceSkeleton.h"

static constexpr int32 AcpjHeaderBytes = 32;
static constexpr int32 AcpjEntryBytes = 4;

static uint32 AcpjReadU32(TConstArrayView<uint8> Bytes, int64 Offset)
{
	return static_cast<uint32>(Bytes[Offset]) | (static_cast<uint32>(Bytes[Offset + 1]) << 8) |
		(static_cast<uint32>(Bytes[Offset + 2]) << 16) | (static_cast<uint32>(Bytes[Offset + 3]) << 24);
}

static uint16 AcpjReadU16(TConstArrayView<uint8> Bytes, int64 Offset)
{
	return static_cast<uint16>(Bytes[Offset] | (Bytes[Offset + 1] << 8));
}

bool FAcRestoredPartJoints::Decode(TConstArrayView<uint8> Payload, uint32 ExpectedSetupId,
	FAcRestoredPartJoints& Out, FString& OutError)
{
	Out = FAcRestoredPartJoints();
	if (Payload.Num() < AcpjHeaderBytes || FMemory::Memcmp(Payload.GetData(), "ACPJ", 4) != 0 ||
		AcpjReadU16(Payload, 4) != 1 || AcpjReadU16(Payload, 6) != 0 ||
		AcpjReadU32(Payload, 8) != AcpjHeaderBytes || AcpjReadU32(Payload, 12) != AcpjEntryBytes ||
		AcpjReadU32(Payload, 24) != 0 || AcpjReadU32(Payload, 28) != 0)
	{
		OutError = TEXT("restored part joints are not ACPJ v1");
		return false;
	}
	const uint32 PartCount = AcpjReadU32(Payload, 16);
	Out.SetupId = AcpjReadU32(Payload, 20);
	if (Out.SetupId != ExpectedSetupId || PartCount == 0 || PartCount > 1024 ||
		static_cast<uint64>(Payload.Num()) != AcpjHeaderBytes + static_cast<uint64>(PartCount) * AcpjEntryBytes)
	{
		OutError = TEXT("restored part joints extents or identity are invalid");
		return false;
	}
	Out.Parents.Reserve(PartCount);
	for (uint32 Part = 0; Part < PartCount; ++Part)
	{
		const int64 Offset = AcpjHeaderBytes + static_cast<int64>(Part) * AcpjEntryBytes;
		const int32 Parent = static_cast<int16>(AcpjReadU16(Payload, Offset));
		if (AcpjReadU16(Payload, Offset + 2) != 0 || Parent == static_cast<int32>(Part) ||
			Parent < INDEX_NONE || Parent >= static_cast<int32>(PartCount))
		{
			OutError = FString::Printf(TEXT("restored part joint %u is invalid"), Part);
			return false;
		}
		Out.Parents.Add(Parent);
	}
	return true;
}

bool AcRestoredCharacterParts::MakeOutfitMeshData(const FReferenceSkeleton& RigBones,
	const FAcRestoredPartJoints& Joints, TConstArrayView<FAcRestoredOutfitPiece> Pieces,
	FAcRuntimeSkeletalMeshData& Out, FString& OutError, bool bAllowEmpty)
{
	Out = FAcRuntimeSkeletalMeshData();
	const int32 PartCount = Joints.Parents.Num();
	if (RigBones.GetNum() != PartCount + 1)
	{
		OutError = FString::Printf(TEXT("restored part joints list %d parts; the rig has %d bones"),
			PartCount, RigBones.GetNum());
		return false;
	}
	// Component-space bind poses (part bones hang off Root today, but compose the chain anyway).
	TArray<FTransform> ComponentBind;
	ComponentBind.SetNum(RigBones.GetNum());
	for (int32 BoneIndex = 0; BoneIndex < RigBones.GetNum(); ++BoneIndex)
	{
		const int32 Parent = RigBones.GetParentIndex(BoneIndex);
		const FTransform& Local = RigBones.GetRefBonePose()[BoneIndex];
		ComponentBind[BoneIndex] = Parent == INDEX_NONE ? Local : Local * ComponentBind[Parent];
		Out.Bones.Add({RigBones.GetBoneName(BoneIndex), Parent, Local});
	}
	TArray<const FAcRestoredOutfitPiece*> ByPart;
	ByPart.Init(nullptr, PartCount);
	for (const FAcRestoredOutfitPiece& Piece : Pieces)
	{
		if (!ByPart.IsValidIndex(Piece.PartIndex) || !Piece.Mesh ||
			Piece.SectionSlots.Num() != Piece.Mesh->Sections.Num())
		{
			OutError = FString::Printf(TEXT("restored outfit piece for part %d is invalid"), Piece.PartIndex);
			return false;
		}
		ByPart[Piece.PartIndex] = &Piece;
	}
	// A joint joins a piece to its nearest ancestor that also has one; the pivot is the child's
	// bind origin.
	TArray<int32> EffectiveParent;
	EffectiveParent.Init(INDEX_NONE, PartCount);
	for (int32 Part = 0; Part < PartCount; ++Part)
	{
		int32 Parent = Joints.Parents[Part];
		for (int32 Guard = 0; Parent != INDEX_NONE && !ByPart[Parent] && Guard < PartCount; ++Guard)
		{
			Parent = Joints.Parents[Parent];
		}
		EffectiveParent[Part] = ByPart[Part] && Parent != INDEX_NONE && ByPart[Parent] ? Parent : INDEX_NONE;
	}
	auto Pivot = [&ComponentBind](int32 Part) { return FVector3f(ComponentBind[Part + 1].GetLocation()); };

	for (const FAcRestoredOutfitPiece* Piece : ByPart)
	{
		if (!Piece)
		{
			continue;
		}
		const int32 Part = Piece->PartIndex;
		const FTransform3f Bind(ComponentBind[Part + 1]);
		const int32 BaseVertex = Out.Vertices.Num();
		float Reach = 0.0f;
		for (const FAcRuntimeStaticMeshVertex& Source : Piece->Mesh->Vertices)
		{
			FAcRuntimeSkinnedVertex& Vertex = Out.Vertices.AddDefaulted_GetRef();
			Vertex.Position = Bind.TransformPosition(Source.Position * Piece->Scale);
			Vertex.TangentZ = Bind.TransformVector(Source.Normal).GetSafeNormal();
			Vertex.TangentX = FVector3f::CrossProduct(Vertex.TangentZ, FVector3f(0.0f, 0.0f, 1.0f)).GetSafeNormal();
			if (Vertex.TangentX.IsNearlyZero())
			{
				Vertex.TangentX = FVector3f(1.0f, 0.0f, 0.0f);
			}
			Vertex.UV = Source.Uv;
			Vertex.BoneIndex = static_cast<uint16>(Part + 1);
			Reach = FMath::Max(Reach, FVector3f::Dist(Vertex.Position, Pivot(Part)));
		}
		// The band stops short of features: a quarter of the piece's own reach (the neck joint
		// must not drag the jaw).
		const float Band = FMath::Min(BlendCm, 0.25f * Reach);
		TArray<TPair<int32, FVector3f>, TInlineAllocator<8>> Neighbours;
		if (EffectiveParent[Part] != INDEX_NONE)
		{
			Neighbours.Add({EffectiveParent[Part], Pivot(Part)});
		}
		for (int32 Child = 0; Child < PartCount; ++Child)
		{
			if (EffectiveParent[Child] == Part)
			{
				Neighbours.Add({Child, Pivot(Child)});
			}
		}
		for (int32 VertexIndex = BaseVertex; Band > UE_KINDA_SMALL_NUMBER && VertexIndex < Out.Vertices.Num(); ++VertexIndex)
		{
			FAcRuntimeSkinnedVertex& Vertex = Out.Vertices[VertexIndex];
			int32 Other = INDEX_NONE;
			float Nearest = 1.0f;
			for (const TPair<int32, FVector3f>& Neighbour : Neighbours)
			{
				const float Distance = FVector3f::Dist(Vertex.Position, Neighbour.Value) / Band;
				if (Distance < Nearest)
				{
					Nearest = Distance;
					Other = Neighbour.Key;
				}
			}
			if (Other != INDEX_NONE)
			{
				const float Weight1 = 0.5f * (1.0f - Nearest * Nearest * (3.0f - 2.0f * Nearest));
				Vertex.AdditionalBoneIndices[0] = static_cast<uint16>(Other + 1);
				Vertex.BoneWeights[0] = 1.0f - Weight1;
				Vertex.BoneWeights[1] = Weight1;
			}
		}
		const int32 BaseIndex = Out.Indices.Num();
		for (const uint32 Index : Piece->Mesh->Indices)
		{
			Out.Indices.Add(static_cast<uint32>(BaseVertex) + Index);
		}
		for (int32 SectionIndex = 0; SectionIndex < Piece->Mesh->Sections.Num(); ++SectionIndex)
		{
			const FAcRuntimeStaticMeshSection& Source = Piece->Mesh->Sections[SectionIndex];
			Out.Sections.Add({Source.SurfaceId, static_cast<uint32>(BaseIndex) + Source.FirstIndex,
				Source.IndexCount, Piece->SectionSlots[SectionIndex], Part});
		}
	}
	if (Out.Indices.IsEmpty() && !bAllowEmpty)
	{
		OutError = TEXT("restored outfit has no pieces");
		return false;
	}
	return true;
}
