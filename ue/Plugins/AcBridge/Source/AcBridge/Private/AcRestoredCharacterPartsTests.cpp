#include "AcRestoredCharacterParts.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"

static TArray<uint8> MakeTestJoints(uint32 SetupId, TConstArrayView<int16> Parents)
{
	TArray<uint8> Bytes;
	auto U16 = [&Bytes](uint16 Value) { Bytes.Add(Value & 0xFF); Bytes.Add(Value >> 8); };
	auto U32 = [&Bytes](uint32 Value) { for (int32 Shift = 0; Shift < 32; Shift += 8) { Bytes.Add((Value >> Shift) & 0xFF); } };
	Bytes.Append(reinterpret_cast<const uint8*>("ACPJ"), 4);
	U16(1); U16(0); U32(32); U32(4); U32(Parents.Num()); U32(SetupId);
	Bytes.AddZeroed(8);
	for (const int16 Parent : Parents)
	{
		U16(static_cast<uint16>(Parent));
		U16(0);
	}
	return Bytes;
}

// A 20 cm column on the part's +Z axis in part-local space, one surface.
static FAcRuntimeStaticMeshData MakeColumn()
{
	FAcRuntimeStaticMeshData Mesh;
	for (int32 Index = 0; Index <= 4; ++Index)
	{
		Mesh.Vertices.Add({FVector3f(0.0f, 0.0f, Index * 5.0f), FVector3f(1.0f, 0.0f, 0.0f), FVector2f(0.0f, Index / 4.0f)});
	}
	Mesh.Indices = {0, 1, 2, 2, 3, 4};
	Mesh.Sections.Add({0x08000001, 0, 6});
	return Mesh;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcRestoredCharacterPartsTest,
	"AcBridge.Characters.RestoredParts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRestoredCharacterPartsTest::RunTest(const FString&)
{
	constexpr uint32 SetupId = 0x02000001;
	FAcRestoredPartJoints Joints;
	FString Error;
	if (!TestTrue(TEXT("a well-formed joint table decodes"),
			FAcRestoredPartJoints::Decode(MakeTestJoints(SetupId, {-1, 0, 1}), SetupId, Joints, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("parents"), Joints.Parents, TArray<int32>({INDEX_NONE, 0, 1}));
	FAcRestoredPartJoints Rejected;
	TestFalse(TEXT("another Setup's table is rejected"),
		FAcRestoredPartJoints::Decode(MakeTestJoints(SetupId, {-1, 0, 1}), 0x02000002, Rejected, Error));
	TestFalse(TEXT("a part that is its own parent is rejected"),
		FAcRestoredPartJoints::Decode(MakeTestJoints(SetupId, {-1, 1, 1}), SetupId, Rejected, Error));
	TestFalse(TEXT("a parent out of range is rejected"),
		FAcRestoredPartJoints::Decode(MakeTestJoints(SetupId, {-1, 0, 7}), SetupId, Rejected, Error));

	// The Classic rig: Root + three parts stacked 20 cm apart, every part bone under Root.
	FAcRuntimeSkeletalMeshData Rig;
	Rig.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
	for (int32 Part = 0; Part < 3; ++Part)
	{
		Rig.Bones.Add({FName(*FString::Printf(TEXT("Part%02d"), Part)), 0, FTransform(FVector(0, 0, Part * 20.0))});
	}
	Rig.Vertices.AddDefaulted(3);
	for (FAcRuntimeSkinnedVertex& Vertex : Rig.Vertices)
	{
		Vertex.BoneIndex = 1;
	}
	Rig.Indices = {0, 1, 2};
	USkeleton* RigSkeleton = nullptr;
	USkeletalMesh* RigMesh = FAcRuntimeSkeletalMesh::Build(Rig, RigSkeleton, Error);
	if (!TestNotNull(TEXT("the Classic rig builds"), RigMesh))
	{
		AddError(Error);
		return false;
	}

	// Parts 0 and 1 have pieces; part 2 (say, a bare hand slot) has none.
	const FAcRuntimeStaticMeshData Column = MakeColumn();
	TArray<FAcRestoredOutfitPiece> Pieces;
	for (int32 Part = 0; Part < 2; ++Part)
	{
		FAcRestoredOutfitPiece& Piece = Pieces.AddDefaulted_GetRef();
		Piece.PartIndex = Part;
		Piece.Mesh = &Column;
		Piece.SectionSlots = {Part};
	}
	FAcRuntimeSkeletalMeshData Outfit;
	if (!TestTrue(TEXT("the outfit maps onto the rig"),
			AcRestoredCharacterParts::MakeOutfitMeshData(RigMesh->GetRefSkeleton(), Joints, Pieces, Outfit, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("every piece vertex is placed"), Outfit.Vertices.Num(), 10);
	TestEqual(TEXT("part 1 sits at its bind pose"), Outfit.Vertices[5].Position.Z, 20.0f);
	// Part 1's bottom vertex is on the joint pivot (part 1's origin): an even blend with part 0.
	TestEqual(TEXT("the pivot vertex stays on its own bone"), Outfit.Vertices[5].BoneIndex, static_cast<uint16>(2));
	TestEqual(TEXT("the pivot vertex follows its parent too"), Outfit.Vertices[5].AdditionalBoneIndices[0], static_cast<uint16>(1));
	TestEqual(TEXT("an even blend at the pivot"), Outfit.Vertices[5].BoneWeights[1], 0.5f);
	// Reach 20 cm caps the band at 5 cm: 10 cm up is outside it.
	TestEqual(TEXT("a vertex beyond the band is rigid"), Outfit.Vertices[7].BoneWeights[0], 1.0f);
	TestEqual(TEXT("part 0's top vertex blends toward its child"), Outfit.Vertices[4].AdditionalBoneIndices[0], static_cast<uint16>(2));
	TestEqual(TEXT("sections keep their pieces' slots"), Outfit.Sections[1].MaterialIndex, 1);
	TestEqual(TEXT("sections name their part"), Outfit.Sections[1].PartIndex, 1);

	// Cursor picking tests the outfit's per-bone boxes (#3499): each hugs its piece in its bone's
	// space -- the pivot blend may reach a few cm past the joint -- and an empty part has none.
	const FAcRuntimeSkeletalBoundsBasis Basis = FAcRuntimeSkeletalMesh::MakeBoundsBasis(Outfit);
	if (TestEqual(TEXT("a box slot per bone"), Basis.BoneBoxes.Num(), Rig.Bones.Num()))
	{
		const FBox3f& PartOne = Basis.BoneBoxes[2];
		TestTrue(TEXT("part 1's box is its column"), PartOne.IsValid && FMath::IsNearlyEqual(PartOne.Max.Z, 20.0f) &&
			PartOne.Min.Z >= -5.0f && PartOne.Min.Z <= 0.0f && FMath::IsNearlyZero(PartOne.GetExtent().X));
		TestFalse(TEXT("a part with no piece has no box"), static_cast<bool>(Basis.BoneBoxes[3].IsValid));
		TestFalse(TEXT("nor does the root"), static_cast<bool>(Basis.BoneBoxes[0].IsValid));
		// Part 0's top vertex leans on part 1, which moves it without owning it: a skirt would double the figure's frame.
		TestTrue(TEXT("a shared vertex is measured once"), Basis.OwnBoxes.Num() == Rig.Bones.Num() &&
			FMath::IsNearlyZero(Basis.OwnBoxes[2].Min.Z) && FMath::IsNearlyEqual(Basis.OwnBoxes[2].Max.Z, 20.0f));
	}

	// Worn garments (ADR 0056) may cover every part: with no piece, the base outfit is only the rig's bones.
	FAcRuntimeSkeletalMeshData Bare;
	TestFalse(TEXT("an outfit with no piece is refused"),
		AcRestoredCharacterParts::MakeOutfitMeshData(RigMesh->GetRefSkeleton(), Joints, {}, Bare, Error));
	TestTrue(TEXT("unless a garment will supply its geometry"),
		AcRestoredCharacterParts::MakeOutfitMeshData(RigMesh->GetRefSkeleton(), Joints, {}, Bare, Error, true));
	TestEqual(TEXT("the bare outfit still carries the rig's bones"), Bare.Bones.Num(), Rig.Bones.Num());

	FAcRestoredPartJoints WrongRig;
	FAcRestoredPartJoints::Decode(MakeTestJoints(SetupId, {-1, 0}), SetupId, WrongRig, Error);
	TestFalse(TEXT("a joint table that disagrees with the rig is refused"),
		AcRestoredCharacterParts::MakeOutfitMeshData(RigMesh->GetRefSkeleton(), WrongRig, Pieces, Outfit, Error));
	return true;
}

#endif
