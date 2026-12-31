#include "AcCreatureDrool.h"
#include "AcCreatureBindings.h"
#include "AcCreatureWaterBasin.h"
#include "AcCreatureWaterPose.h"
#include "AcCreaturePilotFx.h"
#include "AcCreaturePilotMaterial.h"
#include "AcCreaturePilotPayload.h"
#include "AcRuntimeSkeletalMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureDroolTest,
	"AcBridge.CreaturePilot.Drool", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Cut through the free streams. Triangle edges meet in pairs around a
// closed contour, including at a duplicated UV seam. A ribbon ends in air.
static bool HasClosedWaterCrossSection(const FAcWaterBasinMeshBuffers& Mesh, const FVector& Normal, double Distance)
{
	TArray<FVector> Unpaired;
	bool bCrossed = false;
	for (int32 Triangle = 0; Triangle < Mesh.Triangles.Num(); Triangle += 3)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FVector& A = Mesh.Positions[Mesh.Triangles[Triangle + Corner]];
			const FVector& B = Mesh.Positions[Mesh.Triangles[Triangle + (Corner + 1) % 3]];
			const double Start = FVector::DotProduct(A, Normal);
			const double End = FVector::DotProduct(B, Normal);
			if ((Start < Distance) == (End < Distance))
			{
				continue;
			}
			bCrossed = true;
			const FVector Cut = FMath::Lerp(A, B, (Distance - Start) / (End - Start));
			const int32 Match = Unpaired.IndexOfByPredicate([&](const FVector& Point) { return Point.Equals(Cut, 0.001); });
			if (Match == INDEX_NONE)
			{
				Unpaired.Add(Cut);
			}
			else
			{
				Unpaired.RemoveAtSwap(Match, 1, EAllowShrinking::No);
			}
		}
	}
	return bCrossed && Unpaired.IsEmpty();
}

static void TestWaterPose(FAutomationTestBase& Test)
{
	const TArray<FName> Bones = {TEXT("pelvis"), TEXT("torso"), TEXT("shoulder_l"), TEXT("forearm_l"),
		TEXT("shoulder_r"), TEXT("forearm_r"), TEXT("shin_l"), TEXT("shin_r"), TEXT("thigh_l"), TEXT("thigh_r")};
	FAcCreatureWaterPose Still;
	FAcCreatureWaterPose Moving;
	if (!Test.TestTrue(TEXT("water pose recognizes the rig"), Still.Initialize(Bones) && Moving.Initialize(Bones)))
	{
		return;
	}
	const FQuat Facing(FVector::UpVector, UE_DOUBLE_PI);
	const TArray<FTransform> Rest = {
		FTransform(Facing, FVector(0, 0, 128)), FTransform(Facing, FVector(0, -6, 182)),
		FTransform(Facing, FVector(-45, -6, 227)), FTransform(Facing, FVector(-70, -6, 158)),
		FTransform(Facing, FVector(45, -6, 227)), FTransform(Facing, FVector(70, -6, 158)),
		FTransform(Facing, FVector(-22, 4, 68.5)),
		FTransform(Facing * FQuat(FVector::ForwardVector, 0.4), FVector(22, 4, 90)),
		FTransform(Facing, FVector(-12, 0, 127)), FTransform(Facing, FVector(9, 0, 127))};
	TArray<FTransform> Pose = Rest;
	Still.Apply(Pose, FTransform::Identity, 1.0);
	Test.TestTrue(TEXT("brow leads and elbow clears the core"), Pose[1].GetLocation().Y < -13.0 &&
		Pose[3].GetLocation().Y > 18.0 && Pose[3].TransformPosition(FVector(0, 0, -64)).Y < Pose[3].GetLocation().Y);
	const double Lift = Pose[1].GetLocation().Z;
	const FVector Full = Pose[1].GetScale3D();
	const FTransform Basin = Pose[0];
	const FVector Sole(14, 8, -68.5);
	Test.TestTrue(TEXT("shorter legs keep the planted and raised soles on their paths"),
		Basin.GetLocation().Z < Rest[0].GetLocation().Z && Pose[8].GetScale3D().Z < 1.0 &&
		Pose[6].TransformPosition(Sole).Equals(Rest[6].TransformPosition(Sole), 0.001) &&
		Pose[7].TransformPosition(Sole).Equals(Rest[7].TransformPosition(Sole), 0.001));
	Test.TestTrue(TEXT("the chest sits closer to the basin without collapsing the shoulder span"),
		Lift - Basin.GetLocation().Z < Rest[1].GetLocation().Z - Rest[0].GetLocation().Z &&
		Pose[4].GetLocation().X - Pose[2].GetLocation().X > 80.0);
	Pose = Rest;
	Still.Apply(Pose, FTransform::Identity, 3.0);
	Test.TestTrue(TEXT("chest settles without pulling up the basin or foot"), Pose[1].GetLocation().Z < Lift - 3.0 &&
		Pose[0].Equals(Basin) && Pose[6].TransformPosition(Sole).Equals(Rest[6].TransformPosition(Sole), 0.001));
	const FVector Low = Pose[1].GetScale3D();
	Test.TestTrue(TEXT("the crown pools as it lowers without losing volume"), Full.Z > Low.Z + 0.08 &&
		Low.X > Full.X && FMath::IsNearlyEqual(Pose[1].GetDeterminant(), 1.0, 0.001));

	// Compare two identical pulses. Only one moves forward and stops.
	double Trail = 0.0;
	bool bLagged = false;
	bool bOvershot = false;
	bool bCrownTrailed = false;
	bool bJoined = true;
	const FVector Elbow = Rest[2].InverseTransformPosition(Rest[3].GetLocation());
	for (int32 Frame = 0; Frame <= 108; ++Frame)
	{
		const double Time = 4.0 + Frame / 60.0;
		Pose = Rest;
		TArray<FTransform> Control = Rest;
		Still.Apply(Control, FTransform::Identity, Time);
		Moving.Apply(Pose, FTransform(FVector(0, -4.0 * FMath::Min(Frame, 8), 0)), Time);
		const FVector Brow(0, 0, 82);
		bCrownTrailed |= Frame <= 8 && Pose[1].TransformPosition(Brow).Y > Control[1].TransformPosition(Brow).Y + 4.0;
		bJoined &= FVector::Distance(Pose[2].TransformPosition(Elbow), Pose[3].GetLocation()) < 6.0;
		const FVector Tip(0, 0, -64);
		Trail = Pose[3].TransformPosition(Tip).Y - Control[3].TransformPosition(Tip).Y;
		bLagged |= Frame <= 8 && Trail > 5.0;
		bOvershot |= Frame > 8 && Trail < -0.5;
	}
	Test.TestTrue(TEXT("the crown trails the core and the elbow stays joined"), bCrownTrailed && bJoined);
	Test.TestTrue(TEXT("the hand trails, overtakes and settles"), bLagged && bOvershot && FMath::Abs(Trail) < 0.25);
	Pose = Rest;
	Moving.Apply(Pose, FTransform(FVector(5000, 0, 0)), 5.81);
	FAcCreatureWaterPose Fresh;
	Fresh.Initialize(Bones);
	TArray<FTransform> Control = Rest;
	Fresh.Apply(Control, FTransform::Identity, 5.81);
	Test.TestTrue(TEXT("teleport has no residual swing"), Pose[3].Equals(Control[3], 0.001));

	// Sweep a horizontal arm out, then brake. The water furthest from
	// the shoulder should still be arriving after the rig has stopped.
	for (const int32 Rate : {30, 60})
	{
		FAcCreatureWaterPose Strike;
		Strike.Initialize(Bones);
		const double Start = Rest[2].GetLocation().X;
		double Extension = 0.0;
		double Travel = 0.0;
		for (int32 Frame = 0; Frame <= Rate / 3; ++Frame)
		{
			const double Seconds = static_cast<double>(Frame) / Rate;
			const FQuat Sweep = FQuat(FVector::UpVector, -UE_DOUBLE_PI * FMath::Min(Seconds, 1.0 / 6.0))
				* FQuat(FVector::ForwardVector, UE_DOUBLE_HALF_PI);
			Pose = Rest;
			Pose[2].SetRotation(Sweep);
			Pose[3].SetRotation(Sweep);
			Pose[3].SetLocation(Pose[2].TransformPosition(FVector(0, 0, -70)));
			Strike.Apply(Pose, FTransform::Identity, Seconds);
			Travel = Pose[3].TransformPosition(FVector(0, 0, -64)).X - Start;
			if (Frame == Rate / 6)
			{
				Extension = Travel;
			}
		}
		Test.TestTrue(TEXT("raised wrist follows through after the swing stops"), Extension > 0.0 &&
			Travel > Extension + 20.0);
	}
}

static void TestWaterFlow(FAutomationTestBase& Test)
{
	// Water strikes the ground at the feet or under a falling hand. A raised limb
	// must stop spraying, and already released water trails behind a moving wrist.
	FAcCreatureWaterBasinSim BasinSim;
	BasinSim.Reset(941);
	FAcWaterBasinPose Poses[2];
	Poses[0].Bone = TEXT("shin_l");
	Poses[0].BoneWorld.SetLocation(FVector(0.0, 0.0, 9.0));
	Poses[1].Bone = TEXT("forearm_r");
	Poses[1].BoneWorld.SetLocation(FVector(90.0, 0.0, 86.0));
	FAcWaterBasinMeshBuffers BasinBuffers;
	double Seconds = 0.0;
	const auto StepWater = [&]()
	{
		Seconds += 1.0 / 60.0;
		BasinSim.Step(MakeArrayView(Poses), 1.0, Seconds, 0.0, BasinBuffers);
	};
	StepWater();
	const int32 VertexCount = BasinBuffers.Positions.Num();
	const FVector RestLight = BasinSim.GetSprings()[3].Center;
	Test.TestEqual(TEXT("missing left wrist has no magic"), BasinSim.GetSprings()[2].Brightness, 0.0f);
	Test.TestTrue(TEXT("water sheets have geometry"), VertexCount > 0 && !BasinBuffers.Triangles.IsEmpty());
	Test.TestEqual(TEXT("a planted column drains without throwing spray"), BasinSim.GetSplashSources()[0].Intensity, 0.0f);
	Test.TestEqual(TEXT("still wrist sheds no swing spray"), BasinSim.GetSplashSources()[5].Intensity, 0.0f);
	Test.TestTrue(TEXT("low hand reaches the ground"), BasinSim.GetSplashSources()[3].Intensity > 0.0f);
	bool bKneeBreak = false;
	bool bKneeQuiet = false;
	bool bWristBreak = false;
	for (int32 Frame = 0; Frame < 132; ++Frame)
	{
		StepWater();
		const FAcWaterSplashSource& Knee = BasinSim.GetSplashSources()[8];
		const FAcWaterSplashSource& Wrist = BasinSim.GetSplashSources()[11];
		bKneeBreak |= Knee.Intensity > 0.2f && Knee.WorldVelocity.X > 0.0 && Knee.WorldPosition.Z > 60.0;
		bKneeQuiet |= Knee.Intensity == 0.0f;
		bWristBreak |= Wrist.Intensity > 0.2f && Wrist.WorldVelocity.X < 0.0 && Wrist.WorldVelocity.Z < 0.0
			&& Wrist.WorldPosition.Z > 0.0 && Wrist.WorldPosition.Z < RestLight.Z;
	}
	Test.TestTrue(TEXT("knee spray breaks outward and subsides between crests"), bKneeBreak && bKneeQuiet);
	Test.TestTrue(TEXT("spray leaves the falling water below the wrist"), bWristBreak);
	Poses[0].BoneWorld.SetLocation(FVector(0.0, 0.0, 60.0));
	Poses[1].BoneWorld.SetLocation(FVector(145.0, 0.0, 196.0));
	StepWater();
	Test.TestTrue(TEXT("the wrist carries its spring when thrown"),
		(BasinSim.GetSprings()[3].Center - RestLight).Equals(FVector(55.0, 0.0, 110.0), 0.01));
	Test.TestTrue(TEXT("lifted ankle still carries luminous water"),
		BasinSim.GetSprings()[0].Center.Z > 60.0 && BasinSim.GetSprings()[0].Brightness > 0.0f);
	Test.TestEqual(TEXT("lifted foot stops spraying"), BasinSim.GetSplashSources()[0].Intensity, 0.0f);
	Test.TestTrue(TEXT("swing tears at the trailing lip"), BasinSim.GetSplashSources()[5].Intensity > 0.0f);
	Test.TestTrue(TEXT("old fall still lands under original wrist"),
		BasinSim.GetSplashSources()[3].Intensity > 0.0f && FMath::IsNearlyEqual(BasinSim.GetSplashSources()[3].WorldPosition.X, 90.0));
	bool bReleasedWater = false;
	for (int32 Frame = 0; Frame < 45; ++Frame)
	{
		StepWater();
		if (Frame < 18 && !bReleasedWater)
		{
			for (int32 Index = 0; Index < BasinBuffers.Positions.Num(); ++Index)
			{
				const FVector& Point = BasinBuffers.Positions[Index];
				if (FMath::Abs(Point.X - 90.0) < 24.0 && Point.Z < 26.0 && BasinBuffers.Colors[Index].A > 0.4f)
				{
					bReleasedWater = true;
					break;
				}
			}
		}
	}
	Test.TestTrue(TEXT("visible drops keep falling below the old wrist after a swing"), bReleasedWater);
	Test.TestEqual(TEXT("high stream breaks up before reaching ground"), BasinSim.GetSplashSources()[3].Intensity, 0.0f);
	Test.TestEqual(TEXT("wrist spray subsides after swing"), BasinSim.GetSplashSources()[5].Intensity, 0.0f);
	Test.TestEqual(TEXT("water sheet topology stable"), BasinBuffers.Positions.Num(), VertexCount);
	for (FAcWaterBasinPose& Pose : Poses)
	{
		Pose.BoneWorld.AddToTranslation(FVector(5000.0, 0.0, 0.0));
	}
	StepWater();
	Test.TestFalse(TEXT("no water left behind on teleport"), BasinBuffers.Positions.ContainsByPredicate(
		[](const FVector& Position) { return Position.ContainsNaN() || Position.X < 4700.0; }));

	// Follow one foot so the hand stream cannot mask a missing ground wash.
	BasinSim.Reset(941);
	FAcWaterBasinPose Foot[1];
	Foot[0].Bone = TEXT("shin_l");
	const auto MoveFoot = [&](double Time, double X, double Height)
	{
		Foot[0].BoneWorld.SetLocation(FVector(X, 0.0, Height));
		BasinSim.Step(MakeArrayView(Foot), 1.0, Time, 0.0, BasinBuffers);
	};
	const auto HasOldWash = [&]()
	{
		for (int32 Index = 0; Index < BasinBuffers.Positions.Num(); ++Index)
		{
			const FVector& Point = BasinBuffers.Positions[Index];
			if (Point.X < 40.0 && Point.Z < 8.0 && BasinBuffers.Colors[Index].A > 0.25f)
			{
				return true;
			}
		}
		return false;
	};
	MoveFoot(0.0, 0.0, 9.0);
	MoveFoot(0.1, 0.0, 9.0);
	MoveFoot(0.12, 90.0, 55.0);
	MoveFoot(0.2, 90.0, 55.0);
	MoveFoot(0.3, 90.0, 55.0);
	Test.TestTrue(TEXT("released water spreads at the old contact after lift-off"), HasOldWash());
	bool bStretched = false;
	for (int32 Index = 0; Index < BasinBuffers.Triangles.Num(); Index += 3)
	{
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const int32 A = BasinBuffers.Triangles[Index + Edge];
			const int32 B = BasinBuffers.Triangles[Index + (Edge + 1) % 3];
			bStretched |= (BasinBuffers.Colors[A].A > 0.0f || BasinBuffers.Colors[B].A > 0.0f)
				&& FMath::Abs(BasinBuffers.Positions[A].X - BasinBuffers.Positions[B].X) > 50.0;
		}
	}
	Test.TestFalse(TEXT("a quick lift leaves no streak across the gap"), bStretched);
	MoveFoot(0.4, 104.0, 32.0);
	MoveFoot(0.5, 110.0, 9.0);
	const FAcWaterSplashSource& Landing = BasinSim.GetSplashSources()[0];
	Test.TestTrue(TEXT("landing throws water with the step"), Landing.Intensity > 0.2f && Landing.WorldVelocity.X > 0.0);
	for (int32 Frame = 6; Frame <= 13; ++Frame)
	{
		MoveFoot(Frame * 0.1, 110.0, 9.0);
	}
	Test.TestEqual(TEXT("spray settles with the foot"), BasinSim.GetSplashSources()[0].Intensity, 0.0f);
	Test.TestFalse(TEXT("old ground wash dissipates"), HasOldWash());

	// In the Local combat stance the torso rotates by half a turn. The
	// streams must then land on the player's side of the chest (-Y).
	FAcWaterBasinPose UpperBody[2];
	UpperBody[0].Bone = TEXT("torso");
	UpperBody[0].BoneWorld = FTransform(FRotator(0.0, 180.0, 0.0), FVector(0.0, 0.0, 265.0));
	UpperBody[1].Bone = TEXT("shoulder_l");
	UpperBody[1].BoneWorld = FTransform(FRotator(0.0, 180.0, 0.0), FVector(-64.0, 0.0, 234.0));
	BasinSim.Reset(941);
	double UpperReach = 0.0;
	double LowerReach = 0.0;
	const auto StepCrest = [&]()
	{
		Seconds += 1.0 / 60.0;
		BasinSim.Step(MakeArrayView(UpperBody), 1.0, Seconds, 0.0, BasinBuffers);
		double Extent = 0.0;
		for (int32 Index = 0; Index < BasinBuffers.Positions.Num(); ++Index)
		{
			if (BasinBuffers.Colors[Index].A > 0.3f)
			{
				const FVector& Point = BasinBuffers.Positions[Index];
				Extent = FMath::Max(Extent, -Point.X);
				// Compare the profile over a full pulse, allowing gaps between
				// drops. With the torso still, the fall should never hook back.
				if (FMath::Abs(Point.X) < 12.0)
				{
					if (Point.Z >= 210.0 && Point.Z <= 220.0)
					{
						UpperReach = FMath::Max(UpperReach, -Point.Y);
					}
					if (Point.Z >= 155.0 && Point.Z <= 177.0)
					{
						LowerReach = FMath::Max(LowerReach, -Point.Y);
					}
				}
			}
		}
		return Extent;
	};
	const double RestExtent = StepCrest();
	Test.TestTrue(TEXT("chest water flows in front of combat rig"), BasinBuffers.Positions.ContainsByPredicate(
		[](const FVector& Point) { return FMath::Abs(Point.X) < 18.0 && Point.Y < -36.0 && Point.Z < 225.0; }));
	bool bCrestMoved = false;
	bool bShoulderSpray = false;
	for (int32 Frame = 0; Frame < 60; ++Frame)
	{
		const double Extent = StepCrest();
		const FAcWaterSplashSource& Shoulder = BasinSim.GetSplashSources()[6];
		bShoulderSpray |= Shoulder.Intensity > 0.05f && Shoulder.WorldVelocity.X < 0.0;
		bCrestMoved |= Extent > 90.0 && FMath::Abs(Extent - RestExtent) > 3.0;
	}
	Test.TestTrue(TEXT("turned shoulder crest sheds outward"), bShoulderSpray);
	Test.TestTrue(TEXT("shoulder silhouette rolls with the rig held still"), bCrestMoved);
	Test.TestTrue(TEXT("falling water clears the chest without curling back"), UpperReach > 0.0 && LowerReach + 1.0 >= UpperReach);

	// Sweep the chest away from the old fall. Water already below the
	// lip should keep dropping there, then clear within one free fall.
	FAcWaterBasinPose Pour[1] = {UpperBody[0]};
	BasinSim.Reset(941);
	BasinSim.Step(MakeArrayView(Pour), 1.0, 0.0, 0.0, BasinBuffers);
	Test.TestTrue(TEXT("chest streams close around their sides"),
		HasClosedWaterCrossSection(BasinBuffers, FVector::UpVector, 217.0));
	const auto HasTrailingWater = [&]()
	{
		for (int32 Index = 0; Index < BasinBuffers.Positions.Num(); ++Index)
		{
			const FVector& Point = BasinBuffers.Positions[Index];
			if (FMath::Abs(Point.X) < 30.0 && Point.Z < 200.0 && BasinBuffers.Colors[Index].A > 0.25f)
			{
				return true;
			}
		}
		return false;
	};
	for (int32 Frame = 1; Frame <= 30; ++Frame)
	{
		if (Frame <= 6)
		{
			Pour[0].BoneWorld.AddToTranslation(FVector(15.0, 0.0, 0.0));
		}
		BasinSim.Step(MakeArrayView(Pour), 1.0, Frame / 60.0, 0.0, BasinBuffers);
		if (Frame == 10)
		{
			Test.TestTrue(TEXT("released chest water survives a fast swing"), HasTrailingWater());
		}
	}
	Test.TestFalse(TEXT("the old chest fall clears under gravity"), HasTrailingWater());

	// The punch translates the forearm bone by over a metre. Its falling
	// wrist sheets cannot cover the gap back to the upper arm.
	BasinSim.Reset(941);
	FAcWaterBasinPose Arm[2];
	Arm[0].Bone = TEXT("shoulder_l");
	Arm[0].BoneWorld.SetLocation(FVector(48.0, 0.0, 228.0));
	Arm[1].Bone = TEXT("forearm_l");
	Arm[1].LocalCenter = FVector(15.0, 0.0, -34.0);
	Arm[1].BoneWorld.SetLocation(FVector(75.0, 0.0, 158.0));
	BasinSim.Step(MakeArrayView(Arm), 1.0, 1.0, 0.0, BasinBuffers);
	const int32 RestCount = BasinBuffers.Positions.Num();
	Arm[1].BoneWorld.AddToTranslation(FVector(0.0, 158.0, 0.0));
	BasinSim.Step(MakeArrayView(Arm), 1.0, 1.2, 0.0, BasinBuffers);
	bool bMidstream = false;
	for (int32 Index = 0; Index < BasinBuffers.Positions.Num(); ++Index)
	{
		const FVector& Point = BasinBuffers.Positions[Index];
		bMidstream |= Point.Y > 70.0 && Point.Y < 90.0 && Point.Z > 130.0 && BasinBuffers.Colors[Index].A > 0.6f;
	}
	Test.TestTrue(TEXT("extended punch carries water across the elbow gap"), bMidstream);
	Test.TestTrue(TEXT("the punch separates into closed currents"),
		HasClosedWaterCrossSection(BasinBuffers, FVector::RightVector, 80.0));
	Test.TestEqual(TEXT("punch keeps the same water topology"), BasinBuffers.Positions.Num(), RestCount);

	FAcWaterBasinPose Basin[1];
	Basin[0].Bone = TEXT("pelvis");
	Basin[0].BoneWorld.SetLocation(FVector(0.0, 0.0, 133.5));
	BasinSim.Reset(941);
	const auto PeakLight = [&](double Time)
	{
		BasinSim.Step(MakeArrayView(Basin), 1.0, Time, 0.0, BasinBuffers);
		float Peak = 0.0f;
		for (const FLinearColor& Color : BasinBuffers.Colors)
		{
			Peak = FMath::Max(Peak, Color.G * Color.A);
		}
		return Peak;
	};
	const float Peak = PeakLight(1.0);
	const float Trough = PeakLight(3.0);
	Test.TestTrue(TEXT("water rising around the core catches its pulse"), Peak > Trough + 0.2f);

	// Raise the chest so its falling curtain cannot reach the space
	// above the heart. Only the return current can fill that gap.
	FAcWaterBasinPose Lifted[2] = {Basin[0], UpperBody[0]};
	Lifted[1].BoneWorld.SetLocation(FVector(0.0, 0.0, 325.0));
	BasinSim.Reset(941);
	const auto HasReturnFlow = [&](double Time)
	{
		BasinSim.Step(MakeArrayView(Lifted), 1.0, Time, 0.0, BasinBuffers);
		for (int32 Index = 0; Index < BasinBuffers.Positions.Num(); ++Index)
		{
			const double Height = BasinBuffers.Positions[Index].Z;
			if (Height > 172.0 && Height < 181.0 && BasinBuffers.Colors[Index].A > 0.25f)
			{
				return true;
			}
		}
		return false;
	};
	Test.TestTrue(TEXT("the pulse lifts water above the heart"), HasReturnFlow(1.0));
	Test.TestTrue(TEXT("the rising streams have volume above the heart"),
		HasClosedWaterCrossSection(BasinBuffers, FVector::UpVector, 175.0));
	Test.TestFalse(TEXT("the return current recedes between pulses"), HasReturnFlow(3.0));

	// At normal reach, a current should still bridge the open waist at
	// low tide. The free falls pass outside this central cylinder.
	Lifted[1] = UpperBody[0];
	BasinSim.Reset(941);
	BasinSim.Step(MakeArrayView(Lifted), 1.0, 3.0, 0.0, BasinBuffers);
	bool bFeedsChest = false;
	for (int32 Index = 0; Index < BasinBuffers.Positions.Num(); ++Index)
	{
		const FVector& Point = BasinBuffers.Positions[Index];
		if (Point.Z > 195.0 && Point.Z < 210.0 && Point.SizeSquared2D() < FMath::Square(22.0)
			&& BasinBuffers.Colors[Index].A > 0.4f)
		{
			bFeedsChest = true;
			break;
		}
	}
	Test.TestTrue(TEXT("water reaches the floating chest between pulses"), bFeedsChest);
}

bool FAcCreatureDroolTest::RunTest(const FString& Parameters)
{
	const TArray<FVector> Lip = {FVector(0.0,0.0,100.0),FVector(3.0,0.0,100.0),FVector(-3.0,0.0,100.0)};
	FAcCreatureDroolSim Sim;
	Sim.Reset(Lip,1.0,7);
	TestFalse(TEXT("each strand draws its own length, so no two hang alike"),
		Sim.Strands[0].MaxLength == Sim.Strands[1].MaxLength && Sim.Strands[1].MaxLength == Sim.Strands[2].MaxLength);
	// Hang still until a drop lets go.
	for (int32 Frame = 0; Frame < 600 && Sim.NumDrops() == 0; ++Frame) { Sim.Step(Lip,FVector::ZeroVector,1.0,1.0 / 60.0); }
	TestTrue(TEXT("a strand stretches until a drop lets go"),Sim.NumDrops() > 0);
	for (const FAcCreatureDroolSim::FStrand& Strand : Sim.Strands)
	{
		TestTrue(TEXT("a strand stays pinned to its point on the lip"),Strand.Points[0].Equals(Lip[&Strand - Sim.Strands.GetData()],0.001));
		TestTrue(TEXT("and hangs below it"),Strand.Points[FAcCreatureDroolSim::Segments].Z <= Strand.Points[0].Z + 0.001);
	}

	// The head lifts 40 cm: the hanging strands follow it, the falling drop does not (it fell with
	// the head before, in the stateless particle system).
	const double DropBefore = Sim.Drops[0].Position.Z;
	TArray<FVector> Raised = Lip;
	for (FVector& Point : Raised) { Point.Z += 40.0; }
	Sim.Step(Raised,FVector::ZeroVector,1.0,1.0 / 60.0);
	TestTrue(TEXT("a released drop keeps falling in world space when the head lifts"),Sim.Drops[0].Position.Z < DropBefore);
	TestTrue(TEXT("the strand's root rides the lip up"),Sim.Strands[0].Points[0].Equals(Raised[0],0.001));

	// A teleport (or an origin rebase) restarts the strands there rather than stretching them across.
	TArray<FVector> Far = Lip;
	for (FVector& Point : Far) { Point.X += 5000.0; }
	Sim.Step(Far,FVector::ZeroVector,1.0,1.0 / 60.0);
	TestTrue(TEXT("a teleport restarts each strand at its new anchor"),Sim.Strands[1].Points[FAcCreatureDroolSim::Segments].Equals(Far[1],0.001));
	TestEqual(TEXT("and drops it left behind in the old coordinates go"),Sim.NumDrops(),0);
	// The same holds on a zero-length frame.
	for (int32 Frame = 0; Frame < 600 && Sim.NumDrops() == 0; ++Frame) { Sim.Step(Far,FVector::ZeroVector,1.0,1.0 / 60.0); }
	Sim.Step(Lip,FVector::ZeroVector,1.0,0.0);
	TestTrue(TEXT("a jump on a zero-length frame still restarts and clears"),
		Sim.NumDrops() == 0 && Sim.Strands[0].Points[0].Equals(Lip[0],0.001));

	TArray<FAcCreatureDroolSim::FBlob> Blobs;
	Sim.GetBlobs(1.0,Blobs);
	TestTrue(TEXT("every drop draws"),Blobs.Num() >= Sim.NumDrops());

	// fx.json: bones must be the mesh's, unknown fields and out-of-range sway are refused.
	const TArray<FName> Bones = {TEXT("Bone_003"),TEXT("Bone_004")};
	FAcCreaturePilotFx Fx;
	FString Error;
	TestTrue(TEXT("a valid fx.json reads"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"fur_sway_cm\":2.5,\"drool\":[{\"bone\":\"Bone_003\",\"position\":[0,-55.6,44]}]}"),
		Bones,Fx,Error) && Fx.FurSwayCm == 2.5f && Fx.Drool.Num() == 1 && Fx.Drool[0].Position.Equals(FVector(0.0,-55.6,44.0)));
	TestFalse(TEXT("a drool point on a bone the mesh lacks is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"drool\":[{\"bone\":\"Part01\",\"position\":[0,0,0]}]}"),Bones,Fx,Error));
	TestFalse(TEXT("an unknown field is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"glow\":1}"),Bones,Fx,Error));
	TestFalse(TEXT("a sway past 10 cm is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"fur_sway_cm\":11}"),Bones,Fx,Error));
	// fx-2 adds the markings' glow; fx-1 may not carry it.
	TestTrue(TEXT("fx-2 reads a marking glow"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-2\",\"marking_glow\":1.5}"),Bones,Fx,Error) && Fx.MarkingGlow == 1.5f);
	TestTrue(TEXT("fx-1 still reads, unlit"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\"}"),Bones,Fx,Error) && Fx.MarkingGlow == 0.0f);
	TestFalse(TEXT("fx-1 carries no marking glow"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"marking_glow\":1}"),Bones,Fx,Error));
	for (const TCHAR* Invalid : {TEXT("9"),TEXT("-1"),TEXT("true"),TEXT("\"1\"")})
	{
		TestFalse(FString::Printf(TEXT("a marking glow of %s is refused"),Invalid),AcReadCreaturePilotFx(
			FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-fx-2\",\"marking_glow\":%s}"),Invalid),Bones,Fx,Error));
	}
	// fx-3 adds the body's translucency (and keeps fx-2's glow); the earlier formats may not carry it.
	TestTrue(TEXT("fx-3 reads a translucency"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-3\",\"translucency\":0.4,\"marking_glow\":1}"),Bones,Fx,Error) &&
		Fx.Translucency == 0.4f && Fx.MarkingGlow == 1.0f);
	TestTrue(TEXT("fx-2 still reads, opaque"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-2\"}"),Bones,Fx,Error) && Fx.Translucency == 0.0f);
	TestFalse(TEXT("fx-2 carries no translucency"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-2\",\"translucency\":0.4}"),Bones,Fx,Error));
	for (const TCHAR* Invalid : {TEXT("1"),TEXT("-0.1"),TEXT("true")})
	{
		TestFalse(FString::Printf(TEXT("a translucency of %s is refused"),Invalid),AcReadCreaturePilotFx(
			FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-fx-3\",\"translucency\":%s}"),Invalid),Bones,Fx,Error));
	}
	// fx-5 adds the glow's breath; fx-4 may not carry it.
	TestTrue(TEXT("fx-5 reads a glow pulse"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-5\",\"glow_pulse\":{\"period_s\":5,\"depth\":0.45}}"),Bones,Fx,Error) &&
		Fx.GlowPulsePeriod == 5.0f && Fx.GlowPulseDepth == 0.45f);
	TestFalse(TEXT("fx-4 carries no glow pulse"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-4\",\"glow_pulse\":{\"period_s\":5,\"depth\":0.45}}"),Bones,Fx,Error));
	for (const TCHAR* Invalid : {TEXT("{\"period_s\":0.5,\"depth\":0.45}"),TEXT("{\"period_s\":5,\"depth\":1.5}"),
		TEXT("{\"period_s\":5}"),TEXT("5")})
	{
		TestFalse(FString::Printf(TEXT("a glow pulse of %s is refused"),Invalid),AcReadCreaturePilotFx(
			FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-fx-5\",\"glow_pulse\":%s}"),Invalid),Bones,Fx,Error));
	}
	// fx-6 adds biological/predator surface response; fx-5 may not carry it.
	TestTrue(TEXT("fx-6 reads surface response and acid drool"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-6\",\"surface_specular\":0.68,\"emissive_tint_cloth\":true,"
			"\"glow_wave_speed\":1.15,\"wet_coat\":{\"strength\":0.9,\"flow_speed\":0.65,\"darkening\":0.28},\"drool_style\":\"acid\"}"),
		Bones,Fx,Error) && FMath::IsNearlyEqual(Fx.SurfaceSpecular,0.68f) && Fx.bEmissiveTintCloth &&
		FMath::IsNearlyEqual(Fx.GlowWaveSpeed,1.15f) && FMath::IsNearlyEqual(Fx.WetStrength,0.9f) &&
		FMath::IsNearlyEqual(Fx.WetFlowSpeed,0.65f) && FMath::IsNearlyEqual(Fx.WetDarkening,0.28f) &&
		Fx.DroolStyle == EAcCreatureDroolStyle::Acid);
	TestTrue(TEXT("fx-6 reads blood drool and per-point drool style overrides"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-6\",\"drool_style\":\"saliva\",\"drool\":["
			"{\"bone\":\"Bone_003\",\"position\":[0,10,20],\"style\":\"blood\"},"
			"{\"bone\":\"Bone_004\",\"position\":[5,10,20]}]}"),
		Bones,Fx,Error) && Fx.DroolStyle == EAcCreatureDroolStyle::Saliva && Fx.Drool.Num() == 2 &&
		Fx.Drool[0].Style == EAcCreatureDroolStyle::Blood && Fx.Drool[1].Style == EAcCreatureDroolStyle::Saliva);
	TestTrue(TEXT("fx-7 reads magma_flow and magma bindings style"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"magma_flow\":1.45,\"bindings\":{"
			"\"style\":\"magma\",\"colour\":\"#FF4500\",\"strength\":0.95,\"width_cm\":12.0,\"strands\":4,"
			"\"dust_colour\":\"#3A3532\",\"dust_rate\":0.0,\"pebble_colour\":\"#0E0A09\",\"pebble_count\":0,"
			"\"links\":[{\"bone_a\":\"Bone_003\",\"position_a\":[0,0,100],\"bone_b\":\"Bone_004\",\"position_b\":[0,0,130]}],"
			"\"dust_points\":[]}}"),
		Bones,Fx,Error) && FMath::IsNearlyEqual(Fx.MagmaFlow,1.45f) && Fx.Bindings.IsSet() &&
		Fx.Bindings->Style == EAcCreatureBindingStyle::Magma);
	TestFalse(TEXT("out-of-range magma_flow is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"magma_flow\":3.0}"),Bones,Fx,Error));
	TestTrue(TEXT("fx-7 reads crystal_optical"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"translucency\":0.55,\"crystal_optical\":1.15}"),
		Bones,Fx,Error) && FMath::IsNearlyEqual(Fx.CrystalOptical,1.15f));
	TestTrue(TEXT("fx-7 reads crystal bindings style"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"translucency\":0.58,\"crystal_optical\":1.0,\"bindings\":{"
			"\"style\":\"crystal\",\"colour\":\"#D8F2FF\",\"strength\":1.0,\"width_cm\":4.0,\"strands\":2,"
			"\"dust_colour\":\"#E8F6FF\",\"dust_rate\":0.0,\"pebble_colour\":\"#FFFFFF\",\"pebble_count\":0,"
			"\"links\":[{\"bone_a\":\"Bone_003\",\"position_a\":[0,0,100],\"bone_b\":\"Bone_004\",\"position_b\":[0,0,130]}],"
			"\"dust_points\":[]}}"),
		Bones,Fx,Error) && Fx.Bindings.IsSet() && Fx.Bindings->Style == EAcCreatureBindingStyle::Crystal);
	TestFalse(TEXT("out-of-range crystal_optical is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"translucency\":0.55,\"crystal_optical\":2.5}"),
		Bones,Fx,Error));
	TestTrue(TEXT("fx-7 reads water_optical and water bindings style"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"translucency\":0.62,\"water_optical\":1.15,\"bindings\":{"
			"\"style\":\"water\",\"colour\":\"#4CE4FF\",\"strength\":1.0,"
			"\"water_rims\":[{\"bone\":\"Bone_003\",\"center\":[0,0,100],\"radius_cm\":15,\"slosh_hz\":1.2}]}}"),
		Bones,Fx,Error) && FMath::IsNearlyEqual(Fx.WaterOptical,1.15f) && Fx.Bindings.IsSet() &&
		Fx.Bindings->Style == EAcCreatureBindingStyle::Water && Fx.Bindings->WaterRims.Num() == 1 &&
		Fx.Bindings->WaterRims[0].RadiusCm == 15.0f);
	TestFalse(TEXT("water cannot run without outlets"), AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"bindings\":{"
			"\"style\":\"water\",\"colour\":\"#4CE4FF\",\"strength\":1.0,\"water_rims\":[]}}"), Bones, Fx, Error));
	TestFalse(TEXT("out-of-range water_optical is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"translucency\":0.62,\"water_optical\":2.5}"),
		Bones,Fx,Error));
	TestFalse(TEXT("unknown bindings style is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"bindings\":{"
			"\"style\":\"plasma\",\"colour\":\"#FF4500\",\"strength\":0.95,\"width_cm\":12.0,\"strands\":3,"
			"\"dust_colour\":\"#3A3532\",\"dust_rate\":0.0,\"pebble_colour\":\"#0E0A09\",\"pebble_count\":0,"
			"\"links\":[{\"bone_a\":\"Bone_003\",\"position_a\":[0,0,100],\"bone_b\":\"Bone_004\",\"position_b\":[0,0,130]}],"
			"\"dust_points\":[]}}"),
		Bones,Fx,Error));
	TestFalse(TEXT("fx-5 carries no per-point drool style"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-5\",\"drool\":[{\"bone\":\"Bone_003\",\"position\":[0,0,0],\"style\":\"blood\"}]}"),
		Bones,Fx,Error));
	TestFalse(TEXT("invalid per-point drool style is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-6\",\"drool\":[{\"bone\":\"Bone_003\",\"position\":[0,0,0],\"style\":\"lava\"}]}"),
		Bones,Fx,Error));
	TestFalse(TEXT("fx-5 carries no surface_specular"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-5\",\"surface_specular\":0.5}"),Bones,Fx,Error));
	TestFalse(TEXT("invalid drool_style is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-6\",\"drool_style\":\"lava\"}"),Bones,Fx,Error));
	TestFalse(TEXT("out-of-range wet_coat darkening is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-6\",\"wet_coat\":{\"strength\":0.9,\"flow_speed\":0.6,\"darkening\":0.9}}"),
		Bones,Fx,Error));
	// Mixed per-anchor drool styles propagate onto both strands and released drops.
	FAcCreatureDroolSim MixedSim;
	const TArray<int32> MixedStyles = {0, 2, 1};
	MixedSim.Reset(Lip,1.0,11,MixedStyles);
	for (int32 Frame = 0; Frame < 600 && MixedSim.NumDrops() == 0; ++Frame) { MixedSim.Step(Lip,FVector::ZeroVector,1.0,1.0 / 60.0); }
	TestTrue(TEXT("mixed drool strands keep their assigned styles"),
		MixedSim.Strands[0].Style == 0 && MixedSim.Strands[1].Style == 2 && MixedSim.Strands[2].Style == 1);
	TestTrue(TEXT("mixed drool releases drops carrying their strand style"),
		MixedSim.NumDrops() > 0 && MixedStyles.Contains(MixedSim.Drops[0].Style));
	// fx-4 adds flares on the mesh's bones, their colour sRGB; the earlier formats may not carry them.
	auto FlareJson = [](const TCHAR* Format, const TCHAR* Flare)
	{
		return FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-fx-%s\",\"translucency\":0.4,\"flares\":[%s]}"),
			Format,Flare);
	};
	const TCHAR* const Crystal =
		TEXT("{\"bone\":\"Bone_004\",\"position\":[1,22,163.5],\"colour\":\"#FF0000\",\"size_cm\":30,\"strength\":2}");
	TestTrue(TEXT("fx-4 reads a flare"),AcReadCreaturePilotFx(FlareJson(TEXT("4"),Crystal),Bones,Fx,Error) &&
		Fx.Flares.Num() == 1 && Fx.Flares[0].Bone == FName(TEXT("Bone_004")) && Fx.Flares[0].Position.Equals(FVector(1.0,22.0,163.5)) &&
		Fx.Flares[0].Colour.Equals(FLinearColor(1.0f,0.0f,0.0f)) && Fx.Flares[0].SizeCm == 30.0f && Fx.Flares[0].Strength == 2.0f &&
		Fx.Translucency == 0.4f);
	TestFalse(TEXT("fx-3 carries no flares"),AcReadCreaturePilotFx(FlareJson(TEXT("3"),Crystal),Bones,Fx,Error));
	for (const TCHAR* Invalid : {
		TEXT("{\"bone\":\"Bone_009\",\"position\":[0,0,0],\"colour\":\"#FF0000\",\"size_cm\":30,\"strength\":2}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"red\",\"size_cm\":30,\"strength\":2}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"#FF00GG\",\"size_cm\":30,\"strength\":2}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"#FF0000\",\"size_cm\":1,\"strength\":2}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"#FF0000\",\"size_cm\":30,\"strength\":9}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"#FF0000\",\"size_cm\":30}")})
	{
		TestFalse(FString::Printf(TEXT("the flare %s is refused"),Invalid),AcReadCreaturePilotFx(FlareJson(TEXT("4"),Invalid),Bones,Fx,Error));
	}

	// fx-7 adds floating-construct bindings (filaments, orbiting pebbles, velocity-reactive dust); fx-6 may not carry them.
	const TCHAR* const ValidBindingsJson =
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"bindings\":{"
			"\"colour\":\"#E69E4A\",\"strength\":1.4,\"width_cm\":3.2,\"strands\":3,"
			"\"dust_colour\":\"#8C8378\",\"dust_rate\":1.0,\"pebble_colour\":\"#524E49\",\"pebble_count\":2,"
			"\"links\":[{\"bone_a\":\"Bone_003\",\"position_a\":[0,0,100],\"bone_b\":\"Bone_004\",\"position_b\":[0,0,125]}],"
			"\"dust_points\":[{\"bone\":\"Bone_004\",\"position\":[0,0,124],\"radius_cm\":16}]}}");
	TestTrue(TEXT("fx-7 reads bindings"),AcReadCreaturePilotFx(ValidBindingsJson,Bones,Fx,Error) &&
		Fx.Bindings.IsSet() && Fx.Bindings->Strands == 3 && Fx.Bindings->PebbleCount == 2 &&
		Fx.Bindings->Links.Num() == 1 && FMath::IsNearlyEqual(Fx.Bindings->Links[0].RestLengthCm,25.0) &&
		Fx.Bindings->DustPoints.Num() == 1 && FMath::IsNearlyEqual(Fx.Bindings->DustPoints[0].RadiusCm,16.0f));
	TestFalse(TEXT("fx-6 carries no bindings"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-6\",\"bindings\":{"
			"\"colour\":\"#E69E4A\",\"strength\":1.4,\"width_cm\":3.2,\"strands\":3,"
			"\"dust_colour\":\"#8C8378\",\"dust_rate\":1.0,\"pebble_colour\":\"#524E49\",\"pebble_count\":2,"
			"\"links\":[{\"bone_a\":\"Bone_003\",\"position_a\":[0,0,100],\"bone_b\":\"Bone_004\",\"position_b\":[0,0,125]}],"
			"\"dust_points\":[]}}"),
		Bones,Fx,Error));
	TestFalse(TEXT("bindings link naming an unknown bone is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-7\",\"bindings\":{"
			"\"colour\":\"#E69E4A\",\"strength\":1.4,\"width_cm\":3.2,\"strands\":3,"
			"\"dust_colour\":\"#8C8378\",\"dust_rate\":1.0,\"pebble_colour\":\"#524E49\",\"pebble_count\":2,"
			"\"links\":[{\"bone_a\":\"Bone_003\",\"position_a\":[0,0,100],\"bone_b\":\"MissingBone\",\"position_b\":[0,0,125]}],"
			"\"dust_points\":[]}}"),
		Bones,Fx,Error));

	// FAcCreatureBindingsSim: intact links swirl curved ribbons, motes and physical shards; collapse snuffs them out; dust is velocity-gated.
	FAcCreatureBindingsSim BindSim;
	TArray<FAcCreatureBindingsSim::FLinkPose> Links = {{FVector(0,0,100), FVector(0,0,125), 25.0}};
	TArray<FAcCreatureBindingsSim::FDustSource> DustSrc = {{FVector(0,0,124), 16.0}};
	BindSim.Reset(Links,DustSrc,8,3,1.0,42,true);
	BindSim.Step(Links,DustSrc,FVector::ZeroVector,1.0f,8,3,1.0,1.0 / 60.0,true);
	TArray<FAcCreatureBindingsSim::FVortexRibbonInstance> Ribbons;
	TArray<FAcCreatureBindingsSim::FVortexMoteInstance> Motes;
	TArray<FAcCreatureBindingsSim::FPebbleInstance> Chips;
	BindSim.GetVortexRibbons(6.5f,1.0,Ribbons);
	BindSim.GetVortexMotes(1.0,Motes);
	BindSim.GetPebbles(1.0,Chips);
	TestTrue(TEXT("intact link emits curved swirling magic ribbons"),Ribbons.Num() > 0);
	TestTrue(TEXT("intact link emits twinkling arcane motes"),Motes.Num() > 0);
	TestEqual(TEXT("intact link holds 8 physical swirling granite shards"),Chips.Num(),8);
	TestEqual(TEXT("stationary idle starts without excess dust"),BindSim.NumDustPuffs(),0);
	// Move the boulder rapidly across 0.5 s and confirm velocity-gated dust spawns and falls.
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		DustSrc[0].Position.X += 4.0;
		BindSim.Step(Links,DustSrc,FVector::ZeroVector,1.0f,8,3,1.0,1.0 / 60.0,true);
	}
	TestTrue(TEXT("moving limb sheds falling dust puffs"),BindSim.NumDustPuffs() > 0);
	// Extending punch (100 cm) stays actively bound; rubble collapse (220 cm) snuffs the vortex off immediately.
	Links[0].PointB = FVector(0,0,200);
	BindSim.Step(Links,DustSrc,FVector::ZeroVector,1.0f,8,3,1.0,1.0 / 60.0,true);
	BindSim.GetVortexRibbons(6.5f,1.0,Ribbons);
	TestTrue(TEXT("extending punch stays actively bound"),Ribbons.Num() > 0);
	Links[0].PointB = FVector(0,0,320);
	BindSim.Step(Links,DustSrc,FVector::ZeroVector,1.0f,8,3,1.0,1.0 / 60.0,true);
	BindSim.GetVortexRibbons(6.5f,1.0,Ribbons);
	TestEqual(TEXT("collapsed rubble gap snuffs ribbons off"),Ribbons.Num(),0);
	// Corpse state starts with zero live ribbons, motes or hovering shards.
	Links[0].PointB = FVector(0,0,125);
	BindSim.Reset(Links,DustSrc,8,3,1.0,42,false);
	BindSim.GetVortexRibbons(6.5f,1.0,Ribbons);
	BindSim.GetVortexMotes(1.0,Motes);
	BindSim.GetPebbles(1.0,Chips);
	TestEqual(TEXT("corpse starts with no vortex ribbons"),Ribbons.Num(),0);
	TestEqual(TEXT("corpse starts with no vortex motes"),Motes.Num(),0);
	TestEqual(TEXT("corpse starts with no hovering shards"),Chips.Num(),0);

	// Magma-style bindings keep fixed strand count across continuous sagging cycles and shed globs that splatter/cool on the ground.
	FAcCreatureBindingsSim MagmaBindSim;
	MagmaBindSim.Reset(Links,DustSrc,0,4,1.0,77,true);
	TArray<FAcCreatureBindingsSim::FMagmaStrand> MagmaStrands;
	TArray<FAcCreatureBindingsSim::FMagmaGlobInstance> MagmaGlobs;
	bool bAlwaysFourStrands = true;
	bool bSawGroundedSpatter = false;
	for (int32 Frame = 0; Frame < 300; ++Frame)
	{
		DustSrc[0].Position.X = 18.0 * FMath::Sin(Frame * 0.14);
		Links[0].PointB = FVector(15.0 * FMath::Sin(Frame * 0.12),0.0,125.0 + 10.0 * FMath::Cos(Frame * 0.12));
		MagmaBindSim.Step(Links,DustSrc,FVector::ZeroVector,0.0f,0,4,1.0,1.0 / 60.0,true,true,0.0);
		MagmaBindSim.GetMagmaStrands(12.0f,1.0,MagmaStrands);
		bAlwaysFourStrands &= (MagmaStrands.Num() == 4);
		MagmaBindSim.GetMagmaGlobs(MagmaGlobs);
		for (const FAcCreatureBindingsSim::FMagmaGlobInstance& Glob : MagmaGlobs)
		{
			if (Glob.Grounded > 0.5f && Glob.ScaleCm.X > Glob.ScaleCm.Z * 2.0)
			{
				bSawGroundedSpatter = true;
			}
		}
	}
	TestTrue(TEXT("magma bindings keep a fixed 4-strand topology across sag/shed cycles"),bAlwaysFourStrands);
	TestTrue(TEXT("magma bindings shed globs that flatten into cooling ground splatter puddles"),bSawGroundedSpatter);

	TestWaterPose(*this);
	TestWaterFlow(*this);

	// mesh.json: a 21st value per vertex row is the fur sway weight, carried in the vertex colour.
	auto MeshJson = [](const TCHAR* Extra, const TCHAR* LastExtra)
	{
		const FString Row = TEXT("[0,0,0, 0,0,1, 1,0,0, 1, 0,0, 0,0,0,0, 1,0,0,0");
		return FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-pilot-1\",\"bones\":[[\"Root\",-1,0,0,0,0,0,0,1]],")
			TEXT("\"vertices\":[%s%s],%s%s],%s%s]],\"indices\":[0,1,2]}"),*Row,Extra,*Row,Extra,*Row,LastExtra);
	};
	FAcRuntimeSkeletalMeshData Mesh;
	TestTrue(TEXT("rows without the sway weight read, with no vertex colours"),
		AcReadCreaturePilotPayload(MeshJson(TEXT(""),TEXT("")),Mesh,Error) && !Mesh.bVertexColors);
	TestTrue(TEXT("a sway weight on every row rides the vertex colour's red channel"),
		AcReadCreaturePilotPayload(MeshJson(TEXT(",0.5"),TEXT(",1")),Mesh,Error) && Mesh.bVertexColors &&
		Mesh.Vertices[0].Color.R == 128 && Mesh.Vertices[2].Color.R == 255);
	TestFalse(TEXT("rows of mixed width are refused"),AcReadCreaturePilotPayload(MeshJson(TEXT(",0.5"),TEXT("")),Mesh,Error));
	TestFalse(TEXT("a sway weight outside 0-1 is refused"),AcReadCreaturePilotPayload(MeshJson(TEXT(",0.5"),TEXT(",1.5")),Mesh,Error));

	// Per-instance corpse material cloning unwraps a shared MID to its non-dynamic parent and preserves overrides.
	UMaterial* DefaultMat = UMaterial::GetDefaultMaterial(MD_Surface);
	UMaterialInstanceDynamic* SharedMid = UMaterialInstanceDynamic::Create(DefaultMat, GetTransientPackage());
	if (TestNotNull(TEXT("shared MID created for clone test"), SharedMid))
	{
		SharedMid->SetScalarParameterValue(TEXT("EmissiveStrength"), 1.0f);
		SharedMid->SetScalarParameterValue(TEXT("SurfaceSpecular"), 0.68f);
		UMaterialInstanceDynamic* CorpseMid = AcCloneCreaturePilotMaterialInstance(SharedMid, GetTransientPackage());
		if (TestNotNull(TEXT("corpse MID clones from shared MID without warning"), CorpseMid))
		{
			TestTrue(TEXT("corpse MID parents to non-dynamic master"), CorpseMid->Parent == DefaultMat);
			float Specular = 0.0f;
			TestTrue(TEXT("corpse MID preserves scalar overrides"),
				CorpseMid->GetScalarParameterValue(TEXT("SurfaceSpecular"), Specular) &&
				FMath::IsNearlyEqual(Specular, 0.68f, 1e-4f));
			CorpseMid->SetScalarParameterValue(TEXT("EmissiveStrength"), 0.0f);
			float SharedGlow = 0.0f;
			float CorpseGlow = 1.0f;
			SharedMid->GetScalarParameterValue(TEXT("EmissiveStrength"), SharedGlow);
			CorpseMid->GetScalarParameterValue(TEXT("EmissiveStrength"), CorpseGlow);
			TestTrue(TEXT("extinguishing corpse MID leaves shared living MID lit"),
				FMath::IsNearlyEqual(SharedGlow, 1.0f, 1e-4f) && FMath::IsNearlyEqual(CorpseGlow, 0.0f, 1e-4f));
		}
	}
	return true;
}
#endif
