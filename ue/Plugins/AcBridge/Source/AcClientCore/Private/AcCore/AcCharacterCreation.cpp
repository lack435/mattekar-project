// Engine-free. Implements the choices and credits in re/wire/character-creation.md.
#include "AcCore/AcCharacterCreation.h"

#include "AcCore/AcCharacterGenerationDat.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace AcCore
{
	static bool IsCreationNameLetter(unsigned char Byte)
	{
		return (Byte >= 'A' && Byte <= 'Z') || (Byte >= 'a' && Byte <= 'z');
	}

	static bool IsCreationNameSeparator(char Byte)
	{
		return Byte == ' ' || Byte == '\'' || Byte == '-';
	}

	static char LowerCreationNameLetter(char Byte)
	{
		return Byte >= 'A' && Byte <= 'Z' ? static_cast<char>(Byte + ('a' - 'A')) : Byte;
	}

	static bool KeepCreationNameByte(unsigned char Previous, unsigned char Byte, unsigned char Next)
	{
		const bool bPreviousLetter = IsCreationNameLetter(Previous) || Previous >= 0x80;
		const bool bNextLetter = IsCreationNameLetter(Next) || Next >= 0x80;
		switch (Byte)
		{
		case ' ':
			return Previous != 0 && Previous != ' ' && Next != 0;
		case '\'':
			return Previous != 0 && Previous != '\'' && (bPreviousLetter || bNextLetter);
		case '-':
			return bPreviousLetter && (bNextLetter || Next == '-');
		default:
			return IsCreationNameLetter(Byte);
		}
	}

	std::string FormatCharacterCreationName(std::string_view Name)
	{
		if (Name.size() > MaximumCharacterNameBytes || Name.find('\0') != std::string_view::npos)
		{
			return {};
		}
		while (!Name.empty() && Name.back() == ' ')
		{
			Name.remove_suffix(1);
		}
		std::string Formatted;
		Formatted.reserve(Name.size());
		for (size_t Index = 0; Index < Name.size(); ++Index)
		{
			const unsigned char Previous = Index > 0 ? static_cast<unsigned char>(Name[Index - 1]) : 0;
			const unsigned char Next = Index + 1 < Name.size() ? static_cast<unsigned char>(Name[Index + 1]) : 0;
			if (KeepCreationNameByte(Previous, static_cast<unsigned char>(Name[Index]), Next))
			{
				Formatted.push_back(Name[Index]);
			}
		}

		enum class ELetterCase { Upper, Lower, Original };
		std::array<ELetterCase, MaximumCharacterNameBytes> LetterCases{};
		LetterCases.fill(ELetterCase::Lower);
		LetterCases[0] = ELetterCase::Upper;
		constexpr std::string_view Prefixes[] = {"de", "di", "du", "fitz", "la", "le", "mac", "mc", "van", "von"};
		for (size_t Index = 0; Index < Formatted.size(); ++Index)
		{
			if (Index > 0 && !IsCreationNameSeparator(Formatted[Index - 1]))
			{
				continue;
			}
			if (Index > 0)
			{
				LetterCases[Index] = ELetterCase::Original;
			}
			for (const std::string_view Prefix : Prefixes)
			{
				const size_t AfterPrefix = Index + Prefix.size();
				if (AfterPrefix < Formatted.size() &&
					std::equal(Prefix.begin(), Prefix.end(), Formatted.begin() + Index,
						[](char Letter, char Input) { return Letter == LowerCreationNameLetter(Input); }))
				{
					LetterCases[AfterPrefix] = ELetterCase::Original;
					break;
				}
			}
		}

		for (size_t Start = 0; Start < Formatted.size();)
		{
			const size_t End = Formatted.find_first_of(" '-", Start);
			const std::string_view Word = std::string_view(Formatted).substr(Start, End - Start);
			if (Word.find_first_not_of("IVX") != std::string_view::npos)
			{
				for (size_t Index = Start; Index < Start + Word.size(); ++Index)
				{
					char& Letter = Formatted[Index];
					if (LetterCases[Index] == ELetterCase::Lower)
					{
						Letter = LowerCreationNameLetter(Letter);
					}
					else if (LetterCases[Index] == ELetterCase::Upper && Letter >= 'a' && Letter <= 'z')
					{
						Letter = static_cast<char>(Letter - ('a' - 'A'));
					}
				}
			}
			if (End == std::string::npos)
			{
				break;
			}
			Start = End + 1;
		}
		return Formatted;
	}

	int64_t GetRemainingCreationAttributeCredits(uint32_t Budget, const FCreationAttributes& Attributes)
	{
		return Budget - std::accumulate(Attributes.begin(), Attributes.end(), int64_t{0});
	}

	static int32_t GetCreationSkillPrice(FCreationSkillCosts Costs, ECreationSkill Level)
	{
		switch (Level)
		{
		case ECreationSkill::Trained:
			return Costs.Trained;
		case ECreationSkill::Specialized:
			return Costs.Specialized;
		default:
			return 0;
		}
	}

	uint32_t GetSpentCreationSkillCredits(const FCharacterGenerationTables& Tables, const FCharacterCreation& Choice)
	{
		uint32_t Spent = 0;
		for (size_t Index = 0; Index < Choice.Skills.size(); ++Index)
		{
			const ECreationSkill Level = Choice.Skills[Index];
			if (Level == ECreationSkill::Trained || Level == ECreationSkill::Specialized)
			{
				Spent += static_cast<uint32_t>(GetCreationSkillPrice(
					Tables.GetSkillCosts(Choice.Heritage, static_cast<uint32_t>(Index)), Level));
			}
		}
		return Spent;
	}

	bool TrySetCharacterCreationSkill(const FCharacterGenerationTables& Tables, uint32_t SkillId,
		ECreationSkill Level, FCharacterCreation& Choice)
	{
		const FCreationHeritage* Heritage = Tables.FindHeritage(Choice.Heritage);
		if (!Heritage || SkillId >= Choice.Skills.size() || Level < ECreationSkill::Untrained ||
			Level > ECreationSkill::Specialized)
		{
			return false;
		}
		const FCreationSkillCosts Costs = Tables.GetSkillCosts(Choice.Heritage, SkillId);
		const uint32_t Remaining = Heritage->SkillCredits - GetSpentCreationSkillCredits(Tables, Choice) +
			static_cast<uint32_t>(GetCreationSkillPrice(Costs, Choice.Skills[SkillId])) -
			static_cast<uint32_t>(GetCreationSkillPrice(Costs, Level));
		if (Remaining > 0x7FFFFFFFu)
		{
			return false;
		}
		Choice.Skills[SkillId] = Level;
		return true;
	}

	static bool IsCreationIndex(int32_t Index, size_t Count)
	{
		return Index >= 0 && static_cast<size_t>(Index) < Count;
	}

	void ResetCharacterCreationSkills(const FCharacterGenerationTables& Tables, FCharacterCreation& Choice)
	{
		const uint32_t LastSkill = Tables.Skills.empty() ? 0u : Tables.Skills.rbegin()->first;
		Choice.Skills.assign(Tables.Skills.empty() ? 0u : static_cast<size_t>(LastSkill) + 1, ECreationSkill::Undefined);
		for (const auto& [SkillId, Definition] : Tables.Skills)
		{
			const FCreationSkillCosts Costs = Tables.GetSkillCosts(Choice.Heritage, SkillId);
			if (Costs.Trained >= 0 && Costs.Specialized >= 0)
			{
				ECreationSkill Level = ECreationSkill::Specialized;
				if (Costs.Trained > 0)
				{
					Level = ECreationSkill::Untrained;
				}
				else if (Costs.Specialized > 0)
				{
					Level = ECreationSkill::Trained;
				}
				Choice.Skills[SkillId] = Level;
			}
		}
	}

	bool ApplyCharacterCreationTemplate(const FCharacterGenerationTables& Tables, FCharacterCreation& Choice)
	{
		const FCreationHeritage* Heritage = Tables.FindHeritage(Choice.Heritage);
		if (!Heritage || !Tables.FindGender(Choice.Heritage, Choice.Gender) || Tables.Skills.empty())
		{
			return false;
		}
		int32_t Template = Choice.Template;
		if (Template >= 0 && (Choice.Heritage == 12 || Choice.Heritage == 13))
		{
			Template = 0;
		}
		const uint32_t LastSkill = Tables.Skills.rbegin()->first;
		// Skill slots must fit in a game blob even before its fixed fields.
		constexpr uint32_t MaximumSkillSlots = 256 * 1024 / sizeof(uint32_t);
		const int32_t CustomAttribute = static_cast<int32_t>(
			std::min<size_t>(50, Heritage->AttributeCredits / Choice.Attributes.size()));
		if ((Template == -1 ? CustomAttribute < MinimumCreationAttribute :
			!IsCreationIndex(Template, Heritage->Templates.size())) || LastSkill >= MaximumSkillSlots)
		{
			return false;
		}
		Choice.Template = Template;
		Choice.Attributes.fill(CustomAttribute);
		ResetCharacterCreationSkills(Tables, Choice);
		if (Template != -1)
		{
			const FCreationTemplate& Profession = Heritage->Templates[Template];
			Choice.Attributes = Profession.Attributes;
			for (uint32_t SkillId : Profession.TrainedSkills)
			{
				TrySetCharacterCreationSkill(Tables, SkillId, ECreationSkill::Trained, Choice);
			}
			for (uint32_t SkillId : Profession.SpecializedSkills)
			{
				TrySetCharacterCreationSkill(Tables, SkillId, ECreationSkill::Specialized, Choice);
			}
		}
		return true;
	}

	static double ScoreCreationTemplate(const FCreationTemplate& Template, const FCharacterCreation& Choice)
	{
		constexpr double OneThird = 1.0 / 3.0;
		const int64_t TemplateTotal =
			std::accumulate(Template.Attributes.begin(), Template.Attributes.end(), int64_t{0});
		int64_t AttributeMatch = 0;
		for (size_t Index = 0; Index < Choice.Attributes.size(); ++Index)
		{
			AttributeMatch += std::min(Choice.Attributes[Index], Template.Attributes[Index]);
		}
		double Score = TemplateTotal > 0
			? std::pow(static_cast<double>(AttributeMatch) / static_cast<double>(TemplateTotal), 2.5) * OneThird
			: 0.25;

		size_t TrainedMatches = 0;
		for (uint32_t SkillId : Template.TrainedSkills)
		{
			if (SkillId < Choice.Skills.size() && Choice.Skills[SkillId] >= ECreationSkill::Trained)
			{
				++TrainedMatches;
			}
		}
		Score += Template.TrainedSkills.empty()
			? 0.30
			: std::pow(static_cast<double>(TrainedMatches) /
				static_cast<double>(Template.TrainedSkills.size()), 3.0) * OneThird;

		size_t SpecializedWeight = 0;
		for (uint32_t SkillId : Template.SpecializedSkills)
		{
			if (SkillId < Choice.Skills.size())
			{
				const ECreationSkill Level = Choice.Skills[SkillId];
				SpecializedWeight += Level == ECreationSkill::Specialized ? 2u :
					static_cast<size_t>(Level == ECreationSkill::Trained);
			}
		}
		Score += Template.SpecializedSkills.empty()
			? 0.45
			: std::pow(static_cast<double>(SpecializedWeight) /
				(2.0 * static_cast<double>(Template.SpecializedSkills.size())), 3.5) * OneThird;
		return Score;
	}

	int32_t FitCharacterCreationTemplate(const FCharacterGenerationTables& Tables, const FCharacterCreation& Choice)
	{
		const FCreationHeritage* Heritage = Tables.FindHeritage(Choice.Heritage);
		if (!Heritage || !Tables.FindGender(Choice.Heritage, Choice.Gender))
		{
			return Choice.Template;
		}
		size_t BestTemplate = 0;
		double BestScore = 0.0;
		// Template zero is the fallback. Score the other professions in DAT order.
		for (size_t Index = 1; Index < Heritage->Templates.size(); ++Index)
		{
			const double Score = ScoreCreationTemplate(Heritage->Templates[Index], Choice);
			if (Score > BestScore)
			{
				BestTemplate = Index;
				BestScore = Score;
			}
		}
		return BestScore >= 0.75 ? static_cast<int32_t>(BestTemplate) : 0;
	}

	// Retail's creator holds -1 for a list the DAT leaves empty.
	static bool IsCreationListChoice(int32_t Index, size_t Count)
	{
		return Count ? IsCreationIndex(Index, Count) : Index == -1;
	}

	static bool IsCreationClothingChoice(const FCharacterGenerationTables& Tables, const FCreationGender& Gender,
		const std::vector<FCreationClothingStyle>& Styles, const FCreationClothing& Choice)
	{
		if (Styles.empty())
		{
			return Choice.Style == -1;
		}
		if (!IsCreationIndex(Choice.Style, Styles.size()))
		{
			return false;
		}
		if (!Choice.PaletteTemplateId && Tables.GetClothingColors(Gender, Styles[Choice.Style]).empty())
		{
			// Retail's palette template for a style without colours.
			return true;
		}
		const auto Found = Tables.ClothingPaletteTemplates.find(Styles[Choice.Style].ClothingTableId);
		return Found != Tables.ClothingPaletteTemplates.end() &&
			std::find(Found->second.begin(), Found->second.end(), Choice.PaletteTemplateId) != Found->second.end();
	}

	ECharacterCreationError ValidateCharacterCreation(const FCharacterGenerationTables& Tables,
		const FCharacterCreation& Choice, const FCharacterCreationRules& Rules)
	{
		const FCreationHeritage* Heritage = Tables.FindHeritage(Choice.Heritage);
		// The DAT's own heritage and gender keys are valid. Retail's id and count checks are the server's;
		// the client never runs them (re/wire/original-view-character-creation.md).
		if (!Heritage || !Rules.IsHeritageOffered(Choice.Heritage))
		{
			return ECharacterCreationError::Heritage;
		}
		const FCreationGender* Gender = Tables.FindGender(Choice.Heritage, Choice.Gender);
		if (!Gender)
		{
			return ECharacterCreationError::Gender;
		}
		if (!IsCreationListChoice(Choice.Eyes, Gender->Eyes.size()) ||
			!IsCreationListChoice(Choice.Nose, Gender->Noses.size()) ||
			!IsCreationListChoice(Choice.Mouth, Gender->Mouths.size()) ||
			!IsCreationListChoice(Choice.HairColor, Gender->HairPaletteSetIds.size()) ||
			!IsCreationListChoice(Choice.EyeColor, Gender->EyePaletteIds.size()) ||
			!IsCreationListChoice(Choice.HairStyle, Gender->HairStyles.size()))
		{
			return ECharacterCreationError::Appearance;
		}
		if ((Choice.Headgear.Style != -1 && !IsCreationClothingChoice(Tables, *Gender, Gender->Headgear, Choice.Headgear)) ||
			!IsCreationClothingChoice(Tables, *Gender, Gender->Shirts, Choice.Shirt) ||
			!IsCreationClothingChoice(Tables, *Gender, Gender->Trousers, Choice.Trousers) ||
			!IsCreationClothingChoice(Tables, *Gender, Gender->Footwear, Choice.Footwear))
		{
			return ECharacterCreationError::Clothing;
		}
		for (double Shade : {Choice.SkinShade, Choice.HairShade, Choice.Headgear.Shade, Choice.Shirt.Shade,
			Choice.Trousers.Shade, Choice.Footwear.Shade})
		{
			if (Shade < 0.0 || Shade > 1.0)
			{
				return ECharacterCreationError::Shade;
			}
		}
		// A template may start outside the 10..100 the attribute controls keep to; retail applies it as it is.
		for (int32_t Attribute : Choice.Attributes)
		{
			if (Attribute < 0)
			{
				return ECharacterCreationError::AttributeRange;
			}
		}
		if (GetRemainingCreationAttributeCredits(Heritage->AttributeCredits, Choice.Attributes) < 0)
		{
			return ECharacterCreationError::AttributeBudget;
		}
		for (ECreationSkill Level : Choice.Skills)
		{
			if (Level > ECreationSkill::Specialized)
			{
				return ECharacterCreationError::SkillClasses;
			}
		}
		// Counted as TrySetCharacterCreationSkill does: a template may name a skill the table prices at -1.
		if (Heritage->SkillCredits - GetSpentCreationSkillCredits(Tables, Choice) > 0x7FFFFFFFu)
		{
			return ECharacterCreationError::SkillBudget;
		}
		if (Choice.Name.empty() || FormatCharacterCreationName(Choice.Name) != Choice.Name)
		{
			return ECharacterCreationError::Name;
		}
		if (Choice.Template != -1 && !IsCreationIndex(Choice.Template, Heritage->Templates.size()))
		{
			return ECharacterCreationError::Template;
		}
		if (Choice.StartingArea >= Tables.CharacterGeneration.StartingAreas.size() ||
			(!Rules.bAllowHeritageFourAndSanamar && Tables.CharacterGeneration.StartingAreas[Choice.StartingArea].Name == "Sanamar"))
		{
			return ECharacterCreationError::StartingArea;
		}
		if (Choice.bIsAdmin)
		{
			if (std::find(Rules.AdminClassIds.begin(), Rules.AdminClassIds.end(), Choice.ClassId) == Rules.AdminClassIds.end())
			{
				return ECharacterCreationError::AdminClass;
			}
		}
		else if (Choice.bIsEnvoy)
		{
			return ECharacterCreationError::AdminClass;
		}
		return ECharacterCreationError::None;
	}
}
