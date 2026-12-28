#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMeshComponent;

/** Cells of a volcanic block where none of the four volcanic surfaces can show (#9777). */
namespace AcQuietVolcanicGround
{
	inline constexpr uint64 AllCells = ~0ull;
	inline constexpr int32 FullSlot = 0;
	inline constexpr int32 QuietSlot = 1;

	/** Whether any of these control or vertex types (0-31) gets a volcanic surface. */
	bool HasVolcanicType(TConstArrayView<uint8> Types);

	/** Whether new volcanic blocks draw those cells as a mesh section of their own (ac.Terrain.SplitQuietGround). */
	bool IsSplitEnabled();

	/**
	 * One bit per cell, X * 8 + Y. The splat reads its terrain types from the 2x2 control texels around a pixel, so a
	 * cell with no volcanic type in its own texels or the ring around them has none anywhere. Zero without readable control.
	 */
	uint64 FindCells(const TArray<uint8>& ControlIdx, int32 ControlRes, int32 ControlPadding, int32 BytesPerTexel);

	inline bool Contains(uint64 Cells, const FVector2D& BlockUv)
	{
		const int32 X = FMath::Clamp(FMath::FloorToInt(BlockUv.X * 8.0), 0, 7);
		const int32 Y = FMath::Clamp(FMath::FloorToInt(BlockUv.Y * 8.0), 0, 7);
		return ((Cells >> (X * 8 + Y)) & 1ull) != 0;
	}

	/** The variant without the four surfaces, the obsidian plains and the tundra that belongs to a full volcanic ground
	 *  variant (refresh_quiet_volcanic.py), or an invalid path. */
	FSoftObjectPath FindVariantPath(const FSoftObjectPath& Full);

	/**
	 * The one place that sets a landblock's ground material. The first slot always holds Full, by which regions, water and
	 * quality changes know the block, even when every cell is quiet and nothing draws it. A block with quiet cells has a
	 * second slot, which gets the quiet variant with Full's own parameters, or Full where there is none.
	 */
	void SetMaterial(UMeshComponent& Surface, UMaterialInstanceDynamic& Full);

	/** Write a live parameter to every material the ground wears. */
	void Write(UMeshComponent& Surface, TFunctionRef<void(UMaterialInstanceDynamic&)> Writer);
}

/** Loads the quiet variants of regional grounds ahead of their use, and keeps them. */
class FAcQuietGroundLoads final
{
public:
	/** False while the variant that belongs to Full loads; then true, with OutQuiet null where Full has none. */
	bool IsLoaded(const UMaterialInterface& Full, UMaterialInterface*& OutQuiet);

private:
	TMap<FSoftObjectPath, TSharedPtr<struct FStreamableHandle>> Loads;
};
