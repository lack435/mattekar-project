#include "AcOriginalViewScene.h"

#include "AcMarkerGeometry.h"
#include "AcMarkerMirror.h"
#include "AcOriginalViewRaster.h"
#include "AcTerrainHighlightDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/TextureRenderTarget2D.h"
#include "Math/Box.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtrTemplates.h"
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

/**
 * The highlights' depth bias: each corner moves this share of the way toward the camera, along its own view ray, so it
 * draws where it did but in front of the ground it lies on, which the raster's depth could not tell it from at range.
 */
static constexpr double TerrainHighlightDepthPull = 0.003;

static void AppendTerrainHighlight(TConstArrayView<FVector> Corners, const FColor& Color,
	const UAcTerrainHighlightDomain::FRange& Range, const FVector& Camera, AcOriginalView::FFrame& Frame)
{
	const int32 Triangles = Corners.Num() / 3;
	if (Triangles == 0 || Color.A == 0)
	{
		return;
	}
	AcOriginalView::FDraw& Draw = Frame.Draws.AddDefaulted_GetRef();
	Draw.FirstVertex = Frame.Vertices.Num();
	// Once each: nothing is culled here, so a second winding would lay the tint over itself (#9967).
	Draw.TriangleCount = Triangles;
	Draw.Color = FVector3f(Color.R, Color.G, Color.B) / 255.0f;
	Draw.Opacity = Color.A / 255.0f;
	Draw.Diffuse = 0.0f;
	Draw.Emissive = 1.0f;
	Draw.Fog = AcOriginalView::EFogSource::Disabled;
	Draw.Blend = AcOriginalView::EBlend::Alpha;
	Draw.bWriteDepth = false;
	Draw.bTerrainHighlight = true;
	Frame.Vertices.Reserve(Frame.Vertices.Num() + Triangles * 3);
	for (int32 Corner = 0; Corner < Triangles * 3; ++Corner)
	{
		const FVector& Position = Corners[Corner];
		AcOriginalView::FVertex& Vertex = Frame.Vertices.AddDefaulted_GetRef();
		Vertex.CameraRelativePosition = FVector3f((Position - Camera) * (1.0 - TerrainHighlightDepthPull));
		// The fade uses the surface's horizontal distance from the player before the depth bias.
		Vertex.TextureCoordinate = FVector2f((FVector2D(Position.X, Position.Y) - Range.Center) * Range.InverseRadius);
	}
}

void AcOriginalView::AppendTerrainHighlights(const UAcTerrainHighlightDomain& Highlights, int32 MaxBlockDistance,
	const FVector& Camera, FFrame& Frame)
{
	Highlights.VisitTriangles(MaxBlockDistance, [&](TConstArrayView<FVector> Corners, const FColor& Color,
		const UAcTerrainHighlightDomain::FRange& Range)
	{
		AppendTerrainHighlight(Corners, Color, Range, Camera, Frame);
	});
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewTerrainHighlightTest, "Mattekar.OriginalView.TerrainHighlights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewTerrainHighlightTest::RunTest(const FString& Parameters)
{
	AcOriginalView::FFrame Frame;
	const FVector Camera(100.0, 200.0, 300.0);
	const TArray<FVector> Corners = {FVector(100.0, 200.0, 310.0), FVector(2500.0, 200.0, 310.0),
		FVector(100.0, -2200.0, 310.0)};
	const UAcTerrainHighlightDomain::FRange Range{FVector2D(1600.0, 200.0), 1.0f / 3000.0f};
	AppendTerrainHighlight(Corners, FColor(255, 0, 255, 120), Range, Camera, Frame);
	AppendTerrainHighlight(Corners, FColor(255, 24, 24, 0), Range, Camera, Frame);
	if (!TestEqual(TEXT("one draw per visible kind"), Frame.Draws.Num(), 1))
	{
		return false;
	}
	const AcOriginalView::FDraw& Draw = Frame.Draws[0];
	TestEqual(TEXT("each triangle draws once"), Draw.TriangleCount, 1u);
	TestTrue(TEXT("unlit, unfogged, see-through, under later depth"), Draw.Diffuse == 0.0f && Draw.Emissive == 1.0f
		&& Draw.Fog == AcOriginalView::EFogSource::Disabled && Draw.Blend == AcOriginalView::EBlend::Alpha
		&& !Draw.bWriteDepth && FMath::IsNearlyEqual(Draw.Opacity, 120.0f / 255.0f));
	constexpr float Pull = 1.0f - static_cast<float>(TerrainHighlightDepthPull);
	TestTrue(TEXT("corners are camera-relative, pulled toward the camera"),
		Frame.Vertices[0].CameraRelativePosition.Equals(FVector3f(0.0f, 0.0f, 10.0f) * Pull)
		&& Frame.Vertices[1].CameraRelativePosition.Equals(FVector3f(2400.0f, 0.0f, 10.0f) * Pull)
		&& Frame.Vertices[2].CameraRelativePosition.Equals(FVector3f(0.0f, -2400.0f, 10.0f) * Pull));
	TestTrue(TEXT("the fade interpolates horizontal offsets from the player in radius units"), Draw.bTerrainHighlight
		&& Frame.Vertices[0].TextureCoordinate.Equals(FVector2f(-0.5f, 0.0f))
		&& Frame.Vertices[1].TextureCoordinate.Equals(FVector2f(0.3f, 0.0f))
		&& Frame.Vertices[2].TextureCoordinate.Equals(FVector2f(-0.5f, -0.8f)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewTerrainHighlightFadeTest,
	"Mattekar.OriginalView.TerrainHighlightFade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewTerrainHighlightFadeTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender() || GUsingNullRHI)
	{
		AddInfo(TEXT("Terrain highlight fade requires a rendering RHI."));
		return true;
	}

	AcOriginalView::FFrame Frame;
	const FIntPoint Size(64, 16);
	Frame.Size = Size;
	// Look down on a flat strip starting at the player and extending past the 120 m radius.
	Frame.ViewProjection = FMatrix44f(FPlane4f(1.0f / 8000.0f, 0, 0, 0), FPlane4f(0, 1.0f / 1000.0f, 0, 0),
		FPlane4f(0, 0, 0, 0), FPlane4f(-1, 0, 0.5f, 1));
	const TArray<FVector> Corners = {
		FVector(0, -1000, 0), FVector(16000, -1000, 0), FVector(16000, 1000, 0),
		FVector(0, -1000, 0), FVector(16000, 1000, 0), FVector(0, 1000, 0)
	};
	const UAcTerrainHighlightDomain::FRange Range{FVector2D::ZeroVector, 1.0f / 12000.0f};
	AppendTerrainHighlight(Corners, FColor(255, 24, 24, 150), Range, FVector::ZeroVector, Frame);

	TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>());
	Target->InitCustomFormat(Size.X, Size.Y, PF_B8G8R8A8, true);
	Target->UpdateResourceImmediate(false);
	FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
	if (!TestNotNull(TEXT("fade fixture has a render target"), Resource))
	{
		return false;
	}
	ENQUEUE_RENDER_COMMAND(AcTerrainHighlightFadePixels)(
		[Resource, Frame = MoveTemp(Frame)](FRHICommandListImmediate& Commands)
		{
			AcOriginalView::Draw(Commands, Resource->GetRenderTargetTexture(), Frame);
		});
	TArray<FColor> Pixels;
	FReadSurfaceDataFlags Flags(RCM_UNorm);
	Flags.SetLinearToGamma(false);
	if (!TestTrue(TEXT("fade fixture pixels can be read back"),
		Resource->ReadPixels(Pixels, Flags) && Pixels.Num() == Size.X * Size.Y))
	{
		return false;
	}
	const int32 Row = (Size.Y / 2) * Size.X;
	// One tint over black: the opacity the highlight was given.
	constexpr int32 NearRed = 150;
	TestTrue(FString::Printf(TEXT("near terrain gets the full highlight (red %d)"), static_cast<int32>(Pixels[Row + 8].R)),
		FMath::Abs(Pixels[Row + 8].R - NearRed) <= 1);
	TestTrue(TEXT("terrain inside the fade band gets partial alpha"), Pixels[Row + 42].R > 10 && Pixels[Row + 42].R < NearRed);
	TestEqual(TEXT("terrain beyond the radius has no tint"), Pixels[Row + 56].R, uint8{0});
	return true;
}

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
