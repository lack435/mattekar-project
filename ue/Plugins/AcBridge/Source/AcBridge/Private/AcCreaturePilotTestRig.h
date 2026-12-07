#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCreaturePilotFit.h"

/** A synthetic humanoid for the creature pilot tests: no retail data. */
namespace AcCreaturePilotTestRig
{
	using ERole = FAcCreaturePilotLayout::ERole;

	/** The rest pose by role (cm, left at -X, facing -Y), 156 cm tall. */
	inline TArray<FTransform> RolePose()
	{
		TArray<FTransform> Roles;
		Roles.SetNum(ERole::RoleCount);
		const TPair<ERole, FVector> Positions[] = {
			{ERole::Pelvis,FVector(0,0,90)}, {ERole::Chest,FVector(0,0,120)}, {ERole::Head,FVector(0,-4,158)},
			{ERole::LeftArm,FVector(-22,0,148)}, {ERole::LeftForeArm,FVector(-29,-4,106)}, {ERole::LeftHand,FVector(-29,-12,90)},
			{ERole::RightArm,FVector(22,0,148)}, {ERole::RightForeArm,FVector(29,-4,106)}, {ERole::RightHand,FVector(29,-12,90)},
			{ERole::LeftUpLeg,FVector(-10,0,92)}, {ERole::LeftLeg,FVector(-9,0,53)}, {ERole::LeftFoot,FVector(-8,8,9)}, {ERole::LeftToe,FVector(-9,-3,2)},
			{ERole::RightUpLeg,FVector(10,0,92)}, {ERole::RightLeg,FVector(9,0,53)}, {ERole::RightFoot,FVector(8,8,9)}, {ERole::RightToe,FVector(9,-3,2)}};
		for (const TPair<ERole, FVector>& Entry : Positions) { Roles[Entry.Key] = FTransform(Entry.Value); }
		return Roles;
	}

	/** Roles placed in a Local part order. */
	inline TArray<FTransform> InLayout(TConstArrayView<FTransform> Roles, const FAcCreaturePilotLayout& Layout)
	{
		TArray<FTransform> Parts;
		Parts.SetNum(ERole::RoleCount);
		for (int32 Role = 0; Role < ERole::RoleCount; ++Role) { Parts[Layout.Parts[Role]] = Roles[Role]; }
		return Parts;
	}

	/** The 28-bone authored humanoid with its joints at Roles' positions and short chains in between, and a sole
	 *  vertex under each foot. */
	inline FAcRuntimeSkeletalMeshData Mesh(TConstArrayView<FTransform> Roles)
	{
		FAcRuntimeSkeletalMeshData Data;
		const TCHAR* Names[] = {TEXT("Hips"),TEXT("Spine"),TEXT("Spine01"),TEXT("Spine02"),TEXT("neck"),TEXT("Head"),TEXT("head_end"),TEXT("headfront"),
			TEXT("LeftShoulder"),TEXT("LeftArm"),TEXT("LeftForeArm"),TEXT("LeftHand"),TEXT("LeftHand_End"),
			TEXT("RightShoulder"),TEXT("RightArm"),TEXT("RightForeArm"),TEXT("RightHand"),TEXT("RightHand_End"),
			TEXT("LeftUpLeg"),TEXT("LeftLeg"),TEXT("LeftFoot"),TEXT("LeftToeBase"),TEXT("LeftToe_end"),
			TEXT("RightUpLeg"),TEXT("RightLeg"),TEXT("RightFoot"),TEXT("RightToeBase"),TEXT("RightToe_end")};
		const int32 Parents[] = {-1,0,1,2,3,4,5,5,3,8,9,10,11,3,13,14,15,16,0,18,19,20,21,0,23,24,25,26};
		const ERole AuthoredRole[] = {ERole::Pelvis,ERole::Chest,ERole::Chest,ERole::Chest,ERole::Head,ERole::Head,ERole::Head,ERole::Head,
			ERole::Chest,ERole::LeftArm,ERole::LeftForeArm,ERole::LeftHand,ERole::LeftHand,
			ERole::Chest,ERole::RightArm,ERole::RightForeArm,ERole::RightHand,ERole::RightHand,
			ERole::LeftUpLeg,ERole::LeftLeg,ERole::LeftFoot,ERole::LeftToe,ERole::LeftToe,
			ERole::RightUpLeg,ERole::RightLeg,ERole::RightFoot,ERole::RightToe,ERole::RightToe};
		TArray<FTransform> Rest;
		for (int32 Index = 0; Index < 28; ++Index)
		{
			FVector World = Roles[AuthoredRole[Index]].GetTranslation() + FVector(0,0,Index == 2 || Index == 3 || Index == 6 || Index == 7 ? Index : 0);
			if (Index == 12 || Index == 17 || Index == 22 || Index == 27) { World += FVector(0,-6,-2); }
			const FVector Local = Parents[Index] >= 0 ? World - Rest[Parents[Index]].GetTranslation() : World;
			Data.Bones.Add({Names[Index],Parents[Index],FTransform(Local)});
			Rest.Add(FTransform(World));
		}
		for (const int32 Foot : {20,25})
		{
			FAcRuntimeSkinnedVertex Vertex;
			Vertex.Position = FVector3f(Rest[Foot].GetTranslation()-FVector(0,0,5));
			Vertex.BoneIndex = Foot; Data.Vertices.Add(Vertex);
		}
		return Data;
	}
}
#endif
