#include "AcBuriedTree.h"
#include "AcRenditionCommandletLog.h"

#include "Engine/StaticMesh.h"
#include "Math/Box2D.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshCompiler.h"

namespace
{
	struct FRootTaper
	{
		float Diameter;
		float Depth;
		float SourceDepth;
		FVector2f Axis;
		bool bKeepRootToes = false;

		float RootWeight(const FVector3f& Point) const;
		FVector3f Bend(const FVector3f& Point) const;
		bool Fits(const FMeshDescription& Geometry) const;
		void Apply(FMeshDescription& Geometry) const;
	};
}

static constexpr float BuriedShoulderCm = 20.0f;

float FRootTaper::RootWeight(const FVector3f& Point) const
{
	if (!bKeepRootToes)
	{
		return 0.0f;
	}
	// On both bent evergreens the free roots lie beyond 95% of the reference
	// radius and end by 22% of the depth. Blend only where they join the trunk.
	const float Radius = (FVector2f(Point.X, Point.Y) - Axis).Size() * 2.0f / Diameter;
	return FMath::SmoothStep(.80f, .95f, Radius) * (1.0f - FMath::SmoothStep(.22f, .25f, -Point.Z / Depth));
}

FVector3f FRootTaper::Bend(const FVector3f& Point) const
{
	const float Down = -Point.Z;
	if (Down <= BuriedShoulderCm)
	{
		return Point;
	}

	const FVector2f Offset = FVector2f(Point.X, Point.Y) - Axis;
	const float Fraction = (Down - BuriedShoulderCm) / (SourceDepth - BuriedShoulderCm);
	const float Ratio = Offset.Size() * 2.0f / Diameter;
	// Shorten only over-deep tubes. Round the rim up around the end, with a slight natural tilt.
	const float Rim = FMath::Square(FMath::Min(Ratio, 1.0f));
	const float Tip = FMath::Pow(Fraction, 8.0f) * (4.0f * Rim - FMath::Sin(.02f * Offset.X + .01f * Offset.Y));
	const float NewDepth = Down + Fraction * (FMath::Min(SourceDepth, Depth) - SourceDepth - 1.2f) - Tip;
	// A soft radial limit brings the trunk flare inside the cone.
	// Leave a few cm of wood across the end so the original triangles and UV seams survive.
	const float Limit = FMath::Pow(1.0f + FMath::Pow(Ratio, 6.0f), -1.0f / 6.0f);
	const float Scale = (1.0f - NewDepth / Depth + 5.6f / Diameter) * Limit;
	const float Blend = FMath::SmoothStep(BuriedShoulderCm, 36.0f, Down);
	const FVector2f Result = Axis + Offset * FMath::Lerp(1.0f, Scale, Blend);
	return FMath::Lerp(FVector3f(Result.X, Result.Y, -NewDepth), Point, RootWeight(Point));
}

bool FRootTaper::Fits(const FMeshDescription& Geometry) const
{
	// Allow the unchanged shoulder to blend in. From 50 cm down the full width may exceed
	// the original by at most 15 cm. Normalising by a linear width makes each edge bounded
	// by its ends, including where long, sparse LOD triangles enter the checked region.
	constexpr float Start = -50.0f;
	FBox2f Bounds(ForceInit);
	const auto Include = [&](const FVector3f& Point)
	{
		if (RootWeight(Point) > 0.0f)
		{
			return;
		}
		const float Width = Diameter * (1.0f + Point.Z / Depth) + 15.0f;
		Bounds += (FVector2f(Point.X, Point.Y) - Axis) / Width;
	};
	const TVertexAttributesConstRef<FVector3f> Positions = Geometry.GetVertexPositions();
	for (const FVertexID Vertex : Geometry.Vertices().GetElementIDs())
	{
		const FVector3f Point = Positions[Vertex];
		if (Point.Z < -Depth)
		{
			return false;
		}
		if (Point.Z <= Start)
		{
			Include(Point);
		}
	}
	for (const FEdgeID Edge : Geometry.Edges().GetElementIDs())
	{
		const FVector3f A = Positions[Geometry.GetEdgeVertex(Edge, 0)];
		const FVector3f B = Positions[Geometry.GetEdgeVertex(Edge, 1)];
		if ((A.Z < Start) != (B.Z < Start))
		{
			Include(FMath::Lerp(A, B, (Start - A.Z) / (B.Z - A.Z)));
		}
	}
	return Bounds.bIsValid && Bounds.GetSize().GetMax() <= 1.0f;
}

void FRootTaper::Apply(FMeshDescription& Geometry) const
{
	FStaticMeshAttributes Attributes(Geometry);
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
	for (const FVertexID Vertex : Geometry.Vertices().GetElementIDs())
	{
		const FVector3f Point = Positions[Vertex];
		if (Point.Z >= -BuriedShoulderCm || RootWeight(Point) >= 1.0f)
		{
			continue;
		}
		// Carry the authored shading frame through the same bend, including split seams.
		const auto Direction = [&](const FVector3f& Along)
		{
			return (Bend(Point + Along * .1f) - Bend(Point - Along * .1f)).GetSafeNormal();
		};
		for (const FVertexInstanceID Corner : Geometry.GetVertexVertexInstanceIDs(Vertex))
		{
			const FVector3f Normal = Normals[Corner];
			FVector3f Across = Tangents[Corner];
			if (Across.IsNearlyZero())
			{
				FVector3f Other = FVector3f::ZeroVector;
				Normal.FindBestAxisVectors(Across, Other);
			}
			const FVector3f Tangent = Direction(Across);
			const FVector3f Side = Direction(FVector3f::CrossProduct(Normal, Across));
			Normals[Corner] = FVector3f::CrossProduct(Tangent, Side).GetSafeNormal();
			Tangents[Corner] = Tangent;
		}
		Positions[Vertex] = Bend(Point);
	}
}

bool UAcBuriedTree::TaperRoots(UStaticMesh* Mesh, float DiameterCm, float DepthCm, bool bKeepRootToes)
{
	if (!Mesh || DiameterCm <= 0 || DepthCm <= 50)
	{
		return false;
	}
	FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
	bool bChanged = false;
	for (int32 Level = 0; Level < Mesh->GetNumSourceModels(); ++Level)
	{
		FMeshDescription* Geometry = Mesh->GetMeshDescription(Level);
		if (!Geometry)
		{
			return false;
		}
		const float SourceDepth = static_cast<float>(-Geometry->GetBounds().GetBox().Min.Z);
		FBox2f Foot(ForceInit);
		const TVertexAttributesRef<FVector3f> Positions = Geometry->GetVertexPositions();
		for (const FVertexID Vertex : Geometry->Vertices().GetElementIDs())
		{
			const FVector3f Point = Positions[Vertex];
			if (-Point.Z >= SourceDepth * .9f)
			{
				Foot += FVector2f(Point.X, Point.Y);
			}
		}
		if (SourceDepth <= 50 || !Foot.bIsValid)
		{
			return false;
		}
		const FRootTaper Taper{ DiameterCm, DepthCm, SourceDepth, Foot.GetCenter(), bKeepRootToes };
		if (Taper.Fits(*Geometry))
		{
			continue;
		}
		if (!bChanged)
		{
			Mesh->Modify(false);
		}
		Taper.Apply(*Geometry);
		if (!Taper.Fits(*Geometry))
		{
			UE_LOG(LogAcRenditionCommandlet, Error, TEXT("%s LOD %d exceeds the buried tree profile"), *Mesh->GetName(), Level);
			return false;
		}
		Mesh->CommitMeshDescription(Level);
		bChanged = true;
	}
	if (bChanged)
	{
		Mesh->PostEditChange();
		FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
	}
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBuriedTreeTest, "Mattekar.WorldArt.BuriedTree.SparseTrunk",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBuriedTreeTest::RunTest(const FString&)
{
	FMeshDescription Geometry;
	FStaticMeshAttributes(Geometry).Register();
	const FRootTaper Taper{ 200.0f, 300.0f, 450.0f, FVector2f::ZeroVector };
	TVertexAttributesRef<FVector3f> Positions = Geometry.GetVertexPositions();
	// Far fir LODs have no intermediate rings. Check their long edges as well as the tip.
	for (const float Side : { -100.0f, 100.0f })
	{
		const FVertexID Top = Geometry.CreateVertex();
		const FVertexID Base = Geometry.CreateVertex();
		Positions[Top] = FVector3f(Side, 0, 0);
		Positions[Base] = FVector3f(Side, 0, -450);
		Geometry.CreateEdge(Top, Base);
	}
	TestFalse(TEXT("A deep tube fails"), Taper.Fits(Geometry));
	Taper.Apply(Geometry);
	TestTrue(TEXT("Sparse edges stay within the reference cone"), Taper.Fits(Geometry));
	const FVector3f Shoulder(115, 0, -20);
	TestTrue(TEXT("The shoulder stays put"), Taper.Bend(Shoulder) == Shoulder);
	TestTrue(TEXT("A tip retains width"), Positions[FVertexID(1)].X < -1);
	Positions[FVertexID(0)].X = -200;
	TestFalse(TEXT("A wide crossing fails even with a small tip"), Taper.Fits(Geometry));
	const FRootTaper Bent{ 245.1f, 290.5f, 296.4f, FVector2f::ZeroVector, true };
	for (const float Radius : { 125.0f, 145.0f, 165.0f })
	{
		const FVector3f Toe(Radius, 0, -60);
		TestTrue(TEXT("The full free root stays round"), Bent.Bend(Toe) == Toe);
	}
	TestTrue(TEXT("The trunk still narrows beside the root"), Bent.Bend(FVector3f(92, 0, -60)).X < 92);
	return true;
}
#endif
