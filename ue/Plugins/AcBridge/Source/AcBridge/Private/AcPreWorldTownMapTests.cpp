#include "AcPreWorldTownMarker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMapAtlas.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcTestScratch.h"
#include "AcUiSlateTestHost.h"
#include "MattekarMapSubsystem.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Components/EditableTextBox.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// #10180: a start town stands on the creator's map where the in-game Map has it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownPlaceTest, "Mattekar.UI.PreWorld.TownsStandWhereTheMapHasThem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTownPlaceTest::RunTest(const FString&)
{
	const FString Scratch = FPaths::Combine(AcTestScratch::Dir(), TEXT("TownPlace"), FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Scratch, false, true); };
	UMattekarMapSubsystem* Map = NewObject<UMattekarMapSubsystem>(NewObject<UGameInstance>(GEngine));
	FAcUiModelTestAccess::PrepareMapSubsystem(*Map, Scratch);
	FString Error;
	if (!TestTrue(TEXT("the shipped catalog loads"), FAcUiModelTestAccess::LoadMapCanonicalPois(*Map, Error)))
	{
		return false;
	}
	FVector2D Holtburg = FVector2D::ZeroVector;
	FVector2D Yaraq = FVector2D::ZeroVector;
	FVector2D Sanamar = FVector2D::ZeroVector;
	TestTrue(TEXT("Holtburg"), Map->FindTownPlace(TEXT("Holtburg"), Holtburg));
	TestTrue(TEXT("Yaraq"), Map->FindTownPlace(TEXT("Yaraq"), Yaraq));
	TestTrue(TEXT("an outpost too"), Map->FindTownPlace(TEXT("Sanamar"), Sanamar));
	TestTrue(TEXT("Holtburg north-east of Yaraq"), Holtburg.X > Yaraq.X && Holtburg.Y > Yaraq.Y);
	TestTrue(TEXT("Sanamar in the north-west"), Sanamar.X < 0.25 && Sanamar.Y > 0.75);
	TestFalse(TEXT("no town of no such name"), Map->FindTownPlace(TEXT("Nowhere"), Yaraq));
	return true;
}

// #10180: the creator's map is an old chart: the sea is bare paper, no blue in it, and the land darker than it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParchmentTest, "Mattekar.UI.PreWorld.TownMapIsAnOldChart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParchmentTest::RunTest(const FString&)
{
	// Deep sea, woods, snow, as the Map's palette has them.
	TArray<FColor> Land = {FColor(42, 90, 131), FColor(60, 92, 44), FColor(226, 230, 232)};
	AcMapAtlas::GradeTile(Land, 1);
	AcMapAtlas::GradeParchment(Land);
	const auto Light = [](const FColor& Colour) { return FLinearColor(Colour).GetLuminance(); };
	for (const FColor& Colour : Land)
	{
		TestTrue(TEXT("browned"), Colour.R > Colour.B + 20);
	}
	TestTrue(TEXT("the woods stand dark on the sea"), Light(Land[1]) < Light(Land[0]) * 0.7f);
	TestTrue(TEXT("the snow pale on it"), Light(Land[2]) > Light(Land[0]) * 1.2f);
	return true;
}

// #10180: the last step's name field. What asks for a name is quieter than a name, and the first letter moves nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreateNameFieldTest, "Mattekar.UI.PreWorld.NameFieldAsksQuietly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreateNameFieldTest::RunTest(const FString&)
{
	using namespace AcPreWorldScreenTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the name field is skipped"));
		return true;
	}
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	Screen->SetPreWorldDomain(Domain);
	OpenCreation(*Domain->GetModel());
	const auto Settle = [&]
	{
		FAcPreWorldScreenTestAccess::Tick(*Screen);
		Host.Prepass();
		FAcPreWorldScreenTestAccess::Tick(*Screen);
		Host.Prepass();
	};
	Settle();
	Click(*Screen, PageButtons[5]);
	UEditableTextBox* const Name = Find<UEditableTextBox>(*Screen, TEXT("CreationName"));
	const UWidget* const Frame = Find<UWidget>(*Screen, TEXT("PreWorldCreateNameBox"));
	if (!TestNotNull(TEXT("the name"), Name) || !TestNotNull(TEXT("its frame"), Frame))
	{
		return false;
	}
	const auto Type = [&](const TCHAR* Text)
	{
		Name->SetText(FText::FromString(Text));
		Name->OnTextChanged.Broadcast(Name->GetText());
		Settle();
	};
	Type(TEXT(""));
	const float Asking = Name->WidgetStyle.TextStyle.Font.Size;
	const double AskingHeight = Frame->GetDesiredSize().Y;
	TestFalse(TEXT("it asks"), Name->GetHintText().IsEmpty());
	TestTrue(TEXT("on a ground under the pointer"),
		Name->WidgetStyle.BackgroundImageHovered.DrawAs != ESlateBrushDrawType::NoDrawType);
	Type(TEXT("Aldric"));
	TestTrue(TEXT("more quietly than a name shows"), Asking < Name->WidgetStyle.TextStyle.Font.Size);
	for (const FSlateBrush* Ground : {&Name->WidgetStyle.BackgroundImageNormal, &Name->WidgetStyle.BackgroundImageHovered,
		&Name->WidgetStyle.BackgroundImageFocused})
	{
		TestTrue(TEXT("a name stands on no ground"), Ground->DrawAs == ESlateBrushDrawType::NoDrawType);
	}
	TestEqual(TEXT("in the room a name takes"), AskingHeight, Frame->GetDesiredSize().Y, 1.0);
	return true;
}

// #10180: the keyboard's move off the map is not undone by the marker it was on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownMarkerMemoryTest, "Mattekar.UI.PreWorld.KeyboardLeavesTheTownMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTownMarkerMemoryTest::RunTest(const FString&)
{
	using namespace AcPreWorldScreenTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the creator's keys are skipped"));
		return true;
	}
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	Screen->SetPreWorldDomain(Domain);
	OpenCreation(*Domain->GetModel());
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	Click(*Screen, PageButtons[4]);
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	Host.Prepass();
	UWidget* const Tab = Find<UWidget>(*Screen, PageButtons[4]);
	if (!TestNotNull(TEXT("the step's tab"), Tab))
	{
		return false;
	}
	Tab->SetKeyboardFocus();
	FAcPreWorldScreenTestAccess::RememberTownMarker(*Screen, 0);
	FAcUiSlateTestHost::PressKey(EKeys::Tab);
	TestEqual(TEXT("Tab gives up the marker"), FAcPreWorldScreenTestAccess::GetRememberedTownMarker(*Screen), INDEX_NONE);
	return true;
}

#endif
