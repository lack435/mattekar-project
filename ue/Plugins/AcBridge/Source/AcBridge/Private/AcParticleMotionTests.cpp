#include "Util/AcParticleMotionMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleMotionBirthAxesTest,
	"Mattekar.Particles.Motion.BirthAxes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleMotionBirthAxesTest::RunTest(const FString&)
{
	// AC +90 degrees about Z is UE -90 degrees under C=(x,-y,z).
	const FQuat Parent(FVector::UpVector, -UE_DOUBLE_PI / 2.0);
	struct FCase
	{
		EAcParticleType Type;
		FVector ExpectedA, ExpectedB, ExpectedC;
	};
	const FCase Cases[] = {
		{EAcParticleType::LocalVelocity, {-2, 1, 3}, {0, 0, 0}, {0, 0, 0}},
		{EAcParticleType::GlobalVelocity, {1, 2, 3}, {0, 0, 0}, {0, 0, 0}},
		{EAcParticleType::ParabolicLVGA, {-2, 1, 3}, {4, 5, 6}, {0, 0, 0}},
		{EAcParticleType::ParabolicLVLA, {-2, 1, 3}, {-5, 4, 6}, {0, 0, 0}},
		{EAcParticleType::ParabolicGVGA, {1, 2, 3}, {4, 5, 6}, {0, 0, 0}},
		{EAcParticleType::ParabolicLVGAGR, {-2, 1, 3}, {4, 5, 6}, {7, 8, 9}},
		{EAcParticleType::ParabolicLVLALR, {-2, 1, 3}, {-5, 4, 6}, {-8, 7, 9}},
		{EAcParticleType::ParabolicGVGAGR, {1, 2, 3}, {4, 5, 6}, {7, 8, 9}},
		{EAcParticleType::Swarm, {-2, 1, 3}, {4, 5, 6}, {7, 8, 9}},
	};
	for (const FCase& Case : Cases)
	{
		FVector Offset(0, 1, 0), A(1, 2, 3), B(4, 5, 6), C(7, 8, 9);
		AcUtil::InitializeParticleMotion(Case.Type, Parent, FVector(1, 0, 0), Offset, A, B, C);
		TestTrue(TEXT("Hook and random offset rotate together exactly once"), Offset.Equals(FVector(-1, 1, 0), 1.e-6));
		TestTrue(TEXT("Velocity selects local or global birth axes"), A.Equals(Case.ExpectedA, 1.e-6));
		TestTrue(TEXT("Acceleration/frequency selects its own birth axes"), B.Equals(Case.ExpectedB, 1.e-6));
		TestTrue(TEXT("Only local-rotation mode pre-rotates C"), C.Equals(Case.ExpectedC, 1.e-6));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleMotionParentFrameTest,
	"Mattekar.Particles.Motion.ParentFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleMotionParentFrameTest::RunTest(const FString&)
{
	const FQuat BirthRotation(FVector::UpVector, -UE_DOUBLE_PI / 2.0);
	FVector Offset(0, 1, 0), A(2, 0, 0), B(0, 0, -4), C = FVector::ZeroVector;
	AcUtil::InitializeParticleMotion(EAcParticleType::ParabolicLVGA, BirthRotation,
		FVector(1, 0, 0), Offset, A, B, C);
	const FVector DeltaAc = AcUtil::ParticleDisplacementAc(EAcParticleType::ParabolicLVGA, 1.0f, Offset, A, B, C);
	TestTrue(TEXT("Born velocity and gravity already produce world-axis displacement"),
		DeltaAc.Equals(FVector(-1, 3, -2), 1.e-6));
	const FVector DeltaUe(DeltaAc.X * 100.0, -DeltaAc.Y * 100.0, DeltaAc.Z * 100.0);
	const FTransform BirthFrame(BirthRotation, FVector(100, 200, 300));
	const FTransform LiveFrame(FQuat(FVector::XAxisVector, 0.8), FVector(400, 600, 800));
	TestTrue(TEXT("Parent-local translation does not turn the born trajectory with the live frame"),
		(LiveFrame.GetLocation() + DeltaUe).Equals(FVector(300, 300, 600), 1.e-6));
	TestTrue(TEXT("World-frozen particle retains its birth origin"),
		(BirthFrame.GetLocation() + DeltaUe).Equals(FVector(0, -100, 100), 1.e-6));
	TestFalse(TEXT("Composing the displacement with live rotation would double-rotate it"),
		LiveFrame.TransformPositionNoScale(DeltaUe).Equals(LiveFrame.GetLocation() + DeltaUe, 1.e-6));

	const FQuat Selected = LiveFrame.GetRotation();
	for (const EAcParticleType Type : {EAcParticleType::Still, EAcParticleType::Swarm, EAcParticleType::ParabolicLVGA})
	{
		TestTrue(TEXT("Nonrotating particles retain world identity, not parent heading"),
			AcUtil::ParticleSimulationRotationUe(Type, 2.0f, Selected, FVector(1, 2, 3)).Equals(FQuat::Identity, 0.0));
	}
	for (const EAcParticleType Type : {EAcParticleType::ParabolicLVGAGR,
		EAcParticleType::ParabolicLVLALR, EAcParticleType::ParabolicGVGAGR})
	{
		const FQuat Result = AcUtil::ParticleSimulationRotationUe(Type, 1.0f, Selected,
			FVector(0, 0, UE_DOUBLE_PI / 2.0));
		TestTrue(TEXT("Rotating types apply reflected local axis-angle after the selected parent"),
			Result.GetAxisX().Equals(Selected.RotateVector(FVector(0, -1, 0)), 1.e-6));
		TestTrue(TEXT("At birth rotating types retain the selected parent frame"),
			AcUtil::ParticleSimulationRotationUe(Type, 0.0f, Selected, C).Equals(Selected, 0.0));
	}
	TestTrue(TEXT("Below retail small-angle threshold retains the selected parent"),
		AcUtil::ParticleSimulationRotationUe(EAcParticleType::ParabolicLVGAGR, 1.0f, Selected,
			FVector(0, 0, 0.0001)).Equals(Selected, 0.0));
	const FQuat MixedAxis = AcUtil::ParticleSimulationRotationUe(EAcParticleType::ParabolicLVGAGR,
		1.0f, FQuat::Identity, FVector(1, 1, 0).GetSafeNormal() * (UE_DOUBLE_PI / 2.0));
	TestTrue(TEXT("Mixed-axis spin is one axis-angle, not Euler yaw/pitch/roll"),
		MixedAxis.GetAxisX().Equals(FVector(0.5, -0.5, -FMath::Sqrt(0.5)), 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleMotionHookFrameTest,
	"Mattekar.Particles.Motion.HookFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleMotionHookFrameTest::RunTest(const FString&)
{
	const FQuat PartRotationAc(FVector::UpVector, UE_DOUBLE_PI / 2.0);
	const FVector PartOriginAc(3, 4, 5);
	FAcEmitterSpec Spec;
	Spec.bHasPartOffset = true;
	Spec.AcPartOffset = FVector(1, 2, 3);
	Spec.AcPartRot = FQuat(FVector::XAxisVector, 0.7);
	Spec.AcOffset = PartOriginAc + PartRotationAc.RotateVector(Spec.AcPartOffset);
	Spec.AcRot = PartRotationAc * Spec.AcPartRot;
	const FTransform Part = AcUtil::ParticleSetupPartFrameUe(Spec);
	TestTrue(TEXT("Baked frame recovery removes raw hook translation"),
		Part.GetLocation().Equals(FVector(300, -400, 500), 1.e-6));
	TestTrue(TEXT("Baked frame recovery removes hook rotation and reflects parent axes"),
		Part.GetRotation().GetAxisX().Equals(FVector(0, -1, 0), 1.e-6));
	TestTrue(TEXT("Recovered parent-part frame carries no particle scale"), Part.GetScale3D().Equals(FVector::OneVector, 0.0));
	TestTrue(TEXT("Raw hook origin is selected instead of the baked origin"),
		AcUtil::ParticleHookOffsetAc(Spec).Equals(Spec.AcPartOffset, 0.0));
	Spec.AcPartRot = FQuat(FVector::YAxisVector, -1.2);
	Spec.AcRot = PartRotationAc * Spec.AcPartRot;
	TestTrue(TEXT("Changing only hook orientation cannot change recovered particle parent frame"),
		AcUtil::ParticleSetupPartFrameUe(Spec).Equals(Part, 1.e-6));

	FVector Offset = FVector::ZeroVector, A = FVector::ZeroVector;
	FVector B = FVector::ZeroVector, C = FVector::ZeroVector;
	const FTransform ScaledParent(Part.GetRotation(), Part.GetLocation(), FVector(2, 3, 4));
	AcUtil::InitializeParticleMotion(EAcParticleType::Still, ScaledParent.GetRotation(),
		AcUtil::ParticleHookOffsetAc(Spec), Offset, A, B, C);
	TestTrue(TEXT("Hook displacement ignores parent scale and hook orientation"),
		Offset.Equals(FVector(-2, 1, 3), 1.e-6));
	Spec.bHasPartOffset = false;
	TestTrue(TEXT("Without raw part metadata the parent-part offset is identity"),
		AcUtil::ParticleSetupPartFrameUe(Spec).Equals(FTransform::Identity, 0.0));
	TestTrue(TEXT("Unbaked hook records use AcOffset directly"),
		AcUtil::ParticleHookOffsetAc(Spec).Equals(Spec.AcOffset, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleMotionRadialTest,
	"Mattekar.Particles.Motion.Radial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleMotionRadialTest::RunTest(const FString&)
{
	FVector SmallDirection(0.003, 0.004, 0);
	TestTrue(TEXT("Projected offset of length .005 survives the retail normalization threshold"),
		AcUtil::NormalizeParticleDirection(SmallDirection));
	TestTrue(TEXT("Small valid projected offset becomes unit length"),
		SmallDirection.Equals(FVector(0.6, 0.8, 0), 1.e-6));
	FVector BelowThreshold(0.0001, 0, 0);
	TestFalse(TEXT("Projected offset below the retail threshold fails normalization"),
		AcUtil::NormalizeParticleDirection(BelowThreshold));
	TestTrue(TEXT("Failed direction normalization writes zero"), BelowThreshold.Equals(FVector::ZeroVector, 0.0));
	FVector AtThreshold(0.0002, 0, 0);
	TestTrue(TEXT("Exact retail length threshold succeeds"), AcUtil::NormalizeParticleDirection(AtThreshold));
	TestTrue(TEXT("Boundary direction is normalized"), AtThreshold.Equals(FVector::XAxisVector, 1.e-6));
	const FVector Direction = AcUtil::ParticleExplodeDirection(FVector(1, 2, 3), PI / 4.0f, PI / 3.0f);
	// At azimuth45/elevation60 the unnormalized vector is (sqrt(2)/4,
	// sqrt(2)/2, 3*sqrt(3)/2). Its Z term has no extra cos(elevation).
	const FVector ExpectedDirection = FVector(FMath::Sqrt(2.0) / 4.0,
		FMath::Sqrt(2.0) / 2.0, 3.0 * FMath::Sqrt(3.0) / 2.0).GetSafeNormal();
	TestTrue(TEXT("Oblique anisotropic explosion preserves retail elevation"), Direction.Equals(ExpectedDirection, 1.e-6));
	TestTrue(TEXT("Zero explosion shape is finite zero"),
		AcUtil::ParticleExplodeDirection(FVector::ZeroVector, 0, 0).Equals(FVector::ZeroVector, 0.0));
	TestTrue(TEXT("Sub-threshold explosion direction becomes zero"),
		AcUtil::ParticleExplodeDirection(FVector(0.0001, 0, 0), 0, 0).Equals(FVector::ZeroVector, 0.0));
	TestTrue(TEXT("Direction above the retail length threshold normalizes"),
		AcUtil::ParticleExplodeDirection(FVector(0.0003, 0, 0), 0, 0).Equals(FVector::XAxisVector, 1.e-6));
	TestTrue(TEXT("Explosion uses A.X on Y and the extra A.Z only on Z"),
		AcUtil::ParticleDisplacementAc(EAcParticleType::Explode, 2.0f, FVector(1, 2, 3),
			FVector(3, 99, 5), FVector(1, 2, 3), FVector(0.2, 0.4, 0.8)).Equals(FVector(6.2, 12.4, 29.8), 1.e-6));
	FVector ExplosionOffset = FVector::ZeroVector, ExplosionA(3, 99, 5), ExplosionB(1, 2, 3), ExplosionC = Direction;
	AcUtil::InitializeParticleMotion(EAcParticleType::Explode, FQuat(FVector::XAxisVector, 0.9),
		FVector::ZeroVector, ExplosionOffset, ExplosionA, ExplosionB, ExplosionC);
	TestTrue(TEXT("Explosion parameters and normalized direction remain in global axes"),
		ExplosionA.Equals(FVector(3, 99, 5), 0.0) && ExplosionB.Equals(FVector(1, 2, 3), 0.0) &&
		ExplosionC.Equals(Direction, 0.0));

	FVector Offset(0, 1, 0), A(1, 0, 0), B(1, 2, 3), C(2, 3, 4);
	const FQuat Parent(FVector::UpVector, -UE_DOUBLE_PI / 2.0);
	AcUtil::InitializeParticleMotion(EAcParticleType::Implode, Parent,
		FVector(1, 0, 0.5), Offset, A, B, C);
	TestTrue(TEXT("Implode scales the entire rotated hook-plus-random offset in world axes"),
		Offset.Equals(FVector(-2, 3, 2), 1.e-6));
	TestTrue(TEXT("Implode C stores that scaled offset"), C.Equals(Offset, 0.0));
	TestTrue(TEXT("Implode begins at twice the complete scaled offset"),
		AcUtil::ParticleDisplacementAc(EAcParticleType::Implode, 0.0f, Offset, A, B, C).Equals(FVector(-4, 6, 4), 1.e-6));
	const FVector AtOne = AcUtil::ParticleDisplacementAc(EAcParticleType::Implode, 1.0f, Offset, A, B, C);
	TestTrue(TEXT("Implode retains cosine*C plus squared-time*B, not the reconstructed swap"),
		AtOne.Equals(FVector(-1, 5, 5) + FVector(-2, 3, 2) * FMath::Cos(1.0), 1.e-6));
	return true;
}

#endif
