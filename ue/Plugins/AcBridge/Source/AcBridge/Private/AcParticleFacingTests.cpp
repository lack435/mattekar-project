#include "Util/AcParticleFacingMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleFixedFacingTest,
	"Mattekar.Particles.Facing.Fixed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleFixedFacingTest::RunTest(const FString&)
{
	const FQuat Snowflake(FVector::XAxisVector, 0.7);
	const FQuat Swirl = FQuat(FVector(1, 2, 3).GetSafeNormal(), 1.1) * Snowflake;
	const FVector Views[] = {FVector(100, 200, 300), FVector(-500, 80, -100), FVector::ZeroVector};
	for (const FVector& View : Views)
	{
		TestTrue(TEXT("Fixed snowflake retains authored orientation"),
			AcUtil::ParticleFacingRotation(EAcParticleFacingMode::Fixed, Snowflake, View).Equals(Snowflake, 0.0));
		TestTrue(TEXT("Fixed swirl retains simulated spin and parent tilt"),
			AcUtil::ParticleFacingRotation(EAcParticleFacingMode::Fixed, Swirl, View).Equals(Swirl, 0.0));
	}
	TestTrue(TEXT("Unknown mode does not invent billboarding"),
		AcUtil::ParticleFacingRotation(static_cast<EAcParticleFacingMode>(0), Swirl, Views[0]).Equals(Swirl, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleFullFacingTest,
	"Mattekar.Particles.Facing.Full",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleFullFacingTest::RunTest(const FString&)
{
	const FQuat Tilted(FVector(1, 2, 3).GetSafeNormal(), 1.7);
	const FVector Views[] = {
		FVector(100, 0, 0), FVector(0, 100, 0), FVector(-100, 0, 0), FVector(0, -100, 0),
		FVector(100, 200, 300), FVector(-200, 100, -150),
	};
	for (const FVector& View : Views)
	{
		const FVector ToViewer = View.GetSafeNormal();
		const FQuat Facing = AcUtil::ParticleFacingRotation(EAcParticleFacingMode::Full, Tilted, View);
		const FVector ExpectedUp = (FVector::UpVector - ToViewer * ToViewer.Z).GetSafeNormal();
		TestTrue(TEXT("Runtime mesh UE +Y points toward viewer, preserving texture handedness"),
			Facing.GetAxisY().Equals(ToViewer, 1.e-6));
		TestTrue(TEXT("Full heading has prescribed world-up roll through camera orbit and pitch"),
			Facing.GetAxisZ().Equals(ExpectedUp, 1.e-6));
		TestTrue(TEXT("Full heading discards simulated tilt and spin"),
			Facing.Equals(AcUtil::ParticleFacingRotation(EAcParticleFacingMode::Full, FQuat::Identity, View), 1.e-6));
		TestTrue(TEXT("Full heading is a proper normalized frame"), Facing.IsNormalized());
	}
	const FQuat PositiveX = AcUtil::ParticleFacingRotation(
		EAcParticleFacingMode::Full, Tilted, FVector(100, 0, 0));
	TestTrue(TEXT("Full facing fixes the horizontal texture axis, not just the plane normal"),
		PositiveX.GetAxisX().Equals(FVector(0, -1, 0), 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleAxialFacingTest,
	"Mattekar.Particles.Facing.Axial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleAxialFacingTest::RunTest(const FString&)
{
	const FQuat Tilted = FQuat(FVector::YAxisVector, 0.65) * FQuat(FVector::XAxisVector, -0.4);
	const FVector OriginalAxes[] = {Tilted.GetAxisX(), Tilted.GetAxisY(), Tilted.GetAxisZ()};
	const FVector Views[] = {FVector(250, -400, 500), FVector(-150, 700, -300)};
	for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
	{
		const EAcParticleFacingMode Mode = static_cast<EAcParticleFacingMode>(AxisIndex + 3);
		const int32 FacingIndex = (AxisIndex + 2) % 3;
		for (const FVector& View : Views)
		{
			const FQuat Facing = AcUtil::ParticleFacingRotation(Mode, Tilted, View);
			const FVector ResultAxes[] = {Facing.GetAxisX(), Facing.GetAxisY(), Facing.GetAxisZ()};
			const FVector ProjectedToViewer = (View - OriginalAxes[AxisIndex] *
				FVector::DotProduct(View, OriginalAxes[AxisIndex])).GetSafeNormal();
			const FVector ExpectedFacing = FacingIndex == 1 ? ProjectedToViewer : -ProjectedToViewer;
			TestTrue(TEXT("Axial facing preserves the tilted LOCAL axis, not a world axis"),
				ResultAxes[AxisIndex].Equals(OriginalAxes[AxisIndex], 1.e-6));
			TestTrue(TEXT("Correct source axis faces the projected viewer with reflected-Y sign"),
				ResultAxes[FacingIndex].Equals(ExpectedFacing, 1.e-6));
			TestTrue(TEXT("Axial facing has a proper orthonormal basis"),
				FVector::CrossProduct(ResultAxes[0], ResultAxes[1]).Equals(ResultAxes[2], 1.e-6));
			TestTrue(TEXT("Axial facing quaternion is normalized"), Facing.IsNormalized());
		}
	}
	const FQuat Upright = AcUtil::ParticleFacingRotation(
		EAcParticleFacingMode::AxisZ, FQuat::Identity, FVector(100, 100, 400));
	TestTrue(TEXT("Axial-Z flame remains upright under camera pitch"),
		Upright.GetAxisZ().Equals(FVector::UpVector, 1.e-6));
	TestTrue(TEXT("Axial-Z flame faces only the horizontal viewer projection"),
		Upright.GetAxisY().Equals(FVector(1, 1, 0).GetSafeNormal(), 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleFacingDegenerateTest,
	"Mattekar.Particles.Facing.Degenerate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleFacingDegenerateTest::RunTest(const FString&)
{
	const FQuat Tilted(FVector(1, 2, 3).GetSafeNormal(), 0.8);
	const FVector OriginalAxes[] = {Tilted.GetAxisX(), Tilted.GetAxisY(), Tilted.GetAxisZ()};
	for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
	{
		const EAcParticleFacingMode Mode = static_cast<EAcParticleFacingMode>(AxisIndex + 3);
		TestTrue(TEXT("Viewer on retained local axis preserves original frame"),
			AcUtil::ParticleFacingRotation(Mode, Tilted, OriginalAxes[AxisIndex] * 100.0).Equals(Tilted, 0.0));
		TestTrue(TEXT("Viewer on opposite retained axis preserves original frame"),
			AcUtil::ParticleFacingRotation(Mode, Tilted, OriginalAxes[AxisIndex] * -100.0).Equals(Tilted, 0.0));
	}
	const FQuat AlmostParallel = AcUtil::ParticleFacingRotation(
		EAcParticleFacingMode::AxisZ, Tilted,
		(Tilted.GetAxisZ() + Tilted.GetAxisX() * 0.0001) * 100.0);
	TestTrue(TEXT("Small projected normalized heading preserves the frame"), AlmostParallel.Equals(Tilted, 0.0));
	const FQuat JustOutside = AcUtil::ParticleFacingRotation(
		EAcParticleFacingMode::AxisZ, Tilted,
		(Tilted.GetAxisZ() + Tilted.GetAxisX() * 0.0003) * 100.0);
	TestTrue(TEXT("Projected heading beyond the angular threshold faces normally"),
		JustOutside.GetAxisY().Equals(Tilted.GetAxisX(), 1.e-6));

	const FQuat Coincident = AcUtil::ParticleFacingRotation(
		EAcParticleFacingMode::Full, Tilted, FVector::ZeroVector);
	TestTrue(TEXT("Coincident point uses the source +Z away-heading fallback"),
		Coincident.GetAxisY().Equals(-FVector::UpVector, 1.e-6));
	TestTrue(TEXT("Exact pole has deterministic source azimuth-zero texture axis"),
		Coincident.GetAxisX().Equals(FVector::YAxisVector, 1.e-6));
	TestTrue(TEXT("Coincident distance threshold is converted from meters to centimeters"),
		AcUtil::ParticleFacingRotation(EAcParticleFacingMode::Full, Tilted, FVector(0.01, 0, 0)).Equals(Coincident, 1.e-6));
	TestTrue(TEXT("Outside coincident threshold uses the viewer direction"),
		AcUtil::ParticleFacingRotation(EAcParticleFacingMode::Full, Tilted, FVector(0.03, 0, 0)).GetAxisY().Equals(FVector::XAxisVector, 1.e-6));
	for (const double Height : {-100.0, 100.0})
	{
		const FQuat Pole = AcUtil::ParticleFacingRotation(
			EAcParticleFacingMode::Full, Tilted, FVector(0, 0, Height));
		TestTrue(TEXT("Both full-facing camera poles stay finite and normalized"), Pole.IsNormalized());
		TestTrue(TEXT("Full-facing poles preserve viewer direction"),
			Pole.GetAxisY().Equals(FVector(0, 0, FMath::Sign(Height)), 1.e-6));
	}
	return true;
}

#endif
