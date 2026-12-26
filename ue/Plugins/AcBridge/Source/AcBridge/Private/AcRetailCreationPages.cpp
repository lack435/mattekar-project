#include "AcRetailCreationScreen.h"

#include "Algo/Find.h"
#include "AcCharacterDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPreWorldArt.h"
#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldCreationSkills.h"
#include "AcPreWorldDomain.h"
#include "AcServerFeatures.h"

static constexpr uint32 CreationPartsLayout = 0x2100004C;
/** The Summary page's how-to text (gmCGSummaryPage::m_pHowToText), scrolled by 0x10000401. */
static constexpr uint32 CreationSummaryHowTo = 0x10000404;
static constexpr uint32 HeritageButtons[] = {
	0x100003BF, 0x100003C1, 0x100003C2, 0x100003C3, 0x10000590, 0x10000591,
	0x100005A9, 0x100005BF, 0x100005C4, 0x100005C7, 0x100005C8, 0x100005E8, 0x100005F1
};
static constexpr uint32 HeritageStates[] = {
	0x10000021, 0x10000022, 0x10000023, 0x10000024, 0x10000058, 0x10000059,
	0x1000005A, 0x1000005B, 0x1000005C, 0x1000005D, 0x1000005E, 0x1000005F, 0x10000060
};
static constexpr int32 HeritageKeys[] = {1, 2, 3, 4, 5, 10, 6, 11, 9, 12, 13, 7, 8};
static constexpr int32 ProfessionIndices[] = {0, 1, 3, 4, 5, 6, 2};

static FString CreationOptionLabel(const UAcPreWorldDomain& Domain, uint32 Kind, int32 Value)
{
	const AcPreWorldCreationProposal& Draft = Domain.GetPresentedCreation();
	for (const FAcPreWorldCreationOptionState& Option : Domain.GetModel()->GetCreationCatalog().Options)
	{
		if (Option.Kind == Kind && static_cast<int32>(Option.NativeIndex) == Value &&
			(Option.HeritageKey == 0 || Option.HeritageKey ==
				(Kind == AC_PREWORLD_CREATION_OPTION_HERITAGE ? static_cast<uint32>(Value) : Draft.heritage_key)) &&
			!Option.Label.IsEmpty())
		{
			return Option.Label;
		}
	}
	return FString();
}

// The Summary page's how-to text, as retail's gmCGSummaryPage::SetHowToText (0x47B1E0) builds it from the character
// generation strings: how to name the character, sample names for its heritage and gender, then the closing advice.
static FString SummaryHowToText(uint32 Heritage, uint32 Gender)
{
	static constexpr uint32 CharacterGenerationStringTable = 0x23000002;
	static constexpr const char* NameRows[][2] = {
		{"ID_CharGen_AluMaleNames", "ID_CharGen_AluFemaleNames"},
		{"ID_CharGen_GharuMaleNames", "ID_CharGen_GharuFemaleNames"},
		{"ID_CharGen_ShoMaleNames", "ID_CharGen_ShoFemaleNames"},
		{"ID_CharGen_ViaMaleNames", "ID_CharGen_ViaFemaleNames"},
		{"ID_CharGen_ShadMaleNames", "ID_CharGen_ShadFemaleNames"},
		{"ID_CharGen_GearMaleNames", "ID_CharGen_GearFemaleNames"},
		{"ID_CharGen_AunTMaleNames", "ID_CharGen_AunTFemaleNames"},
		{"ID_CharGen_LugMaleNames", "ID_CharGen_LugFemaleNames"},
		{"ID_CharGen_EmpMaleNames", "ID_CharGen_EmpFemaleNames"},
		{"ID_CharGen_ShadMaleNames", "ID_CharGen_ShadFemaleNames"},
		{"ID_CharGen_UndMaleNames", "ID_CharGen_UndFemaleNames"},
		{"ID_CharGen_OlthoiMaleNames", "ID_CharGen_OlthoiFemaleNames"},
		{"ID_CharGen_OlthoiMaleNames", "ID_CharGen_OlthoiFemaleNames"}};
	const IAcOriginalViewUiAppearance& Appearance = IAcOriginalViewUiAppearance::GetRetail().Get();
	const auto Row = [&Appearance](const char* Key) { return Appearance.FormatRetailText(CharacterGenerationStringTable, Key, {}); };
	FString Text = Row("ID_CharGen_SummaryHowTo");
	// Retail's heritage ids run 1 to 13 (Penumbraen, 10, shares the Umbraen names); another shows no names.
	if (Heritage >= 1 && Heritage <= UE_ARRAY_COUNT(NameRows))
	{
		Text += Row(NameRows[Heritage - 1][Gender == 2 ? 1 : 0]);
	}
	return Text + Row("ID_CharGen_SummaryHowToEnd");
}

void UAcRetailCreationScreen::PresentPageHelp(int32 ShownPage)
{
	// A page's help box and its text, the layout's own entry in the character generation strings (0x23000002). Retail
	// wraps it, as a text element that is not one line (UICore_Text_one_line 0); the panel draws a layout's text as
	// one-line labels cut off at the box's edge, so it goes in as a wrapped document, with its box's scroll bar (#8351).
	struct FPageHelp
	{
		int32 Page;
		uint32 ElementId;
		uint32 Row;
	};
	static constexpr FPageHelp PageHelps[] = {
		{1, 0x100003EC, 0x0236C7EF}, // Profession: HowToBackground
		{2, 0x100003FD, 0x01706653}, // Skills: SkillDescBox
		{3, 0x100003AB, 0x029124C3}}; // Appearance: AppearanceTextBox
	for (const FPageHelp& Help : PageHelps)
	{
		if (Help.Page == ShownPage)
		{
			Window->SetTextDocument(Help.ElementId,
				{IAcOriginalViewUiAppearance::GetRetail()->FormatRetailText(0x23000002, Help.Row, {})});
		}
	}
}

void UAcRetailCreationScreen::PresentHeritage()
{
	const uint32 Heritage = Domain->GetPresentedCreation().heritage_key;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(HeritageButtons); ++Index)
	{
		const bool bOffered = !CreationOptionLabel(*Domain, AC_PREWORLD_CREATION_OPTION_HERITAGE, HeritageKeys[Index]).IsEmpty();
		Window->SetVisible(HeritageButtons[Index], bOffered);
		Window->SetState(HeritageButtons[Index], Heritage == static_cast<uint32>(HeritageKeys[Index]) ? 0x10000017 : 0x10000016);
		Window->SetGhosted(HeritageButtons[Index], !CanEdit());
	}
	if (const int32* Index = Algo::Find(HeritageKeys, static_cast<int32>(Heritage)))
	{
		Window->SetState(0x100003BE, HeritageStates[Index - HeritageKeys]);
	}
	if (const FAcPreWorldArtOption* Option = Art ? Art->FindHeritage(Heritage) : nullptr)
	{
		Window->SetTextDocument(0x100003C4, {Option->Lore});
	}
}

void UAcRetailCreationScreen::PresentProfession()
{
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ProfessionIndices); ++Index)
	{
		Window->SetState(0x100003D9u + Index, Draft.template_index == ProfessionIndices[Index] ? 0x10000017 : 0x10000016);
		Window->SetGhosted(0x100003D9u + Index, !CanEdit());
	}
	const int32* Profession = Algo::Find(ProfessionIndices, Draft.template_index);
	Window->SetState(0x100003D8, 0x1000002Bu + (Profession ? Profession - ProfessionIndices : 0));
	static constexpr TCHAR const* AttributeNames[] = {
		TEXT("Strength"), TEXT("Endurance"), TEXT("Coordination"), TEXT("Quickness"), TEXT("Focus"), TEXT("Self")
	};
	for (int32 Index = 0; Index < 6; ++Index)
	{
		const uint32 Row = 0x100003E6u + Index;
		Window->SetChildText(Row, 0x100002ED, AttributeNames[Index]);
		Window->SetChildText(Row, 0x100002EF, FString::FromInt(Draft.attributes[Index]));
		// Each inherited slider shares its DAT child id. Give the hosted instances distinct
		// runtime ids so their positions can be updated independently, keeping the same template.
		Window->SetChildVisible(Row, 0x100002EE, false);
		const uint32 Slider = 0x200003E6u + Index;
		Window->AddTemplateChild(Row, CreationPartsLayout, 0x100002EA, Slider, FIntRect(148, 0, 439, 39));
		// The slider spans retail's 10..100 primary-attribute range.
		Window->SetSliderPosition(Slider, (static_cast<float>(Draft.attributes[Index]) - 10.0f) / 90.0f);
		// The row's lock button and the slider's track both show the lock (re/wire "Attribute sliders and locks").
		const uint32 LockState = Domain->IsCreationAttributeLocked(Index) ? 0x10000019u : 0x10000018u;
		Window->SetChildState(Row, 0x100002EC, LockState);
		Window->SetState(Slider, LockState);
	}
	Window->SetChildText(0x100003E2, 0x100002F1, FString::FromInt(Domain->GetPresentedRemainingAttributeCredits()));
	Window->SetChildText(0x100003E3, 0x100002F3, FString::FromInt(Draft.attributes[1] / 2));
	Window->SetChildText(0x100003E4, 0x100002F3, FString::FromInt(Draft.attributes[1]));
	Window->SetChildText(0x100003E5, 0x100002F3, FString::FromInt(Draft.attributes[5]));
	if (const FAcPreWorldArtOption* Option = Art ? Art->FindProfession(Draft.template_index) : nullptr)
	{
		Window->SetTextDocument(0x100003E0, {AcServerFeatures::GetProfessionText(*this, Option->Lore)});
	}
}

void UAcRetailCreationScreen::PresentTown()
{
	const int32 Town = Domain->GetPresentedCreation().start_area;
	static constexpr int32 TownIndices[] = {3, 0, 2, 1};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(TownIndices); ++Index)
	{
		const uint32 Button = Index == 0 ? 0x1000040Bu : 0x1000040Du + Index - 1;
		Window->SetState(Button, Town == TownIndices[Index] ? 6u : 1u);
		Window->SetGhosted(Button, !CanEdit() || !Domain->GetModel()->GetCreationCatalog().Options.ContainsByPredicate(
			[&](const FAcPreWorldCreationOptionState& Option)
			{
				return Option.Kind == AC_PREWORLD_CREATION_OPTION_START_AREA &&
					static_cast<int32>(Option.NativeIndex) == TownIndices[Index];
			}));
	}
	Window->SetText(0x10000408, CreationOptionLabel(*Domain, AC_PREWORLD_CREATION_OPTION_START_AREA, Town));
	if (const FAcPreWorldArtTown* Option = Art ? Art->FindTown(Town) : nullptr)
	{
		Window->SetTextDocument(0x10000409, {Option->Lore});
	}
}

static void AddCreationTextRow(TArray<FAcRetailListRow>& Rows, const FString& Text, bool bTitle = false)
{
	FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
	Row.TemplateKey = bTitle ? 0x100002FA : 0x100002F8;
	FAcRetailListField& Field = Row.Fields.AddDefaulted_GetRef();
	Field.ElementId = bTitle ? 0x100000FE : 0x100002F9;
	Field.Text = Text;
}

static void AddCreationValueRow(TArray<FAcRetailListRow>& Rows, const FString& Name, int32 Value)
{
	FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
	Row.TemplateKey = 0x100002FB;
	FAcRetailListField& Label = Row.Fields.AddDefaulted_GetRef();
	Label.ElementId = 0x100002FC;
	Label.Text = Name;
	FAcRetailListField& Number = Row.Fields.AddDefaulted_GetRef();
	Number.ElementId = 0x100002FD;
	Number.Text = FString::FromInt(Value);
}

void UAcRetailCreationScreen::PresentSummary()
{
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	TArray<FAcRetailListRow> Rows;
	AddCreationTextRow(Rows, TEXT("Profession: ") + CreationOptionLabel(*Domain, AC_PREWORLD_CREATION_OPTION_TEMPLATE, Draft.template_index));
	AddCreationTextRow(Rows, TEXT("Gender: ") + CreationOptionLabel(*Domain, AC_PREWORLD_CREATION_OPTION_GENDER, Draft.gender_key));
	AddCreationTextRow(Rows, TEXT("Heritage: ") + CreationOptionLabel(*Domain, AC_PREWORLD_CREATION_OPTION_HERITAGE, Draft.heritage_key));
	AddCreationTextRow(Rows, TEXT("Starting Town: ") + CreationOptionLabel(*Domain, AC_PREWORLD_CREATION_OPTION_START_AREA, Draft.start_area));
	AddCreationTextRow(Rows, TEXT("Attributes"), true);
	static constexpr TCHAR const* Names[] = {TEXT("Strength"), TEXT("Endurance"), TEXT("Coordination"),
		TEXT("Quickness"), TEXT("Focus"), TEXT("Self")};
	for (int32 Index = 0; Index < 6; ++Index) { AddCreationValueRow(Rows, Names[Index], Draft.attributes[Index]); }
	AddCreationValueRow(Rows, TEXT("Health"), Draft.attributes[1] / 2);
	AddCreationValueRow(Rows, TEXT("Stamina"), Draft.attributes[1]);
	AddCreationValueRow(Rows, TEXT("Mana"), Draft.attributes[5]);
	AddCreationValueRow(Rows, TEXT("Skill Credits"), Domain->GetPresentedRemainingSkillCredits());
	for (uint32 Level : {3u, 2u})
	{
		AddCreationTextRow(Rows, Level == 3 ? TEXT("Specialized Skills") : TEXT("Trained Skills"), true);
		for (const FAcPreWorldCreationOptionState& Option : Domain->GetModel()->GetCreationCatalog().Options)
		{
			if (Option.Kind == AC_PREWORLD_CREATION_OPTION_SKILL && Option.HeritageKey == 0 &&
				Option.NativeIndex < Draft.skill_count && Draft.skill_levels[Option.NativeIndex] == Level)
			{
				AddCreationValueRow(Rows, Option.Label, AcPreWorldCreationSkills::SkillScore(
					Domain->FindSkillDefinition(Option.NativeIndex), Draft, Option.NativeIndex));
			}
		}
	}
	Window->SetLayoutList(0x10000400, CreationPartsLayout, Rows, INDEX_NONE);
	Window->SetTextDocument(CreationSummaryHowTo, {SummaryHowToText(Draft.heritage_key, Draft.gender_key)});
	const FString Text = Name();
	Window->SetText(0x10000402, !bEditingName && Text.IsEmpty() ? TEXT("[ Name ]") : Text);
	Window->SetTextCaret(0x10000402, bEditingName ? TOptional<int32>(Text.Len()) : TOptional<int32>());
}

void UAcRetailCreationScreen::PresentSkills()
{
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	const FAcPreWorldCreationCatalogState& Catalog = Domain->GetModel()->GetCreationCatalog();
	TArray<const FAcPreWorldCreationOptionState*> Options;
	for (const FAcPreWorldCreationOptionState& Option : Catalog.Options)
	{
		if (Option.Kind == AC_PREWORLD_CREATION_OPTION_SKILL && Option.HeritageKey == 0 &&
			Option.NativeIndex < Draft.skill_count && Draft.skill_levels[Option.NativeIndex] > 0)
		{
			Options.Add(&Option);
		}
	}
	const auto Section = [this, &Draft](uint32 Id)
	{
		const FAcCharacterCatalogEntry* Definition = Domain->FindSkillDefinition(Id);
		return AcPreWorldCreationSkills::SkillSection(Draft.skill_levels[Id], Definition ? Definition->MinimumLevel : 0u);
	};
	Options.RemoveAll([&Section](const FAcPreWorldCreationOptionState* Option)
	{
		return Section(Option->NativeIndex) == AcPreWorldCreationSkills::ESection::Hidden;
	});
	Options.Sort([&Section](const FAcPreWorldCreationOptionState& Left, const FAcPreWorldCreationOptionState& Right)
	{
		const AcPreWorldCreationSkills::ESection LeftSection = Section(Left.NativeIndex);
		const AcPreWorldCreationSkills::ESection RightSection = Section(Right.NativeIndex);
		return LeftSection != RightSection ? LeftSection < RightSection : Left.Label < Right.Label;
	});
	TArray<FAcRetailListRow> Rows;
	SkillRows.Reset();
	AcPreWorldCreationSkills::ESection LastSection = AcPreWorldCreationSkills::ESection::Hidden;
	for (const FAcPreWorldCreationOptionState* Option : Options)
	{
		const uint32 Id = Option->NativeIndex, Level = Draft.skill_levels[Id];
		const AcPreWorldCreationSkills::ESection CurrentSection = Section(Id);
		if (LastSection != CurrentSection)
		{
			FAcRetailListRow& Header = Rows.AddDefaulted_GetRef();
			Header.TemplateKey = 0x100002F4;
			FAcRetailListField& Title = Header.Fields.AddDefaulted_GetRef();
			Title.ElementId = 0x100002F6;
			static constexpr TCHAR const* SectionNames[] = {TEXT("Specialized Skills"), TEXT("Trained Skills"),
				TEXT("Useable Untrained Skills"), TEXT("Unuseable Untrained Skills")};
			Title.Text = SectionNames[static_cast<uint8>(CurrentSection)];
			SkillRows.Add(INDEX_NONE);
			LastSection = CurrentSection;
		}
		FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
		Row.TemplateKey = 0x100002FF;
		SkillRows.Add(Id);
		const AcPreWorldCreationCredits::FSkillCosts Costs = AcPreWorldCreationCredits::SkillCosts(Catalog, Draft.heritage_key, Id);
		for (const TPair<uint32, FString>& Value : {
			TPair<uint32, FString>(0x10000301, Option->Label),
			TPair<uint32, FString>(0x10000302, FString::FromInt(AcPreWorldCreationSkills::SkillScore(Domain->FindSkillDefinition(Id), Draft, Id))),
			TPair<uint32, FString>(0x10000303, FString::FromInt(Level < 3 ? AcPreWorldCreationCredits::SkillStepCost(Costs, Level, Level + 1) : 0)),
			TPair<uint32, FString>(0x10000306, FString::FromInt(Level > 1 ? -AcPreWorldCreationCredits::SkillStepCost(Costs, Level, Level - 1) : 0))})
		{
			FAcRetailListField& Field = Row.Fields.AddDefaulted_GetRef();
			Field.ElementId = Value.Key;
			Field.Text = Value.Value;
		}
		for (int32 Direction : {-1, 1})
		{
			FAcRetailListField& Arrow = Row.Fields.AddDefaulted_GetRef();
			Arrow.ElementId = Direction > 0 ? 0x10000304 : 0x10000305;
			const bool bEnabled = CanEdit() && Domain->CanStepCreation(EAcPreWorldCreationField::Skill, Id, Direction);
			Arrow.DefaultState = bEnabled ? 0x1000001B : 0x1000001A;
			Arrow.bGhosted = !bEnabled;
		}
	}
	Window->SetLayoutList(0x100003F7, CreationPartsLayout, Rows,
		SelectedSkill >= 0 ? SkillRows.IndexOfByKey(SelectedSkill) : INDEX_NONE);
	Window->SetChildText(0x100003F9, 0x100002F3, FString::FromInt(Domain->GetPresentedRemainingSkillCredits()));
	if (const FAcCharacterCatalogEntry* Definition = Domain->FindSkillDefinition(SelectedSkill))
	{
		Window->SetText(0x100003FB, Definition->Name);
		Window->SetWrappedText(0x100003FC, Definition->Description);
	}
}

void UAcRetailCreationScreen::ClickRow(uint32 ListId, int32 Index, const FIntPoint& Pixel)
{
	if (ListId != 0x100003F7 || !SkillRows.IsValidIndex(Index) || SkillRows[Index] == INDEX_NONE || !CanEdit()) { return; }
	SelectedSkill = SkillRows[Index];
	bPresentationDirty = true;
	FIntRect Rect;
	for (int32 Direction : {-1, 1})
	{
		if (Window->FindListRowFieldRect(ListId, Index, Direction > 0 ? 0x10000304 : 0x10000305, Rect) && Rect.Contains(Pixel))
		{
			Domain->StepCreation(EAcPreWorldCreationField::Skill, SelectedSkill, Direction);
		}
	}
	PresentCreation();
}
