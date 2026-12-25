#include "AcJournalWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadPanelTest.h"
#include "AcJournalDomain.h"
#include "AcJournalModel.h"
#include "AcUiModelTestAccess.h"
#include "AcUiWindowManager.h"

#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// #9506: the Journal stepped through by a gamepad.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalGamepadTest, "Mattekar.UI.Journal.GamepadSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalGamepadTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted window is not stepped through"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcJournalDomain* Domain = FAcUiModelTestAccess::MakeJournalDomain();
	UAcJournalModel& Model = *Domain->GetModel();
	TArray<FAcContractValue> Contracts;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcContractValue& Contract = Contracts.AddDefaulted_GetRef();
		Contract.ContractId = 101 + Index;
		Contract.Name = FString::Printf(TEXT("Contract %d"), Index);
		Contract.Stage = EAcContractStage::InProgress;
		Contract.Detail = FString::ChrN(4000, TEXT('m'));
		for (int32 At = 8; At < Contract.Detail.Len(); At += 9)
		{
			Contract.Detail[At] = TEXT(' ');
		}
	}
	FAcUiModelTestAccess::SetJournalContracts(Model, Contracts);
	TArray<FAcJournalPageValue> Pages;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcJournalPageValue& Page = Pages.AddDefaulted_GetRef();
		Page.PageNumber = Index + 1;
		Page.Title = FString::Printf(TEXT("Page %d"), Index + 1);
	}
	const FString Path = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("JournalGamepad"), TEXT(".json"));
	FAcUiModelTestAccess::SetJournalWritablePages(*Domain, Path, 0x50000001u, Pages);
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	WindowManager->Present(Journal);
	Journal->SetJournalDomain(Domain);
	Journal->SetJournalOpen(true);
	ON_SCOPE_EXIT
	{
		Journal->RemoveFromParent();
		IFileManager::Get().Delete(*Path, false, false, true);
	};

	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey X = EKeys::Gamepad_FaceButton_Left;
	const FKey Down = EKeys::Gamepad_DPad_Down;
	FAcGamepadPanelTest Pad(Viewport, *Journal, {TEXT("JournalAbandonPrompt"), TEXT("JournalDeletePrompt")});
	const auto Shown = [Journal]() { return Cast<UTextBlock>(Journal->WidgetTree->FindWidget(TEXT("JournalContractName")))->GetText().ToString(); };
	TestTrue(TEXT("it opens on the first contract, with its text"), Pad.On() == TEXT("JournalContractRow0") && Shown() == TEXT("Contract 0"));
	Pad.Press(Down);
	TestTrue(TEXT("which goes along with the mark"), Pad.On() == TEXT("JournalContractRow1") && Shown() == TEXT("Contract 1"));
	const UScrollBox* Detail = Cast<UScrollBox>(Journal->WidgetTree->FindWidget(TEXT("JournalContractDetail")));
	Pad.Cursor.NoteStick(EKeys::Gamepad_RightY, -1.0f);
	Pad.Frames(20);
	Pad.Cursor.NoteStick(EKeys::Gamepad_RightY, 0.0f);
	Pad.Frames(20);
	TestTrue(TEXT("the right stick scrolls that text"), Pad.Sent->Wheel < 0.0f &&
		AcGamepadStops::FindRect(Detail->GetCachedWidget()->GetTickSpaceGeometry()).IsInside(Pad.Sent->WheelAt) && Pad.On() == TEXT("JournalContractRow1"));

	Pad.Press(EKeys::Gamepad_LeftShoulder);
	Pad.Frames(20);
	TestTrue(TEXT("the pages open on the current one's list"), Journal->GetActiveTab() == 2 && Pad.On() == TEXT("JournalPageRow0"));
	Pad.Press(Down);
	TestTrue(TEXT("X deletes, and A opens"), Pad.Says(X) == TEXT("Delete Page") && Pad.Says(A) == TEXT("Open"));
	Pad.Press(X);
	const UAcUiConfirmation* Delete = Cast<UAcUiConfirmation>(Journal->WidgetTree->FindWidget(TEXT("JournalDeletePrompt")));
	TestTrue(TEXT("a written page's question names the marked one, starting on Keep"), Delete->IsPending() && Delete->GetPayload().Id == 2 &&
		Pad.IsOn(Delete->GetCancelButton()->GetCachedWidget()));
	Pad.Frames(60);
	Pad.Click(Delete->GetCancelButton());
	TestTrue(TEXT("kept"), !Delete->IsPending() && Model.GetPageValues().Num() == 3 && Pad.On() == TEXT("JournalPageRow1"));
	Pad.Press(A);
	Pad.Frames(20);
	TestTrue(TEXT("A turns to that page, at its top"), Journal->GetActiveTab() == 1 && Model.GetCurrentPageNumber() == 2 && Pad.On() == TEXT("JournalLabel"));
	Pad.Press(Down);
	const FString Second = Pad.On();
	Pad.Press(EKeys::Gamepad_LeftShoulder);
	Pad.Press(EKeys::Gamepad_RightShoulder);
	Pad.Frames(20);
	TestTrue(TEXT("come back to by its tab, the mark is where it was"), Second != TEXT("JournalLabel") && Pad.On() == Second);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
