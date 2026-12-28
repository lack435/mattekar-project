#include "AcCore/AcCastingGameplay.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcSelectionCycle.h"
#include "AcCore/AcShadowState.h"

#include <algorithm>
#include <utility>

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

	FSpellCastDecision PlanSpellCast(const FSpellDat& Dat, const FShadowState& World,
		uint32_t SpellId, uint32_t Selection, std::string_view AccountName)
	{
		const auto& Qualities = World.GetQualities();
		FSpellCastContext Context;
		Context.PlayerId = World.GetPlayerId();
		Context.bPlayerObjectPresent = World.GetObjects().count(Context.PlayerId) != 0;
		Context.AccountName = AccountName;
		if (!Qualities || !Context.PlayerId || !Context.bPlayerObjectPresent)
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

	static const FSpellBase* FindHelpfulItemSpell(const FSpellDat& Dat, uint32_t SpellId)
	{
		constexpr uint32_t BeneficialFlag = 0x4;
		constexpr uint32_t SelfTargetedFlag = 0x8;
		const auto Found = Dat.Spells.find(SpellId);
		// CheckSpellTarget lets such a spell go on the caster, whatever the caster's own type.
		constexpr FSpellTargetFacts AnyPlayer{0, false, true, false};
		return Found != Dat.Spells.end() && (Found->second.Flags & (BeneficialFlag | SelfTargetedFlag)) == BeneficialFlag &&
			CheckSpellTarget(GetSpellTargetMask(Found->second.Formula), 1, 1, &AnyPlayer) == ESpellCastOutcome::SendTargeted
			? &Found->second : nullptr;
	}

	/** An item of the player's own that the spell is for. The client lets an item spell go on any item, and the server refuses it. */
	static bool FitsOwnItem(const FSpellBase& Spell, const FShadowState& World, uint32_t ItemId)
	{
		const std::optional<FSpellTargetFacts> Item = World.IsItemOwned(ItemId) ? FindSpellTarget(World, ItemId) : std::nullopt;
		return Item && (Item->ItemType & Spell.NonComponentTargetType) != 0 && CheckSpellTarget(GetSpellTargetMask(Spell.Formula),
			World.GetPlayerId(), ItemId, &*Item) == ESpellCastOutcome::SendTargeted;
	}

	bool IsHelpfulItemSpell(const FSpellDat& Dat, uint32_t SpellId)
	{
		return FindHelpfulItemSpell(Dat, SpellId) != nullptr;
	}

	uint32_t FindHelpfulSpellTarget(const FSpellDat& Dat, const FShadowState& World, uint32_t SpellId, uint32_t Selection)
	{
		constexpr uint32_t PlayerFlag = 0x8;
		const FSpellBase* Spell = FindHelpfulItemSpell(Dat, SpellId);
		if (!Spell)
		{
			return 0;
		}
		const auto Object = World.GetObjects().find(Selection);
		const bool bFriend = Object != World.GetObjects().end() &&
			(Object->second.Description.Weenie.DescriptionFlags & PlayerFlag) &&
			(!IsAttackable(World, Selection) || World.GetFellowship().HasMember(Selection));
		return bFriend || FitsOwnItem(*Spell, World, Selection) ? Selection : World.GetPlayerId();
	}

	std::vector<uint32_t> FindHelpfulSpellChoices(const FSpellDat& Dat, const FShadowState& World, uint32_t SpellId)
	{
		const FSpellBase* Spell = FindHelpfulItemSpell(Dat, SpellId);
		if (!Spell || !World.GetPlayerId())
		{
			return {};
		}
		constexpr uint32_t ShieldLocation = 0x200000;
		std::vector<std::pair<uint32_t, uint32_t>> Worn;
		std::vector<uint32_t> Shields;
		for (const auto& [Id, Item] : World.GetItems())
		{
			if (!FitsOwnItem(*Spell, World, Id))
			{
				continue;
			}
			if (Item.bWielded && Item.ParentId == World.GetPlayerId())
			{
				Worn.emplace_back(Item.WieldLocation, Id);
			}
			else if (World.GetObjects().at(Id).Description.Weenie.ValidLocations & ShieldLocation)
			{
				Shields.push_back(Id);
			}
		}
		std::sort(Worn.begin(), Worn.end());
		std::sort(Shields.begin(), Shields.end());
		std::vector<uint32_t> Choices{World.GetPlayerId()};
		for (const auto& [Location, Id] : Worn)
		{
			Choices.push_back(Id);
		}
		Choices.insert(Choices.end(), Shields.begin(), Shields.end());
		return Choices;
	}
}
