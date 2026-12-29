#include "AcCore/AcCreateObject.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcObjectPalette.h"
#include "DatTestFile.h"

#include <chrono>

int main()
{
	using namespace AcCore;
	using namespace AcCoreTest;
	constexpr uint32_t Base = 0x04000001;
	constexpr uint32_t Dye = 0x04000002;
	constexpr uint32_t Other = 0x04000003;
	constexpr uint32_t Gfx = 0x01000001;
	constexpr uint32_t Solid = 0x08000001;
	constexpr uint32_t Image = 0x08000002;
	std::map<uint32_t, std::vector<uint8_t>> Records;
	for (uint32_t Id : {Base, Dye, Other})
	{
		AppendWords(Records[Id], {Id, 32});
		for (uint32_t Index = 0; Index < 32; ++Index)
		{
			AppendWords(Records[Id], {0xFF000000u | ((Id & 0xFFu) << 16) | Index});
		}
	}
	AppendWords(Records[Solid], {1, 0xFF010203, 0, 0, 0x3F800000});
	AppendWords(Records[Image], {2, 0x05000001, Base, 0, 0, 0x3F800000});
	AppendWords(Records[Image + 1], {2, 0x05000001, 0, 0, 0, 0x3F800000});
	AppendWords(Records[0x05000001], {0x05000001, 5});
	Records[0x05000001].push_back(0);
	AppendWords(Records[0x05000001], {1, 0x06000001});
	AppendWords(Records[0x06000001], {0x06000001, 6, 1, 1, 41, 1, 0, Base});
	AppendWords(Records[Gfx], {Gfx, 0});
	Records[Gfx].push_back(2); // Packed surface count.
	AppendWords(Records[Gfx], {Solid, Image});
	AppendWords(Records[Gfx + 1], {Gfx + 1, 0});
	Records[Gfx + 1].push_back(2); // Missing surface ids are not a complete prefix.
	AppendWords(Records[Gfx + 2], {Gfx + 2, 0});
	Records[Gfx + 2].push_back(1);
	AppendWords(Records[Gfx + 2], {Image + 1});
	AppendWords(Records[Other + 1], {Other + 1, 256});
	for (uint32_t Index = 0; Index < 256; ++Index)
	{
		AppendWords(Records[Other + 1], {0xFF040000u | Index});
	}
	// A player's Olthoi (#10177): a red whose two darkest shades are gray, and a silver.
	constexpr uint32_t Olthoi = 0x04001FAD;
	constexpr uint32_t Red = 0x04000010;
	constexpr uint32_t Silver = 0x04000011;
	for (uint32_t Id : {Olthoi, Red, Silver})
	{
		AppendWords(Records[Id], {Id, 2048});
		for (uint32_t Index = 0; Index < 2048; ++Index)
		{
			const uint32_t Gray = Index % 64;
			AppendWords(Records[Id], {0xFF000000u | (Id == Red && Gray > 2 ? (Gray * 2 + 16) << 16 : Gray * 0x010101u + 0x070707u)});
		}
	}
	const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
		("mattekar-palette-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(Directory);
	const std::filesystem::path Path = Directory / "client_portal.dat";
	assert(WriteMovementDat(Path, Records));
	{
		FDatContainer Portal;
		assert(Portal.Open(Path));
		const std::vector<uint32_t> Colors = ComposeObjectPalette(Portal, Base, {{Dye, 8, 16}, {Other, 16, 8}});
		assert(Colors.size() == 32);
		assert(Colors[7] == 0xFF010007u);
		assert(Colors[8] == 0xFF020008u); // Both source and destination start at offset eight.
		assert(Colors[15] == 0xFF02000Fu);
		assert(Colors[16] == 0xFF030010u); // Later overlapping range wins.
		assert(Colors[23] == 0xFF030017u);
		assert(Colors[24] == 0xFF010018u);
		assert(ComposeObjectPalette(Portal, Base, {{Dye, 24, 16}}).empty());
		assert(ComposeObjectPalette(Portal, Base, {{Other + 2, 0, 8}}).empty());
		const std::vector<uint32_t> Expanded = ComposeObjectPalette(Portal, Other + 1, {{Dye, 8, 8}});
		assert(Expanded.size() == 2048);
		assert(Expanded[7] == 0xFF040000u && Expanded[8] == 0xFF020008u && Expanded[16] == 0xFF040002u);
		const std::vector<uint32_t> Tinted = ComposeShownPalette(Portal, Olthoi, {{Red, 192, 64}});
		assert(Tinted[193] == 0xFF080000u && Tinted[194] == 0xFF090000u && Tinted[195] == 0xFF160000u);
		assert(Tinted[192] == 0xFF070707u && Tinted[191] == 0xFF464646u);
		// Another creature, another range and a colour that is gray itself stay as they are.
		for (const FSubpalette& Range : {FSubpalette{Red, 0, 192}, FSubpalette{Silver, 192, 64}})
		{
			assert(ComposeShownPalette(Portal, Olthoi, {Range}) == ComposeObjectPalette(Portal, Olthoi, {Range}));
		}
		assert(ComposeShownPalette(Portal, Silver, {{Red, 192, 64}}) == ComposeObjectPalette(Portal, Silver, {{Red, 192, 64}}));
		assert(FindDatPartPalette(Portal, Gfx) == Base);
		assert(FindDatPartPalette(Portal, Gfx + 1) == 0);
		assert(FindDatPartPalette(Portal, Gfx + 2) == Base); // Default indexed-image palette.
		assert(FindDatPartPalette(Portal, 0x02000001) == 0);
		std::vector<uint32_t> PartTextures;
		assert(FindDatPartTextures(Portal, Gfx, PartTextures) && PartTextures.size() == 1 && PartTextures[0] == 0x05000001u);
		assert(!FindDatPartTextures(Portal, Gfx + 1, PartTextures) && PartTextures.empty());
		assert(!FindDatPartTextures(Portal, 0x02000001, PartTextures) && PartTextures.empty());
	}
	std::filesystem::remove_all(Directory);
}
