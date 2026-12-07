#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/**
 * tools/world_art/olthoi_spine_fit.generate (the floor and crown spine network over the fitted
 * room), olthoi_wall_spine_fit (the climb joining them up the wall) and olthoi_entrance_fit
 * (the gallery jambs and throat at a reciprocal tunnel entrance), for the run-time generator.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** spine.generate followed by its owner filter, climbs included. */
	bool FitSpines(FOwners& Owners, TConstArrayView<FRow> Rows, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError);
	/**
	 * spine.generate(owners, rows, network, form, frame=Frame, fallback=Fallback) with its owner filter:
	 * Network holds the floor and crown paths (and any climbs), Preset the light preset.
	 */
	bool GenerateSpines(FOwners& Owners, TConstArrayView<FRow> Rows, const FFrame& Frame, const FJsonObject& Network,
		const FJsonObject& Preset, const FSurfaces* Fallback, const FFitInputs& Inputs, FString& OutError);
	/** olthoi_entrance_fit.extend. */
	bool FitEntrances(FOwners& Owners, TConstArrayView<FRow> Rows, const FFitInputs& Inputs, FString& OutError,
		TConstArrayView<uint32> Slopes = {});
	/** olthoi_wall_spine_fit.guide_offset. */
	double GuideOffset(TConstArrayView<FVector2D> Guide, double Height);
	/** olthoi_entrance_fit.risers: the two connected climbing tubes of a gallery mouth level. */
	bool Risers(const FMesh& Mesh, FMesh& OutMesh);

	/** olthoi_entrance_fit.yaw_point: Point turned by Yaw about Z. */
	FVector YawPoint(const FVector& Point, double Yaw);
	/** One olthoi_entrance_fit.entrances match: a hive room's mouth and its reciprocal tunnel. */
	struct FEntrance
	{
		const FRow* Room = nullptr;
		const FRow* Tunnel = nullptr;
		double Yaw = 0.0;
	};
	/** olthoi_entrance_fit.entrances: false where Python raises (an ambiguous reciprocal tunnel). */
	bool Entrances(TConstArrayView<FRow> Rows, TConstArrayView<uint32> Slopes, TArray<FEntrance>& OutMatches, FString& OutError);
	/** olthoi_entrance_fit.canopy_fits: whether the donor canopy's corners stay inside the tunnel's plan. */
	bool CanopyFits(const FEntrance& Match, TConstArrayView<FVector> Corners);
	/** olthoi_entrance_fit.fit_ports: jambs on each room owner, the throat on its tunnel's owner. */
	bool FitPorts(FOwners& Owners, TConstArrayView<FEntrance> Matches, TConstArrayView<FMesh> Jambs, TConstArrayView<FMesh> Canopy,
		FString& OutError, TConstArrayView<uint32> Slopes = {});
	/** The gallery donor from the recipe: MouthB's risers per level and the CeilingB canopy. */
	bool GalleryDonor(const FFitInputs& Inputs, TArray<FMesh>& OutJambs, TArray<FMesh>& OutCanopy, FString& OutError);
	/** olthoi_spine_fit.seat_gill: the ceiling gill at Fraction of a crown route, on that point's owner. */
	bool SeatGill(FOwners& Owners, const FFrame& Frame, double Radius, double Seed, double Fraction, double Scale,
		TConstArrayView<FHit> Points, TConstArrayView<double> Distances, FString& OutError);

	/** olthoi_wall_spine_fit.WallField: a wall charted so rays run into it. */
	class FWallField final
	{
	public:
		FVector Direction{ForceInit};
		FVector Side{ForceInit};
		double Minimum = 0.0;

		FVector Chart(const FVector& Point) const;
		FVector Unchart(const FVector& Point) const;
		void Add(uint32 Cell, const FMesh& Mesh, TFunctionRef<FVector(const FVector&)> Transform);
		/** The wall hit at (Across, Height), unset where Python raises. */
		TOptional<FHit> Sample(double Across, double Height) const;
		TOptional<FHit> Seat(const FVector& Point) const;

	private:
		FSurfaces Surfaces;
	};
}
