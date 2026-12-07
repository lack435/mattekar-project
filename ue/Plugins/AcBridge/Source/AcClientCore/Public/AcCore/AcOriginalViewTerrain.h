#pragma once

#include "AcCore/AcCoreApi.h"
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

// Original View's landscape tiles, composed at run time from the installed portal DAT the way retail's
// CPU texture merge builds them (re/wire/original-view-rendering.md "Terrain texture compositing").
// The developer bake (datpipe bake-original-view-terrain) writes the same tiles; it is the parity oracle.
namespace AcCore
{
	class FDatContainer;

	struct FDatTerrainAlphaMap
	{
		uint32_t Code = 0;
		uint32_t TexGid = 0;
	};

	struct FDatTerrainTexture
	{
		uint32_t Type = 0;
		uint32_t TexGid = 0;
		uint32_t Tiling = 0;
		uint32_t DetailTiling = 0;
		uint32_t DetailTexGid = 0;
	};

	// The region's TexMerge: the merge size and the corner, side and road alpha maps and terrain textures.
	struct FDatTexMerge
	{
		uint32_t BaseTexSize = 0;
		std::vector<FDatTerrainAlphaMap> CornerMaps;
		std::vector<FDatTerrainAlphaMap> SideMaps;
		std::vector<FDatTerrainAlphaMap> RoadMaps;
		std::vector<FDatTerrainTexture> Textures;
	};

	// Reads the TexMerge from the region record (0x13000000). A palette-shift land surface fails.
	AC_CORE_API bool DecodeDatTexMerge(const uint8_t* Bytes, size_t Size, FDatTexMerge& OutMerge);
	AC_CORE_API bool LoadDatTexMerge(const FDatContainer& Portal, FDatTexMerge& OutMerge);
	AC_CORE_API bool LoadDatTerrainDetailTexture(const FDatContainer& Portal, uint32_t TexGid,
		int32_t& OutSize, std::vector<uint8_t>& OutLevels);

	// A decoded terrain image: three bytes (R, G, B) per pixel for a colour texture, one for a mask.
	struct FTerrainImage
	{
		int32_t Width = 0;
		int32_t Height = 0;
		std::vector<uint8_t> Bytes;
	};

	// The colour textures and alpha masks a tile reads, by 0x05 ImgTex id, decoded once. Reads from the
	// portal DAT when one is given; tests add images directly. Safe to share between threads.
	class FTerrainTextures final
	{
	public:
		explicit FTerrainTextures(const FDatContainer* InPortal = nullptr) : Portal(InPortal) {}
		AC_CORE_API void AddColor(uint32_t TexGid, FTerrainImage Image);
		AC_CORE_API void AddMask(uint32_t TexGid, FTerrainImage Image);
		// Null when the texture is missing or not an A8R8G8B8 image.
		AC_CORE_API const FTerrainImage* FindColor(uint32_t TexGid);
		// Null when the mask is missing or not a complete one-byte landscape-alpha or A8 image.
		AC_CORE_API const FTerrainImage* FindMask(uint32_t TexGid);

	private:
		const FTerrainImage* Find(uint32_t TexGid, bool bMask);

		const FDatContainer* Portal = nullptr;
		std::mutex Mutex;
		std::unordered_map<uint32_t, FTerrainImage> Colors;
		std::unordered_map<uint32_t, FTerrainImage> Masks;
		std::unordered_map<uint32_t, bool> MissingColors;
		std::unordered_map<uint32_t, bool> MissingMasks;
	};

	// The tile edge for a surface code at a landscape texture detail (0 Very High .. 4 Very Low):
	// max(8, merge size >> shift) / the code's divisor, at least 8.
	AC_CORE_API int32_t OriginalViewTerrainTileSize(const FDatTexMerge& Merge, int32_t DetailPreference, uint32_t SurfaceCode);

	// Composes one tile as BGRA8 levels from TileSize down to 1x1, concatenated, with rows in the order the
	// developer bake stores them. A full-detail code (divisor 1) samples the layers at each texel centre; a
	// coarse code copies the base at source size and merges overlays by nearest mask texel. False when a
	// base texture or a terrain mask is missing, as retail's fill fails.
	AC_CORE_API bool ComposeOriginalViewTerrainTile(const FDatTexMerge& Merge, FTerrainTextures& Textures,
		uint32_t SurfaceCode, int32_t TileSize, std::vector<uint8_t>& OutLevels);
}
