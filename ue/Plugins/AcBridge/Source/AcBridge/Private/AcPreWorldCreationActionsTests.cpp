#include "AcPreWorldDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldScreenTestFixture.h"
#include "AcTooltipWidget.h"
#include "Components/EditableTextBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #2248: Randomize and Create act on the settled echo (ADR 0020), but they never flicker while the player clicks
// through the choices: each stays enabled while a draft proposal is in flight, and a click meanwhile is queued
// behind the draft and goes once it has settled. Randomize drops the unsent draft (it replaces every choice);
// Create keeps it.

namespace AcPreWorldCreationActionsTests
{
	/** A creator on a domain whose mailbox accepts every operation, recording what goes. */
	struct FCreator
	{
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = nullptr;
		UAcPreWorldDomain* Domain = nullptr;
		TArray<uint32> Sent;
		/** While set, the mailbox refuses (the writer waits for the bridge to take the last acknowledgement). */
		bool bRefuse = false;

		bool Open(FAutomationTestBase& Test)
		{
			using namespace AcPreWorldScreenTests;
			Screen = MakeScreen(Test, Viewport);
			if (Screen == nullptr)
			{
				return false;
			}
			Domain = FAcUiModelTestAccess::MakePreWorldDomain();
			FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [this](uint32 Operation)
			{
				if (bRefuse)
				{
					return false;
				}
				Sent.Add(Operation);
				return true;
			});
			OpenCreation(*Domain->GetModel());
			Screen->SetPreWorldDomain(Domain);
			return true;
		}

		uint32 Pending() const { return FAcUiModelTestAccess::GetPreWorldPendingOperation(*Domain); }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldRandomizeHoldsTest,
	"Mattekar.UI.PreWorld.RandomizeHoldsThroughProposal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldRandomizeHoldsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	ExpectNoPlayerFocus(*this);
	AcPreWorldCreationActionsTests::FCreator Creator;
	if (!Creator.Open(*this))
	{
		return false;
	}
	UAcPreWorldScreen& Screen = *Creator.Screen;
	ON_SCOPE_EXIT { Creator.Screen->RemoveFromParent(); };
	TestTrue(TEXT("Randomize is ready on a settled draft"), IsEnabled(Screen, TEXT("CreationRandomize")));

	Screen.AdjustCreationField(EAcPreWorldCreationField::Heritage, 0, 1);
	TestTrue(TEXT("a heritage click sends its proposal"), Creator.Sent.Num() == 1 &&
		Creator.Sent[0] == AC_PREWORLD_OPERATION_APPLY_PROPOSAL && Creator.Pending() == AC_PREWORLD_OPERATION_APPLY_PROPOSAL);
	TestTrue(TEXT("Randomize stays enabled while it is in flight"), IsEnabled(Screen, TEXT("CreationRandomize")));
	Screen.AdjustCreationField(EAcPreWorldCreationField::Heritage, 0, -1);
	TestTrue(TEXT("and through another click, which waits in the draft"), IsEnabled(Screen, TEXT("CreationRandomize")) &&
		Creator.Sent.Num() == 1);

	Click(Screen, TEXT("CreationRandomize"));
	TestTrue(TEXT("a Randomize meanwhile is queued, not sent"), Creator.Sent.Num() == 1 &&
		Creator.Domain->GetQueuedCreationAction() == EAcPreWorldQueuedCreationAction::Randomize);
	TestTrue(TEXT("and stays enabled"), IsEnabled(Screen, TEXT("CreationRandomize")));
	Click(Screen, TEXT("CreationRandomize"));
	TestEqual(TEXT("a second click coalesces into it"), Creator.Sent.Num(), 1);
	TestFalse(TEXT("the draft takes no edit while it waits"), Creator.Domain->StepCreation(
		EAcPreWorldCreationField::Heritage, 0, 1));

	FAcUiModelTestAccess::AnswerPreWorldOperation(*Creator.Domain);
	TestTrue(TEXT("once the proposal answers, Randomize goes alone (the unsent click was dropped)"),
		Creator.Sent.Num() == 2 && Creator.Sent[1] == AC_PREWORLD_OPERATION_RANDOMIZE &&
		Creator.Domain->GetQueuedCreationAction() == EAcPreWorldQueuedCreationAction::None);
	FAcUiModelTestAccess::AnswerPreWorldOperation(*Creator.Domain);
	TestTrue(TEXT("and once it answers, it is ready again"), IsEnabled(Screen, TEXT("CreationRandomize")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCreateWaitsTest,
	"Mattekar.UI.PreWorld.CreateWaitsForSettledDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCreateWaitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	ExpectNoPlayerFocus(*this);
	AcPreWorldCreationActionsTests::FCreator Creator;
	if (!Creator.Open(*this))
	{
		return false;
	}
	UAcPreWorldScreen& Screen = *Creator.Screen;
	ON_SCOPE_EXIT { Creator.Screen->RemoveFromParent(); };
	const UWidget* Submit = Find<UWidget>(Screen, TEXT("CreationSubmit"));
	TestFalse(TEXT("an unnamed draft can't be created"), IsEnabled(Screen, TEXT("CreationSubmit")));
	TestEqual(TEXT("and its tooltip says why"), UAcTooltipWidget::GetText(Submit).ToString(),
		FString(TEXT("Your character must be named first.")));
	UEditableTextBox* Name = Find<UEditableTextBox>(Screen, TEXT("CreationName"));
	if (!TestNotNull(TEXT("the name field"), Name))
	{
		return false;
	}
	Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Rethree")));
	TestTrue(TEXT("named, it can"), IsEnabled(Screen, TEXT("CreationSubmit")));
	TestTrue(TEXT("with no tooltip"), UAcTooltipWidget::GetText(Submit).IsEmpty());

	Screen.AdjustCreationField(EAcPreWorldCreationField::Heritage, 0, 1);
	TestTrue(TEXT("Create stays enabled while a proposal is in flight"), IsEnabled(Screen, TEXT("CreationSubmit")) &&
		Creator.Pending() == AC_PREWORLD_OPERATION_APPLY_PROPOSAL);
	Click(Screen, TEXT("CreationSubmit"));
	TestTrue(TEXT("a Create meanwhile is queued"), Creator.Sent.Num() == 1 &&
		Creator.Domain->GetQueuedCreationAction() == EAcPreWorldQueuedCreationAction::Submit);
	TestTrue(TEXT("and its name holds until it goes"), Name->GetIsReadOnly());
	// The mailbox refuses the first try (as the writer does until the last terminal is taken): it stays queued,
	// its name still held, and goes on the next tick.
	Creator.bRefuse = true;
	FAcUiModelTestAccess::AnswerPreWorldOperation(*Creator.Domain);
	TestTrue(TEXT("a refused try keeps it queued"), Creator.Sent.Num() == 1 &&
		Creator.Domain->GetQueuedCreationAction() == EAcPreWorldQueuedCreationAction::Submit);
	TestTrue(TEXT("with its name still held"), Name->GetIsReadOnly());
	Creator.bRefuse = false;
	FAcUiModelTestAccess::AnswerPreWorldOperation(*Creator.Domain);
	TestTrue(TEXT("and goes on the settled echo once the proposal answers"), Creator.Sent.Num() == 2 &&
		Creator.Sent[1] == AC_PREWORLD_OPERATION_SUBMIT_CREATE &&
		Creator.Domain->GetQueuedCreationAction() == EAcPreWorldQueuedCreationAction::None);
	TestFalse(TEXT("then the name is editable again"), Name->GetIsReadOnly());

	Name->OnTextChanged.Broadcast(FText::GetEmpty());
	TestEqual(TEXT("while the game creates it, the tooltip says to wait"), UAcTooltipWidget::GetText(Submit).ToString(),
		FString(TEXT("Wait for the game to finish.")));
	return true;
}

#endif
