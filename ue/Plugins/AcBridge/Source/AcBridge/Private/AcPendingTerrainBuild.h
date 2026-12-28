#pragma once

#include "AcWorldStreamerTerrainMeshRep.h"
#include "Async/Future.h"
#include "Engine/Texture2D.h"

// SpawnTerrainGenerated's bOutPending (#8357): non-null lets a volcanic block fill its subdivided
// mesh descriptions on a worker; it returns null with *bOutPending set until they are ready, then
// spawns the actor on a later call. Null builds synchronously (the debug neighbourhood spawn).
// One generated block between its game-thread preparation and its actor: the geometry, control
// planes and (volcanic) subdivided mesh, and the mesh descriptions filled from them. A volcanic
// block's subdivided LOD0 took ~160 ms to fill (#8357), so a streamed one fills on a worker and
// the block spawns on a later tick; the worker reads and writes only this struct.
struct FAcPendingTerrainBuild
{
	AcTerrainMeshRep::FTerrainLandblockGeometry Geometry;
	TArray<FVector> SubPos;
	TArray<FVector> SubNrm;
	TArray<FVector2D> SubUV;
	TArray<FLinearColor> SubCol;
	TArray<int32> SubTris;
	bool bSubdividedLava = false;
	bool bHasSplatControl = false;
	bool bPadded = false;
	int32 ControlPadding = 1;
	TArray<uint8> ThermalIdx;
	TArray<uint8> ThermalWt;
	int32 ThermalControlRes = 0;
	// Held alive by UAcWorldStreamer::PendingTerrainTextures while the build is pending.
	TObjectPtr<UTexture2D> IdxTex = nullptr;
	TObjectPtr<UTexture2D> WtTex = nullptr;
	AcTerrainMeshRep::FTerrainMeshDescriptions Descriptions;
	bool bDescriptionsFilled = false;
	TFuture<void> Fill;

	void FillDescriptions()
	{
		bDescriptionsFilled = AcTerrainMeshRep::PopulateTerrainMeshDescriptions(
			bSubdividedLava ? SubPos : Geometry.Positions,
			bSubdividedLava ? SubNrm : Geometry.Normals,
			bSubdividedLava ? SubUV : Geometry.UVs,
			bSubdividedLava ? SubCol : Geometry.Colors,
			bSubdividedLava ? SubTris : Geometry.Triangles,
			bSubdividedLava ? &Geometry : nullptr,
			bSubdividedLava ? 1.65f : 0.0f,
			Descriptions);
	}
};
