#include "AcCore/AcCharacterGenerationDat.h"

#include <cassert>
#include <string_view>

namespace AcCore::Tests
{
	template<typename ValueType>
	static void Append(std::vector<uint8_t>& Bytes, const ValueType& Value)
	{
		const uint8_t* Data = reinterpret_cast<const uint8_t*>(&Value);
		Bytes.insert(Bytes.end(), Data, Data + sizeof(Value));
	}

	static void Words(std::vector<uint8_t>& Bytes, std::initializer_list<uint32_t> Values)
	{
		for (uint32_t Value : Values)
		{
			Append(Bytes, Value);
		}
	}

	static void Align(std::vector<uint8_t>& Bytes)
	{
		Bytes.resize((Bytes.size() + 3u) & ~size_t{3}, 0xCC);
	}

	static void ArchiveText(std::vector<uint8_t>& Bytes, std::string_view Text)
	{
		Bytes.push_back(static_cast<uint8_t>(Text.size()));
		Bytes.insert(Bytes.end(), Text.begin(), Text.end());
	}

	static void PackedText(std::vector<uint8_t>& Bytes, std::string_view Text)
	{
		Append(Bytes, static_cast<uint16_t>(Text.size()));
		Bytes.insert(Bytes.end(), Text.begin(), Text.end());
		Align(Bytes);
	}

	static void Appearance(std::vector<uint8_t>& Bytes, bool bHasChanges = false)
	{
		Align(Bytes);
		Bytes.push_back(0x11);
		Bytes.insert(Bytes.end(), 3, bHasChanges ? 1 : 0);
		if (bHasChanges)
		{
			Append(Bytes, uint16_t{5}); // Base palette.
			Append(Bytes, uint16_t{6}); // Sub-palette.
			Bytes.insert(Bytes.end(), {2, 0});
			Bytes.push_back(3); // Part index.
			Append(Bytes, uint16_t{0x8001}); // Extended old surface.
			Append(Bytes, uint16_t{7});
			Append(Bytes, uint16_t{8}); // New surface.
			Bytes.push_back(4); // Part index.
			Append(Bytes, uint16_t{9}); // GfxObj.
		}
		Align(Bytes);
	}

	static std::vector<uint8_t> MakeCharGen()
	{
		std::vector<uint8_t> Bytes;
		Words(Bytes, {0x0E000002, 0x0E000002});
		Bytes.push_back(1);
		ArchiveText(Bytes, "Town");
		Bytes.push_back(1);
		Words(Bytes, {0x12340102});
		for (float Value : {1.0f, 2.0f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f})
		{
			Append(Bytes, Value);
		}
		Bytes.insert(Bytes.end(), {2, 1}); // Archive hash bucket index and count.
		Words(Bytes, {7}); // Heritage key.
		ArchiveText(Bytes, "Heritage");
		Words(Bytes, {20, 21, 22, 330, 50});
		Bytes.push_back(1);
		Words(Bytes, {0}); // Primary start.
		Bytes.push_back(1);
		Words(Bytes, {0xFFFFFFFF}); // Secondary start sentinel.
		Bytes.push_back(1);
		Words(Bytes, {3, 0, 6}); // Heritage skill.
		Bytes.push_back(1);
		ArchiveText(Bytes, "Profession");
		Words(Bytes, {23, 24, 55, 40, 45, 50, 70, 70});
		Bytes.push_back(1);
		Words(Bytes, {3});
		Bytes.push_back(1);
		Words(Bytes, {10});
		Bytes.insert(Bytes.end(), {2, 1});
		Words(Bytes, {2}); // Gender key.
		ArchiveText(Bytes, "Gender");
		Words(Bytes, {100, 30, 31, 32, 33, 34, 35, 36, 37});
		Appearance(Bytes, true);
		Bytes.push_back(1); // Hair palettes.
		Words(Bytes, {38});
		Bytes.push_back(1); // Hair styles.
		Words(Bytes, {39});
		Bytes.push_back(1);
		Words(Bytes, {40});
		Appearance(Bytes);
		Bytes.push_back(1); // Eye colors.
		Words(Bytes, {41});
		Bytes.push_back(1); // Eye strips.
		Words(Bytes, {42, 43});
		Appearance(Bytes);
		Appearance(Bytes, true);
		for (uint32_t Icon : {44u, 45u}) // Nose and mouth strips.
		{
			Bytes.push_back(1);
			Words(Bytes, {Icon});
			Appearance(Bytes);
		}
		for (uint32_t StartingItem : {46u, 47u, 48u, 49u})
		{
			Bytes.push_back(1);
			ArchiveText(Bytes, "Style");
			Words(Bytes, {0x10000001, StartingItem});
		}
		Bytes.push_back(1); // Clothing colors.
		Words(Bytes, {11});
		return Bytes;
	}

	static void CheckCharGen()
	{
		std::vector<uint8_t> Bytes = MakeCharGen();
		FCharacterGenerationDat Record{};
		assert(DecodeCharacterGenerationDat(Bytes.data(), Bytes.size(), Record));
		assert(Record.StartingAreas.size() == 1 && Record.StartingAreas[0].Name == "Town");
		assert(Record.StartingAreas[0].Locations[0].CellId == 0x12340102);
		assert(Record.StartingAreas[0].Locations[0].Frame.Origin.Z == 3);
		assert(Record.StartingAreas[0].Locations[0].Frame.W == 1);
		const FCreationHeritage& Heritage = Record.Heritages.at(7);
		assert(Heritage.Name == "Heritage" && Heritage.AttributeCredits == 330 && Heritage.SkillCredits == 50);
		assert(Heritage.PrimaryStartingAreas[0] == 0 && Heritage.SecondaryStartingAreas[0] == -1);
		assert(Heritage.Skills[0].SkillId == 3 && Heritage.Skills[0].Costs.Specialized == 6);
		const FCreationTemplate& Profession = Heritage.Templates[0];
		assert(Profession.Name == "Profession" && Profession.Title == 24);
		assert(Profession.Attributes[2] == 45 && Profession.Attributes[3] == 50);
		assert(Profession.TrainedSkills[0] == 3 && Profession.SpecializedSkills[0] == 10);
		const FCreationGender& Gender = Heritage.Genders.at(2);
		assert(Gender.SetupId == 30 && Gender.SkinPaletteSetId == 34);
		assert(Gender.BaseAppearance.PaletteId == 0x04000005);
		assert(Gender.BaseAppearance.Subpalettes[0].ColorCount == 2048);
		assert(Gender.BaseAppearance.Subpalettes[0].Offset == 16);
		assert(Gender.BaseAppearance.TextureChanges[0].OldTextureId == 0x05010007);
		assert(Gender.BaseAppearance.AnimationPartChanges[0].PartId == 0x01000009);
		assert(Gender.HairPaletteSetIds[0] == 38 && Gender.HairStyles[0].AlternateSetupId == 40);
		assert(Gender.HairStyles[0].bIsBald && Gender.EyePaletteIds[0] == 41);
		assert(Gender.Eyes[0].BaldAppearance.PaletteId == 0x04000005);
		assert(Gender.Noses[0].IconId == 44 && Gender.Mouths[0].IconId == 45);
		assert(Gender.Headgear[0].ClothingTableId == 0x10000001 && Gender.Footwear[0].StartingItemId == 49);
		assert(Gender.ClothingColors[0] == 11);

		for (size_t Length = 0; Length < Bytes.size(); ++Length)
		{
			Record.StartingAreas.emplace_back();
			assert(!DecodeCharacterGenerationDat(Bytes.data(), Length, Record));
			assert(Record.Heritages.empty() && Record.StartingAreas.empty());
		}
		Bytes[0] ^= 1;
		assert(!DecodeCharacterGenerationDat(Bytes.data(), Bytes.size(), Record));
	}

	static void CheckSkillTable()
	{
		std::vector<uint8_t> Bytes;
		Words(Bytes, {0x0E000004, 0x00400001, 14});
		PackedText(Bytes, "Description");
		PackedText(Bytes, "Name");
		Words(Bytes, {0x06000002, 5, 10, 3, 1, 4, 1, 2, 3, 4, 5, 6});
		for (double Value : {0.5, 1.0, 2.0})
		{
			Append(Bytes, Value);
		}
		std::map<uint32_t, FCreationSkillDefinition> Skills;
		assert(DecodeCreationSkillTableDat(Bytes.data(), Bytes.size(), Skills));
		const FCreationSkillDefinition& Skill = Skills.at(14);
		assert(Skill.Name == "Name" && Skill.Description == "Description");
		assert(Skill.Costs.Trained == 5 && Skill.Costs.Specialized == 10 && Skill.CreationUse == 1);
		for (size_t Length = 0; Length < Bytes.size(); ++Length)
		{
			Skills[14] = {};
			assert(!DecodeCreationSkillTableDat(Bytes.data(), Length, Skills) && Skills.empty());
		}
	}

	static void CheckClothingTable()
	{
		std::vector<uint8_t> Bytes;
		Words(Bytes, {0x10000001, 0x00030001, 0x02000001, 1, 0, 0x01000001, 1, 0x05000001, 0x05000002,
			0x00030002, 11, 0x06000002, 1, 1, 4, 8, 0x0F000001, 7, 0x06000003, 0});
		std::vector<uint32_t> Palettes;
		assert(DecodeCreationClothingTableDat(Bytes.data(), Bytes.size(), 0x10000001, Palettes));
		assert((Palettes == std::vector<uint32_t>{11, 7}));
		for (size_t Length = 0; Length < Bytes.size(); ++Length)
		{
			Palettes.push_back(100);
			assert(!DecodeCreationClothingTableDat(Bytes.data(), Length, 0x10000001, Palettes) && Palettes.empty());
		}
	}
}

int main()
{
	using namespace AcCore::Tests;
	CheckCharGen();
	CheckSkillTable();
	CheckClothingTable();
}
