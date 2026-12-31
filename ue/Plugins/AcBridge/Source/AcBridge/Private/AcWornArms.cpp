// How a worn garment's arms turn with the body under them (ADR 0056, #4940).
#include "AcWornGarments.h"

#include "AcGarmentSeams.h"

// The human-order parts of a body's bind, and the first part of each arm: the forearm and the hand follow it.
static constexpr int32 AcWornArmBindParts = 17;
static constexpr int32 AcWornTurnedArms[] = {10, 13};
// A garment whose arm joints lie this near the man's is made on them; the robe's lie 2 to 6 cm off.
static constexpr double AcWornManJointCm = 0.5;

static bool AcWornOnManJoints(TConstArrayView<FTransform> AuthoredRest, TConstArrayView<int32> BoneParts,
	TConstArrayView<FTransform> ManBinds, int32 UpperArm)
{
	for (int32 Part = UpperArm; Part < UpperArm + 3; ++Part)
	{
		const int32 Joint = BoneParts.Find(Part);
		if (Joint == INDEX_NONE || !AuthoredRest[Joint].GetLocation().Equals(ManBinds[Part].GetLocation(), AcWornManJointCm))
		{
			return false;
		}
	}
	return true;
}

FTransform AcWornGarments::CapTurn(const FAcGarmentHinge& Hinge, TConstArrayView<FTransform> AuthoredRest,
	TConstArrayView<int32> BoneParts, int32 UpperPart, int32 LowerPart, TFunctionRef<FTransform(int32 Part)> PartOf,
	TConstArrayView<FTransform> ManBinds)
{
	for (const int32 UpperArm : AcWornTurnedArms)
	{
		if (UpperPart != UpperArm || !AcWornOnManJoints(AuthoredRest, BoneParts, ManBinds, UpperArm))
		{
			continue;
		}
		// The chest rests on every human body as on the man's.
		const FTransform Upper = PartOf(UpperPart);
		const bool bForeArm = LowerPart == UpperArm + 1;
		const FTransform LowerRest = bForeArm ? ManBinds[LowerPart] : FTransform::Identity;
		FAcGarmentHinge OnMan = Hinge;
		OnMan.Shaft = ManBinds[UpperArm + 1].GetLocation() - ManBinds[UpperArm].GetLocation();
		const FTransform Capped = OnMan.PoseJoint(ManBinds[UpperPart], LowerRest, Upper, bForeArm ? PartOf(LowerPart) : LowerRest);
		return Upper.Inverse() * Capped;
	}
	return FTransform::Identity;
}

TArray<FTransform> AcWornGarments::ManArmBinds()
{
	TArray<FTransform> Binds;
	Binds.Init(FTransform::Identity, AcWornArmBindParts);
	Binds[10] = FTransform(FQuat(0.08657, -0.06199, 0.96989, -0.21905).GetNormalized(), FVector(-22.5508, 1.7882, 149.2420));
	Binds[11] = FTransform(FQuat(0.03844, 0.22766, 0.94662, -0.22497).GetNormalized(), FVector(-29.6959, -4.3030, 105.6980));
	Binds[12] = FTransform(FQuat(0.02232, 0.22380, 0.94713, -0.22881).GetNormalized(), FVector(-29.1916, -11.9243, 90.5107));
	Binds[13] = FTransform(FQuat(-0.09036, -0.07980, 0.96803, 0.21998).GetNormalized(), FVector(22.5508, 1.7882, 149.2420));
	Binds[14] = FTransform(FQuat(-0.04102, 0.19613, 0.95024, 0.23852).GetNormalized(), FVector(30.3198, -2.4884, 105.4180));
	Binds[15] = FTransform(FQuat(-0.02484, 0.19204, 0.95080, 0.24182).GetNormalized(), FVector(30.0545, -9.1575, 89.7832));
	return Binds;
}

void AcWornGarments::TurnArms(TConstArrayView<FTransform> AuthoredRest, TConstArrayView<int32> BoneParts,
	TConstArrayView<FTransform> PartBinds, TConstArrayView<FTransform> ManBinds, TArray<FTransform>& InOutFitted)
{
	if (PartBinds.Num() < AcWornArmBindParts || ManBinds.Num() < AcWornArmBindParts || AuthoredRest.Num() != InOutFitted.Num() ||
		BoneParts.Num() != InOutFitted.Num())
	{
		return;
	}
	for (const int32 UpperArm : AcWornTurnedArms)
	{
		if (!AcWornOnManJoints(AuthoredRest, BoneParts, ManBinds, UpperArm))
		{
			continue;
		}
		for (int32 Bone = 0; Bone < InOutFitted.Num(); ++Bone)
		{
			const int32 Part = BoneParts[Bone];
			if (Part == UpperArm || Part == UpperArm + 1)
			{
				InOutFitted[Bone] = AuthoredRest[Bone] * ManBinds[Part].Inverse() * PartBinds[Part];
			}
		}
	}
}
