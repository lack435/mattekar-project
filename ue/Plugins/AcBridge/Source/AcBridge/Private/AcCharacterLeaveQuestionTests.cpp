#include "AcCharacterLeaveQuestion.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcUiSlateTestHost.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Components/EditableTextBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #9476: the creator over its scene asks before a changed character is left, keeps it for the session either way, and
// opens on it again without asking anew. Untouched, it is left as before.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLeaveQuestionTest, "Mattekar.UI.PreWorld.LeaveQuestion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterLeaveQuestionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the question's keys are skipped"));
		return true;
	}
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
	Heritage.Genders = {{1, Gender}, {2, Gender}};
	Heritage.Templates = {{"Custom", 0, 0, {55, 55, 55, 55, 55, 55}, {}, {}}};
	Creator->Tables.CharacterGeneration.Heritages.emplace(1u, Heritage);
	Creator->Tables.CharacterGeneration.StartingAreas = {{"Holtburg", {}}, {"Yaraq", {}}};
	Creator->Tables.Skills[1].Costs = {4, 8};
	Creator->Choice.Heritage = 1;
	Creator->Choice.Gender = 1;
	Creator->Choice.Template = 0;
	if (!TestTrue(TEXT("the creator opens"), Creator->Refit(Creator->Choice, true, true)))
	{
		return false;
	}
	Creator->BuildCatalog();

	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen is created"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	TArray<uint32> Sent;
	FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [&Sent](uint32 Operation)
	{
		Sent.Add(Operation);
		return false;
	});
	FAcNativeSessionUpdate Update;
	Update.Phase = EAcNativeSessionPhase::CharacterList;
	Update.AllowedCharacters = 20;
	Update.Characters.Add({0x50000456, TEXT("Bea"), 0, false});
	// The roster's words come from the lobby, which would send to a session: it is there only for these.
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	const auto Open = [&](TSharedPtr<FAcPreWorldNativeCreation> Fresh)
	{
		Domain->Lobby = Lobby;
		Domain->OpenNativeCreation(Update, Fresh ? UAcPreWorldDomain::FKeptNativeCreation{Fresh}
			: MoveTemp(Domain->KeptNativeCreation));
		Domain->KeptNativeCreation = {};
		Domain->Lobby = nullptr;
	};
	const auto Leave = [&]
	{
		Domain->Lobby = Lobby;
		Domain->LeaveNativeCreation(Update);
		Domain->Lobby = nullptr;
	};
	Open(Creator);
	Screen->SetPreWorldDomain(Domain);
	const auto IsAsked = [Screen] { return IsShown(*Screen, TEXT("PreWorldLeave")); };

	TestFalse(TEXT("a creator just opened has nothing changed"), Domain->HasCreationChanged());
	TestTrue(TEXT("the pad's Start opens the System Menu over it"), Screen->LeavesStartToSystemMenu());
	Click(*Screen, TEXT("CreationCancel"));
	TestTrue(TEXT("and is left without a question"), !IsAsked() && Sent == TArray<uint32>({AC_PREWORLD_OPERATION_CANCEL_CREATE}));

	// A look changed and a name typed, on the third step.
	Sent.Reset();
	AcPreWorldCreationProposal Proposal = Domain->GetPresentedCreation();
	Proposal.nose_index = 1 - Proposal.nose_index;
	TestTrue(TEXT("a nose is chosen"), Creator->Apply(Proposal, false));
	Domain->PublishNativeCreation();
	TestTrue(TEXT("which is a change"), Domain->HasCreationChanged());
	Click(*Screen, PageButtons[5]);
	if (UEditableTextBox* Name = Find<UEditableTextBox>(*Screen, TEXT("CreationName")))
	{
		Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Ander")));
	}
	Click(*Screen, PageButtons[2]);
	Host.Prepass();
	Click(*Screen, TEXT("CreationCancel"));
	TestTrue(TEXT("so leaving asks first"), IsAsked() && Sent.IsEmpty());
	TestEqual(TEXT("with staying the answer at hand"), Screen->GetFocusedControlName(), FString(TEXT("PreWorldLeaveStay")));
	TestFalse(TEXT("Start answers it, as Escape does"), Screen->LeavesStartToSystemMenu());
	FAcUiSlateTestHost::PressKey(EKeys::Tab, FModifierKeysState());
	TestEqual(TEXT("Tab goes to the other"), Screen->GetFocusedControlName(), FString(TEXT("PreWorldLeaveGo")));
	TestTrue(TEXT("Escape stays"), Screen->DismissForEscape() && !IsAsked() && Sent.IsEmpty());
	TestTrue(TEXT("Escape again asks again"), Screen->DismissForEscape() && IsAsked());
	Click(*Screen, TEXT("PreWorldLeaveGo"));
	TestTrue(TEXT("Leave leaves"), !IsAsked() && Sent == TArray<uint32>({AC_PREWORLD_OPERATION_CANCEL_CREATE}));
	TestFalse(TEXT("and one refused leaves the keys with the creator"), Screen->GetFocusedControlName().IsEmpty() ||
		Screen->GetFocusedControlName().StartsWith(TEXT("PreWorldLeave")));
	Click(*Screen, TEXT("CreationCancel"));
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	FAcPreWorldScreenTestAccess::Refresh(*Screen);
	TestFalse(TEXT("the switch turned off takes the question away"), IsAsked());
	Switch.Restore();
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));

	Leave();
	if (!TestTrue(TEXT("the character is kept"), !Domain->NativeCreation && Domain->KeptNativeCreation.Creation))
	{
		return false;
	}
	Open(nullptr);
	TestEqual(TEXT("and comes back with its look"), Domain->GetPresentedCreation().nose_index, Proposal.nose_index);
	TestEqual(TEXT("its step"), Screen->GetCreationPage(), 2);
	const UEditableTextBox* Name = Find<UEditableTextBox>(*Screen, TEXT("CreationName"));
	TestEqual(TEXT("and its name"), Name ? Name->GetText().ToString() : FString(), FString(TEXT("Ander")));
	TestFalse(TEXT("which is no change to ask about"), Domain->HasCreationChanged());
	Leave();
	TestTrue(TEXT("left untouched, it is still kept"), static_cast<bool>(Domain->KeptNativeCreation.Creation));

	// #9657 f1: a pending CreationDraft edit not yet applied to NativeCreation is flushed before Reset so
	// RequestCancelCreation(true) preserves it in KeptNativeCreation.
	Open(Creator);
	Sent.Reset();
	const int32 NoseBeforePending = Domain->GetPresentedCreation().nose_index;
	TestTrue(TEXT("a draft edit stages a new nose"), Domain->StepCreation(EAcPreWorldCreationField::Nose, 0, 1));
	const int32 PendingNose = Domain->GetPresentedCreation().nose_index;
	TestNotEqual(TEXT("draft changed nose before apply"), PendingNose, NoseBeforePending);
	Sent.Reset();
	Domain->RequestCancelCreation(true);
	TestEqual(TEXT("cancel with keep submitted cancel after flushing"), Sent,
		TArray<uint32>({AC_PREWORLD_OPERATION_CANCEL_CREATE}));
	Leave();
	if (TestTrue(TEXT("kept creation saved the flushed draft"), static_cast<bool>(Domain->KeptNativeCreation.Creation)))
	{
		Open(nullptr);
		TestEqual(TEXT("reopening restores the flushed pending nose edit"),
			Domain->GetPresentedCreation().nose_index, PendingNose);
	}

	// #9657 f1 (queued steps): an identity edit with a dependent edit queued behind it -- both when the identity
	// edit itself is still due and when the identity edit has already applied with the dependent edit still queued.
	{
		Domain->KeptNativeCreation = {};
		const uint32 StartGender = Domain->GetPresentedCreation().gender_key;
		const uint32 OtherGender = StartGender == 1u ? 2u : 1u;
		const int32 NoseBeforeQueued = Domain->GetPresentedCreation().nose_index;
		TestTrue(TEXT("an identity edit stages the other gender"),
			Domain->StepCreation(EAcPreWorldCreationField::Gender, 0, 1));
		TestTrue(TEXT("a dependent nose edit queues behind the pending identity edit"),
			Domain->StepCreation(EAcPreWorldCreationField::Nose, 0, 1));
		TestTrue(TEXT("the dependent edit is queued"), Domain->CreationDraft.HasQueuedSteps());
		// First case: apply the identity edit directly so TakeDue is unset while QueuedSteps still holds the nose step.
		AcPreWorldCreationProposal AppliedIdentity = Domain->GetPresentedCreation();
		TestTrue(TEXT("identity edit applies to native creator"), Creator->Apply(AppliedIdentity, false));
		Domain->CreationDraft.MarkSent(AppliedIdentity, Domain->GetModel()->GetCreationState().Echo);
		Domain->PublishNativeCreation(/*bAcknowledgeProposal=*/true);
		TestTrue(TEXT("draft settled while queued dependent step remains"),
			Domain->CreationDraft.IsSettled() && Domain->CreationDraft.HasQueuedSteps());
		Sent.Reset();
		Domain->RequestCancelCreation(true);
		TestEqual(TEXT("cancel with keep submitted cancel after replaying queued step"), Sent,
			TArray<uint32>({AC_PREWORLD_OPERATION_CANCEL_CREATE}));
		Leave();
		if (TestTrue(TEXT("kept creation saved the replayed queued step"), static_cast<bool>(Domain->KeptNativeCreation.Creation)))
		{
			Open(nullptr);
			TestEqual(TEXT("reopening keeps the applied gender"),
				Domain->GetPresentedCreation().gender_key, OtherGender);
			TestEqual(TEXT("and the queued nose edit that waited behind it"),
				Domain->GetPresentedCreation().nose_index, 1 - NoseBeforeQueued);
		}
		// Second case: identity edit still due AND dependent edit queued, then immediate RequestCancelCreation(true).
		Domain->KeptNativeCreation = {};
		const int32 NoseBeforeBoth = Domain->GetPresentedCreation().nose_index;
		TestTrue(TEXT("a second identity edit stages back to the original gender"),
			Domain->StepCreation(EAcPreWorldCreationField::Gender, 0, 1));
		TestTrue(TEXT("another dependent nose edit queues behind it"),
			Domain->StepCreation(EAcPreWorldCreationField::Nose, 0, 1));
		TestTrue(TEXT("both draft and queued step are pending"),
			!Domain->CreationDraft.IsSettled() && Domain->CreationDraft.HasQueuedSteps());
		Sent.Reset();
		Domain->RequestCancelCreation(true);
		Leave();
		if (TestTrue(TEXT("kept creation saved both pending identity and queued step"),
			static_cast<bool>(Domain->KeptNativeCreation.Creation)))
		{
			Open(nullptr);
			TestEqual(TEXT("reopening keeps the flushed identity edit"),
				Domain->GetPresentedCreation().gender_key, StartGender);
			TestEqual(TEXT("and the queued nose edit replayed after it"),
				Domain->GetPresentedCreation().nose_index, 1 - NoseBeforeBoth);
		}
	}

	// #9657 f2: with ac.CharacterScreens turned off while the creator is open, Cancel skips the leave question and
	// does not keep the draft.
	Domain->KeptNativeCreation = {};
	Sent.Reset();
	AcPreWorldCreationProposal ChangedAgain = Domain->GetPresentedCreation();
	ChangedAgain.nose_index = 1 - ChangedAgain.nose_index;
	TestTrue(TEXT("another edit makes the creator dirty"), Creator->Apply(ChangedAgain, false));
	Domain->PublishNativeCreation();
	TestTrue(TEXT("dirty before switch off"), Domain->HasCreationChanged());
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	Click(*Screen, TEXT("CreationCancel"));
	TestTrue(TEXT("switch off skips the leave question and cancels directly"),
		!IsAsked() && Sent == TArray<uint32>({AC_PREWORLD_OPERATION_CANCEL_CREATE}));
	Leave();
	TestFalse(TEXT("switch off leaves without keeping the draft"), static_cast<bool>(Domain->KeptNativeCreation.Creation));
	return true;
}

#endif
