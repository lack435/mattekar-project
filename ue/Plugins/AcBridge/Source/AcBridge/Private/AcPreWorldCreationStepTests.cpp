#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldCreationDraft.h"
#include "AcPreWorldCreationStep.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// ADR 0046 P3-29: the creator's step policy, pure over a catalog and an echo. A step that changes
// nothing is unset, which is also how the screen knows an arrow has nowhere to go.

static FAcPreWorldCreationOptionState MakeStepOption(uint32 Kind, uint32 NativeIndex, uint32 Heritage, uint32 Gender,
	uint32 Flags = 0u, int32 Value1 = 0)
{
	FAcPreWorldCreationOptionState Option;
	Option.Kind = Kind;
	Option.NativeIndex = NativeIndex;
	Option.HeritageKey = Heritage;
	Option.GenderKey = Gender;
	// The bridge publishes both values on every skill option (preworld_creation.cpp).
	Option.Flags = AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID |
		AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID | Flags;
	Option.Value1 = Value1;
	return Option;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCreationStepTest,
	"Mattekar.UI.PreWorld.CreationStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCreationStepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcPreWorldCreationStep::Step;
	FAcPreWorldCreationCatalogState Catalog;
	Catalog.Options = {
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 1u, 1u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 2u, 2u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 3u, 3u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_TEMPLATE, 0u, 1u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE, 4u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, 7u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, 8u, 1u, 1u),
		// This heritage trains Bow for free ({normalCost 0, primaryCost 2}, as every heritage's Arcane Lore):
		// it is locked at trained.
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_SKILL, 1u, 1u, 0u,
			AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT, 2),
		// A priced heritage entry ({4, 6}) wins over the free base option below: the skill floors at untrained.
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_SKILL, 0u, 1u, 0u,
			AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT, 6),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_SKILL, 0u, 0u, 0u, 0u, 6),
		// A base option free to train (retail's Run, Jump, Loyalty): locked at trained wherever it is trained.
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_SKILL, 2u, 0u, 0u, 0u, 4)};
	Catalog.Options[8].Value0 = 4;
	// A clothing style says how many colours it has.
	Catalog.Options[4].Value0 = 2;
	AcPreWorldCreationProposal Echo{};
	Echo.heritage_key = 1u;
	Echo.gender_key = 1u;
	Echo.template_index = 0;
	Echo.headgear_style_index = -1;
	Echo.headgear_color_index = -1;
	Echo.attributes[0] = 10u;
	Echo.attributes[1] = 100u;
	Echo.attributes[2] = 50u;
	Echo.skill_count = 3u;
	Echo.skill_levels[0] = 1u;
	Echo.skill_levels[1] = 2u;
	Echo.skill_levels[2] = 1u;
	Echo.skin_shade = 0.0f;
	Echo.hair_shade = 1.0f;
	Echo.shirt_shade = 0.25f;

	// Choices wrap at either end.
	const TOptional<AcPreWorldCreationProposal> NextHeritage = Step(Catalog, Echo, EAcPreWorldCreationField::Heritage, 0, 1);
	TestTrue(TEXT("the next heritage"), NextHeritage.IsSet() && NextHeritage->heritage_key == 2u);
	const TOptional<AcPreWorldCreationProposal> PreviousHeritage =
		Step(Catalog, Echo, EAcPreWorldCreationField::Heritage, 0, -1);
	TestTrue(TEXT("the previous heritage wraps to the last"), PreviousHeritage.IsSet() && PreviousHeritage->heritage_key == 3u);
	AcPreWorldCreationProposal Last = Echo;
	Last.heritage_key = 3u;
	const TOptional<AcPreWorldCreationProposal> Wrapped = Step(Catalog, Last, EAcPreWorldCreationField::Heritage, 0, 1);
	TestTrue(TEXT("and the next after the last wraps to the first"), Wrapped.IsSet() && Wrapped->heritage_key == 1u);
	TestFalse(TEXT("a one-option list has nowhere to go, forward"),
		Step(Catalog, Echo, EAcPreWorldCreationField::Template, 0, 1).IsSet());
	TestFalse(TEXT("or back"), Step(Catalog, Echo, EAcPreWorldCreationField::Template, 0, -1).IsSet());
	TestFalse(TEXT("a list with no options has none"), Step(Catalog, Echo, EAcPreWorldCreationField::Eyes, 0, 1).IsSet());

	// Attributes step by their points (one a click, ten with Shift, as retail) within 10..100.
	TestFalse(TEXT("an attribute at 10 goes no lower"), Step(Catalog, Echo, EAcPreWorldCreationField::Attribute, 0, -1).IsSet());
	const TOptional<AcPreWorldCreationProposal> Raised = Step(Catalog, Echo, EAcPreWorldCreationField::Attribute, 0, 1);
	TestTrue(TEXT("and steps up by one"), Raised.IsSet() && Raised->attributes[0] == 11u);
	const TOptional<AcPreWorldCreationProposal> Shifted = Step(Catalog, Echo, EAcPreWorldCreationField::Attribute, 0, 10);
	TestTrue(TEXT("or by ten with Shift"), Shifted.IsSet() && Shifted->attributes[0] == 20u);
	AcPreWorldCreationProposal NearTop = Echo;
	NearTop.attributes[2] = 95u;
	const TOptional<AcPreWorldCreationProposal> Topped = Step(Catalog, NearTop, EAcPreWorldCreationField::Attribute, 2, 10);
	TestTrue(TEXT("ten near the top stops at 100"), Topped.IsSet() && Topped->attributes[2] == 100u);
	const TOptional<AcPreWorldCreationProposal> Lowered = Step(Catalog, NearTop, EAcPreWorldCreationField::Attribute, 2, -10);
	TestTrue(TEXT("and ten down goes down ten"), Lowered.IsSet() && Lowered->attributes[2] == 85u);
	TestFalse(TEXT("an attribute at 100 goes no higher"),
		Step(Catalog, Echo, EAcPreWorldCreationField::Attribute, 1, 1).IsSet());
	TestFalse(TEXT("an attribute past the six is refused"), Step(Catalog, Echo, EAcPreWorldCreationField::Attribute, 6, 1).IsSet());

	// #2155: the floor is trained only where the heritage trains the skill for free.
	using AcPreWorldCreationStep::SkillFloor;
	TestEqual(TEXT("a {0, 2} heritage entry floors its skill at trained"), SkillFloor(Catalog, 1u, 1u), 2u);
	TestEqual(TEXT("a {4, 6} heritage entry floors it at untrained, over a free base option"),
		SkillFloor(Catalog, 1u, 0u), 1u);
	TestEqual(TEXT("which another heritage pays nothing for, so there it is locked"), SkillFloor(Catalog, 2u, 0u), 2u);
	TestEqual(TEXT("a base option free to train floors at trained"), SkillFloor(Catalog, 1u, 2u), 2u);
	TestEqual(TEXT("another heritage's entry is not this one's"), SkillFloor(Catalog, 2u, 1u), 1u);
	TestEqual(TEXT("and a skill with no option has no floor"), SkillFloor(Catalog, 1u, 9u), 1u);
	TestFalse(TEXT("the floor never lifts a free skill that is untrained"),
		Step(Catalog, Echo, EAcPreWorldCreationField::Skill, 2, -1).IsSet());
	const TOptional<AcPreWorldCreationProposal> FreeTrained = Step(Catalog, Echo, EAcPreWorldCreationField::Skill, 2, 1);
	TestTrue(TEXT("it trains"), FreeTrained.IsSet() && FreeTrained->skill_levels[2] == 2u);
	TestFalse(TEXT("and then stays trained"), Step(Catalog, *FreeTrained, EAcPreWorldCreationField::Skill, 2, -1).IsSet());

	// Skills within their floor and specialized.
	TestFalse(TEXT("an untrained skill goes no lower"), Step(Catalog, Echo, EAcPreWorldCreationField::Skill, 0, -1).IsSet());
	TestFalse(TEXT("a skill the heritage trains goes no lower than trained"),
		Step(Catalog, Echo, EAcPreWorldCreationField::Skill, 1, -1).IsSet());
	const TOptional<AcPreWorldCreationProposal> Specialized = Step(Catalog, Echo, EAcPreWorldCreationField::Skill, 1, 1);
	TestTrue(TEXT("and up to specialized"), Specialized.IsSet() && Specialized->skill_levels[1] == 3u);
	TestFalse(TEXT("but no further"), Step(Catalog, *Specialized, EAcPreWorldCreationField::Skill, 1, 1).IsSet());

	// Shades by 0.05 within 0..1.
	TestFalse(TEXT("a shade at 0 goes no lower"), Step(Catalog, Echo, EAcPreWorldCreationField::SkinShade, 0, -1).IsSet());
	TestFalse(TEXT("a shade at 1 goes no higher"), Step(Catalog, Echo, EAcPreWorldCreationField::HairShade, 0, 1).IsSet());
	const TOptional<AcPreWorldCreationProposal> Shaded = Step(Catalog, Echo, EAcPreWorldCreationField::ShirtShade, 0, 1);
	TestTrue(TEXT("and steps by 0.05"), Shaded.IsSet() && FMath::IsNearlyEqual(Shaded->shirt_shade, 0.30f));

	// A headgear colour needs a headgear; choosing none again clears the colour.
	TestFalse(TEXT("no headgear, no headgear colour"),
		Step(Catalog, Echo, EAcPreWorldCreationField::HeadgearColor, 0, 1).IsSet());
	const TOptional<AcPreWorldCreationProposal> Hat = Step(Catalog, Echo, EAcPreWorldCreationField::HeadgearStyle, 0, 1);
	TestTrue(TEXT("a headgear after none"), Hat.IsSet() && Hat->headgear_style_index == 4);
	// #2228: it takes its first colour, as retail's SetHeadgearStyle does (left at none, the client refused the
	// proposal and the headgear shade had no stops).
	TestTrue(TEXT("and its first colour"), Hat.IsSet() && Hat->headgear_color_index == 0);
	TestFalse(TEXT("no headgear, no headgear shade"),
		Step(Catalog, Echo, EAcPreWorldCreationField::HeadgearShade, 0, 1).IsSet() ||
		AcPreWorldCreationStep::ChooseShade(Echo, EAcPreWorldCreationField::HeadgearShade, 0.9f).IsSet());
	AcPreWorldCreationProposal Coloured = *Hat;
	Coloured.headgear_color_index = 7;
	const TOptional<AcPreWorldCreationProposal> NextColour =
		Step(Catalog, Coloured, EAcPreWorldCreationField::HeadgearColor, 0, 1);
	TestTrue(TEXT("with a headgear its colour steps"), NextColour.IsSet() && NextColour->headgear_color_index == 8);
	const TOptional<AcPreWorldCreationProposal> Bare = Step(Catalog, Coloured, EAcPreWorldCreationField::HeadgearStyle, 0, 1);
	TestTrue(TEXT("none again clears the colour"), Bare.IsSet() && Bare->headgear_style_index == -1 &&
		Bare->headgear_color_index == -1);
	TestFalse(TEXT("no direction, no step"), Step(Catalog, Echo, EAcPreWorldCreationField::Heritage, 0, 0).IsSet());
	return true;
}

// ADR 0020 optimistic draft: a click shows at once, edits coalesce behind the one proposal in flight, the
// client's echo wins wherever the user did not touch, identity edits go alone, and a refusal snaps back.

/** A small creator: two heritages, four eyes, two skills costing 4 to train and 10 to specialize. */
static void MakeDraftFixture(FAcPreWorldCreationCatalogState& OutCatalog, FAcPreWorldCreationStateState& OutState)
{
	OutCatalog = FAcPreWorldCreationCatalogState();
	OutCatalog.bValid = true;
	OutCatalog.bComplete = true;
	OutCatalog.Options = {
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 1u, 1u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 2u, 2u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_EYES, 0u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_EYES, 1u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_EYES, 2u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_EYES, 3u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_SKILL, 0u, 0u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_SKILL, 1u, 0u, 0u)};
	OutCatalog.Options[6].Value0 = 4;
	OutCatalog.Options[6].Value1 = 10;
	OutCatalog.Options[7].Value0 = 4;
	OutCatalog.Options[7].Value1 = 10;
	OutState = FAcPreWorldCreationStateState();
	OutState.bValid = true;
	OutState.bComplete = true;
	OutState.TotalAttributeCredits = 330u;
	OutState.RemainingAttributeCredits = 0u;
	OutState.TotalSkillCredits = 50u;
	OutState.RemainingSkillCredits = 4u;
	AcPreWorldCreationProposal& Echo = OutState.Echo;
	Echo.heritage_key = 1u;
	Echo.gender_key = 1u;
	Echo.eyes_index = 0;
	Echo.headgear_style_index = -1;
	Echo.headgear_color_index = -1;
	Echo.skin_shade = 0.5f;
	for (uint32& Attribute : Echo.attributes)
	{
		Attribute = 50u;
	}
	Echo.attributes[5] = 80u;
	Echo.skill_count = 2u;
	Echo.skill_levels[0] = 1u;
	Echo.skill_levels[1] = 1u;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCreationDraftTest,
	"Mattekar.UI.PreWorld.CreationDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCreationDraftTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcPreWorldCreationCatalogState Catalog;
	FAcPreWorldCreationStateState State;
	MakeDraftFixture(Catalog, State);
	const EAcPreWorldCreationField Eyes = EAcPreWorldCreationField::Eyes;

	// A click shows at once; clicks behind the one in flight coalesce, the latest winning.
	FAcPreWorldCreationDraft Draft;
	TestTrue(TEXT("a fresh draft is settled on the echo"), Draft.IsSettled() && Draft.Present(State.Echo).eyes_index == 0);
	TestTrue(TEXT("a click is taken"), Draft.Step(Catalog, State, Eyes, 0, 1) == EAcPreWorldDraftEdit::Applied);
	TestEqual(TEXT("and shows before the client answers"), Draft.Present(State.Echo).eyes_index, 1);
	const TOptional<AcPreWorldCreationProposal> First = Draft.TakeDue(State.Echo);
	TestTrue(TEXT("it is due to send"), First.IsSet() && First->eyes_index == 1);
	Draft.MarkSent(*First, State.Echo);
	TestTrue(TEXT("a click while it is in flight is still taken"), Draft.Step(Catalog, State, Eyes, 0, 1) ==
		EAcPreWorldDraftEdit::Applied && Draft.Step(Catalog, State, Eyes, 0, 1) == EAcPreWorldDraftEdit::Applied);
	TestEqual(TEXT("and shows"), Draft.Present(State.Echo).eyes_index, 3);
	TestFalse(TEXT("but only one proposal is in flight"), Draft.TakeDue(State.Echo).IsSet());
	State.Echo.eyes_index = 1;
	Draft.OnApplied(State.Echo);
	TestEqual(TEXT("the answer keeps the later clicks"), Draft.Present(State.Echo).eyes_index, 3);
	const TOptional<AcPreWorldCreationProposal> Second = Draft.TakeDue(State.Echo);
	TestTrue(TEXT("and sends only the latest"), Second.IsSet() && Second->eyes_index == 3);
	Draft.MarkSent(*Second, State.Echo);
	State.Echo.eyes_index = 3;
	Draft.OnApplied(State.Echo);
	TestTrue(TEXT("then it settles on the echo"), Draft.IsSettled() && !Draft.TakeDue(State.Echo).IsSet());

	// The client's own value wins where the user did not touch, so a corrected field is never resent.
	TestTrue(TEXT("a shade click"), Draft.Step(Catalog, State, EAcPreWorldCreationField::SkinShade, 0, 1) ==
		EAcPreWorldDraftEdit::Applied);
	const TOptional<AcPreWorldCreationProposal> Shade = Draft.TakeDue(State.Echo);
	Draft.MarkSent(*Shade, State.Echo);
	State.Echo.skin_shade = 0.52f;
	Draft.OnApplied(State.Echo);
	TestTrue(TEXT("takes the client's correction and settles"), Draft.IsSettled() &&
		FMath::IsNearlyEqual(Draft.Present(State.Echo).skin_shade, 0.52f));

	// A heritage edit goes alone and holds its dependents until the client has refitted them.
	TestTrue(TEXT("an eyes click"), Draft.Step(Catalog, State, Eyes, 0, -1) == EAcPreWorldDraftEdit::Applied);
	TestTrue(TEXT("then a heritage click"), Draft.Step(Catalog, State, EAcPreWorldCreationField::Heritage, 0, 1) ==
		EAcPreWorldDraftEdit::Applied);
	TestTrue(TEXT("holds the dependents"), Draft.IsIdentityPending(State.Echo) &&
		Draft.CanStep(Catalog, State, EAcPreWorldCreationField::SkinShade, 0, 1) == EAcPreWorldDraftEdit::Busy);
	const TOptional<AcPreWorldCreationProposal> Heritage = Draft.TakeDue(State.Echo);
	TestTrue(TEXT("and goes alone, on the echo"), Heritage.IsSet() && Heritage->heritage_key == 2u &&
		Heritage->eyes_index == State.Echo.eyes_index);
	Draft.MarkSent(*Heritage, State.Echo);
	TestTrue(TEXT("still holding them in flight"), Draft.IsIdentityPending(State.Echo));
	State.Echo.heritage_key = 2u;
	State.Echo.eyes_index = 2;
	Draft.OnApplied(State.Echo);
	TestTrue(TEXT("the refit echo is what shows"), Draft.IsSettled() && !Draft.IsIdentityPending(State.Echo) &&
		Draft.Present(State.Echo).eyes_index == 2);

	// A refusal snaps back to the echo, dropping what was queued behind it.
	State.Echo.heritage_key = 1u;
	Draft.Step(Catalog, State, Eyes, 0, 1);
	Draft.MarkSent(*Draft.TakeDue(State.Echo), State.Echo);
	Draft.Step(Catalog, State, Eyes, 0, 1);
	Draft.OnRefused();
	TestTrue(TEXT("a refusal shows the echo again"), Draft.IsSettled() && Draft.Present(State.Echo).eyes_index == 2);

	// Review 16: a click during a settling identity edit is not lost. Another identity click coalesces (one
	// identity proposal in flight, the newest next); a dependent click waits and applies against the refit.
	{
		FAcPreWorldCreationStateState Pending = State;
		FAcPreWorldCreationDraft Identity;
		Identity.Step(Catalog, Pending, EAcPreWorldCreationField::Heritage, 0, 1);
		const TOptional<AcPreWorldCreationProposal> Sent = Identity.TakeDue(Pending.Echo);
		Identity.MarkSent(*Sent, Pending.Echo);
		TestTrue(TEXT("a heritage click during a pending heritage is taken"),
			Identity.Step(Catalog, Pending, EAcPreWorldCreationField::Heritage, 0, 1) == EAcPreWorldDraftEdit::Applied &&
			Identity.Present(Pending.Echo).heritage_key == 1u);
		TestFalse(TEXT("but waits behind the one in flight"), Identity.TakeDue(Pending.Echo).IsSet());
		TestTrue(TEXT("a dependent click meanwhile is kept"),
			Identity.Step(Catalog, Pending, EAcPreWorldCreationField::SkinShade, 0, 1) == EAcPreWorldDraftEdit::Queued &&
			Identity.Step(Catalog, Pending, EAcPreWorldCreationField::Eyes, 0, 1) == EAcPreWorldDraftEdit::Queued &&
			Identity.HasQueuedSteps());
		TestFalse(TEXT("and not applied while the identity is pending"),
			Identity.ReplayQueued(Catalog, Pending));
		Pending.Echo.heritage_key = 2u;
		Pending.Echo.skin_shade = 0.3f;
		Identity.OnApplied(Pending.Echo);
		const TOptional<AcPreWorldCreationProposal> Newest = Identity.TakeDue(Pending.Echo);
		TestTrue(TEXT("the newest heritage goes next, alone"), Newest.IsSet() && Newest->heritage_key == 1u &&
			FMath::IsNearlyEqual(Newest->skin_shade, 0.3f));
		Identity.MarkSent(*Newest, Pending.Echo);
		Pending.Echo.heritage_key = 1u;
		Pending.Echo.eyes_index = 3;
		Identity.OnApplied(Pending.Echo);
		TestTrue(TEXT("once it settles the kept clicks apply against the refit"),
			Identity.ReplayQueued(Catalog, Pending) && !Identity.HasQueuedSteps() &&
			FMath::IsNearlyEqual(Identity.Present(Pending.Echo).skin_shade, 0.35f, 1.0e-4f) &&
			Identity.Present(Pending.Echo).eyes_index == 0);
		// A kept click the refit no longer allows is dropped silently: heritage 2 has no eyes to step.
		FAcPreWorldCreationDraft Dropped;
		Pending.Echo = State.Echo;
		Dropped.Step(Catalog, Pending, EAcPreWorldCreationField::Heritage, 0, 1);
		Dropped.MarkSent(*Dropped.TakeDue(Pending.Echo), Pending.Echo);
		Dropped.Step(Catalog, Pending, EAcPreWorldCreationField::Eyes, 0, 1);
		Pending.Echo.heritage_key = 2u;
		Dropped.OnApplied(Pending.Echo);
		TestTrue(TEXT("a kept click the refit removed is dropped"), !Dropped.ReplayQueued(Catalog, Pending) &&
			!Dropped.HasQueuedSteps() && Dropped.IsSettled());
		// A burst past the queue's bound is refused, not claimed as kept.
		FAcPreWorldCreationDraft Burst;
		Pending.Echo = State.Echo;
		Burst.Step(Catalog, Pending, EAcPreWorldCreationField::Heritage, 0, 1);
		int32 Kept = 0;
		for (int32 Click = 0; Click < 40; ++Click)
		{
			Kept += Burst.Step(Catalog, Pending, EAcPreWorldCreationField::SkinShade, 0, 1) == EAcPreWorldDraftEdit::Queued
				? 1 : 0;
		}
		TestEqual(TEXT("a burst keeps at most 32 clicks"), Kept, 32);
		TestTrue(TEXT("and refuses the rest"), Burst.Step(Catalog, Pending, EAcPreWorldCreationField::SkinShade, 0, 1) ==
			EAcPreWorldDraftEdit::Busy);
	}

	// A new echo with nothing in flight (Randomize) rebases an unsent edit onto it.
	Draft.Step(Catalog, State, EAcPreWorldCreationField::SkinShade, 0, -1);
	State.Echo.eyes_index = 0;
	Draft.OnEcho(State.Echo);
	TestTrue(TEXT("the new echo shows under the unsent edit"), Draft.Present(State.Echo).eyes_index == 0 &&
		FMath::IsNearlyEqual(Draft.Present(State.Echo).skin_shade, 0.47f, 1.0e-4f));
	Draft.Reset();

	// Credits: a step the credits cannot pay for is refused, as retail refuses it; walking back always works.
	TestTrue(TEXT("training costs the catalog's trained cost"), Draft.Step(Catalog, State, EAcPreWorldCreationField::Skill,
		0, 1) == EAcPreWorldDraftEdit::Applied && AcPreWorldCreationCredits::PredictedRemainingSkillCredits(Catalog,
		State, Draft.Present(State.Echo)) == 0);
	TestTrue(TEXT("a second training with no credits left is refused"),
		Draft.Step(Catalog, State, EAcPreWorldCreationField::Skill, 1, 1) == EAcPreWorldDraftEdit::Unaffordable &&
		Draft.CanStep(Catalog, State, EAcPreWorldCreationField::Skill, 1, 1) == EAcPreWorldDraftEdit::Unaffordable);
	TestTrue(TEXT("as is raising an attribute with none"),
		Draft.CanStep(Catalog, State, EAcPreWorldCreationField::Attribute, 0, 1) == EAcPreWorldDraftEdit::Unaffordable);
	TestTrue(TEXT("lowering one by a point is fine and frees a point"), Draft.Step(Catalog, State,
		EAcPreWorldCreationField::Attribute, 0, -1) == EAcPreWorldDraftEdit::Applied &&
		AcPreWorldCreationCredits::PredictedRemainingAttributeCredits(State, Draft.Present(State.Echo)) == 1);
	TestTrue(TEXT("Shift lowers ten more"), Draft.Step(Catalog, State, EAcPreWorldCreationField::Attribute, 0, -10) ==
		EAcPreWorldDraftEdit::Applied && AcPreWorldCreationCredits::PredictedRemainingAttributeCredits(State,
		Draft.Present(State.Echo)) == 11);
	TestTrue(TEXT("and a Shift raise elsewhere stops at the eleven left"), Draft.Step(Catalog, State,
		EAcPreWorldCreationField::Attribute, 1, 10) == EAcPreWorldDraftEdit::Applied &&
		Draft.Step(Catalog, State, EAcPreWorldCreationField::Attribute, 1, 10) == EAcPreWorldDraftEdit::Applied &&
		Draft.Present(State.Echo).attributes[1] == 61u &&
		AcPreWorldCreationCredits::PredictedRemainingAttributeCredits(State, Draft.Present(State.Echo)) == 0);
	TestTrue(TEXT("then a Shift raise has nothing to spend"),
		Draft.Step(Catalog, State, EAcPreWorldCreationField::Attribute, 1, 10) == EAcPreWorldDraftEdit::Unaffordable);
	TestTrue(TEXT("untraining refunds"), Draft.Step(Catalog, State, EAcPreWorldCreationField::Skill, 0, -1) ==
		EAcPreWorldDraftEdit::Applied && AcPreWorldCreationCredits::PredictedRemainingSkillCredits(Catalog, State,
		Draft.Present(State.Echo)) == 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCreationCreditsTest,
	"Mattekar.UI.PreWorld.CreationCredits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCreationCreditsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldCreationCredits;
	FAcPreWorldCreationCatalogState Catalog;
	FAcPreWorldCreationStateState State;
	MakeDraftFixture(Catalog, State);
	// Arcane Lore's heritage entry {normalCost 0, primaryCost 2} wins over its base option.
	Catalog.Options.Add(MakeStepOption(AC_PREWORLD_CREATION_OPTION_SKILL, 1u, 1u, 0u,
		AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT, 2));
	// A skill that cannot be specialized (retail's 999).
	Catalog.Options.Add(MakeStepOption(AC_PREWORLD_CREATION_OPTION_SKILL, 2u, 0u, 0u));
	Catalog.Options.Last().Value0 = 2;
	Catalog.Options.Last().Value1 = 1001;
	const FSkillCosts Base = SkillCosts(Catalog, 1u, 0u);
	TestTrue(TEXT("a base option's costs"), Base.Train == 4 && Base.SpecTotal == 10);
	const FSkillCosts Heritage = SkillCosts(Catalog, 1u, 1u);
	TestTrue(TEXT("the heritage entry first"), Heritage.Train == 0 && Heritage.SpecTotal == 2);
	TestTrue(TEXT("only for its own heritage"), SkillCosts(Catalog, 2u, 1u).Train == 4);
	TestTrue(TEXT("an unlisted skill costs nothing"), SkillCosts(Catalog, 1u, 30u).Train == 0);
	TestEqual(TEXT("specializing a trained skill costs the difference"), SkillStepCost(Base, 2u, 3u), 6);
	TestEqual(TEXT("and untraining a specialized one refunds the whole"), SkillStepCost(Base, 3u, 1u), -10);

	State.RemainingSkillCredits = 20u;
	State.Echo.skill_count = 3u;
	State.Echo.skill_levels[2] = 2u;
	AcPreWorldCreationProposal Next = State.Echo;
	Next.skill_levels[2] = 3u;
	TestFalse(TEXT("a 999 step is unavailable whatever the credits"), IsAffordable(Catalog, State, State.Echo, Next));
	Next = State.Echo;
	Next.skill_levels[0] = 3u;
	TestTrue(TEXT("a step the credits cover"), IsAffordable(Catalog, State, State.Echo, Next) &&
		PredictedRemainingSkillCredits(Catalog, State, Next) == 10);
	State.RemainingSkillCredits = 9u;
	TestFalse(TEXT("and one they do not"), IsAffordable(Catalog, State, State.Echo, Next));
	TestTrue(TEXT("walking a short draft back is allowed"), IsAffordable(Catalog, State, Next, State.Echo));
	return true;
}

// #2156: the appearance pickers' policy. A shade stop is picked by its centre and read back the way the client
// picks a palette; a swatch picks a value the catalog offers (Choose); during an identity edit the value, not a
// step, is kept and picked against the refit, or dropped when the refit no longer offers it.

/** Two heritages: the first offers three hair colours and a headgear with four colours, the second two hair colours. */
static void MakeAppearanceFixture(FAcPreWorldCreationCatalogState& OutCatalog, FAcPreWorldCreationStateState& OutState)
{
	OutCatalog = FAcPreWorldCreationCatalogState();
	OutCatalog.bValid = true;
	OutCatalog.bComplete = true;
	OutCatalog.Options = {
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 1u, 1u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 2u, 2u, 0u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, 0u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, 1u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, 2u, 1u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, 0u, 2u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, 1u, 2u, 1u),
		MakeStepOption(AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE, 0u, 1u, 1u)};
	for (uint32 Color = 0u; Color < 4u; ++Color)
	{
		OutCatalog.Options.Add(MakeStepOption(AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, Color, 1u, 1u));
	}
	OutState = FAcPreWorldCreationStateState();
	OutState.bValid = true;
	OutState.bComplete = true;
	OutState.TotalAttributeCredits = 330u;
	OutState.TotalSkillCredits = 50u;
	AcPreWorldCreationProposal& Echo = OutState.Echo;
	Echo.heritage_key = 1u;
	Echo.gender_key = 1u;
	Echo.hair_color_index = 0;
	Echo.headgear_style_index = -1;
	Echo.headgear_color_index = -1;
	Echo.hair_shade = 0.5f;
	for (uint32& Attribute : Echo.attributes)
	{
		Attribute = 55u;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCreationAppearanceTest,
	"Mattekar.UI.PreWorld.CreationAppearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCreationAppearanceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldCreationAppearance;
	// Every stop of a hair set (13) and of the largest skin set (30) round-trips through its centre shade, and
	// the stop arrows reach each one in turn.
	for (const int32 Count : {13, 30})
	{
		bool bRoundTrips = true;
		bool bStepsEveryStop = true;
		for (int32 Stop = 0; Stop < Count; ++Stop)
		{
			bRoundTrips &= ShadeStop(StopShade(Stop, Count), Count) == Stop;
			const TOptional<float> Next = StepStop(StopShade(Stop, Count), Count, 1);
			bStepsEveryStop &= Stop == Count - 1 ? !Next.IsSet() : (Next.IsSet() && ShadeStop(*Next, Count) == Stop + 1);
		}
		TestTrue(FString::Printf(TEXT("each of %d stops round-trips through its centre"), Count), bRoundTrips);
		TestTrue(FString::Printf(TEXT("the arrows step through all %d stops, one at a time"), Count), bStepsEveryStop);
		TestEqual(FString::Printf(TEXT("shade 0 picks the first of %d"), Count), ShadeStop(0.0f, Count), 0);
		TestEqual(FString::Printf(TEXT("shade 1 picks the last of %d, as the client's 1e-6 does"), Count),
			ShadeStop(1.0f, Count), Count - 1);
		TestFalse(FString::Printf(TEXT("no stop below the first of %d"), Count), StepStop(0.0f, Count, -1).IsSet());
	}
	TestEqual(TEXT("retail's Hair Shade 0.39 of 13 is the sixth stop"), ShadeStop(0.39f, 13), 5);
	TestEqual(TEXT("no stops picks nothing"), ShadeStop(0.5f, 0), 0);
	TestTrue(TEXT("the Gear Knight and both Olthoi have no face or clothing choices"),
		!HasFaceAndClothing(6u) && !HasFaceAndClothing(12u) && !HasFaceAndClothing(13u) && HasFaceAndClothing(1u));

	FAcPreWorldCreationCatalogState Catalog;
	FAcPreWorldCreationStateState State;
	MakeAppearanceFixture(Catalog, State);
	using AcPreWorldCreationStep::Choose;
	using AcPreWorldCreationStep::ChooseShade;
	const TOptional<AcPreWorldCreationProposal> Picked = Choose(Catalog, State.Echo, EAcPreWorldCreationField::HairColor, 2);
	TestTrue(TEXT("a swatch picks a value the catalog offers"), Picked.IsSet() && Picked->hair_color_index == 2);
	TestFalse(TEXT("an off-catalog value is refused"),
		Choose(Catalog, State.Echo, EAcPreWorldCreationField::HairColor, 3).IsSet());
	TestFalse(TEXT("the value already chosen changes nothing"),
		Choose(Catalog, State.Echo, EAcPreWorldCreationField::HairColor, 0).IsSet());
	TestFalse(TEXT("a headgear colour needs a headgear"),
		Choose(Catalog, State.Echo, EAcPreWorldCreationField::HeadgearColor, 1).IsSet());
	// Hosted creator radios use the same validated direct-choice path as appearance swatches.
	TestTrue(TEXT("a radio picks an identity offered by the catalog"),
		Choose(Catalog, State.Echo, EAcPreWorldCreationField::Heritage, 2).IsSet());
	const TOptional<AcPreWorldCreationProposal> Shaded = ChooseShade(State.Echo, EAcPreWorldCreationField::HairShade, 1.5f);
	TestTrue(TEXT("a shade is clamped to 0..1"), Shaded.IsSet() && Shaded->hair_shade == 1.0f);
	TestFalse(TEXT("only a shade field takes a shade"),
		ChooseShade(State.Echo, EAcPreWorldCreationField::HairColor, 0.2f).IsSet());
	TestEqual(TEXT("a headgear style's values start with none"),
		AcPreWorldCreationStep::ChoiceValues(Catalog, State.Echo, EAcPreWorldCreationField::HeadgearStyle),
		TArray<int32>({-1, 0}));

	// The draft takes a swatch at once and sends it like a step.
	FAcPreWorldCreationDraft Draft;
	TestTrue(TEXT("a swatch click is taken"),
		Draft.Choose(Catalog, State, EAcPreWorldCreationField::HairColor, 1) == EAcPreWorldDraftEdit::Applied &&
		Draft.Present(State.Echo).hair_color_index == 1);
	TestTrue(TEXT("a stop click is taken"),
		Draft.ChooseShade(Catalog, State, EAcPreWorldCreationField::HairShade, StopShade(9, 13)) ==
			EAcPreWorldDraftEdit::Applied && ShadeStop(Draft.Present(State.Echo).hair_shade, 13) == 9);
	Draft.Reset();

	// While a heritage edit settles, the value is kept; the refit decides whether it still exists.
	TestTrue(TEXT("a heritage click"), Draft.Step(Catalog, State, EAcPreWorldCreationField::Heritage, 0, 1) ==
		EAcPreWorldDraftEdit::Applied);
	TestTrue(TEXT("a swatch meanwhile is kept by value"),
		Draft.Choose(Catalog, State, EAcPreWorldCreationField::HairColor, 1) == EAcPreWorldDraftEdit::Queued);
	TestTrue(TEXT("and a stop too"), Draft.ChooseShade(Catalog, State, EAcPreWorldCreationField::HairShade,
		StopShade(2, 13)) == EAcPreWorldDraftEdit::Queued);
	const TOptional<AcPreWorldCreationProposal> Heritage = Draft.TakeDue(State.Echo);
	Draft.MarkSent(*Heritage, State.Echo);
	// The client refits the heritage, resetting the hair colour and shade.
	State.Echo.heritage_key = 2u;
	State.Echo.hair_color_index = 0;
	State.Echo.hair_shade = 0.0f;
	Draft.OnApplied(State.Echo);
	TestTrue(TEXT("the refit replays the picked value, not a step from the refit's"),
		Draft.ReplayQueued(Catalog, State) && Draft.Present(State.Echo).hair_color_index == 1 &&
		ShadeStop(Draft.Present(State.Echo).hair_shade, 13) == 2);
	Draft.Reset();
	State.Echo.heritage_key = 1u;
	Draft.Step(Catalog, State, EAcPreWorldCreationField::Heritage, 0, 1);
	Draft.Choose(Catalog, State, EAcPreWorldCreationField::HairColor, 2);
	Draft.MarkSent(*Draft.TakeDue(State.Echo), State.Echo);
	State.Echo.heritage_key = 2u;
	State.Echo.hair_color_index = 0;
	Draft.OnApplied(State.Echo);
	TestFalse(TEXT("a value the refit removed is dropped"), Draft.ReplayQueued(Catalog, State));
	TestEqual(TEXT("leaving the refit's own"), Draft.Present(State.Echo).hair_color_index, 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
