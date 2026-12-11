#include "AcRetailCreationScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcUiDialog.h"
#include "AcOriginalViewRetailArt.h"
#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcRetailWindowSurface.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiTextField.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SVirtualWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailCreationHostTest,
	"Mattekar.UI.PreWorld.RetailCreatorDraftAndActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailCreationHostTest::RunTest(const FString&)
{
	if (&IAcOriginalViewUiAppearance::GetRetail().Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the hosted creator is unavailable"));
		return true;
	}
	using namespace AcPreWorldScreenTests;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	OpenCreation(*Domain->GetModel());
	// Presence selects native presentation state; the fixture's operation sender replaces the session.
	Domain->NativeCreation = MakeShared<FAcPreWorldNativeCreation>();
	TArray<uint32> Submitted;
	FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [&Submitted](uint32 Operation)
	{
		Submitted.Add(Operation);
		return true;
	});
	UAcRetailCreationScreen* Retail = CreateWidget<UAcRetailCreationScreen>(Viewport.World, UAcRetailCreationScreen::StaticClass());
	if (!TestTrue(TEXT("installed creator master opens"), Retail && Retail->Prepare(*Domain))) { return false; }
	TestEqual(TEXT("the hosted creator is a pre-world input surface"), AcUiPanels::IdForSurface(Retail), FName(TEXT("PreWorld")));
	Domain->RetailCreationScreen = Retail;
	TestTrue(TEXT("the domain recognizes its hosted creator"), Domain->IsScreenPresent());
	TestEqual(TEXT("the domain reports the hosted creation page"), Domain->GetScreenCreationPage(), 0);
	Domain->RetailCreationScreen = nullptr;
	// Own the Slate host: an editor without PIE has no game viewport to lay this out.
	const TSharedRef<SVirtualWindow> Host = SNew(SVirtualWindow).Size(FVector2D(1280.0, 720.0));
	Host->SetContent(Retail->TakeWidget());
	Host->SlatePrepass(1.0f);
	const FVector2D MasterSize = Retail->GetDesiredSize();
	TestTrue(TEXT("the master has its installed aspect ratio"), MasterSize.Y > 0.0 &&
		FMath::IsNearlyEqual(MasterSize.X / MasterSize.Y, 800.0 / 600.0));
	for (int32 Page = 0; Page < 6; ++Page)
	{
		Retail->Activate(0x100003EFu + Page);
		Host->SlatePrepass(1.0f);
		TestEqual(TEXT("page content cannot resize the master"), Retail->GetDesiredSize(), MasterSize);
		TestEqual(TEXT("progress selects its shared page"), Domain->NativeCreationPage, Page);
		FIntRect Rect;
		TestTrue(TEXT("active page retains its navigation controls"), Retail->Window->FindElementRect(0x100003C6, Rect));
		for (int32 Candidate = 0; Candidate < 6; ++Candidate)
		{
			TestEqual(TEXT("only the active inherited page is shown"),
				Retail->Window->FindElementRect(0x100003D1u + Candidate, Rect), Candidate == Page);
		}
	}
	TestTrue(TEXT("navigation sends no session operation"), Submitted.IsEmpty());
	FIntRect ExitRect;
	if (TestTrue(TEXT("Exit has a visible control"), Retail->Window->FindElementRect(0x100003CA, ExitRect)))
	{
		Retail->Window->MovePointer((ExitRect.Min + ExitRect.Max) / 2);
		Retail->Window->PressPointer(0.0);
		TestEqual(TEXT("the rendered Exit releases its own button"), Retail->Window->ReleasePointer(), 0x100003CAu);
	}
	Retail->Activate(0x100003CA);
	TestTrue(TEXT("Exit opens the stock confirmation"), Retail->Question == UAcRetailCreationScreen::EQuestion::Exit);
	TestNotNull(TEXT("Exit has a visible dialog surface"), Retail->DialogSurface.Get());
	Host->SlatePrepass(1.0f);
	TestEqual(TEXT("a modal shares the master layout bounds"), Retail->GetDesiredSize(), MasterSize);
	Retail->AnswerQuestion(AcCore::UiDialogNo);
	TestTrue(TEXT("declining Exit preserves the draft"), Submitted.IsEmpty());
	Retail->SetPage(2);
	const int32 FirstSkillRow = Retail->SkillRows.IndexOfByKey(0);
	if (TestTrue(TEXT("skill zero has a row distinct from headers"), FirstSkillRow != INDEX_NONE))
	{
		Retail->ClickRow(0x100003F7, FirstSkillRow, FIntPoint::ZeroValue);
		TestEqual(TEXT("skill zero can be selected"), Retail->SelectedSkill, 0);
		Retail->ClickRow(0x100003F7, Retail->SkillRows.IndexOfByKey(INDEX_NONE), FIntPoint::ZeroValue);
		TestEqual(TEXT("a section header does not change selection"), Retail->SelectedSkill, 0);
	}
	Retail->SetPage(1);
	FIntRect PresetRect;
	if (TestTrue(TEXT("Bow Hunter has a visible control"), Retail->Window->FindElementRect(0x100003DA, PresetRect)))
	{
		Retail->Window->MovePointer(PresetRect.Min + FIntPoint(25, 25));
		Retail->Window->PressPointer(0.0);
		const uint32 Clicked = Retail->Window->ReleasePointer();
		TestEqual(FString::Printf(TEXT("the rendered preset releases its own button (got 0x%08X)"), Clicked), Clicked, 0x100003DAu);
	}
	Retail->SetPage(5);
	Retail->Activate(0x100003C8);
	TestTrue(TEXT("empty-name Finish opens the stock message"), Retail->Question == UAcRetailCreationScreen::EQuestion::Message);
	TestTrue(TEXT("empty-name Finish submits nothing"), Submitted.IsEmpty());
	Retail->AnswerQuestion(AcCore::UiDialogOk);
	FIntRect NameRect;
	if (!TestTrue(TEXT("summary name entry has its installed rectangle"), Retail->Window->FindElementRect(0x10000402, NameRect))) { return false; }
	Retail->Surface->OnEditPressed(NameRect.Min + FIntPoint(10, 10));
	for (TCHAR Character : FString(TEXT("AldricG"))) { Retail->Surface->OnEditCharacter(Character); }
	TestEqual(TEXT("G is a character while editing the name"), Domain->NativeCreationName.GetValue(), FString(TEXT("AldricG")));
	Host->SetContent(SNullWidget::NullWidget);
	UAcPreWorldScreen* Remastered = MakeScreen(*this, Viewport);
	if (!Remastered) { return false; }
	ON_SCOPE_EXIT { Remastered->RemoveFromParent(); };
	Remastered->SetPreWorldDomain(Domain);
	TestEqual(TEXT("Remastered restores the shared page"), Remastered->CreationPage, 5);
	TestEqual(TEXT("Remastered restores the unsent name"), Remastered->DraftName, FString(TEXT("AldricG")));
	Remastered->SetCreationPage(2);
	Remastered->HandleNameChanged(FText::GetEmpty());
	Remastered->RemoveFromParent();
	UAcRetailCreationScreen* Returned = CreateWidget<UAcRetailCreationScreen>(Viewport.World, UAcRetailCreationScreen::StaticClass());
	if (!TestTrue(TEXT("the hosted creator can return"), Returned && Returned->Prepare(*Domain))) { return false; }
	ON_SCOPE_EXIT { Returned->RemoveFromParent(); };
	TestEqual(TEXT("page survives the return"), Domain->NativeCreationPage, 2);
	TestTrue(TEXT("an explicitly cleared name is not replaced by an echo"), Returned->Name().IsEmpty());
	Returned->SetPage(5);
	Returned->bEditingName = true;
	for (TCHAR Character : FString(TEXT("Brenna"))) { Returned->Surface->OnEditCharacter(Character); }
	Returned->Activate(0x100003C8);
	Returned->Activate(0x100003C8);
	TestEqual(TEXT("two Finish presses submit once"), Submitted, TArray<uint32>{AC_PREWORLD_OPERATION_SUBMIT_CREATE});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailCreationChoiceTest,
	"Mattekar.UI.PreWorld.RetailCreatorCatalogChoices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailCreationChoiceTest::RunTest(const FString&)
{
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	AcPreWorldScreenTests::OpenCreation(*Domain->GetModel());
	FAcPreWorldCreationCatalogState Catalog = Domain->GetModel()->GetCreationCatalog();
	Catalog.Options.Add(AcPreWorldScreenTests::MakeOption(AC_PREWORLD_CREATION_OPTION_TEMPLATE,
		1u, 1u, 0u, TEXT("Soldier")));
	const FAcPreWorldCreationStateState& State = Domain->GetModel()->GetCreationState();
	FAcPreWorldCreationDraft Draft;
	TestTrue(TEXT("a preset radio may pick an offered identity choice"),
		Draft.Choose(Catalog, State, EAcPreWorldCreationField::Template, 1) == EAcPreWorldDraftEdit::Applied);
	TestEqual(TEXT("the offered preset is immediately presented"), Draft.Present(State.Echo).template_index, 1);
	TestTrue(TEXT("an unoffered preset is refused"),
		Draft.Choose(Catalog, State, EAcPreWorldCreationField::Template, 999) == EAcPreWorldDraftEdit::Unchanged);
	return true;
}

#endif
