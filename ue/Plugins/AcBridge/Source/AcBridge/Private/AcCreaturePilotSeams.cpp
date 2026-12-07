#include "AcCreaturePilotSeams.h"
#include "AcCreaturePilotFit.h"

/** The group that carries most of the weight in Influences (summed over up to twelve bone slots); ties go to the lower
 *  group, so a split is the same on every load. */
static int32 AcHeaviestGroup(TConstArrayView<const FAcRuntimeSkinnedVertex*> Vertices, TConstArrayView<int32> GroupOfBone)
{
	TArray<TPair<int32, float>, TInlineAllocator<12>> Sums;
	for (const FAcRuntimeSkinnedVertex* Vertex : Vertices)
	{
		for (int32 Slot = 0; Slot < 4; ++Slot)
		{
			const int32 Bone = Vertex->InfluenceBone(Slot);
			if (Vertex->BoneWeights[Slot] <= 0.0f || !GroupOfBone.IsValidIndex(Bone)) { continue; }
			const int32 Group = GroupOfBone[Bone];
			TPair<int32, float>* Sum = Sums.FindByPredicate([Group](const TPair<int32, float>& Entry) { return Entry.Key == Group; });
			if (Sum) { Sum->Value += Vertex->BoneWeights[Slot]; }
			else { Sums.Emplace(Group, Vertex->BoneWeights[Slot]); }
		}
	}
	int32 Best = INDEX_NONE;
	float BestWeight = -1.0f;
	for (const TPair<int32, float>& Sum : Sums)
	{
		if (Sum.Value > BestWeight || (Sum.Value == BestWeight && Sum.Key < Best))
		{
			Best = Sum.Key;
			BestWeight = Sum.Value;
		}
	}
	return Best;
}

static void AcSetInfluenceBone(FAcRuntimeSkinnedVertex& Vertex, int32 Slot, int32 Bone)
{
	if (Slot == 0) { Vertex.BoneIndex = static_cast<uint16>(Bone); }
	else { Vertex.AdditionalBoneIndices[Slot - 1] = static_cast<uint16>(Bone); }
}

/** Vertices at one authored position (a UV seam's duplicates) share a weld. */
static FIntVector AcWeldKey(const FVector3f& Position)
{
	return FIntVector(FMath::RoundToInt(Position.X * 1000.0f), FMath::RoundToInt(Position.Y * 1000.0f),
		FMath::RoundToInt(Position.Z * 1000.0f));
}

/** The next corner of Corner's triangle. */
static int32 AcNextCorner(int32 Corner)
{
	return Corner - Corner % 3 + (Corner % 3 + 1) % 3;
}

/** The section whose index range holds Index, or INDEX_NONE. */
static int32 AcSectionOf(TConstArrayView<FAcRuntimeSkeletalMeshSection> Sections, int32 Index)
{
	for (int32 Section = 0; Section < Sections.Num(); ++Section)
	{
		const int64 First = Sections[Section].FirstIndex;
		if (Index >= First && Index < First + Sections[Section].IndexCount) { return Section; }
	}
	return INDEX_NONE;
}

/**
 * The plane a ring's cap lies in: its centre and the normal facing out of the island (away from the far corners of
 * the island's triangles along it). False for a degenerate ring, or one that runs along the surface rather than across
 * a limb (its triangles lie in the cap's plane instead of meeting it edge-on), which a cap would only z-fight.
 */
static bool AcRingCapPlane(const FAcRuntimeSkeletalMeshData& Level, TConstArrayView<int32> Ring, FVector3f& OutCentre,
	FVector3f& OutNormal)
{
	auto Position = [&Level](int32 Corner) { return Level.Vertices[Level.Indices[Corner]].Position; };
	FVector3f Inside = FVector3f::ZeroVector;
	OutCentre = FVector3f::ZeroVector;
	for (const int32 Corner : Ring)
	{
		OutCentre += Position(Corner);
		Inside += Position(AcNextCorner(AcNextCorner(Corner)));
	}
	OutCentre /= Ring.Num();
	Inside /= Ring.Num();
	OutNormal = FVector3f::ZeroVector;
	for (int32 Index = 0; Index < Ring.Num(); ++Index)
	{
		OutNormal += FVector3f::CrossProduct(Position(Ring[Index]) - OutCentre, Position(Ring[(Index + 1) % Ring.Num()]) - OutCentre);
	}
	if (!OutNormal.Normalize())
	{
		return false;
	}
	if (FVector3f::DotProduct(OutNormal, OutCentre - Inside) < 0.0f) { OutNormal = -OutNormal; }
	float Along = 0.0f;
	for (const int32 Corner : Ring)
	{
		const int32 First = Corner - Corner % 3;
		const FVector3f Face = FVector3f::CrossProduct(Position(First + 1) - Position(First), Position(First + 2) - Position(First));
		Along += FMath::Abs(FVector3f::DotProduct(Face.GetSafeNormal(), OutNormal));
	}
	return Along / Ring.Num() <= 0.8f;
}

/**
 * Add a fan cap over Ring (corners of OutLevel's island triangles whose edges run around it) to OutLevel's vertices,
 * its triangles to OutIndices. Each rim vertex is the island's copy of the ring's, facing Normal; the centre is the
 * ring's mean in position, UVs and colour, weighted by the ring's four heaviest bones, so the cap rides its island.
 */
static void AcAddCap(TConstArrayView<int32> Ring, const FVector3f& Centre, const FVector3f& Normal,
	FAcRuntimeSkeletalMeshData& OutLevel, TArray<uint32>& OutIndices)
{
	FAcRuntimeSkinnedVertex Middle = OutLevel.Vertices[OutLevel.Indices[Ring[0]]];
	FVector2f UV = FVector2f::ZeroVector, UV1 = FVector2f::ZeroVector;
	FVector4f Color = FVector4f::Zero();
	TArray<TPair<uint16, float>, TInlineAllocator<8>> Weights;
	const int32 FirstCap = OutLevel.Vertices.Num();
	for (const int32 Corner : Ring)
	{
		FAcRuntimeSkinnedVertex Cap = OutLevel.Vertices[OutLevel.Indices[Corner]];
		UV += Cap.UV;
		UV1 += Cap.UV1;
		Color += FVector4f(Cap.Color.R, Cap.Color.G, Cap.Color.B, Cap.Color.A);
		for (int32 Slot = 0; Slot < 4; ++Slot)
		{
			if (Cap.BoneWeights[Slot] <= 0.0f) { continue; }
			const uint16 Bone = Cap.InfluenceBone(Slot);
			TPair<uint16, float>* Weight = Weights.FindByPredicate([Bone](const TPair<uint16, float>& Each) { return Each.Key == Bone; });
			if (Weight) { Weight->Value += Cap.BoneWeights[Slot]; }
			else { Weights.Emplace(Bone, Cap.BoneWeights[Slot]); }
		}
		Cap.TangentZ = Normal;
		Cap.TangentX = (Cap.TangentX - Normal * FVector3f::DotProduct(Cap.TangentX, Normal)).GetSafeNormal();
		if (Cap.TangentX.IsNearlyZero())
		{
			FVector3f Unused;
			Normal.FindBestAxisVectors(Cap.TangentX, Unused);
		}
		OutLevel.Vertices.Add(Cap);
	}
	Middle.Position = Centre;
	Middle.UV = UV / Ring.Num();
	Middle.UV1 = UV1 / Ring.Num();
	Color /= Ring.Num();
	Middle.Color = FColor(FMath::RoundToInt(Color.X), FMath::RoundToInt(Color.Y), FMath::RoundToInt(Color.Z), FMath::RoundToInt(Color.W));
	Middle.TangentZ = Normal;
	Middle.TangentX = OutLevel.Vertices[FirstCap].TangentX;
	// Heaviest first, ties to the lower bone, so a cap is the same on every load.
	Weights.Sort([](const TPair<uint16, float>& Left, const TPair<uint16, float>& Right)
	{
		return Left.Value != Right.Value ? Left.Value > Right.Value : Left.Key < Right.Key;
	});
	Weights.SetNum(FMath::Min(Weights.Num(), 4));
	float Total = 0.0f;
	for (const TPair<uint16, float>& Weight : Weights) { Total += Weight.Value; }
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		AcSetInfluenceBone(Middle, Slot, Weights.IsValidIndex(Slot) ? Weights[Slot].Key : 0);
		Middle.BoneWeights[Slot] = Weights.IsValidIndex(Slot) ? Weights[Slot].Value / Total : 0.0f;
	}
	const uint32 MiddleIndex = OutLevel.Vertices.Add(Middle);
	// The ring runs Ring[I] -> Ring[I + 1] in the island's winding; its cap runs the other way, closing the island.
	for (int32 Index = 0; Index < Ring.Num(); ++Index)
	{
		OutIndices.Append({MiddleIndex, static_cast<uint32>(FirstCap + (Index + 1) % Ring.Num()), static_cast<uint32>(FirstCap + Index)});
	}
}

/** Put each section's caps after its own triangles, so every section stays one contiguous range. */
static void AcPlaceCaps(TArray<TArray<uint32>>& CapIndices, FAcRuntimeSkeletalMeshData& OutLevel)
{
	if (OutLevel.Sections.IsEmpty())
	{
		OutLevel.Indices.Append(CapIndices[0]);
		return;
	}
	TArray<int32> Order;
	for (int32 Section = 0; Section < OutLevel.Sections.Num(); ++Section) { Order.Add(Section); }
	Order.Sort([&OutLevel](int32 Left, int32 Right) { return OutLevel.Sections[Left].FirstIndex < OutLevel.Sections[Right].FirstIndex; });
	TArray<uint32> Indices;
	Indices.Reserve(OutLevel.Indices.Num());
	for (const int32 Section : Order)
	{
		FAcRuntimeSkeletalMeshSection& Range = OutLevel.Sections[Section];
		const uint32 First = Indices.Num();
		Indices.Append(OutLevel.Indices.GetData() + Range.FirstIndex, Range.IndexCount);
		Indices.Append(CapIndices[Section]);
		Range.FirstIndex = First;
		Range.IndexCount = Indices.Num() - First;
	}
	OutLevel.Indices = MoveTemp(Indices);
}

/**
 * Close the cuts the split made (#4521). Each island's triangles along a cut keep their authored edge, so a part that
 * comes away shows the inside of the mesh through the ring where its neighbour was. A cut edge is one two triangles
 * of different islands share (matched by position, across UV seams); an island's cut edges chain into rings, and each
 * closed ring takes a fan cap drawn with the body material: its vertices are the island's copies of the ring's,
 * facing out of the island, around a centre weighted as the ring is. While every joint holds, the two islands' caps
 * coincide inside the body. Holes the authored mesh already has (eye sockets, a hem) have one triangle per edge and
 * stay open; a ring that does not close, pinches, or runs along the surface rather than across a limb (an island
 * patch inside another) is left alone.
 */
static void AcCapCutRings(const FAcRuntimeSkeletalMeshData& Level, TConstArrayView<int32> TriangleGroups,
	FAcRuntimeSkeletalMeshData& OutLevel)
{
	// Caps join their ring's section, so the sections must tile the index buffer as the build requires.
	int64 Covered = 0;
	for (const FAcRuntimeSkeletalMeshSection& Section : OutLevel.Sections)
	{
		if (static_cast<int64>(Section.FirstIndex) + Section.IndexCount > OutLevel.Indices.Num()) { return; }
		Covered += Section.IndexCount;
	}
	if (!OutLevel.Sections.IsEmpty() && Covered != OutLevel.Indices.Num()) { return; }
	TMap<FIntVector, int32> WeldOfKey;
	TArray<int32> WeldOf;
	WeldOf.Reserve(Level.Vertices.Num());
	for (const FAcRuntimeSkinnedVertex& Vertex : Level.Vertices)
	{
		const int32 Next = WeldOfKey.Num();
		WeldOf.Add(WeldOfKey.FindOrAdd(AcWeldKey(Vertex.Position), Next));
	}
	// Each edge's corners (the corner its edge starts at), keyed by its welded ends.
	TMap<FIntPoint, TArray<int32, TInlineAllocator<2>>> EdgeCorners;
	for (int32 Triangle = 0; Triangle < TriangleGroups.Num(); ++Triangle)
	{
		if (TriangleGroups[Triangle] == INDEX_NONE) { continue; }
		for (int32 Corner = Triangle * 3; Corner < Triangle * 3 + 3; ++Corner)
		{
			const int32 Start = WeldOf[Level.Indices[Corner]], End = WeldOf[Level.Indices[AcNextCorner(Corner)]];
			if (Start != End) { EdgeCorners.FindOrAdd(FIntPoint(FMath::Min(Start, End), FMath::Max(Start, End))).Add(Corner); }
		}
	}
	// Per island, its cut edges by the weld they leave (in its own winding); a weld two of them leave or enter is a pinch.
	TMap<int32, TMap<int32, int32>> CutEdges;
	TSet<FIntPoint> Entered, Pinches;
	for (const TPair<FIntPoint, TArray<int32, TInlineAllocator<2>>>& Edge : EdgeCorners)
	{
		if (Edge.Value.Num() != 2) { continue; }
		const int32 First = Edge.Value[0], Second = Edge.Value[1];
		const int32 FirstStart = WeldOf[Level.Indices[First]], FirstEnd = WeldOf[Level.Indices[AcNextCorner(First)]];
		const int32 SecondStart = WeldOf[Level.Indices[Second]], SecondEnd = WeldOf[Level.Indices[AcNextCorner(Second)]];
		// Two islands meeting along it, wound consistently (the edge runs one way in each).
		const bool bOpposite = FirstStart == SecondEnd && FirstEnd == SecondStart;
		if (TriangleGroups[First / 3] == TriangleGroups[Second / 3] || !bOpposite)
		{
			continue;
		}
		for (const int32 Corner : {First, Second})
		{
			const int32 Group = TriangleGroups[Corner / 3], Start = WeldOf[Level.Indices[Corner]];
			const int32 End = WeldOf[Level.Indices[AcNextCorner(Corner)]];
			TMap<int32, int32>& Edges = CutEdges.FindOrAdd(Group);
			if (Edges.Contains(Start)) { Pinches.Add(FIntPoint(Group, Start)); }
			else { Edges.Add(Start, Corner); }
			if (Entered.Contains(FIntPoint(Group, End))) { Pinches.Add(FIntPoint(Group, End)); }
			else { Entered.Add(FIntPoint(Group, End)); }
		}
	}
	const int32 SectionCount = FMath::Max(OutLevel.Sections.Num(), 1);
	TArray<TArray<uint32>> CapIndices;
	CapIndices.SetNum(SectionCount);
	for (const TPair<int32, TMap<int32, int32>>& Island : CutEdges)
	{
		TSet<int32> Used;
		for (const TPair<int32, int32>& Seed : Island.Value)
		{
			if (Used.Contains(Seed.Key)) { continue; }
			TArray<int32> Ring;
			bool bClosed = false, bPinched = false;
			for (int32 Weld = Seed.Key; const int32* Corner = Island.Value.Find(Weld);)
			{
				if (Used.Contains(Weld)) { bClosed = Weld == Seed.Key; break; }
				Used.Add(Weld);
				bPinched |= Pinches.Contains(FIntPoint(Island.Key, Weld));
				Ring.Add(*Corner);
				Weld = WeldOf[Level.Indices[AcNextCorner(*Corner)]];
			}
			if (!bClosed || bPinched || Ring.Num() < 3)
			{
				continue;
			}
			FVector3f Centre = FVector3f::ZeroVector, Normal = FVector3f::ZeroVector;
			const int32 Section = OutLevel.Sections.IsEmpty() ? 0 : AcSectionOf(OutLevel.Sections, Ring[0]);
			if (Section == INDEX_NONE || !AcRingCapPlane(Level, Ring, Centre, Normal))
			{
				continue;
			}
			AcAddCap(Ring, Centre, Normal, OutLevel, CapIndices[Section]);
		}
	}
	AcPlaceCaps(CapIndices, OutLevel);
}

bool AcCreaturePilotSeams::Split(const FAcRuntimeSkeletalMeshData& Authored, TConstArrayView<int32> GroupOfBone,
	FAcCreaturePilotSplit& Out, FString& OutError)
{
	return Split(Authored, {}, GroupOfBone, Out, OutError);
}

bool AcCreaturePilotSeams::Split(const FAcRuntimeSkeletalMeshData& Authored, TConstArrayView<FAcRuntimeSkeletalMeshData> Coarser,
	TConstArrayView<int32> GroupOfBone, FAcCreaturePilotSplit& Out, FString& OutError, bool bCapCuts)
{
	Out = {};
	const int32 BoneCount = Authored.Bones.Num();
	if (BoneCount == 0 || GroupOfBone.Num() != BoneCount)
	{
		OutError = TEXT("seam split needs a group for every authored bone");
		return false;
	}
	if (Authored.Bones[0].ParentIndex != INDEX_NONE)
	{
		OutError = TEXT("seam split needs the authored rig rooted at bone 0");
		return false;
	}
	for (int32 Level = 0; Level < Coarser.Num(); ++Level)
	{
		const TArray<FAcRuntimeSkeletalBone>& Bones = Coarser[Level].Bones;
		bool bSame = Bones.Num() == BoneCount;
		for (int32 Bone = 0; bSame && Bone < BoneCount; ++Bone)
		{
			bSame = Bones[Bone].Name == Authored.Bones[Bone].Name && Bones[Bone].ParentIndex == Authored.Bones[Bone].ParentIndex;
		}
		if (!bSame)
		{
			OutError = FString::Printf(TEXT("seam split: level %d is not on the detail level's bones"), Level + 1);
			return false;
		}
	}
	TMap<int32, int32> GroupBone;
	TSet<FName> Names;
	TArray<FTransform> Reference;
	Reference.Reserve(BoneCount);
	for (int32 Bone = 0; Bone < BoneCount; ++Bone)
	{
		const FAcRuntimeSkeletalBone& Authoring = Authored.Bones[Bone];
		if (GroupOfBone[Bone] < 0 || Authoring.ParentIndex >= Bone)
		{
			OutError = TEXT("seam split needs non-negative groups and parents before their children");
			return false;
		}
		GroupBone.FindOrAdd(GroupOfBone[Bone], Bone);
		Names.Add(Authoring.Name);
		Reference.Add(Authoring.ParentIndex >= 0 ? Authoring.Pose * Reference[Authoring.ParentIndex] : Authoring.Pose);
	}
	Out.AuthoredBones = BoneCount;
	// One ghost set serves every level, so every level draws on one skeleton.
	TArray<FAcRuntimeSkeletalBone> GhostBones;
	TMap<FIntPoint, int32> GhostOf;
	auto FindGhost = [&](int32 Bone, int32 Group) -> int32
	{
		if (const int32* Found = GhostOf.Find(FIntPoint(Bone, Group))) { return *Found; }
		FAcRuntimeSkeletalBone Ghost;
		Ghost.Name = FName(*FString::Printf(TEXT("%s_Seam%d"), *Authored.Bones[Bone].Name.ToString(), Group));
		Ghost.ParentIndex = 0;
		// Its component-space reference is its source bone's, so the inverse bind matches and an intact pose draws
		// exactly as the source bone does.
		Ghost.Pose = Reference[Bone].GetRelativeTransform(Reference[0]);
		const int32 Index = BoneCount + GhostBones.Add(Ghost);
		Out.Ghosts.Emplace(Bone, GroupBone[Group]);
		GhostOf.Add(FIntPoint(Bone, Group), Index);
		if (Names.Contains(Ghost.Name)) { OutError = FString::Printf(TEXT("seam ghost %s collides with an authored bone"), *Ghost.Name.ToString()); }
		return Index;
	};
	auto SplitLevel = [&](const FAcRuntimeSkeletalMeshData& Level, FAcRuntimeSkeletalMeshData& OutLevel)
	{
		OutLevel = Level;
		TArray<int32> Islands;
		Islands.Reserve(Level.Vertices.Num());
		for (const FAcRuntimeSkinnedVertex& Vertex : Level.Vertices)
		{
			Islands.Add(AcHeaviestGroup({&Vertex}, GroupOfBone));
		}
		// A vertex as one island draws it: weight on another group's bone moves to that bone's ghost for the island.
		TMap<FIntPoint, int32> CopyOf;
		auto FindCopy = [&](int32 Vertex, int32 Group) -> int32
		{
			if (const int32* Found = CopyOf.Find(FIntPoint(Vertex, Group))) { return *Found; }
			FAcRuntimeSkinnedVertex Copy = Level.Vertices[Vertex];
			for (int32 Slot = 0; Slot < 4; ++Slot)
			{
				const int32 Bone = Copy.InfluenceBone(Slot);
				if (Copy.BoneWeights[Slot] > 0.0f && GroupOfBone.IsValidIndex(Bone) && GroupOfBone[Bone] != Group)
				{
					AcSetInfluenceBone(Copy, Slot, FindGhost(Bone, Group));
				}
			}
			int32 Index = Vertex;
			if (Islands[Vertex] == Group) { OutLevel.Vertices[Vertex] = Copy; }
			else { Index = OutLevel.Vertices.Add(Copy); }
			CopyOf.Add(FIntPoint(Vertex, Group), Index);
			return Index;
		};
		TArray<int32> TriangleGroups;
		TriangleGroups.Init(INDEX_NONE, Level.Indices.Num() / 3);
		for (int32 Corner = 0; Corner + 2 < Level.Indices.Num(); Corner += 3)
		{
			const uint32 A = Level.Indices[Corner], B = Level.Indices[Corner + 1], C = Level.Indices[Corner + 2];
			if (!Level.Vertices.IsValidIndex(A) || !Level.Vertices.IsValidIndex(B) || !Level.Vertices.IsValidIndex(C))
			{
				continue;
			}
			const int32 Group = AcHeaviestGroup({&Level.Vertices[A], &Level.Vertices[B], &Level.Vertices[C]}, GroupOfBone);
			if (Group == INDEX_NONE) { continue; }
			TriangleGroups[Corner / 3] = Group;
			for (int32 Offset = 0; Offset < 3; ++Offset)
			{
				OutLevel.Indices[Corner + Offset] = static_cast<uint32>(FindCopy(Level.Indices[Corner + Offset], Group));
			}
		}
		Out.CapStarts.Add(OutLevel.Vertices.Num());
		if (bCapCuts) { AcCapCutRings(Level, TriangleGroups, OutLevel); }
	};
	SplitLevel(Authored, Out.Render);
	Out.Coarser.SetNum(Coarser.Num());
	for (int32 Level = 0; Level < Coarser.Num(); ++Level)
	{
		SplitLevel(Coarser[Level], Out.Coarser[Level]);
	}
	if (!OutError.IsEmpty()) { Out = {}; return false; }
	if (BoneCount + GhostBones.Num() > MaxRenderBones)
	{
		OutError = FString::Printf(TEXT("seam split needs %d bones; the runtime mesh holds %d"), BoneCount + GhostBones.Num(), MaxRenderBones);
		Out = {};
		return false;
	}
	Out.Render.Bones.Append(GhostBones);
	for (FAcRuntimeSkeletalMeshData& Level : Out.Coarser)
	{
		Level.Bones = Out.Render.Bones;
	}
	Out.bSplit = true;
	return true;
}

void AcCreaturePilotSeams::PoseRender(TConstArrayView<FTransform> Fitted, const FAcCreaturePilotPartMotion& PartMotion,
	TConstArrayView<int32> BoneParts, TConstArrayView<FIntPoint> Ghosts, TArray<FTransform>& OutRender)
{
	OutRender.Reset(Fitted.Num() + Ghosts.Num());
	OutRender.Append(Fitted.GetData(), Fitted.Num());
	for (const FIntPoint& Ghost : Ghosts)
	{
		// The source bone posed as if it rode the island's part instead of its own.
		OutRender.Add(PartMotion.IsEmpty() ? Fitted[Ghost.X] : PartMotion.Pose(Ghost.X, BoneParts[Ghost.Y]));
	}
}

TArray<int32> AcCreaturePilotSeams::RenderBoneParts(TConstArrayView<int32> BoneParts, TConstArrayView<FIntPoint> Ghosts)
{
	TArray<int32> Parts(BoneParts.GetData(), BoneParts.Num());
	for (const FIntPoint& Ghost : Ghosts)
	{
		Parts.Add(BoneParts[Ghost.X]);
	}
	return Parts;
}
