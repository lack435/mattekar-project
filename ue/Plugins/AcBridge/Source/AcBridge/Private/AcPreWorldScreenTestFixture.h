#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldArt.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldScreen.h"
#include "AcAppearanceEditor.h"
#include "AcCharacterCreateStage.h"
#include "AcCharacterScreenLoading.h"
#include "AcCharacterSelectStage.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Input/Events.h"
#include "Layout/ArrangedChildren.h"
#include "Widgets/SWidget.h"
#include "HAL/ThreadSafeCounter.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "UObject/StrongObjectPtr.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"
#include "Util/AcConsoleVariableOverride.h"
#include "Kit/AcUiKitChrome.h"

// ADR 0046 P3-28: the pre-world screen's builders, driven offscreen. The screen is presented on a
// game viewport overlay the test owns (FHudLayoutTestViewport) with a domain that has no bridge,
// whose model the test fills as the bridge's snapshots would; clicks broadcast the controls' own
// OnClicked. A test world has no local player, so the screen's SetUserFocus calls each report that
// they cannot focus, and the screen builds through the test access rather than CreateWidget's
// player-context initialization. No pre-world art is installed here: art-dependent blocks stay
// collapsed, as they do on a machine without the imported art.

struct FAcPreWorldScreenTestAccess
{
	/** What CreateWidget runs for a widget with a player: build the layout and the first refresh. */
	static void Initialize(UAcPreWorldScreen& Screen) { Screen.NativeOnInitialized(); }
	/** One frame of the screen's own tick, which a painted frame does not run. */
	static void Tick(UAcPreWorldScreen& Screen) { Screen.NativeTick(Screen.GetCachedGeometry(), 1.0f / 60.0f); }
	static const UAcCharacterCreateStage* GetCreateStage(const UAcPreWorldScreen& Screen) { return Screen.CreateStage; }
	/** What a model change runs. */
	static void Refresh(UAcPreWorldScreen& Screen) { Screen.Refresh(); }
	/** The town whose marker held the keyboard, which a rebuild of the map gives it back to. */
	static void RememberTownMarker(UAcPreWorldScreen& Screen, int32 StartArea) { Screen.FocusedStartArea = StartArea; }
	static int32 GetRememberedTownMarker(const UAcPreWorldScreen& Screen) { return Screen.FocusedStartArea; }
	static bool MayTurnFigureFrom(const UAcPreWorldScreen& Screen, const FVector2D& Position)
	{
		return Screen.MayTurnFigureFrom(Position);
	}
	static float SelectFigureFraction(const UAcPreWorldScreen& Screen)
	{
		return Screen.SelectStage ? Screen.SelectStage->GetFigureFraction() : 0.0f;
	}
	static float SelectCloseness(const UAcPreWorldScreen& Screen) { return Screen.SelectCloseness; }
	static void ZoomSelected(UAcPreWorldScreen& Screen, float Nearer) { Screen.ZoomSelected(Nearer); }
	static float SelectHeadCover(const UAcPreWorldScreen& Screen)
	{
		return Screen.SelectStage ? Screen.SelectStage->GetHeadCover() : 0.0f;
	}
	static float SelectFootCover(const UAcPreWorldScreen& Screen)
	{
		return Screen.SelectStage ? Screen.SelectStage->GetFootCover() : 0.0f;
	}
	/** What the stage up says of a place on its way, as the scene has it; the next model change clears it. */
	static void SayOnTheWay(UAcPreWorldScreen& Screen, const FText& Words)
	{
		(Screen.CreateStage->IsShown() ? Screen.CreateStage->GetLoading() : Screen.SelectStage->GetLoading()).Say(Words);
	}
	/** The rows the creator's panels show of these. */
	static TArray<FAcPreWorldCreationChoiceRow> ShortenCreateRows(const TArray<FAcPreWorldCreationChoiceRow>& Rows, uint32 Heritage)
	{
		return UAcPreWorldScreen::ShortenCreateRows(Rows, Heritage);
	}
	/** A mouse button going down anywhere on the screen, as the screen sees it first. */
	static void PressScene(UAcPreWorldScreen& Screen)
	{
		Screen.NativeOnPreviewMouseButtonDown(FGeometry(), FPointerEvent());
	}
	static const UAcAppearanceEditor* GetAppearanceEditor(const UAcPreWorldScreen& Screen) { return Screen.AppearanceEditor; }
	static int32 StepperCount(const UAcPreWorldScreen& Screen)
	{
		return Screen.AppearanceEditor ? Screen.AppearanceEditor->GetLaidOutCount() : 0;
	}
	/** The appearance colours the pickers paint from, as the art's v2 manifest would give them (#2156). */
	static void SetAppearance(UAcPreWorldScreen& Screen, TSharedPtr<const FAcPreWorldArtAppearance> Appearance)
	{
		Screen.AppearanceOverride = MoveTemp(Appearance);
	}
	/**
	 * The heritage page's context as the imported art shows it (no art is installed here): the
	 * illustration over a lore page with this passage. The next model change hides them again.
	 */
	static FString DescribeLoreBudget(UAcPreWorldScreen& Screen)
	{
		const float Budget = Screen.MeasureLoreBudget();
		return FString::Printf(TEXT("budget %.1f ref %.1f panel %.1f text %.1f scrollw %.1f textw %.1f font %.1f"), Budget,
			Screen.CachedReferenceLoreHeight, Screen.LorePanel->GetDesiredSize().Y, Screen.LoreText->GetDesiredSize().Y,
			Screen.LoreScroll->GetCachedGeometry().GetLocalSize().X, Screen.LoreText->GetCachedGeometry().GetLocalSize().X,
			Screen.LoreText->GetFont().Size);
	}
	static void ShowLore(UAcPreWorldScreen& Screen, const FString& Title, const FString& Lore,
		const TArray<FString>& ReferencePassages = {})
	{
		Screen.ReferenceLoreOverride = ReferencePassages;
		Screen.CachedReferenceLoreKey.Reset();
		Screen.IllustrationBlock->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Screen.PreviewBlock->SetVisibility(ESlateVisibility::Collapsed);
		Screen.LorePanel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Screen.LoreTitleText->SetText(FText::FromString(Title));
		Screen.LoreText->SetText(FText::FromString(Lore));
		// As RefreshCreationContext asks when it shows a lore page (#2475 S3).
		Screen.RequestLayoutSettle();
	}
};

namespace AcPreWorldScreenTests
{
	/** The old character screens while it lives, for a test of their layout. */
	struct FOldScreens
	{
		FOldScreens() { Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("0")); }
		~FOldScreens() { Switch.Restore(); }
		FAcConsoleVariableOverride Switch;
	};

	constexpr uint32 AldricGid = 0x50000001u;
	constexpr uint32 BrennaGid = 0x50000002u;

	/** The creator's page tabs, by the names tooling reaches them by (the kit strip's tabs). */
	inline const TCHAR* const PageButtons[] = {TEXT("PreWorldCreationNav/Tab0"), TEXT("PreWorldCreationNav/Tab1"),
		TEXT("PreWorldCreationNav/Tab2"), TEXT("PreWorldCreationNav/Tab3"), TEXT("PreWorldCreationNav/Tab4"),
		TEXT("PreWorldCreationNav/Tab5")};

	inline FAcPreWorldIdentityValue MakeIdentity(uint32 Gid, const TCHAR* Name, int32 Order, bool bDeletedSet)
	{
		FAcPreWorldIdentityValue Identity;
		Identity.Gid = Gid;
		Identity.RawName = Name;
		Identity.DisplayName = Name;
		Identity.RosterOrder = Order;
		Identity.NativeSlot = Order;
		Identity.bEnterEligible = !bDeletedSet;
		Identity.bDeleteEligible = !bDeletedSet;
		Identity.bDeletedSet = bDeletedSet;
		return Identity;
	}

	/** Two characters: Aldric, who can be entered and deleted, and Brenna, already deleted. */
	inline void PublishRoster(UAcPreWorldModel& Model, uint32 Mode = AC_PREWORLD_MODE_CHARACTER_LIST, bool bStale = false)
	{
		FAcUiModelTestAccess::SetPreWorldRoster(Model, Mode, AldricGid, 5u,
			{MakeIdentity(AldricGid, TEXT("Aldric"), 0, false), MakeIdentity(BrennaGid, TEXT("Brenna"), 1, true)},
			bStale);
	}

	inline FAcPreWorldCreationOptionState MakeOption(uint32 Kind, uint32 NativeIndex, uint32 Heritage, uint32 Gender,
		const TCHAR* Label)
	{
		FAcPreWorldCreationOptionState Option;
		Option.Kind = Kind;
		Option.NativeIndex = NativeIndex;
		Option.HeritageKey = Heritage;
		Option.GenderKey = Gender;
		Option.Flags = AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID;
		Option.Label = Label;
		return Option;
	}

	/**
	 * The creator open on a small catalog and a draft that uses it: two heritages and two genders (so
	 * page 0's arrows are live), one profession, four skills, no appearance choices. The skills, with 12 of
	 * 50 credits left: Axe untrained (train 6, specialize 10 in all), Bow trained, Arcane Lore trained for
	 * free by the heritage ({0, 2}: locked at trained), Life Magic untrained but unusable so (minimum class
	 * 2 in SkillDefinitions; train 16, more than is left).
	 */
	/** The creator on its first page; with RemainingAttributeCredits, it asks to create with unused attributes. */
	inline void OpenCreation(UAcPreWorldModel& Model, uint32 RemainingAttributeCredits = 0u)
	{
		PublishRoster(Model, AC_PREWORLD_MODE_CREATING);
		FAcPreWorldCreationCatalogState Catalog;
		Catalog.bValid = true;
		Catalog.bComplete = true;
		Catalog.Options = {
			MakeOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 1u, 1u, 0u, TEXT("Aluvian")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_HERITAGE, 2u, 2u, 0u, TEXT("Gharu'ndim")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_GENDER, 1u, 1u, 1u, TEXT("Male")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_GENDER, 2u, 1u, 2u, TEXT("Female")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_TEMPLATE, 0u, 1u, 0u, TEXT("Bow Hunter")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_SKILL, 0u, 0u, 0u, TEXT("Axe")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_SKILL, 1u, 0u, 0u, TEXT("Bow")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_SKILL, 2u, 0u, 0u, TEXT("Arcane Lore")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_SKILL, 3u, 0u, 0u, TEXT("Life Magic")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_SKILL, 2u, 1u, 0u, TEXT("Arcane Lore")),
			MakeOption(AC_PREWORLD_CREATION_OPTION_START_AREA, 0u, 0u, 0u, TEXT("Holtburg"))};
		// Each skill's trained cost and specialized total, as the bridge publishes them (value0, value1).
		const int32 SkillCosts[5][2] = {{6, 10}, {6, 12}, {4, 6}, {16, 30}, {0, 2}};
		for (int32 Skill = 0; Skill < 5; ++Skill)
		{
			FAcPreWorldCreationOptionState& Option = Catalog.Options[5 + Skill];
			Option.Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID | AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
			Option.Value0 = SkillCosts[Skill][0];
			Option.Value1 = SkillCosts[Skill][1];
		}
		Catalog.Options[9].Flags |= AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT;
		FAcPreWorldCreationStateState State;
		State.bValid = true;
		State.bComplete = true;
		State.TotalAttributeCredits = 330u;
		State.TotalSkillCredits = 50u;
		State.RemainingSkillCredits = 12u;
		State.RemainingAttributeCredits = RemainingAttributeCredits;
		AcPreWorldCreationProposal& Echo = State.Echo;
		Echo.heritage_key = 1u;
		Echo.gender_key = 1u;
		Echo.template_index = 0;
		Echo.start_area = 0u;
		for (int32* Index : {&Echo.eyes_index, &Echo.nose_index, &Echo.mouth_index, &Echo.hair_color_index,
			&Echo.eye_color_index, &Echo.hair_style_index, &Echo.headgear_style_index, &Echo.headgear_color_index,
			&Echo.shirt_style_index, &Echo.shirt_color_index, &Echo.trousers_style_index,
			&Echo.trousers_color_index, &Echo.footwear_style_index, &Echo.footwear_color_index})
		{
			*Index = -1;
		}
		Echo.skin_shade = 0.25f;
		Echo.hair_shade = 0.5f;
		for (int32 Attribute = 0; Attribute < 6; ++Attribute)
		{
			Echo.attributes[Attribute] = 10u + 20u * static_cast<uint32>(Attribute);
		}
		Echo.skill_count = 4u;
		Echo.skill_levels[0] = 1u;
		Echo.skill_levels[1] = 2u;
		Echo.skill_levels[2] = 2u;
		Echo.skill_levels[3] = 1u;
		FAcUiModelTestAccess::SetPreWorldCreation(Model, MoveTemp(Catalog), MoveTemp(State));
	}

	/** A set of Count stops, each a distinct grey ramp step tinted by Tint (so every stop is told apart). */
	inline TArray<FColor> MakeStops(int32 Count, uint8 Tint)
	{
		TArray<FColor> Stops;
		for (int32 Stop = 0; Stop < Count; ++Stop)
		{
			Stops.Add(FColor(Tint, static_cast<uint8>(Stop * 8), static_cast<uint8>(255 - Stop * 8)));
		}
		return Stops;
	}

	/**
	 * The creator on OpenCreation's draft with appearance choices for (1, 1): four eyes, three hair colours, two eye
	 * colours, one named shirt in two colours. The draft wears the third eyes, the second hair colour at shade
	 * 0.5, the first eye colour and the shirt's second colour at shade 0.9.
	 */
	inline void OpenAppearance(UAcPreWorldModel& Model, uint32 HeritageKey = 1u)
	{
		OpenCreation(Model);
		FAcPreWorldCreationCatalogState Catalog = Model.GetCreationCatalog();
		FAcPreWorldCreationStateState State = Model.GetCreationState();
		for (uint32 Index = 0u; Index < 4u; ++Index)
		{
			Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_EYES, Index, HeritageKey, 1u, TEXT("")));
		}
		for (uint32 Index = 0u; Index < 3u; ++Index)
		{
			Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_HAIR_COLOR, Index, HeritageKey, 1u, TEXT("")));
		}
		for (uint32 Index = 0u; Index < 2u; ++Index)
		{
			Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_EYE_COLOR, Index, HeritageKey, 1u, TEXT("")));
			Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR, Index, HeritageKey, 1u, TEXT("")));
		}
		Catalog.Options.Add(MakeOption(AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE, 0u, HeritageKey, 1u, TEXT("Tunic")));
		for (FAcPreWorldCreationOptionState& Option : Catalog.Options)
		{
			if (Option.Label.IsEmpty())
			{
				Option.Flags &= ~AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID;
			}
		}
		AcPreWorldCreationProposal& Echo = State.Echo;
		Echo.heritage_key = HeritageKey;
		Echo.eyes_index = 2;
		Echo.hair_color_index = 1;
		Echo.hair_shade = 0.5f;
		Echo.eye_color_index = 0;
		Echo.shirt_style_index = 0;
		Echo.shirt_color_index = 1;
		Echo.shirt_shade = 0.9f;
		Echo.skin_shade = 0.25f;
		FAcUiModelTestAccess::SetPreWorldCreation(Model, MoveTemp(Catalog), MoveTemp(State));
	}

	/** The art's colours for (HeritageKey, 1): a 30-stop skin, HairColors 13-stop hair colours, two eyes, a 4-stop shirt. */
	inline TSharedPtr<const FAcPreWorldArtAppearance> MakeAppearance(int32 HairColors = 3, int32 HeritageKey = 1)
	{
		TSharedPtr<FAcPreWorldArtAppearance> Appearance = MakeShared<FAcPreWorldArtAppearance>();
		FAcPreWorldArtAppearanceBody Body;
		Body.HeritageKey = HeritageKey;
		Body.GenderKey = 1;
		Body.SkinSet = 0x0F000001u;
		Appearance->SetPaletteSet(Body.SkinSet, MakeStops(30, 10));
		for (int32 Hair = 0; Hair < HairColors; ++Hair)
		{
			const uint32 SetId = 0x0F000010u + static_cast<uint32>(Hair);
			Appearance->SetPaletteSet(SetId, MakeStops(13, static_cast<uint8>(40 + Hair * 40)));
			Body.HairColorSets.Add(SetId);
		}
		Appearance->SetPalette(0x04000001u, FColor(10, 120, 200));
		Appearance->SetPalette(0x04000002u, FColor(90, 60, 20));
		Body.EyeColorPalettes = {0x04000001u, 0x04000002u};
		Appearance->SetPaletteSet(0x0F000020u, MakeStops(4, 200));
		Appearance->SetPaletteSet(0x0F000021u, MakeStops(4, 220));
		// headgear, shirt, trousers, footwear: one shirt whose colours are listed second-set first.
		Body.ClothingStyles[1].Add({0x0F000021u, 0x0F000020u});
		Appearance->AddBody(MoveTemp(Body));
		return Appearance;
	}

	/** The catalog definitions of OpenCreation's four skills (the Character domain's in play), for their scores. */
	inline void PublishSkillDefinitions(UAcPreWorldDomain& Domain)
	{
		const auto Make = [](const TCHAR* Name, uint32 Attribute1, uint32 Attribute2, uint32 Divisor, uint32 MinimumLevel,
			const TCHAR* Description)
		{
			FAcCharacterCatalogEntry Definition;
			Definition.Name = Name;
			Definition.Description = Description;
			Definition.FormulaX = 1u;
			Definition.Attribute1 = Attribute1;
			Definition.FormulaY = Attribute2 != 0u ? 1u : 0u;
			Definition.Attribute2 = Attribute2;
			Definition.FormulaDivisor = Divisor;
			Definition.MinimumLevel = MinimumLevel;
			return Definition;
		};
		TMap<uint32, FAcCharacterCatalogEntry> Definitions;
		Definitions.Add(0u, Make(TEXT("Axe"), 1u, 4u, 3u, 1u, TEXT("Helps you fight with axes.")));
		Definitions.Add(1u, Make(TEXT("Bow"), 4u, 0u, 2u, 1u, TEXT("Helps you fight with bows.")));
		Definitions.Add(2u, Make(TEXT("Arcane Lore"), 5u, 0u, 3u, 1u,
			TEXT("Allows you to activate the magical power of certain weapons and armor.")));
		Definitions.Add(3u, Make(TEXT("Life Magic"), 5u, 6u, 4u, 2u,
			TEXT("Allows you to transfer vital energy and cast magical protections and vulnerabilities.")));
		FAcUiModelTestAccess::SetPreWorldSkillDefinitions(Domain, MoveTemp(Definitions));
	}

	/** The screen, built as CreateWidget builds it for a player, and on the owned viewport. */
	inline UAcPreWorldScreen* MakeScreen(FAutomationTestBase& Test, FHudLayoutTestViewport& Viewport)
	{
		UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
		if (!Test.TestNotNull(TEXT("the pre-world screen is created"), Screen))
		{
			return nullptr;
		}
		FAcPreWorldScreenTestAccess::Initialize(*Screen);
		Screen->AddToViewport(0);
		return Screen;
	}

	/** A widget by the name tooling finds it by: a tree widget's own, or `<Composite>/<Control>` (a page tab). */
	template <typename WidgetType>
	WidgetType* Find(const UAcPreWorldScreen& Screen, const TCHAR* Name)
	{
		return Cast<WidgetType>(AcUiKitChrome::Resolve(*Screen.WidgetTree, nullptr, Name));
	}

	/** A panel's children by name, in order ("?" for a missing panel). */
	inline FString ChildNames(const UAcPreWorldScreen& Screen, const TCHAR* Panel)
	{
		const UPanelWidget* Found = Find<UPanelWidget>(Screen, Panel);
		if (Found == nullptr)
		{
			return TEXT("?");
		}
		TArray<FString> Names;
		for (const UWidget* Child : Found->GetAllChildren())
		{
			Names.Add(Child != nullptr ? Child->GetName() : TEXT("null"));
		}
		return FString::Join(Names, TEXT(","));
	}

	inline int32 ChildCount(const UAcPreWorldScreen& Screen, const TCHAR* Panel)
	{
		const UPanelWidget* Found = Find<UPanelWidget>(Screen, Panel);
		return Found != nullptr ? Found->GetChildrenCount() : -1;
	}

	inline FString TextOf(const UAcPreWorldScreen& Screen, const TCHAR* Name)
	{
		const UTextBlock* Text = Find<UTextBlock>(Screen, Name);
		return Text != nullptr ? Text->GetText().ToString() : TEXT("?");
	}

	/** The widget's own visibility, not its parents'. */
	inline bool IsShown(const UAcPreWorldScreen& Screen, const TCHAR* Name)
	{
		const UWidget* Widget = Find<UWidget>(Screen, Name);
		return Widget != nullptr && Widget->GetVisibility() != ESlateVisibility::Collapsed &&
			Widget->GetVisibility() != ESlateVisibility::Hidden;
	}

	inline bool IsEnabled(const UAcPreWorldScreen& Screen, const TCHAR* Name)
	{
		const UWidget* Widget = Find<UWidget>(Screen, Name);
		return Widget != nullptr && Widget->GetIsEnabled();
	}

	inline void Click(const UAcPreWorldScreen& Screen, const TCHAR* Name)
	{
		if (UButton* Button = Find<UButton>(Screen, Name))
		{
			Button->OnClicked.Broadcast();
		}
	}

	/** A heritage passage of retail's length (the Gharu'ndim's), the lore budget's reference in tests. */
	inline const FString ReferenceLore = TEXT("Desert-dwellers who prefer knowledge and trade to war and bloodshed, ")
		TEXT("the Gharu'ndim are an eminently honorable, formal culture, but they also have a reputation for being ")
		TEXT("somewhat distant and proud. Of all the peoples of Dereth, they are the most drawn to the mysteries of magic.");

	/** The first descendant of Root (itself included) whose Slate type is Type, e.g. SScrollBar. */
	inline TSharedPtr<SWidget> FindSlateDescendant(const TSharedRef<SWidget>& Root, FName Type)
	{
		if (Root->GetType() == Type)
		{
			return Root;
		}
		FChildren* Children = Root->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindSlateDescendant(Children->GetChildAt(Index), Type))
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** The widgets under Point, root first, each with its painted geometry, as Slate's hit test finds them. */
	inline void CollectWidgetsUnder(const FArrangedWidget& Arranged, const FVector2D& Point, TArray<FArrangedWidget>& OutPath)
	{
		OutPath.Add(Arranged);
		FArrangedChildren Children(EVisibility::All);
		Arranged.Widget->ArrangeChildren(Arranged.Geometry, Children);
		// Later children paint on top: the topmost one under the point is the one hit.
		for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
		{
			const FArrangedWidget& Child = Children[Index];
			if (Child.Widget->GetVisibility().IsVisible() && Child.Geometry.IsUnderLocation(Point))
			{
				CollectWidgetsUnder(Child, Point, OutPath);
				return;
			}
		}
	}

	inline FPointerEvent LeftPointer(const FVector2D& At, const FVector2D& From, bool bDown)
	{
		TSet<FKey> Pressed;
		if (bDown)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0u, At, From, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	}

	/**
	 * A left press at From, a move by Travel and a release, routed as Slate routes them: the press tunnels
	 * root to leaf (OnPreviewMouseButtonDown) and bubbles leaf to root (OnMouseButtonDown) through the
	 * widgets under it, and the widget that captured the mouse takes the move and the release. True when a
	 * widget took the press and captured the mouse.
	 */
	inline bool RouteLeftDrag(const UAcPreWorldScreen& Screen, const FVector2D& From, const FVector2D& Travel)
	{
		const TSharedPtr<SWidget> Root = Screen.GetCachedWidget();
		if (!Root.IsValid())
		{
			return false;
		}
		TArray<FArrangedWidget> Path;
		CollectWidgetsUnder(FArrangedWidget(Root.ToSharedRef(), Root->GetPaintSpaceGeometry()), From, Path);
		const FPointerEvent Press = LeftPointer(From, From, true);
		FReply Reply = FReply::Unhandled();
		for (const FArrangedWidget& Arranged : Path)
		{
			Reply = Arranged.Widget->OnPreviewMouseButtonDown(Arranged.Geometry, Press);
			if (Reply.IsEventHandled())
			{
				break;
			}
		}
		for (int32 Index = Path.Num() - 1; !Reply.IsEventHandled() && Index >= 0; --Index)
		{
			Reply = Path[Index].Widget->OnMouseButtonDown(Path[Index].Geometry, Press);
		}
		const TSharedPtr<SWidget> Captor = Reply.GetMouseCaptor();
		if (!Reply.IsEventHandled() || !Captor.IsValid())
		{
			return false;
		}
		const FGeometry CaptorGeometry = Captor->GetPaintSpaceGeometry();
		// In steps, as a real drag arrives.
		constexpr int32 Steps = 4;
		FVector2D At = From;
		for (int32 Step = 1; Step <= Steps; ++Step)
		{
			const FVector2D Next = From + Travel * (static_cast<double>(Step) / Steps);
			Captor->OnMouseMove(CaptorGeometry, LeftPointer(Next, At, true));
			At = Next;
		}
		Captor->OnMouseButtonUp(CaptorGeometry, LeftPointer(At, At, false));
		return true;
	}

	/** Every SetUserFocus the screen makes reports that a test world has no local player to focus. */
	inline void ExpectNoPlayerFocus(FAutomationTestBase& Test)
	{
		Test.AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error,
			EAutomationExpectedMessageFlags::Contains, -1, false);
	}

	/**
	 * #2293: while alive, counts Slate's "Unable to scroll to descendant" (a scroll-into-view whose widget the
	 * scroll box no longer shows when it ticks); at the end of the test's scope there must have been none.
	 */
	class FNoStaleScrollWarning final : public FOutputDevice
	{
	public:
		explicit FNoStaleScrollWarning(FAutomationTestBase& InTest)
			: Test(InTest)
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FNoStaleScrollWarning() override
		{
			GLog->Flush();
			GLog->RemoveOutputDevice(this);
			Test.TestEqual(TEXT("no scroll-into-view asks for a widget its scroll box does not show"),
				Count.GetValue(), 0);
		}

		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

		virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			(void)Verbosity;
			static const FName SlateCategory(TEXT("LogSlate"));
			if (Category == SlateCategory && FCString::Strstr(Text, TEXT("Unable to scroll to descendant")) != nullptr)
			{
				Count.Increment();
			}
		}

	private:
		FAutomationTestBase& Test;
		FThreadSafeCounter Count;
	};

	/**
	 * Paints an owned overlay as PaintHudLayoutTestViewport does, but into one target reused for
	 * every frame of the run rather than a new one per paint (the run paints dozens of frames).
	 */
	struct FFramePainter
	{
		explicit FFramePainter(const FIntPoint& InSize)
			: Size(InSize)
			, Renderer(new FWidgetRenderer(true))
			, Target(FWidgetRenderer::CreateTargetFor(FVector2D(InSize), TF_Bilinear, true))
		{
		}

		~FFramePainter()
		{
			BeginCleanup(Renderer);
		}

		FFramePainter(const FFramePainter&) = delete;
		FFramePainter& operator=(const FFramePainter&) = delete;

		bool Paint(const FHudLayoutTestViewport& Viewport, TArray<FColor>& OutPixels)
		{
			if (!Target.IsValid())
			{
				return false;
			}
			Renderer->DrawWidget(Target.Get(), Viewport.Layer, Scale, FVector2D(Size), 0.0f);
			FlushRenderingCommands();
			FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
			return Resource != nullptr && Resource->ReadPixels(OutPixels) && OutPixels.Num() == Size.X * Size.Y;
		}

		FIntPoint Size;
		/** The frame's DPI scale (a UI Scale): Size is in pixels, the layout Size / Scale units. */
		float Scale = 1.0f;
		FWidgetRenderer* Renderer;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
