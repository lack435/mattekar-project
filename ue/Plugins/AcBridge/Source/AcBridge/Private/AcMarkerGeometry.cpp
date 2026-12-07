#include "AcMarkerGeometry.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "ac_bridge_protocol.h"

// Regenerated equivalents of D3DService's .X shape meshes (ADR 0008 B2d). We ship NO Decal assets;
// these are authored from scratch, proportioned to match the reference meshes read from
// D3DService.dll (see re/offsets/d3dservice-api.md). The lit material uses these face windings to
// derive outward normals, so every closed surface must use consistent outward winding.

// Decal's HArrow is a thin extruded arrow profile, NOT the box-shaft + square-pyramid approximation
// B2d originally used. Regenerate that profile from its documented proportions: 1.5625 long,
// 0.75 wide at the shoulders, a 0.25-wide shaft, and a shallow 0.08-0.14 thickness. VArrow is the
// same authored profile transformed so its tip points along local -Y. We ship no Decal asset.
static void BuildMarkerArrow(TArray<FVector>& Pos, TArray<int32>& Tris, bool bVertical)
{
	const FVector2D Profile[] = {
		FVector2D(0.0f, 156.25f), FVector2D(-37.5f, 81.25f),
		FVector2D(-12.5f, 93.75f), FVector2D(-12.5f, 43.75f),
		FVector2D(12.5f, 43.75f), FVector2D(12.5f, 93.75f),
		FVector2D(37.5f, 81.25f),
	};
	const float HalfDepth[] = { 0.0f, 0.0f, 4.0f, 7.0f, 7.0f, 4.0f, 0.0f };
	auto Transform = [bVertical](float X, float Y, float Z)
	{
		return bVertical ? FVector(X, 156.25f - Z, Y) : FVector(X, Y, Z);
	};
	for (int32 I = 0; I < UE_ARRAY_COUNT(Profile); ++I)
	{
		Pos.Add(Transform(Profile[I].X, -HalfDepth[I], Profile[I].Y));
	}
	for (int32 I = 0; I < UE_ARRAY_COUNT(Profile); ++I)
	{
		Pos.Add(Transform(Profile[I].X, HalfDepth[I], Profile[I].Y));
	}

	// Five triangles reproduce the arrow face; reverse winding for the back.
	const int32 Face[] = { 0,1,2, 0,2,5, 0,5,6, 2,3,5, 5,3,4 };
	for (int32 I = 0; I < UE_ARRAY_COUNT(Face); I += 3)
	{
		Tris.Append({ Face[I], Face[I + 1], Face[I + 2] });
		Tris.Append({ Face[I] + 7, Face[I + 2] + 7, Face[I + 1] + 7 });
	}
	for (int32 I = 0; I < 7; ++I)
	{
		const int32 J = (I + 1) % 7;
		Tris.Append({ I, J + 7, J, I, I + 7, J + 7 });
	}
}

// A torus in the XY plane: major radius 1.0, minor 0.12 (matches the Ring .X radii 1.12/0.88).
static void BuildMarkerTorus(TArray<FVector>& Pos, TArray<int32>& Tris)
{
	const int32 Ns = 24, Nt = 10; const float R = 100.f, r = 12.f; // 100-unit scale (see BuildMarkerArrow)
	for (int32 i = 0; i < Ns; ++i)
	{
		const float u = 2.f * PI * i / Ns, cu = FMath::Cos(u), su = FMath::Sin(u);
		for (int32 j = 0; j < Nt; ++j)
		{
			const float v = 2.f * PI * j / Nt, cv = FMath::Cos(v), sv = FMath::Sin(v);
			Pos.Add(FVector((R + r * cv) * cu, (R + r * cv) * su, r * sv));
		}
	}
	for (int32 i = 0; i < Ns; ++i)
	{
		const int32 i1 = (i + 1) % Ns;
		for (int32 j = 0; j < Nt; ++j)
		{
			const int32 j1 = (j + 1) % Nt;
			const int32 a = i * Nt + j, b = i1 * Nt + j, c = i1 * Nt + j1, d = i * Nt + j1;
			Tris.Append({ a, b, c,   a, c, d });
		}
	}
}
static void BuildBox(TArray<FVector>& Positions, TArray<int32>& Triangles)
{
	Positions = {
		{-50, -50, -50}, {50, -50, -50}, {50, 50, -50}, {-50, 50, -50},
		{-50, -50, 50}, {50, -50, 50}, {50, 50, 50}, {-50, 50, 50}
	};
	Triangles = {
		0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7,
		0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5,
		2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7
	};
}

static void BuildRoundShape(TArray<FVector>& Positions, TArray<int32>& Triangles,
	TConstArrayView<FVector2D> Profile)
{
	constexpr int32 SideCount = 24;
	for (const FVector2D& Point : Profile)
	{
		for (int32 Side = 0; Side < SideCount; ++Side)
		{
			const double Angle = 2.0 * PI * Side / SideCount;
			Positions.Emplace(Point.X * FMath::Cos(Angle), Point.X * FMath::Sin(Angle), Point.Y);
		}
	}
	for (int32 Row = 0; Row + 1 < Profile.Num(); ++Row)
	{
		for (int32 Side = 0; Side < SideCount; ++Side)
		{
			const int32 Bottom = Row * SideCount + Side;
			const int32 NextBottom = Row * SideCount + (Side + 1) % SideCount;
			if (Profile[Row].X > 0.0)
			{
				Triangles.Append({Bottom, NextBottom, NextBottom + SideCount});
			}
			if (Profile[Row + 1].X > 0.0)
			{
				Triangles.Append({Bottom, NextBottom + SideCount, Bottom + SideCount});
			}
		}
	}
}

const FAcMarkerGeometry& GetAcMarkerGeometry(uint32 Shape)
{
	static const TArray<FAcMarkerGeometry> Geometry = []
	{
		TArray<FAcMarkerGeometry> Shapes;
		Shapes.SetNum(AC_SHAPE_TILTED_CUBE);
		BuildMarkerArrow(Shapes[AC_SHAPE_HARROW].Positions, Shapes[AC_SHAPE_HARROW].Triangles, false);
		BuildMarkerArrow(Shapes[AC_SHAPE_VARROW].Positions, Shapes[AC_SHAPE_VARROW].Triangles, true);
		BuildMarkerTorus(Shapes[AC_SHAPE_RING].Positions, Shapes[AC_SHAPE_RING].Triangles);
		BuildBox(Shapes[AC_SHAPE_CUBE].Positions, Shapes[AC_SHAPE_CUBE].Triangles);

		const FVector2D CylinderProfile[] = {{0, -50}, {50, -50}, {50, 50}, {0, 50}};
		BuildRoundShape(Shapes[AC_SHAPE_CYLINDER].Positions, Shapes[AC_SHAPE_CYLINDER].Triangles, CylinderProfile);

		constexpr int32 SphereBands = 12;
		TArray<FVector2D, TInlineAllocator<SphereBands + 1>> SphereProfile;
		SphereProfile.Emplace(0.0, -50.0);
		for (int32 Band = 1; Band < SphereBands; ++Band)
		{
			const double Angle = PI * Band / SphereBands;
			SphereProfile.Emplace(50.0 * FMath::Sin(Angle), -50.0 * FMath::Cos(Angle));
		}
		SphereProfile.Emplace(0.0, 50.0);
		BuildRoundShape(Shapes[AC_SHAPE_SPHERE].Positions, Shapes[AC_SHAPE_SPHERE].Triangles, SphereProfile);
		return Shapes;
	}();
	static const FAcMarkerGeometry Empty;
	const uint32 MeshShape = Shape == AC_SHAPE_TILTED_CUBE ? AC_SHAPE_CUBE : Shape;
	return MeshShape < static_cast<uint32>(Geometry.Num()) ? Geometry[MeshShape] : Empty;
}
