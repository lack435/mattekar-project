#include "AcAppearanceEditor.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcAppearanceEditorRows.h"
#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldScreenTestFixture.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"

#include "Blueprint/WidgetTree.h"
#include "Components/VerticalBox.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

// #2903: the appearance editor on its own, as an in-world host (the barber) drives it: no pre-world screen, its
// rows built into a panel of a bare widget tree from the creator's catalog fixture and the art's colours. The face
// and hair set builds exactly those rows, in the editor's order, with no clothing; a step, a swatch and a stop each
// reach the host's delegate with what they pick.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAppearanceEditorFaceAndHairTest,
	"Mattekar.UI.AppearanceEditor.FaceAndHair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAppearanceEditorFaceAndHairTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	OpenAppearance(Model);
	const FAcPreWorldCreationCatalogState& Catalog = Model.GetCreationCatalog();
	const AcPreWorldCreationProposal& Proposal = Model.GetCreationState().Echo;
	const TSharedPtr<const FAcPreWorldArtAppearance> Appearance = MakeAppearance();

	TStrongObjectPtr<UWidgetTree> Tree(NewObject<UWidgetTree>(GetTransientPackage()));
	UVerticalBox* Panel = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("BarberRows"));
	Tree->RootWidget = Panel;
	TStrongObjectPtr<UAcAppearanceEditor> Editor(NewObject<UAcAppearanceEditor>(GetTransientPackage()));
	Editor->Initialize(*Tree, *Panel);
	TArray<TTuple<EAcPreWorldCreationField, int32, int32>> Steps;
	TArray<TPair<EAcPreWorldCreationField, int32>> Choices;
	TArray<TPair<EAcPreWorldCreationField, float>> Shades;
	Editor->OnStepRequested().BindLambda([&Steps](EAcPreWorldCreationField Field, int32 Index, int32 Direction)
	{
		Steps.Emplace(Field, Index, Direction);
	});
	Editor->OnChooseRequested().BindLambda([&Choices](EAcPreWorldCreationField Field, int32 Value)
	{
		Choices.Emplace(Field, Value);
	});
	Editor->OnShadeRequested().BindLambda([&Shades](EAcPreWorldCreationField Field, float Shade)
	{
		Shades.Emplace(Field, Shade);
	});
	// Only the increase arrows have anywhere to go here.
	Editor->ShowAppearance(Catalog, Proposal, Appearance.Get(), AcAppearanceEditorRows::FaceAndHairFields,
		[](EAcPreWorldCreationField Field, int32 Direction)
		{
			(void)Field;
			return Direction > 0;
		});
	// The kit stepper builds its arrows with its Slate, as a shown window does.
	Panel->TakeWidget();

	TArray<FString> Rows;
	TArray<FString> Children;
	for (const UWidget* Child : Panel->GetAllChildren())
	{
		Children.Add(Child->GetName());
		if (Child->GetName().EndsWith(TEXT("Row")))
		{
			Rows.Add(Child->GetName());
		}
	}
	const FString Joined = FString::Join(Children, TEXT(","));
	TestEqual(TEXT("the face and hair rows, in the editor's order"), FString::Join(Rows, TEXT(",")),
		FString(TEXT("CreationEyesRow,CreationEyeColorRow,CreationNoseRow,CreationMouthRow,CreationSkinShadeRow,")
			TEXT("CreationHairStyleRow,CreationHairColorRow,CreationHairShadeRow")));
	TestTrue(FString::Printf(TEXT("each picker under its row (%s)"), *Joined), Joined.Contains(TEXT(
		"CreationEyeColorRow,CreationEyeColorSwatches,")) && Joined.Contains(TEXT(
		"CreationSkinShadeRow,CreationSkinShadeStops,")) && Joined.Contains(TEXT(
		"CreationHairColorRow,CreationHairColorSwatches,CreationHairShadeRow,CreationHairShadeStops")));
	TestFalse(TEXT("no clothing at all"), Joined.Contains(TEXT("Headgear")) || Joined.Contains(TEXT("Shirt")) ||
		Joined.Contains(TEXT("Trousers")) || Joined.Contains(TEXT("Footwear")));
	TestEqual(TEXT("eight steppers"), Editor->GetShownSteppers().Num(), 8);

	UAcUiStepper* Eyes = Cast<UAcUiStepper>(Tree->FindWidget(TEXT("CreationEyes")));
	if (!TestTrue(TEXT("the eyes stepper has its arrows"), Eyes && Eyes->GetDecreaseButton() && Eyes->GetIncreaseButton()))
	{
		return false;
	}
	TestEqual(TEXT("an unnamed choice reads its place"), Eyes->GetChoiceText().ToString(), FString(TEXT("3 of 4")));
	TestTrue(TEXT("the host's arrows: decrease off, increase on"),
		!Eyes->GetDecreaseButton()->GetIsEnabled() && Eyes->GetIncreaseButton()->GetIsEnabled());
	Eyes->GetIncreaseButton()->OnClicked.Broadcast();
	TestTrue(TEXT("a step reaches the host with its field and direction"), Steps.Num() == 1 &&
		Steps[0].Get<0>() == EAcPreWorldCreationField::Eyes && Steps[0].Get<1>() == 0 && Steps[0].Get<2>() == 1);

	if (UAcUiButton* Hair2 = Cast<UAcUiButton>(Tree->FindWidget(TEXT("CreationHairColorSwatch2"))))
	{
		Hair2->OnClicked.Broadcast();
	}
	TestTrue(TEXT("a swatch reaches the host with its value"), Choices.Num() == 1 &&
		Choices[0].Key == EAcPreWorldCreationField::HairColor && Choices[0].Value == 2);
	if (UAcUiButton* Stop12 = Cast<UAcUiButton>(Tree->FindWidget(TEXT("CreationHairShadeStop12"))))
	{
		Stop12->OnClicked.Broadcast();
	}
	TestTrue(TEXT("a stop reaches the host with its palette's shade"), Shades.Num() == 1 &&
		Shades[0].Key == EAcPreWorldCreationField::HairShade &&
		AcPreWorldCreationAppearance::ShadeStop(Shades[0].Value, 13) == 12);
	TestTrue(TEXT("nothing went to the draft: the editor holds no authority"),
		Domain->GetPresentedCreation().hair_color_index == 1 && Domain->GetPresentedCreation().eyes_index == 2);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
