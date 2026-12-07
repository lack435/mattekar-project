#include "AcOriginalViewVisibility.h"

#include "Algo/Reverse.h"
#include "Math/Vector4.h"

using AcOriginalView::FPortalWindow;

template <typename PointType, typename DistanceType>
static void ClipOriginalViewPolygon(TArray<PointType>& Polygon, DistanceType Distance)
{
	if (Polygon.IsEmpty())
	{
		return;
	}
	TArray<PointType> Result;
	Result.Reserve(Polygon.Num() + 1);
	PointType Previous = Polygon.Last();
	float PreviousDistance = Distance(Previous);
	for (const PointType& Point : Polygon)
	{
		const float PointDistance = Distance(Point);
		if ((PreviousDistance < 0.0f) != (PointDistance < 0.0f))
		{
			const float Alpha = PreviousDistance / (PreviousDistance - PointDistance);
			Result.Add(Previous + (Point - Previous) * Alpha);
		}
		if (PointDistance >= 0.0f)
		{
			Result.Add(Point);
		}
		Previous = Point;
		PreviousDistance = PointDistance;
	}
	Polygon = MoveTemp(Result);
}

static void RemoveCoincidentPortalVertices(FPortalWindow& Window)
{
	// Clipping almost coincident openings can leave two versions of a corner an ULP apart. The spurious edge
	// between them can face into the aperture and reject a whole child opening at the next portal.
	constexpr float CoincidentDistanceSquared = 1.0e-12f;
	int32 Kept = 0;
	for (const FVector2f& Point : Window)
	{
		if (Kept == 0 || (Point - Window[Kept - 1]).SizeSquared() > CoincidentDistanceSquared)
		{
			Window[Kept++] = Point;
		}
	}
	while (Kept > 1 && (Window[Kept - 1] - Window[0]).SizeSquared() <= CoincidentDistanceSquared)
	{
		--Kept;
	}
	Window.SetNum(Kept, EAllowShrinking::No);
}

static float OriginalViewWindowArea(const FPortalWindow& Window)
{
	float DoubleArea = 0.0f;
	for (int32 Index = 0; Index < Window.Num(); ++Index)
	{
		DoubleArea += FVector2f::CrossProduct(Window[Index], Window[(Index + 1) % Window.Num()]);
	}
	return DoubleArea;
}

bool AcOriginalView::IsPortalFacingCamera(uint16 Flags, double PlaneDistanceMeters, bool bAllowCoplanar)
{
	constexpr double PlaneToleranceMeters = 0.0002f;
	const double FacingDistance = (Flags & 2u) != 0 ? PlaneDistanceMeters : -PlaneDistanceMeters;
	return bAllowCoplanar ? FacingDistance >= -PlaneToleranceMeters : FacingDistance > PlaneToleranceMeters;
}

FPortalWindow AcOriginalView::MakeFullWindow()
{
	return FPortalWindow({{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}});
}

FPortalWindow AcOriginalView::ProjectPortalWindow(TConstArrayView<FVector> CameraRelativeOpening,
	const FMatrix44f& ViewProjection)
{
	TArray<FVector4f> Polygon;
	Polygon.Reserve(CameraRelativeOpening.Num());
	for (const FVector& Point : CameraRelativeOpening)
	{
		Polygon.Add(ViewProjection.TransformFVector4(FVector4f(FVector3f(Point), 1.0f)));
	}
	// A portal inside the raster near plane can expose geometry beyond it. Clip its
	// sight cone against the sides and far plane before dividing by W.
	ClipOriginalViewPolygon(Polygon, [](const FVector4f& Point) { return Point.W + Point.X; });
	ClipOriginalViewPolygon(Polygon, [](const FVector4f& Point) { return Point.W - Point.X; });
	ClipOriginalViewPolygon(Polygon, [](const FVector4f& Point) { return Point.W + Point.Y; });
	ClipOriginalViewPolygon(Polygon, [](const FVector4f& Point) { return Point.W - Point.Y; });
	ClipOriginalViewPolygon(Polygon, [](const FVector4f& Point) { return Point.W - UE_SMALL_NUMBER; });
	ClipOriginalViewPolygon(Polygon, [](const FVector4f& Point) { return Point.Z; });
	FPortalWindow Window;
	Window.Reserve(Polygon.Num());
	for (const FVector4f& Point : Polygon)
	{
		if (Point.ContainsNaN() || Point.W <= 0.0f)
		{
			return {};
		}
		Window.Emplace(FMath::Clamp(Point.X / Point.W, -1.0f, 1.0f),
			FMath::Clamp(Point.Y / Point.W, -1.0f, 1.0f));
	}
	RemoveCoincidentPortalVertices(Window);
	const float Area = OriginalViewWindowArea(Window);
	if (Window.Num() < 3 || FMath::Abs(Area) <= UE_SMALL_NUMBER)
	{
		return {};
	}
	if (Area < 0.0f)
	{
		Algo::Reverse(Window);
	}
	return Window;
}

FPortalWindow AcOriginalView::IntersectPortalWindows(FPortalWindow Window, const FPortalWindow& Aperture)
{
	for (int32 Index = 0; Index < Aperture.Num(); ++Index)
	{
		const FVector2f& Start = Aperture[Index];
		const FVector2f Edge = Aperture[(Index + 1) % Aperture.Num()] - Start;
		ClipOriginalViewPolygon(Window, [&](const FVector2f& Point)
		{
			return FVector2f::CrossProduct(Edge, Point - Start);
		});
	}
	RemoveCoincidentPortalVertices(Window);
	if (Aperture.Num() < 3 || Window.Num() < 3 || OriginalViewWindowArea(Window) <= UE_SMALL_NUMBER)
	{
		return {};
	}
	return Window;
}

bool AcOriginalView::IsPortalWindowContained(const FPortalWindow& Window, const FPortalWindow& Aperture)
{
	for (int32 Index = 0; Index < Aperture.Num(); ++Index)
	{
		const FVector2f& Start = Aperture[Index];
		const FVector2f Edge = Aperture[(Index + 1) % Aperture.Num()] - Start;
		for (const FVector2f& Point : Window)
		{
			if (FVector2f::CrossProduct(Edge, Point - Start) < -UE_SMALL_NUMBER)
			{
				return false;
			}
		}
	}
	return Aperture.Num() >= 3;
}

AcOriginalView::FPortalWindowRange AcOriginalView::AddPortalWindows(FFrame& Frame,
	TConstArrayView<FPortalWindow> Windows)
{
	const uint32 First = static_cast<uint32>(Frame.PortalWindows.Num());
	for (const FPortalWindow& Window : Windows)
	{
		const uint32 FirstEdge = static_cast<uint32>(Frame.PortalEdges.Num());
		for (int32 Index = 0; Index < Window.Num(); ++Index)
		{
			const FVector2f& Start = Window[Index];
			const FVector2f Edge = Window[(Index + 1) % Window.Num()] - Start;
			const FVector2f Normal = FVector2f(-Edge.Y, Edge.X).GetSafeNormal();
			if (!Normal.IsNearlyZero())
			{
				Frame.PortalEdges.Emplace(Normal.X, Normal.Y, -FVector2f::DotProduct(Normal, Start), 0.0f);
			}
		}
		Frame.PortalWindows.Add({FirstEdge, static_cast<uint32>(Frame.PortalEdges.Num()) - FirstEdge});
	}
	return {First, static_cast<uint32>(Frame.PortalWindows.Num()) - First};
}

bool AcOriginalView::IntersectsPortalWindows(const FFrame& Frame, FPortalWindowRange Windows,
	const FVector3f& CameraRelativeCenter, float Radius)
{
	if (Windows.Count == 0)
	{
		return true;
	}
	const FMatrix44f& Projection = Frame.ViewProjection;
	// Transform each screen edge back to a world-space plane through the camera.
	const FVector4f Center = Projection.TransformFVector4(FVector4f(CameraRelativeCenter, 1.0f));
	for (const FPortalWindowRange& Window : MakeArrayView(Frame.PortalWindows).Slice(Windows.First, Windows.Count))
	{
		bool bInside = true;
		for (const FVector4f& Edge : MakeArrayView(Frame.PortalEdges).Slice(Window.First, Window.Count))
		{
			const FVector3f Normal(
				Edge.X * Projection.M[0][0] + Edge.Y * Projection.M[0][1] + Edge.Z * Projection.M[0][3],
				Edge.X * Projection.M[1][0] + Edge.Y * Projection.M[1][1] + Edge.Z * Projection.M[1][3],
				Edge.X * Projection.M[2][0] + Edge.Y * Projection.M[2][1] + Edge.Z * Projection.M[2][3]);
			if (Edge.X * Center.X + Edge.Y * Center.Y + Edge.Z * Center.W < -Radius * Normal.Size())
			{
				bInside = false;
				break;
			}
		}
		if (bInside)
		{
			return true;
		}
	}
	return false;
}
