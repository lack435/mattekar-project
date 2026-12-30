#include "AcMapWindow.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMapDomain.h"
#include "AcMapInteraction.h"
#include "AcMapMarker.h"
#include "AcMapModel.h"
#include "AcMapSurface.h"
#include "AcTooltipWidget.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarMapSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "Engine/UserInterfaceSettings.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Layout/Geometry.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include "AcHudLayoutTestViewport.h"
#include "AcMapCoordinates.h"
#include "AcMapLabels.h"
#include "AcMapWindowTestHelpers.h"
#include "AcUiModelTestAccess.h"
#include "AcUiSettleTestHelpers.h"

// ADR 0046 P3-25, the Map on the kit: the frame's title and close, the zoom and follow icon controls
// with their accessible words, the right-click menu and the marker dialog (#4956: its dropdowns showing labels
// over the stored keys, Remove asking first, Escape answering before the Map closes), the keyboard policy,
// kit conformance and clean words. The Map runs on a subsystem the test prepares (never Initialized:
// that would load the real account's markers) whose marker store writes a scratch file, presented on a
// game viewport overlay the test owns, and closed through the Map domain's real Close hook.

namespace AcMapWindowTests
{
	/**
	 * Add two markers a tenth apart, zoom out until they draw as one group, let go of the pin and hover
	 * the group: the Map's details line then (empty, with a test error, when no group formed).
	 */
	FString HoverMarkerCluster(FAutomationTestBase& Test, FOpenMap& Open)
	{
		Open.AddMarker(TEXT("Camp"), TEXT("pin"), TEXT("gold"), 40.0);
		Open.AddMarker(TEXT("Mine"), TEXT("pin"), TEXT("gold"), 40.1);
		Open.Model().SetZoomLevel(AcMapInteraction::MaximumZoomLevel);
		FAcUiModelTestAccess::ClearMapPin(*Open.Map);
		TArray<FMattekarMapPoiFeature> Features;
		Open.Map->QueryPoiFeatures(Open.Model().GetZoomLevel(), FBox2D(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0)),
			Features);
		const FMattekarMapPoiFeature* Group = Features.FindByPredicate(
			[](const FMattekarMapPoiFeature& Feature) { return Feature.Count > 1; });
		if (!Test.TestNotNull(TEXT("the two markers draw as one group"), Group))
		{
			return FString();
		}
		Open.Map->SetHoveredPoi(Group->Id);
		return Open.Map->GetPoiDetails();
	}

	/** A custom locations document (schema 1) holding Records, each a JSON object. */
	FString UserPoiDocument(const TArray<FString>& Records)
	{
		return FString::Printf(TEXT("{\"schema\": 1, \"records\": [%s]}"), *FString::Join(Records, TEXT(", ")));
	}

	/** One custom location at EastWest, 20.0S. */
	FString UserPoi(const TCHAR* Id, const TCHAR* Category, const TCHAR* Name, const TCHAR* Icon, double EastWest)
	{
		return FString::Printf(TEXT("{\"id\": \"%s\", \"category\": \"%s\", \"name\": \"%s\", \"icon\": \"%s\", ")
			TEXT("\"east_west\": %.1f, \"north_south\": -20.0}"), Id, Category, Name, Icon, EastWest);
	}

	/** Point the Map's custom locations at a file in Open's scratch directory (never the account's): its path. */
	FString UseScratchUserPois(const FOpenMap& Open)
	{
		const FString Path = FPaths::Combine(Open.ScratchDir, TEXT("user_pois.json"));
		FAcUiModelTestAccess::SetMapUserPoiPath(*Open.Map, Path);
		return Path;
	}

	/** The names the Map draws at its closest level (one location each) while the search reads Search, sorted. */
	FString NamesFoundBy(const FOpenMap& Open, const TCHAR* Search)
	{
		Open.Map->SetPoiSearchText(Search);
		TArray<FMattekarMapPoiFeature> Features;
		Open.Map->QueryPoiFeatures(0, FBox2D(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0)), Features);
		TArray<FString> Names;
		for (const FMattekarMapPoiFeature& Feature : Features)
		{
			Names.Add(Feature.Name);
		}
		Names.Sort();
		return FString::Join(Names, TEXT(", "));
	}

	/** A marker with a note, not selected (creating selects it; this lets go). */
	FString AddNotedMarker(FOpenMap& Open, const TCHAR* Name, const FString& Note, double EastWest)
	{
		FString Id;
		FString Diagnostic;
		Open.Map->CreatePersonalMarkerAtCoordinates(EastWest, -34.5, Name, Note, TEXT("pin"), TEXT("gold"), Id,
			Diagnostic);
		Open.Map->ClearPoiSelection();
		Open.Map->SetHoveredPoi(FString());
		return Id;
	}

	/** Select the marker Id as a click on it does (the Map flies to it and pins it). */
	void SelectMarker(FOpenMap& Open, const FString& Id)
	{
		FAcMapMarkerRecord Record;
		Open.Map->GetPersonalMarker(Id, Record);
		FMattekarMapPoiFeature Feature;
		Feature.Id = Id;
		Feature.Count = 1;
		Feature.Origin = EAcMapPoiOrigin::Personal;
		Feature.Normalized = Record.Normalized;
		Open.Map->ActivatePoiFeature(Feature);
	}

	/** One Escape through the window steps: the label of the step that consumed it. */
	FString PressEscape(UAcUiWindowManager& WindowManager)
	{
		FAcUiEscapeInputs Inputs;
		WindowManager.DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager.DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		for (const FAcUiEscapeStep& Step : Steps)
		{
			UObject* Consumer = nullptr;
			if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu || WindowManager.RunEscapeWindowStep(Step, Consumer))
			{
				return AcUiEscape::DescribeStep(Step);
			}
		}
		return FString();
	}
}

// #4956: a marker's right-click menu offers Remove, which asks first in the marker dialog, naming the marker; the first
// Escape answers it no and the Map stays, the next closes the Map; Remove deletes; the Map closing answers it no.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapWindowRemoveConfirmTest,
	"Mattekar.UI.Map.MarkerRemoveAsksFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapWindowRemoveConfirmTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcUiConfirmation* Prompt = Open.Find<UAcUiConfirmation>(TEXT("MapMarkerPrompt"));
	if (!TestTrue(TEXT("the marker menu and dialog are built"), Prompt != nullptr && Open.Menu() != nullptr))
	{
		return false;
	}
	const FString Id = Open.AddMarker(TEXT("Home"));
	Open.RightClickMarker(Id);
	if (!TestTrue(TEXT("a marker's menu offers Remove"), Open.ChooseMenuEntry(TEXT("RemoveMarker"))))
	{
		return false;
	}
	TestTrue(TEXT("Remove asks first, naming the marker"), Open.Window->IsMarkerDialogOpen() && Prompt->IsPending() &&
		Prompt->GetQuestion().ToString() == TEXT("Remove Home? This can't be undone.") && Prompt->GetPayload().Text == Id);
	TestTrue(TEXT("tooling reaches its answer"), Open.Find<UWidget>(TEXT("MapMarkerPrompt/Confirm")) ==
		Prompt->GetConfirmButton());

	const FString First = PressEscape(*Open.WindowManager);
	TestTrue(FString::Printf(TEXT("the first Escape answers the question (%s)"), *First),
		First == TEXT("Map (dismiss)") || First == TEXT("Map (confirmation)"));
	TestTrue(TEXT("no: the dialog closes, the marker stays and the Map stays open"), !Prompt->IsPending() &&
		!Open.Window->IsMarkerDialogOpen() && Open.HasMarker(Id) && Open.Map->IsMapOpen());
	TestEqual(TEXT("the next Escape closes the Map"), PressEscape(*Open.WindowManager), FString(TEXT("Map (close)")));
	TestFalse(TEXT("through its Close hook"), Open.Map->IsMapOpen());

	// Reopened: Remove deletes it.
	if (!Open.Reopen(*this))
	{
		return false;
	}
	Prompt = Open.Find<UAcUiConfirmation>(TEXT("MapMarkerPrompt"));
	Open.RightClickMarker(Id);
	Open.ChooseMenuEntry(TEXT("RemoveMarker"));
	TestTrue(TEXT("the reopened Map asks again"), Prompt->IsPending());
	// A refused delete keeps the question up, saying why, and the marker stays.
	FAcUiModelTestAccess::SetMapMarkerStoreWritable(*Open.Map, false);
	Prompt->GetConfirmButton()->OnClicked.Broadcast();
	TestTrue(TEXT("a refused delete keeps the question"), Open.HasMarker(Id) && Prompt->IsPending() &&
		Open.Window->IsMarkerDialogOpen() && Prompt->GetPayload().Text == Id);
	TestEqual(TEXT("and says why"), Open.Window->GetWindowFrame()->GetStatus().ToString(),
		FString(TEXT("Couldn't delete the marker.")));
	FAcUiModelTestAccess::SetMapMarkerStoreWritable(*Open.Map, true);
	Prompt->GetConfirmButton()->OnClicked.Broadcast();
	TestFalse(TEXT("Remove deletes the marker"), Open.HasMarker(Id));
	TestFalse(TEXT("and closes the dialog"), Open.Window->IsMarkerDialogOpen());
	TestEqual(TEXT("the status line says so"), Open.Window->GetWindowFrame()->GetStatus().ToString(),
		FString(TEXT("Marker deleted.")));

	// Closing the Map while it asks answers no, and the keyboard is the game's again.
	const FString Other = Open.AddMarker(TEXT("Camp"));
	Open.RightClickMarker(Other);
	Open.ChooseMenuEntry(TEXT("RemoveMarker"));
	TestTrue(TEXT("asking about the new marker"), Prompt->IsPending());
	Open.Window->GetWindowFrame()->GetCloseButton()->OnClicked.Broadcast();
	TestFalse(TEXT("the frame's close closes the Map"), Open.Map->IsMapOpen());
	TestTrue(TEXT("the question went unanswered and the marker stays"), !Prompt->IsPending() && Open.HasMarker(Other) &&
		!Open.Window->IsMarkerDialogOpen());
	TestTrue(TEXT("no confirmation keeps or waits for the keyboard"),
		Open.WindowManager->GetKeyboardClaimOwner() == nullptr &&
		Open.WindowManager->GetKeyboardClaimRequestScope(Open.Window) == nullptr);
	return true;
}

// #4956: "Add Marker Here" opens the marker dialog (a gold pin at first, its dropdowns labelled over the stored keys);
// nothing is stored until Save, which adds the marker on the spot in one write; the next starts in the style last
// added; Cancel and Escape add nothing; a blank name is "Marker" and Enter saves. Edit shows a marker's own values and
// stores a change in one write (none when nothing changed); a refused write keeps the dialog, saying why; the marker
// going, or the Map closing, closes it with nothing stored.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapWindowMarkerDialogTest,
	"Mattekar.UI.Map.MarkerDialog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapWindowMarkerDialogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcUiDropdown* Icon = Open.Find<UAcUiDropdown>(TEXT("MapMarkerIcon"));
	UAcUiDropdown* Color = Open.Find<UAcUiDropdown>(TEXT("MapMarkerColor"));
	UAcUiTextField* Name = Open.Find<UAcUiTextField>(TEXT("MapMarkerName"));
	UAcUiTextField* Note = Open.Find<UAcUiTextField>(TEXT("MapMarkerNote"));
	UTextBlock* Title = Open.Find<UTextBlock>(TEXT("MapMarkerDialogTitle"));
	if (!TestTrue(TEXT("the dialog is built"), Icon && Color && Name && Note && Title))
	{
		return false;
	}
	const auto Labels = [](const UAcUiDropdown& Dropdown)
	{
		TArray<FString> Out;
		for (const FAcUiDropdownOption& Option : Dropdown.GetDropdownOptions())
		{
			Out.Add(FString::Printf(TEXT("%s=%s"), *Option.Key.ToString(), *Option.Label.ToString()));
		}
		return FString::Join(Out, TEXT(","));
	};
	TestEqual(TEXT("the icons, as the marker file names them"), Labels(*Icon),
		FString(TEXT("pin=Pin,star=Star,waypoint=Waypoint")));
	TestEqual(TEXT("the colours"), Labels(*Color),
		FString(TEXT("gold=Gold,blue=Blue,green=Green,violet=Violet,red=Red,white=White")));
	// How many times markers.json was written since the last look.
	int32 Seen = FAcUiModelTestAccess::MapMarkerPublishes();
	const auto Writes = [&Seen]()
	{
		const int32 Now = FAcUiModelTestAccess::MapMarkerPublishes();
		const int32 Count = Now - Seen;
		Seen = Now;
		return Count;
	};
	const auto Stored = [&Open](const FString& Id)
	{
		FAcMapMarkerRecord Record;
		Open.Map->GetPersonalMarker(Id, Record);
		return Record;
	};
	const auto Status = [&Open]() { return Open.Window->GetWindowFrame()->GetStatus().ToString(); };

	// Add on a spot.
	Open.RightClickSpot(12.5, -34.5);
	if (!TestTrue(TEXT("an empty spot's menu offers Add marker here"), Open.ChooseMenuEntry(TEXT("AddHere"))))
	{
		return false;
	}
	TestTrue(TEXT("the dialog opens to add a marker"), Open.Window->IsMarkerDialogOpen() &&
		Title->GetText().ToString() == TEXT("Add Marker"));
	TestEqual(TEXT("a new marker starts as a gold pin"), Icon->GetSelectedOption() + Color->GetSelectedOption(),
		FString(TEXT("PinGold")));
	TestTrue(TEXT("with no name"), Name->GetText().IsEmpty());
	Icon->SelectKey(TEXT("star"));
	Color->SelectKey(TEXT("violet"));
	Name->SetText(FText::FromString(TEXT("Shrine")));
	Note->SetText(FText::FromString(TEXT("Bring a torch.")));
	TestTrue(TEXT("nothing is stored before Save"), Writes() == 0 && Open.Map->GetPersonalMarkerCount() == 0);
	Open.Click(TEXT("MapMarkerSave"));
	FAcMapMarkerRecord Shrine;
	if (!TestTrue(TEXT("Save adds the marker on the spot, selected"), Open.Map->GetPersonalMarkerCount() == 1 &&
		Open.Map->GetEditedPersonalMarker(Shrine) && FMath::IsNearlyEqual(Shrine.EastWest, 12.5, 0.05) &&
		FMath::IsNearlyEqual(Shrine.NorthSouth, -34.5, 0.05)))
	{
		return false;
	}
	TestEqual(TEXT("as chosen"), Shrine.Name + TEXT("|") + Shrine.Note + TEXT("|") + Shrine.IconKey + TEXT("/") +
		Shrine.ColorKey, FString(TEXT("Shrine|Bring a torch.|star/violet")));
	TestEqual(TEXT("in one write"), Writes(), 1);
	TestFalse(TEXT("and the dialog closes"), Open.Window->IsMarkerDialogOpen());
	TestEqual(TEXT("saying so"), Status(), FString(TEXT("Marker added.")));

	// The next starts in the style last added; Cancel and Escape add nothing; a blank name with Enter is "Marker".
	Open.RightClickSpot(20.0, -34.5);
	Open.ChooseMenuEntry(TEXT("AddHere"));
	TestEqual(TEXT("the next starts as the last one added"), Icon->GetSelectedKey().ToString() + TEXT("/") +
		Color->GetSelectedKey().ToString(), FString(TEXT("star/violet")));
	TestTrue(TEXT("with no name again"), Name->GetText().IsEmpty());
	Open.Click(TEXT("MapMarkerCancel"));
	TestTrue(TEXT("Cancel closes it, adding nothing"), !Open.Window->IsMarkerDialogOpen() &&
		Open.Map->GetPersonalMarkerCount() == 1);
	Open.RightClickSpot(20.0, -34.5);
	Open.ChooseMenuEntry(TEXT("AddHere"));
	TestEqual(TEXT("Escape cancels the dialog"), PressEscape(*Open.WindowManager), FString(TEXT("Map (dismiss)")));
	TestTrue(TEXT("adding nothing, the Map still open"), !Open.Window->IsMarkerDialogOpen() &&
		Open.Map->GetPersonalMarkerCount() == 1 && Open.Map->IsMapOpen());
	Open.RightClickSpot(20.0, -34.5);
	Open.ChooseMenuEntry(TEXT("AddHere"));
	Name->OnTextCommitted.Broadcast(Name->GetText(), ETextCommit::OnEnter);
	FAcMapMarkerRecord Unnamed;
	TestTrue(TEXT("Enter saves, and a blank name is Marker"), Open.Map->GetPersonalMarkerCount() == 2 &&
		Open.Map->GetEditedPersonalMarker(Unnamed) && Unnamed.Name == TEXT("Marker") && !Open.Window->IsMarkerDialogOpen());

	// Edit shows the marker's values, and stores a change only on Save.
	Writes();
	Open.RightClickMarker(Shrine.Id);
	if (!TestTrue(TEXT("a marker's menu offers Edit"), Open.ChooseMenuEntry(TEXT("EditMarker"))))
	{
		return false;
	}
	TestTrue(TEXT("the dialog shows the marker"), Title->GetText().ToString() == TEXT("Edit Marker") &&
		Name->GetText().ToString() == TEXT("Shrine") && Note->GetText().ToString() == TEXT("Bring a torch.") &&
		Icon->GetSelectedKey() == TEXT("star") && Color->GetSelectedKey() == TEXT("violet"));
	Color->SelectKey(TEXT("green"));
	Name->SetText(FText::FromString(TEXT("Old shrine")));
	TestTrue(TEXT("nothing is stored before Save"), Writes() == 0 && Stored(Shrine.Id).Name == TEXT("Shrine"));
	Open.Click(TEXT("MapMarkerSave"));
	TestEqual(TEXT("Save stores the change"), Stored(Shrine.Id).Name + TEXT("/") + Stored(Shrine.Id).ColorKey,
		FString(TEXT("Old shrine/green")));
	TestEqual(TEXT("in one write"), Writes(), 1);
	TestTrue(TEXT("and closes, saying so"), !Open.Window->IsMarkerDialogOpen() && Status() == TEXT("Marker saved."));
	Open.RightClickMarker(Shrine.Id);
	Open.ChooseMenuEntry(TEXT("EditMarker"));
	Open.Click(TEXT("MapMarkerSave"));
	TestTrue(TEXT("a Save with nothing changed writes nothing and closes"), Writes() == 0 &&
		!Open.Window->IsMarkerDialogOpen());

	// A refused write keeps the dialog, saying why.
	FAcUiModelTestAccess::SetMapMarkerStoreWritable(*Open.Map, false);
	Open.RightClickMarker(Shrine.Id);
	Open.ChooseMenuEntry(TEXT("EditMarker"));
	Color->SelectKey(TEXT("red"));
	Open.Click(TEXT("MapMarkerSave"));
	TestTrue(TEXT("a refused write keeps the dialog"), Open.Window->IsMarkerDialogOpen());
	TestTrue(TEXT("and says so in the warning tone"), Status() == TEXT("Couldn't save the marker.") &&
		Open.Window->GetWindowFrame()->GetStatusTone() == EAcUiTone::Warning);
	TestEqual(TEXT("the marker keeps its colour"), Stored(Shrine.Id).ColorKey, FString(TEXT("green")));
	FAcUiModelTestAccess::SetMapMarkerStoreWritable(*Open.Map, true);

	// The marker going while it is edited closes the dialog; the Map closing closes it, storing nothing.
	FString Diagnostic;
	Open.Map->DeletePersonalMarker(Shrine.Id, Diagnostic);
	TestFalse(TEXT("the marker going closes its dialog"), Open.Window->IsMarkerDialogOpen());
	const int32 Count = Open.Map->GetPersonalMarkerCount();
	Open.RightClickSpot(25.0, -34.5);
	Open.ChooseMenuEntry(TEXT("AddHere"));
	Name->SetText(FText::FromString(TEXT("Unsaved")));
	Open.Map->CloseMap();
	TestTrue(TEXT("closing the Map closes the dialog, adding nothing"), !Open.Window->IsMarkerDialogOpen() &&
		Open.Map->GetPersonalMarkerCount() == Count);
	return true;
}

// ADR 0046 section 6: the Map takes no keyboard focus, nor do its buttons, check boxes, dropdowns, the
// frame's chrome or the map surface, whose press leaves the keyboard where Slate puts it (the game
// viewport under the pointer) instead of claiming it (P3-26); its text fields do.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapWindowNotFocusableTest,
	"Mattekar.UI.Map.NotFocusable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapWindowNotFocusableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	TestFalse(TEXT("the window is not focusable"), Open.Window->IsFocusable());
	int32 Controls = 0;
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Open.Window->WidgetTree,
		[this, &Controls](UWidget& Widget, const FString& Name)
		{
			if (Widget.IsA<UButton>() || Widget.IsA<UCheckBox>() || Widget.IsA<UComboBoxString>())
			{
				++Controls;
				TestFalse(FString::Printf(TEXT("%s takes no keyboard focus"), *Name),
					Widget.TakeWidget()->SupportsKeyboardFocus());
			}
		});
	TestTrue(FString::Printf(TEXT("the walk reached the controls (%d)"), Controls), Controls >= 16);
	for (const TCHAR* Name : {TEXT("MapPoiSearch"), TEXT("MapMarkerName"), TEXT("MapMarkerNote")})
	{
		UEditableTextBox* Field = Open.Find<UEditableTextBox>(Name);
		TestTrue(FString::Printf(TEXT("%s takes the keyboard"), Name),
			Field != nullptr && Field->TakeWidget()->SupportsKeyboardFocus());
	}
	UAcMapSurface* Surface = Open.Find<UAcMapSurface>(TEXT("MapSurface"));
	if (!TestNotNull(TEXT("the map surface is in the tree"), Surface))
	{
		return false;
	}
	const TSharedRef<SWidget> SurfaceWidget = Surface->TakeWidget();
	TestFalse(TEXT("the map surface takes no keyboard focus"), SurfaceWidget->SupportsKeyboardFocus());
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(640.0, 480.0), FSlateLayoutTransform());
	const FVector2D Centre = Geometry.LocalToAbsolute(FVector2D(320.0, 240.0));
	const FPointerEvent LeftPress(0, Centre, Centre, TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton,
		0.0f, FModifierKeysState());
	const FReply Press = SurfaceWidget->OnMouseButtonDown(Geometry, LeftPress);
	TestTrue(TEXT("a press on the map still captures the pointer for the drag"),
		Press.GetMouseCaptor().Get() == &SurfaceWidget.Get());
	TestFalse(TEXT("a press on the map does not take the keyboard"), Press.GetUserFocusRecepient().IsValid());
	Surface->ResetPointerGesture();
	return true;
}

// Regression: a map window left registered after its map closed consumed every Escape, so the System
// Menu never opened again that session. With the Map closed, each Escape opens the System Menu.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcClosedMapEscapeTest,
	"Mattekar.UI.Escape.ClosedMapDoesNotConsume",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcClosedMapEscapeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	Open.Map->CloseMap();
	TestFalse(TEXT("the map is closed"), Open.Map->IsMapOpen());
	TestEqual(TEXT("the first Escape opens the System Menu"), PressEscape(*Open.WindowManager),
		FString(TEXT("SystemMenu(opened)")));
	TestEqual(TEXT("so does the next"), PressEscape(*Open.WindowManager), FString(TEXT("SystemMenu(opened)")));
	return true;
}

// The icon controls say what they do (their tooltips are the same words): the frame's close, zoom
// (off at each limit) and Follow in each of its four states.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapWindowIconControlsTest,
	"Mattekar.UI.Map.IconControlsHaveAccessibleText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapWindowIconControlsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcUiButton* ZoomIn = Open.Find<UAcUiButton>(TEXT("MapZoomIn"));
	UAcUiButton* ZoomOut = Open.Find<UAcUiButton>(TEXT("MapZoomOut"));
	UAcUiButton* Follow = Open.Find<UAcUiButton>(TEXT("MapFollow"));
	UAcUiButton* Close = Open.Find<UAcUiButton>(TEXT("WindowClose"));
	if (!TestTrue(TEXT("the icon controls are built"), ZoomIn && ZoomOut && Follow && Close))
	{
		return false;
	}
	const auto Says = [this](const UAcUiButton& Button, const TCHAR* Words)
	{
		TestEqual(FString::Printf(TEXT("%s's words"), *Button.GetName()), Button.GetAccessibleLabel().ToString(),
			FString(Words));
		TestEqual(FString::Printf(TEXT("%s's tooltip is the same"), *Button.GetName()),
			UAcTooltipWidget::GetText(&Button).ToString(), FString(Words));
	};
	TestTrue(TEXT("zoom and follow are icon controls"), ZoomIn->GetRole() == EAcUiButtonRole::Icon &&
		ZoomOut->GetRole() == EAcUiButtonRole::Icon && Follow->GetRole() == EAcUiButtonRole::Icon);
	Says(*Close, TEXT("Close Map"));
	Says(*ZoomIn, TEXT("Zoom In"));
	Says(*ZoomOut, TEXT("Zoom Out"));
	if (UAcUiButton* Settings = Open.Find<UAcUiButton>(TEXT("MapSettings")))
	{
		TestTrue(TEXT("settings is an icon control"), Settings->GetRole() == EAcUiButtonRole::Icon);
		Says(*Settings, TEXT("Map Settings"));
	}
	else
	{
		AddError(TEXT("the settings button is built"));
	}
	if (UAcUiButton* Recall = Open.Find<UAcUiButton>(TEXT("MapRecall")))
	{
		TestTrue(TEXT("recall is an icon control"), Recall->GetRole() == EAcUiButtonRole::Icon);
		Says(*Recall, TEXT("Recall"));
	}
	else
	{
		AddError(TEXT("the recall button is built"));
	}

	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), false);
	Says(*Follow, TEXT("Your position is unavailable"));
	TestFalse(TEXT("with no position Follow is off"), Follow->GetIsEnabled());
	TestFalse(TEXT("with no position Follow is not lit"), Follow->IsToggled());
	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), false, true);
	Says(*Follow, TEXT("Your position isn't shown inside"));
	TestFalse(TEXT("inside, Follow is off"), Follow->GetIsEnabled());
	TestFalse(TEXT("inside, Follow is not lit"), Follow->IsToggled());
	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), true);
	Open.Model().SetFollowPlayer(true);
	Says(*Follow, TEXT("Following Your Position"));
	TestTrue(TEXT("with a position Follow is on"), Follow->GetIsEnabled());
	TestTrue(TEXT("while the map follows, Follow is lit"), Follow->IsToggled());
	Open.Model().SetFollowPlayer(false);
	Says(*Follow, TEXT("Follow Your Position"));
	TestFalse(TEXT("once the map stops following, Follow is not lit"), Follow->IsToggled());

	Open.Model().SetZoomLevel(AcMapInteraction::MinimumZoomLevel);
	TestTrue(TEXT("fully zoomed in, only zoom out is on"), !ZoomIn->GetIsEnabled() && ZoomOut->GetIsEnabled());
	Open.Model().SetZoomLevel(AcMapInteraction::MaximumZoomLevel);
	TestTrue(TEXT("fully zoomed out, only zoom in is on"), ZoomIn->GetIsEnabled() && !ZoomOut->GetIsEnabled());
	ZoomIn->OnClicked.Broadcast();
	TestEqual(TEXT("zoom in steps one level in"), Open.Model().GetZoomLevel(), AcMapInteraction::MaximumZoomLevel - 1);
	return true;
}

// The Map conforms loading, ready, with a marker selected and while Delete asks; the walk reaches its
// title-row controls, search, filters, marker editor, footer actions, the question's answer and the close.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceMapTest,
	"Mattekar.UI.Kit.Conformance.Map",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceMapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	TSet<FString> Walked;
	const auto Report = [this, &Open, &Walked](const TCHAR* When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Open.Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Map %s: %s"), When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: the Map has no conformance finding"), When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Open.Window->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	FAcUiModelTestAccess::SetMapAvailability(Open.Model(), EMattekarMapAvailability::Loading);
	Report(TEXT("loading"));
	FAcUiModelTestAccess::SetMapAvailability(Open.Model(), EMattekarMapAvailability::Ready);
	Report(TEXT("ready"));
	const FString Home = Open.AddMarker(TEXT("Home"));
	Report(TEXT("a marker selected"));
	Open.RightClickMarker(Home);
	Report(TEXT("the marker menu open"));
	Open.ChooseMenuEntry(TEXT("EditMarker"));
	Report(TEXT("the marker dialog"));
	Open.Click(TEXT("MapMarkerCancel"));
	Open.RightClickMarker(Home);
	Open.ChooseMenuEntry(TEXT("RemoveMarker"));
	Report(TEXT("Remove asking"));
	if (UAcUiConfirmation* Prompt = Open.Find<UAcUiConfirmation>(TEXT("MapMarkerPrompt")))
	{
		Prompt->Dismiss();
	}
	Open.Click(TEXT("MapSettings"));
	Report(TEXT("the settings menu open"));
	if (UAcUiContextMenu* Menu = Open.Find<UAcUiContextMenu>(TEXT("MapSettingsMenu")))
	{
		Menu->Close();
	}
	Open.Map->SetRecalls({EAcMapRecall::Lifestone, EAcMapRecall::AllegianceHometown});
	Open.Click(TEXT("MapRecall"));
	Report(TEXT("the recall list open"));
	if (UAcUiContextMenu* Menu = Open.Find<UAcUiContextMenu>(TEXT("MapRecallMenu")))
	{
		Menu->Close();
	}
	for (const TCHAR* Expected : {TEXT("MapRecall"), TEXT("MapRecallMenu/Item1"), TEXT("MapZoomIn"), TEXT("MapZoomOut"), TEXT("MapFollow"), TEXT("MapSettings"),
		TEXT("MapSettingsMenu/MapClickZoom"), TEXT("MapSettingsMenu/MapRevealAll"), TEXT("MapSettingsMenu/MapPoiReload"), TEXT("MapPoiSearch"), TEXT("MapPoiCities"), TEXT("MapMarkerName"), TEXT("MapMarkerIcon"),
		TEXT("MapMarkerColor"), TEXT("MapMarkerSave"), TEXT("MapMarkerCancel"), TEXT("MapMarkerMenu/Item0"),
		TEXT("MapMarkerPrompt/Confirm"), TEXT("WindowClose")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// The Map's words read clean in each state, the not-installed block, the marker dialog and its Remove question
// included: no developer text, jargon or shouted capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapTextCheckCleanTest,
	"Mattekar.UI.Map.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	const auto Check = [this, &Open](const TCHAR* When)
	{
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			PaintHudLayoutTestViewport(Open.Viewport, FIntPoint(1920, 1080));
		}
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Open.Window->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() > 8);
	};
	FAcUiModelTestAccess::SetMapAvailability(Open.Model(), EMattekarMapAvailability::Unavailable);
	Check(TEXT("not installed"));
	FAcUiModelTestAccess::SetMapAvailability(Open.Model(), EMattekarMapAvailability::Ready);
	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), true);
	const FString Home = Open.AddMarker(TEXT("Home"));
	Check(TEXT("a marker selected"));
	Open.RightClickMarker(Home);
	Open.ChooseMenuEntry(TEXT("EditMarker"));
	Check(TEXT("the marker dialog"));
	Open.Click(TEXT("MapMarkerCancel"));
	Open.RightClickMarker(Home);
	Open.ChooseMenuEntry(TEXT("RemoveMarker"));
	Check(TEXT("Remove asking"));
	if (UAcUiConfirmation* Prompt = Open.Find<UAcUiConfirmation>(TEXT("MapMarkerPrompt")))
	{
		Prompt->Dismiss();
	}
	if (AcMapWindowTests::HoverMarkerCluster(*this, Open).IsEmpty())
	{
		return false;
	}
	Check(TEXT("a group hovered"));
	return true;
}

// #2040: a first open takes 85% of the viewport in layout units (the frame's units), not in pixels, so it
// fits at any UI Scale and resolution; the resize minimum holds unless the viewport itself is smaller.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapFirstOpenSizeInLayoutUnitsTest,
	"Mattekar.UI.Map.FirstOpenSizeInLayoutUnits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapFirstOpenSizeInLayoutUnitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Expect = [this](const TCHAR* What, const FVector2D& Pixels, float Scale, const FVector2D& Expected)
	{
		const FVector2D Size = FAcUiModelTestAccess::MapFirstOpenSize(Pixels, Scale);
		TestTrue(FString::Printf(TEXT("%s: %s (expected %s)"), What, *Size.ToString(), *Expected.ToString()),
			Size.Equals(Expected, 0.01));
	};
	// The defect: 1080p at UI Scale 1.25 is 1536x864 units, and 1632x918 (85% of the pixels) overflowed it.
	Expect(TEXT("1080p at UI Scale 1.25"), FVector2D(1920.0, 1080.0), 1.25f, FVector2D(1305.6, 734.4));
	Expect(TEXT("1080p at UI Scale 1.0"), FVector2D(1920.0, 1080.0), 1.0f, FVector2D(1632.0, 918.0));
	// 1440p on the project's own DPI curve (1.33 by default) opens inside its 1920x1080-ish units.
	const FIntPoint Wide(2560, 1440);
	const float CurveScale = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(Wide);
	if (TestTrue(TEXT("the DPI curve gives 1440p a scale"), CurveScale > 0.0f))
	{
		const FVector2D Units = FVector2D(Wide) / CurveScale;
		Expect(TEXT("1440p on the DPI curve"), FVector2D(Wide), CurveScale, Units * 0.85);
	}
	// The resize minimum holds while the viewport has room for it; on a smaller one the viewport wins.
	Expect(TEXT("a small viewport keeps the minimum"), FVector2D(700.0, 520.0), 1.0f, FVector2D(640.0, 480.0));
	Expect(TEXT("a viewport under the minimum is filled"), FVector2D(1280.0, 720.0), 2.0f, FVector2D(640.0, 360.0));
	return true;
}

// #2039: a group of markers names what it holds ("2 of your markers") and how to open it, with no kind
// column and no centre coordinates; a group's number is grouped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapClusterDetailsTest,
	"Mattekar.UI.Map.ClusterDetails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapClusterDetailsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	const FString Details = HoverMarkerCluster(*this, Open);
	TestEqual(TEXT("a group of markers reads its count and the hint"), Details,
		FString(TEXT("2 of your markers - Click to zoom in.")));
	const UTextBlock* Shown = Open.Find<UTextBlock>(TEXT("MapPoiDetails"));
	TestTrue(TEXT("the Map's details line shows it"), Shown && Shown->GetText().ToString() == Details);
	TestEqual(TEXT("a large group of cities is grouped"),
		AcMapLabels::ClusterLabel(1234, TEXT("city")).ToString(), FString(TEXT("1,234 cities")));
	TestEqual(TEXT("a group of several kinds is locations"),
		AcMapLabels::ClusterLabel(12, TEXT("cluster")).ToString(), FString(TEXT("12 locations")));
	TestEqual(TEXT("a group of portals"),
		AcMapLabels::ClusterLabel(5, TEXT("portal_hub")).ToString(), FString(TEXT("5 portals")));
	return true;
}

// #2100: the location search matches a name or the words the Map shows for its category ("Portal",
// "portals"; "Your Marker", "My Markers"), case-insensitive, and never the stored key.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapSearchMatchesShownWordsTest,
	"Mattekar.UI.Map.SearchMatchesShownWords",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapSearchMatchesShownWordsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	const FString Path = UseScratchUserPois(Open);
	if (!TestTrue(TEXT("the scratch locations are written"), FFileHelper::SaveStringToFile(UserPoiDocument({
		UserPoi(TEXT("user:portal:ring"), TEXT("portal_hub"), TEXT("Shoushi Ring"), TEXT("portal"), 10.0),
		UserPoi(TEXT("user:city:arwic"), TEXT("city"), TEXT("Arwic"), TEXT("city"), 30.0)}), *Path)))
	{
		return false;
	}
	Open.Map->ReloadPois();
	Open.AddMarker(TEXT("Camp"), TEXT("pin"), TEXT("gold"), 50.0);

	const FString Ring = TEXT("Shoushi Ring");
	const FString Arwic = TEXT("Arwic");
	const FString Camp = TEXT("Camp");
	TestEqual(TEXT("\"portals\" finds the portal"), NamesFoundBy(Open, TEXT("portals")), Ring);
	TestEqual(TEXT("\"Portal\" finds the portal"), NamesFoundBy(Open, TEXT("Portal")), Ring);
	TestEqual(TEXT("\"PORTALS\" finds the portal"), NamesFoundBy(Open, TEXT("PORTALS")), Ring);
	TestEqual(TEXT("\"hub\" finds nothing"), NamesFoundBy(Open, TEXT("hub")), FString());
	TestEqual(TEXT("the key \"portal_hub\" finds nothing"), NamesFoundBy(Open, TEXT("portal_hub")), FString());
	TestEqual(TEXT("\"cities\" finds the city"), NamesFoundBy(Open, TEXT("cities")), Arwic);
	TestEqual(TEXT("\"City\" finds the city"), NamesFoundBy(Open, TEXT("City")), Arwic);
	TestEqual(TEXT("\"markers\" finds the player's marker"), NamesFoundBy(Open, TEXT("markers")), Camp);
	TestEqual(TEXT("\"my markers\" finds the player's marker"), NamesFoundBy(Open, TEXT("my markers")), Camp);
	TestEqual(TEXT("\"your marker\" finds the player's marker"), NamesFoundBy(Open, TEXT("your marker")), Camp);
	TestEqual(TEXT("the key \"personal\" finds nothing"), NamesFoundBy(Open, TEXT("personal")), FString());
	TestEqual(TEXT("a name still matches"), NamesFoundBy(Open, TEXT("shoushi")), Ring);
	TestEqual(TEXT("an empty search shows everything"), NamesFoundBy(Open, TEXT("")),
		FString(TEXT("Arwic, Camp, Shoushi Ring")));
	return true;
}

// #2567: the shipped catalog carries retail's map-label towns (tools/map/derive_retail_locations.py), so
// searching the Map finds a town the hand-written list lacked, at the closest level, on its side of the map.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapShippedCatalogTownsTest,
	"Mattekar.UI.Map.ShippedCatalogHasRetailTowns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapShippedCatalogTownsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	FString Error;
	if (!TestTrue(TEXT("the shipped catalog loads"), FAcUiModelTestAccess::LoadMapCanonicalPois(*Open.Map, Error)))
	{
		AddError(Error);
		return false;
	}
	// The sign each coordinate takes (east and north are positive; 0 where the town sits near the line).
	struct FExpectedTown
	{
		const TCHAR* Name = nullptr;
		double EastWestSign = 0.0;
		double NorthSouthSign = 0.0;
	};
	static const FExpectedTown Towns[] =
	{
		{TEXT("Yanshi"), 1.0, -1.0},
		{TEXT("Sawato"), 1.0, -1.0},
		{TEXT("Lytelthorpe"), 1.0, 0.0},
		{TEXT("Holtburg"), 1.0, 1.0},
		{TEXT("Zaikhal"), 1.0, 1.0},
		{TEXT("Wai Jhou"), -1.0, -1.0},
		{TEXT("Ahurenga"), -1.0, 1.0},
	};
	for (const FExpectedTown& Town : Towns)
	{
		Open.Map->SetPoiSearchText(Town.Name);
		TArray<FMattekarMapPoiFeature> Features;
		Open.Map->QueryPoiFeatures(0, FBox2D(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0)), Features);
		const FMattekarMapPoiFeature* Found = Features.FindByPredicate(
			[&Town](const FMattekarMapPoiFeature& Feature) { return Feature.Name == Town.Name; });
		if (!TestNotNull(*FString::Printf(TEXT("searching %s finds it"), Town.Name), Found))
		{
			continue;
		}
		double EastWest = 0.0;
		double NorthSouth = 0.0;
		TestTrue(*FString::Printf(TEXT("%s is on the map"), Town.Name),
			AcMapCoordinates::FromNormalized(Found->Normalized, EastWest, NorthSouth));
		TestTrue(*FString::Printf(TEXT("%s lies on its side of the map (%.1f, %.1f)"), Town.Name, EastWest, NorthSouth),
			(Town.EastWestSign == 0.0 || EastWest * Town.EastWestSign > 0.0)
			&& (Town.NorthSouthSign == 0.0 || NorthSouth * Town.NorthSouthSign > 0.0));
	}
	// The wiki's places named for the town (its tunnels, its settlements) are found beside it.
	TArray<FString> YanshiNames;
	NamesFoundBy(Open, TEXT("Yanshi")).ParseIntoArray(YanshiNames, TEXT(", "));
	TestTrue(TEXT("the Map's search returns Yanshi"), YanshiNames.Contains(TEXT("Yanshi")));
	TestTrue(TEXT("and only places named for it"), !YanshiNames.ContainsByPredicate(
		[](const FString& Name) { return !Name.Contains(TEXT("Yanshi")); }));
	return true;
}

// #2101: "Reload Locations" says what it did on the Map's status line, in the player's words: how many
// custom locations it read, that there are none (an empty file or none at all), or, in the warning tone,
// that the file could not be read (the locations shown before stay) or custom locations can't be reloaded.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapReloadReportsResultTest,
	"Mattekar.UI.Map.ReloadReportsResult",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapReloadReportsResultTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	const UAcUiWindowFrame* Frame = Open.Window->GetWindowFrame();
	if (!TestNotNull(TEXT("the Map has its frame"), Frame))
	{
		return false;
	}
	const auto Status = [Frame]() { return Frame->GetStatus().ToString(); };

	// #2623: the reload is rare, so it is an entry of the settings menu, not a control on the search row.
	const UHorizontalBox* SearchRow = Open.Find<UHorizontalBox>(TEXT("MapPoiSearchRow"));
	UAcUiContextMenu* Menu = Open.Find<UAcUiContextMenu>(TEXT("MapSettingsMenu"));
	UAcUiButton* Reload = Open.Find<UAcUiButton>(TEXT("MapSettingsMenu/MapPoiReload"));
	if (!TestTrue(TEXT("the search row, the settings menu and its reload entry are built"), SearchRow && Menu && Reload))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	TestEqual(TEXT("the search row holds only the search field"), SearchRow->GetChildrenCount(), 1);
	TestFalse(TEXT("the reload is not on the search row"), SearchRow->HasChild(Reload));
	TestEqual(TEXT("the entry's words"), Reload->GetLabel().ToString(), FString(TEXT("Reload Locations")));
	Open.Click(TEXT("MapSettings"));
	TestTrue(TEXT("the settings button opens the menu"), Menu->IsOpen());

	// No account scope: there is no file to reload, and the Map says so as a warning.
	Open.Click(TEXT("MapSettingsMenu/MapPoiReload"));
	TestFalse(TEXT("choosing the entry closes the menu"), Menu->IsOpen());
	TestEqual(TEXT("without an account's file the reload is refused"), Status(),
		FString(TEXT("Couldn't reload your custom locations.")));
	TestEqual(TEXT("in the warning tone"), Frame->GetStatusTone(), EAcUiTone::Warning);

	const FString Path = UseScratchUserPois(Open);
	FFileHelper::SaveStringToFile(UserPoiDocument({
		UserPoi(TEXT("user:city:arwic"), TEXT("city"), TEXT("Arwic"), TEXT("city"), 30.0),
		UserPoi(TEXT("user:landmark:tower"), TEXT("landmark"), TEXT("Tower"), TEXT("landmark"), 40.0)}), *Path);
	Open.Click(TEXT("MapSettingsMenu/MapPoiReload"));
	TestEqual(TEXT("two locations read"), Status(), FString(TEXT("Reloaded 2 custom locations.")));
	TestEqual(TEXT("in the normal tone"), Frame->GetStatusTone(), EAcUiTone::Normal);

	FFileHelper::SaveStringToFile(UserPoiDocument({
		UserPoi(TEXT("user:city:arwic"), TEXT("city"), TEXT("Arwic"), TEXT("city"), 30.0)}), *Path);
	Open.Click(TEXT("MapSettingsMenu/MapPoiReload"));
	TestEqual(TEXT("one location reads singular"), Status(), FString(TEXT("Reloaded 1 custom location.")));

	FFileHelper::SaveStringToFile(TEXT("{\"schema\": 1, \"records\": [ not json"), *Path);
	Open.Click(TEXT("MapSettingsMenu/MapPoiReload"));
	TestEqual(TEXT("a malformed file says it couldn't be read, with no path or parser text"), Status(),
		FString(TEXT("Couldn't read your custom locations file.")));
	TestEqual(TEXT("in the warning tone"), Frame->GetStatusTone(), EAcUiTone::Warning);
	TestEqual(TEXT("the location read before stays"), NamesFoundBy(Open, TEXT("")), FString(TEXT("Arwic")));

	FFileHelper::SaveStringToFile(UserPoiDocument({}), *Path);
	Open.Click(TEXT("MapSettingsMenu/MapPoiReload"));
	TestEqual(TEXT("an empty file has none to load"), Status(), FString(TEXT("No custom locations to load.")));

	IFileManager::Get().Delete(*Path);
	Open.Click(TEXT("MapSettingsMenu/MapPoiReload"));
	TestEqual(TEXT("no file has none to load"), Status(), FString(TEXT("No custom locations to load.")));
	TestEqual(TEXT("in the normal tone"), Frame->GetStatusTone(), EAcUiTone::Normal);
	TestEqual(TEXT("and the Map shows none"), NamesFoundBy(Open, TEXT("")), FString());

	// A reload while the Map is closed (ac_map reload_pois) leaves nothing for its next open to show.
	Open.Map->CloseMap();
	FFileHelper::SaveStringToFile(UserPoiDocument({
		UserPoi(TEXT("user:city:arwic"), TEXT("city"), TEXT("Arwic"), TEXT("city"), 30.0)}), *Path);
	Open.Map->ReloadPois();
	TestEqual(TEXT("a closed Map's reload sets no status"), Open.Map->GetMarkerPlayerMessage(), FString());
	TestEqual(TEXT("but the locations are read"), NamesFoundBy(Open, TEXT("")), FString(TEXT("Arwic")));
	return true;
}

// #4956: a right click opens the Map's menu for what is under it, and places nothing. An empty spot offers Copy
// coordinates and the Add entries (Add marker here off outside the map, and where the player stands off while that is
// unknown, each saying why); one of the player's markers offers Edit and Remove first, then Copy name. A copy says so
// on the status line, and "Add Marker Where I Stand" adds one at the player's position.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapMarkerMenuTest,
	"Mattekar.UI.Map.MarkerMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapMarkerMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcMapSurface* Surface = Open.Find<UAcMapSurface>(TEXT("MapSurface"));
	if (!TestTrue(TEXT("the menu and the surface are built"), Surface && Open.Menu()))
	{
		return false;
	}
	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), false);
	const FSurfacePointer Pointer(*Surface);
	Pointer.Click(EKeys::RightMouseButton, FVector2D(320.0, 240.0));
	Surface->ResetPointerGesture();
	TestTrue(TEXT("a right click on the map opens its menu"), Open.Menu()->GetItemCount() > 0);
	TestEqual(TEXT("and places nothing"), Open.Map->GetPersonalMarkerCount(), 0);
	TestTrue(TEXT("an empty spot has no marker entries"), !Open.MenuEntry(TEXT("EditMarker")) &&
		!Open.MenuEntry(TEXT("RemoveMarker")) && !Open.MenuEntry(TEXT("CopyName")));
	TestNotNull(TEXT("it offers Copy coordinates"), Open.MenuEntry(TEXT("CopyCoordinates")));
	const FAcUiMenuItem* AtPlayer = Open.MenuEntry(TEXT("AddAtPlayer"));
	TestTrue(TEXT("where the player stands is off while that is unknown, saying why"), AtPlayer && !AtPlayer->bEnabled &&
		AtPlayer->DisabledReason.ToString() == TEXT("Your position isn't known here."));
	Open.Menu()->Close();

	Open.RightClickSpot(150.0, 0.0);
	const FAcUiMenuItem* Outside = Open.MenuEntry(TEXT("AddHere"));
	TestTrue(TEXT("outside the map Add marker here is off, saying why"), Outside && !Outside->bEnabled &&
		Outside->DisabledReason.ToString() == TEXT("That spot is outside the map."));
	Open.Menu()->Close();

	Open.RightClickSpot(12.5, -34.5);
	Open.ChooseMenuEntry(TEXT("CopyCoordinates"));
	TestEqual(TEXT("Copy coordinates copies the spot, saying so"), Open.Window->GetWindowFrame()->GetStatus().ToString(),
		FString(TEXT("Copied 34.5S, 12.5E.")));
	TestEqual(TEXT("and so it does"), Open.Copied, FString(TEXT("34.5S, 12.5E")));

	const FString Home = Open.AddMarker(TEXT("Home"));
	Open.RightClickMarker(Home);
	const TArray<FAcUiMenuItem>& Items = Open.Menu()->GetItems();
	TestTrue(TEXT("a marker's menu offers Edit, then Remove (destructive)"), Items.Num() >= 3 &&
		Items[0].Payload.Key == TEXT("EditMarker") && Items[1].Payload.Key == TEXT("RemoveMarker") &&
		Items[1].Role == EAcUiButtonRole::Destructive);
	Open.ChooseMenuEntry(TEXT("CopyName"));
	TestEqual(TEXT("Copy name copies its name"), Open.Window->GetWindowFrame()->GetStatus().ToString(),
		FString(TEXT("Copied Home.")));
	TestEqual(TEXT("and only its name"), Open.Copied, FString(TEXT("Home")));

	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), true);
	Open.RightClickSpot(12.5, -34.5);
	if (!TestTrue(TEXT("with the player's position, Add marker where I stand is on"),
		Open.ChooseMenuEntry(TEXT("AddAtPlayer"))))
	{
		return false;
	}
	Open.Click(TEXT("MapMarkerSave"));
	FAcMapMarkerRecord Added;
	TestTrue(TEXT("and adds one where the player stands"), Open.Map->GetEditedPersonalMarker(Added) && Added.Id != Home &&
		FMath::IsNearlyEqual(Added.EastWest, Open.Model().GetPlayerCoordinateEastWest(), 0.05) &&
		FMath::IsNearlyEqual(Added.NorthSouth, Open.Model().GetPlayerCoordinateNorthSouth(), 0.05));
	return true;
}

// Review 10 (M5): the details box names the hovered marker before the pinned one, puts its note on the line
// under it, and shortens a long note to 3 lines or 200 characters with "...".
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapHoverShowsMarkerNoteTest,
	"Mattekar.UI.Map.HoverShowsMarkerNote",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapHoverShowsMarkerNoteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	const FString Noted = AddNotedMarker(Open, TEXT("Cave"), TEXT("Bring a torch."), 20.0);
	const FString Pinned = Open.AddMarker(TEXT("Home"));
	TestTrue(TEXT("with nothing hovered the pinned marker reads"), Open.Map->GetPoiDetails().StartsWith(TEXT("Home - ")));
	Open.Map->SetHoveredPoi(Noted);
	const FString Details = Open.Map->GetPoiDetails();
	TestEqual(TEXT("the hovered marker beats the pinned one, its note on line 2"), Details,
		FString(TEXT("Cave - Your marker - 34.5S, 20.0E\nBring a torch.")));
	const UTextBlock* Shown = Open.Find<UTextBlock>(TEXT("MapPoiDetails"));
	TestTrue(TEXT("the Map's details box shows it"), Shown && Shown->GetText().ToString() == Details);
	Open.Map->SetHoveredPoi(FString());
	TestTrue(TEXT("leaving it, the pinned marker reads again"), Open.Map->GetPoiDetails().StartsWith(TEXT("Home - ")));
	TestTrue(TEXT("a marker with no note is one line"), !Open.Map->GetPoiDetails().Contains(TEXT("\n")));

	const FString ManyLines = AddNotedMarker(Open, TEXT("Tower"), TEXT("one\ntwo\r\nthree\nfour\nfive"), 25.0);
	Open.Map->SetHoveredPoi(ManyLines);
	TestEqual(TEXT("a note of five lines shows three, then ..."), Open.Map->GetPoiDetails(),
		FString(TEXT("Tower - Your marker - 34.5S, 25.0E\none\ntwo\nthree...")));
	const FString Long = AddNotedMarker(Open, TEXT("Road"), FString::ChrN(260, TEXT('a')), 27.0);
	Open.Map->SetHoveredPoi(Long);
	TestEqual(TEXT("a note of 260 characters shows 200, then ..."), Open.Map->GetPoiDetails(),
		FString(TEXT("Road - Your marker - 34.5S, 27.0E\n")) + FString::ChrN(200, TEXT('a')) + TEXT("..."));
	const FString Exact = AddNotedMarker(Open, TEXT("Well"), TEXT("a\nb\nc"), 29.0);
	Open.Map->SetHoveredPoi(Exact);
	TestEqual(TEXT("a note of exactly three lines shows whole"), Open.Map->GetPoiDetails(),
		FString(TEXT("Well - Your marker - 34.5S, 29.0E\na\nb\nc")));
	(void)Pinned;
	return true;
}

// Review 10 (M4): a left click on empty map (no drag, nothing under it) lets go of the selected marker; a drag on
// empty map keeps it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapEmptyClickDeselectsTest,
	"Mattekar.UI.Map.EmptyClickDeselects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapEmptyClickDeselectsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcMapSurface* Surface = Open.Find<UAcMapSurface>(TEXT("MapSurface"));
	if (!TestNotNull(TEXT("the surface is built"), Surface))
	{
		return false;
	}
	const FString Id = Open.AddMarker(TEXT("Shrine"), TEXT("star"), TEXT("violet"));
	FAcMapMarkerRecord Edited;
	TestTrue(TEXT("the new marker is selected"), Open.Map->GetEditedPersonalMarker(Edited));
	const int32 Zoom = Open.Model().GetZoomLevel();
	const FVector2D Centre = Open.Model().GetCenterNormalized();

	const FSurfacePointer Pointer(*Surface);
	Pointer.Click(EKeys::LeftMouseButton, FVector2D(320.0, 240.0));
	TestFalse(TEXT("a click on empty map lets go of the marker"), Open.Map->GetEditedPersonalMarker(Edited));
	TestTrue(TEXT("the marker stays"), Open.HasMarker(Id));
	TestTrue(TEXT("and the view does not move"), Open.Model().GetZoomLevel() == Zoom &&
		Open.Model().GetCenterNormalized().Equals(Centre));

	SelectMarker(Open, Id);
	TestTrue(TEXT("selected again"), Open.Map->GetEditedPersonalMarker(Edited));
	// The Map flew to the marker (the centre); a corner of the view is empty map.
	Pointer.Drag(FVector2D(40.0, 40.0), FVector2D(90.0, 40.0));
	TestTrue(TEXT("a drag on empty map keeps the selection"), Open.Map->GetEditedPersonalMarker(Edited));
	Surface->ResetPointerGesture();
	return true;
}

// Review 10 (M7): zooming while the map follows the player (the wheel or the zoom buttons) keeps the player
// at the centre and keeps following (Follow stays lit); a pan ends following.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapZoomKeepsFollowingTest,
	"Mattekar.UI.Map.ZoomKeepsFollowing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapZoomKeepsFollowingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcMapSurface* Surface = Open.Find<UAcMapSurface>(TEXT("MapSurface"));
	UAcUiButton* Follow = Open.Find<UAcUiButton>(TEXT("MapFollow"));
	if (!TestTrue(TEXT("the surface and Follow are built"), Surface && Follow))
	{
		return false;
	}
	UAcMapModel& Model = Open.Model();
	FAcUiModelTestAccess::SetMapPlayer(Model, true);
	Model.SetZoomLevel(2);
	Model.SetFollowPlayer(true);
	const FVector2D Player = Model.GetPlayerPositionNormalized();
	const auto StillFollowing = [this, &Model, Follow, &Player](const TCHAR* After, int32 ExpectedZoom)
	{
		TestEqual(FString::Printf(TEXT("%s: the zoom changed"), After), Model.GetZoomLevel(), ExpectedZoom);
		TestTrue(FString::Printf(TEXT("%s: still following"), After), Model.IsFollowingPlayer() && Follow->IsToggled());
		TestTrue(FString::Printf(TEXT("%s: the player is the centre (%s)"), After,
			*Model.GetCenterNormalized().ToString()), Model.GetCenterNormalized().Equals(Player, 1.0e-9));
	};
	const FSurfacePointer Pointer(*Surface);
	// Off-centre, where a wheel zoom would otherwise keep the point under the cursor.
	Pointer.Wheel(FVector2D(500.0, 120.0), 1.0f);
	StillFollowing(TEXT("the wheel in"), 1);
	Pointer.Wheel(FVector2D(100.0, 400.0), -1.0f);
	StillFollowing(TEXT("the wheel out"), 2);
	Open.Click(TEXT("MapZoomIn"));
	StillFollowing(TEXT("zoom in"), 1);
	Open.Click(TEXT("MapZoomOut"));
	StillFollowing(TEXT("zoom out"), 2);

	Pointer.Drag(FVector2D(320.0, 240.0), FVector2D(380.0, 260.0));
	TestFalse(TEXT("a pan ends following"), Model.IsFollowingPlayer());
	TestFalse(TEXT("and Follow is not lit"), Follow->IsToggled());
	const FVector2D Panned = Model.GetCenterNormalized();
	Pointer.Wheel(FVector2D(500.0, 120.0), 1.0f);
	TestFalse(TEXT("not following, the wheel zooms about the pointer"), Model.GetCenterNormalized().Equals(Panned, 1.0e-9));
	Surface->ResetPointerGesture();
	return true;
}

// Review 10 (M2): "Zoom in When I Click a Location", in the settings menu under the title row's settings
// button, on by default: a click on a location flies to it and zooms in 3 levels. Off, the click pins it for
// its details and the view (and following) stays; a group still zooms in. The check saves [Mattekar.Map] in the
// player's UI settings (here a test's file), a fresh Map reads it back, and tooling never writes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapClickZoomOptionTest,
	"Mattekar.UI.Map.ClickZoomOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapClickZoomOptionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	FConfigFile File;
	Open.Map->SetOptionsConfigForTesting(&File);
	UAcMapSurface* Surface = Open.Find<UAcMapSurface>(TEXT("MapSurface"));
	UAcUiContextMenu* Menu = Open.Find<UAcUiContextMenu>(TEXT("MapSettingsMenu"));
	UAcUiCheckBox* Check = Open.Find<UAcUiCheckBox>(TEXT("MapSettingsMenu/MapClickZoom"));
	if (!TestTrue(TEXT("the surface, the settings menu and its check are built"), Surface && Menu && Check))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	TestTrue(TEXT("on by default"), Open.Map->IsClickZoomEnabled());
	Open.Click(TEXT("MapSettings"));
	TestTrue(TEXT("the settings button opens the menu"), Menu->IsOpen());
	TestTrue(TEXT("the check shows the option on"), Check->IsChecked());
	TestEqual(TEXT("its words"), Check->GetLabel().ToString(), FString(TEXT("Zoom in When I Click a Location")));

	// A marker at the centre of the view, clicked through the surface's real handlers.
	UAcMapModel& Model = Open.Model();
	const FString Id = Open.AddMarker(TEXT("Shrine"));
	FAcMapMarkerRecord Record;
	Open.Map->GetPersonalMarker(Id, Record);
	// The view centred OffsetPixels right of the marker, so the marker draws that far left of the centre.
	const auto ClickMarkerAtZoom = [&](int32 Zoom, double OffsetPixels)
	{
		Open.Map->ClearPoiSelection();
		Open.Map->ConsumeMapFlyTo();
		Model.SetZoomLevel(Zoom);
		Model.SetCenterNormalized(Record.Normalized +
			FVector2D(OffsetPixels / AcMapInteraction::WorldPixelsForZoom(Zoom), 0.0));
		const FSurfacePointer Pointer(*Surface);
		Pointer.Click(EKeys::LeftMouseButton, FVector2D(320.0 - OffsetPixels, 240.0));
		Surface->ResetPointerGesture();
	};
	ClickMarkerAtZoom(6, 0.0);
	TestEqual(TEXT("on: a click on a location zooms in 3 levels"), Model.GetZoomLevel(), 3);
	TestTrue(TEXT("on: and pins it"), Open.Map->IsPoiPinned(Id));

	Check->SetIsChecked(false);
	Check->OnPayloadCheckChanged().Broadcast(*Check, false, Check->GetPayload());
	TestFalse(TEXT("the check turns the option off"), Open.Map->IsClickZoomEnabled());
	bool bSaved = true;
	FString Version;
	TestTrue(TEXT("[Mattekar.Map] ClickZoomsIn is saved"),
		File.GetBool(TEXT("Mattekar.Map"), TEXT("ClickZoomsIn"), bSaved) && !bSaved);
	TestTrue(TEXT("with Version=1"), File.GetString(TEXT("Mattekar.Map"), TEXT("Version"), Version) &&
		Version == TEXT("1"));
	Menu->Close();

	ClickMarkerAtZoom(6, 20.0);
	const FVector2D OffCentre = Record.Normalized + FVector2D(20.0 / AcMapInteraction::WorldPixelsForZoom(6), 0.0);
	TestEqual(TEXT("off: a click on a location leaves the zoom"), Model.GetZoomLevel(), 6);
	TestTrue(TEXT("off: the centre stays off the location"), Model.GetCenterNormalized().Equals(OffCentre, 1.0e-9));
	TestTrue(TEXT("off: but pins the location for its details"), Open.Map->IsPoiPinned(Id));
	TestFalse(TEXT("off: nothing flies"), Open.Map->IsMapFlyToPending());

	// Following the player: pinning a location elsewhere keeps following (the view does not move).
	FAcUiModelTestAccess::SetMapPlayer(Model, true);
	Model.SetZoomLevel(4);
	Model.SetFollowPlayer(true);
	Open.Map->ClearPoiSelection();
	SelectMarker(Open, Id);
	TestTrue(TEXT("off, following: the location is pinned"), Open.Map->IsPoiPinned(Id));
	TestTrue(TEXT("off, following: still following, the player centred"), Model.IsFollowingPlayer() &&
		Model.GetCenterNormalized().Equals(Model.GetPlayerPositionNormalized(), 1.0e-9) && Model.GetZoomLevel() == 4);

	// A group still zooms in (its only action), with the option off.
	Open.AddMarker(TEXT("Camp"), TEXT("pin"), TEXT("gold"), 40.0);
	Open.AddMarker(TEXT("Mine"), TEXT("pin"), TEXT("gold"), 40.1);
	Model.SetFollowPlayer(false);
	Model.SetZoomLevel(AcMapInteraction::MaximumZoomLevel);
	TArray<FMattekarMapPoiFeature> Features;
	Open.Map->QueryPoiFeatures(Model.GetZoomLevel(), FBox2D(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0)), Features);
	if (const FMattekarMapPoiFeature* Group = Features.FindByPredicate(
		[](const FMattekarMapPoiFeature& Feature) { return Feature.Count > 1; }))
	{
		Open.Map->ActivatePoiFeature(*Group);
		TestEqual(TEXT("off: a group still zooms in 3 levels"), Model.GetZoomLevel(),
			AcMapInteraction::MaximumZoomLevel - 3);
		TestTrue(TEXT("off: onto the group"), Model.GetCenterNormalized().Equals(Group->Normalized, 1.0e-9));
	}
	else
	{
		AddError(TEXT("the markers draw as a group"));
	}

	// A fresh Map reads the saved option; with nothing saved it is on.
	UMattekarMapSubsystem* Fresh = NewObject<UMattekarMapSubsystem>(NewObject<UGameInstance>(GEngine));
	Fresh->SetOptionsConfigForTesting(&File);
	TestFalse(TEXT("a fresh Map reads the option off"), Fresh->IsClickZoomEnabled());
	FConfigFile Empty;
	Fresh->SetOptionsConfigForTesting(&Empty);
	TestTrue(TEXT("with nothing saved it is on"), Fresh->IsClickZoomEnabled());

	// Tooling acting (ac_ui) changes the option for the session but never writes it.
	{
		FAcUiToolingLayoutScope Tooling;
		Open.Map->SetClickZoomEnabled(true);
	}
	TestTrue(TEXT("under tooling the option still changes"), Open.Map->IsClickZoomEnabled());
	TestTrue(TEXT("but the saved value stays off"),
		File.GetBool(TEXT("Mattekar.Map"), TEXT("ClickZoomsIn"), bSaved) && !bSaved);
	return true;
}

// #2495 (#2475's sweep): the Map lays out on its first paint, and its details box wraps on the paint that shows a
// new location or marker (a selection, a hover over another, the hover gone).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleMapTest,
	"Mattekar.UI.Settle.Map",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleMapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), true);
	const FString LongNote = TEXT("Past the second bridge, behind the old mill, where the drudges gather at dusk; ")
		TEXT("bring a lantern and keep to the path, the bog on either side is deeper than it looks.");
	const FString Camp = AddNotedMarker(Open, TEXT("Camp"), LongNote, 20.0);
	const FString Mine = AddNotedMarker(Open, TEXT("Mine"), TEXT("A short note."), 60.0);
	UTextBlock* Details = Open.Find<UTextBlock>(TEXT("MapPoiDetails"));
	if (!TestNotNull(TEXT("the details line"), Details))
	{
		return false;
	}
	// Opened with no paint between: the first step's paint is the window's first.
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open with nothing selected"), []() {}});
	Steps.Add({TEXT("select a marker with a long note"), [&]()
	{
		SelectMarker(Open, Camp);
		TestTrue(TEXT("its details show"), Details->GetText().ToString().Contains(TEXT("old mill")));
	}});
	Steps.Add({TEXT("hover another marker"), [&]()
	{
		Open.Map->SetHoveredPoi(Mine);
		TestTrue(TEXT("the hovered one's details show"), Details->GetText().ToString().Contains(TEXT("Mine")));
	}});
	Steps.Add({TEXT("the hover gone"), [&]() { Open.Map->SetHoveredPoi(FString()); }});
	Steps.Add({TEXT("select the other marker"), [&]() { SelectMarker(Open, Mine); }});
	Steps.Add({TEXT("let go of the selection"), [&]()
	{
		Open.Map->ClearPoiSelection();
		Open.Map->SetHoveredPoi(FString());
	}});
	AcUiSettleTests::CheckSteps(*this, *Open.Window, [&]()
	{
		PaintHudLayoutTestViewport(Open.Viewport, FIntPoint(1920, 1080));
	}, Steps);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
