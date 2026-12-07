#include "Util/AcRetailCameraMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Math/RotationMatrix.h"
#include "Misc/AutomationTest.h"

namespace AcRetailCameraTestPrivate
{
	struct FDecodedCamera
	{
		FVector AbsoluteCm{FVector::ZeroVector};
		FRotator Rotation{FRotator::ZeroRotator};
	};

	// UAcCameraDomain's decode of the retail viewer (the bridge-published camera), with no world origin.
	static FDecodedCamera DecodeRetailViewer(uint32 CellId, const FVector& Origin, const FQuat& AcRotation)
	{
		const double LandblockX = static_cast<double>((CellId >> 24) & 0xFF);
		const double LandblockY = static_cast<double>((CellId >> 16) & 0xFF);
		const FVector AcWorld(LandblockX * AcUtil::AcLandblockMeters + Origin.X,
			LandblockY * AcUtil::AcLandblockMeters + Origin.Y, Origin.Z);
		FDecodedCamera Decoded;
		Decoded.AbsoluteCm = AcUtil::AcWorldToUe(AcWorld, FIntVector::ZeroValue);
		const FVector AcForward = AcRotation.RotateVector(FVector(0.0, 1.0, 0.0));
		const FVector AcUp = AcRotation.RotateVector(FVector(0.0, 0.0, 1.0));
		Decoded.Rotation = FRotationMatrix::MakeFromXZ(FVector(AcForward.X, -AcForward.Y, AcForward.Z),
			FVector(AcUp.X, -AcUp.Y, AcUp.Z)).Rotator();
		return Decoded;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailCameraMathTest,
	"Mattekar.Camera.RetailMatch.Math",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailCameraMathTest::RunTest(const FString&)
{
	using namespace AcRetailCameraTestPrivate;

	// The retail viewer poses the P3 spike read live: the chase camera at Holtburg's road, the
	// same pose yawed 90 degrees, and one 30 m back in the neighbouring landblock.
	struct FCase
	{
		uint32 CellId;
		FVector Origin;
		FQuat Rotation;
	};
	const FQuat Chase = FQuat(-0.10147, 0.10388, -0.70777, 0.69136).GetNormalized(); // FQuat is (x, y, z, w)
	const FQuat Yawed = FQuat(-0.14520, 0.00170, -0.01160, 0.98933).GetNormalized();
	const FCase Cases[] = {
		{0xAAB40006u, FVector(1.21, 123.29, 65.67), Chase},
		{0xAAB40006u, FVector(1.21, 123.29, 70.67), Yawed},
		{0xA9B40036u, FVector(163.21, 123.29, 73.67), Chase},
	};
	for (const FCase& Case : Cases)
	{
		const FDecodedCamera Decoded = DecodeRetailViewer(Case.CellId, Case.Origin, Case.Rotation);
		FAcRetailCameraPose Pose;
		TestTrue(TEXT("A camera over the outdoor world converts"),
			AcUtil::UeCameraToRetail(Decoded.AbsoluteCm, Decoded.Rotation, 1.0f, Pose));
		TestEqual(TEXT("The round trip lands in the same landcell"), Pose.CellId, Case.CellId);
		TestTrue(TEXT("The round trip keeps the landblock-local origin"), Pose.Origin.Equals(Case.Origin, 1.0e-3));
		// Compare what the frame does, not the quaternion's sign.
		TestTrue(TEXT("The round trip keeps the look (local +Y)"),
			Pose.Rotation.RotateVector(FVector(0.0, 1.0, 0.0)).Equals(Case.Rotation.RotateVector(FVector(0.0, 1.0, 0.0)), 1.0e-4));
		TestTrue(TEXT("The round trip keeps the up (local +Z)"),
			Pose.Rotation.RotateVector(FVector(0.0, 0.0, 1.0)).Equals(Case.Rotation.RotateVector(FVector(0.0, 0.0, 1.0)), 1.0e-4));
		TestTrue(TEXT("The rotation is a unit quaternion"), FMath::IsNearlyEqual(Pose.Rotation.Size(), 1.0, 1.0e-4));
	}

	// A UE camera at the world's edges: inside converts, west of x = 0 or past the last landblock does not.
	FAcRetailCameraPose Pose;
	TestFalse(TEXT("West of the world refuses"),
		AcUtil::UeCameraToRetail(FVector(-100.0, -5000.0, 1000.0), FRotator::ZeroRotator, 1.0f, Pose));
	TestFalse(TEXT("Past the last landblock refuses"),
		AcUtil::UeCameraToRetail(FVector(255.0 * 192.0 * 100.0 + 1.0, -5000.0, 1000.0), FRotator::ZeroRotator, 1.0f, Pose));
	TestTrue(TEXT("The first landcell converts"),
		AcUtil::UeCameraToRetail(FVector(100.0, -100.0, 500.0), FRotator::ZeroRotator, 1.0f, Pose));
	TestEqual(TEXT("The first landcell is landblock 0,0 cell 1"), Pose.CellId, 0x00000001u);

	// The vertical FOV passes through; nothing valid keeps the client's own.
	TestEqual(TEXT("The vertical FOV passes through"), Pose.VerticalFovRadians, 1.0f);
	AcUtil::UeCameraToRetail(FVector(100.0, -100.0, 500.0), FRotator::ZeroRotator, 0.0f, Pose);
	TestEqual(TEXT("No FOV keeps the client's"), Pose.VerticalFovRadians, 0.0f);

	// #2965: what UE renders, per the engine's own projection. A 60 deg camera at its default 16:9
	// AspectRatio on a 1184x939 viewport: MaintainYFOV (the engine default) holds the 16:9 vertical
	// FOV, 36 deg, where the viewport's aspect would give 49.2 deg (the 0.72x mismatch seen live).
	UCameraComponent* Camera = NewObject<UCameraComponent>();
	Camera->SetFieldOfView(60.0f);
	Camera->SetAspectRatio(16.0f / 9.0f);
	const FIntPoint Viewport(1184, 939);
	const auto VerticalDegrees = [&Camera](EAspectRatioAxisConstraint Constraint, const FIntPoint& Size) -> double
	{
		return FMath::RadiansToDegrees(AcUtil::UeRenderedVerticalFovRadians(*Camera, Constraint, Size));
	};
	const double SixteenNine = 2.0 * FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(30.0)) / (16.0 / 9.0)));
	const double ViewportAspect = 2.0 * FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(FMath::DegreesToRadians(30.0)) / (1184.0 / 939.0)));
	TestTrue(TEXT("MaintainYFOV holds the camera's 16:9 vertical FOV"),
		FMath::IsNearlyEqual(VerticalDegrees(AspectRatio_MaintainYFOV, Viewport), SixteenNine, 0.01));
	TestTrue(TEXT("MaintainXFOV derives it from the viewport"),
		FMath::IsNearlyEqual(VerticalDegrees(AspectRatio_MaintainXFOV, Viewport), ViewportAspect, 0.01));
	TestTrue(TEXT("At 16:9 the two agree"),
		FMath::IsNearlyEqual(VerticalDegrees(AspectRatio_MaintainYFOV, FIntPoint(1920, 1080)),
			VerticalDegrees(AspectRatio_MaintainXFOV, FIntPoint(1920, 1080)), 0.01));
	Camera->bOverrideAspectRatioAxisConstraint = true;
	Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
	TestTrue(TEXT("A camera's own constraint wins"),
		FMath::IsNearlyEqual(VerticalDegrees(AspectRatio_MaintainYFOV, Viewport), ViewportAspect, 0.01));
	TestEqual(TEXT("No viewport, no FOV"), VerticalDegrees(AspectRatio_MaintainYFOV, FIntPoint::ZeroValue), 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailLeadVelocityTest,
	"Mattekar.Camera.RetailMatch.LeadVelocity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailLeadVelocityTest::RunTest(const FString&)
{
	// A steady 1000 cm/s run along X, one source frame every 1/60 s.
	FAcRetailLeadVelocity Lead;
	uint64 Frame = 1;
	double Seconds = 0.0;
	for (; Frame <= 60; ++Frame, Seconds += 1.0 / 60.0)
	{
		Lead.Add(Frame, Seconds, FVector(1000.0 * Seconds, 0.0, 0.0));
	}
	TestTrue(TEXT("A steady run settles on its speed"), FMath::IsNearlyEqual(Lead.GetVelocity().X, 1000.0, 5.0));
	TestTrue(TEXT("Only along the run"), Lead.GetVelocity().GetAbs().Y < 1.0e-6);

	// The same source frame read again (UE ticking faster than the client) changes nothing.
	const FVector Settled = Lead.GetVelocity();
	Lead.Add(Frame - 1, Seconds + 0.01, FVector(1000.0 * Seconds + 500.0, 0.0, 0.0));
	TestEqual(TEXT("A repeated frame is ignored"), Lead.GetVelocity(), Settled);

	// A teleport (or an origin rebase) moves faster than any run: the lead stops.
	Lead.Add(Frame, Seconds, FVector(1000.0 * Seconds + 50000.0, 0.0, 0.0));
	TestEqual(TEXT("A jump resets"), Lead.GetVelocity(), FVector::ZeroVector);

	// Standing still decays the lead to nothing.
	FAcRetailLeadVelocity Still;
	Still.Add(1, 0.0, FVector(0.0));
	Still.Add(2, 1.0 / 60.0, FVector(1000.0 / 60.0, 0.0, 0.0));
	for (uint64 Index = 3; Index < 120; ++Index)
	{
		Still.Add(Index, Index / 60.0, FVector(1000.0 / 60.0, 0.0, 0.0));
	}
	TestTrue(TEXT("Standing still decays"), Still.GetVelocity().Size() < 1.0);
	return true;
}

#endif
