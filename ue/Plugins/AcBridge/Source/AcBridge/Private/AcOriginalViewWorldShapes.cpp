#include "AcOriginalViewScene.h"

#include "AcMarkerGeometry.h"
#include "AcMarkerMirror.h"
#include "AcOriginalViewRaster.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/Box.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"
#endif

static void AppendWorldShape(uint32 Shape, const FTransform& Transform, FColor Color,
	const FVector& Camera, AcOriginalView::FFrame& Frame)
{
	const FAcMarkerGeometry& Geometry = GetAcMarkerGeometry(Shape);
	if (Color.A == 0 || Geometry.Triangles.IsEmpty())
	{
		return;
	}
	AcOriginalView::FDraw& Draw = Frame.Draws.AddDefaulted_GetRef();
	Draw.FirstVertex = Frame.Vertices.Num();
	Draw.TriangleCount = Geometry.Triangles.Num() / 3;
	Draw.Color = FVector3f(Color.R, Color.G, Color.B) / 255.0f;
	Draw.Opacity = Color.A / 255.0f;
	Draw.Diffuse = 0.0f;
	Draw.Emissive = 1.0f;
	Draw.Fog = AcOriginalView::EFogSource::Disabled;
	if (Color.A < 255)
	{
		Draw.Blend = AcOriginalView::EBlend::Alpha;
		Draw.bWriteDepth = false;
	}
	for (const int32 Index : Geometry.Triangles)
	{
		AcOriginalView::FVertex& Vertex = Frame.Vertices.AddDefaulted_GetRef();
		Vertex.CameraRelativePosition = FVector3f(Transform.TransformPosition(Geometry.Positions[Index]) - Camera);
	}
}

void AcOriginalView::AppendWorldShapeMarkers(const UAcMarkerMirror& Markers, const FVector& Camera, FFrame& Frame)
{
	Markers.VisitVisibleWorldShapes([&](uint32 Shape, const FTransform& Transform, FColor Color)
	{
		AppendWorldShape(Shape, Transform, Color, Camera, Frame);
	});
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewMarkerShapeTest, "Mattekar.NativeCore.DecalMarkers.OriginalViewShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewMarkerShapeTest::RunTest(const FString& Parameters)
{
	AcOriginalView::FFrame Frame;
	const FVector Camera(1000.0, 0.0, 0.0);
	const FTransform Segment(FQuat(FVector::RightVector, UE_HALF_PI), FVector(1200.0, 0.0, 50.0),
		FVector(0.25, 0.25, 5.0));
	AppendWorldShape(AC_SHAPE_CUBE, Segment, FColor(255, 0, 255), Camera, Frame);
	AppendWorldShape(AC_SHAPE_RING, FTransform::Identity, FColor(138, 43, 226), Camera, Frame);
	if (!TestEqual(TEXT("both route shapes emit draws"), Frame.Draws.Num(), 2))
	{
		return false;
	}
	const AcOriginalView::FDraw& Draw = Frame.Draws[0];
	FBox Bounds(ForceInit);
	for (uint32 Index = Draw.FirstVertex; Index < Draw.FirstVertex + Draw.TriangleCount * 3; ++Index)
	{
		Bounds += FVector(Frame.Vertices[Index].CameraRelativePosition);
	}
	TestTrue(TEXT("the route segment uses its position, independent scale, orientation and the camera origin"),
		Bounds.GetCenter().Equals(FVector(200.0, 0.0, 50.0), 0.01)
		&& Bounds.GetSize().Equals(FVector(500.0, 25.0, 25.0), 0.01));
	TestTrue(TEXT("the route colors write world depth"), Draw.Color == FVector3f(1.0f, 0.0f, 1.0f)
		&& Draw.bWriteDepth && Frame.Draws[1].bWriteDepth && Frame.Draws[1].TriangleCount > 0);
	return true;
}
#endif
