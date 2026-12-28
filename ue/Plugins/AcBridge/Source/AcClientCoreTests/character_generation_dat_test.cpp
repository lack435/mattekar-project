#include "AcCore/AcCharacterCreationAppearance.h"
#include "AcCore/AcDatContainer.h"
#include "DatTestFile.h"

#include <cassert>
#include <chrono>
#include <cstdio>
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

	static std::vector<uint8_t> MakeCharGen(uint32_t HeritageId = 7, bool bHasHairStyle = true, bool bBaldHairStyle = true)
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
		Words(Bytes, {HeritageId});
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
		Bytes.push_back(bHasHairStyle ? 1 : 0);
		if (bHasHairStyle)
		{
			Words(Bytes, {39});
			Bytes.push_back(bBaldHairStyle ? 1 : 0);
			Words(Bytes, {40});
			Appearance(Bytes);
		}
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
			Words(Bytes, {0x10000001 + StartingItem - 46, StartingItem}); // Headgear, shirt, trousers, footwear.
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
		assert(Skill.MinimumLevel == 4 && Skill.Formula.Constant == 1 && Skill.Formula.FirstFactor == 2);
		assert(Skill.Formula.SecondFactor == 3 && Skill.Formula.Divisor == 4);
		assert(Skill.Formula.FirstAttribute == 5 && Skill.Formula.SecondAttribute == 6);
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

	static FCharacterCreation MakeFirstChoice(const FCharacterGenerationTables& Tables, uint32_t HeritageId, uint32_t GenderId)
	{
		const FCreationGender& Gender = *Tables.FindGender(HeritageId, GenderId);
		FCharacterCreation Choice{};
		Choice.Name = "Alice";
		Choice.Heritage = HeritageId;
		Choice.Gender = GenderId;
		Choice.Template = 0;
		const auto First = [](const auto& List) { return List.empty() ? -1 : 0; };
		Choice.Eyes = First(Gender.Eyes);
		Choice.Nose = First(Gender.Noses);
		Choice.Mouth = First(Gender.Mouths);
		Choice.HairColor = First(Gender.HairPaletteSetIds);
		Choice.EyeColor = First(Gender.EyePaletteIds);
		Choice.HairStyle = First(Gender.HairStyles);
		const auto Wear = [&](const std::vector<FCreationClothingStyle>& Styles)
		{
			FCreationClothing Clothing{First(Styles), 0, 0.0};
			if (!Styles.empty())
			{
				const std::vector<uint32_t> Colors = Tables.GetClothingColors(Gender, Styles[0]);
				Clothing.PaletteTemplateId = Colors.empty() ? 0u : Colors.front();
			}
			return Clothing;
		};
		Choice.Headgear = Wear(Gender.Headgear);
		Choice.Shirt = Wear(Gender.Shirts);
		Choice.Trousers = Wear(Gender.Trousers);
		Choice.Footwear = Wear(Gender.Footwear);
		assert(ApplyCharacterCreationTemplate(Tables, Choice));
		return Choice;
	}

	static std::map<uint32_t, std::vector<uint8_t>> MakeCreatorRecords()
	{
		std::map<uint32_t, std::vector<uint8_t>> Records;
		Records[CharacterGenerationDatId] = MakeCharGen();
		std::vector<uint8_t>& Skills = Records[CharacterSkillTableDatId];
		Words(Skills, {0x0E000004, 0x00400001, 14});
		PackedText(Skills, "Description");
		PackedText(Skills, "Name");
		Words(Skills, {0x06000002, 5, 10, 3, 1, 4, 1, 2, 3, 4, 5, 6, 0, 0, 0, 0, 0, 0});
		Words(Records[34], {34, 1, 0x04000001}); // The skin set; the hair set, 38, is missing.
		return Records;
	}

	// #9049: a clothing table and a hair palette set the DAT lacks leave the creator and the barber working.
	static void CheckMissingRecords()
	{
		const std::map<uint32_t, std::vector<uint8_t>> Records = MakeCreatorRecords();
		const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
			("mattekar-creation-missing-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		std::filesystem::create_directories(Directory);
		assert(AcCoreTest::WriteMovementDat(Directory / "client_portal.dat", Records));
		{
			FDatContainer Portal;
			assert(Portal.Open(Directory / "client_portal.dat"));
			FCharacterGenerationTables Tables;
			assert(LoadCharacterGenerationTables(Portal, Tables) && Tables.ClothingPaletteTemplates.empty());
			assert(LacksOriginalWeaponSkills(Portal));
			const FCharacterCreation Choice = MakeFirstChoice(Tables, 7, 2);
			assert(ValidateCharacterCreation(Tables, Choice) == ECharacterCreationError::None);
			uint32_t SetupId = 0;
			FBarberPreview Preview;
			assert(BuildCharacterCreationPreview(Portal, Tables, Choice, SetupId, Preview) && SetupId == 40);
			FBarberCatalog Barber;
			assert(Barber.Load(Portal, 7, 2) && Barber.GetCounts().HairColor == 1);
			FBarberAppearance Appearance;
			assert(Barber.Build({}, Appearance, Preview));
			assert(Appearance.SkinPaletteId == 0x04000001 && Appearance.HairPaletteId == 0 && Appearance.EyesPaletteId == 41);
			assert(!Barber.Build({1}, Appearance, Preview));
		}
		std::filesystem::remove_all(Directory);
	}

	// #10030: where garments dress one part, the shirt shows over the trousers and the boots over both.
	static void CheckClothingOrder()
	{
		std::map<uint32_t, std::vector<uint8_t>> Records = MakeCreatorRecords();
		const auto Garment = [&Records](uint32_t TableId, uint32_t PartIndex, uint32_t OtherPartIndex, uint32_t Model)
		{
			Words(Records[TableId], {TableId, 0x00030001, 40, 2, PartIndex, Model, 1, 0x05000001, Model + 0x04000000,
				OtherPartIndex, Model, 0, 0x00030000});
		};
		Garment(0x10000001, 16, 9, 0x01000021); // Headgear shares the chest with the shirt.
		Garment(0x10000002, 0, 9, 0x01000022);
		Garment(0x10000003, 0, 2, 0x01000023); // Trousers share the hips with the shirt and a shin with the boots.
		Garment(0x10000004, 2, 3, 0x01000024);
		const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
			("mattekar-creation-clothing-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		std::filesystem::create_directories(Directory);
		assert(AcCoreTest::WriteMovementDat(Directory / "client_portal.dat", Records));
		{
			FDatContainer Portal;
			FCharacterGenerationTables Tables;
			assert(Portal.Open(Directory / "client_portal.dat") && LoadCharacterGenerationTables(Portal, Tables));
			uint32_t SetupId = 0;
			FBarberPreview Preview;
			assert(BuildCharacterCreationPreview(Portal, Tables, MakeFirstChoice(Tables, 7, 2), SetupId, Preview));
			const auto ModelOn = [&Preview](uint8_t PartIndex)
			{
				uint32_t Model = 0;
				for (const FAnimationPartChange& Change : Preview.Parts.AnimationPartChanges)
				{
					Model = Change.PartIndex == PartIndex ? Change.PartId : Model;
				}
				return Model;
			};
			assert(ModelOn(16) == 0x01000021 && ModelOn(9) == 0x01000022);
			assert(ModelOn(0) == 0x01000022 && ModelOn(2) == 0x01000024);
			uint32_t HipTexture = 0;
			for (const FTextureMapChange& Change : Preview.Parts.TextureChanges)
			{
				HipTexture = Change.PartIndex == 0 ? Change.NewTextureId : HipTexture;
			}
			assert(HipTexture == 0x05000022);
		}
		std::filesystem::remove_all(Directory);
	}

	// #9049: a body with no hair styles keeps the hair, head and body the server sent, and its body option still works.
	static void CheckBarberWithoutHairStyles()
	{
		constexpr uint32_t WithFlame = 0x02001A9D;
		constexpr uint32_t WithoutFlame = 0x02001A96;
		std::map<uint32_t, std::vector<uint8_t>> Records;
		Records[CharacterGenerationDatId] = MakeCharGen(11, false);
		Words(Records[34], {34, 1, 0x04000001});
		const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
			("mattekar-barber-no-hair-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		std::filesystem::create_directories(Directory);
		assert(AcCoreTest::WriteMovementDat(Directory / "client_portal.dat", Records));
		{
			FDatContainer Portal;
			FBarberCatalog Barber;
			assert(Portal.Open(Directory / "client_portal.dat") && Barber.Load(Portal, 11, 2));
			assert(Barber.GetCounts().HairStyle == 0 && Barber.HasBodyOption());
			const auto SetupFor = [&Barber](uint32_t ServerSetup, bool bBodyOption)
			{
				FBarberAppearance Server;
				Server.SetupId = ServerSetup;
				Server.HeadObjectId = 0x01000123;
				Server.Hair.TextureId = 0x05000123;
				FBarberLook Look = Barber.Resolve(Server);
				Look.bBodyOption = bBodyOption;
				FBarberAppearance Appearance;
				FBarberPreview Preview;
				assert(Barber.Build(Look, Appearance, Preview));
				Barber.KeepUnoffered(Look, Server, Appearance);
				assert(Appearance.HeadObjectId == Server.HeadObjectId && Appearance.Hair.TextureId == Server.Hair.TextureId);
				return Appearance.SetupId;
			};
			assert(SetupFor(0x02000123, false) == 0x02000123);
			assert(SetupFor(WithFlame, false) == WithFlame && SetupFor(WithFlame, true) == WithoutFlame);
			assert(SetupFor(WithoutFlame, true) == WithoutFlame && SetupFor(WithoutFlame, false) == WithFlame);
		}
		std::filesystem::remove_all(Directory);
	}

	static void AppendObjDescLayer(std::vector<uint8_t>& Bytes, uint8_t PartIndex, uint16_t PartId,
		uint16_t OldTexture, uint16_t NewTexture)
	{
		Align(Bytes);
		Bytes.push_back(0x11);
		Bytes.push_back(0); // Subpalettes.
		Bytes.push_back(OldTexture ? 1 : 0); // Texture changes.
		Bytes.push_back(PartId ? 1 : 0); // Animation part changes.
		if (OldTexture)
		{
			Bytes.push_back(PartIndex);
			Append(Bytes, OldTexture);
			Append(Bytes, NewTexture);
		}
		if (PartId)
		{
			Bytes.push_back(PartIndex);
			Append(Bytes, PartId);
		}
		Align(Bytes);
	}

	// #9153: unmatched server appearance fields stay preserved in both FinishBarber and the preview until edited.
	static void CheckBarberPreservesUnmatched()
	{
		std::vector<uint8_t> CharGen;
		Words(CharGen, {0x0E000002, 0x0E000002});
		CharGen.push_back(1);
		ArchiveText(CharGen, "Town");
		CharGen.push_back(1);
		Words(CharGen, {0x12340102});
		for (float Value : {1.0f, 2.0f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f})
		{
			Append(CharGen, Value);
		}
		CharGen.insert(CharGen.end(), {2, 1});
		Words(CharGen, {7u});
		ArchiveText(CharGen, "Heritage");
		Words(CharGen, {20, 21, 22, 330, 50});
		CharGen.push_back(1);
		Words(CharGen, {0});
		CharGen.push_back(1);
		Words(CharGen, {0xFFFFFFFF});
		CharGen.push_back(1);
		Words(CharGen, {3, 0, 6});
		CharGen.push_back(1);
		ArchiveText(CharGen, "Profession");
		Words(CharGen, {23, 24, 55, 40, 45, 50, 70, 70});
		CharGen.push_back(1);
		Words(CharGen, {3});
		CharGen.push_back(1);
		Words(CharGen, {10});
		CharGen.insert(CharGen.end(), {2, 1});
		Words(CharGen, {2u});
		ArchiveText(CharGen, "Gender");
		Words(CharGen, {100, 0x02000030, 31, 32, 33, 34, 35, 36, 37});
		Appearance(CharGen, true);
		CharGen.push_back(2); // Hair palettes.
		Words(CharGen, {38, 39});
		CharGen.push_back(2); // Two hair styles.
		Words(CharGen, {40});
		CharGen.push_back(0);
		Words(CharGen, {0x02000040});
		AppendObjDescLayer(CharGen, 0x10, 0x0010, 0x0100, 0x0101);
		Words(CharGen, {41});
		CharGen.push_back(0);
		Words(CharGen, {0x02000041});
		AppendObjDescLayer(CharGen, 0x10, 0x0011, 0x0100, 0x0102);
		CharGen.push_back(2); // Two eye colors.
		Words(CharGen, {0x04000041, 0x04000042});
		CharGen.push_back(2); // Two eye strips.
		Words(CharGen, {42, 43});
		AppendObjDescLayer(CharGen, 0x10, 0, 0x0200, 0x0201);
		AppendObjDescLayer(CharGen, 0x10, 0, 0x0200, 0x0211);
		Words(CharGen, {44, 45});
		AppendObjDescLayer(CharGen, 0x10, 0, 0x0200, 0x0202);
		AppendObjDescLayer(CharGen, 0x10, 0, 0x0200, 0x0212);
		CharGen.push_back(2); // Two nose strips.
		Words(CharGen, {46});
		AppendObjDescLayer(CharGen, 0x10, 0, 0x0300, 0x0301);
		Words(CharGen, {47});
		AppendObjDescLayer(CharGen, 0x10, 0, 0x0300, 0x0302);
		CharGen.push_back(2); // Two mouth strips.
		Words(CharGen, {48});
		AppendObjDescLayer(CharGen, 0x10, 0, 0x0400, 0x0401);
		Words(CharGen, {49});
		AppendObjDescLayer(CharGen, 0x10, 0, 0x0400, 0x0402);
		for (uint32_t StartingItem : {50u, 51u, 52u, 53u})
		{
			CharGen.push_back(1);
			ArchiveText(CharGen, "Style");
			Words(CharGen, {0x10000001, StartingItem});
		}
		CharGen.push_back(1);
		Words(CharGen, {11});

		std::map<uint32_t, std::vector<uint8_t>> Records;
		Records[CharacterGenerationDatId] = std::move(CharGen);
		Words(Records[34], {34, 2, 0x04000010, 0x04000011});
		Words(Records[38], {38, 2, 0x04000020, 0x04000021});
		Words(Records[39], {39, 2, 0x04000030, 0x04000031});

		const std::filesystem::path Directory = std::filesystem::temp_directory_path() /
			("mattekar-barber-unmatched-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		std::filesystem::create_directories(Directory);
		assert(AcCoreTest::WriteMovementDat(Directory / "client_portal.dat", Records));
		{
			FDatContainer Portal;
			FBarberCatalog Barber;
			assert(Portal.Open(Directory / "client_portal.dat") && Barber.Load(Portal, 7, 2));

			FBarberAppearance Server{};
			Server.BasePaletteId = 0x04000905;
			Server.HeadObjectId = 0x01000999;
			Server.Hair = {0x05000901, 0x05000100};
			Server.Eyes = {0x05000902, 0x05000200};
			Server.Nose = {0x05000903, 0x05000300};
			Server.Mouth = {0x05000904, 0x05000400};
			Server.SkinPaletteId = 0x04000910;
			Server.HairPaletteId = 0x04000920;
			Server.EyesPaletteId = 0x04000930;
			Server.SetupId = 0x02000999;

			uint32_t Unmatched = 0;
			FBarberLook Look = Barber.Resolve(Server, &Unmatched);
			const uint32_t AllFields = BarberField::HairStyle | BarberField::Eyes | BarberField::Nose |
				BarberField::Mouth | BarberField::SkinPalette | BarberField::HairPalette | BarberField::EyePalette;
			assert(Unmatched == AllFields);

			const auto HasPart = [](const FObjDesc& Parts, uint32_t PartId)
			{
				for (const FAnimationPartChange& Change : Parts.AnimationPartChanges)
				{
					if (Change.PartId == PartId)
					{
						return true;
					}
				}
				return false;
			};
			const auto HasTexture = [](const FObjDesc& Parts, uint32_t OldId, uint32_t NewId)
			{
				for (const FTextureMapChange& Change : Parts.TextureChanges)
				{
					if (Change.OldTextureId == OldId && Change.NewTextureId == NewId)
					{
						return true;
					}
				}
				return false;
			};
			const auto HasSubpalette = [](const FObjDesc& Parts, uint32_t PaletteId, uint16_t Offset)
			{
				for (const FSubpalette& Sub : Parts.Subpalettes)
				{
					if (Sub.PaletteId == PaletteId && Sub.Offset == Offset)
					{
						return true;
					}
				}
				return false;
			};

			FBarberAppearance Built{};
			FBarberPreview Preview{};
			assert(Barber.Build(Look, Built, Preview, &Server, Unmatched));
			assert(Built.BasePaletteId == Server.BasePaletteId && Preview.Parts.PaletteId == Server.BasePaletteId);
			assert(Built.SetupId == Server.SetupId && Built.HeadObjectId == Server.HeadObjectId);
			assert(Built.Hair.TextureId == Server.Hair.TextureId && Built.Eyes.TextureId == Server.Eyes.TextureId);
			assert(Built.Nose.TextureId == Server.Nose.TextureId && Built.Mouth.TextureId == Server.Mouth.TextureId);
			assert(Built.SkinPaletteId == Server.SkinPaletteId && Built.HairPaletteId == Server.HairPaletteId &&
				Built.EyesPaletteId == Server.EyesPaletteId);
			assert(HasPart(Preview.Parts, Server.HeadObjectId));
			assert(!HasPart(Preview.Parts, 0x01000010));
			assert(HasTexture(Preview.Parts, Server.Hair.DefaultTextureId, Server.Hair.TextureId));
			assert(HasTexture(Preview.Parts, Server.Eyes.DefaultTextureId, Server.Eyes.TextureId));
			assert(HasTexture(Preview.Parts, Server.Nose.DefaultTextureId, Server.Nose.TextureId));
			assert(HasTexture(Preview.Parts, Server.Mouth.DefaultTextureId, Server.Mouth.TextureId));
			assert(HasSubpalette(Preview.Parts, Server.SkinPaletteId, 0));
			assert(HasSubpalette(Preview.Parts, Server.HairPaletteId, 192));
			assert(HasSubpalette(Preview.Parts, Server.EyesPaletteId, 256));

			// Edit only Eyes: Eyes updates to catalog choice 1 while every other unmatched field stays preserved.
			Look.Eyes = 1;
			uint32_t Preserved = Unmatched & ~BarberField::Eyes;
			assert(Barber.Build(Look, Built, Preview, &Server, Preserved));
			assert(Built.Eyes.TextureId == 0x05000202 && Built.Eyes.DefaultTextureId == 0x05000200);
			assert(Built.HeadObjectId == Server.HeadObjectId && Built.Hair.TextureId == Server.Hair.TextureId);
			assert(Built.Nose.TextureId == Server.Nose.TextureId && Built.Mouth.TextureId == Server.Mouth.TextureId);
			assert(Built.SkinPaletteId == Server.SkinPaletteId && Built.HairPaletteId == Server.HairPaletteId &&
				Built.EyesPaletteId == Server.EyesPaletteId && Built.SetupId == Server.SetupId);
			assert(HasTexture(Preview.Parts, 0x05000200, 0x05000202));
			assert(!HasTexture(Preview.Parts, Server.Eyes.DefaultTextureId, Server.Eyes.TextureId));
			assert(HasPart(Preview.Parts, Server.HeadObjectId));
			assert(HasTexture(Preview.Parts, Server.Nose.DefaultTextureId, Server.Nose.TextureId));
			assert(HasSubpalette(Preview.Parts, Server.SkinPaletteId, 0));

			// Edit HairStyle as well: hair/head/setup update while nose, mouth and palettes remain preserved.
			Look.HairStyle = 1;
			Preserved &= ~BarberField::HairStyle;
			assert(Barber.Build(Look, Built, Preview, &Server, Preserved));
			assert(Built.BasePaletteId == Server.BasePaletteId && Preview.Parts.PaletteId == Server.BasePaletteId);
			assert(Built.HeadObjectId == 0x01000011 && Built.Hair.TextureId == 0x05000102 && Built.SetupId == 0x02000041);
			assert(Built.Nose.TextureId == Server.Nose.TextureId && Built.Mouth.TextureId == Server.Mouth.TextureId);
			assert(Built.SkinPaletteId == Server.SkinPaletteId && Built.HairPaletteId == Server.HairPaletteId &&
				Built.EyesPaletteId == Server.EyesPaletteId);
			assert(HasPart(Preview.Parts, 0x01000011));
			assert(HasTexture(Preview.Parts, 0x05000100, 0x05000102));
			assert(HasTexture(Preview.Parts, Server.Mouth.DefaultTextureId, Server.Mouth.TextureId));
		}
		std::filesystem::remove_all(Directory);

		// Heritages 6, 12, and 13 normally send no hair texture; a custom non-zero hair texture must be preserved.
		std::map<uint32_t, std::vector<uint8_t>> OlthoiRecords;
		OlthoiRecords[CharacterGenerationDatId] = MakeCharGen(12, true, false);
		Words(OlthoiRecords[34], {34, 1, 0x04000001});
		Words(OlthoiRecords[38], {38, 1, 0x04000002});
		const std::filesystem::path OlthoiDirectory = std::filesystem::temp_directory_path() /
			("mattekar-barber-olthoi-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		std::filesystem::create_directories(OlthoiDirectory);
		assert(AcCoreTest::WriteMovementDat(OlthoiDirectory / "client_portal.dat", OlthoiRecords));
		{
			FDatContainer Portal;
			FBarberCatalog Barber;
			assert(Portal.Open(OlthoiDirectory / "client_portal.dat") && Barber.Load(Portal, 12, 2));

			FBarberAppearance Standard{};
			Standard.BasePaletteId = 0x04000905;
			Standard.HeadObjectId = 0;
			Standard.Hair = {0, 0};
			Standard.SkinPaletteId = 0x04000001;
			Standard.HairPaletteId = 0x04000002;
			Standard.EyesPaletteId = 41;
			Standard.SetupId = 40;
			uint32_t StandardUnmatched = 0;
			(void)Barber.Resolve(Standard, &StandardUnmatched);
			assert((StandardUnmatched & BarberField::HairStyle) == 0);

			FBarberAppearance Custom = Standard;
			Custom.Hair = {0x05000999, 0x05000100};
			uint32_t CustomUnmatched = 0;
			const FBarberLook CustomLook = Barber.Resolve(Custom, &CustomUnmatched);
			assert((CustomUnmatched & BarberField::HairStyle) != 0);
			FBarberAppearance Built{};
			FBarberPreview Preview{};
			assert(Barber.Build(CustomLook, Built, Preview, &Custom, CustomUnmatched));
			assert(Built.Hair.TextureId == Custom.Hair.TextureId && Built.Hair.DefaultTextureId == Custom.Hair.DefaultTextureId);
			assert(Built.BasePaletteId == Custom.BasePaletteId && Preview.Parts.PaletteId == Custom.BasePaletteId);
			bool bHasCustomHairTex = false;
			for (const FTextureMapChange& Change : Preview.Parts.TextureChanges)
			{
				if (Change.OldTextureId == Custom.Hair.DefaultTextureId && Change.NewTextureId == Custom.Hair.TextureId)
				{
					bHasCustomHairTex = true;
				}
			}
			assert(bHasCustomHairTex);
		}
		std::filesystem::remove_all(OlthoiDirectory);
	}

	// Optional local check on installed DATs: every body they offer can be made and shown.
	static void CheckInstalled(const std::filesystem::path& Directory)
	{
		FDatContainer Portal;
		FCharacterGenerationTables Tables;
		assert(Portal.Open(Directory / "client_portal.dat") && LoadCharacterGenerationTables(Portal, Tables));
		for (const auto& [HeritageId, Heritage] : Tables.CharacterGeneration.Heritages)
		{
			for (const auto& [GenderId, Gender] : Heritage.Genders)
			{
				FCharacterCreation Choice = MakeFirstChoice(Tables, HeritageId, GenderId);
				const ECharacterCreationError Error = ValidateCharacterCreation(Tables, Choice, {true, {}});
				size_t Shown = 0;
				for (size_t Hair = 0; Hair < Gender.HairStyles.size(); ++Hair)
				{
					Choice.HairStyle = static_cast<int32_t>(Hair);
					uint32_t SetupId = 0;
					FBarberPreview Preview;
					Shown += BuildCharacterCreationPreview(Portal, Tables, Choice, SetupId, Preview);
				}
				std::printf("%u/%u %s: error %d, %zu of %zu hair styles shown\n", HeritageId, GenderId,
					Heritage.Name.c_str(), static_cast<int>(Error), Shown, Gender.HairStyles.size());
				assert(Error == ECharacterCreationError::None && Shown == Gender.HairStyles.size());
			}
		}
	}

	// What a classic GDL server refuses a new character for: a skill trained that its table lacks, more than 50
	// credits, more than 330 attribute points.
	static void CheckClassicTemplates(const std::filesystem::path& Path)
	{
		FDatContainer Portal;
		FCharacterGenerationTables Tables;
		assert(Portal.Open(Path) && LoadCharacterGenerationTables(Portal, Tables) && !LacksOriginalWeaponSkills(Portal));
		for (uint32_t HeritageId = 1; HeritageId <= 3; ++HeritageId)
		{
			const FCreationHeritage& Heritage = *Tables.FindHeritage(HeritageId);
			for (int32_t Template = -1; Template < static_cast<int32_t>(Heritage.Templates.size()); ++Template)
			{
				FCharacterCreation Choice = MakeFirstChoice(Tables, HeritageId, 1);
				Choice.Template = Template;
				assert(ApplyCharacterCreationTemplate(Tables, Choice));
				for (uint32_t Skill = 0; Skill < Choice.Skills.size(); ++Skill)
				{
					assert(Choice.Skills[Skill] < ECreationSkill::Trained || Tables.Skills.count(Skill));
				}
				const uint32_t Spent = GetSpentCreationSkillCredits(Tables, Choice);
				assert(Spent <= 50 && GetRemainingCreationAttributeCredits(330, Choice.Attributes) >= 0);
				std::printf("%s %s: %u credits\n", Heritage.Name.c_str(),
					Template < 0 ? "no template" : Heritage.Templates[Template].Name.c_str(), Spent);
			}
		}
	}
}

int main(int ArgumentCount, char** Arguments)
{
	using namespace AcCore::Tests;
	CheckCharGen();
	CheckSkillTable();
	CheckClothingTable();
	CheckMissingRecords();
	CheckClothingOrder();
	CheckBarberWithoutHairStyles();
	CheckBarberPreservesUnmatched();
	if (ArgumentCount == 2)
	{
		CheckInstalled(Arguments[1]);
	}
	if (ArgumentCount == 3 && std::string_view(Arguments[1]) == "--classic")
	{
		CheckClassicTemplates(Arguments[2]);
	}
}
