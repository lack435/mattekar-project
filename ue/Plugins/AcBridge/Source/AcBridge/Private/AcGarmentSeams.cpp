#include "AcGarmentSeams.h"
#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotSeams.h"
#include "Engine/SkeletalMesh.h"

int32 AcRigBoneCount(const USkeletalMesh& Mesh)
{
	int32 Bones = Mesh.GetRefSkeleton().GetNum();
	if (const TArray<UAssetUserData*>* UserData = Mesh.GetAssetUserDataArray())
	{
		for (const UAssetUserData* Each : *UserData)
		{
			if (const UAcGarmentSeamData* SeamData = Cast<UAcGarmentSeamData>(Each))
			{
				if (const TSharedPtr<const FAcGarmentSeams> Seams = SeamData->GetSeams())
				{
					Bones -= Seams->Ghosts.Num();
				}
			}
		}
	}
	return Bones;
}

TSharedPtr<const FAcGarmentSeams> FAcGarmentSeams::Build(const FAcRuntimeSkeletalMeshData& Outfit, const FAcCreaturePilotSplit& Split)
{
	if (!Split.bSplit || Split.Ghosts.IsEmpty() || Outfit.Bones.IsEmpty())
	{
		return nullptr;
	}
	TSharedRef<FAcGarmentSeams> Seams = MakeShared<FAcGarmentSeams>();
	for (int32 Bone = 0; Bone < Outfit.Bones.Num(); ++Bone)
	{
		// Every part hangs off the root, so a part's own pose is its pose against the root.
		Seams->Reference.Add(Bone == 0 ? FTransform::Identity : Outfit.Bones[Bone].Pose);
	}
	FBox Extent(ForceInit);
	for (int32 Bone = 1; Bone < Seams->Reference.Num(); ++Bone) { Extent += Seams->Reference[Bone].GetTranslation(); }
	Seams->Scale = Extent.IsValid ? Extent.GetSize().GetMax() : 0.0;
	const FTransform& Root = Outfit.Bones[0].Pose;
	for (int32 Index = 0; Index < Split.Ghosts.Num(); ++Index)
	{
		const FIntPoint& Ghost = Split.Ghosts[Index];
		const int32 A = FMath::Min(Ghost.X, Ghost.Y), B = FMath::Max(Ghost.X, Ghost.Y);
		int32 Joint = Seams->Joints.IndexOfByPredicate([A, B](const FJoint& Each) { return Each.BoneA == A && Each.BoneB == B; });
		if (Joint == INDEX_NONE)
		{
			// Where the garment blends the two parts: the mean rest position of the vertices weighted to both.
			FVector Sum = FVector::ZeroVector;
			int32 Count = 0;
			for (const FAcRuntimeSkinnedVertex& Vertex : Outfit.Vertices)
			{
				bool bA = false, bB = false;
				for (int32 Slot = 0; Slot < 4; ++Slot)
				{
					if (Vertex.BoneWeights[Slot] <= 0.0f) { continue; }
					bA |= Vertex.InfluenceBone(Slot) == A;
					bB |= Vertex.InfluenceBone(Slot) == B;
				}
				if (bA && bB)
				{
					Sum += Root.InverseTransformPosition(FVector(Vertex.Position));
					++Count;
				}
			}
			Joint = Seams->Joints.Add({A, B, Count > 0 ? Sum / Count : Seams->Reference[A].GetTranslation()});
		}
		Seams->Ghosts.Add({Split.AuthoredBones + Index, Ghost.X, Ghost.Y, Joint});
	}
	return Seams;
}

void FAcGarmentSeams::Pose(TFunctionRef<FTransform(int32 Bone)> PoseOf, TArray<FTransform>& OutGhosts) const
{
	TArray<double, TInlineAllocator<16>> Openings;
	const bool bFollowParts = Scale > 0 && FAcCreaturePilotFit::AreSeamsEnabled();
	for (const FJoint& Joint : Joints)
	{
		if (!bFollowParts)
		{
			Openings.Add(0.0);
			continue;
		}
		// Where each part carries the joint: together while it holds, apart once retail throws one loose.
		const FVector Carried = PoseOf(Joint.BoneA).TransformPosition(Reference[Joint.BoneA].InverseTransformPosition(Joint.Anchor));
		const FVector Ridden = PoseOf(Joint.BoneB).TransformPosition(Reference[Joint.BoneB].InverseTransformPosition(Joint.Anchor));
		Openings.Add(FAcCreaturePilotFit::SeamOpening(FVector::Distance(Carried, Ridden) / Scale));
	}
	OutGhosts.Reset(Ghosts.Num());
	for (const FGhost& Ghost : Ghosts)
	{
		const FTransform Source = PoseOf(Ghost.Source);
		const double Open = Openings[Ghost.Joint];
		if (Open <= 0.0)
		{
			OutGhosts.Add(Source);
			continue;
		}
		// The source part kept where it rests against the island's part, carried with that part.
		const FTransform Ridden = Reference[Ghost.Source] * Reference[Ghost.Island].Inverse() * PoseOf(Ghost.Island);
		OutGhosts.Add(FTransform(FQuat::Slerp(Source.GetRotation(), Ridden.GetRotation(), Open).GetNormalized(),
			FMath::Lerp(Source.GetTranslation(), Ridden.GetTranslation(), Open), Source.GetScale3D()));
	}
}
