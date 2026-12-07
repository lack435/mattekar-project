#include "AcCore/AcOriginalViewTerrain.h"

#include <cassert>
#include <cstring>
#include <vector>

template <typename ValueType>
static void Append(std::vector<uint8_t>& Bytes, const ValueType& Value)
{
	const auto* Begin = reinterpret_cast<const uint8_t*>(&Value);
	Bytes.insert(Bytes.end(), Begin, Begin + sizeof(ValueType));
}

// A region with no sky, sound or scene parts, one terrain type and the given TexMerge tables.
static std::vector<uint8_t> MakeRegion(uint32_t PaletteShift)
{
	std::vector<uint8_t> Bytes;
	Append(Bytes, 0x13000000u);
	Append(Bytes, 0u);
	Append(Bytes, 3u);
	Bytes.insert(Bytes.end(), 4 + 32 + 256 * 4, 0); // Empty name, land defs, heights.
	Bytes.insert(Bytes.end(), 20, 0); // Calendar.
	Bytes.insert(Bytes.end(), 16, 0); // Empty year string, times, weekdays and seasons.
	Append(Bytes, 0u); // Parts.
	Append(Bytes, 1u); // One terrain type: empty name, colour, no scene types.
	Bytes.insert(Bytes.end(), 4, 0);
	Append(Bytes, 0u);
	Append(Bytes, 0u);
	Append(Bytes, PaletteShift);
	Append(Bytes, 512u); // Merge size.
	Append(Bytes, 1u); // Corner maps.
	Append(Bytes, 1u);
	Append(Bytes, 0x05000010u);
	Append(Bytes, 1u); // Side maps.
	Append(Bytes, 3u);
	Append(Bytes, 0x05000011u);
	Append(Bytes, 0u); // Road maps.
	Append(Bytes, 2u); // Terrain textures: type, texture, tiling, then eight unused words.
	for (uint32_t Type : {1u, 2u})
	{
		Append(Bytes, Type);
		Append(Bytes, 0x05000000u + Type);
		Append(Bytes, 1u);
		Bytes.insert(Bytes.end(), 32, 0);
	}
	return Bytes;
}

static AcCore::FTerrainImage Solid(int32_t Size, uint8_t Red, uint8_t Green, uint8_t Blue)
{
	AcCore::FTerrainImage Image{Size, Size, {}};
	for (int32_t Pixel = 0; Pixel < Size * Size; ++Pixel)
	{
		Image.Bytes.insert(Image.Bytes.end(), {Red, Green, Blue});
	}
	return Image;
}

// A surface code: road bits (two per corner) and terrain types in SW, SE, NE, NW order, divisor in bits 28+.
static uint32_t Code(uint32_t SouthWest, uint32_t SouthEast, uint32_t NorthEast, uint32_t NorthWest, uint32_t Divisor = 1)
{
	return (Divisor << 28) | (SouthWest << 15) | (SouthEast << 10) | (NorthEast << 5) | NorthWest;
}

int main()
{
	const std::vector<uint8_t> Region = MakeRegion(0);
	AcCore::FDatTexMerge Merge;
	assert(AcCore::DecodeDatTexMerge(Region.data(), Region.size(), Merge));
	assert(Merge.BaseTexSize == 512 && Merge.CornerMaps.size() == 1 && Merge.SideMaps.size() == 1);
	assert(Merge.Textures.size() == 2 && Merge.Textures[1].Type == 2 && Merge.Textures[1].TexGid == 0x05000002u);
	const std::vector<uint8_t> Shifted = MakeRegion(1);
	AcCore::FDatTexMerge Rejected;
	assert(!AcCore::DecodeDatTexMerge(Shifted.data(), Shifted.size(), Rejected));

	assert(AcCore::OriginalViewTerrainTileSize(Merge, 0, Code(1, 1, 1, 1)) == 512);
	assert(AcCore::OriginalViewTerrainTileSize(Merge, 2, Code(1, 1, 1, 1)) == 256);
	assert(AcCore::OriginalViewTerrainTileSize(Merge, 4, Code(1, 1, 1, 1, 4)) == 8);

	AcCore::FTerrainTextures Textures;
	Textures.AddColor(0x05000001u, Solid(4, 200, 100, 0));
	Textures.AddColor(0x05000002u, Solid(4, 0, 0, 240));
	// The SW corner mask: the overlay covers its south-west quarter (row 0 is the north edge).
	AcCore::FTerrainImage Corner{2, 2, {255, 255, 0, 255}};
	Textures.AddMask(0x05000010u, Corner);

	// One SW corner of type 2 over a type 1 base: the overlay lands in the tile's south-west quarter. Full
	// tiles are stored north row first (texture V runs south), in BGRA.
	std::vector<uint8_t> Levels;
	assert(AcCore::ComposeOriginalViewTerrainTile(Merge, Textures, Code(2, 1, 1, 1), 4, Levels));
	assert(Levels.size() == (16 + 4 + 1) * 4);
	const auto Texel = [&Levels](int32_t Row, int32_t Column) { return &Levels[(Row * 4 + Column) * 4]; };
	assert(Texel(3, 0)[0] == 240 && Texel(3, 0)[2] == 0 && Texel(3, 0)[3] == 255); // South-west: the overlay.
	assert(Texel(3, 3)[0] == 0 && Texel(3, 3)[2] == 200); // South-east: the base.
	assert(Texel(0, 0)[0] == 0 && Texel(0, 0)[1] == 100); // North-west: the base.
	// The 2x2 level averages each quarter (stored north row first); the 1x1 level averages those.
	assert(Levels[64 + 8] == 240 && Levels[64 + 8 + 2] == 0 && Levels[64] == 0);
	assert(Levels[80] == 60 && Levels[80 + 1] == 75 && Levels[80 + 2] == 150);

	// The byte mix: alpha 0 takes the overlay, 255 keeps the base, and alpha above 128 is raised by one.
	static constexpr uint8_t Cases[][2] = {{0, 240}, {255, 0}, {128, 120}, {129, 118}};
	for (const auto& [Alpha, Expected] : Cases)
	{
		AcCore::FTerrainTextures Mix;
		Mix.AddColor(0x05000001u, Solid(4, 0, 0, 0));
		Mix.AddColor(0x05000002u, Solid(4, 0, 0, 240));
		Mix.AddMask(0x05000010u, AcCore::FTerrainImage{1, 1, {Alpha}});
		assert(AcCore::ComposeOriginalViewTerrainTile(Merge, Mix, Code(2, 1, 1, 1), 1, Levels));
		assert(Levels.size() == 4 && Levels[0] == Expected);
	}

	// A coarse tile copies the base at source size into the destination pitch: a 4-wide source in an
	// 8-wide tile leaves the right half of each row empty (alpha 0) and is not row-flipped.
	assert(AcCore::ComposeOriginalViewTerrainTile(Merge, Textures, Code(1, 1, 1, 1, 4), 8, Levels));
	assert(Levels[3] == 255 && Levels[4 * 4 + 3] == 0);
	assert(Levels[(1 * 8 + 0) * 4 + 3] == 255);

	// Mip rounding: a 2x2 sum of 62 rounds up to 16; other half-integer ties round down.
	AcCore::FTerrainTextures Ties;
	AcCore::FTerrainImage Checker{2, 2, {16, 0, 0, 15, 0, 0, 15, 0, 0, 16, 0, 0}};
	Ties.AddColor(0x05000001u, Checker);
	assert(AcCore::ComposeOriginalViewTerrainTile(Merge, Ties, Code(1, 1, 1, 1), 2, Levels));
	assert(Levels[16 + 2] == 16);
	AcCore::FTerrainImage Lower{2, 2, {17, 0, 0, 16, 0, 0, 16, 0, 0, 17, 0, 0}};
	Ties.AddColor(0x05000001u, Lower);
	assert(AcCore::ComposeOriginalViewTerrainTile(Merge, Ties, Code(1, 1, 1, 1), 2, Levels));
	assert(Levels[16 + 2] == 16);

	// A missing base or a missing terrain mask fails the tile; a missing overlay texture only skips its layer.
	AcCore::FTerrainTextures Empty;
	assert(!AcCore::ComposeOriginalViewTerrainTile(Merge, Empty, Code(1, 1, 1, 1), 4, Levels));
	AcCore::FTerrainTextures NoMask;
	NoMask.AddColor(0x05000001u, Solid(4, 1, 2, 3));
	NoMask.AddColor(0x05000002u, Solid(4, 1, 2, 3));
	assert(!AcCore::ComposeOriginalViewTerrainTile(Merge, NoMask, Code(2, 1, 1, 1), 4, Levels));
	AcCore::FTerrainTextures NoOverlay;
	NoOverlay.AddColor(0x05000001u, Solid(4, 200, 100, 0));
	NoOverlay.AddMask(0x05000010u, Corner);
	assert(AcCore::ComposeOriginalViewTerrainTile(Merge, NoOverlay, Code(2, 1, 1, 1), 4, Levels));
	assert(Texel(3, 0)[2] == 200);
}
