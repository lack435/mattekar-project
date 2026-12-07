#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/**
 * tools/world_art/olthoi_gallery_routes.py: sparse, surface-supported hive branches planned over
 * one kind of fitted chamber surface, in landblock centimetres (#4432). Python's caches (the
 * surfaces' rounded sample cache, the edge caches) make the order of queries part of the result,
 * so every search here asks in the order Python's lazy generators and short-circuits do.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** A Python (x, y) float tuple: ordered lexicographically, equal and hashed with -0.0 == 0.0. */
	struct FPoint2
	{
		double X = 0.0;
		double Y = 0.0;
		bool operator==(const FPoint2& Other) const { return X == Other.X && Y == Other.Y; }
		bool operator!=(const FPoint2& Other) const { return !(*this == Other); }
		bool operator<(const FPoint2& Other) const { return X < Other.X || (X == Other.X && Y < Other.Y); }
		friend uint32 GetTypeHash(const FPoint2& Point)
		{
			return HashCombine(::GetTypeHash(Point.X == 0.0 ? 0.0 : Point.X), ::GetTypeHash(Point.Y == 0.0 ? 0.0 : Point.Y));
		}
	};

	/** One portal opening's plan box between two linked cells. */
	struct FPlanBox
	{
		FPoint2 Low;
		FPoint2 High;
	};

	using FCellLinks = TMap<uint32, TSet<uint32>>;
	using FCellOpenings = TMap<TPair<uint32, uint32>, TArray<FPlanBox>>;

	/** olthoi_gallery_routes.GroundPlan: nodes are 2 m samples of the fitted surface, including its holes. */
	class FGroundPlan final
	{
	public:
		FGroundPlan(const FSurfaces& InSurfaces, EKind InKind, const FCellLinks& InLinks, const FCellOpenings& InOpenings);
		/** GroundPlan.routes: the runs of one trunk island joining as many anchors as it can. */
		TArray<TArray<FHit>> Routes(TConstArrayView<FPoint2> Anchors, double Radius);
		/** GroundPlan.smooth: the Chaikin-smoothed ribbon through Controls, empty when no pass is supported. */
		TArray<FHit> Smooth(TConstArrayView<FPoint2> Controls, double Radius);

	private:
		bool Supports(const FHit& A, const FHit& B) const;
		TArray<FHit> Hits(TConstArrayView<FPoint2> Points, double Radius);
		TArray<FPoint2> Neighbors(const FPoint2& Node);
		TArray<FPoint2> Shortest(const FPoint2& Start, const TSet<FPoint2>& Targets, const FPoint2& Guide);
		/** reachable_nodes as a lazy generator: Visit runs per yielded node and returns true to stop. */
		void ReachableNodes(const FPoint2& Point, TConstArrayView<FPoint2> Nodes, double Radius, TFunctionRef<bool(const FPoint2&)> Visit);
		TArray<TArray<FHit>> IslandRoutes(TArray<FPoint2> Tips, TConstArrayView<FPoint2> Nodes, double Radius);
		TOptional<FHit> Sample(double X, double Y) const { return Surfaces.Sample(Kind, X, Y); }

		const FSurfaces& Surfaces;
		EKind Kind = EKind::Floor;
		const FCellLinks& Links;
		const FCellOpenings& Openings;
		TMap<FPoint2, FHit> Nodes;
		/** The nodes in Python's insertion order (sorted). */
		TArray<FPoint2> NodeOrder;
		TMap<FPoint2, TArray<FPoint2>> Edges;
		TMap<TPair<FPoint2, FPoint2>, bool> ClearEdges;
	};

	/** olthoi_gallery_routes.interpolate over (x, y). */
	FPoint2 Interpolate(const FPoint2& A, const FPoint2& B, double T);
}
