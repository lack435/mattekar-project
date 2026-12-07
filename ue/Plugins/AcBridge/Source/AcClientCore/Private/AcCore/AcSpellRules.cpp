#include "AcCore/AcSpellRules.h"

#include "AcSpellStringHash.h"

#include <algorithm>

namespace AcCore
{
	static constexpr uint32_t SelfTargetedFlag = 0x08;
	static constexpr uint32_t FlexibleTargetMask = 0x8107;

	static size_t CountComponents(const FSpellFormula& Formula)
	{
		return static_cast<size_t>(std::count_if(Formula.begin(), Formula.end(),
			[](uint32_t Component) { return Component != 0; }));
	}

	static bool IsScarab(uint32_t Component)
	{
		return (Component >= 1 && Component <= 6) || (Component >= 110 && Component <= 112) ||
			(Component >= 192 && Component <= 193);
	}

	static uint32_t GetScarabPower(uint32_t Component)
	{
		if (Component <= 6)
		{
			return Component;
		}
		switch (Component)
		{
		case 110: return 7;
		case 112: return 8;
		case 192: return 9;
		case 193: return 10;
		default: return 0;
		}
	}

	uint32_t GetSpellScarabLevel(const FSpellBase& Spell)
	{
		return GetScarabPower(Spell.Formula.front());
	}

	static FSpellFormula GetScarabOnlyFormula(const FSpellFormula& Formula)
	{
		FSpellFormula Result{};
		size_t Count = 0;
		uint32_t Power = 0;
		for (const uint32_t Component : Formula)
		{
			if (!Component)
			{
				break;
			}
			if (IsScarab(Component))
			{
				Result[Count++] = Component;
				Power = std::max(Power, GetScarabPower(Component));
			}
		}
		constexpr std::array<size_t, 11> PrismaticCountByPower{0, 1, 2, 3, 3, 4, 4, 3, 4, 4, 4};
		const size_t Copies = std::min(PrismaticCountByPower[Power], Result.size() - Count);
		std::fill_n(Result.begin() + Count, Copies, 188);
		return Result;
	}

	static uint32_t ToTaper(uint32_t Value)
	{
		return 63 + Value % 12;
	}

	static void CustomizeVersionOne(FSpellFormula& Formula, uint32_t AccountHash)
	{
		const size_t Count = CountComponents(Formula);
		if (Count < 6)
		{
			return;
		}
		uint32_t Power = Formula[0];
		const uint32_t Herb = Formula[2];
		const size_t PowderIndex = Count > 6 ? 4 : 3;
		const uint32_t Powder = Formula[PowderIndex];
		const uint32_t Potion = Formula[PowderIndex + 1];
		const uint32_t Talisman = Formula[Count > 7 ? 7 : PowderIndex + 2];

		if (Power + Herb == 0)
		{
			Power = 1;
		}
		Formula[1] = ToTaper(Powder + Power + Talisman + 2 * Herb + Potion);
		const uint32_t AccountKey = AccountHash % 0x13D573u;
		if (Count > 6)
		{
			const uint32_t Mix = Powder + Potion;
			if (Power + Mix == 0)
			{
				Power = 1;
			}
			Formula[3] = ToTaper((AccountKey / (Power + Mix)) * (Talisman + 2 * Mix + Herb + Power));
		}
		if (Count > 7)
		{
			if (Power + Talisman == 0)
			{
				Power = 1;
			}
			Formula[6] = ToTaper((AccountKey / (Power + Talisman)) * (Powder + Power + Herb + Potion + 2 * Talisman));
		}
	}

	static bool CustomizeVersionTwo(FSpellFormula& Formula, uint32_t AccountHash)
	{
		const uint32_t Divisor = Formula[7] * Formula[1] + 2 * Formula[4];
		if (!Divisor)
		{
			return false;
		}
		Formula[3] = ToTaper(Formula[7] + 3 * Formula[0] + 2 * Formula[5] * Formula[4] + Formula[2] + Formula[1]);
		Formula[6] = ToTaper(((AccountHash % 0x13D573u) / Divisor) *
			(Formula[7] + 3 * Formula[2] * Formula[0] + 2 * Formula[5] + Formula[4]));
		return true;
	}

	static void CustomizeVersionThree(FSpellFormula& Formula, uint32_t AccountHash)
	{
		const uint32_t Power = (Formula[0] + AccountHash % 0x13D573u) % 12;
		const uint32_t FirstTaper = (Formula[1] + AccountHash % 0x4AEFDu) % 12;
		const uint32_t Herb = (Formula[2] + AccountHash % 0x96A7Fu) % 12;
		const uint32_t Powder = (Formula[4] + AccountHash % 0x100A03u) % 12;
		const uint32_t Potion = (Formula[5] + AccountHash % 0xEB2EFu) % 12;
		const uint32_t Talisman = (Formula[7] + AccountHash % 0x121E7Du) % 12;
		const uint32_t FirstPair = Power * FirstTaper;
		const uint32_t SecondPair = Herb * Potion;
		const uint32_t Sum = Power + FirstTaper + Herb + Powder + Potion;
		Formula[3] = ToTaper((Powder + 1) * Talisman + FirstPair + SecondPair + Sum);
		Formula[6] = ToTaper(11 * SecondPair + 5 * FirstPair +
			((FirstPair * SecondPair + 7) * Powder + 1) * Talisman + AccountHash % 0x65039u + Sum);
	}

	bool ResolveSpellFormula(const FSpellBase& Spell, std::string_view AccountName, bool bScarabOnly,
		FSpellFormula& OutFormula)
	{
		return ResolveSpellFormulaFromSeed(Spell, bScarabOnly ? 0u : HashSpellString(AccountName), bScarabOnly, OutFormula);
	}

	bool ResolveSpellFormulaFromSeed(const FSpellBase& Spell, uint32_t Seed, bool bScarabOnly, FSpellFormula& OutFormula)
	{
		if (bScarabOnly)
		{
			OutFormula = GetScarabOnlyFormula(Spell.Formula);
			return true;
		}
		OutFormula = Spell.Formula;
		switch (Spell.FormulaVersion)
		{
		case 1:
			CustomizeVersionOne(OutFormula, Seed);
			break;
		case 2:
			if (!CustomizeVersionTwo(OutFormula, Seed))
			{
				OutFormula = {};
				return false;
			}
			break;
		case 3:
			CustomizeVersionThree(OutFormula, Seed);
			break;
		default:
			break;
		}
		return true;
	}

	uint32_t GetSpellTargetMask(const FSpellFormula& Formula)
	{
		const auto Tail = Formula.begin() + 5;
		if (std::find(Formula.begin(), Tail, 0u) != Tail)
		{
			return 0;
		}
		const uint32_t Last = *(std::find(Tail, Formula.end(), 0u) - 1);
		if ((Last >= 0x31 && Last <= 0x38) || (Last >= 0x3C && Last <= 0x3E) || Last == 0xBE)
		{
			return 0x10;
		}
		switch (Last)
		{
		case 0x39: return 0x00088B8F;
		case 0x3B: return 0x10010000;
		default: return 0;
		}
	}

	bool UsesScarabOnlyFormula(const FSpellBase& Spell, const std::array<int32_t, 5>& SchoolAugmentations,
		bool bHoldsSchoolPack)
	{
		return bHoldsSchoolPack || (Spell.School > 0 && Spell.School <= SchoolAugmentations.size() &&
			SchoolAugmentations[Spell.School - 1] > 0);
	}

	static bool UsesScarabOnlyFormulaForCast(const FSpellDat& Dat, const FSpellBase& Spell,
		const FSpellCastContext& Context)
	{
		if (!Context.bPlayerObjectPresent)
		{
			return false;
		}
		const auto SchoolPack = Dat.SchoolPackClasses.find(Spell.School);
		const bool bHoldsSchoolPack = SchoolPack != Dat.SchoolPackClasses.end() && SchoolPack->second &&
			Context.OwnedMagicPackClasses.count(SchoolPack->second) != 0;
		return UsesScarabOnlyFormula(Spell, Context.SchoolAugmentations, bHoldsSchoolPack);
	}

	FSpellCastDecision EvaluateSpellCast(const FSpellDat& Dat, uint32_t SpellId, const FSpellCastContext& Context)
	{
		const auto Found = Dat.Spells.find(SpellId);
		if (SpellId == 0 || Found == Dat.Spells.end())
		{
			return {ESpellCastOutcome::UnknownSpell};
		}
		const FSpellBase& Spell = Found->second;
		if (Context.bComponentsRequired)
		{
			FSpellFormula Formula{};
			if (!ResolveSpellFormula(Spell, Context.AccountName, UsesScarabOnlyFormulaForCast(Dat, Spell, Context), Formula))
			{
				return {ESpellCastOutcome::InvalidFormula};
			}
			const size_t Count = CountComponents(Formula);
			for (size_t Index = 0; Index < Count; ++Index)
			{
				const auto Class = Dat.ComponentClasses.find(Formula[Index]);
				const uint32_t ClassId = Class == Dat.ComponentClasses.end() ? 0 : Class->second;
				if (!Context.OwnedComponentClasses.count(ClassId))
				{
					return {ESpellCastOutcome::MissingComponents};
				}
			}
		}
		if ((Spell.Flags & SelfTargetedFlag) != 0)
		{
			return {Context.PlayerId ? ESpellCastOutcome::SendTargeted : ESpellCastOutcome::SendUntargeted,
				Context.PlayerId};
		}
		const uint32_t TargetMask = GetSpellTargetMask(Spell.Formula);
		if (TargetMask == 0)
		{
			return {ESpellCastOutcome::SendUntargeted};
		}
		const ESpellCastOutcome Selection = CheckSpellTarget(TargetMask, Context.PlayerId, Context.SelectedId,
			Context.SelectedTarget ? &*Context.SelectedTarget : nullptr);
		if (Selection != ESpellCastOutcome::SendTargeted)
		{
			return {Selection};
		}
		if (!Context.bPlayerObjectPresent)
		{
			return {ESpellCastOutcome::CasterUnavailable};
		}
		return {ESpellCastOutcome::SendTargeted, Context.SelectedId, true};
	}

	ESpellCastOutcome CheckSpellTarget(uint32_t TargetMask, uint32_t PlayerId,
		uint32_t SelectedId, const FSpellTargetFacts* Target)
	{
		if (!SelectedId)
		{
			return ESpellCastOutcome::SelectTarget;
		}
		const bool bFlexibleTarget = (TargetMask & FlexibleTargetMask) != 0;
		if (!bFlexibleTarget && SelectedId == PlayerId)
		{
			return ESpellCastOutcome::CannotTargetSelf;
		}
		if (!Target)
		{
			return ESpellCastOutcome::TargetUnavailable;
		}
		if (Target->bStacked)
		{
			return ESpellCastOutcome::CannotTargetStack;
		}
		if ((!bFlexibleTarget && (TargetMask & Target->ItemType) == 0) || !Target->bPlayerOrAttackable || Target->bPet)
		{
			return ESpellCastOutcome::IncompatibleTarget;
		}
		return ESpellCastOutcome::SendTargeted;
	}

	FDisplayedSpellMana GetDisplayedSpellMana(const FSpellBase& Spell)
	{
		return {std::max(0, Spell.BaseMana), std::max(0, Spell.ManaPerTarget)};
	}

	float GetDisplayedSpellRange(const FSpellBase& Spell, const std::array<int32_t, 5>& SchoolSkills)
	{
		const int32_t Skill = Spell.School > 0 && Spell.School <= SchoolSkills.size()
			? SchoolSkills[Spell.School - 1]
			: *std::max_element(SchoolSkills.begin(), SchoolSkills.end());
		const double Range = static_cast<double>(Spell.RangePerSkill) * Skill + Spell.BaseRange;
		return static_cast<float>(std::min(Range, 75.0));
	}
}
