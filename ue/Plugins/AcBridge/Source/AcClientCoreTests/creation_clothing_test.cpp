#include "../AcClientCore/Private/AcCore/AcCreationClothing.h"
#include "AcCore/AcDatContainer.h"
#include "DatTestFile.h"

#include <chrono>

int main()
{
	using namespace AcCore;
	using namespace AcCoreTest;
	constexpr uint32_t Setup = 0x02000001;
	constexpr uint32_t Table = 0x10000001;
	constexpr uint32_t Set = 0x0F000001;
	std::map<uint32_t, std::vector<uint8_t>> Records;
	AppendWords(Records[Table], {Table, 1, Setup, 1, 3, 0x01000100, 1, 0x05000101, 0x05000102,
		1, 7, 0, 1, 1, 8, 8, Set});
	AppendWords(Records[Table + 1], {Table + 1, 1, Setup, 1, 3, 0x01000100, 0,
		1, 7, 0, 1, 1, 2040, 16, Set});
	AppendWords(Records[Table + 2], {Table + 2, 1, Setup, 1, 3, 0x01000100, 0,
		1, 7, 0, 1, 1, 8, 8, Set + 1});
	// Clothed only for the undead man's base body.
	AppendWords(Records[Table + 3], {Table + 3, 1, 0x02001A0E, 1, 3, 0x01000100, 0, 0});
	AppendWords(Records[Set], {Set, 2, 0x04000001, 0x04000002});
	const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
		("mattekar-creation-clothing-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(Directory);
	const std::filesystem::path Path = Directory / "client_portal.dat";
	assert(WriteMovementDat(Path, Records));
	{
		FDatContainer Portal;
		assert(Portal.Open(Path));
		const std::vector<FCreationClothingStyle> Styles{{"Shirt", Table, 1}};
		FObjDesc Parts;
		assert(ApplyCreationClothing(Portal, Setup, Styles, {-1, 0, 0}, Parts));
		assert(Parts.AnimationPartChanges.empty());
		Parts.AnimationPartChanges.push_back({3, 0x01000001});
		assert(ApplyCreationClothing(Portal, Setup, Styles, {0, 7, 0}, Parts));
		assert(Parts.AnimationPartChanges.size() == 1 && Parts.AnimationPartChanges[0].PartId == 0x01000100);
		assert(Parts.TextureChanges.size() == 1 && Parts.TextureChanges[0].PartIndex == 3 &&
			Parts.TextureChanges[0].NewTextureId == 0x05000102);
		// Over a garment that changes the same texture of the same part, the one put on last is seen.
		const uint32_t Changed = Parts.TextureChanges[0].OldTextureId;
		Parts.TextureChanges = {{3, Changed, 0x05000200}, {4, Changed, 0x05000200}};
		Parts.Subpalettes.clear();
		assert(ApplyCreationClothing(Portal, Setup, Styles, {0, 7, 0}, Parts));
		assert(Parts.TextureChanges.size() == 2 && Parts.TextureChanges[0].PartIndex == 4 &&
			Parts.TextureChanges[0].NewTextureId == 0x05000200 && Parts.TextureChanges[1].PartIndex == 3 &&
			Parts.TextureChanges[1].NewTextureId == 0x05000102);
		assert(Parts.Subpalettes.size() == 1 && Parts.Subpalettes[0].Offset == 8 &&
			Parts.Subpalettes[0].ColorCount == 8 && Parts.Subpalettes[0].PaletteId == 0x04000001);
		Parts = {};
		assert(ApplyCreationClothing(Portal, Setup, Styles, {0, 7, 1}, Parts));
		assert(Parts.Subpalettes[0].PaletteId == 0x04000002);
		// A selectable style without a body for this setup leaves the existing appearance intact.
		Parts.AnimationPartChanges.push_back({2, 0x01000002});
		Parts.TextureChanges.push_back({2, 0x05000001, 0x05000002});
		const FObjDesc Before = Parts;
		assert(ApplyCreationClothing(Portal, Setup + 1, Styles, {0, 7, 0}, Parts));
		assert(Parts.AnimationPartChanges.size() == Before.AnimationPartChanges.size());
		assert(Parts.AnimationPartChanges[0].PartId == Before.AnimationPartChanges[0].PartId);
		assert(Parts.AnimationPartChanges[1].PartId == Before.AnimationPartChanges[1].PartId);
		assert(Parts.TextureChanges.size() == Before.TextureChanges.size());
		assert(Parts.TextureChanges[0].NewTextureId == Before.TextureChanges[0].NewTextureId);
		assert(Parts.Subpalettes.size() == Before.Subpalettes.size());
		assert(Parts.Subpalettes[0].PaletteId == Before.Subpalettes[0].PaletteId);
		// Missing bodies do not load irrelevant palette sets or require a matching template.
		assert(ApplyCreationClothing(Portal, Setup + 1, Styles, {0, 9, 0}, Parts));
		assert(ApplyCreationClothing(Portal, Setup + 1, {{"Missing palette", Table + 2, 1}}, {0, 7, 0}, Parts));
		assert(!ApplyCreationClothing(Portal, Setup, {{"Missing palette", Table + 2, 1}}, {0, 7, 0}, Parts));
		assert(!ApplyCreationClothing(Portal, Setup, Styles, {0, 9, 0}, Parts));
		// Template 0 wears the parts and recolours nothing.
		Parts = {};
		assert(ApplyCreationClothing(Portal, Setup, Styles, {0, 0, 0}, Parts));
		assert(Parts.AnimationPartChanges.size() == 1 && Parts.TextureChanges.size() == 1 && Parts.Subpalettes.empty());
		// The undead man's other bodies wear what his base body does; an unrelated one wears nothing.
		const std::vector<FCreationClothingStyle> Undead{{"Shirt", Table + 3, 1}};
		Parts = {};
		assert(ApplyCreationClothing(Portal, 0x02001A9C, Undead, {0, 0, 0}, Parts) && Parts.AnimationPartChanges.size() == 1);
		Parts = {};
		assert(ApplyCreationClothing(Portal, 0x02001AA0, Undead, {0, 0, 0}, Parts) && Parts.AnimationPartChanges.empty());
		assert(!ApplyCreationClothing(Portal, Setup, Styles, {1, 7, 0}, Parts));
		assert(!ApplyCreationClothing(Portal, Setup, {{"Invalid", Table + 1, 1}}, {0, 7, 0}, Parts));
		assert(!ApplyCreationClothing(Portal, Setup + 1, {{"Invalid", Table + 1, 1}}, {0, 7, 0}, Parts));
	}
	std::filesystem::remove_all(Directory);
}
