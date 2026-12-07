#include "AcCore/AcDatContainer.h"
#include "AcCore/AcMagicCombatEvents.h"
#include "AcCore/AcSpellRules.h"

#include <cassert>
#include <cstdio>
#include <string_view>
#include <vector>

using AcCore::DecodeMagicCombatAction;
using AcCore::DecodeSpellClassMap;
using AcCore::DecodeSpellComponentTable;
using AcCore::DecodeSpellTable;
using AcCore::EncodeCastTargetedSpell;
using AcCore::ESpellCastOutcome;
using AcCore::EvaluateSpellCast;
using AcCore::FDatContainer;
using AcCore::FMagicCombatAction;
using AcCore::FSpellBase;
using AcCore::FSpellCastContext;
using AcCore::FSpellCastDecision;
using AcCore::FSpellComponent;
using AcCore::FSpellDat;
using AcCore::FSpellFormula;
using AcCore::FTargetedSpell;
using AcCore::GetDisplayedSpellMana;
using AcCore::GetDisplayedSpellRange;
using AcCore::GetSpellTargetMask;
using AcCore::ReadSpellDat;
using AcCore::ResolveSpellFormula;
using AcCore::SpellComponentClassesDatId;
using AcCore::SpellComponentTableDatId;
using AcCore::SpellTableDatId;
using AcCore::UsesScarabOnlyFormula;
using FBytes = std::vector<uint8_t>;

template <typename ValueType>
static void Put(FBytes& Bytes, ValueType Value)
{
	const uint8_t* First = reinterpret_cast<const uint8_t*>(&Value);
	Bytes.insert(Bytes.end(), First, First + sizeof(ValueType));
}

static void PutText(FBytes& Bytes, std::string_view Text)
{
	Put(Bytes, static_cast<uint16_t>(Text.size()));
	for (const uint8_t Byte : Text)
	{
		Bytes.push_back(static_cast<uint8_t>((Byte << 4) | (Byte >> 4)));
	}
	Bytes.resize((Bytes.size() + 3) & ~size_t{3});
}

template <typename ValueType>
static void CheckTruncation(FBytes Bytes, bool (*Decode)(const uint8_t*, size_t, std::map<uint32_t, ValueType>&))
{
	std::map<uint32_t, ValueType> Data;
	assert(Decode(Bytes.data(), Bytes.size(), Data));
	assert(!Data.empty());
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		Data.try_emplace(0);
		assert(!Decode(Bytes.data(), Size, Data));
		assert(Data.empty());
	}
	Bytes.push_back(0xFF);
	assert(Decode(Bytes.data(), Bytes.size(), Data));
	Bytes[0] ^= 1;
	assert(!Decode(Bytes.data(), Bytes.size(), Data));
	assert(Data.empty());
}

static void TestSpellDat()
{
	FBytes Spell;
	Put(Spell, 42u);
	PutText(Spell, "\xE9");
	PutText(Spell, "D");
	Put(Spell, 2u); // school
	Put(Spell, 3u); // icon
	Put(Spell, 4u); // category
	Put(Spell, 8u); // flags
	Put(Spell, int32_t{25});
	Put(Spell, 5.25f);
	Put(Spell, 0.75f);
	Put(Spell, int32_t{48});
	Put(Spell, 0.75f);
	Put(Spell, 3u);
	Put(Spell, 0.45f);
	Put(Spell, 12u);
	Put(Spell, 77u);
	Put(Spell, 300.25);
	Put(Spell, -0.05f);
	Put(Spell, 0.4f);
	// The signed-byte hash of E9 is 0xFFFFF19, and the hash of 'D' is 0x44.
	const uint32_t Offset = 0x0FFFFF5Du;
	for (const uint32_t Component : FSpellFormula{1, 63, 8, 0, 17, 57, 0, 57})
	{
		Put(Spell, Component ? Offset + Component : 0u);
	}
	Put(Spell, 111u);
	Put(Spell, 222u);
	Put(Spell, 333u);
	Put(Spell, 1.5);
	Put(Spell, 0.5f);
	Put(Spell, int32_t{-9});
	Put(Spell, 0x10u);
	Put(Spell, int32_t{-1});

	FBytes Table;
	Put(Table, SpellTableDatId);
	Put(Table, 0x20000001u);
	Table.insert(Table.end(), Spell.begin(), Spell.end());
	Put(Table, 0x0A000001u);
	for (const uint32_t Field : {9u, 1u, 4u, 2u, 17u, 25u})
	{
		Put(Table, Field);
	}
	CheckTruncation(Table, DecodeSpellTable);
	std::map<uint32_t, FSpellBase> Spells;
	assert(DecodeSpellTable(Table.data(), Table.size(), Spells));
	const FSpellBase& Entry = Spells.at(42);
	assert(Entry.Name == "\xE9" && Entry.Description == "D" && Entry.BaseMana == 25 && Entry.ManaPerTarget == -1);
	assert(Entry.Duration == 300.25 && Entry.DegradeModifier == -0.05f && Entry.DegradeLimit == 0.4f);
	assert((Entry.Formula == FSpellFormula{1, 63, 8, 0, 17, 57, 0, 57}));
	assert(Entry.FizzleEffect == 333 && Entry.RecoveryInterval == 1.5 && Entry.DisplayOrder == -9);

	FBytes Components;
	Put(Components, SpellComponentTableDatId);
	Put(Components, 0x10001u);
	Put(Components, 17u);
	PutText(Components, "Arc");
	Put(Components, 3u);
	Put(Components, 42u);
	Put(Components, 2u);
	Put(Components, 0x10000070u);
	Put(Components, 2.25f);
	PutText(Components, "Abc");
	Put(Components, 0.5f);
	CheckTruncation(Components, DecodeSpellComponentTable);
	std::map<uint32_t, FSpellComponent> ComponentData;
	assert(DecodeSpellComponentTable(Components.data(), Components.size(), ComponentData));
	const FSpellComponent& Component = ComponentData.at(17);
	assert(Component.Name == "Arc" && Component.Incantation == "Abc");
	assert(Component.Gesture == 0x10000070u && Component.GestureTime == 2.25f);
	assert(Component.DifficultyModifier == 0.5f);

	FBytes Classes;
	Put(Classes, SpellComponentClassesDatId);
	Classes.insert(Classes.end(), {3, 0x80, 1});
	Put(Classes, 1u);
	Put(Classes, 691u);
	Classes.insert(Classes.end(), {3, 1});
	Put(Classes, 1u);
	Classes.insert(Classes.end(), {3, 'a', 'b', 'c', 3, 2});
	Put(Classes, 1u);
	Put(Classes, 10u);
	Put(Classes, 2u);
	Put(Classes, 689u);
	Classes.insert(Classes.end(), {3, 0});
	CheckTruncation<uint32_t>(Classes, [](const uint8_t* Bytes, size_t Size, std::map<uint32_t, uint32_t>& Output)
	{
		return DecodeSpellClassMap(Bytes, Size, SpellComponentClassesDatId, Output);
	});
	std::map<uint32_t, uint32_t> ClassData;
	assert(DecodeSpellClassMap(Classes.data(), Classes.size(), SpellComponentClassesDatId, ClassData));
	assert(ClassData.at(1) == 691 && ClassData.at(2) == 689);
}

static void TestFormulas()
{
	FSpellBase Spell{};
	Spell.Formula = {2, 63, 7, 63, 21, 41, 63, 57};
	FSpellFormula Formula{};
	assert(ResolveSpellFormula(Spell, "AZ", false, Formula) && Formula == Spell.Formula);
	Spell.FormulaVersion = 1;
	assert(ResolveSpellFormula(Spell, "AZ", false, Formula));
	assert((Formula == FSpellFormula{2, 66, 7, 65, 21, 41, 74, 57}));
	Spell.FormulaVersion = 2;
	assert(ResolveSpellFormula(Spell, "AZ", false, Formula));
	assert((Formula == FSpellFormula{2, 63, 7, 70, 21, 41, 63, 57}));
	Spell.FormulaVersion = 3;
	assert(ResolveSpellFormula(Spell, "AZ", false, Formula));
	assert((Formula == FSpellFormula{2, 63, 7, 74, 21, 41, 72, 57}));
	const FSpellFormula NamedFormula = Formula;
	constexpr uint32_t AccountSeed = (uint32_t{'A'} << 4) + uint32_t{'Z'};
	assert(AcCore::ResolveSpellFormulaFromSeed(Spell, AccountSeed, false, Formula));
	assert(Formula == NamedFormula);

	Spell.Formula = {110, 63, 112, 17, 57, 0, 193, 0};
	assert(ResolveSpellFormula(Spell, "AZ", true, Formula));
	assert((Formula == FSpellFormula{110, 112, 188, 188, 188, 188, 0, 0}));
	Spell.FormulaVersion = 2;
	Spell.Formula = {};
	assert(!ResolveSpellFormula(Spell, "AZ", false, Formula) && Formula == FSpellFormula{});

	// The scarab-only formula: an augmentation in the spell's own school, or its school's magic pack held.
	FSpellBase Life{};
	Life.School = 2;
	assert(!UsesScarabOnlyFormula(Life, {}, false));
	assert(!UsesScarabOnlyFormula(Life, {1, 0, 0, 0, 0}, false));
	assert(UsesScarabOnlyFormula(Life, {0, 1, 0, 0, 0}, false));
	assert(UsesScarabOnlyFormula(Life, {}, true));

	assert(GetSpellTargetMask({1, 2, 3, 4, 0x3B, 0x39, 0, 0x31}) == 0x00088B8Fu);
	assert(GetSpellTargetMask({1, 2, 3, 4, 0x3B}) == 0x10010000u);
	assert(GetSpellTargetMask({1, 2, 3, 4, 0xBE}) == 0x10u);
	assert(GetSpellTargetMask({1, 0, 3, 4, 0xBE}) == 0);
	assert(GetSpellTargetMask({1, 2, 3, 4, 0x3A}) == 0);
}

static void TestCastDecision()
{
	FSpellDat Dat{};
	FSpellBase& Spell = Dat.Spells[17];
	Spell.Formula = {1, 2, 3, 2, 0x31};
	Spell.School = 2;
	Dat.ComponentClasses = {{1, 101}, {2, 102}, {3, 103}, {0x31, 104}, {188, 105}};
	Dat.SchoolPackClasses = {{2, 17}};
	FSpellCastContext Context{};
	Context.PlayerId = 0x50000001u;
	Context.bPlayerObjectPresent = true;
	assert(EvaluateSpellCast(Dat, 18, Context).Outcome == ESpellCastOutcome::UnknownSpell);
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::MissingComponents);
	Context.OwnedComponentClasses = {101, 102, 103, 104};
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::SelectTarget);
	Context.OwnedMagicPackClasses.insert(17);
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::MissingComponents);
	Context.OwnedMagicPackClasses.clear();
	Context.SchoolAugmentations[1] = 1;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::MissingComponents);
	Context.OwnedComponentClasses = {101, 102, 103, 105};
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::SelectTarget);

	Context.bComponentsRequired = false;
	Context.SelectedId = Context.PlayerId;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::CannotTargetSelf);
	Context.SelectedId = 0x80000002u;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::TargetUnavailable);
	AcCore::FSpellTargetFacts& Target = Context.SelectedTarget.emplace();
	Target.bStacked = true;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::CannotTargetStack);
	Target.bStacked = false;
	Target.bPlayerOrAttackable = true;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::IncompatibleTarget);
	Target.ItemType = 0x10;
	Target.bPet = true;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::IncompatibleTarget);
	Target.bPet = false;
	Context.bPlayerObjectPresent = false;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::CasterUnavailable);
	Context.bPlayerObjectPresent = true;
	const FSpellCastDecision Targeted = EvaluateSpellCast(Dat, 17, Context);
	assert(Targeted.Outcome == ESpellCastOutcome::SendTargeted && Targeted.bShowCastingNotice);
	const FBytes Packet = EncodeCastTargetedSpell(1, Targeted.TargetId, 17);
	FMagicCombatAction Action{};
	assert(DecodeMagicCombatAction(Packet.data(), Packet.size(), Action));
	assert(std::get<FTargetedSpell>(Action.Payload).TargetId == Context.SelectedId);
	Spell.Formula[4] = 0x39;
	Context.SelectedId = Context.PlayerId;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::SendTargeted);

	Spell.Flags = 8;
	const FSpellCastDecision Self = EvaluateSpellCast(Dat, 17, Context);
	assert(Self.Outcome == ESpellCastOutcome::SendTargeted && Self.TargetId == Context.PlayerId && !Self.bShowCastingNotice);
	Spell.Flags = 0;
	Spell.Formula[4] = 0x3A;
	assert(EvaluateSpellCast(Dat, 17, Context).Outcome == ESpellCastOutcome::SendUntargeted);
}

static void TestAppraisal()
{
	FSpellBase Spell{};
	Spell.BaseMana = -25;
	Spell.ManaPerTarget = 7;
	assert(GetDisplayedSpellMana(Spell).Base == 0 && GetDisplayedSpellMana(Spell).PerTarget == 7);
	Spell.BaseMana = 45;
	Spell.ManaPerTarget = -1;
	assert(GetDisplayedSpellMana(Spell).Base == 45 && GetDisplayedSpellMana(Spell).PerTarget == 0);

	Spell.BaseRange = 5;
	Spell.RangePerSkill = 0.5;
	Spell.School = 3;
	assert(GetDisplayedSpellRange(Spell, {5, 10, 50, 70, 30}) == 30);
	Spell.School = 0;
	assert(GetDisplayedSpellRange(Spell, {5, 10, 50, 70, 30}) == 40);
	assert(GetDisplayedSpellRange(Spell, {5, 10, 50, 170, 30}) == 75);
}

int main(int ArgumentCount, char** Arguments)
{
	TestSpellDat();
	TestFormulas();
	TestCastDecision();
	TestAppraisal();
	if (ArgumentCount == 2)
	{
		FDatContainer Portal;
		assert(Portal.Open(Arguments[1]));
		FSpellDat Dat{};
		assert(ReadSpellDat(Portal, Dat));
		std::printf("%zu spells, %zu components, %zu component classes, %zu magic pack classes\n",
			Dat.Spells.size(), Dat.Components.size(), Dat.ComponentClasses.size(), Dat.SchoolPackClasses.size());
	}
}
