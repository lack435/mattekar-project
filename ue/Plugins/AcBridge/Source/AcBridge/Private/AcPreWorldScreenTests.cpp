#include "AcPreWorldScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldScreenTestFixture.h"
#include "Kit/AcUiSection.h"
#include "AcCharacterSceneFraming.h"
#include "AcPreWorldDomain.h"
#include "AcHudPanel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcPreWorldModel.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiBrandImage.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiPage.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/Image.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/StrongObjectPtr.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

static TAutoConsoleVariable<FString> CVarAcUiPreWorldPreviewDir(TEXT("ac.Ui.PreWorldPreviewDir"), TEXT(""),
	TEXT("Automation tests: Mattekar.UI.PreWorld.PaintsEachStateInBothContrasts writes each state's frame (half size), "
		"its controls column and brand block (full size), a Text Scale 1.5 pass and preworld_preview.json here; empty "
		"(the default) writes none."),
	ECVF_Default);

/** Over a flat mid grey (the overlay is transparent outside the screen's own plates), as opaque 8-bit sRGB. */
static TArray<FColor> PreWorldPreviewOverGrey(TConstArrayView<FColor> Pixels)
{
	TArray<FColor> Out;
	Out.Reserve(Pixels.Num());
	for (const FColor& Pixel : Pixels)
	{
		const float Alpha = Pixel.A / 255.0f;
		const auto Mix = [Alpha](uint8 Channel)
		{
			return static_cast<uint8>(FMath::RoundToInt(Channel * Alpha + 96.0f * (1.0f - Alpha)));
		};
		Out.Emplace(Mix(Pixel.R), Mix(Pixel.G), Mix(Pixel.B), 255);
	}
	return Out;
}

/**
 * Save one painted frame for the review packet: the whole frame at half size, and the controls column
 * and the brand column at full size while each shows. Returns the files' names.
 */
static TArray<FString> SavePreWorldPreview(const FString& Dir, const FString& Stem, const UAcPreWorldScreen& Screen,
	TConstArrayView<FColor> Pixels, const FIntPoint& Size)
{
	TArray<FString> Files;
	const TArray<FColor> Frame = PreWorldPreviewOverGrey(Pixels);
	const FIntPoint Half(Size.X / 2, Size.Y / 2);
	TArray<FColor> Small;
	Small.SetNumUninitialized(Half.X * Half.Y);
	for (int32 Y = 0; Y < Half.Y; ++Y)
	{
		for (int32 X = 0; X < Half.X; ++X)
		{
			int32 Red = 0;
			int32 Green = 0;
			int32 Blue = 0;
			for (int32 Dy = 0; Dy < 2; ++Dy)
			{
				for (int32 Dx = 0; Dx < 2; ++Dx)
				{
					const FColor& Source = Frame[(Y * 2 + Dy) * Size.X + X * 2 + Dx];
					Red += Source.R;
					Green += Source.G;
					Blue += Source.B;
				}
			}
			Small[Y * Half.X + X] = FColor(Red / 4, Green / 4, Blue / 4, 255);
		}
	}
	const FString FrameFile = Stem + TEXT("_frame.png");
	FImageUtils::SaveImageByExtension(*(Dir / FrameFile), FImageView(Small.GetData(), Half.X, Half.Y));
	Files.Add(FrameFile);

	// Full-size close-ups: the controls column, and the Codex block (the brand column) while it shows.
	// The brightness calibration hides the frame: then only its own plate is cropped.
	const TCHAR* const CalibrationPlate = TEXT("PreWorldCalibrationPlate");
	const TPair<const TCHAR*, const TCHAR*> Crops[] = {
		{TEXT("PreWorldControlsColumn"), TEXT("_controls.png")}, {TEXT("PreWorldRosterBrandColumn"), TEXT("_brand.png")},
		{TEXT("PreWorldCreationNav"), TEXT("_tabs.png")},
		{TEXT("PreWorldPreviewColumn"), TEXT("_context.png")},
		{CalibrationPlate, TEXT("_calibration.png")}};
	for (const TPair<const TCHAR*, const TCHAR*>& Crop : Crops)
	{
		const UWidget* Column = Screen.WidgetTree->FindWidget(FName(Crop.Key));
		if (!Column || !Column->IsVisible() ||
			(Crop.Key == CalibrationPlate) != Screen.IsBrightnessCalibrationOpen())
		{
			continue;
		}
		const FGeometry& Geometry = Column->GetCachedGeometry();
		const FVector2D Min = Geometry.GetAbsolutePosition();
		const FVector2D Max = Min + Geometry.GetAbsoluteSize();
		const int32 Margin = 12;
		const FIntRect Rect(FMath::Clamp(FMath::FloorToInt(Min.X) - Margin, 0, Size.X),
			FMath::Clamp(FMath::FloorToInt(Min.Y) - Margin, 0, Size.Y),
			FMath::Clamp(FMath::CeilToInt(Max.X) + Margin, 0, Size.X),
			FMath::Clamp(FMath::CeilToInt(Max.Y) + Margin, 0, Size.Y));
		if (Rect.Width() <= 0 || Rect.Height() <= 0)
		{
			continue;
		}
		TArray<FColor> Cropped;
		for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
		{
			Cropped.Append(&Frame[Y * Size.X + Rect.Min.X], Rect.Width());
		}
		const FString CropFile = Stem + Crop.Value;
		FImageUtils::SaveImageByExtension(*(Dir / CropFile), FImageView(Cropped.GetData(), Rect.Width(), Rect.Height()));
		Files.Add(CropFile);
	}
	return Files;
}

// The one-time build puts every block in its place and order (the tree order is also paint and
// focus order); the roster shows its characters and the actions they allow; the delete
// confirmation opens, arms on the exact name and cancels; the connection and roster states say
// what is happening and disable what cannot run; and the creator shows each page's steppers.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldBuildsRosterAndCreationTest,
	"Mattekar.UI.PreWorld.BuildsRosterAndCreation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldBuildsRosterAndCreationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };

	const UWidget* RootWidget = Screen->WidgetTree->RootWidget;
	TestEqual(TEXT("the screen is inside the safe zone"),
		RootWidget != nullptr ? RootWidget->GetName() : FString(), FString(TEXT("PreWorldSafeZone")));
	TestEqual(TEXT("the title block, the creator's page tabs, the main content, the creator's actions"),
		ChildNames(*Screen, TEXT("PreWorldRoot")),
		FString(TEXT("PreWorldHeader,PreWorldTitleRule,PreWorldStatus,PreWorldCapacity,PreWorldCreationNav,")
			TEXT("PreWorldMainContent,PreWorldCreationActions")));
	TestEqual(TEXT("the controls, then the creation preview, then the brand"),
		ChildNames(*Screen, TEXT("PreWorldMainContent")),
		FString(TEXT("PreWorldControlsColumn,PreWorldPreviewColumn,PreWorldRosterBrandColumn")));
	TestEqual(TEXT("the controls column in order"), ChildNames(*Screen, TEXT("PreWorldControlsColumn")),
		FString(TEXT("PreWorldCreationPageTip,CreationName,PreWorldRosterPanel,CreationSkillDetailUnder,PreWorldSeasonsNotice,PreWorldLoadDecal,")
			TEXT("PreWorldLoadRynthCore,PreWorldActions,PreWorldDeleteConfirmation")));
	const UWidget* LoadDecal = Screen->WidgetTree->FindWidget(TEXT("PreWorldLoadDecal"));
	TestTrue(TEXT("Load Decal is offered only by a native lobby with Decal installed (#5934)"),
		LoadDecal != nullptr && !LoadDecal->IsVisible());
	const UWidget* LoadRynthCore = Screen->WidgetTree->FindWidget(TEXT("PreWorldLoadRynthCore"));
	TestTrue(TEXT("Load RynthCore is offered only by a native lobby with RynthHost installed"),
		LoadRynthCore != nullptr && !LoadRynthCore->IsVisible());
	TestEqual(TEXT("the preview column: the summary over the context blocks"),
		ChildNames(*Screen, TEXT("PreWorldPreviewColumn")),
		FString(TEXT("PreWorldCreationSummary,PreWorldPreviewBlock,PreWorldIllustrationBlock,PreWorldMapBlock,")
			TEXT("PreWorldLorePanel,CreationSkillDetailBeside")));
	TestNotNull(TEXT("the lore is set on a vellum page"), Find<UAcUiPage>(*Screen, TEXT("PreWorldLorePanel")));
	TestEqual(TEXT("the Codex block: emblem, wordmark, double rule, tagline, selection, status, tip"),
		ChildNames(*Screen, TEXT("PreWorldRosterBrandColumn")),
		FString(TEXT("PreWorldEmblemPlate,PreWorldRosterBrandFit,PreWorldBrandRuleWidth,PreWorldRosterBrandTagline,")
			TEXT("PreWorldRosterBrandSelection,PreWorldBrandStatus,PreWorldTipCard")));
	TestEqual(TEXT("the lockup: the PROJECT kicker over the wordmark, fitted together"),
		ChildNames(*Screen, TEXT("PreWorldRosterBrandLockup")),
		FString(TEXT("PreWorldRosterBrandKicker,PreWorldRosterBrand")));
	TestEqual(TEXT("the double rule"), ChildNames(*Screen, TEXT("PreWorldBrandRule")),
		FString(TEXT("PreWorldBrandRuleUpper,PreWorldBrandRuleLower")));
	TestEqual(TEXT("the roster actions (the server list is lobby mode's, ADR 0054)"),
		ChildNames(*Screen, TEXT("PreWorldActionButtons")),
		FString(TEXT("PreWorldEnter,PreWorldCreate,PreWorldDelete,PreWorldRestore,PreWorldSettings,PreWorldServerList,PreWorldQuit")));
	if (const UWidget* ServerList = Find<UWidget>(*Screen, TEXT("PreWorldServerList")))
	{
		TestFalse(TEXT("outside lobby mode the server list is hidden"), ServerList->IsVisible());
	}
	// The creation pages are the kit's page tabs, built shell-focusable (ADR 0046 section 6).
	const UAcUiTabStrip* CreationNav = Find<UAcUiTabStrip>(*Screen, TEXT("PreWorldCreationNav"));
	if (TestNotNull(TEXT("the creation pages are a kit tab strip"), CreationNav))
	{
		TArray<FString> Labels;
		for (const FText& Label : CreationNav->GetLabels())
		{
			Labels.Add(Label.ToString());
		}
		TestEqual(TEXT("the creation pages"), FString::Join(Labels, TEXT(",")),
			FString(TEXT("Heritage,Profession,Skills,Appearance,Town,Summary")));
		TestEqual(TEXT("as page tabs"), CreationNav->GetStyle(), EAcUiTabStripStyle::Tabs);
		TestTrue(TEXT("built shell-focusable"), CreationNav->IsShellFocusable());
		const UButton* Tab = CreationNav->GetTabButton(0);
		TestTrue(TEXT("so its tabs take the keyboard"), Tab != nullptr && Tab->GetCachedWidget().IsValid() &&
			Tab->GetCachedWidget()->SupportsKeyboardFocus());
	}
	TestEqual(TEXT("the creation actions"), ChildNames(*Screen, TEXT("PreWorldCreationActions")),
		FString(TEXT("CreationRandomize,CreationSubmit,CreationConfirmAttributes,CreationCancel")));
	TestEqual(TEXT("with no domain yet, the screen waits for one"), TextOf(*Screen, TEXT("PreWorldStatus")),
		FString(TEXT("Waiting for the game...")));

	// The roster.
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	TestEqual(TEXT("a row per character"), ChildCount(*Screen, TEXT("PreWorldRoster")), 2);
	const UPanelWidget* Roster = Find<UPanelWidget>(*Screen, TEXT("PreWorldRoster"));
	TestTrue(TEXT("Aldric can be chosen, the deleted Brenna cannot"), Roster != nullptr &&
		Roster->GetChildAt(0)->GetIsEnabled() && !Roster->GetChildAt(1)->GetIsEnabled());
	TestEqual(TEXT("a deleted character takes no slot"), TextOf(*Screen, TEXT("PreWorldCapacity")),
		FString(TEXT("1 of 5 character slots used")));
	TestEqual(TEXT("the brand names the selection"), TextOf(*Screen, TEXT("PreWorldRosterBrandSelection")),
		FString(TEXT("Selected: Aldric")));
	// Case-sensitive: the status names the Enter World button as it reads.
	TestTrue(TEXT("and the status says what to do, naming the button as it reads"),
		TextOf(*Screen, TEXT("PreWorldStatus")).Equals(
			TEXT("Select a character, then choose Enter World."), ESearchCase::CaseSensitive));
	TestTrue(TEXT("the roster shows the editor's build stamp"),
		IsShown(*Screen, TEXT("PreWorldBuildStamp")) && TextOf(*Screen, TEXT("PreWorldBuildStamp")) == TEXT("dev"));
	TestTrue(TEXT("Enter, Create and Delete are available for Aldric"), IsEnabled(*Screen, TEXT("PreWorldEnter")) &&
		IsEnabled(*Screen, TEXT("PreWorldCreate")) && IsEnabled(*Screen, TEXT("PreWorldDelete")));
	TestFalse(TEXT("an active character has no Restore action"), IsShown(*Screen, TEXT("PreWorldRestore")));
	TestTrue(TEXT("the roster shows its actions and brand, not the creator"), IsShown(*Screen, TEXT("PreWorldActions")) &&
		IsShown(*Screen, TEXT("PreWorldRosterBrandColumn")) && !IsShown(*Screen, TEXT("PreWorldCreationNav")) &&
		!IsShown(*Screen, TEXT("PreWorldCreationActions")) && !IsShown(*Screen, TEXT("PreWorldPreviewColumn")) &&
		!IsShown(*Screen, TEXT("PreWorldDeleteConfirmation")));

	// The delete confirmation.
	Click(*Screen, TEXT("PreWorldDelete"));
	TestTrue(TEXT("Delete opens the confirmation"), IsShown(*Screen, TEXT("PreWorldDeleteConfirmation")));
	TestEqual(TEXT("which asks by name"), TextOf(*Screen, TEXT("PreWorldDeleteTitle")), FString(TEXT("Delete Aldric?")));
	TestTrue(TEXT("and says what typing the name does"),
		TextOf(*Screen, TEXT("PreWorldDeleteWarning")).StartsWith(TEXT("Type the name to confirm. Aldric")));
	TestTrue(TEXT("and that the character stays on the list"), TextOf(*Screen, TEXT("PreWorldDeleteWarning")).Contains(TEXT("stays")));
	FAcConsoleVariableOverride ClassicRules;
	if (TestTrue(TEXT("the forced profile"), ClassicRules.Apply(TEXT("ac.Native.ForceClassicGdl"), TEXT("1"))))
	{
		Click(*Screen, TEXT("PreWorldCancelDelete"));
		Click(*Screen, TEXT("PreWorldDelete"));
		TestFalse(TEXT("but not on a server that deletes at once"),
			TextOf(*Screen, TEXT("PreWorldDeleteWarning")).Contains(TEXT("stays")));
		ClassicRules.Restore();
	}
	TestFalse(TEXT("confirming waits for the name"), IsEnabled(*Screen, TEXT("PreWorldConfirmDelete")));
	TestFalse(TEXT("and Delete waits for the confirmation to close"), IsEnabled(*Screen, TEXT("PreWorldDelete")));
	UEditableTextBox* Name = Find<UEditableTextBox>(*Screen, TEXT("PreWorldDeleteName"));
	if (TestNotNull(TEXT("the confirmation has its name field"), Name))
	{
		Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Aldri")));
		TestFalse(TEXT("a partial name does not arm it"), IsEnabled(*Screen, TEXT("PreWorldConfirmDelete")));
		Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Aldric")));
		TestTrue(TEXT("the exact name does"), IsEnabled(*Screen, TEXT("PreWorldConfirmDelete")));
	}
	Click(*Screen, TEXT("PreWorldCancelDelete"));
	TestFalse(TEXT("Cancel closes it"), IsShown(*Screen, TEXT("PreWorldDeleteConfirmation")));
	TestTrue(TEXT("and Delete is available again"), IsEnabled(*Screen, TEXT("PreWorldDelete")));

	// The roster and connection states.
	PublishRoster(Model, AC_PREWORLD_MODE_CHARACTER_LIST, true);
	TestEqual(TEXT("a stale roster says so"), TextOf(*Screen, TEXT("PreWorldStatus")),
		FString(TEXT("Character data is temporarily stale. Actions are disabled.")));
	TestTrue(TEXT("and nothing acts on it"), !IsEnabled(*Screen, TEXT("PreWorldEnter")) &&
		!IsEnabled(*Screen, TEXT("PreWorldCreate")) && !IsEnabled(*Screen, TEXT("PreWorldDelete")) &&
		!IsEnabled(*Screen, TEXT("PreWorldQuit")) && Roster != nullptr && !Roster->GetChildAt(0)->GetIsEnabled());

	PublishRoster(Model);
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Pending,
		TEXT("Entering the world..."));
	PublishRoster(Model, AC_PREWORLD_MODE_ENTERING);
	TestEqual(TEXT("entering says so"), TextOf(*Screen, TEXT("PreWorldStatus")), FString(TEXT("Entering the world...")));
	TestTrue(TEXT("and nothing else starts meanwhile"), !IsEnabled(*Screen, TEXT("PreWorldEnter")) &&
		!IsEnabled(*Screen, TEXT("PreWorldCreate")) && !IsEnabled(*Screen, TEXT("PreWorldDelete")) &&
		!IsEnabled(*Screen, TEXT("PreWorldQuit")));
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Idle, FString());

	FAcUiModelTestAccess::SetPreWorldTransport(Model, true, EAcPreWorldPresentationMode::Unavailable,
		TEXT("Your characters are unavailable right now."), true);
	TestEqual(TEXT("an unavailable roster says so"), TextOf(*Screen, TEXT("PreWorldStatus")),
		FString(TEXT("Your characters are unavailable right now.")));
	TestFalse(TEXT("and cannot be entered"), IsEnabled(*Screen, TEXT("PreWorldEnter")));

	FAcUiModelTestAccess::SetPreWorldTransport(Model, false, EAcPreWorldPresentationMode::Disconnected,
		TEXT("Reconnecting to the game..."), true);
	TestEqual(TEXT("a lost client says it is reconnecting"), TextOf(*Screen, TEXT("PreWorldStatus")),
		FString(TEXT("Reconnecting to the game...")));
	TestTrue(TEXT("and keeps the roster it had, disabled"), ChildCount(*Screen, TEXT("PreWorldRoster")) == 2 &&
		!IsEnabled(*Screen, TEXT("PreWorldEnter")));

	FAcUiModelTestAccess::SetPreWorldTransport(Model, true, EAcPreWorldPresentationMode::CharacterList, FString(), false);
	TestEqual(TEXT("a connection without a roster waits for one"), TextOf(*Screen, TEXT("PreWorldStatus")),
		FString(TEXT("Loading your characters...")));
	TestEqual(TEXT("with no rows"), ChildCount(*Screen, TEXT("PreWorldRoster")), 0);

	// The creator.
	OpenCreation(Model);
	TestEqual(TEXT("the creator has its own title"), TextOf(*Screen, TEXT("PreWorldTitle")),
		FString(TEXT("Create a Character")));
	TestFalse(TEXT("the build stamp is hidden in the creator"), IsShown(*Screen, TEXT("PreWorldBuildStamp")));
	TestTrue(TEXT("its pages, preview and actions replace the roster's"), IsShown(*Screen, TEXT("PreWorldCreationNav")) &&
		IsShown(*Screen, TEXT("PreWorldPreviewColumn")) && IsShown(*Screen, TEXT("PreWorldCreationActions")) &&
		IsShown(*Screen, TEXT("CreationName")) && !IsShown(*Screen, TEXT("PreWorldActions")) &&
		!IsShown(*Screen, TEXT("PreWorldRosterBrandColumn")));
	TestEqual(TEXT("it opens on the first page"), Screen->GetCreationPage(), 0);
	TestEqual(TEXT("heritage and gender rows"), ChildNames(*Screen, TEXT("PreWorldCreationSteps")),
		FString(TEXT("CreationHeritageRow,CreationGenderRow")));
	TestEqual(TEXT("each a choice stepper"), FAcPreWorldScreenTestAccess::StepperCount(*Screen), 2);
	TestTrue(TEXT("the roster's rows step aside"), !IsShown(*Screen, TEXT("PreWorldRoster")) &&
		IsShown(*Screen, TEXT("PreWorldCreationSteps")));
	TestEqual(TEXT("a row reads its label"), TextOf(*Screen, TEXT("CreationHeritageLabel")), FString(TEXT("Heritage")));
	TestTrue(TEXT("the draft is submitted without unused attributes"), IsShown(*Screen, TEXT("CreationSubmit")) &&
		!IsShown(*Screen, TEXT("CreationConfirmAttributes")));
	TestFalse(TEXT("but not before it has a name"), IsEnabled(*Screen, TEXT("CreationSubmit")));
	TestEqual(TEXT("and its tooltip says so (#2248)"), UAcTooltipWidget::GetText(Find<UWidget>(*Screen,
		TEXT("CreationSubmit"))).ToString(), FString(TEXT("Your character must be named first.")));

	// Profession and six attributes; the skills' header and four sections (#2155: no steppers); fourteen
	// appearance choices and six shades; the starting town; and the summary's review note, which has none.
	const int32 PageRows[] = {2, 7, 5, 20, 1, 0};
	const int32 PageSteppers[] = {2, 7, 0, 20, 1, 0};
	for (int32 Page = static_cast<int32>(UE_ARRAY_COUNT(PageButtons)) - 1; Page >= 0; --Page)
	{
		Click(*Screen, PageButtons[Page]);
		TestEqual(FString::Printf(TEXT("%s shows its page"), PageButtons[Page]), Screen->GetCreationPage(), Page);
		TestEqual(FString::Printf(TEXT("%s shows its rows"), PageButtons[Page]),
			ChildCount(*Screen, TEXT("PreWorldCreationSteps")), PageRows[Page]);
		TestEqual(FString::Printf(TEXT("%s shows its steppers"), PageButtons[Page]),
			FAcPreWorldScreenTestAccess::StepperCount(*Screen), PageSteppers[Page]);
		TestEqual(FString::Printf(TEXT("%s shows its note only on the summary"), PageButtons[Page]),
			IsShown(*Screen, TEXT("PreWorldCreationNote")), Page == 5);
	}
	// The pooled rows are named by field, and a page shows only its own.
	for (const TPair<int32, const TCHAR*>& Named : {TPair<int32, const TCHAR*>(1, TEXT("CreationAttribute5")),
		TPair<int32, const TCHAR*>(3, TEXT("CreationFootwearShade")), TPair<int32, const TCHAR*>(4, TEXT("CreationStartingTown"))})
	{
		Click(*Screen, PageButtons[Named.Key]);
		TestNotNull(FString::Printf(TEXT("page %d shows %s"), Named.Key, Named.Value), Find<UWidget>(*Screen, Named.Value));
	}
	TestNull(TEXT("and not the other pages' rows"), Find<UWidget>(*Screen, TEXT("CreationAttribute5")));
	Click(*Screen, PageButtons[0]);

	// ADR 0020 optimistic draft: a choice shows the moment it is clicked, before the client answers; what
	// depends on it keeps its last values and waits for the refit; Randomize stays as it was (#2248: a click
	// meanwhile is queued behind the draft, so it never flickers).
	TestTrue(TEXT("Randomize is ready on a settled draft"), IsEnabled(*Screen, TEXT("CreationRandomize")));
	Screen->AdjustCreationField(EAcPreWorldCreationField::Heritage, 0, 1);
	const UAcUiStepper* HeritageStepper = Find<UAcUiStepper>(*Screen, TEXT("CreationHeritage"));
	TestTrue(TEXT("a heritage click shows at once"),
		HeritageStepper && HeritageStepper->GetChoiceText().ToString() == TEXT("Gharu'ndim"));
	TestTrue(TEXT("and Randomize stays enabled while it settles"), IsEnabled(*Screen, TEXT("CreationRandomize")));
	Click(*Screen, PageButtons[1]);
	const UAcUiStepper* Endurance = Find<UAcUiStepper>(*Screen, TEXT("CreationAttribute1"));
	TestTrue(TEXT("its dependents keep their values, with no placeholder"),
		Endurance && Endurance->GetValue() == 30);
	TestTrue(TEXT("and their arrows keep their settled state (review 16)"), Endurance &&
		Endurance->GetDecreaseButton() && Endurance->GetDecreaseButton()->GetIsEnabled());
	Screen->AdjustCreationField(EAcPreWorldCreationField::Attribute, 1, -1);
	TestTrue(TEXT("a click on one meanwhile waits for the refit"), Endurance &&
		Endurance->GetValue() == 30);
	Click(*Screen, PageButtons[0]);

	PublishRoster(Model);
	TestEqual(TEXT("leaving the creator restores the roster title"), TextOf(*Screen, TEXT("PreWorldTitle")),
		FString(TEXT("Choose a Character")));
	TestTrue(TEXT("and its rows and actions"), ChildCount(*Screen, TEXT("PreWorldRoster")) == 2 &&
		IsShown(*Screen, TEXT("PreWorldRoster")) && !IsShown(*Screen, TEXT("PreWorldCreationSteps")) &&
		IsShown(*Screen, TEXT("PreWorldActions")) && !IsShown(*Screen, TEXT("PreWorldCreationNav")) &&
		!IsShown(*Screen, TEXT("PreWorldCreationActions")) && !IsShown(*Screen, TEXT("CreationName")));
	return true;
}

// ADR 0046 P3-30: the emblem ships as a plain PNG under Content/Slate/Brand/Mattekar. It loads from
// there at the size asked; a directory without it gives no brush (the screen then drops the plate);
// and the built screen shows it on its plate.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldEmblemLoadsOrFallsBackTest,
	"Mattekar.UI.PreWorld.EmblemLoadsOrFallsBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldEmblemLoadsOrFallsBackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	const FString Directory = AcUiBrandImage::BrandDirectory();
	FSlateBrush Brush;
	if (TestTrue(TEXT("the shipped emblem loads"), AcUiBrandImage::MakeEmblemBrush(Directory, 220.0f, Brush)))
	{
		const UTexture2D* Texture = Cast<UTexture2D>(Brush.GetResourceObject());
		TestTrue(TEXT("read from its file (a 512 px square)"), Texture != nullptr && Texture->GetSizeX() == 512 &&
			Texture->GetSizeY() == 512);
		TestTrue(TEXT("its pixels read as sRGB (else Slate washes them out)"), Texture != nullptr && Texture->SRGB);
		TestTrue(TEXT("at the size asked"), Brush.ImageSize.X == 220.0f && Brush.ImageSize.Y == 220.0f);
	}
	const FString Empty = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("NoEmblem"));
	IFileManager::Get().MakeDirectory(*Empty, true);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Empty, false, true); };
	AddExpectedMessage(TEXT("the emblem is not shown"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FSlateBrush Missing;
	TestFalse(TEXT("a directory without the emblem gives no brush"),
		AcUiBrandImage::MakeEmblemBrush(Empty, 220.0f, Missing));

	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	const UImage* Emblem = Find<UImage>(*Screen, TEXT("PreWorldEmblem"));
	TestTrue(TEXT("the screen shows the emblem on its vellum plate"), Emblem != nullptr &&
		Cast<UTexture2D>(Emblem->GetBrush().GetResourceObject()) != nullptr &&
		IsShown(*Screen, TEXT("PreWorldEmblemPlate")) && Find<UAcUiPage>(*Screen, TEXT("PreWorldEmblemPlate")) != nullptr);
	return true;
}

/** The brightest 8-bit grey (the red channel) inside each calibration symbol, left to right. */
static TArray<TSharedPtr<FJsonValue>> SampleCalibrationSymbols(const UAcPreWorldScreen& Screen,
	TConstArrayView<FColor> Pixels, const FIntPoint& Size)
{
	TArray<TSharedPtr<FJsonValue>> Greys;
	for (int32 Index = 0; ; ++Index)
	{
		const UWidget* Symbol = Screen.WidgetTree->FindWidget(FName(*FString::Printf(TEXT("PreWorldCalibrationSymbol%d"), Index)));
		if (!Symbol)
		{
			break;
		}
		const FGeometry& Geometry = Symbol->GetCachedGeometry();
		const FVector2D Min = Geometry.GetAbsolutePosition();
		const FVector2D Max = Min + Geometry.GetAbsoluteSize();
		int32 Brightest = 0;
		for (int32 Y = FMath::Clamp(FMath::FloorToInt(Min.Y), 0, Size.Y); Y < FMath::Clamp(FMath::CeilToInt(Max.Y), 0, Size.Y); ++Y)
		{
			for (int32 X = FMath::Clamp(FMath::FloorToInt(Min.X), 0, Size.X); X < FMath::Clamp(FMath::CeilToInt(Max.X), 0, Size.X); ++X)
			{
				Brightest = FMath::Max<int32>(Brightest, Pixels[Y * Size.X + X].R);
			}
		}
		Greys.Add(MakeShared<FJsonValueNumber>(Brightest));
	}
	return Greys;
}

// Every state the screen draws paints in both contrasts, and the contrast reaches the pre-world.
// Each frame's CRC is logged: a change that must not alter the screen (a split, a refactor) is
// proven by the same CRCs before and after on the same machine.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldPaintsEachStateTest,
	"Mattekar.UI.PreWorld.PaintsEachStateInBothContrasts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldPaintsEachStateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("no renderer: nothing to paint"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetHighContrastOverride(PriorContrast);
		AcUiPresentation::SetTextScaleOverride(PriorTextScale);
	};
	AcUiPresentation::SetTextScaleOverride(1.0f);

	struct FState
	{
		const TCHAR* Name;
		TFunction<void(UAcPreWorldScreen&, UAcPreWorldDomain*&)> Enter;
	};
	auto Page = [](int32 Index)
	{
		return [Index](UAcPreWorldScreen& Screen, UAcPreWorldDomain*&) { Click(Screen, PageButtons[Index]); };
	};
	const FState States[] = {
		{TEXT("waiting-for-service"), [](UAcPreWorldScreen&, UAcPreWorldDomain*&) {}},
		{TEXT("roster"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*& Domain)
			{
				Domain = FAcUiModelTestAccess::MakePreWorldDomain();
				PublishRoster(*Domain->GetModel());
				Screen.SetPreWorldDomain(Domain);
			}},
		{TEXT("delete-confirmation"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*&)
			{
				Click(Screen, TEXT("PreWorldDelete"));
			}},
		{TEXT("stale"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*& Domain)
			{
				Click(Screen, TEXT("PreWorldCancelDelete"));
				PublishRoster(*Domain->GetModel(), AC_PREWORLD_MODE_CHARACTER_LIST, true);
			}},
		{TEXT("entering"), [](UAcPreWorldScreen&, UAcPreWorldDomain*& Domain)
			{
				FAcUiModelTestAccess::SetPreWorldOperation(*Domain->GetModel(), EAcPreWorldOperationStatus::Pending,
					TEXT("Entering the world..."));
				PublishRoster(*Domain->GetModel(), AC_PREWORLD_MODE_ENTERING);
			}},
		{TEXT("unavailable"), [](UAcPreWorldScreen&, UAcPreWorldDomain*& Domain)
			{
				FAcUiModelTestAccess::SetPreWorldOperation(*Domain->GetModel(), EAcPreWorldOperationStatus::Idle,
					FString());
				FAcUiModelTestAccess::SetPreWorldTransport(*Domain->GetModel(), true,
					EAcPreWorldPresentationMode::Unavailable, TEXT("Your characters are unavailable right now."), true);
			}},
		{TEXT("disconnected"), [](UAcPreWorldScreen&, UAcPreWorldDomain*& Domain)
			{
				FAcUiModelTestAccess::SetPreWorldTransport(*Domain->GetModel(), false,
					EAcPreWorldPresentationMode::Disconnected, TEXT("Reconnecting to the game..."), true);
			}},
		{TEXT("waiting-for-roster"), [](UAcPreWorldScreen&, UAcPreWorldDomain*& Domain)
			{
				FAcUiModelTestAccess::SetPreWorldTransport(*Domain->GetModel(), true,
					EAcPreWorldPresentationMode::CharacterList, FString(), false);
			}},
		{TEXT("creation-page-0"), [](UAcPreWorldScreen&, UAcPreWorldDomain*& Domain)
			{
				PublishSkillDefinitions(*Domain);
				OpenCreation(*Domain->GetModel());
			}},
		{TEXT("creation-page-1"), Page(1)},
		{TEXT("creation-page-2"), Page(2)},
		// #2155: a skill locked by the heritage selected (the detail says why it can't be lowered), a skill
		// trained by its raise button, and a collapsed section.
		{TEXT("creation-skills-locked"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*&)
			{
				Click(Screen, TEXT("CreationSkill2"));
			}},
		{TEXT("creation-skills-trained"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*&)
			{
				Click(Screen, TEXT("CreationSkill0Raise"));
			}},
		{TEXT("creation-skills-collapsed"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*&)
			{
				if (UAcUiSection* Section = Find<UAcUiSection>(Screen, TEXT("CreationSectionUnusableUntrained")))
				{
					Section->Toggle();
				}
			}},
		{TEXT("creation-page-3"), Page(3)},
		// #2156: the Appearance page's pickers from the art's colours; the Gear Knight first (no nose, mouth or
		// clothing), then a human with swatches under each colour row and stops under each shade row.
		{TEXT("creation-appearance-gear"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*& Domain)
			{
				// A fresh creator: the skills states left a proposal in flight that no client will answer.
				Domain = FAcUiModelTestAccess::MakePreWorldDomain();
				PublishSkillDefinitions(*Domain);
				Screen.SetPreWorldDomain(Domain);
				OpenAppearance(*Domain->GetModel(), 6u);
				FAcPreWorldScreenTestAccess::SetAppearance(Screen, MakeAppearance(3, 6));
				Click(Screen, PageButtons[0]);
				Click(Screen, PageButtons[3]);
			}},
		{TEXT("creation-appearance-pickers"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*& Domain)
			{
				OpenAppearance(*Domain->GetModel());
				FAcPreWorldScreenTestAccess::SetAppearance(Screen, MakeAppearance());
				Click(Screen, PageButtons[0]);
				Click(Screen, PageButtons[3]);
			}},
		{TEXT("creation-page-4"), Page(4)},
		{TEXT("creation-page-5"), Page(5)},
		// ADR 0020 optimistic draft: a heritage click shows at once, and the profession page's dependents keep
		// their last values, arrows off, until the client's refit arrives (here it never does: no bridge).
		{TEXT("creation-identity-pending"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*&)
			{
				Click(Screen, PageButtons[1]);
				Screen.AdjustCreationField(EAcPreWorldCreationField::Heritage, 0, 1);
			}},
		// #1961 part 2, last: the calibration hides the frame. The three ends of the Brightness range.
		{TEXT("calibration-minus1"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*& Domain)
			{
				PublishRoster(*Domain->GetModel());
				Screen.OpenBrightnessCalibration();
				Screen.SetBrightnessCalibrationValue(-1.0f);
			}},
		{TEXT("calibration-0"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*&)
			{
				Screen.SetBrightnessCalibrationValue(0.0f);
			}},
		{TEXT("calibration-plus1"), [](UAcPreWorldScreen& Screen, UAcPreWorldDomain*&)
			{
				Screen.SetBrightnessCalibrationValue(1.0f);
			}},
	};

	FFramePainter Painter(FIntPoint(1920, 1080));
	TMap<FString, uint32> NormalCrcs;
	const FString PreviewDir = CVarAcUiPreWorldPreviewDir.GetValueOnGameThread();
	TArray<TSharedPtr<FJsonValue>> PreviewEntries;
	if (!PreviewDir.IsEmpty())
	{
		IFileManager::Get().MakeDirectory(*PreviewDir, true);
	}
	// The checked passes at Text Scale 1.0; with the preview CVar set, each contrast again at 1.5 for the packet.
	struct FPass
	{
		bool bHighContrast = false;
		float TextScale = 1.0f;
	};
	TArray<FPass> Passes = {FPass{false, 1.0f}, FPass{true, 1.0f}};
	if (!PreviewDir.IsEmpty())
	{
		Passes.Add(FPass{false, 1.5f});
		Passes.Add(FPass{true, 1.5f});
	}
	for (const FPass& Pass : Passes)
	{
		// Colours are resolved as the widgets are built, so each pass builds its own screen.
		AcUiPresentation::SetHighContrastOverride(Pass.bHighContrast);
		AcUiPresentation::SetTextScaleOverride(Pass.TextScale);
		const bool bChecked = Pass.TextScale == 1.0f;
		const FString Variant = FString(Pass.bHighContrast ? TEXT("high") : TEXT("normal")) +
			(bChecked ? TEXT("") : TEXT("_text150"));
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
		if (Screen == nullptr)
		{
			return false;
		}
		ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
		UAcPreWorldDomain* Domain = nullptr;
		for (const FState& State : States)
		{
			State.Enter(*Screen, Domain);
			// The frame follows the viewport a paint after the first, and the creator's context column is fitted
			// a paint after it shows (a tick's change paints on the next frame), so paint until it settles.
			TArray<FColor> Pixels;
			uint32 Crc = 0;
			uint32 PreviousCrc = 0;
			bool bSettled = false;
			int32 Paints = 0;
			for (int32 Paint = 0; Paint < 8 && !bSettled; ++Paint)
			{
				++Paints;
				Pixels.Reset();
				if (!Painter.Paint(Viewport, Pixels))
				{
					AddError(FString::Printf(TEXT("%s (%s) did not paint"), State.Name, *Variant));
					break;
				}
				Crc = FCrc::MemCrc32(Pixels.GetData(), Pixels.Num() * sizeof(FColor));
				bSettled = Paint > 1 && Crc == PreviousCrc;
				PreviousCrc = Crc;
			}
			TestTrue(FString::Printf(TEXT("%s (%s) settles"), State.Name, *Variant), bSettled);
			AddInfo(FString::Printf(TEXT("pre-world %s %s crc=%08x paints=%d"), State.Name, *Variant, Crc, Paints));
			if (!PreviewDir.IsEmpty() && bSettled)
			{
				TArray<TSharedPtr<FJsonValue>> Files;
				for (const FString& File : SavePreWorldPreview(PreviewDir,
					FString::Printf(TEXT("%s_%s"), State.Name, *Variant), *Screen, Pixels, Painter.Size))
				{
					Files.Add(MakeShared<FJsonValueString>(File));
				}
				const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("state"), State.Name);
				Entry->SetStringField(TEXT("variant"), Variant);
				Entry->SetStringField(TEXT("crc"), FString::Printf(TEXT("%08x"), Crc));
				Entry->SetArrayField(TEXT("files"), Files);
				if (Screen->IsBrightnessCalibrationOpen())
				{
					// What each symbol painted: its brightest 8-bit grey, beside the level it was given.
					Entry->SetStringField(TEXT("calibration"), Screen->DescribeBrightnessCalibration());
					Entry->SetArrayField(TEXT("symbol_greys"), SampleCalibrationSymbols(*Screen, Pixels, Painter.Size));
				}
				PreviewEntries.Add(MakeShared<FJsonValueObject>(Entry));
			}
			if (!bChecked)
			{
				continue;
			}
			if (!Pass.bHighContrast)
			{
				NormalCrcs.Add(State.Name, Crc);
			}
			else if (const uint32* Normal = NormalCrcs.Find(State.Name))
			{
				TestNotEqual(FString::Printf(TEXT("%s differs in high contrast"), State.Name), Crc, *Normal);
			}
		}
	}
	if (!PreviewDir.IsEmpty())
	{
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetArrayField(TEXT("frames"), PreviewEntries);
		FString Json;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Json);
		FJsonSerializer::Serialize(Root, Writer);
		FFileHelper::SaveStringToFile(Json, *(PreviewDir / TEXT("preworld_preview.json")));
		AddInfo(FString::Printf(TEXT("pre-world preview written to %s"), *PreviewDir));
	}
	return true;
}

// The pre-world's worst case: a 1280x720 frame at UI Scale 1.25 and Text Scale 1.5, the creator asking to
// create with unused attributes (#2078). Every action's label stays on one line inside its button (the
// kit's label-fit rule), and the layout gives the create action the room it needs: its label paints no
// smaller than at Text Scale 1.0 on the same screen, and at least three quarters of its siblings' height.
// The page's choice rows and the preview's controls show, and nothing on the screen is cut off. Each page
// tab's label paints whole inside its tab, and every tab lies inside the frame (#2073: the kit's strip
// compresses and then wraps whole tabs rather than shrinking a label). The sizes each label paints at are
// logged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldWorstCaseLabelsFitTest,
	"Mattekar.UI.PreWorld.WorstCaseLabelsFit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldWorstCaseLabelsFitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted label checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FNoStaleScrollWarning NoStaleScroll(*this);
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	const TCHAR* const Actions[] = {TEXT("CreationRandomize"), TEXT("CreationConfirmAttributes"), TEXT("CreationCancel")};
	const auto Inside = [](const FSlateRect& Inner, const FGeometry& Outer)
	{
		const FVector2D Min = FVector2D(Outer.GetAbsolutePosition());
		const FVector2D Max = Min + FVector2D(Outer.GetAbsoluteSize());
		return Inner.Left >= Min.X - 0.5 && Inner.Right <= Max.X + 0.5 && Inner.Top >= Min.Y - 0.5 &&
			Inner.Bottom <= Max.Y + 0.5;
	};
	const auto RectOf = [](const FGeometry& Geometry)
	{
		const FVector2D Min = FVector2D(Geometry.GetAbsolutePosition());
		return FSlateRect(Min, Min + FVector2D(Geometry.GetAbsoluteSize()));
	};
	// Each action's painted label height, keyed by the action's name.
	TMap<FString, int32> HeightAtDefault;
	TMap<FString, int32> HeightAtLarge;
	for (const float TextScale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(TextScale);
		const bool bLarge = TextScale > 1.0f;
		TMap<FString, int32>& Heights = bLarge ? HeightAtLarge : HeightAtDefault;
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
		if (Screen == nullptr)
		{
			return false;
		}
		ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		PublishRoster(*Domain->GetModel());
		Screen->SetPreWorldDomain(Domain);
		OpenCreation(*Domain->GetModel(), 10u);
		if (UEditableTextBox* Name = Find<UEditableTextBox>(*Screen, TEXT("CreationName")))
		{
			Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Aldric")));
		}
		// Randomize shows only on Appearance (#8259).
		Click(*Screen, PageButtons[3]);
		FFramePainter Painter(FIntPoint(1280, 720));
		Painter.Scale = 1.25f;
		TArray<FColor> Pixels;
		// The frame follows the viewport a paint after the first, the context column a paint after that.
		for (int32 Paint = 0; Paint < 6; ++Paint)
		{
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		}
		TestTrue(TEXT("the creator asks to create with unused attributes"),
			IsShown(*Screen, TEXT("CreationConfirmAttributes")) && !IsShown(*Screen, TEXT("CreationSubmit")));
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Screen->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		TestFalse(FString::Printf(TEXT("Text Scale %.1f: the text check read every run"), TextScale), bTruncated);
		for (const FAcUiTextRun& Run : Runs)
		{
			TestEqual(FString::Printf(TEXT("Text Scale %.1f: '%s' is not cut off"), TextScale, *Run.Text), Run.OverflowPx, 0);
		}
		for (const TCHAR* Name : Actions)
		{
			const UAcUiButton* Button = Find<UAcUiButton>(*Screen, Name);
			if (!TestNotNull(FString::Printf(TEXT("%s is a kit button"), Name), Button))
			{
				continue;
			}
			const FString Label = Button->GetLabel().ToString();
			const FAcUiTextRun* Run = Runs.FindByPredicate([&Label](const FAcUiTextRun& Each) { return Each.Text == Label; });
			if (!TestNotNull(FString::Printf(TEXT("%s's label is painted"), Name), Run))
			{
				continue;
			}
			const FGeometry& Geometry = Button->GetCachedGeometry();
			TestTrue(FString::Printf(TEXT("%s: its label lies inside the button"), Name), Inside(FSlateRect(
				Run->RectPx.Min.X, Run->RectPx.Min.Y, Run->RectPx.Max.X, Run->RectPx.Max.Y), Geometry));
			Heights.Add(Name, Run->RectPx.Height());
			AddInfo(FString::Printf(TEXT("Text Scale %.1f: %s '%s' paints %dx%d px in a %.0fx%.0f px button"), TextScale,
				Name, *Label, Run->RectPx.Width(), Run->RectPx.Height(), Geometry.GetAbsoluteSize().X,
				Geometry.GetAbsoluteSize().Y));
		}
		// Each page tab's label paints whole inside its tab (kit tabs never shrink a label: short of room the
		// strip compresses, then wraps whole tabs), and every tab lies inside the frame's row.
		const UWidget* PreWorldRoot = Find<UWidget>(*Screen, TEXT("PreWorldRoot"));
		for (int32 Page = 0; Page < static_cast<int32>(UE_ARRAY_COUNT(PageButtons)); ++Page)
		{
			const UButton* Tab = Find<UButton>(*Screen, PageButtons[Page]);
			const UAcUiTabStrip* Strip = Find<UAcUiTabStrip>(*Screen, TEXT("PreWorldCreationNav"));
			if (!TestNotNull(FString::Printf(TEXT("%s is a tab"), PageButtons[Page]), Tab) || Strip == nullptr)
			{
				continue;
			}
			const FString Label = Strip->GetLabels()[Page].ToString();
			const FGeometry& Geometry = Tab->GetCachedGeometry();
			const FAcUiTextRun* Run = Runs.FindByPredicate([&Label, &Geometry, &Inside](const FAcUiTextRun& Each)
			{
				return Each.Text == Label && Inside(FSlateRect(Each.RectPx.Min.X, Each.RectPx.Min.Y, Each.RectPx.Max.X,
					Each.RectPx.Max.Y), Geometry);
			});
			TestNotNull(FString::Printf(TEXT("Text Scale %.1f: %s's label '%s' paints inside its tab"), TextScale,
				PageButtons[Page], *Label), Run);
			TestTrue(FString::Printf(TEXT("Text Scale %.1f: %s lies inside the frame"), TextScale, PageButtons[Page]),
				PreWorldRoot != nullptr && Geometry.GetLocalSize().X > 1.0 &&
				Inside(RectOf(Geometry), PreWorldRoot->GetCachedGeometry()));
			if (Run != nullptr)
			{
				AddInfo(FString::Printf(TEXT("Text Scale %.1f: %s '%s' paints %dx%d px in a %.0fx%.0f px tab at (%.0f, %.0f)"),
					TextScale, PageButtons[Page], *Label, Run->RectPx.Width(), Run->RectPx.Height(),
					Geometry.GetAbsoluteSize().X, Geometry.GetAbsoluteSize().Y, Geometry.GetAbsolutePosition().X,
					Geometry.GetAbsolutePosition().Y));
			}
		}
		if (!bLarge)
		{
			continue;
		}
		// The first page's two choice rows show whole, without scrolling.
		Click(*Screen, PageButtons[0]);
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		}
		const UWidget* Scroll = Find<UWidget>(*Screen, TEXT("PreWorldRosterScroll"));
		for (const TCHAR* Row : {TEXT("CreationHeritageRow"), TEXT("CreationGenderRow")})
		{
			const UWidget* RowWidget = Find<UWidget>(*Screen, Row);
			TestTrue(FString::Printf(TEXT("%s shows whole"), Row), Scroll && RowWidget &&
				RowWidget->GetCachedGeometry().GetLocalSize().Y > 1.0 &&
				Inside(RectOf(RowWidget->GetCachedGeometry()), Scroll->GetCachedGeometry()));
		}
		// The preview and its controls fit the context column.
		const UWidget* Column = Find<UWidget>(*Screen, TEXT("PreWorldPreviewColumn"));
		const UWidget* PreviewControls = Find<UWidget>(*Screen, TEXT("PreWorldPreviewControls"));
		TestTrue(TEXT("the preview's controls show inside the context column"), IsShown(*Screen, TEXT("PreWorldPreviewBlock")) &&
			Column && PreviewControls &&
			Inside(RectOf(PreviewControls->GetCachedGeometry()), Column->GetCachedGeometry()));
		const FString PreviewDir = CVarAcUiPreWorldPreviewDir.GetValueOnGameThread();
		if (!PreviewDir.IsEmpty())
		{
			IFileManager::Get().MakeDirectory(*PreviewDir, true);
			SavePreWorldPreview(PreviewDir, TEXT("worst-case_1280x720_ui125_text150"), *Screen, Pixels, Painter.Size);
		}
		// #2155: the Skills page at the worst case, a skill selected: nothing on it is cut off either.
		PublishSkillDefinitions(*Domain);
		Click(*Screen, PageButtons[2]);
		Click(*Screen, TEXT("CreationSkill3"));
		for (int32 Paint = 0; Paint < 6; ++Paint)
		{
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		}
		TArray<FAcUiTextRun> SkillRuns;
		bool bSkillsTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Screen->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, SkillRuns, bSkillsTruncated);
		}
		for (const FAcUiTextRun& Run : SkillRuns)
		{
			TestEqual(FString::Printf(TEXT("the Skills page at the worst case: '%s' is not cut off"), *Run.Text),
				Run.OverflowPx, 0);
		}
		// #2192: the column is short here, so the detail box sits beside the list, in the context column, and the
		// list keeps the whole controls column: it has room for its header and four rows; the detail box has room for
		// its title and three lines of its text, and ends above the actions.
		const UWidget* SkillList = Find<UWidget>(*Screen, TEXT("PreWorldRosterScroll"));
		const UWidget* SkillHeader = Find<UWidget>(*Screen, TEXT("CreationSkillHeader"));
		const UWidget* SkillDetail = Find<UWidget>(*Screen, TEXT("CreationSkillDetail"));
		const UWidget* DetailText = Find<UWidget>(*Screen, TEXT("CreationSkillDetailText"));
		const UWidget* ContextColumn = Find<UWidget>(*Screen, TEXT("PreWorldPreviewColumn"));
		const UWidget* CreatorActions = Find<UWidget>(*Screen, TEXT("PreWorldCreationActions"));
		if (TestTrue(TEXT("the Skills page's list, its header, the detail box and the actions are laid out"),
			SkillList && SkillHeader && SkillDetail && DetailText && ContextColumn && CreatorActions &&
			SkillHeader->GetCachedGeometry().GetLocalSize().Y > 1.0))
		{
			const double ListHeight = SkillList->GetCachedGeometry().GetLocalSize().Y;
			const double HeaderHeight = SkillHeader->GetCachedGeometry().GetLocalSize().Y;
			const double DetailHeight = SkillDetail->GetCachedGeometry().GetLocalSize().Y;
			const double LineHeight = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->GetMaxCharacterHeight(
				AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell));
			AddInfo(FString::Printf(TEXT("Skills page at the worst case: list %.0f, header row %.0f, detail %.0f, "
				"controls column %.0f, body line %.0f"), ListHeight, HeaderHeight, DetailHeight,
				Find<UWidget>(*Screen, TEXT("PreWorldControlsColumn"))->GetCachedGeometry().GetLocalSize().Y, LineHeight));
			TestTrue(TEXT("the detail box sits beside the list, in the context column"), Inside(
				RectOf(SkillDetail->GetCachedGeometry()), ContextColumn->GetCachedGeometry()));
			TestFalse(TEXT("the preview gives way to it"), IsShown(*Screen, TEXT("PreWorldPreviewBlock")));
			TestFalse(TEXT("and the name field leaves the page"), IsShown(*Screen, TEXT("CreationName")));
			TestFalse(TEXT("the screen's title leaves the short frame"), IsShown(*Screen, TEXT("PreWorldTitle")));
			TestTrue(FString::Printf(TEXT("the list has room for its header and four rows (%.0f, header row %.0f)"),
				ListHeight, HeaderHeight), ListHeight >= HeaderHeight * 5.0);
			TestTrue(FString::Printf(TEXT("the detail box has room for its title and three lines (%.0f, line %.0f)"),
				DetailHeight, LineHeight), DetailHeight >= LineHeight * 4.0);
			const FSlateRect Detail = RectOf(SkillDetail->GetCachedGeometry());
			TestTrue(TEXT("the detail box ends above the actions"),
				Detail.Bottom <= RectOf(CreatorActions->GetCachedGeometry()).Top + 0.5);
		}
		if (!PreviewDir.IsEmpty())
		{
			SavePreWorldPreview(PreviewDir, TEXT("worst-case_1280x720_ui125_text150_skills"), *Screen, Pixels, Painter.Size);
		}
		// #2156: the Appearance page with its swatches and stops at the worst case: nothing on it is cut off.
		OpenAppearance(*Domain->GetModel());
		FAcPreWorldScreenTestAccess::SetAppearance(*Screen, MakeAppearance());
		Click(*Screen, PageButtons[0]);
		Click(*Screen, PageButtons[3]);
		for (int32 Paint = 0; Paint < 6; ++Paint)
		{
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		}
		TestNotNull(TEXT("the Appearance page shows its swatches at the worst case"),
			Find<UWidget>(*Screen, TEXT("CreationSkinShadeStop29")));
		TArray<FAcUiTextRun> AppearanceRuns;
		bool bAppearanceTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Screen->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, AppearanceRuns, bAppearanceTruncated);
		}
		for (const FAcUiTextRun& Run : AppearanceRuns)
		{
			TestEqual(FString::Printf(TEXT("the Appearance page at the worst case: '%s' is not cut off"), *Run.Text),
				Run.OverflowPx, 0);
		}
		if (!PreviewDir.IsEmpty())
		{
			SavePreWorldPreview(PreviewDir, TEXT("worst-case_1280x720_ui125_text150_appearance"), *Screen, Pixels,
				Painter.Size);
		}
	}
	// The readable floor for the create action at the worst case.
	const TCHAR* const Create = TEXT("CreationConfirmAttributes");
	if (HeightAtLarge.Contains(Create) && HeightAtDefault.Contains(Create))
	{
		const int32 Large = HeightAtLarge[Create];
		TestTrue(FString::Printf(TEXT("the create action's label (%d px) is no smaller than at Text Scale 1.0 (%d px)"), Large,
			HeightAtDefault[Create]), Large >= HeightAtDefault[Create]);
		for (const TCHAR* Sibling : {TEXT("CreationRandomize"), TEXT("CreationCancel")})
		{
			if (const int32* SiblingHeight = HeightAtLarge.Find(Sibling))
			{
				TestTrue(FString::Printf(TEXT("the create action's label (%d px) is at least 3/4 of %s's (%d px)"), Large,
					Sibling, *SiblingHeight), Large * 4 >= *SiblingHeight * 3);
			}
		}
	}
	return true;
}

// Review 13 (P2) and review 15: the lore page gets what the reference passages (the Aluvian's and the Sho's)
// need plus a line, and the art keeps the rest. On a 1280x720 screen (the engine's DPI curve scales it by
// 2/3: a 1920x1080 layout) at Text Scale 1.5, a passage of the reference's length shows whole, without a
// scroll bar; one five times as long scrolls inside the same page; and the illustration keeps one height
// whatever the passage, so nothing above the lore (the town map's markers) moves from one choice to the next.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldLoreFitsTest,
	"Mattekar.UI.PreWorld.LoreFitsWithoutScrolling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldLoreFitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted lore checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FNoStaleScrollWarning NoStaleScroll(*this);
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	AcUiPresentation::SetTextScaleOverride(1.5f);
	const FString Long = FString::Join(TArray<FString>{ReferenceLore, ReferenceLore, ReferenceLore, ReferenceLore,
		ReferenceLore}, TEXT(" "));
	struct FCase
	{
		const TCHAR* Name;
		const FString* Lore;
		bool bScrolls;
	};
	float ArtHeights[2] = {-1.0f, -1.0f};
	int32 CaseIndex = 0;
	for (const FCase& Case : {FCase{TEXT("reference"), &ReferenceLore, false}, FCase{TEXT("long"), &Long, true}})
	{
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
		if (Screen == nullptr)
		{
			return false;
		}
		ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		PublishRoster(*Domain->GetModel());
		Screen->SetPreWorldDomain(Domain);
		OpenCreation(*Domain->GetModel());
		FAcPreWorldScreenTestAccess::ShowLore(*Screen, TEXT("Gharu'ndim"), *Case.Lore, {ReferenceLore});
		FFramePainter Painter(FIntPoint(1280, 720));
		Painter.Scale = 1280.0f / 1920.0f;
		TArray<FColor> Pixels;
		// The frame follows the viewport a paint after the first, the column a paint after that, and the lore's
		// measured budget a paint after it wraps.
		for (int32 Paint = 0; Paint < 8; ++Paint)
		{
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		}
		const UScrollBox* Scroll = Find<UScrollBox>(*Screen, TEXT("PreWorldLoreScroll"));
		const USizeBox* Illustration = Find<USizeBox>(*Screen, TEXT("PreWorldIllustrationFrame"));
		const UWidget* Column = Find<UWidget>(*Screen, TEXT("PreWorldPreviewColumn"));
		if (!TestNotNull(TEXT("the lore scrolls in a scroll box"), Scroll) ||
			!TestNotNull(TEXT("the illustration has its frame"), Illustration) || !TestNotNull(TEXT("the column"), Column))
		{
			continue;
		}
		const float Overflow = Scroll->GetScrollOffsetOfEnd();
		const float ArtHeight = Illustration->GetHeightOverride();
		ArtHeights[CaseIndex++] = ArtHeight;
		const float ColumnHeight = static_cast<float>(Column->GetCachedGeometry().GetLocalSize().Y);
		AddInfo(FString::Printf(TEXT("%s lore: column %.0f, illustration %.0f, lore overflow %.1f"), Case.Name,
			ColumnHeight, ArtHeight, Overflow));
		AddInfo(FAcPreWorldScreenTestAccess::DescribeLoreBudget(*Screen));
		TestTrue(TEXT("the illustration keeps more than its floor"), ArtHeight > 160.5f);
		if (!Case.bScrolls)
		{
			TestTrue(FString::Printf(TEXT("the reference lore shows whole, without a scroll bar (overflow %.1f)"), Overflow),
				Overflow <= 0.5f);
		}
		else
		{
			TestTrue(TEXT("the long lore scrolls"), Overflow > 0.5f);
		}
		const FString PreviewDir = CVarAcUiPreWorldPreviewDir.GetValueOnGameThread();
		if (!PreviewDir.IsEmpty())
		{
			IFileManager::Get().MakeDirectory(*PreviewDir, true);
			SavePreWorldPreview(PreviewDir, FString::Printf(TEXT("lore-%s_1280x720_text150"), Case.Name), *Screen,
				Pixels, Painter.Size);
		}
	}
	TestTrue(FString::Printf(TEXT("the illustration holds one height whatever the passage (%.1f, %.1f)"), ArtHeights[0],
		ArtHeights[1]), ArtHeights[0] > 0.0f && FMath::IsNearlyEqual(ArtHeights[0], ArtHeights[1], 0.5f));
	return true;
}

// #2163 review: the lore page shrank to the illustration's width (the context column was centred in its share,
// so it took its widest child's width). It takes the column's whole share instead, at either screen size and
// Text Scale, and its prose wraps inside the scroll box (no horizontal overflow, #2158).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldLoreTakesColumnWidthTest,
	"Mattekar.UI.PreWorld.LoreTakesColumnWidth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldLoreTakesColumnWidthTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted lore checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FNoStaleScrollWarning NoStaleScroll(*this);
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	const FString Long = FString::Join(TArray<FString>{ReferenceLore, ReferenceLore, ReferenceLore}, TEXT(" "));
	for (const FIntPoint ScreenSize : {FIntPoint(1280, 720), FIntPoint(1920, 1080)})
	{
		for (const float TextScale : {1.0f, 1.5f})
		{
			AcUiPresentation::SetTextScaleOverride(TextScale);
			FHudLayoutTestViewport Viewport;
			UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
			if (!Screen)
			{
				return false;
			}
			ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
			UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
			PublishRoster(*Domain->GetModel());
			Screen->SetPreWorldDomain(Domain);
			OpenCreation(*Domain->GetModel());
			FAcPreWorldScreenTestAccess::ShowLore(*Screen, TEXT("Viamontian"), Long, {ReferenceLore});
			TArray<FColor> Pixels;
			// The window first shows small (a PIE window, a restored window), then at its size: the prose
			// wrapped narrow must not hold the page narrow once the window grows.
			FFramePainter Small(FIntPoint(ScreenSize.X / 2, ScreenSize.Y / 2));
			Small.Scale = static_cast<float>(ScreenSize.X / 2) / 1920.0f;
			for (int32 Paint = 0; Paint < 4; ++Paint)
			{
				Pixels.Reset();
				Small.Paint(Viewport, Pixels);
			}
			FFramePainter Painter(ScreenSize);
			// The engine's DPI curve lays a 1280x720 screen out as 1920x1080 scaled by 2/3.
			Painter.Scale = static_cast<float>(ScreenSize.X) / 1920.0f;
			for (int32 Paint = 0; Paint < 8; ++Paint)
			{
				Pixels.Reset();
				Painter.Paint(Viewport, Pixels);
			}
			const UWidget* Content = Find<UWidget>(*Screen, TEXT("PreWorldMainContent"));
			const UWidget* Column = Find<UWidget>(*Screen, TEXT("PreWorldPreviewColumn"));
			const UWidget* Lore = Find<UWidget>(*Screen, TEXT("PreWorldLorePanel"));
			const UWidget* Scroll = Find<UWidget>(*Screen, TEXT("PreWorldLoreScroll"));
			const UWidget* Text = Find<UWidget>(*Screen, TEXT("PreWorldLoreText"));
			if (!TestTrue(TEXT("the creator's context column and its lore page"), Content && Column && Lore && Scroll && Text))
			{
				continue;
			}
			const float ContentWidth = static_cast<float>(Content->GetCachedGeometry().GetLocalSize().X);
			const float ColumnWidth = static_cast<float>(Column->GetCachedGeometry().GetLocalSize().X);
			const float LoreWidth = static_cast<float>(Lore->GetCachedGeometry().GetLocalSize().X);
			const float ScrollWidth = static_cast<float>(Scroll->GetCachedGeometry().GetLocalSize().X);
			const float TextWidth = static_cast<float>(Text->GetCachedGeometry().GetLocalSize().X);
			const FString Where = FString::Printf(TEXT("%dx%d at Text Scale %.1f (content %.0f, column %.0f, lore %.0f, ")
				TEXT("scroll %.0f, text %.0f)"), ScreenSize.X, ScreenSize.Y, TextScale, ContentWidth, ColumnWidth,
				LoreWidth, ScrollWidth, TextWidth);
			AddInfo(Where);
			// The controls and the context share the page equally (both Fill), the controls less their 12-unit gap:
			// a column sized by its contents instead would follow whatever its prose last wrapped at.
			TestTrue(TEXT("the context column takes its whole share of the page, ") + Where,
				ColumnWidth >= (ContentWidth - 12.0f) * 0.5f - 1.0f);
			TestTrue(TEXT("the lore page fills the column, ") + Where, LoreWidth >= ColumnWidth - 1.0f);
			TestTrue(TEXT("its prose wraps inside the scroll box, ") + Where,
				TextWidth > 1.0f && TextWidth <= ScrollWidth + 0.5f);
		}
	}
	return true;
}

// Review 15: left drags on the creator were taken by the world. The screen counts as HUD over the whole
// viewport, so world input (the camera orbit's raw capture, the client overlay) leaves its presses alone;
// and a left press, move and release routed through the widgets under the pointer (Slate's tunnel, then
// bubble, then the captor) turns the preview a full turn per width, and a press on the lore's bar scrolls it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldLeftDragReachesPreviewAndLoreTest,
	"Mattekar.UI.PreWorld.LeftDragReachesPreviewAndLore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldLeftDragReachesPreviewAndLoreTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the pointer routing checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FNoStaleScrollWarning NoStaleScroll(*this);
	const FString Long = FString::Join(TArray<FString>{ReferenceLore, ReferenceLore, ReferenceLore, ReferenceLore},
		TEXT(" "));
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishRoster(*Domain->GetModel());
	Screen->SetPreWorldDomain(Domain);
	OpenCreation(*Domain->GetModel());
	FFramePainter Painter(FIntPoint(1920, 1080));
	const auto Settle = [&Painter, &Viewport]()
	{
		TArray<FColor> Pixels;
		for (int32 Paint = 0; Paint < 6; ++Paint)
		{
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		}
	};

	// The preview (the Skills page shows it).
	Click(*Screen, PageButtons[2]);
	Settle();
	const UWidget* PreviewImage = Find<UWidget>(*Screen, TEXT("PreWorldCreationPreview"));
	if (TestNotNull(TEXT("the preview image"), PreviewImage))
	{
		const FGeometry& Geometry = PreviewImage->GetCachedGeometry();
		const FVector2D Centre = FVector2D(Geometry.GetAbsolutePosition()) + FVector2D(Geometry.GetAbsoluteSize()) * 0.5;
		TestTrue(TEXT("the world sees the screen as HUD over the preview"), UAcHudPanel::IsPointerOverHud(Centre));
		const float Width = static_cast<float>(Geometry.GetLocalSize().X);
		const float YawBefore = Domain->GetPreviewYawDegrees();
		const FVector2D Travel = FVector2D(Geometry.LocalToAbsolute(FVector2D(Width * 0.25, 0.0))) -
			FVector2D(Geometry.LocalToAbsolute(FVector2D::ZeroVector));
		TestTrue(TEXT("a left drag on the preview is taken"), RouteLeftDrag(*Screen, Centre, Travel));
		const float Turned = AcPreWorldNormalizePreviewYaw(YawBefore - Domain->GetPreviewYawDegrees());
		TestTrue(FString::Printf(TEXT("a quarter of the width turns the figure a quarter turn (%.1f deg)"), Turned),
			FMath::IsNearlyEqual(Turned, 90.0f, 0.5f));
	}

	// The lore's scroll bar, on a passage too long for its page.
	Click(*Screen, PageButtons[0]);
	FAcPreWorldScreenTestAccess::ShowLore(*Screen, TEXT("Umbraen"), Long, {ReferenceLore});
	Settle();
	UScrollBox* Scroll = Find<UScrollBox>(*Screen, TEXT("PreWorldLoreScroll"));
	const TSharedPtr<SWidget> Bar = Scroll ? FindSlateDescendant(Scroll->TakeWidget(), TEXT("SScrollBar")) : nullptr;
	if (TestTrue(TEXT("the long lore shows its scroll bar"), Bar.IsValid() && Scroll->GetScrollOffsetOfEnd() > 0.5f))
	{
		const FGeometry& Geometry = Bar->GetPaintSpaceGeometry();
		// Low on the bar's track, below the thumb at rest at the top (hover, which the thumb's own drag reads,
		// is Slate's application state and not reachable here: a press on the track pages the lore there).
		const FVector2D Grab = FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize().X * 0.5,
			Geometry.GetLocalSize().Y * 0.8)));
		TestTrue(TEXT("the world sees the screen as HUD over the lore's bar"), UAcHudPanel::IsPointerOverHud(Grab));
		TestTrue(TEXT("a left press on the lore's bar is taken"), RouteLeftDrag(*Screen, Grab, FVector2D(0.0, 20.0)));
		AddInfo(FString::Printf(TEXT("lore scrolled to %.1f of %.1f"), Scroll->GetScrollOffset(),
			Scroll->GetScrollOffsetOfEnd()));
		TestTrue(TEXT("the press scrolls the lore"), Scroll->GetScrollOffset() > 0.5f);
	}

	Screen->RemoveFromParent();
	TestFalse(TEXT("gone, the screen no longer blocks the world"), UAcHudPanel::IsPointerOverHud(FVector2D(960.0, 540.0)));
	return true;
}

// #10495: character select opens on the whole figure, and the player's own zoom goes with them from one character to
// the next.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSelectZoomTest,
	"Mattekar.UI.PreWorld.SelectOpensOnTheWholeFigure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSelectZoomTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	using namespace AcCharacterSceneFraming;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	const auto ShowRoster = [&Model, Screen](uint32 Selected)
	{
		FAcUiModelTestAccess::SetPreWorldRoster(Model, AC_PREWORLD_MODE_CHARACTER_LIST, Selected, 5u,
			{MakeIdentity(AldricGid, TEXT("Aldric"), 0, false), MakeIdentity(BrennaGid, TEXT("Brenna"), 1, false)});
		FAcPreWorldScreenTestAccess::Tick(*Screen);
		return FAcPreWorldScreenTestAccess::SelectCloseness(*Screen);
	};
	Screen->SetPreWorldDomain(Domain);
	TestEqual(TEXT("the list opens on the whole figure"), ShowRoster(AldricGid), FullFigure);
	FAcPreWorldScreenTestAccess::ZoomSelected(*Screen, 2.0f * ZoomNotch);
	TestEqual(TEXT("the wheel brings the camera in"), ShowRoster(AldricGid), 2.0f * ZoomNotch);
	TestEqual(TEXT("the next character is seen from as near"), ShowRoster(BrennaGid), 2.0f * ZoomNotch);
	OpenCreation(Model);
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	TestEqual(TEXT("after the creator the list opens anew"), ShowRoster(AldricGid), FullFigure);
	Screen->RemoveFromParent();
	return true;
}

// #1793: the roster, the delete confirmation, every creation page and the brightness calibration read as player copy (ADR 0046
// section 9): no hex ids, developer notes or protocol words such as "native client", the advisory
// jargon and all-caps rules included. The tooltips of the name field and the roster actions are
// checked too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldTextCheckCleanTest,
	"Mattekar.UI.PreWorld.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	FFramePainter Painter(FIntPoint(1920, 1080));
	const auto Report = [this](const FString& When, const FString& Text, const TArray<FAcUiTextFinding>& Findings)
	{
		for (const FAcUiTextFinding& Finding : Findings)
		{
			// The roster's brand wordmark and its PROJECT kicker are a display-face title, which section 9 excepts.
			if (Finding.Rule == FName(TEXT("all_caps")) &&
				(Finding.Match == TEXT("MATTEKAR") || Finding.Match == TEXT("PROJECT")))
			{
				continue;
			}
			AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), *When, *Text,
				*Finding.Rule.ToString(), *Finding.Match));
		}
	};
	const auto Check = [&](const TCHAR* When, const TCHAR* Expected)
	{
		TArray<FColor> Pixels;
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			Painter.Paint(Viewport, Pixels);
		}
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Screen->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		bool bSawExpected = false;
		for (const FAcUiTextRun& Run : Runs)
		{
			bSawExpected |= Run.Text.Contains(Expected);
			Report(When, Run.Text, Run.Findings);
			// Nothing is cut off: a label too long for its button shrinks to fit (the kit's label-fit rule), and
			// so does the wordmark in its column (#2074).
			TestEqual(FString::Printf(TEXT("%s: '%s' is not cut off"), When, *Run.Text), Run.OverflowPx, 0);
		}
		TestTrue(FString::Printf(TEXT("%s: the check read '%s' (%d runs)"), When, Expected, Runs.Num()),
			bSawExpected);
	};

	// The waiting states read on the Codex block (the status line is hidden with the controls).
	Check(TEXT("waiting for the game"), TEXT("Waiting for the game..."));
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	FAcPreWorldIdentityValue Cora = MakeIdentity(0x50000003u, TEXT("Cora"), 2, false);
	Cora.bSoftDeleted = true;
	Cora.bEnterEligible = false;
	Cora.bDeleteEligible = false;
	FAcUiModelTestAccess::SetPreWorldRoster(Model, AC_PREWORLD_MODE_CHARACTER_LIST, AldricGid, 5u,
		{MakeIdentity(AldricGid, TEXT("Aldric"), 0, false), MakeIdentity(BrennaGid, TEXT("Brenna"), 1, true), Cora});
	Screen->SetPreWorldDomain(Domain);
	Check(TEXT("roster"), TEXT("Scheduled for deletion"));
	Click(*Screen, TEXT("PreWorldDelete"));
	Check(TEXT("delete confirmation"), TEXT("Delete Aldric?"));
	Click(*Screen, TEXT("PreWorldCancelDelete"));
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Pending, TEXT("Entering the world..."));
	PublishRoster(Model, AC_PREWORLD_MODE_ENTERING);
	Check(TEXT("entering"), TEXT("Entering the world..."));
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Idle, FString());
	FAcUiModelTestAccess::SetPreWorldTransport(Model, true, EAcPreWorldPresentationMode::Unavailable,
		TEXT("Your characters are unavailable right now."), true);
	Check(TEXT("unavailable"), TEXT("Your characters are unavailable right now."));
	FAcUiModelTestAccess::SetPreWorldTransport(Model, false, EAcPreWorldPresentationMode::Disconnected,
		TEXT("Reconnecting to the game..."), true);
	Check(TEXT("disconnected"), TEXT("Reconnecting to the game..."));
	FAcUiModelTestAccess::SetPreWorldTransport(Model, true, EAcPreWorldPresentationMode::CharacterList, FString(), false);
	Check(TEXT("waiting for the roster"), TEXT("Loading your characters..."));
	PublishRoster(Model, AC_PREWORLD_MODE_CREATING);
	Check(TEXT("creation loading"), TEXT("Loading character creation"));
	OpenCreation(Model);
	Check(TEXT("creation, unnamed"), TEXT("Unnamed - Aluvian, Male, Bow Hunter"));
	if (UEditableTextBox* Name = Find<UEditableTextBox>(*Screen, TEXT("CreationName")))
	{
		Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Aldric")));
	}
	Check(TEXT("creation, named"), TEXT("Aldric - Aluvian, Male, Bow Hunter"));
	for (int32 Page = 1; Page < static_cast<int32>(UE_ARRAY_COUNT(PageButtons)); ++Page)
	{
		Click(*Screen, PageButtons[Page]);
		Check(PageButtons[Page], TEXT("Aldric - Aluvian"));
	}
	for (const TCHAR* Widget : {TEXT("CreationName"), TEXT("PreWorldCreate"), TEXT("PreWorldDelete")})
	{
		const FString Tip = UAcTooltipWidget::GetText(Find<UWidget>(*Screen, Widget)).ToString();
		TestFalse(FString::Printf(TEXT("%s has a tooltip"), Widget), Tip.IsEmpty());
		TArray<FAcUiTextFinding> Findings;
		AcUiTextCheck::FindLeaks(Tip, Findings);
		Report(FString::Printf(TEXT("%s tooltip"), Widget), Tip, Findings);
	}

	// At Text Scale 1.5 nothing is cut off either: the roster, the delete prompt and the creator's first page.
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.5f);
	Click(*Screen, PageButtons[0]);
	Check(TEXT("Text Scale 1.5, creation"), TEXT("Aldric - Aluvian"));
	PublishRoster(Model);
	Check(TEXT("Text Scale 1.5, roster"), TEXT("Enter World"));
	Click(*Screen, TEXT("PreWorldDelete"));
	Check(TEXT("Text Scale 1.5, delete confirmation"), TEXT("Delete Aldric?"));
	Click(*Screen, TEXT("PreWorldCancelDelete"));
	Screen->OpenBrightnessCalibration();
	Check(TEXT("Text Scale 1.5, brightness calibration"), TEXT("Adjust until the darkest symbol is barely visible."));
	Screen->AnswerBrightnessCalibration(false);
	AcUiPresentation::SetTextScaleOverride(1.0f);
	// The brightness calibration (#1961 part 2), and its Skip tooltip.
	Screen->OpenBrightnessCalibration();
	Check(TEXT("brightness calibration"), TEXT("Adjust until the darkest symbol is barely visible."));
	{
		const FString Tip = UAcTooltipWidget::GetText(Find<UWidget>(*Screen, TEXT("PreWorldCalibrationSkip"))).ToString();
		TestFalse(TEXT("Skip has a tooltip"), Tip.IsEmpty());
		TArray<FAcUiTextFinding> Findings;
		AcUiTextCheck::FindLeaks(Tip, Findings);
		Report(TEXT("Skip tooltip"), Tip, Findings);
	}
	Screen->AnswerBrightnessCalibration(false);
	return true;
}

// Leaving a Game world at the roster closes the hidden client so it is not stranded; stopping PIE
// or closing the editor never does, so the client survives for the next PIE session (#2080).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldTeardownClosesClientOnlyOnGameExitTest,
	"Mattekar.UI.PreWorld.TeardownClosesClientOnlyOnGameExit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldTeardownClosesClientOnlyOnGameExitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel* Model = Domain->GetModel();
	if (!TestNotNull(TEXT("the domain has a model"), Model))
	{
		return false;
	}
	FAcUiModelTestAccess::SetPreWorldRoster(*Model, AC_PREWORLD_MODE_CHARACTER_LIST, 0u, 11u, {}, false,
		AC_PREWORLD_AVAILABLE_CREATE | AC_PREWORLD_AVAILABLE_DELETE | AC_PREWORLD_AVAILABLE_SHUTDOWN);
	TestTrue(TEXT("leaving the game at the roster closes the client"),
		FAcUiModelTestAccess::PreWorldClosesClientOnTeardown(*Domain, EWorldType::Game));
	TestFalse(TEXT("stopping PIE at the roster keeps the client"),
		FAcUiModelTestAccess::PreWorldClosesClientOnTeardown(*Domain, EWorldType::PIE));
	TestFalse(TEXT("closing the editor keeps the client"),
		FAcUiModelTestAccess::PreWorldClosesClientOnTeardown(*Domain, EWorldType::Editor));

	FAcUiModelTestAccess::SetPreWorldTransport(*Model, false, EAcPreWorldPresentationMode::Disconnected,
		TEXT("Bridge disconnected."), false);
	TestFalse(TEXT("with no bridge a game exit sends nothing"),
		FAcUiModelTestAccess::PreWorldClosesClientOnTeardown(*Domain, EWorldType::Game));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
