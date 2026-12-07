#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/**
 * tools/world_art/olthoi_gallery_dressing.py and the per-room fit of olthoi_gallery_route_cache.add_routes
 * (#4432): the shared hive anatomy (crown and floor branches, tendrils, gills, lilac lights, the wall
 * climb, the mouth jambs and throat) along routes found on a general gallery's fitted surfaces.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** One packed gallery surface as the routes read it: the first level, decoded from its float32 encoding. */
	struct FGallerySkin
	{
		EKind Kind = EKind::Floor; // Floor, Crown or Wall
		FMesh Mesh;
		uint32 Cell = 0;
	};

	/** ramp.arc_distances: the running distance along the hits. */
	TArray<double> ArcDistances(TConstArrayView<FHit> Hits);
	/** olthoi_gallery_dressing.emit: one tube through Hits on their owners, then each owner's swap distances. */
	bool EmitTube(FOwners& Owners, const FFrame& Frame, TConstArrayView<FHit> Hits, const FString& Name, double Radius, double Seed,
		bool bTaper, bool bBuryStart, FString& OutError);

	/** olthoi_gallery_route_cache.first_level: a packed piece's first level, its float32 positions widened, no UVs or colours. */
	bool FirstLevel(const TArray<uint8>& Raw, FMesh& OutMesh);

	/** add_routes' donor: MouthB's risers, the CeilingB canopy and the canopy's bounding corners. */
	struct FRouteDonor
	{
		TArray<FMesh> Jambs;
		TArray<FMesh> Canopy;
		TArray<FVector> Corners;
		bool Load(const FFitInputs& Inputs, FString& OutError);
	};

	/**
	 * add_routes for one chamber after its template miss: entrances, dress and fit_ports. Rows are the
	 * chamber's measured rows in add_routes' order; OutOwners are dress's owners, spines or not.
	 * False where Python raises.
	 */
	bool DressGalleryRoutes(TConstArrayView<FRow> Rows, TConstArrayView<FGallerySkin> Skins, const FFitInputs& Inputs,
		const FRouteDonor& Donor, FOwners& OutOwners, FString& OutError);
}
