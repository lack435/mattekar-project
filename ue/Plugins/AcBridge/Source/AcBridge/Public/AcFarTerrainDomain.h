#pragma once

#include "AcDomain.h"
#include "Math/IntPoint.h"
#include "AcFarTerrainDomain.generated.h"

class AActor;
class UAcWorldStreamer;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UProceduralMeshComponent;

/**
 * The far terrain (#4719): coarse ground past the streamed window, so distant land stands on the horizon instead
 * of the horizon ring. It draws the authored heights on every fourth vertex in the terrain types' flat colours
 * (AcFarTerrainMesh) out to the Landscape tier's far radius (AcGroundWindow::GetFarRadius), in tiles of 8x8
 * landblocks rebuilt only where the player's block, the window or the far radius changed what they draw. Ground
 * only: no objects, collision, shadows or Lumen. The weather fog reaches it (the cutoff stands past it) and the
 * horizon ring stands behind it. Hidden indoors, in portal space and out of world.
 * Registered after the world streamer, whose terrain record it reads.
 */
UCLASS()
class ACBRIDGE_API UAcFarTerrainDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Tiles holding drawn ground now. */
	int32 GetTileCount() const { return TileMeshes.Num(); }

private:
	bool EnsureRig(UWorld& World);
	void Rebuild(UWorld& World, int32 PlayerX, int32 PlayerY, int32 WindowRadius, int32 FarRadius);
	void SetVisible(bool bVisible);
	/** Push the tone (ac.FarTerrain.*) and the fade distances (the window's and the far edge) to the tiles'
	 *  material when they change. */
	void ApplyTone(int32 WindowRadius, int32 FarRadius);
	void DestroyAll();

	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer = nullptr;
	/** The tiles' one material: M_AcFarTerrain with the tone the cvars set. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<AActor> Rig = nullptr;
	/** One component a tile, at the tile's AC origin. */
	UPROPERTY(Transient)
	TMap<FIntPoint, TObjectPtr<UProceduralMeshComponent>> TileMeshes;
	/** What each tile was built for (its drawn blocks and the window edge beside it); equal means current. */
	TMap<FIntPoint, uint64> TileSignatures;
	/** The inputs of the last rebuild; -1 = none. */
	int32 BuiltPlayerX = -1;
	int32 BuiltPlayerY = -1;
	int32 BuiltWindowRadius = -1;
	int32 BuiltFarRadius = -1;
	/** The material parameters last set; -1 = none. */
	struct FTone
	{
		float Albedo = -1.0f;
		float Saturation = -1.0f;
		float Haze = -1.0f;
		float HazeDesaturation = -1.0f;
		float FadeStartCm = -1.0f;
		float FadeEndCm = -1.0f;
		bool operator==(const FTone& Other) const = default;
	};
	FTone AppliedTone;
	bool bVisible = false;
	bool bRigFailed = false;
};
