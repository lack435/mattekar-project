#include "AcTargetAppraisalContent.h"

#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcItemExamineLines.h"
#include "AcItemTooltipText.h"
#include "AcMagicModel.h"
#include "AcTargetHud.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "ac_bridge_protocol.h"

#define LOCTEXT_NAMESPACE "MattekarTargetHud"

/** How many of the object's spells are named before "and N more". */
static constexpr int32 GAcTargetMaxSpellRows = 8;

static FText AcTargetProtectionLabel(int32 Index)
{
	static const FText Labels[] = {
		LOCTEXT("ProtSlashing", "Slashing"), LOCTEXT("ProtPiercing", "Piercing"),
		LOCTEXT("ProtBludgeoning", "Bludgeoning"), LOCTEXT("ProtCold", "Cold"), LOCTEXT("ProtFire", "Fire"),
		LOCTEXT("ProtAcid", "Acid"), LOCTEXT("ProtElectric", "Electric"), LOCTEXT("ProtNether", "Nether"),
	};
	return Index >= 0 && Index < UE_ARRAY_COUNT(Labels) ? Labels[Index] : FText::GetEmpty();
}

static FText AcTargetVital(int32 Current, int32 Maximum)
{
	return FText::Format(LOCTEXT("VitalValue", "{0} / {1}"), FText::AsNumber(Current), FText::AsNumber(Maximum));
}

/** A damage type's words mid-sentence ("slashing"), empty when the mask names none. */
static FString AcTargetDamageWords(int64 DamageTypeMask)
{
	FString Types = AcInventoryHelpers::DamageTypeLabel(DamageTypeMask).ToString();
	if (!Types.IsEmpty())
	{
		Types[0] = FChar::ToLower(Types[0]);
	}
	return Types;
}

static void AcTargetAppendWeapon(const FAcUiAppraisal& Appraisal, FAcUiRichTooltipContent& Out)
{
	FAcUiRichTooltipContent Lines;
	if (Appraisal.bHasWeapon)
	{
		if (Appraisal.WeaponDamage > 0)
		{
			FText Damage = AcItemTooltipText::DamageRange(Appraisal.WeaponDamage, Appraisal.DamageVariance);
			const FString Types = AcTargetDamageWords(Appraisal.DamageType);
			if (!Types.IsEmpty())
			{
				Damage = FText::Format(LOCTEXT("DamageWithType", "{0}, {1}"), Damage, FText::FromString(Types));
			}
			Lines.AddRow(LOCTEXT("RowDamage", "Damage"), Damage);
		}
		if (Appraisal.DamageMod > 0.0f && !AcItemTooltipText::IsNoBonus(Appraisal.DamageMod))
		{
			Lines.AddRow(LOCTEXT("RowDamageMod", "Damage modifier"), AcItemTooltipText::Bonus(Appraisal.DamageMod));
		}
		if (Appraisal.WeaponTime > 0)
		{
			Lines.AddRow(LOCTEXT("RowSpeed", "Speed"), AcItemTooltipText::Speed(Appraisal.WeaponTime));
		}
		if (Appraisal.WeaponOffense > 0.0f && !AcItemTooltipText::IsNoBonus(Appraisal.WeaponOffense))
		{
			Lines.AddRow(LOCTEXT("RowAttack", "Attack bonus"), AcItemTooltipText::Bonus(Appraisal.WeaponOffense));
		}
	}
	if (Appraisal.bHasWeaponDefense && Appraisal.WeaponDefense > 0.0f && !AcItemTooltipText::IsNoBonus(Appraisal.WeaponDefense))
	{
		Lines.AddRow(LOCTEXT("RowMeleeDefense", "Melee defense bonus"), AcItemTooltipText::SmallBonus(Appraisal.WeaponDefense));
	}
	if (!Lines.IsEmpty())
	{
		Out.AddSeparator().AddSection(LOCTEXT("SectionWeapon", "Weapon"));
		Out.Lines.Append(Lines.Lines);
	}
}

static void AcTargetAppendArmor(const FAcUiAppraisal& Appraisal, FAcUiRichTooltipContent& Out)
{
	// The examine panel hides the armor lines at armor level 0.
	if (!Appraisal.bHasArmorLevel || Appraisal.ArmorLevel <= 0)
	{
		return;
	}
	Out.AddSeparator().AddSection(LOCTEXT("SectionArmor", "Armor"));
	Out.AddRow(LOCTEXT("RowArmorLevel", "Armor level"), FText::AsNumber(Appraisal.ArmorLevel));
	if (!Appraisal.bHasArmor || Appraisal.ArmorMods.Num() < 8)
	{
		return;
	}
	// The panel's order: fire before cold (ArmorMods holds cold first).
	static constexpr int32 PanelOrder[] = {0, 1, 2, 4, 3, 5, 6, 7};
	for (const int32 Index : PanelOrder)
	{
		const float Modifier = Appraisal.ArmorMods[Index];
		Out.AddRow(AcTargetProtectionLabel(Index), AcItemTooltipText::Protection(Appraisal.ArmorLevel, Modifier),
			Modifier < -0.0002f ? EAcUiTone::Negative : EAcUiTone::Normal);
	}
}

/**
 * One attribute row as retail's examine panel draws it (#2283): CreatureAppraisalProfile::InqAttribute fails on
 * 0 and AttributeInfoRegion::Update then prints "???" (the string at RVA 0x3B2014), so an unknown one keeps its
 * row, muted.
 */
static void AcTargetAddAttribute(const FText& Label, int64 Value, FAcUiRichTooltipContent& Out)
{
	if (Value > 0)
	{
		Out.AddRow(Label, FText::AsNumber(Value));
	}
	else
	{
		Out.AddRow(Label, LOCTEXT("AttributeUnknown", "???"), EAcUiTone::Muted);
	}
}

static void AcTargetAppendCreature(const FAcUiAppraisal& Appraisal, FAcUiRichTooltipContent& Out)
{
	if (!Appraisal.bHasCreature)
	{
		return;
	}
	// Attributes supplement the vitals also shown on the world tooltip.
	Out.AddSeparator().AddSection(LOCTEXT("SectionCreature", "Creature"));
	const bool bShowAttributeValues = Appraisal.bSuccess && Appraisal.bHasCreatureAttributes;
	if (bShowAttributeValues || !Appraisal.bSuccess)
	{
		const auto AddAttribute = [&Out, bShowAttributeValues](const FText& Label, int64 Value)
		{
			AcTargetAddAttribute(Label, bShowAttributeValues ? Value : 0, Out);
		};
		AddAttribute(LOCTEXT("RowStrength", "Strength"), Appraisal.CreatureStrength);
		AddAttribute(LOCTEXT("RowEndurance", "Endurance"), Appraisal.CreatureEndurance);
		AddAttribute(LOCTEXT("RowCoordination", "Coordination"), Appraisal.CreatureCoordination);
		AddAttribute(LOCTEXT("RowQuickness", "Quickness"), Appraisal.CreatureQuickness);
		AddAttribute(LOCTEXT("RowFocus", "Focus"), Appraisal.CreatureFocus);
		AddAttribute(LOCTEXT("RowSelf", "Self"), Appraisal.CreatureSelf);
	}
	if (!Appraisal.bSuccess)
	{
		const int32 Current = Appraisal.CreatureHealth;
		const int32 Maximum = Appraisal.CreatureHealthMax;
		if (Current > 0 && Maximum > 0)
		{
			const int64 Share = (int64{100} * Current + Maximum / 2) / Maximum;
			Out.AddRow(LOCTEXT("RowHealth", "Health"),
				FText::Format(LOCTEXT("AppraisedHealthShare", "{0}%"), FText::AsNumber(Share)));
		}
		else
		{
			AcTargetAddAttribute(LOCTEXT("RowHealth", "Health"), 0, Out);
		}
		AcTargetAddAttribute(LOCTEXT("RowStamina", "Stamina"), 0, Out);
		AcTargetAddAttribute(LOCTEXT("RowMana", "Mana"), 0, Out);
		return;
	}
	Out.AddRow(LOCTEXT("RowHealth", "Health"), AcTargetVital(Appraisal.CreatureHealth, Appraisal.CreatureHealthMax));
	Out.AddRow(LOCTEXT("RowStamina", "Stamina"), AcTargetVital(Appraisal.CreatureStamina, Appraisal.CreatureStaminaMax));
	Out.AddRow(LOCTEXT("RowMana", "Mana"), AcTargetVital(Appraisal.CreatureMana, Appraisal.CreatureManaMax));
}

/** The text of the examine panel's first entry of Kind, empty when it showed none. */
static FString AcTargetExamineText(const FAcUiAppraisal& Appraisal, EAcUiExamineKind Kind)
{
	const FAcUiExamineEntry* Entry = Appraisal.Examine.FindByPredicate([Kind](const FAcUiExamineEntry& Candidate)
	{
		return Candidate.Kind == Kind;
	});
	return Entry != nullptr ? Entry->Value.TrimStartAndEnd() : FString();
}

/**
 * #3804: the lines retail's examine panel shows under the name, in its words and order: a creature's type; a
 * character's title when it is more than the name (an allegiance rank title), heritage, profession, PK status
 * and allegiance name.
 */
static void AcTargetAppendExamineHeadlines(const FAcUiAppraisal& Appraisal, FAcUiRichTooltipContent& Out)
{
	const FString Title = AcTargetExamineText(Appraisal, EAcUiExamineKind::Title);
	if (!Title.IsEmpty() && Title != Appraisal.Name.TrimStartAndEnd())
	{
		Out.AddNote(FText::FromString(Title), EAcUiTone::Normal);
	}
	static constexpr EAcUiExamineKind Order[] = {
		EAcUiExamineKind::Species, EAcUiExamineKind::Heritage, EAcUiExamineKind::Profession,
		EAcUiExamineKind::PkStatus, EAcUiExamineKind::Allegiance,
	};
	for (const EAcUiExamineKind Kind : Order)
	{
		const FString Text = AcTargetExamineText(Appraisal, Kind);
		if (!Text.IsEmpty())
		{
			Out.AddNote(FText::FromString(Text), EAcUiTone::Normal);
		}
	}
}

/**
 * #3804: the examine panel's misc-info rows (society, allegiance, armor levels, ratings, birth, age, deaths, titles,
 * ...) in its order, a rule where retail leaves a blank row. A row's label loses its trailing colon (the row lays
 * label and value out in columns); one with only a label, retail's "* = Unenchantable" footnote, is a note.
 */
static void AcTargetAppendExamineLines(const FAcUiAppraisal& Appraisal, FAcUiRichTooltipContent& Out)
{
	FAcUiRichTooltipContent Rows;
	bool bBreakPending = false;
	for (const FAcUiExamineEntry& Entry : Appraisal.Examine)
	{
		if (Entry.Kind != EAcUiExamineKind::Line)
		{
			continue;
		}
		FString Label = Entry.Label.TrimStartAndEnd();
		const FString Value = Entry.Value.TrimStartAndEnd();
		if (Label.IsEmpty() && Value.IsEmpty())
		{
			bBreakPending = !Rows.IsEmpty();
			continue;
		}
		if (bBreakPending)
		{
			Rows.AddSeparator();
			bBreakPending = false;
		}
		const EAcUiTone Tone = Entry.Tone == EAcUiExamineTone::OwnSociety ? EAcUiTone::Positive
			: Entry.Tone == EAcUiExamineTone::RivalSociety ? EAcUiTone::Negative : EAcUiTone::Normal;
		if (Value.IsEmpty())
		{
			Rows.AddNote(FText::FromString(Label));
		}
		else if (Label.IsEmpty())
		{
			Rows.AddNote(FText::FromString(Value), Tone);
		}
		else
		{
			Label.RemoveFromEnd(TEXT(":"));
			Rows.AddRow(FText::FromString(Label), FText::FromString(Value), Tone);
		}
	}
	if (Appraisal.bExamineTruncated)
	{
		Rows.AddNote(LOCTEXT("ExamineTruncated", "And more."));
	}
	if (Rows.IsEmpty())
	{
		return;
	}
	if (!Out.IsEmpty())
	{
		Out.AddSeparator();
	}
	Out.Lines.Append(Rows.Lines);
}

static void AcTargetAppendSpells(const FAcUiAppraisal& Appraisal, const FAcUiInventoryDetail& Detail,
	const UAcMagicModel* Magic, FAcUiRichTooltipContent& Out)
{
	if (Detail.MagicState != static_cast<int32>(AC_ITEM_DETAIL_KNOWN) || Detail.Spells.IsEmpty())
	{
		return;
	}
	Out.AddSeparator().AddSection(LOCTEXT("SectionSpells", "Spells"));
	int32 Shown = 0;
	for (const int64 Listed : Detail.Spells)
	{
		if (Shown == GAcTargetMaxSpellRows)
		{
			break;
		}
		++Shown;
		FAcItemSpellStatus Status;
		if (Magic != nullptr)
		{
			Status = Magic->DescribeItemSpell(Appraisal.Iid, Listed, false);
		}
		const bool bNamed = Status.Spell != nullptr && !Status.Spell->Name.IsEmpty();
		Out.AddRow(bNamed ? FText::FromString(Status.Spell->Name) : LOCTEXT("UnknownSpell", "Unknown spell"),
			FText::GetEmpty(), bNamed ? EAcUiTone::Normal : EAcUiTone::Muted);
	}
	const int32 Hidden = Detail.Spells.Num() - Shown;
	if (Hidden > 0)
	{
		Out.AddNote(FText::Format(LOCTEXT("MoreSpells", "And {0} more."), FText::AsNumber(Hidden)));
	}
	else if ((Detail.Flags & AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED) != 0)
	{
		Out.AddNote(LOCTEXT("SpellsTruncated", "And more."));
	}
}

static void AcTargetAppendInscription(const FAcUiInventoryDetail& Detail, FAcUiRichTooltipContent& Out)
{
	if (Detail.TextState != static_cast<int32>(AC_ITEM_DETAIL_KNOWN) || Detail.Text.TrimStartAndEnd().IsEmpty())
	{
		return;
	}
	Out.AddSeparator().AddSection(LOCTEXT("SectionInscription", "Inscription"));
	FString Text = Detail.Text.TrimStartAndEnd();
	if ((Detail.Flags & AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED) != 0)
	{
		Text += TEXT("...");
	}
	Out.AddNote(FText::FromString(Text), EAcUiTone::Normal);
	// #4010: signed as retail's examine panel signs it.
	if (!Detail.Extras.Inscription.ScribeName.IsEmpty())
	{
		Out.AddNote(FText::Format(LOCTEXT("InscriptionScribe", "--{0}"),
			FText::FromString(Detail.Extras.Inscription.ScribeName)), EAcUiTone::Muted);
	}
}

/** Group's lines under a rule (none before the first group) and, when it has one, its heading; nothing for an empty group. */
static void AcTargetAppendGroup(const FAcUiRichTooltipContent& Group, const FText& Heading, FAcUiRichTooltipContent& Out)
{
	if (Group.IsEmpty())
	{
		return;
	}
	if (!Out.IsEmpty())
	{
		Out.AddSeparator();
	}
	if (!Heading.IsEmpty())
	{
		Out.AddSection(Heading);
	}
	Out.Lines.Append(Group.Lines);
}

static void AcTargetAppendRetailBlankLine(FAcUiRichTooltipContent& Out)
{
	if (!Out.IsEmpty())
	{
		// Stock's item formatter can leave adjacent empty lines between independent blocks.
		Out.Lines.Add({EAcUiRichTooltipLineKind::Separator, FText::GetEmpty(), FText::GetEmpty(), EAcUiTone::Normal});
	}
}

static void AcTargetAppendRetailParagraph(const FAcUiRichTooltipContent& Paragraph, FAcUiRichTooltipContent& Out)
{
	if (!Paragraph.IsEmpty())
	{
		AcTargetAppendRetailBlankLine(Out);
		Out.Lines.Append(Paragraph.Lines);
	}
}

/**
 * Everything retail's examine panel shows of an item whose detail record is known: the Inventory's item tooltip
 * lines in full detail (the rarer properties too), in one column. In the target frame's Details (#7751) every spell
 * is listed by name right after the item's value and make, so a suit's spells read at a glance, and their
 * descriptions follow everything else (or sit under each spell, or are left out: Settings' Examine Spell
 * Descriptions).
 */
static void AcTargetAppendItem(const FAcUiAppraisal& Appraisal, const FAcUiInventoryDetail& Record, const UAcMagicModel* Magic,
	UTexture2D* PyrealIcon, const UAcInventoryDomain* Inventory, AcTargetAppraisalContent::EStyle Style,
	EAcExamineSpellDescriptions Descriptions, FAcUiRichTooltipContent& Out)
{
	const bool bRetailExamination = Style == AcTargetAppraisalContent::EStyle::RetailExamination;
	// The Inventory's row when the player holds it (whether it is wielded); else only its id.
	FAcUiInventoryItem Item;
	const UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	if (Model == nullptr || !Model->FindItem(Appraisal.Iid, Item))
	{
		Item = FAcUiInventoryItem();
		Item.Iid = Appraisal.Iid;
	}
	AcItemExamineLines::FContext Context{Item, &Record, PyrealIcon, Magic,
		Inventory != nullptr ? Inventory->GetCharacterModel() : nullptr, Inventory, true};
	Context.bRetailExamination = bRetailExamination;
	FAcUiRichTooltipContent SpellDescriptions;
	if (!bRetailExamination)
	{
		Context.OwnSpellRowLimit = -1;
		Context.EnchantmentRowLimit = -1;
		Context.SeparateDescriptions = Descriptions == EAcExamineSpellDescriptions::AtEnd ? &SpellDescriptions : nullptr;
		Context.bOmitDescriptions = Descriptions == EAcExamineSpellDescriptions::Off;
	}
	FAcUiRichTooltipContent Basics;
	FAcUiRichTooltipContent Weapon;
	FAcUiRichTooltipContent Armor;
	FAcUiRichTooltipContent Usage;
	FAcUiRichTooltipContent Use;
	FAcUiRichTooltipContent Requirements;
	FAcUiRichTooltipContent Properties;
	AcItemExamineLines::FLines Spells;
	AcItemExamineLines::FLines Enchantments;
	AcItemExamineLines::FRetailMagicParagraphs RetailMagic;
	bool bHasDescription = false;
	bool bLeftOut = false;
	bool bHasMore = false;
	AcItemExamineLines::AppendBasics(Context, Basics);
	AcItemExamineLines::AppendWeapon(Context, Weapon);
	AcItemExamineLines::AppendArmor(Context, Armor);
	AcItemExamineLines::AppendMagic(Context, Spells, Enchantments, bHasDescription, bLeftOut,
		bRetailExamination ? &RetailMagic : nullptr);
	AcItemExamineLines::AppendUsage(Context, Usage);
	AcItemExamineLines::AppendRequirements(Context, Requirements);
	AcItemExamineLines::AppendUse(Context, Use, /*bIncludeBookPageCount*/ !bRetailExamination);
	AcItemExamineLines::AppendProperties(Context, Properties, bHasMore);

	// The panel's order. Spells, Enchantments and Requirements carry their own headings. The Details put the spells
	// (and the enchantments on it) right after the value and make, as retail's panel names them before its protections.
	AcTargetAppendGroup(Basics, FText::GetEmpty(), Out);
	if (bRetailExamination)
	{
		Out.Lines.Append(Weapon.Lines);
		AcTargetAppendRetailParagraph(Armor, Out);
	}
	else
	{
		AcTargetAppendGroup(Spells.Content, FText::GetEmpty(), Out);
		AcTargetAppendGroup(Enchantments.Content, FText::GetEmpty(), Out);
		AcTargetAppendGroup(Weapon, LOCTEXT("SectionWeapon", "Weapon"), Out);
		AcTargetAppendGroup(Armor, LOCTEXT("SectionArmor", "Armor"), Out);
	}
	if (bRetailExamination)
	{
		AcTargetAppendRetailParagraph(RetailMagic.Summary, Out);
		AcTargetAppendRetailBlankLine(Out);
		if (!Properties.IsEmpty())
		{
			Out.Lines.Append(Properties.Lines);
			AcTargetAppendRetailBlankLine(Out);
		}
		AcTargetAppendRetailParagraph(Usage, Out);
		AcTargetAppendGroup(Requirements, FText::GetEmpty(), Out);
		AcTargetAppendRetailParagraph(Use, Out);
		const FAcItemUse& ItemUse = Record.Extras.Use;
		if (ItemUse.Has(AC_ITEM_USE_PAGES))
		{
			FAcUiRichTooltipContent PageCount;
			PageCount.AddNote(FText::Format(LOCTEXT("RetailBookPageCount", "{0} of {1} pages full."),
				FText::AsNumber(ItemUse.PagesUsed), FText::AsNumber(ItemUse.PagesMax)));
			AcTargetAppendRetailParagraph(PageCount, Out);
		}
		if (Record.Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD))
		{
			Out.AddNote(LOCTEXT("RetailCannotBeSold", "This item cannot be sold."));
		}
		AcTargetAppendRetailParagraph(RetailMagic.Facts, Out);
		AcTargetAppendRetailParagraph(Spells.Content, Out);
		AcTargetAppendRetailParagraph(Enchantments.Content, Out);
	}
	else
	{
		AcTargetAppendGroup(Usage, FText::GetEmpty(), Out);
		AcTargetAppendGroup(Requirements, FText::GetEmpty(), Out);
		AcTargetAppendGroup(Use, FText::GetEmpty(), Out);
		AcTargetAppendGroup(Properties, FText::GetEmpty(), Out);
		AcTargetAppendInscription(Record, Out);
	}
	const FAcItemExamine& Examine = Record.Extras.Examine;
	if (Examine.Has(AC_ITEM_EXAMINE_DESCRIPTION) && !Examine.Description.TrimStartAndEnd().IsEmpty())
	{
		FAcUiRichTooltipContent Description;
		Description.AddNote(FText::FromString(Examine.Description), EAcUiTone::Muted);
		if ((Examine.Truncated & AC_ITEM_EXAMINE_DESCRIPTION) != 0)
		{
			Description.AddNote(LOCTEXT("DescriptionTruncated", "Description shortened."), EAcUiTone::Muted);
		}
		if (bRetailExamination)
		{
			AcTargetAppendRetailParagraph(Description, Out);
		}
		else
		{
			AcTargetAppendGroup(Description, FText::GetEmpty(), Out);
		}
	}
	AcTargetAppendGroup(SpellDescriptions, LOCTEXT("SectionSpellDescriptions", "Spell descriptions"), Out);
}

FAcUiRichTooltipContent AcTargetAppraisalContent::Build(const FAcUiAppraisal& Appraisal, const FAcUiInventoryDetail* Detail,
	const UAcMagicModel* Magic, UTexture2D* PyrealIcon, const UAcInventoryDomain* Inventory, EStyle Style,
	EAcExamineSpellDescriptions Descriptions)
{
	FAcUiRichTooltipContent Out;
	if (Appraisal.Iid == 0)
	{
		return Out;
	}
	if (!Appraisal.bSuccess)
	{
		Out.AddNote(LOCTEXT("AppraisalFailed", "Appraisal failed."), EAcUiTone::Warning);
		if (Appraisal.bHasCreature)
		{
			const FString Species = AcTargetExamineText(Appraisal, EAcUiExamineKind::Species);
			if (!Species.IsEmpty())
			{
				Out.AddNote(FText::FromString(Species));
			}
			AcTargetAppendCreature(Appraisal, Out);
		}
		else if (Detail && Detail->Iid == Appraisal.Iid)
		{
			AcItemExamineLines::AppendRemainingUses(Detail->Extras.Use, Out);
		}
		return Out;
	}
	// A detail record for another object says nothing about this one.
	const FAcUiInventoryDetail* Record = Detail != nullptr && Detail->Iid == Appraisal.Iid ? Detail : nullptr;
	// A creature as the UI model tells one (UAcUiModel::IngestAppraisal): its payload, or its item type when the
	// client had no creature to read.
	constexpr int64 ItemTypeCreature = 0x10;
	const bool bCreature = Appraisal.bHasCreature || (Appraisal.bHasItemType && (Appraisal.ItemType & ItemTypeCreature) != 0);
	// A stale record (the item left the Inventory mid-request) keeps old detail: it stays on the appraisal's lines.
	if (Record != nullptr && !bCreature && Record->State == EAcUiInventoryDetailState::Known)
	{
		// The Inventory keeps the appraisal half only for what it lists (owned, a vendor's, an open container's);
		// a ground item's record holds the detail half alone. This appraisal is the answer shown, so merge it in.
		FAcUiInventoryDetail Merged = *Record;
		UAcUiInventoryModel::ApplyAppraisalToDetail(Merged, Appraisal);
		AcTargetAppendItem(Appraisal, Merged, Magic, PyrealIcon, Inventory, Style, Descriptions, Out);
		if (Out.IsEmpty())
		{
			Out.AddNote(LOCTEXT("NothingMore", "Nothing more to tell."));
		}
		return Out;
	}
	AcTargetAppendExamineHeadlines(Appraisal, Out);
	if (Appraisal.bHasValue)
	{
		Out.AddRow(LOCTEXT("RowValue", "Value"), FText::AsNumber(Appraisal.Value), EAcUiTone::Normal, PyrealIcon);
	}
	if (Appraisal.bHasEncumbrance)
	{
		Out.AddRow(LOCTEXT("RowBurden", "Burden"), FText::AsNumber(Appraisal.Encumbrance));
	}
	if (Appraisal.bHasWorkmanship && Appraisal.Workmanship >= 1)
	{
		Out.AddRow(LOCTEXT("RowWorkmanship", "Workmanship"), AcItemTooltipText::Workmanship(Appraisal.Workmanship));
	}
	AcTargetAppendWeapon(Appraisal, Out);
	AcTargetAppendArmor(Appraisal, Out);
	AcTargetAppendCreature(Appraisal, Out);
	AcTargetAppendExamineLines(Appraisal, Out);
	if (Record != nullptr)
	{
		AcTargetAppendSpells(Appraisal, *Record, Magic, Out);
		if (Style == EStyle::TargetDetails)
		{
			AcTargetAppendInscription(*Record, Out);
		}
	}
	if (Out.IsEmpty())
	{
		Out.AddNote(LOCTEXT("NothingMore", "Nothing more to tell."));
	}
	return Out;
}

FAcUiRichTooltipContent AcTargetAppraisalContent::BuildWait(AcTargetHud::EDetailsWait Wait)
{
	FAcUiRichTooltipContent Out;
	switch (Wait)
	{
	case AcTargetHud::EDetailsWait::Appraising:
		Out.AddNote(LOCTEXT("Appraising", "Appraising..."));
		break;
	case AcTargetHud::EDetailsWait::NoAnswer:
		Out.AddNote(LOCTEXT("NoAnswer", "The appraisal didn't come back. Examine to try again."), EAcUiTone::Warning);
		break;
	case AcTargetHud::EDetailsWait::None:
		break;
	}
	return Out;
}

#undef LOCTEXT_NAMESPACE
