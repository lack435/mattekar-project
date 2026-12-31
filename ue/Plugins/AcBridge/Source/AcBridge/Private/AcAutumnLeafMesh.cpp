#include "AcAutumnLeafMesh.h"

#include "AcAutumnCrown.ush"
#include "AcTerrainGroundCoverage.h"
#include "AcTownWearArtifact.h"
#include "Containers/Map.h"
#include "Math/RandomStream.h"
#include "ProceduralMeshComponent.h"

namespace AcAutumnLeafMesh
{
	static constexpr float Size = FPatch::CellCm;
	static constexpr int32 Side = FPatch::ControlSide;
	// Even twenty retained cells at the cap fit inside the shared triangle budget.
	static constexpr int32 MaxFoldedCards = 1000;
	// Compressed beds may take most of a forest cell's cards, at one per 25 cm square (#8636): no denser than a lone
	// mature crown's core, so the overlapping crowns of a stand never pile up thicker than one tree.
	static constexpr int32 BedSquares = 96;
	static constexpr float BedSquareCm = Size / BedSquares;
	static constexpr int32 MaxBedPercent = 80;
	static const FVector2f Lee(0.7071f, -0.7071f);

	struct FLeafCard
	{
		FVector2f Point;
		float Turn;
		int32 Seed;
		bool bBed;
		float Rim = 0.0f;
		float BedScale = 1.0f;
	};

	static FSample Sample(const FPatch& Patch, FVector2f Point)
	{
		const FVector2f Grid = Point * (Side / Size);
		const int32 X = FMath::Clamp(FMath::FloorToInt(Grid.X), 0, Side - 1);
		const int32 Y = FMath::Clamp(FMath::FloorToInt(Grid.Y), 0, Side - 1);
		const float U = Grid.X - X;
		const float V = Grid.Y - Y;
		const FSample& A = Patch.Samples[X][Y];
		const FSample& B = Patch.Samples[X + 1][Y];
		const FSample& C = Patch.Samples[X][Y + 1];
		const FSample& D = Patch.Samples[X + 1][Y + 1];
		FSample Result = Patch.Samples[X + (U >= 0.5f)][Y + (V >= 0.5f)];
		Result.Path = FMath::BiLerp(A.Path, B.Path, C.Path, D.Path, U, V);
		Result.Shelter = FMath::BiLerp(A.Shelter, B.Shelter, C.Shelter, D.Shelter, U, V);
		return Result;
	}

	static FVector2f Direction(const FRandomStream& Random)
	{
		const float Angle = Random.FRand() * UE_TWO_PI;
		return FVector2f(FMath::Cos(Angle), FMath::Sin(Angle));
	}

	static FLinearColor Pigment(float Turn, const FRandomStream& Random)
	{
		const float Mix = Random.FRand();
		const FLinearColor Russet(0.235f, 0.044f, 0.012f);
		const FLinearColor Copper(0.54f, 0.147f, 0.026f);
		const FLinearColor Gold(0.76f, 0.356f, 0.054f);
		const float Amber = AcAutumnIsGold(Turn) ? 0.32f : Turn < 0.48f ? 0.21f : 0.09f;
		const FLinearColor Color = Mix < Amber ? Gold : Mix < Amber + 0.43f ? Copper : Russet;
		const float Grey = Color.GetLuminance();
		const FLinearColor Faded = FMath::Lerp(Color, FLinearColor(Grey, Grey, Grey), 0.20f);
		return Faded * Random.FRandRange(0.32f, 0.86f);
	}

	// Two folded halves. Every corner rests on the correct terrain triangle.
	// UV1 carries the shape and a staggered per-leaf fade, constant on each card.
	static FContact AddCard(const FPatch& Patch, const FLeafCard& Card, FProcMeshSection& Mesh)
	{
		const FRandomStream Random(Card.Seed);
		const FVector2f Along = Direction(Random);
		const FVector2f Across(-Along.Y, Along.X);
		// A broken bed of compressed leaves hugs the ground. Separate folded
		// leaves ride just above it. UV1.x above one selects the bed silhouette.
		const bool bMat = Card.Rim > 0.0f;
		const float Length = Card.bBed ?
			(bMat ? Random.FRandRange(95.0f, 148.0f) * Card.BedScale : Random.FRandRange(45.0f, 74.0f)) :
			(bMat ? Random.FRandRange(14.0f, 24.0f) : Random.FRandRange(8.5f, 17.5f));
		const float Width = Length * (Card.bBed ? Random.FRandRange(0.62f, 0.90f) : Random.FRandRange(0.45f, 0.78f));
		const float Height = Card.bBed ? Random.FRandRange(0.26f, 0.67f) : Random.FRandRange(0.86f, 1.8f);
		const float Curl = Card.bBed ? 0.14f : Random.FRandRange(0.44f, 1.7f);
		// Wet, pressed leaves at the root give way to dry folds that
		// catch the light at the rim. Reuse the standing crown's gold band.
		FLinearColor Color = Card.bBed ? FMath::Lerp(FLinearColor(0.078f, 0.031f, 0.012f),
			FLinearColor(0.202f, 0.060f, 0.018f), Random.FRand()) : Pigment(Card.Turn, Random);
		if (bMat)
		{
			const float Honey = AcAutumnIsGold(Card.Turn) ? 0.65f : Card.Turn < 0.48f ? 0.32f : 0.12f;
			const float Mix = Random.FRand();
			const FLinearColor Dry = Mix < Honey ? FLinearColor(1.0f, 0.46f, 0.041f) :
				Mix < Honey + 0.52f ? FLinearColor(0.91f, 0.245f, 0.024f) : FLinearColor(0.65f, 0.095f, 0.014f);
			const float Value = Card.bBed ? Random.FRandRange(0.49f, 0.86f) : Random.FRandRange(0.63f, 1.0f);
			Color = FMath::Lerp(Color, Dry * Value, Card.Rim);
		}
		const FColor Tint = Color.ToFColor(false);
		const double Lobes = Random.FRand() + (Card.bBed ? 2.0f : 0.0f);
		const FVector2D Shape(Lobes, Random.FRandRange(0.02f, 0.98f));
		const uint32 Base = Mesh.ProcVertexBuffer.Num();
		for (int32 Row = 0; Row < 2; ++Row)
		{
			for (int32 Column = 0; Column < 3; ++Column)
			{
				const FVector2f Corner = Card.Point + Along * ((Row - 0.5f) * Length) + Across * ((Column - 1) * 0.5f * Width);
				const float Z = Patch.Ground(Corner.X / Size, Corner.Y / Size) + Height + (Column == 1 ? 0.0f : Curl);
				FProcMeshVertex& Vertex = Mesh.ProcVertexBuffer.AddDefaulted_GetRef();
				Vertex.Position = FVector(Corner.X, -Corner.Y, Z);
				Vertex.Color = Tint;
				Vertex.UV0 = FVector2D(Column * 0.5, Row);
				Vertex.UV1 = Shape;
				const FVector Tangent(Across.X, -Across.Y, 0.0);
				Vertex.Normal = (FVector::UpVector - Tangent * ((Column - 1) * Curl * 2.0f / Width)).GetSafeNormal();
				Vertex.Tangent = FProcMeshTangent(Tangent, false);
				Mesh.SectionLocalBox += Vertex.Position;
			}
		}
		for (uint32 Index : {0u, 3u, 1u, 1u, 3u, 4u, 1u, 4u, 2u, 2u, 4u, 5u})
		{
			Mesh.ProcIndexBuffer.Add(Base + Index);
		}
		// The bed mask covers about two thirds of the card's width.
		// Keep the scuff and spell contacts inside the visible leaf bed.
		const float Ground = Patch.Ground(Card.Point.X / Size, Card.Point.Y / Size);
		return {FVector3f(Card.Point.X, -Card.Point.Y, Ground), Width * (bMat && Card.bBed ? 0.34f : 0.5f),
			static_cast<float>(Shape.Y), Card.Turn};
	}

	static float CrownTurn(FVector2f Absolute)
	{
		return AcAutumnRootTurn(FMath::RoundToInt(Absolute.X * 0.01f), FMath::RoundToInt(Absolute.Y * 0.01f));
	}

	FCrownSeason FCrownSeason::ForTree(FName Asset)
	{
		// Mirror AUTUMN_COLOURS in seasonal_vegetation_material.py. The
		// wetland meshes all use the same M_SwampYellowLeaves leaf master.
		static constexpr FCrownSeason Wetland{-0.23f, 0.08f};
		static const TMap<FName, FCrownSeason> Seasons = {
			{TEXT("temperate-wind-broadleaf"), {0.04f, 0.84f}},
			{TEXT("temperate-wind-broadleaf-west"), {0.04f, 0.84f}},
			{TEXT("temperate-round-broadleaf-tree"), {0.08f, 0.96f}},
			{TEXT("temperate-open-broadleaf-tree"), {0.05f, 0.28f}},
			{TEXT("temperate-twin-trunk-broadleaf"), {0.00f, 0.67f}},
			{TEXT("temperate-twin-trunk-broadleaf-east"), {0.00f, 0.67f}},
			{TEXT("temperate-small-twin-broadleaf"), {0.07f, 0.92f}},
			{TEXT("temperate-small-twin-broadleaf-east"), {0.07f, 0.92f}},
			{TEXT("temperate-marae-broadleaf"), {0.04f, 0.72f}},
			{TEXT("temperate-marae-broadleaf-west"), {0.04f, 0.72f}},
			{TEXT("temperate-green-birch"), {0.08f, 0.06f}},
			{TEXT("temperate-green-birch-east"), {0.08f, 0.06f}},
			{TEXT("temperate-autumn-birch"), {0.12f, 0.45f}},
			{TEXT("temperate-autumn-birch-east"), {0.12f, 0.45f}},
			{TEXT("temperate-forked-weeping-tree"), {-0.18f, 0.12f}},
			{TEXT("temperate-forked-weeping-tree-v1"), {-0.18f, 0.12f}},
			{TEXT("yaraq-apple-tree"), {-0.04f, 0.08f}},
			{TEXT("temperate-swamp-large-green-tree"), Wetland},
			{TEXT("temperate-swamp-large-green-tree-v1"), Wetland},
			{TEXT("temperate-swamp-yellow-tree"), Wetland},
			{TEXT("temperate-short-green-wetland"), Wetland},
			{TEXT("temperate-compact-yellow-wetland"), Wetland},
			{TEXT("temperate-compact-yellow-wetland-v1"), Wetland},
			{TEXT("temperate-low-green-wetland"), Wetland},
			{TEXT("forked-water-tree"), Wetland},
			{TEXT("forked-water-tree-v1"), Wetland},
			{TEXT("high-fan-water-tree"), Wetland},
			{TEXT("split-fan-water-tree"), Wetland},
			{TEXT("red-bole-fork-tree"), Wetland},
		};
		return Seasons.FindRef(Asset);
	}

	bool FCrownSeason::UsesInstanceVariation() const
	{
		return AcAutumnTurnRange(Copper) < 1.0f;
	}

	float FCrownSeason::LeafSupply(FVector2f Absolute, float HeightCm, float Variation) const
	{
		const float Site = AcSeasonSiteScale(Absolute.Y * 0.01f, HeightCm * 0.01f);
		const float Stage = AcAutumnCrownStage(Site, CrownTurn(Absolute), Variation, Timing, AcAutumnTurnRange(Copper));
		return AcSeasonSmoothStep(0.10f, 0.36f, Stage);
	}

	bool FCrown::CanReachCell() const
	{
		// Furthest tip plus the scatter around it. More distant crowns
		// can supply the verge, but need no slope samples or mat.
		const float Reach = Radius * 2.3f + 24.0f;
		return Root.X >= -Reach && Root.Y >= -Reach && Root.X <= Size + Reach && Root.Y <= Size + Reach;
	}

	// UV1.x bands in autumn_leaf_material.py. Loose leaves use the original
	// blade silhouette. Twigs lie flat and the sprays stand on their roots.
	enum class EDetail : uint8 { Leaf = 0, Spray = 4, Twig = 6 };

	static void AddDetail(const FPatch& Patch, FVector2f Point, EDetail Kind, float Turn,
		const FRandomStream& Random, FProcMeshSection& Mesh)
	{
		const bool bSpray = Kind == EDetail::Spray;
		const bool bTwig = Kind == EDetail::Twig;
		const FVector2f Axis = Direction(Random);
		const FVector2f Across(-Axis.Y, Axis.X);
		const float Length = bSpray ? Random.FRandRange(21.0f, 38.0f) :
			bTwig ? Random.FRandRange(29.0f, 52.0f) : Random.FRandRange(10.0f, 17.0f);
		const float Width = Length * (bSpray ? 1.14f : bTwig ? 0.50f : 0.67f);
		const float Rise = bSpray ? Length : 0.0f;
		const float Run = bSpray ? Length * Random.FRandRange(0.10f, 0.38f) : Length;
		const float Root = Patch.Ground(Point.X / Size, Point.Y / Size);
		const float Lift = bSpray ? -0.65f : Random.FRandRange(0.72f, 1.38f);
		const float Shape = static_cast<uint8>(Kind) + Random.FRand();
		const FVector2D Variation(Shape, Random.FRandRange(0.04f, 0.96f));
		const FLinearColor Straw(0.43f, 0.265f, 0.078f);
		const FLinearColor Bark(0.145f, 0.066f, 0.024f);
		const FColor Color = Kind == EDetail::Leaf ? Pigment(Turn, Random).ToFColor(false) :
			((bSpray ? Straw : Bark) * Random.FRandRange(0.48f, 0.95f)).ToFColor(false);
		const uint32 Base = Mesh.ProcVertexBuffer.Num();
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const float U = Index & 1;
			const float V = Index >> 1;
			const FVector2f Corner = Point + Across * ((U - 0.5f) * Width) + Axis * ((V - (bSpray ? 0.0f : 0.5f)) * Run);
			const float Z = bSpray ? Root + V * Rise : Patch.Ground(Corner.X / Size, Corner.Y / Size);
			FProcMeshVertex& Vertex = Mesh.ProcVertexBuffer.AddDefaulted_GetRef();
			Vertex.Position = FVector(Corner.X, -Corner.Y, Z + Lift);
			Vertex.Normal = bSpray ? FVector(-Axis.X, Axis.Y, 0.8f).GetSafeNormal() : FVector::UpVector;
			Vertex.Tangent = FProcMeshTangent(FVector(Across.X, -Across.Y, 0.0), false);
			Vertex.Color = Color;
			Vertex.UV0 = FVector2D(U, V);
			Vertex.UV1 = Variation;
			Mesh.SectionLocalBox += Vertex.Position;
		}
		for (uint32 Index : {0u, 2u, 1u, 1u, 2u, 3u})
		{
			Mesh.ProcIndexBuffer.Add(Base + Index);
		}
	}

	static const FCrown* NearestCrown(const FPatch& Patch, FVector2f Point, float& OutDistance)
	{
		const FCrown* Source = nullptr;
		float Nearest = FMath::Square(1800.0f);
		for (const FCrown& Tree : Patch.Trees)
		{
			const float Distance = (Point - Tree.Root).SizeSquared();
			if (Distance < Nearest)
			{
				Nearest = Distance;
				Source = &Tree;
			}
		}
		OutDistance = FMath::Sqrt(Nearest);
		return Source;
	}

	static int32 AddGroundDetails(const FPatch& Patch, FVector2f Local, bool bWear, FProcMeshSection& Mesh)
	{
		// A separate stream leaves the drift candidates unchanged. Only
		// crowded cells need to trade a fraction of their cards for details.
		constexpr int32 Limit = 320;
		FRandomStream Random(HashCombine(GetTypeHash(Patch.Origin.Y), GetTypeHash(Patch.Origin.X)) ^ 0x571CADu);
		auto IsTurf = [&](FVector2f Point)
		{
			if (Point.X < 0.0f || Point.Y < 0.0f || Point.X >= Size || Point.Y >= Size)
			{
				return false;
			}
			const FSample Ground = Sample(Patch, Point);
			return Ground.bLand && Ground.bTurf && Ground.Path <= 0.07f && Ground.Shelter <= 0.45f &&
				(!Patch.GroundCuts || Patch.GroundCuts->Contains(Local.X + Point.X, Local.Y + Point.Y)) &&
				(!bWear || Patch.WearStrength * Patch.Wear->Sample(Patch.Word, Local.X + Point.X, Local.Y + Point.Y) <= 0.07f);
		};
		int32 Count = 0;
		for (int32 Attempt = 0; Attempt < 720 && Count < Limit; ++Attempt)
		{
			const float East = Random.FRand() * Size;
			const FVector2f Point(East, Random.FRand() * Size);
			if (!IsTurf(Point))
			{
				continue;
			}
			float Distance = 0.0f;
			const FCrown* Source = NearestCrown(Patch, Point, Distance);
			const float Reach = 1.0f - FMath::SmoothStep(900.0f, 1800.0f, Distance);
			if (!Source || Distance < 75.0f || Random.FRand() < 1.0f - Source->Supply * Reach)
			{
				continue;
			}
			const float Turn = CrownTurn(Source->Root + Patch.Origin);
			const float Choice = Random.FRand();
			const EDetail Kind = Choice < 0.55f ? EDetail::Spray : Choice < 0.74f ? EDetail::Twig : EDetail::Leaf;
			AddDetail(Patch, Point, Kind, Turn, Random, Mesh);
			++Count;
			if (Count < Limit && Random.FRand() < 0.52f)
			{
				const FVector2f Axis = Direction(Random);
				const FVector2f Extra = Point + Axis * (Kind == EDetail::Spray ? 9.0f : Random.FRandRange(7.0f, 18.0f));
				if (IsTurf(Extra))
				{
					AddDetail(Patch, Extra, Kind == EDetail::Spray ? Kind : EDetail::Leaf, Turn, Random, Mesh);
					++Count;
				}
			}
		}
		return Count;
	}

	float ScuffLevel(TConstArrayView<FContact> Contacts, FVector3f Feet, float Visible)
	{
		// The pose is between the feet. Allow a boot's reach, but stay quiet
		// above the patch (a jump, bridge or porch) and on unrevealed cards.
		float Level = 0.0f;
		for (const FContact& Leaf : Contacts)
		{
			const FVector3f Delta = Feet - Leaf.Centre;
			if (Visible >= Leaf.Reveal && FMath::Abs(Delta.Z) < 22.0f &&
				Delta.SizeSquared2D() < FMath::Square(Leaf.Radius + 16.0f))
			{
				Level += Leaf.Radius > 10.0f ? 0.8f : 0.32f;
				if (Level >= 1.0f)
				{
					return 1.0f;
				}
			}
		}
		return Level;
	}

	float LitterLevel(TConstArrayView<FContact> Contacts, FVector3f Center, float RadiusCm, float Visible,
		float& OutTurn)
	{
		if (Visible <= 0.0f || RadiusCm <= 0.0f)
		{
			OutTurn = 0.5f;
			return 0.0f;
		}
		float Level = 0.0f;
		float TurnSum = 0.0f;
		for (const FContact& Leaf : Contacts)
		{
			const FVector3f Delta = Center - Leaf.Centre;
			if (Visible >= Leaf.Reveal && FMath::Abs(Delta.Z) < 60.0f &&
				Delta.SizeSquared2D() < FMath::Square(Leaf.Radius + RadiusCm))
			{
				const float Weight = Leaf.Radius > 10.0f ? 0.35f : 0.16f;
				Level += Weight;
				TurnSum += Leaf.Turn * Weight;
				if (Level >= 1.0f)
				{
					break;
				}
			}
		}
		OutTurn = Level > 0.0f ? TurnSum / Level : 0.5f;
		return FMath::Min(1.0f, Level);
	}

	// Solid fruit in the same seasonal draw as the loose leaves. Three
	// rings give a broad shoulder and a narrower base at 36 triangles.
	static void AddApple(FProcMeshSection& Mesh, const FVector& Centre, float Radius, float Gate)
	{
		const uint32 Base = Mesh.ProcVertexBuffer.Num();
		constexpr uint32 Sides = 6;
		const auto Vertex = [&](const FVector& Offset, const FVector& Normal)
		{
			FProcMeshVertex& Fruit = Mesh.ProcVertexBuffer.AddDefaulted_GetRef();
			Fruit.Position = Centre + Radius * Offset;
			Fruit.Normal = Normal;
			Fruit.Tangent = FProcMeshTangent(FVector(-Normal.Y, Normal.X, 0.0).GetSafeNormal(UE_SMALL_NUMBER,
				FVector::ForwardVector), false);
			// Deeper red below the shoulder, where the canopy cuts the skylight.
			const float Light = 0.77f + 0.22f * static_cast<float>(Normal.Z);
			Fruit.Color = FLinearColor((0.64f + 0.25f * Gate) * Light,
				(0.018f + 0.025f * Gate) * Light, 0.008f * Light).ToFColor(false);
			Fruit.UV1 = FVector2D(8.0, Gate);
			Mesh.SectionLocalBox += Fruit.Position;
		};
		Vertex(FVector(0, 0, -0.88), -FVector::UpVector);
		Vertex(FVector(0, 0, 0.80), FVector::UpVector);
		for (uint32 Segment = 0; Segment < Sides; ++Segment)
		{
			const float Angle = 2.0f * UE_PI * Segment / Sides;
			const FVector Radial(FMath::Cos(Angle), FMath::Sin(Angle), 0);
			Vertex(Radial * 0.70 - FVector::UpVector * 0.65, (Radial - FVector::UpVector).GetSafeNormal());
			Vertex(Radial, Radial);
			Vertex(Radial * 0.82 + FVector::UpVector * 0.64, (Radial + FVector::UpVector).GetSafeNormal());
			const uint32 A = Base + 2 + Segment * 3;
			const uint32 B = Base + 2 + ((Segment + 1) % Sides) * 3;
			Mesh.ProcIndexBuffer.Append({Base, A, B, A, A + 1, B, B, A + 1, B + 1,
				A + 1, A + 2, B + 1, B + 1, A + 2, B + 2, Base + 1, B + 2, A + 2});
		}
	}

	TArray<FContact> Build(const FPatch& Patch, FProcMeshSection& OutMesh, bool bBedsOnly)
	{
		if (Patch.Trees.IsEmpty() || (bBedsOnly && Patch.bOrchard))
		{
			return {};
		}
		// Reservoir sampling shares a dense cell between every tree and the
		// verge, even when the first few crowns alone could fill the budget.
		TArray<FLeafCard> Cards;
		const FVector2f Local(FMath::Fmod(Patch.Origin.X, Size * 8), FMath::Fmod(Patch.Origin.Y, Size * 8));
		const FAcTownWearArtifact::FBlock* Block = Patch.Wear ? Patch.Wear->Find(Patch.Word) : nullptr;
		const bool bWear = Block && !Block->Pixels.IsEmpty() && Patch.WearStrength > 0.0f;
		// Two flat details cost the same four triangles as one folded leaf. A beds-only build still counts them, so
		// its reservoir keeps exactly the full build's beds and a cell changing tier never moves one.
		FProcMeshSection DiscardedDetails;
		const int32 Details = Patch.bOrchard ? 0 :
			AddGroundDetails(Patch, Local, bWear, bBedsOnly ? DiscardedDetails : OutMesh);
		const int32 DriftLimit = MaxFoldedCards - (Details + 1) / 2;
		Cards.Reserve(DriftLimit);
		FRandomStream Random(HashCombine(GetTypeHash(Patch.Origin.X), GetTypeHash(Patch.Origin.Y)));
		FRandomStream Selection(Random.GetUnsignedInt());
		int32 Candidates = 0;
		auto PathAt = [&](FVector2f Point, const FSample& Ground)
		{
			const float Wear = bWear ? Patch.WearStrength * Patch.Wear->Sample(Patch.Word,
				Local.X + Point.X, Local.Y + Point.Y) : 0.0f;
			return FMath::Clamp(FMath::Max(Ground.Path, Wear), 0.0f, 1.0f);
		};
		// Lower fruit centres on the authored yaraq-apple-tree, in local UE
		// centimetres. Fill out those same clusters, even on rotated trees.
		static const FVector FruitSites[] = {
			{-181,-53,400}, {-243,109,424}, {296,-84,432}, {226,130,434}, {378,40,435},
			{-368,30,440}, {65,207,455}, {233,233,459}, {-14,-293,465}, {-148,-216,470},
			{50,-363,487}, {272,154,496}, {57,270,501}, {-380,51,515}, {-168,276,518},
			{225,-218,518}, {-362,-73,543}, {205,-324,550}
		};
		for (const FTransform& Tree : Patch.OrchardTrees)
		{
			const FVector Root = Tree.GetLocation();
			if (Root.X >= 0 && Root.X < Size && -Root.Y >= 0 && -Root.Y < Size)
			{
				for (const FVector& Site : FruitSites)
				{
					AddApple(OutMesh, Tree.TransformPosition(Site), Random.FRandRange(10.0f, 13.0f) *
						static_cast<float>(Tree.GetMaximumAxisScale()), Random.FRandRange(0.08f, 0.95f));
				}
			}
			// Neighbour patches agree on drop sites, each owning only its own ground.
			const FVector2f Centre(Root.X, -Root.Y);
			FRandomStream Drops(FMath::RoundToInt(CrownTurn(Centre + Patch.Origin) * 65536.0f));
			for (int32 Index = 0; Index < 6; ++Index)
			{
				const FVector2f Point = Centre + Direction(Drops) * Drops.FRandRange(95.0f, 370.0f);
				if (Point.X < 0 || Point.X >= Size || Point.Y < 0 || Point.Y >= Size ||
					(Patch.GroundCuts && !Patch.GroundCuts->Contains(Local.X + Point.X, Local.Y + Point.Y)))
				{
					continue;
				}
				const FSample Ground = Sample(Patch, Point);
				if (Ground.bLand && PathAt(Point, Ground) < 0.08f)
				{
					const float Radius = Random.FRandRange(8.0f, 10.0f);
					AddApple(OutMesh, FVector(Point.X, -Point.Y, Patch.Ground(Point.X / Size, Point.Y / Size) +
						Radius * 0.83f), Radius, Random.FRandRange(0.28f, 0.95f));
				}
			}
		}
		// The compressed beds under the crowns keep one card per square, so overlapping crowns in a stand lay one even
		// floor instead of stacking. The card nearest a crown's core wins, which leaves the dry, bright rim only at
		// the stand's outer edge (#8636).
		TArray<int32> BedSquare;
		BedSquare.Init(INDEX_NONE, BedSquares * BedSquares);
		TArray<FLeafCard> Beds;
		auto Offer = [&](FVector2f Point, float Turn, int32 Seed, bool bBed, float Rim = 0.0f, float BedScale = 1.0f)
		{
			if (Point.X < 0 || Point.Y < 0 || Point.X >= Size || Point.Y >= Size ||
				(Patch.GroundCuts && !Patch.GroundCuts->Contains(Local.X + Point.X, Local.Y + Point.Y)))
			{
				return;
			}
			const FSample Ground = Sample(Patch, Point);
			if (!Ground.bLand || (Rim > 0.0f && PathAt(Point, Ground) > 0.45f))
			{
				return;
			}
			if (bBed && Rim > 0.0f)
			{
				const int32 Square = FMath::Min(FMath::FloorToInt32(Point.X / BedSquareCm), BedSquares - 1) * BedSquares +
					FMath::Min(FMath::FloorToInt32(Point.Y / BedSquareCm), BedSquares - 1);
				int32& Held = BedSquare[Square];
				if (Held == INDEX_NONE)
				{
					Held = Beds.Add({Point, Turn, Seed, bBed, Rim, BedScale});
				}
				else if (Rim < Beds[Held].Rim)
				{
					Beds[Held] = {Point, Turn, Seed, bBed, Rim, BedScale};
				}
				return;
			}
			++Candidates;
			if (Candidates <= DriftLimit)
			{
				Cards.Add({Point, Turn, Seed, bBed, Rim, BedScale});
			}
			else if (const int32 Pick = Selection.RandRange(0, Candidates - 1); Pick < DriftLimit)
			{
				Cards[Pick] = {Point, Turn, Seed, bBed, Rim, BedScale};
			}
		};
		// Each patch sees the same tree seed across shared edges. Generate
		// its clumps first and clip only the finished leaf centres to the cell.
		for (const FCrown& Tree : Patch.Trees)
		{
			if (!Tree.CanReachCell())
			{
				continue;
			}
			const float Turn = CrownTurn(Patch.Origin + Tree.Root);
			FRandomStream Scatter(FMath::RoundToInt(Turn * 65536.0f));
			// A dark skirt, with most of the loose leaves banked along a broken
			// arc. The prevailing wind wins on level ground. On a slope the
			// same tongue reaches downhill, with one longer tip per tree.
			const FVector2f Fall = Tree.Downhill + Lee * 0.045f;
			const FVector2f Along = Fall.IsNearlyZero() ? Lee : Fall.GetSafeNormal();
			const float Hand = Scatter.FRand() < 0.5f ? -1.0f : 1.0f;
			const FVector2f Across(-Along.Y * Hand, Along.X * Hand);
			// Mature broadleaves (>= 280 cm radius) keep their full bed unchanged.
			// Smaller crowns scale clump count with crown volume (R * Scale^2, so
			// areal density falls with R instead of rising as 1/R) and shrink and
			// thin their compressed bed cards into a light scatter of loose leaves.
			const float CrownScale = FMath::Clamp(Tree.Radius / 280.0f, 0.0f, 1.0f);
			const float BedScale = FMath::Lerp(0.42f, 1.0f, CrownScale);
			const float BedReach = FMath::Lerp(0.95f, 1.37f, CrownScale);
			const float BedChance = FMath::SmoothStep(0.20f, 0.90f, CrownScale);
			const float CoreInnerCm = FMath::Lerp(10.0f, 25.0f, CrownScale);
			const float TrunkClearCm = FMath::Lerp(8.0f, 23.0f, CrownScale);
			const int32 Count = FMath::RoundToInt(0.94f * Tree.Radius * CrownScale * CrownScale * Tree.Supply);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				const bool bCore = Scatter.FRand() < 0.27f;
				const float Angle = Scatter.FRandRange(-2.42f, 2.42f);
				const FVector2f Arc = Along * FMath::Cos(Angle) + Across * FMath::Sin(Angle);
				const float Tip = FMath::SmoothStep(-0.30f, 1.25f, Angle);
				const float Radius = bCore ? Scatter.FRandRange(CoreInnerCm, FMath::Max(CoreInnerCm, 0.76f * Tree.Radius)) :
					Tree.Radius * (Scatter.FRandRange(0.48f, 1.11f) + 0.26f * Tip);
				const FVector2f Center = Tree.Root + (bCore ? Direction(Scatter) : Arc + Along * 0.25f) * Radius;
				FRandomStream Clump(Scatter.GetUnsignedInt());
				const int32 ClusterSize = Scatter.RandRange(2, 6);
				const float ScatterCm = 24.0f * CrownScale + 0.24f * Radius;
				for (int32 Leaf = 0; Leaf < ClusterSize; ++Leaf)
				{
					const FVector2f Axis = Direction(Scatter);
					const FVector2f Point = Center + Axis * Scatter.FRandRange(0.0f, ScatterCm);
					const float Distance = (Point - Tree.Root).Size();
					if (Distance > TrunkClearCm)
					{
						// Overlapping compressed leaves tint the turf up to the
						// drip line. Only loose folds escape the ragged outer edge.
						const float Fraction = Distance / Tree.Radius;
						const int32 Seed = Clump.GetUnsignedInt();
						const float BedRoll = CrownScale >= 1.0f ? 0.0f : FRandomStream(Seed ^ 0x5EED1234).FRand();
						const bool bAllowBed = Leaf == 0 ? BedRoll < BedChance : Leaf == 1 && BedRoll < BedChance * BedChance;
						const bool bBed = !Patch.bOrchard && bAllowBed && Fraction < BedReach;
						const float Rim = 0.38f + 0.62f * FMath::SmoothStep(0.12f, 0.83f, Fraction);
						Offer(Point, Patch.bOrchard ? 0.70f : Turn, Seed, bBed, Rim, BedScale);
					}
				}
			}
		}

		// A broken ribbon of leaves along the verge. Give the centre of a
		// path just a few strays. Beyond the last stand the meadow stays open.
		for (int32 Index = 0; !Patch.bOrchard && Index < 8400; ++Index)
		{
			const float East = Random.FRand() * Size;
			const FVector2f Point(East, Random.FRand() * Size);
			const FSample Ground = Sample(Patch, Point);
			if (!Ground.bLand)
			{
				continue;
			}
			const float Path = PathAt(Point, Ground);
			if (Path <= 0.0f)
			{
				continue;
			}
			float Distance = 0.0f;
			const FCrown* Source = NearestCrown(Patch, Point - Lee * 180.0f, Distance);
			const float Edge = 4.0f * Path * (1.0f - Path);
			const float Reach = 1.0f - FMath::SmoothStep(650.0f, 1800.0f, Distance);
			const float Chance = Reach * (0.79f * Edge + 0.018f * Path) * (1.0f + 0.45f * Ground.Shelter);
			if (Source && Random.FRand() < Source->Supply * FMath::Min(1.0f, Chance))
			{
				const float Turn = CrownTurn(Patch.Origin + Source->Root);
				Offer(Point, Turn, Random.GetUnsignedInt(), Edge > 0.64f);
				if (Edge > 0.5f)
				{
					const FVector2f Axis = Direction(Random);
					const FVector2f Offset = Axis * Random.FRandRange(8.0f, 35.0f);
					Offer(Point + Offset, Turn, Random.GetUnsignedInt(), false);
				}
			}
		}
		// A stand thins its floor evenly at the cap. The loose leaves take what the beds leave of the card budget.
		const int32 BedLimit = DriftLimit * MaxBedPercent / 100;
		while (Beds.Num() > BedLimit)
		{
			Beds.RemoveAtSwap(Selection.RandRange(0, Beds.Num() - 1), EAllowShrinking::No);
		}
		while (!Cards.IsEmpty() && Cards.Num() + Beds.Num() > DriftLimit)
		{
			Cards.RemoveAtSwap(Selection.RandRange(0, Cards.Num() - 1), EAllowShrinking::No);
		}
		const int32 Kept = Beds.Num() + Cards.Num();
		OutMesh.ProcVertexBuffer.Reserve(OutMesh.ProcVertexBuffer.Num() + Kept * 6);
		OutMesh.ProcIndexBuffer.Reserve(OutMesh.ProcIndexBuffer.Num() + Kept * 12);
		TArray<FContact> Contacts;
		Contacts.Reserve(Kept);
		for (const FLeafCard& Card : Beds)
		{
			Contacts.Add(AddCard(Patch, Card, OutMesh));
		}
		for (const FLeafCard& Card : Cards)
		{
			if (!bBedsOnly || Card.bBed)
			{
				Contacts.Add(AddCard(Patch, Card, OutMesh));
			}
		}
		return Contacts;
	}
}
