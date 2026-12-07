#include "AcPreWorldDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeSessionTypes.h"
#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldScreenTestFixture.h"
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
					Row->GetChoiceText().ToString(), FString::FromInt(Attributes[Template][Attribute]));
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
	Creator.Choice.Gender = 2;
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
	Creator.CopyPresentation(Catalog, State);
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

#endif
