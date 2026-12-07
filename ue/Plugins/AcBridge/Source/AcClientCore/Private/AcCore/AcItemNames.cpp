#include "AcCore/AcItemNames.h"

#include "AcCore/AcCreateObject.h"

#include <iterator>
#include <utility>

namespace AcCore
{
	std::string_view GetMaterialName(uint32_t MaterialType)
	{
		static constexpr std::string_view Names[] = {
			"Ceramic", "Porcelain", "Cloth", "Linen", "Satin", "Silk", "Velvet", "Wool", "Gem", "Agate",
			"Amber", "Amethyst", "Aquamarine", "Azurite", "Black Garnet", "Black Opal", "Bloodstone",
			"Carnelian", "Citrine", "Diamond", "Emerald", "Fire Opal", "Green Garnet", "Green Jade",
			"Hematite", "Imperial Topaz", "Jet", "Lapis Lazuli", "Lavender Jade", "Malachite", "Moonstone",
			"Onyx", "Opal", "Peridot", "Red Garnet", "Red Jade", "Rose Quartz", "Ruby", "Sapphire",
			"Smokey Quartz", "Sunstone", "Tiger Eye", "Tourmaline", "Turquoise", "White Jade", "White Quartz",
			"White Sapphire", "Yellow Garnet", "Yellow Topaz", "Zircon", "Ivory", "Leather", "Armoredillo Hide",
			"Gromnie Hide", "Reed Shark Hide", "Metal", "Brass", "Bronze", "Copper", "Gold", "Iron", "Pyreal",
			"Silver", "Steel", "Stone", "Alabaster", "Granite", "Marble", "Obsidian", "Sandstone", "Serpentine",
			"Wood", "Ebony", "Mahogany", "Oak", "Pine", "Teak",
		};
		return MaterialType >= 1 && MaterialType <= std::size(Names) ? Names[MaterialType - 1] : std::string_view{};
	}

	static std::string FormatWithMaterial(std::string Name, uint32_t MaterialType)
	{
		const std::string_view Material = GetMaterialName(MaterialType);
		if (Material.empty())
		{
			return Name;
		}

		// Retail removes existing occurrences before it adds the material at the front.
		if (size_t Match = Name.find(Material); Match != std::string::npos)
		{
			do
			{
				Name.erase(Match, Material.size());
				Match = Name.find(Material, Match);
			} while (Match != std::string::npos);
			constexpr std::string_view Whitespace = " \n\r\t\f";
			const size_t First = Name.find_first_not_of(Whitespace);
			if (First == std::string::npos)
			{
				Name.clear();
			}
			else
			{
				Name.erase(Name.find_last_not_of(Whitespace) + 1);
				Name.erase(0, First);
			}
		}
		Name.insert(0, 1, ' ');
		Name.insert(0, Material);
		return Name;
	}

	std::string FormatItemDisplayName(const FPublicWeenieDesc& Description)
	{
		return FormatWithMaterial(Description.Name.Text, Description.MaterialType);
	}

	std::string FormatItemStackName(const FPublicWeenieDesc& Description, uint32_t Count)
	{
		if (Count <= 1)
		{
			return FormatItemDisplayName(Description);
		}
		// CACQualities::InqPluralNameString uses the explicit plural when present. Otherwise
		// retail appends a literal suffix, before composing the material name.
		const bool bHasPlural = (Description.WirePrimaryMask & 1u) != 0u || !Description.PluralName.Text.empty();
		std::string Name = bHasPlural ? Description.PluralName.Text : Description.Name.Text;
		if (!bHasPlural && !Name.empty())
		{
			Name += Name.back() == 's' || Name.back() == 'x' ? "es" : "s";
		}
		return FormatWithMaterial(std::move(Name), Description.MaterialType);
	}
}
