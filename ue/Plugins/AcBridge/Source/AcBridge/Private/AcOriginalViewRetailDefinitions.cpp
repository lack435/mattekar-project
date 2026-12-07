#include "AcOriginalViewRetailArt.h"

#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcSpellDat.h"

uint32 FAcRetailUiLibrary::FindSkillIcon(uint32 Skill)
{
	if (!SkillIcons)
	{
		SkillIcons.Emplace();
		std::vector<uint8_t> Bytes;
		std::map<uint32_t, AcCore::FCreationSkillDefinition> Skills;
		if (Portal.ReadBytes(AcCore::CharacterSkillTableDatId, Bytes) &&
			AcCore::DecodeCreationSkillTableDat(Bytes.data(), Bytes.size(), Skills))
		{
			for (const auto& [Id, Definition] : Skills)
			{
				SkillIcons->Add(Id, Definition.IconId);
			}
		}
	}
	return SkillIcons->FindRef(Skill);
}

void FAcRetailUiLibrary::LoadSpellComponents()
{
	if (SpellComponents)
	{
		return;
	}
	SpellComponents.Emplace();
	std::vector<uint8_t> Bytes;
	std::map<uint32_t, AcCore::FSpellComponent> Components;
	std::map<uint32_t, uint32_t> Classes;
	if (!Portal.ReadBytes(AcCore::SpellComponentTableDatId, Bytes) ||
		!AcCore::DecodeSpellComponentTable(Bytes.data(), Bytes.size(), Components))
	{
		return;
	}
	if (!Portal.ReadBytes(AcCore::SpellComponentClassesDatId, Bytes) ||
		!AcCore::DecodeSpellClassMap(Bytes.data(), Bytes.size(), AcCore::SpellComponentClassesDatId, Classes))
	{
		Classes.clear();
	}
	for (const auto& [Id, Component] : Components)
	{
		const auto Found = Classes.find(Id);
		const uint32 WeenieClass = Found != Classes.end() ? Found->second : 0u;
		SpellComponents->Add(Id, FAcRetailSpellComponent{Id, Component.Category, Component.Icon,
			UTF8_TO_TCHAR(Component.Name.c_str()), WeenieClass});
		if (WeenieClass != 0u)
		{
			SpellComponentIdsByClass.Add(WeenieClass, Id);
		}
	}
}

bool FAcRetailUiLibrary::FindSpellComponent(uint32 WeenieClass, FAcRetailSpellComponent& Out)
{
	LoadSpellComponents();
	const uint32* Id = SpellComponentIdsByClass.Find(WeenieClass);
	return Id && FindSpellComponentById(*Id, Out);
}

bool FAcRetailUiLibrary::FindSpellComponentById(uint32 ComponentId, FAcRetailSpellComponent& Out)
{
	LoadSpellComponents();
	if (const FAcRetailSpellComponent* Found = SpellComponents->Find(ComponentId))
	{
		Out = *Found;
		return true;
	}
	return false;
}

const AcCore::FSpellBase* FAcRetailUiLibrary::FindSpell(uint32 SpellId)
{
	if (!Spells)
	{
		Spells.Emplace();
		std::vector<uint8_t> Bytes;
		if (!Portal.ReadBytes(AcCore::SpellTableDatId, Bytes) ||
			!AcCore::DecodeSpellTable(Bytes.data(), Bytes.size(), *Spells))
		{
			Spells->clear();
		}
	}
	const auto Found = Spells->find(SpellId);
	return Found != Spells->end() ? &Found->second : nullptr;
}

uint32 FAcRetailUiLibrary::FindMagicSchoolPack(uint32 School)
{
	if (!MagicSchoolPacks)
	{
		MagicSchoolPacks.Emplace();
		std::vector<uint8_t> Bytes;
		if (!Portal.ReadBytes(AcCore::MagicSchoolClassesDatId, Bytes) ||
			!AcCore::DecodeSpellClassMap(Bytes.data(), Bytes.size(), AcCore::MagicSchoolClassesDatId, *MagicSchoolPacks))
		{
			MagicSchoolPacks->clear();
		}
	}
	const auto Found = MagicSchoolPacks->find(School);
	return Found != MagicSchoolPacks->end() ? Found->second : 0u;
}

FString FAcRetailUiLibrary::FindHeritageAndGender(uint32 Heritage, uint32 Gender)
{
	if (!CharacterGeneration)
	{
		CharacterGeneration.Emplace();
		std::vector<uint8_t> Bytes;
		if (Portal.ReadBytes(AcCore::CharacterGenerationDatId, Bytes))
		{
			AcCore::DecodeCharacterGenerationDat(Bytes.data(), Bytes.size(), *CharacterGeneration);
		}
	}
	const auto HeritageEntry = CharacterGeneration->Heritages.find(Heritage);
	if (HeritageEntry == CharacterGeneration->Heritages.end())
	{
		return {};
	}
	const auto GenderEntry = HeritageEntry->second.Genders.find(Gender);
	const FString HeritageName = UTF8_TO_TCHAR(HeritageEntry->second.Name.c_str());
	return GenderEntry == HeritageEntry->second.Genders.end() ? HeritageName
		: FString::Printf(TEXT("%s %s"), UTF8_TO_TCHAR(GenderEntry->second.Name.c_str()), *HeritageName);
}
