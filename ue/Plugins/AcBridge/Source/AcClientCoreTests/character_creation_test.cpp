#include "AcCore/AcByteReader.h"
#include "AcCore/AcCharacterCreation.h"
#include "AcCore/AcCharacterGenerationDat.h"

#include <cassert>
#include <limits>

namespace AcCore::Tests
{
	static FCharacterGenerationTables MakeTables()
	{
		FCharacterGenerationTables Tables{};
		Tables.CharacterGeneration.StartingAreas = {{"Holtburg", {}}, {"Sanamar", {}}, {"Yaraq", {}}};
		FCreationGender Gender{};
		Gender.Eyes.resize(2);
		Gender.Noses.resize(2);
		Gender.Mouths.resize(2);
		Gender.HairPaletteSetIds.resize(2);
		Gender.EyePaletteIds.resize(2);
		Gender.HairStyles.resize(2);
		Gender.Headgear = Gender.Shirts = Gender.Trousers = Gender.Footwear = {{"Clothes", 0x10000001, 1}};
		FCreationHeritage Heritage{};
		Heritage.AttributeCredits = 330;
		Heritage.SkillCredits = 10;
		Heritage.PrimaryStartingAreas = {0};
		Heritage.Skills = {{3, {0, 5}}, {5, {0, 0}}};
		Heritage.Genders = {{1, Gender}, {2, Gender}};
		Heritage.Templates = {{"Profession", 0, 0, {55, 40, 50, 65, 70, 50}, {2, 3}, {4, 2}},
			{"Alternate", 0, 0, {10, 100, 50, 50, 60, 60}, {}, {}}};
		for (uint32_t Id = 1; Id <= 13; ++Id)
		{
			Tables.CharacterGeneration.Heritages.emplace(Id, Heritage);
		}
		Tables.Skills[2].Costs = {4, 8};
		Tables.Skills[3].Costs = {2, 7};
		Tables.Skills[4].Costs = {1, 3};
		Tables.Skills[5].Costs = {6, 12};
		Tables.ClothingPaletteTemplates[0x10000001] = {7, 11};
		return Tables;
	}

	static FCharacterCreation MakeChoice(const FCharacterGenerationTables& Tables)
	{
		FCharacterCreation Choice{};
		Choice.Name = "Player IV";
		Choice.Heritage = 1;
		Choice.Gender = 1;
		Choice.Template = 0;
		Choice.Shirt = {0, 7, 0.5};
		Choice.Trousers = {0, 11, 1.0};
		Choice.Footwear = {0, 7, 0.25};
		assert(ApplyCharacterCreationTemplate(Tables, Choice));
		return Choice;
	}

	static void CheckNameFormatting()
	{
		assert(FormatCharacterCreationName("aLiCE    ") == "Alice");
		assert(FormatCharacterCreationName("  alice O'NEIL--dEWoLF  XIV") == "Alice O'Neil-deWolf XIV");
		assert(FormatCharacterCreationName("mAcDONALD VanHelsing") == "MacDonald VanHelsing");
		assert(FormatCharacterCreationName("aa VII bb IX") == "Aa VII bb IX");
		assert(FormatCharacterCreationName("A2b") == "Ab");
		assert(FormatCharacterCreationName("A\xE9" "b") == "Ab");
		assert(FormatCharacterCreationName(std::string_view("A\0b", 3)).empty());
		assert(FormatCharacterCreationName(std::string(33, 'A')).empty());
	}

	static void CheckBudgets(const FCharacterGenerationTables& Tables, const FCharacterCreation& Choice)
	{
		assert(Choice.Attributes == (FCreationAttributes{55, 40, 50, 65, 70, 50}));
		assert(GetRemainingCreationAttributeCredits(330, Choice.Attributes) == 0);
		assert(Choice.Skills == (std::vector<ECreationSkill>{ECreationSkill::Undefined, ECreationSkill::Undefined,
			ECreationSkill::Trained, ECreationSkill::Trained, ECreationSkill::Specialized, ECreationSkill::Specialized}));
		assert(GetSpentCreationSkillCredits(Tables, Choice) == 7);
		FCharacterCreation Edited = Choice;
		assert(!TrySetCharacterCreationSkill(Tables, 2, ECreationSkill::Specialized, Edited));
		assert(Edited.Skills == Choice.Skills);
		assert(TrySetCharacterCreationSkill(Tables, 4, ECreationSkill::Untrained, Edited));
		assert(TrySetCharacterCreationSkill(Tables, 2, ECreationSkill::Specialized, Edited));
		assert(GetSpentCreationSkillCredits(Tables, Edited) == 8);
		assert(!TrySetCharacterCreationSkill(Tables, 100, ECreationSkill::Trained, Edited));
		assert(!TrySetCharacterCreationSkill(Tables, 2, ECreationSkill::Undefined, Edited));

		Edited.Heritage = 12;
		Edited.Template = 1;
		assert(ApplyCharacterCreationTemplate(Tables, Edited) && Edited.Template == 0);
		Edited.Template = -1;
		assert(ApplyCharacterCreationTemplate(Tables, Edited) && Edited.Template == -1);
		assert(Edited.Attributes == (FCreationAttributes{50, 50, 50, 50, 50, 50}));
		assert(Edited.Skills[3] == ECreationSkill::Trained && Edited.Skills[5] == ECreationSkill::Specialized);
		assert(GetSpentCreationSkillCredits(Tables, Edited) == 0);
		Edited.Heritage = 1;
		Edited.Template = 2;
		assert(!ApplyCharacterCreationTemplate(Tables, Edited));
		assert(Edited.Template == 2 && Edited.Attributes[0] == 50);

		FCharacterGenerationTables SmallerBudget = Tables;
		SmallerBudget.CharacterGeneration.Heritages.at(1).AttributeCredits = 299;
		Edited.Template = -1;
		assert(ApplyCharacterCreationTemplate(SmallerBudget, Edited));
		assert(Edited.Attributes == (FCreationAttributes{49, 49, 49, 49, 49, 49}));
		assert(GetRemainingCreationAttributeCredits(299, Edited.Attributes) == 5);
		SmallerBudget.CharacterGeneration.Heritages.at(1).AttributeCredits = 59;
		assert(!ApplyCharacterCreationTemplate(SmallerBudget, Edited));
		assert(Edited.Attributes[0] == 49);
	}

	static void CheckValidation(const FCharacterGenerationTables& Tables, const FCharacterCreation& Choice)
	{
		using EError = ECharacterCreationError;
		assert(ValidateCharacterCreation(Tables, Choice) == EError::None);
		const auto Check = [&](EError Expected, auto Change)
		{
			FCharacterCreation Changed = Choice;
			Change(Changed);
			assert(ValidateCharacterCreation(Tables, Changed) == Expected);
		};

		Check(EError::Heritage, [](auto& Changed) { Changed.Heritage = 0; });
		Check(EError::Heritage, [](auto& Changed) { Changed.Heritage = 14; });
		Check(EError::Heritage, [](auto& Changed) { Changed.Heritage = 4; });
		Check(EError::Gender, [](auto& Changed) { Changed.Gender = 3; });
		Check(EError::Clothing, [](auto& Changed) { Changed.Shirt.PaletteTemplateId = 8; });
		for (auto Field : {&FCharacterCreation::Eyes, &FCharacterCreation::Nose, &FCharacterCreation::Mouth,
			&FCharacterCreation::HairColor, &FCharacterCreation::EyeColor, &FCharacterCreation::HairStyle})
		{
			Check(EError::Appearance, [Field](auto& Changed) { Changed.*Field = -1; });
			Check(EError::Appearance, [Field](auto& Changed) { Changed.*Field = 2; });
		}
		Check(EError::Clothing, [](auto& Changed) { Changed.Headgear.Style = -2; });
		Check(EError::Clothing, [](auto& Changed) { Changed.Headgear.Style = 1; });
		Check(EError::None, [](auto& Changed) { Changed.Headgear.PaletteTemplateId = 0xFFFFFFFFu; });
		for (auto Field : {&FCharacterCreation::Shirt, &FCharacterCreation::Trousers, &FCharacterCreation::Footwear})
		{
			Check(EError::Clothing, [Field](auto& Changed) { (Changed.*Field).Style = -1; });
			Check(EError::Clothing, [Field](auto& Changed) { (Changed.*Field).PaletteTemplateId = 8; });
		}
		Check(EError::Clothing, [](auto& Changed) { Changed.Headgear = {0, 8, 0.0}; });
		Check(EError::None, [](auto& Changed) { Changed.Headgear = {0, 7, 0.0}; });
		Check(EError::Shade, [](auto& Changed) { Changed.Headgear.Shade = -0.01; });
		Check(EError::Shade, [](auto& Changed) { Changed.SkinShade = 1.01; });
		Check(EError::None, [](auto& Changed) { Changed.HairShade = std::numeric_limits<double>::quiet_NaN(); });
		Check(EError::AttributeRange, [](auto& Changed) { Changed.Attributes[1] = -1; });
		Check(EError::None, [](auto& Changed) { Changed.Attributes = {5, 125, 50, 50, 50, 50}; });
		Check(EError::AttributeBudget, [](auto& Changed) { ++Changed.Attributes[0]; });
		Check(EError::None, [](auto& Changed) { Changed.Attributes = {10, 100, 50, 50, 60, 59}; });
		Check(EError::SkillClasses, [](auto& Changed) { Changed.Skills[2] = static_cast<ECreationSkill>(4); });
		Check(EError::SkillBudget, [](auto& Changed) { Changed.Skills[2] = ECreationSkill::Specialized; });
		Check(EError::None, [](auto& Changed) { Changed.Skills[0] = ECreationSkill::Untrained; Changed.Skills[2] = ECreationSkill::Undefined; });
		Check(EError::None, [](auto& Changed) { Changed.Skills[0] = ECreationSkill::Trained; Changed.Skills[2] = ECreationSkill::Undefined; });
		// A template may train a skill the table lacks or prices at -1, which gives a credit rather than overspending.
		Check(EError::None, [](auto& Changed)
		{
			Changed.Skills.assign(7, ECreationSkill::Undefined);
			Changed.Skills[0] = ECreationSkill::Trained;
			Changed.Skills[1] = Changed.Skills[5] = Changed.Skills[6] = ECreationSkill::Untrained;
		});
		Check(EError::Name, [](auto& Changed) { Changed.Name.clear(); });
		Check(EError::Name, [](auto& Changed) { Changed.Name = "lowercase"; });
		Check(EError::Name, [](auto& Changed) { Changed.Name = "A" + std::string(32, 'a'); });
		Check(EError::None, [](auto& Changed) { Changed.Name = "A" + std::string(31, 'a'); });
		Check(EError::Template, [](auto& Changed) { Changed.Template = -2; });
		Check(EError::Template, [](auto& Changed) { Changed.Template = 2; });
		Check(EError::None, [](auto& Changed) { Changed.Template = -1; });
		Check(EError::StartingArea, [](auto& Changed) { Changed.StartingArea = 1; });
		Check(EError::StartingArea, [](auto& Changed) { Changed.StartingArea = 3; });
		Check(EError::None, [](auto& Changed) { Changed.StartingArea = 2; });
		Check(EError::AdminClass, [](auto& Changed) { Changed.bIsEnvoy = true; });
		Check(EError::AdminClass, [](auto& Changed) { Changed.bIsAdmin = true; });
		Check(EError::None, [](auto& Changed) { Changed.ClassId = 123; Changed.Slot = 4; });

		FCharacterCreation Extended = Choice;
		Extended.Heritage = 4;
		Extended.StartingArea = 1;
		Extended.bIsEnvoy = Extended.bIsAdmin = true;
		Extended.ClassId = 123;
		assert(ValidateCharacterCreation(Tables, Extended, {true, {123}}) == EError::None);
		assert(ValidateCharacterCreation(Tables, Extended, {true, {456}}) == EError::AdminClass);
		// A classic GDL server creates the first three heritages only, whatever expansion the account has.
		assert(ValidateCharacterCreation(Tables, Extended, {true, {123}, 3}) == EError::Heritage);
	}

	// #9049: a server's DATs may number heritages and genders its own way, disable a skill, and leave lists empty.
	static void CheckCustomTables(FCharacterGenerationTables Tables)
	{
		FCreationHeritage Heritage = Tables.CharacterGeneration.Heritages.at(1);
		FCreationGender Gender = Heritage.Genders.at(1);
		Gender.Eyes.clear();
		Gender.HairPaletteSetIds.clear();
		Gender.Headgear.clear();
		Gender.Shirts.clear();
		Gender.Trousers[0].ClothingTableId = 0x10000002; // Not in the DAT.
		Gender.ClothingColors = {11};
		Heritage.Genders = {{5, Gender}};
		Heritage.Templates[0].Attributes = {5, 125, 50, 50, 50, 50};
		Tables.CharacterGeneration.Heritages.emplace(40, Heritage);
		Tables.Skills[2].Costs = {-1, -1};
		Tables.Skills[200].Costs = {2, 4};
		FCharacterCreation Choice{};
		Choice.Name = "Alice";
		Choice.Heritage = 40;
		Choice.Gender = 5;
		Choice.Template = 0;
		Choice.Eyes = Choice.HairColor = Choice.Shirt.Style = -1;
		Choice.Trousers = {0, 0, 0.0};
		Choice.Footwear = {0, 11, 0.0};
		assert(ApplyCharacterCreationTemplate(Tables, Choice));
		assert(Choice.Skills.size() == 201 && Choice.Skills[200] == ECreationSkill::Untrained);
		Tables.CharacterGeneration.Heritages.at(40).Templates[0].TrainedSkills = {200};
		Tables.CharacterGeneration.Heritages.at(40).Templates[0].SpecializedSkills.clear();
		assert(ApplyCharacterCreationTemplate(Tables, Choice));
		assert(Choice.Skills[2] == ECreationSkill::Undefined && Choice.Skills[200] == ECreationSkill::Trained);
		assert(ValidateCharacterCreation(Tables, Choice) == ECharacterCreationError::None);
		assert(Tables.GetClothingColors(Gender, Gender.Footwear[0]) == std::vector<uint32_t>{11});
		assert(Tables.GetClothingColors(Gender, Gender.Trousers[0]).empty());
		// In the garment's own order, whatever the gender's list says.
		Gender.ClothingColors = {11, 7};
		assert(Tables.GetClothingColors(Gender, Gender.Footwear[0]) == (std::vector<uint32_t>{7, 11}));
		Gender.ClothingColors = {11};
		// An empty list has only -1, and a style with colours needs one of them.
		Choice.Eyes = 0;
		assert(ValidateCharacterCreation(Tables, Choice) == ECharacterCreationError::Appearance);
		Choice.Eyes = -1;
		Choice.Footwear.PaletteTemplateId = 0;
		assert(ValidateCharacterCreation(Tables, Choice) == ECharacterCreationError::Clothing);
	}

	static void CheckProfessionFit(FCharacterGenerationTables Tables, FCharacterCreation Choice)
	{
		Choice.Template = -1;
		assert(ApplyCharacterCreationTemplate(Tables, Choice));
		std::vector<FCreationTemplate>& Templates = Tables.CharacterGeneration.Heritages.at(Choice.Heritage).Templates;
		Templates = {Templates.front(),
			{"First", 0, 0, Choice.Attributes, {3}, {4}},
			{"Second", 0, 0, Choice.Attributes, {3}, {4}}};

		// Training a primary skill alone earns too little to classify the build.
		assert(TrySetCharacterCreationSkill(Tables, 4, ECreationSkill::Trained, Choice));
		assert(FitCharacterCreationTemplate(Tables, Choice) == 0);
		assert(TrySetCharacterCreationSkill(Tables, 4, ECreationSkill::Specialized, Choice));
		assert(FitCharacterCreationTemplate(Tables, Choice) == 1);
		Templates[1].Attributes[0] += 50;
		assert(FitCharacterCreationTemplate(Tables, Choice) == 2);
		Templates[2].TrainedSkills.push_back(90);
		assert(FitCharacterCreationTemplate(Tables, Choice) == 1);

		// With the same choices, only the fitted template and its checksum contribution change.
		assert(TrySetCharacterCreationSkill(Tables, 4, ECreationSkill::Untrained, Choice));
		const std::vector<uint8_t> Before = EncodeCharacterCreate("Acct", Choice);
		Choice.Template = FitCharacterCreationTemplate(Tables, Choice);
		assert(Choice.Template == 0);
		assert(ValidateCharacterCreation(Tables, Choice) == ECharacterCreationError::None);
		const std::vector<uint8_t> After = EncodeCharacterCreate("Acct", Choice);
		constexpr size_t TemplateOffset = 4 + 8 + 116;
		std::vector<uint8_t> Expected = Before;
		for (size_t Byte = 0; Byte < 4; ++Byte)
		{
			assert(Expected[TemplateOffset + Byte] == 0xFF);
			Expected[TemplateOffset + Byte] = 0;
		}
		// This fixture's checksum has room to increment without carrying.
		++Expected[Expected.size() - 4];
		assert(After == Expected);
	}

	static void CheckEncoding(FCharacterCreation Choice)
	{
		Choice.Heritage = 1;
		Choice.Gender = 2;
		Choice.Eyes = 3;
		Choice.Nose = 4;
		Choice.Mouth = 5;
		Choice.HairColor = 6;
		Choice.EyeColor = 7;
		Choice.HairStyle = 8;
		Choice.Headgear = {-1, 70, 0.0};
		Choice.Shirt = {9, 71, 0.25};
		Choice.Trousers = {10, 72, 0.5};
		Choice.Footwear = {11, 73, 0.75};
		Choice.SkinShade = 1.0;
		Choice.HairShade = 0.125;
		Choice.Template = -1;
		Choice.Attributes = {10, 20, 30, 40, 50, 60};
		Choice.Slot = -1;
		Choice.ClassId = 89;
		Choice.Skills = {ECreationSkill::Undefined, ECreationSkill::Trained};
		Choice.Name = "Alice";
		Choice.StartingArea = 5;
		Choice.bIsAdmin = true;
		Choice.bIsEnvoy = false;
		const std::vector<uint8_t> Bytes = EncodeCharacterCreate("Acct", Choice);
		assert(Bytes.size() == 4 + 8 + 172 + 8 + 8);
		FByteReader Reader(Bytes.data(), Bytes.size());
		uint32_t Word = 0;
		assert(Reader.ReadU32(Word) && Word == 0xF656);
		const uint8_t* Text = nullptr;
		assert(Reader.ReadBytes(8, Text));
		const uint8_t Account[] = {4, 0, 'A', 'c', 'c', 't', 0, 0};
		assert(std::memcmp(Text, Account, sizeof(Account)) == 0);
		for (uint32_t Value : {1u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u,
			0xFFFFFFFFu, 70u, 9u, 71u, 10u, 72u, 11u, 73u})
		{
			assert(Reader.ReadU32(Word) && Word == Value);
		}
		double Shade = 0;
		for (double Value : {1.0, 0.125, 0.0, 0.25, 0.5, 0.75})
		{
			assert(Reader.ReadF64(Shade) && Shade == Value);
		}
		for (uint32_t Value : {0xFFFFFFFFu, 10u, 20u, 30u, 40u, 50u, 60u, 0xFFFFFFFFu, 89u, 2u, 0u, 2u})
		{
			assert(Reader.ReadU32(Word) && Word == Value);
		}
		const uint8_t Name[] = {5, 0, 'A', 'l', 'i', 'c', 'e', 0};
		assert(Reader.ReadBytes(8, Text) && std::memcmp(Text, Name, sizeof(Name)) == 0);
		for (uint32_t Value : {5u, 1u, 0u, 274u})
		{
			assert(Reader.ReadU32(Word) && Word == Value);
		}
		assert(Reader.GetRemaining() == 0);

		const std::vector<uint8_t> Extended = EncodeCharacterCreate(std::string(0xFFFF, 'a'), Choice);
		FByteReader ExtendedReader(Extended.data(), Extended.size());
		uint16_t Length = 0;
		assert(ExtendedReader.ReadU32(Word) && Word == 0xF656);
		assert(ExtendedReader.ReadU16(Length) && Length == 0xFFFF);
		assert(ExtendedReader.ReadU32(Word) && Word == 0xFFFF);
	}
}

int main()
{
	using namespace AcCore::Tests;
	const AcCore::FCharacterGenerationTables Tables = MakeTables();
	const AcCore::FCharacterCreation Choice = MakeChoice(Tables);
	CheckNameFormatting();
	CheckBudgets(Tables, Choice);
	CheckValidation(Tables, Choice);
	CheckCustomTables(Tables);
	CheckProfessionFit(Tables, Choice);
	CheckEncoding(Choice);
}
