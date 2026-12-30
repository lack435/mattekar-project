#include "AcPreWorldDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeSessionTypes.h"
#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldCreationStep.h"
#include "AcPreWorldScreenTestFixture.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldNativeTemplateRefreshTest,
	"Mattekar.UI.PreWorld.NativeTemplateRefreshAfterApply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldNativeTemplateRefreshTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	OpenCreation(*Domain->GetModel());
	FAcPreWorldCreationCatalogState Catalog = Domain->GetModel()->GetCreationCatalog();
	Catalog.Options[4].Label = TEXT("First profession");
	Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_TEMPLATE, 1u, 1u, 0u, TEXT("Second profession")));
	Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_TEMPLATE, 2u, 1u, 0u, TEXT("Third profession")));
	FAcPreWorldCreationStateState State = Domain->GetModel()->GetCreationState();
	const uint32 Attributes[][6] = {{10, 20, 30, 40, 50, 60}, {60, 50, 40, 30, 20, 10}, {20, 30, 40, 50, 60, 70}};
	for (int32 Attribute = 0; Attribute < 6; ++Attribute)
	{
		State.Echo.attributes[Attribute] = Attributes[0][Attribute];
	}
	FAcUiModelTestAccess::SetPreWorldCreation(*Domain->GetModel(), Catalog, State);
	Screen->SetPreWorldDomain(Domain);
	Click(*Screen, PageButtons[1]);
	FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [](uint32) { return true; });
	// No DAT or session is needed: feed the fitted echo at the native tick's
	// boundary, with the same deferred acknowledgement as synchronous Apply.
	Domain->NativeCreation = MakeShared<FAcPreWorldNativeCreation>();
	FAcNativeSessionUpdate Update;
	Update.Phase = EAcNativeSessionPhase::CharacterList;
	Update.Revision = Domain->NativeRevision;
	const int32 Directions[] = {1, 1, 1, -1, -1};
	const int32 ExpectedTemplates[] = {1, 2, 0, 2, 1};
	for (int32 Step = 0; Step < UE_ARRAY_COUNT(Directions); ++Step)
	{
		Screen->AdjustCreationField(EAcPreWorldCreationField::Template, 0, Directions[Step]);
		State.Echo = Domain->GetPresentedCreation();
		const int32 Template = ExpectedTemplates[Step];
		TestEqual(TEXT("the choice changes immediately"), State.Echo.template_index, Template);
		for (int32 Attribute = 0; Attribute < 6; ++Attribute)
		{
			State.Echo.attributes[Attribute] = Attributes[Template][Attribute];
		}
		State.RemainingAttributeCredits = State.TotalAttributeCredits;
		for (uint32 Attribute : Attributes[Template])
		{
			State.RemainingAttributeCredits -= Attribute;
		}
		++State.StateGeneration;
		// Publish before the acknowledgement, as SubmitNativeCreationOperation does.
		FAcUiModelTestAccess::SetPreWorldCreation(*Domain->GetModel(), Catalog, State);
		Domain->PendingOperation = {};
		Domain->bCreationDraftAppliedThisTick = true;
		Domain->TickNative(&Update, 0.0f);
		for (int32 Attribute = 0; Attribute < 6; ++Attribute)
		{
			const FString Name = FString::Printf(TEXT("CreationAttribute%d"), Attribute);
			const UAcUiStepper* Row = Find<UAcUiStepper>(*Screen, *Name);
			if (TestNotNull(*Name, Row))
			{
				TestEqual(FString::Printf(TEXT("step %d attribute %d refreshes without another click"), Step, Attribute),
					Row->GetValue(), static_cast<int32>(Attributes[Template][Attribute]));
			}
		}
		TestTrue(TEXT("the applied template settles"), Domain->CreationDraft.IsSettled());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldNativeHeritageTemplateTest,
	"Mattekar.UI.PreWorld.NativeHeritageTemplateFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldNativeHeritageTemplateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcPreWorldNativeCreation Creator;
	Creator.Generation = 1;
	AcCore::FCreationGender Gender{};
	Gender.Eyes.resize(1);
	Gender.Noses.resize(1);
	Gender.Mouths.resize(1);
	Gender.HairPaletteSetIds.resize(1);
	Gender.EyePaletteIds.resize(1);
	Gender.HairStyles.resize(1);
	Gender.ClothingColors = {7};
	Gender.Shirts = Gender.Trousers = Gender.Footwear = {{"Clothes", 0x10000001, 1}};
	AcCore::FCreationHeritage Heritage{};
	Heritage.AttributeCredits = 330;
	Heritage.SkillCredits = 52;
	Heritage.PrimaryStartingAreas = {0};
	Heritage.Genders = {{1, Gender}, {2, Gender}};
	Heritage.Genders.at(2).Scale = 115;
	Heritage.Templates.resize(7);
	for (AcCore::FCreationTemplate& Profession : Heritage.Templates)
	{
		Profession.Attributes = {55, 55, 55, 55, 55, 55};
	}
	for (uint32 HeritageId = 1; HeritageId <= 13; ++HeritageId)
	{
		Creator.Tables.CharacterGeneration.Heritages.emplace(HeritageId, Heritage);
	}
	Creator.Tables.CharacterGeneration.StartingAreas = {{"Holtburg", {}}, {"Yaraq", {}}, {"Sanamar", {}}};
	Creator.Tables.ClothingPaletteTemplates[0x10000001] = {7};
	Creator.Tables.Skills[1].Costs = {4, 8};
	AcCore::FCreationHeritage& Olthoi = Creator.Tables.CharacterGeneration.Heritages.at(12);
	Olthoi.AttributeCredits = 60;
	Olthoi.SkillCredits = 68;
	Olthoi.Templates = {{"Ripper", 0, 0, {10, 10, 10, 10, 10, 10}, {1}, {}}};
	Creator.Tables.CharacterGeneration.Heritages.at(13).Templates.resize(1);
	Creator.Choice.Heritage = 1;
	Creator.Choice.Gender = 1;
	TestEqual(TEXT("a gender without a size of its own stands as its setup does"), Creator.GetBodyScale(), 1.0f);
	Creator.Choice.Gender = 2;
	TestEqual(TEXT("one with a size stands that large"), Creator.GetBodyScale(), 1.15f);
	Creator.Choice.Template = 6;
	Creator.Choice.StartingArea = 1;
	TestTrue(TEXT("the original seven-template build fits"), Creator.Refit(Creator.Choice, true, true));
	TestEqual(TEXT("opening a draft uses the heritage's default town"), Creator.Choice.StartingArea, 0u);

	AcPreWorldCreationProposal Proposal{};
	Proposal.schema = AC_PREWORLD_CREATION_PROPOSAL_SCHEMA;
	Proposal.catalog_generation_lo = 1;
	Proposal.heritage_key = 1;
	Proposal.gender_key = 2;
	Proposal.template_index = 0;
	Proposal.headgear_style_index = -1;
	Proposal.start_area = 1;
	TestTrue(TEXT("changing only profession accepts the selected town"), Creator.Apply(Proposal, true));
	TestEqual(TEXT("a profession change preserves the explicit Yaraq selection"), Creator.Choice.StartingArea, 1u);
	AcCore::FCreationHeritage& Human = Creator.Tables.CharacterGeneration.Heritages.at(1);
	for (size_t Index = 1; Index < Human.Templates.size(); ++Index)
	{
		Human.Templates[Index].TrainedSkills = {1};
		Human.Templates[Index].SpecializedSkills = {1};
	}
	Human.Templates[6].Attributes = {80, 30, 10, 20, 90, 100};
	Proposal.template_index = 6;
	TestTrue(TEXT("changing profession back accepts the selected town"), Creator.Apply(Proposal, true));
	TestEqual(TEXT("the selected town survives both profession changes"), Creator.Choice.StartingArea, 1u);

	FAcPreWorldCreationCatalogState Catalog;
	FAcPreWorldCreationStateState State;
	Creator.BuildCatalog();
	Creator.CopyPresentation(Catalog, State);
	// #8259: template 0 is retail's Custom choice; a heritage with only one template keeps its DAT name.
	const auto TemplateLabel = [&Catalog](uint32 HeritageKey, uint32 Index)
	{
		for (const FAcPreWorldCreationOptionState& Option : Catalog.Options)
		{
			if (Option.Kind == AC_PREWORLD_CREATION_OPTION_TEMPLATE && Option.HeritageKey == HeritageKey &&
				Option.NativeIndex == Index)
			{
				return Option.Label;
			}
		}
		return FString(TEXT("<missing>"));
	};
	TestEqual(TEXT("a heritage's first profession is offered as Custom"), TemplateLabel(1, 0), FString(TEXT("Custom")));
	TestEqual(TEXT("the Olthoi's only profession keeps its name"), TemplateLabel(12, 0), FString(TEXT("Ripper")));
	Proposal = State.Echo;
	const uint32 MovedAttributes[] = {10, 100, 100, 100, 10, 10};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(MovedAttributes); ++Index)
	{
		Proposal.attributes[Index] = MovedAttributes[Index];
	}
	TestTrue(TEXT("an attribute edit applies without picking a profession"), Creator.Apply(Proposal, false));
	Creator.CopyPresentation(Catalog, State);
	TestEqual(TEXT("the changed build fits another profession"), State.Echo.template_index, 1);
	Proposal.attributes[1] = 95;
	Proposal.attributes[3] = 30;
	TestTrue(TEXT("a further edit carrying the earlier fit still applies"), Creator.Apply(Proposal, false));
	Creator.CopyPresentation(Catalog, State);
	TestEqual(TEXT("the first edit remains"), State.Echo.attributes[2], 100u);
	TestEqual(TEXT("the second edit remains"), State.Echo.attributes[1], 95u);
	TestEqual(TEXT("the build is now classified as custom"), State.Echo.template_index, 0);
	TestTrue(TEXT("explicitly picking that same earlier profession does apply its build"), Creator.Apply(Proposal, true));
	Creator.CopyPresentation(Catalog, State);
	TestEqual(TEXT("the explicit choice restored its attribute"), State.Echo.attributes[1], 30u);
	Proposal = State.Echo;
	Proposal.skill_levels[1] = static_cast<uint32>(AcCore::ECreationSkill::Trained);
	TestTrue(TEXT("lowering a skill applies"), Creator.Apply(Proposal, false));
	Creator.CopyPresentation(Catalog, State);
	TestEqual(TEXT("the skill edit changes the fitted profession"), State.Echo.template_index, 0);
	Proposal = State.Echo;
	Proposal.skill_levels[1] = static_cast<uint32>(AcCore::ECreationSkill::Specialized);
	TestTrue(TEXT("restoring that skill applies"), Creator.Apply(Proposal, false));
	Creator.CopyPresentation(Catalog, State);
	TestEqual(TEXT("the matching build fits the profession again"), State.Echo.template_index, 6);

	Proposal = State.Echo;
	Proposal.heritage_key = 12;
	TestTrue(TEXT("switching heritage accepts the inherited profession index"), Creator.Apply(Proposal, false));
	TestEqual(TEXT("changing heritage still selects its default town"), Creator.Choice.StartingArea, 0u);
	TestEqual(TEXT("the Olthoi profession is Ripper rather than custom"), Creator.Choice.Template, 0);
	TestEqual(TEXT("the Olthoi attribute budget is fitted"), Creator.Choice.Attributes[0], 10);
	TestTrue(TEXT("Ripper skills are applied"), Creator.Choice.Skills[1] == AcCore::ECreationSkill::Trained);

	Proposal.heritage_key = 13;
	Proposal.template_index = 6;
	TestTrue(TEXT("Acid also accepts a carried profession"), Creator.Apply(Proposal, true));
	TestEqual(TEXT("Acid uses its first profession"), Creator.Choice.Template, 0);
	TestEqual(TEXT("Acid receives the profession attributes"), Creator.Choice.Attributes[0], 55);

	Proposal.heritage_key = 1;
	Proposal.template_index = -1;
	TestTrue(TEXT("an intentional custom build remains available"), Creator.Apply(Proposal, true));
	TestEqual(TEXT("custom is not changed to profession zero"), Creator.Choice.Template, -1);
	TestEqual(TEXT("custom attributes retain the even distribution"), Creator.Choice.Attributes[0], 50);
	Proposal.heritage_key = 12;
	TestTrue(TEXT("custom remains custom across a heritage change"), Creator.Apply(Proposal, false));
	TestEqual(TEXT("the custom sentinel survives"), Creator.Choice.Template, -1);
	TestTrue(TEXT("custom does not inherit Ripper's trained skill"),
		Creator.Choice.Skills[1] == AcCore::ECreationSkill::Untrained);
	Proposal.start_area = 99;
	Proposal.template_index = 0;
	TestTrue(TEXT("an out-of-range town still refits"), Creator.Apply(Proposal, true));
	TestEqual(TEXT("an invalid town falls back to the heritage default"), Creator.Choice.StartingArea, 0u);
	Proposal.start_area = 2;
	Proposal.template_index = -1;
	TestTrue(TEXT("an unavailable expansion town still refits"), Creator.Apply(Proposal, true));
	TestEqual(TEXT("Sanamar remains unavailable without the expansion"), Creator.Choice.StartingArea, 0u);
	return true;
}

// #9049: a server's DATs may number a heritage and gender its own way, disable a skill, list skills past the
// proposal's last slot and leave lists or colours out. The creator opens on them, edits, rolls and submits.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldNativeCustomDatTest,
	"Mattekar.UI.PreWorld.NativeCustomDat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldNativeCustomDatTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 HeritageId = 40;
	constexpr uint32 GenderId = 5;
	constexpr uint32 Disabled = 2;
	constexpr uint32 Late = 200;
	AcCore::FCreationGender Gender{};
	Gender.Noses.resize(2);
	Gender.HairStyles.resize(2);
	Gender.EyePaletteIds.resize(2);
	Gender.ClothingColors = {7, 8, 9};
	Gender.Shirts = {{"Dyed", 0x10000001, 1}};
	Gender.Trousers = {{"No table", 0x10000002, 2}};
	AcCore::FCreationHeritage Heritage{};
	Heritage.AttributeCredits = 330;
	Heritage.SkillCredits = 20;
	Heritage.Genders = {{GenderId, Gender}};
	Heritage.Templates = {{"Custom", 0, 0, {55, 55, 55, 55, 55, 55}, {Late}, {}},
		{"Brute", 0, 0, {125, 105, 50, 20, 20, 10}, {Late}, {}}};
	TSharedRef<FAcPreWorldNativeCreation> Shared = MakeShared<FAcPreWorldNativeCreation>();
	FAcPreWorldNativeCreation& Creator = *Shared;
	Creator.Generation = 1;
	Creator.Tables.CharacterGeneration.Heritages.emplace(HeritageId, Heritage);
	Creator.Tables.CharacterGeneration.StartingAreas = {{"Haven", {}}, {"Outpost", {}}};
	Creator.Tables.ClothingPaletteTemplates[0x10000001] = {9, 5, 7};
	Creator.Tables.Skills[1].Costs = {4, 8};
	Creator.Tables.Skills[1].Name = "Tracking";
	Creator.Tables.Skills[1].Description = "The server's own words.";
	Creator.Tables.Skills[1].Formula = {0, 1, 0, 1, 1, 0};
	Creator.Tables.Skills[Disabled].Costs = {-1, -1};
	Creator.Tables.Skills[Late].Costs = {2, 4};
	Creator.Choice.Heritage = HeritageId;
	Creator.Choice.Gender = 1;
	Creator.Choice.Template = 0;
	if (!TestTrue(TEXT("the creator opens"), Creator.Refit(Creator.Choice, true, true)))
	{
		return false;
	}
	TestEqual(TEXT("with the DAT's own gender"), Creator.Choice.Gender, GenderId);
	TestEqual(TEXT("no eyes to choose"), Creator.Choice.Eyes, -1);
	TestEqual(TEXT("no footwear to choose"), Creator.Choice.Footwear.Style, -1);
	TestEqual(TEXT("and a garment without colours"), Creator.Choice.Trousers.PaletteTemplateId, 0u);
	Creator.BuildCatalog();

	FAcPreWorldCreationCatalogState Catalog;
	FAcPreWorldCreationStateState State;
	Creator.CopyPresentation(Catalog, State);
	AcPreWorldCreationProposal Proposal = State.Echo;
	Proposal.nose_index = 1;
	Proposal.start_area = 1;
	Proposal.skill_levels[1] = static_cast<uint32>(AcCore::ECreationSkill::Trained);
	TestTrue(TEXT("an edit applies"), Creator.Apply(Proposal, false));
	TestEqual(TEXT("the feature is chosen"), Creator.Choice.Nose, 1);
	// A colour counts the garment's own colours in its own order, as its swatches do, not the gender's list.
	for (const TPair<int32, uint32>& Color : {TPair<int32, uint32>(0, 9u), TPair<int32, uint32>(1, 7u)})
	{
		Proposal.shirt_color_index = Color.Key;
		TestTrue(TEXT("a garment's colour applies"), Creator.Apply(Proposal, false));
		TestEqual(TEXT("as the swatch chosen"), Creator.Choice.Shirt.PaletteTemplateId, Color.Value);
		Creator.CopyPresentation(Catalog, State);
		TestEqual(TEXT("and reads back as that swatch"), State.Echo.shirt_color_index, Color.Key);
	}
	TestEqual(TEXT("only the garment's own two colours are offered, of the gender's three"),
		AcPreWorldCreationStep::ChoiceValues(Catalog, State.Echo, EAcPreWorldCreationField::ShirtColor), TArray<int32>({0, 1}));
	TestTrue(TEXT("the skill is trained"), Creator.Choice.Skills[1] == AcCore::ECreationSkill::Trained);
	TestTrue(TEXT("a disabled skill stays out"), Creator.Choice.Skills[Disabled] == AcCore::ECreationSkill::Undefined);
	TestTrue(TEXT("a skill past the proposal's slots keeps its level"),
		Creator.Choice.Skills.size() == Late + 1 && Creator.Choice.Skills[Late] == AcCore::ECreationSkill::Trained);
	Proposal.template_index = 1;
	TestTrue(TEXT("a profession past 100 applies"), Creator.Apply(Proposal, true));
	TestEqual(TEXT("as the DAT has it"), Creator.Choice.Attributes[0], 125);
	for (const EAcPreWorldCreationRandomScope Scope : {EAcPreWorldCreationRandomScope::Face,
		EAcPreWorldCreationRandomScope::Clothing, EAcPreWorldCreationRandomScope::Skills,
		EAcPreWorldCreationRandomScope::Town})
	{
		TestTrue(FString::Printf(TEXT("random page %d rolls"), static_cast<int32>(Scope)), Creator.Randomize(Scope));
	}
	FCStringAnsi::Strncpy(Proposal.requested_name, "Alice", sizeof(Proposal.requested_name));
	AcCore::FCharacterCreation Submitted;
	FString Reason;
	TestTrue(TEXT("and the character is submitted"), Creator.BuildSubmission(Proposal, Submitted, Reason));

	// A server that lets a character train Bow or Sword gives gear of its own; one that only still lists them does not say so.
	constexpr uint32 Bow = 2;
	static_assert(Disabled == Bow);
	Creator.Tables.Skills.erase(1u);
	TestFalse(TEXT("no older weapon skill to train"), Creator.OffersOlderWeaponSkills());
	Creator.Tables.Skills[Bow].Costs = {8, 16};
	TestTrue(TEXT("an older weapon skill to train"), Creator.OffersOlderWeaponSkills());

	// The skills page describes the server's skills, not the installed client's.
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	Domain->NativeCreation = Shared;
	const FAcCharacterCatalogEntry* Definition = Domain->FindSkillDefinition(1);
	if (TestNotNull(TEXT("the skill has a definition"), Definition))
	{
		TestEqual(TEXT("with its name"), Definition->Name, FString(TEXT("Tracking")));
		TestEqual(TEXT("its words"), Definition->Description, FString(TEXT("The server's own words.")));
		TestEqual(TEXT("and its formula"), Definition->FormulaX, 1u);
	}
	return true;
}

// #8259: an attribute is a number the player can type or hold an arrow on, not a choice clicked a point at a
// time. A typed value goes as far as 10..100 lets it, past the credits taking from the other attributes as retail's
// sliders do (#8332); the points left show over the list; Randomize is offered only on Appearance.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldTypedAttributeTest,
	"Mattekar.UI.PreWorld.TypedAttributeAndRandomizePage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldTypedAttributeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	OpenCreation(*Domain->GetModel(), 20u);
	FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [](uint32) { return true; });
	Screen->SetPreWorldDomain(Domain);

	for (int32 Page = 0; Page < 6; ++Page)
	{
		Click(*Screen, PageButtons[Page]);
		TestEqual(FString::Printf(TEXT("Randomize is shown on page %d only if it is Appearance"), Page),
			IsShown(*Screen, TEXT("CreationRandomize")), Page == 3);
	}

	Click(*Screen, PageButtons[1]);
	UAcUiStepper* Endurance = Find<UAcUiStepper>(*Screen, TEXT("CreationAttribute1"));
	if (!TestNotNull(TEXT("the Profession page shows the attribute"), Endurance))
	{
		return false;
	}
	TestEqual(TEXT("an attribute is a number to type"), Endurance->GetMode(), EAcUiStepperMode::Numeric);
	TestTrue(TEXT("whose arrows repeat while held"), Endurance->IsRepeatOnHold());
	TestEqual(TEXT("it shows the value"), Endurance->GetValue(), 30);
	TestEqual(TEXT("and may rise to 100, taking from the others past the credits left (#8332)"), Endurance->GetMaximum(),
		100);
	TestEqual(TEXT("nor lower than 10"), Endurance->GetMinimum(), 10);
	const UAcUiStepper* Heritage = nullptr;
	Click(*Screen, PageButtons[0]);
	Heritage = Find<UAcUiStepper>(*Screen, TEXT("CreationHeritage"));
	TestTrue(TEXT("a choice stays a choice, with no repeat"),
		Heritage && Heritage->GetMode() == EAcUiStepperMode::Choice && !Heritage->IsRepeatOnHold());
	Click(*Screen, PageButtons[1]);
	Endurance = Find<UAcUiStepper>(*Screen, TEXT("CreationAttribute1"));
	if (!Endurance)
	{
		return false;
	}

	// #8332: past the credits left a change takes the points from the other attributes, as retail's sliders do
	// (CharGenState::BalanceAttributes): one point at a time, round-robin in screen order, never under 10, the
	// pool conserved. The fixture's attributes are 10, 30, 50, 70, 90, 110 with 20 credits left: a pool of 380.
	const auto ExpectAttributes = [this, Domain](const TCHAR* What, std::initializer_list<int32> Values)
	{
		int32 Index = 0;
		int32 Sum = 0;
		for (const int32 Value : Values)
		{
			const int32 Shown = static_cast<int32>(Domain->GetPresentedCreation().attributes[Index]);
			TestEqual(FString::Printf(TEXT("%s: attribute %d"), What, Index), Shown, Value);
			Sum += Shown;
			++Index;
		}
		TestEqual(FString::Printf(TEXT("%s: the pool is conserved"), What),
			Sum + Domain->GetPresentedRemainingAttributeCredits(), 380);
	};
	Endurance->OnStepperValueChanged().Broadcast(*Endurance, 95);
	ExpectAttributes(TEXT("Endurance typed to 95 spends the 20 left, then takes 45 round-robin from the first"),
		{10, 95, 38, 59, 79, 99});
	TestEqual(TEXT("with nothing left"), Domain->GetPresentedRemainingAttributeCredits(), 0);
	TestEqual(TEXT("and the field shows where it went"), Endurance->GetValue(), 95);
	Endurance->OnStepperValueChanged().Broadcast(*Endurance, 3);
	ExpectAttributes(TEXT("a typed value under 10 is 10, refunding the rest to the pool"), {10, 10, 38, 59, 79, 99});
	TestEqual(TEXT("as credits left"), Domain->GetPresentedRemainingAttributeCredits(), 85);
	// #8332: the points left show over the list where they are spent, and follow each change.
	const UTextBlock* PointsLabel = Find<UTextBlock>(*Screen, TEXT("PreWorldCreationPointsLabel"));
	const UTextBlock* PointsValue = Find<UTextBlock>(*Screen, TEXT("PreWorldCreationPointsValue"));
	if (!TestNotNull(TEXT("the Profession page shows the points left"), PointsValue) || !PointsLabel)
	{
		return false;
	}
	TestEqual(TEXT("named as attribute points"), PointsLabel->GetText().ToString(),
		FString(TEXT("Attribute Points Remaining")));
	TestEqual(TEXT("the number follows the draft"), PointsValue->GetText().ToString(), FString(TEXT("85")));
	TestTrue(TEXT("the row is shown"), IsShown(*Screen, TEXT("PreWorldCreationPoints")));
	Endurance->OnStepperValueChanged().Broadcast(*Endurance, 24);
	TestEqual(TEXT("a typed value in range is taken as typed"),
		static_cast<int32>(Domain->GetPresentedCreation().attributes[1]), 24);

	// The slider, as retail's attribute sliders: the whole 10..100, a drag past the credits taking from the others.
	UAcUiSlider* Slider = Find<UAcUiSlider>(*Screen, TEXT("CreationAttribute0Slider"));
	if (!TestNotNull(TEXT("each attribute has a slider"), Slider))
	{
		return false;
	}
	TestTrue(TEXT("over 10 to 100"), Slider->GetMinValue() == 10.0f && Slider->GetMaxValue() == 100.0f);
	TestEqual(TEXT("at the attribute's value"), FMath::RoundToInt(Slider->GetValue()), 10);
	const auto Drag = [Slider, Screen](float Value)
	{
		Slider->SetValue(Value);
		Slider->OnValueChanged.Broadcast(Value);
		FAcPreWorldScreenTestAccess::Tick(*Screen);
	};
	Drag(81.0f);
	ExpectAttributes(TEXT("Strength dragged to 81 spends exactly the credits left"), {81, 24, 38, 59, 79, 99});
	TestEqual(TEXT("a full spend"), Domain->GetPresentedRemainingAttributeCredits(), 0);
	TestEqual(TEXT("the readout shows none left"), PointsValue->GetText().ToString(), FString(TEXT("0")));
	UAcUiStepper* Strength = Find<UAcUiStepper>(*Screen, TEXT("CreationAttribute0"));
	if (!TestNotNull(TEXT("Strength's number"), Strength))
	{
		return false;
	}
	TestTrue(TEXT("with nothing left, raising Strength is still offered"), Strength->GetIncreaseButton() &&
		Strength->GetIncreaseButton()->GetIsEnabled());
	Drag(100.0f);
	// The balancing resumes after Coordination, the last attribute the Endurance raise lowered: Quickness, Focus,
	// Self, Endurance, Coordination, four rounds less one.
	ExpectAttributes(TEXT("Strength dragged to 100 from a full spend"), {100, 20, 35, 55, 75, 95});
	TestEqual(TEXT("and the slider shows it there"), FMath::RoundToInt(Slider->GetValue()), 100);
	TestFalse(TEXT("at 100 its raise is off"), Strength->GetIncreaseButton()->GetIsEnabled());
	Endurance = Find<UAcUiStepper>(*Screen, TEXT("CreationAttribute1"));
	if (!Endurance)
	{
		return false;
	}
	TestEqual(TEXT("another attribute may still rise to 100 with nothing left"), Endurance->GetMaximum(), 100);
	Endurance->OnStepperValueChanged().Broadcast(*Endurance, 45);
	TestEqual(TEXT("the next change is measured from what is shown"),
		static_cast<int32>(Domain->GetPresentedCreation().attributes[1]), 45);

	// The Skills page shows its skill credits there instead (retail's "Skill Credits" over its list); Heritage shows none.
	Click(*Screen, PageButtons[2]);
	TestEqual(TEXT("the Skills page names skill credits"), PointsLabel->GetText().ToString(),
		FString(TEXT("Skill Credits Remaining")));
	TestEqual(TEXT("with the draft's skill credits"), PointsValue->GetText().ToString(),
		FText::AsNumber(Domain->GetPresentedRemainingSkillCredits()).ToString());
	Click(*Screen, PageButtons[0]);
	TestFalse(TEXT("the Heritage page shows no points"), IsShown(*Screen, TEXT("PreWorldCreationPoints")));

	// While a heritage refit settles, its refit decides the attributes: a typed value or a drag is not taken and goes back
	// (the draft would keep it as a difference from a value about to move, not as the number asked).
	Screen->AdjustCreationField(EAcPreWorldCreationField::Heritage, 0, 1);
	Click(*Screen, PageButtons[1]);
	Endurance = Find<UAcUiStepper>(*Screen, TEXT("CreationAttribute1"));
	if (!Endurance)
	{
		return false;
	}
	TestTrue(TEXT("the heritage refit is pending"), Domain->IsCreationIdentityPending());
	const int32 BeforeRefit = static_cast<int32>(Domain->GetPresentedCreation().attributes[1]);
	TestEqual(TEXT("the field shows the presented value"), Endurance->GetValue(), BeforeRefit);
	// As the player types it: the field shows the number, then says it changed.
	Endurance->SetValue(BeforeRefit - 5);
	Endurance->OnStepperValueChanged().Broadcast(*Endurance, BeforeRefit - 5);
	TestEqual(TEXT("a value typed during the refit is not taken"),
		static_cast<int32>(Domain->GetPresentedCreation().attributes[1]), BeforeRefit);
	TestEqual(TEXT("and the field goes back"), Endurance->GetValue(), BeforeRefit);
	UAcUiSlider* RefitSlider = Find<UAcUiSlider>(*Screen, TEXT("CreationAttribute1Slider"));
	if (!TestNotNull(TEXT("the slider is still shown"), RefitSlider))
	{
		return false;
	}
	RefitSlider->SetValue(static_cast<float>(BeforeRefit + 5));
	RefitSlider->OnValueChanged.Broadcast(static_cast<float>(BeforeRefit + 5));
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	TestEqual(TEXT("nor is a drag"), static_cast<int32>(Domain->GetPresentedCreation().attributes[1]), BeforeRefit);
	TestEqual(TEXT("whose slider goes back"), FMath::RoundToInt(RefitSlider->GetValue()), BeforeRefit);
	return true;
}

// #10297: a drag of an attribute's slider costs the frame one change however often the mouse moves in it. The page shows
// its numbers and points at once, the rest of the page stands, and the figure, which no attribute changes, is not
// composed again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldAttributeDragTest,
	"Mattekar.UI.PreWorld.AttributeDragRefreshesItsNumbers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldAttributeDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };

	TSharedRef<FAcPreWorldNativeCreation> Creator = MakeShared<FAcPreWorldNativeCreation>();
	Creator->Generation = 1;
	AcCore::FCreationGender Gender{};
	Gender.Eyes.resize(1);
	Gender.Noses.resize(2);
	Gender.Mouths.resize(1);
	Gender.HairPaletteSetIds.resize(1);
	Gender.EyePaletteIds.resize(1);
	Gender.HairStyles.resize(1);
	AcCore::FCreationHeritage Heritage{};
	Heritage.AttributeCredits = 330;
	Heritage.SkillCredits = 52;
	Heritage.Genders = {{1, Gender}};
	Heritage.Templates = {{"Custom", 0, 0, {55, 55, 55, 55, 55, 55}, {}, {}}};
	Creator->Tables.CharacterGeneration.Heritages.emplace(1u, Heritage);
	Creator->Tables.CharacterGeneration.StartingAreas = {{"Holtburg", {}}};
	Creator->Tables.Skills[1].Costs = {4, 8};
	Creator->Choice.Heritage = 1;
	Creator->Choice.Gender = 1;
	Creator->Choice.Template = 0;
	if (!TestTrue(TEXT("the creator opens"), Creator->Refit(Creator->Choice, true, true)))
	{
		return false;
	}
	Creator->BuildCatalog();
	// A composed figure, as the DATs would give it: composing another without them leaves none.
	Creator->Figure.bPreviewValid = true;
	Creator->Figure.PreviewSetupId = 0x02000001;
	Creator->FigureChoice = Creator->Choice;

	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	OpenCreation(*Domain->GetModel());
	Domain->NativeCreation = Creator;
	Domain->PublishNativeCreation();
	// The session's part (SubmitNativeCreationOperation): the native creator takes the draft and it is published.
	int32 Sent = 0;
	FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [&Sent, Domain, Creator](uint32 Operation)
	{
		++Sent;
		Domain->bCreationDraftAppliedThisTick = Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL &&
			Creator->Apply(Domain->GetPresentedCreation(), false);
		return Domain->bCreationDraftAppliedThisTick;
	});
	Screen->SetPreWorldDomain(Domain);
	Click(*Screen, PageButtons[1]);
	UAcUiSlider* Slider = Find<UAcUiSlider>(*Screen, TEXT("CreationAttribute0Slider"));
	const UAcUiStepper* Strength = Find<UAcUiStepper>(*Screen, TEXT("CreationAttribute0"));
	const UTextBlock* Points = Find<UTextBlock>(*Screen, TEXT("PreWorldCreationPointsValue"));
	UTextBlock* Title = Find<UTextBlock>(*Screen, TEXT("PreWorldTitle"));
	if (!TestTrue(TEXT("the page has its controls"), Slider && Strength && Points && Title))
	{
		return false;
	}
	// Whatever writes the title again refreshes the whole screen.
	const FText Untouched = FText::FromString(TEXT("untouched"));
	Title->SetText(Untouched);
	const auto Move = [Slider](float Value)
	{
		Slider->SetValue(Value);
		Slider->OnValueChanged.Broadcast(Value);
	};
	for (const float Value : {50.0f, 40.0f, 30.0f})
	{
		Move(Value);
	}
	TestEqual(TEXT("the moves of one frame wait for its end"), Sent, 0);
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	TestEqual(TEXT("and go as one"), Sent, 1);
	TestEqual(TEXT("the last"), Domain->GetPresentedCreation().attributes[0], 30u);
	TestEqual(TEXT("its number shows it"), Strength->GetValue(), 30);
	TestEqual(TEXT("with the points it gave back"), Points->GetText().ToString(), FString(TEXT("25")));
	TestTrue(TEXT("the draft is settled in the same frame"), Domain->IsCreationSettled());
	TestTrue(TEXT("the rest of the screen stands"), Title->GetText().EqualTo(Untouched));
	TestTrue(TEXT("and the figure is the one composed before"),
		Domain->GetModel()->GetCreationState().bPreviewValid);

	// The native creator answers at once: no operation of the mailbox stays open.
	Domain->PendingOperation = {};
	Move(60.0f);
	Move(30.0f);
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	TestEqual(TEXT("a drag back to where it was in one frame changes nothing"), Sent, 1);

	TestTrue(TEXT("a nose is chosen"), Domain->StepCreation(EAcPreWorldCreationField::Nose, 0, 1));
	TestFalse(TEXT("which refreshes the page"), Title->GetText().EqualTo(Untouched));
	TestFalse(TEXT("and asks for its own figure"),
		Domain->GetModel()->GetCreationState().bPreviewValid);

	Move(80.0f);
	Click(*Screen, PageButtons[0]);
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	TestEqual(TEXT("a move the page was left on is dropped"), Domain->GetPresentedCreation().attributes[0], 30u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldNativeDeletionPresentationTest,
	"Mattekar.UI.PreWorld.NativeDeletionPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldNativeDeletionPresentationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	using EState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>(GetTransientPackage());
	FAcUiModelTestAccess::AttachPreWorldNativeLobby(*Domain, *Lobby);
	Screen->SetPreWorldDomain(Domain);

	FAcNativeSessionUpdate Update;
	Update.Phase = EAcNativeSessionPhase::CharacterList;
	Update.AllowedCharacters = 11;
	Update.Characters = {{2, TEXT("Al"), 0, false}, {4, TEXT("Bea"), 0, false}};
	Update.Revision = 1;
	FAcUiModelTestAccess::TickPreWorldNative(*Domain, Update);

	// Indeterminate deletion settled later by a server character list updates what the player sees.
	FAcUiModelTestAccess::SetPreWorldNativeDeletionRequest(*Domain, 1u);
	Update.Deletion = {1u, EState::Indeterminate, 0, 4u,
		TEXT("Deletion was not confirmed. Reconnect to check your characters before continuing.")};
	Update.Revision = 2;
	FAcUiModelTestAccess::TickPreWorldNative(*Domain, Update);
	const UTextBlock* Status = Find<UTextBlock>(*Screen, TEXT("PreWorldStatus"));
	if (!TestNotNull(TEXT("status line exists"), Status))
	{
		return false;
	}
	TestEqual(TEXT("indeterminate state is presented"), Domain->GetModel()->GetOperationStatus(),
		EAcPreWorldOperationStatus::Indeterminate);
	TestTrue(TEXT("indeterminate text shows on screen"),
		Status->GetText().ToString().Contains(TEXT("Deletion was not confirmed")));
	TestFalse(TEXT("actions are disabled while indeterminate"), Domain->GetModel()->CanDelete());

	Update.Characters = {{2, TEXT("Al"), 0, false}};
	Update.Deletion.State = EState::Succeeded;
	Update.Deletion.Message = TEXT("Character deleted.");
	Update.Revision = 3;
	FAcUiModelTestAccess::TickPreWorldNative(*Domain, Update);
	TestEqual(TEXT("settled state replaces indeterminate"), Domain->GetModel()->GetOperationStatus(),
		EAcPreWorldOperationStatus::Succeeded);
	TestEqual(TEXT("screen text updates to success"), Status->GetText().ToString(), FString(TEXT("Character deleted.")));
	TestEqual(TEXT("deleted character leaves the presented roster"), Domain->GetModel()->GetIdentities().Num(), 1);
	TestTrue(TEXT("actions re-enable after settlement"),
		Domain->GetModel()->CanDelete() && Domain->GetModel()->CanCreate());

	// Same-session deletion rejection shows the plain message at once and leaves nothing pending.
	const FString SameSessionMessage(
		TEXT("This server can't delete a character you just made. Log in again, then delete it."));
	Update.Characters = {{2, TEXT("Al"), 0, false}, {5, TEXT("Newbie"), 0, false}};
	FAcUiModelTestAccess::SetPreWorldNativeDeletionRequest(*Domain, 2u);
	Update.Deletion = {2u, EState::Rejected, 0, 5u, SameSessionMessage};
	Update.Revision = 4;
	FAcUiModelTestAccess::TickPreWorldNative(*Domain, Update);
	TestEqual(TEXT("same-session rejection sets rejected state"), Domain->GetModel()->GetOperationStatus(),
		EAcPreWorldOperationStatus::Rejected);
	TestEqual(TEXT("same-session message shows on screen"), Status->GetText().ToString(), SameSessionMessage);
	TestEqual(TEXT("same-session character stays on the roster"), Domain->GetModel()->GetIdentities().Num(), 2);
	TestTrue(TEXT("actions stay enabled after rejection"),
		Domain->GetModel()->CanDelete() && Domain->GetModel()->CanCreate());
	return true;
}

// #10181: a created character enters the world at once, and the creator stays up until the world covers it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldEnterCreatedTest,
	"Mattekar.UI.PreWorld.EnterCreated",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldEnterCreatedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using EResult = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	constexpr uint32 Older = 0x50000001u;
	constexpr uint32 Created = 0x50000002u;
	constexpr uint32 Request = 7u;
	UAcPreWorldDomain* Domain = nullptr;
	int32 Entries = 0;
	bool bTakesEntry = true;
	FAcNativeSessionUpdate Update;
	const auto Tick = [&]
	{
		++Update.Revision;
		Domain->TickNative(&Update, 0.0f);
	};
	/** A creator whose character is with the server, which then answers. */
	const auto Answer = [&](EResult Result)
	{
		Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		FAcUiModelTestAccess::AttachPreWorldNativeLobby(*Domain, *NewObject<UAcLobbyDomain>());
		FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [&](uint32 Operation)
		{
			Entries += Operation == AC_PREWORLD_OPERATION_ENTER;
			return bTakesEntry;
		});
		Entries = 0;
		Update = FAcNativeSessionUpdate();
		Update.Phase = EAcNativeSessionPhase::CharacterList;
		Update.AllowedCharacters = 20;
		Update.Characters.Add({Older, TEXT("Aldric"), 0, false});
		Tick();
		Domain->NativeCreation = MakeShared<FAcPreWorldNativeCreation>();
		Domain->ApplyNativeRoster(Update, Older, true);
		Domain->NativeCreationRequestId = Update.Creation.RequestId = Request;
		Update.Creation.State = Result;
		if (Result == EResult::Succeeded)
		{
			Update.Creation.CharacterId = Created;
			Update.Characters.Add({Created, TEXT("Bea"), 0, false});
		}
		Tick();
	};
	const auto StandsInCreator = [&]
	{
		return Domain->GetModel()->GetMode() == EAcPreWorldPresentationMode::Creating && Domain->NativeCreation &&
			Domain->GetModel()->GetOperationStatus() == EAcPreWorldOperationStatus::Pending && Domain->IsEntering();
	};
	const auto IsChosenInRoster = [&]
	{
		return Domain->GetModel()->GetMode() == EAcPreWorldPresentationMode::CharacterList && !Domain->NativeCreation &&
			Domain->GetModel()->GetSelectedGid() == Created && !Domain->IsEntering() &&
			Domain->GetModel()->GetOperationStatus() == EAcPreWorldOperationStatus::Rejected &&
			!Domain->GetModel()->GetStatusMessage().IsEmpty();
	};

	Answer(EResult::Succeeded);
	TestTrue(TEXT("a created character goes in, from the creator"), Entries == 1 && StandsInCreator());
	TestFalse(TEXT("which cannot be left any more"), Domain->RequestCancelCreation(true));
	Tick();
	TestTrue(TEXT("the list sent again changes nothing"), Entries == 1 && StandsInCreator());
	Update.Phase = EAcNativeSessionPhase::Entering;
	Tick();
	TestTrue(TEXT("nor does the wait"), StandsInCreator());
	Update.Phase = EAcNativeSessionPhase::InWorld;
	Tick();
	TestTrue(TEXT("the world ends the creator"), !Domain->NativeCreation && !Domain->IsEntering() &&
		Domain->GetModel()->GetMode() == EAcPreWorldPresentationMode::InWorld);

	for (const EResult Refusal : {EResult::Rejected, EResult::Indeterminate})
	{
		Answer(Refusal);
		TestTrue(TEXT("a character not made stays in the creator"), Entries == 0 && !Domain->IsEntering() &&
			Domain->NativeCreation && Domain->GetModel()->GetMode() == EAcPreWorldPresentationMode::Creating);
	}

	Answer(EResult::Succeeded);
	Update.EntryRefusedCharacterId = Created;
	Tick();
	TestTrue(TEXT("one that cannot go in is chosen on character select, with the reason"), IsChosenInRoster());
	bTakesEntry = false;
	Answer(EResult::Succeeded);
	TestTrue(TEXT("as is one whose entry is not taken at all"), IsChosenInRoster());
	bTakesEntry = true;

	Answer(EResult::Succeeded);
	Update.Phase = EAcNativeSessionPhase::Closing;
	Tick();
	TestTrue(TEXT("a session that ends takes the creator down"), !Domain->IsEntering() &&
		Domain->GetModel()->GetMode() == EAcPreWorldPresentationMode::Disconnected);
	Domain->TickNative(nullptr, 0.0f);
	TestTrue(TEXT("and keeps no draft to create again"), !Domain->NativeCreation && !Domain->KeptNativeCreation.Creation);
	return true;
}

#endif
