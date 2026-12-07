#include "AcOriginalViewProjection.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/PerspectiveMatrix.h"
#include "Math/TranslationMatrix.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FAcOriginalViewProjectionTest, "AcBridge.OriginalView.Projection.SmartBox",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FAcOriginalViewProjectionTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const FIntPoint Size : {FIntPoint(1024, 768), FIntPoint(3440, 1440), FIntPoint(3840, 2160)})
	{
		OutBeautifiedNames.Add(FString::Printf(TEXT("%dx%d"), Size.X, Size.Y));
		OutTestCommands.Add(Size.ToString());
	}
}

bool FAcOriginalViewProjectionTest::RunTest(const FString& Parameters)
{
	FIntPoint Viewport = FIntPoint::ZeroValue;
	if (!TestTrue(TEXT("valid viewport parameter"), Viewport.InitFromString(Parameters) && Viewport.X > 0 && Viewport.Y > 0))
	{
		return false;
	}
	const FMatrix ViewportProjection = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(45.0f),
		static_cast<float>(Viewport.X), static_cast<float>(Viewport.Y), 10.0f);

	// Where the scene puts a view-space point (x right, y up, z forward) in a box, given the projection it renders the
	// box with: the viewport's, its horizontal term rederived from the box's aspect when the box is not the viewport.
	const auto SceneProject = [&](const FIntRect& Box, double Right, double Up, double Forward)
	{
		FMatrix Projection = ViewportProjection;
		const FIntPoint Size = Box.Size();
		if (Size != Viewport)
		{
			Projection.M[0][0] = Projection.M[1][1] * static_cast<double>(Size.Y) / Size.X;
		}
		// The scene's half-pixel shift to D3D9's pixel centres.
		Projection *= FTranslationMatrix(FVector(1.0 / Size.X, -1.0 / Size.Y, 0.0));
		const FVector4 Clip = Projection.TransformFVector4(FVector4(Right, Up, Forward, 1.0));
		const FVector2D Ndc(Clip.X / Clip.W, Clip.Y / Clip.W);
		return FVector2D((Ndc.X + 1.0) * 0.5 * Size.X, (1.0 - Ndc.Y) * 0.5 * Size.Y);
	};
	const auto Check = [&](const TCHAR* What, const FIntRect& Box)
	{
		const FVector2D Scale = AcOriginalViewProjection::GetPixelScale(ViewportProjection.M[0][0],
			ViewportProjection.M[1][1], Viewport, Box);
		const double Points[][3] = {{0.0, 0.0, 500.0}, {120.0, -40.0, 300.0}, {-250.0, 90.0, 800.0}};
		for (const double (&Point)[3] : Points)
		{
			const TOptional<FVector2D> Projected = AcOriginalViewProjection::ProjectToBox(Point[0], Point[1], Point[2],
				Scale, Box);
			if (!TestTrue(FString::Printf(TEXT("%s: a point ahead projects"), What), Projected.IsSet()))
			{
				return;
			}
			const FVector2D Expected = SceneProject(Box, Point[0], Point[1], Point[2]);
			TestTrue(FString::Printf(TEXT("%s: (%.0f, %.0f, %.0f) lands at %s, scene draws it at %s"), What, Point[0],
				Point[1], Point[2], *Projected->ToString(), *Expected.ToString()), Projected->Equals(Expected, 0.01));
		}
		TestFalse(FString::Printf(TEXT("%s: a point behind does not project"), What),
			AcOriginalViewProjection::ProjectToBox(10.0, 0.0, -5.0, Scale, Box).IsSet());
	};
	const FIntRect FullBox(FIntPoint::ZeroValue, Viewport);
	// The reported case: a frame dragged smaller and off to one side (#7206).
	const FIntRect DraggedBox(Viewport / 8, FIntPoint(Viewport.X * 3 / 5, Viewport.Y * 7 / 10));
	Check(TEXT("full viewport"), FullBox);
	Check(TEXT("dragged box"), DraggedBox);

	const FVector2D Full = AcOriginalViewProjection::GetBoxCenterFraction(Viewport, FullBox);
	TestTrue(TEXT("a full box's centre is the viewport's"), Full.Equals(FVector2D(0.5, 0.5)));
	const FVector2D Dragged = AcOriginalViewProjection::GetBoxCenterFraction(Viewport, DraggedBox);
	const FVector2D Centre = (FVector2D(DraggedBox.Min) + FVector2D(DraggedBox.Max)) * 0.5;
	const FVector2D ExpectedCentre(Centre.X / Viewport.X, Centre.Y / Viewport.Y);
	TestTrue(TEXT("a dragged box's centre is its own"), Dragged.Equals(ExpectedCentre));
	return true;
}

#endif
