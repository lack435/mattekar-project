#include "AcCore/AcCastingGameplay.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcShadowState.h"


namespace AcCore
{
	static constexpr uint32_t RequireComponentsQuality = 0x44;
	static constexpr std::array<uint32_t, 5> SchoolAugmentationQualities{0x129, 0x128, 0x127, 0x126, 0x148};

	bool LoadPlayerSpellDat(const std::filesystem::path& DatDirectory, FSpellDat& OutDat)
	{
		OutDat = {};
		FDatContainer Portal;
		return Portal.Open(DatDirectory / "client_portal.dat") && ReadSpellDat(Portal, OutDat);
	}

	std::optional<FSpellTargetFacts> FindSpellTarget(const FShadowState& World, uint32_t Selection)
	{
		const auto Selected = World.GetObjects().find(Selection);
		if (Selected == World.GetObjects().end())
		{
			return std::nullopt;
		}
		const FPublicWeenieDesc& Description = Selected->second.Description.Weenie;
		const auto Item = World.GetItems().find(Selection);
		const uint32_t StackSize = Item != World.GetItems().end()
			? Item->second.StackSize.value_or(Description.StackSize) : Description.StackSize;
		constexpr uint32_t PlayerOrAttackable = 0x08u | 0x10u;
		return FSpellTargetFacts{Description.ItemType, StackSize > 1,
			(Description.DescriptionFlags & PlayerOrAttackable) != 0, Description.PetOwnerId != 0};
	}

	FSpellCastDecision PlanKnownSpellCast(const FSpellDat& Dat, const FShadowState& World,
		uint32_t SpellId, uint32_t Selection, std::string_view AccountName)
	{
		const auto& Qualities = World.GetQualities();
		if (!Qualities || !Qualities->Spellbook.Entries.count(SpellId))
		{
			return {ESpellCastOutcome::UnknownSpell};
		}
		FSpellCastContext Context;
		Context.PlayerId = World.GetPlayerId();
		Context.bPlayerObjectPresent = World.GetObjects().count(Context.PlayerId) != 0;
		Context.AccountName = AccountName;
		if (!Context.PlayerId || !Context.bPlayerObjectPresent)
		{
			return {ESpellCastOutcome::CasterUnavailable};
		}
		const auto& Booleans = Qualities->Properties.WireBooleans.Entries;
		const auto Requires = Booleans.find(RequireComponentsQuality);
		Context.bComponentsRequired = Requires == Booleans.end() || Requires->second != 0;
		if (Context.bComponentsRequired)
		{
			const auto& Integers = Qualities->Properties.Integers.Entries;
			for (size_t School = 0; School < SchoolAugmentationQualities.size(); ++School)
			{
				if (const auto Level = Integers.find(SchoolAugmentationQualities[School]); Level != Integers.end())
				{
					Context.SchoolAugmentations[School] = Level->second;
				}
			}
			for (const auto& [Id, Item] : World.GetItems())
			{
				if (Item.StackSize == 0u || !World.IsItemOwned(Id))
				{
					continue;
				}
				const auto Object = World.GetObjects().find(Id);
				if (Object != World.GetObjects().end() && Object->second.Description.Weenie.WeenieClassId)
				{
					const uint32_t ClassId = Object->second.Description.Weenie.WeenieClassId;
					Context.OwnedComponentClasses.insert(ClassId);
					Context.OwnedMagicPackClasses.insert(ClassId);
				}
			}
		}
		Context.SelectedId = Selection;
		Context.SelectedTarget = FindSpellTarget(World, Selection);
		return EvaluateSpellCast(Dat, SpellId, Context);
	}
}
