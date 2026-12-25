#pragma once

// Automation-test access to the character sheet (friended by UAcCharacterSheetWidget) and the
// character, title and housing data its tests show. Shared by the sheet's tests and its
// conformance test.

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterDomain.h"
#include "AcCharacterSheet.h"
#include "AcConfirmationFocusScope.h"
#include "AcCore/AcPlayerDescription.h"
#include "AcHousingDomain.h"
#include "AcMagicModel.h"
#include "AcRetailCharacterText.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiLevelFrame.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiRichTooltip.h"
#include "Kit/AcUiSection.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/UserWidget.h"
#include "Components/Border.h"
#include "Components/ProgressBar.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/SizeBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

struct FAcCharacterSheetWidgetTestAccess
{
	/**
	 * Before the sheet is built: it keeps its preferences in Section of the player's user config
	 * (a test's own section) and never flushes them to disk.
	 */
	static void UsePreferences(UAcCharacterSheetWidget& Sheet, const FString& Section)
	{
		Sheet.PreferencesSection = Section;
		Sheet.bFlushPreferences = false;
	}

	/** The title and housing models the subsystem would give the sheet, bound as NativeConstruct binds them. */
	static void SetTitleAndHousingModels(UAcCharacterSheetWidget& Sheet, UAcTitleModel* Titles,
		UAcHousingModel* Housing)
	{
		Sheet.TitleModel = Titles;
		Sheet.HousingModel = Housing;
		Titles->OnTitlesChanged.AddUniqueDynamic(&Sheet, &UAcCharacterSheetWidget::HandleTitleModelChanged);
		Housing->OnHousingChanged.AddUniqueDynamic(&Sheet, &UAcCharacterSheetWidget::HandleHousingModelChanged);
		Sheet.ApplyModel();
	}

	/** #8746: bind the inventory and magic models the Cantrips tab reads, as NativeConstruct binds them. */
	static void SetCantripsModels(UAcCharacterSheetWidget& Sheet, UAcUiInventoryModel* Inventory, UAcMagicModel* Magic)
	{
		if (Sheet.InventoryModel != nullptr)
		{
			Sheet.InventoryModel->OnInventoryChanged.RemoveDynamic(&Sheet,
				&UAcCharacterSheetWidget::HandleInventoryModelChanged);
			Sheet.InventoryModel->OnDetailChanged.RemoveDynamic(&Sheet,
				&UAcCharacterSheetWidget::HandleInventoryDetailChanged);
		}
		if (Sheet.MagicModel != nullptr)
		{
			Sheet.MagicModel->OnMagicChanged.RemoveDynamic(&Sheet,
				&UAcCharacterSheetWidget::HandleMagicModelChanged);
		}
		Sheet.InventoryModel = Inventory;
		Sheet.MagicModel = Magic;
		if (Inventory != nullptr)
		{
			Inventory->OnInventoryChanged.AddUniqueDynamic(&Sheet,
				&UAcCharacterSheetWidget::HandleInventoryModelChanged);
			Inventory->OnDetailChanged.AddUniqueDynamic(&Sheet,
				&UAcCharacterSheetWidget::HandleInventoryDetailChanged);
		}
		if (Magic != nullptr)
		{
			Magic->OnMagicChanged.AddUniqueDynamic(&Sheet,
				&UAcCharacterSheetWidget::HandleMagicModelChanged);
		}
		Sheet.MarkPageStale(EAcCharacterSheetTab::Cantrips);
		if (Sheet.bCharacterSheetOpen && Sheet.ActiveTab == EAcCharacterSheetTab::Cantrips)
		{
			Sheet.ShowActivePage();
		}
	}

	/** The shown tab's page (#2418: each tab is a page of its own). */
	static UVerticalBox* Content(const UAcCharacterSheetWidget& Sheet) { return Sheet.Content; }
	/** The Index'th row the shown tab shows, in order; null past them. */
	static UAcUiListRow* ShownRow(const UAcCharacterSheetWidget& Sheet, int32 Index)
	{
		const int32 Tab = static_cast<int32>(Sheet.ActiveTab);
		if (!Sheet.PageStates.IsValidIndex(Tab) || !Sheet.PageStates[Tab].ShownRows.IsValidIndex(Index))
		{
			return nullptr;
		}
		const TObjectPtr<UAcUiListRow>* Row = Sheet.RowPool.Find(Sheet.PageStates[Tab].ShownRows[Index]);
		return Row != nullptr ? Row->Get() : nullptr;
	}
	static UAcUiTextField* Search(const UAcCharacterSheetWidget& Sheet) { return Sheet.SearchBox; }
	static UScrollBox* Scroll(const UAcCharacterSheetWidget& Sheet) { return Sheet.ContentScroll; }
	static UWidget* FooterValue(const UAcCharacterSheetWidget& Sheet, int32 Line)
	{
		return Sheet.FooterValues.IsValidIndex(Line) ? Sheet.FooterValues[Line].Get() : nullptr;
	}
	static USizeBox* Frame(const UAcCharacterSheetWidget& Sheet) { return Sheet.Frame; }
	static bool IsAbandonPending(const UAcCharacterSheetWidget& Sheet) { return Sheet.IsAbandonPromptPending(); }
	static bool IsTrainPromptShown(const UAcCharacterSheetWidget& Sheet) { return Sheet.IsTrainPromptPending(); }
	static UAcUiConfirmation* TrainPrompt(const UAcCharacterSheetWidget& Sheet) { return Sheet.TrainPrompt; }
	static UAcUiConfirmation* AbandonPrompt(const UAcCharacterSheetWidget& Sheet) { return Sheet.AbandonPrompt; }
	static UAcUiStateBlock* State(const UAcCharacterSheetWidget& Sheet) { return Sheet.StateBlock; }
	static FText FooterText(const UAcCharacterSheetWidget& Sheet)
	{
		return Sheet.FooterText != nullptr ? Sheet.FooterText->GetText() : FText::GetEmpty();
	}
	/** The Attributes and Skills footer as one line: "heading | label: value | label: value"; empty while hidden. */
	static FString StatFooter(const UAcCharacterSheetWidget& Sheet)
	{
		if (Sheet.FooterLines == nullptr || !Sheet.FooterLines->IsVisible() || Sheet.FooterHeading == nullptr ||
			Sheet.FooterLabels.Num() < 2 || Sheet.FooterValues.Num() < 2)
		{
			return FString();
		}
		// The heading with its shown runs (vitae, then enchantments) after it, as it reads.
		FString Heading = Sheet.FooterHeading->GetText().ToString();
		for (const UTextBlock* Run : {Sheet.FooterHeadingVitae.Get(), Sheet.FooterHeadingModifier.Get()})
		{
			if (Run != nullptr && Run->GetVisibility() != ESlateVisibility::Collapsed)
			{
				Heading += Run->GetText().ToString();
			}
		}
		return FString::Printf(TEXT("%s | %s: %s | %s: %s"), *Heading,
			*Sheet.FooterLabels[0]->GetText().ToString(), *Sheet.FooterValues[0]->GetText().ToString(),
			*Sheet.FooterLabels[1]->GetText().ToString(), *Sheet.FooterValues[1]->GetText().ToString());
	}
	/** The Attributes header's shown lines, joined with " | " (an empty part leaves no line); empty while hidden. */
	static FString HeaderText(const UAcCharacterSheetWidget& Sheet)
	{
		if (Sheet.Header == nullptr || !Sheet.Header->IsVisible())
		{
			return FString();
		}
		TArray<FString> Lines;
		for (const UTextBlock* Block : {Sheet.HeaderName.Get(), Sheet.HeaderDescription.Get(),
			Sheet.HeaderPlayerKiller.Get()})
		{
			if (Block != nullptr && Block->IsVisible() && !Block->GetText().IsEmpty())
			{
				Lines.Add(Block->GetText().ToString());
			}
		}
		Lines.Add(TEXT("Total experience: ") + Sheet.HeaderTotalXp->GetText().ToString());
		Lines.Add(TEXT("XP for next level: ") + Sheet.HeaderNextLevelXp->GetText().ToString());
		Lines.Add(TEXT("Character level: ") + UAcUiLevelFrame::FormatLevel(Sheet.HeaderLevel->GetLevel()).ToString());
		return FString::Join(Lines, TEXT(" | "));
	}
	static float HeaderProgress(const UAcCharacterSheetWidget& Sheet)
	{
		return Sheet.HeaderLevelProgress != nullptr ? Sheet.HeaderLevelProgress->GetPercent() : -1.0f;
	}
	/** The header shows Identity in place of the domain's, at once. */
	static void SetIdentity(UAcCharacterSheetWidget& Sheet, const FAcCharacterSheetIdentity& Identity)
	{
		Sheet.TestIdentity = Identity;
		Sheet.RefreshHeader();
	}
	/** The Information tab shows Information built from Qualities in place of the domain's, at once. */
	static void SetInformationFromQualities(UAcCharacterSheetWidget& Sheet,
		const AcCore::FPlayerDescriptionQualities& Qualities, int32 Weight, int32 Capacity)
	{
		Sheet.TestInformation = AcRetailCharacter::ReadInformation(Qualities, Weight, Capacity);
		Sheet.MarkPageStale(EAcCharacterSheetTab::Information);
		if (Sheet.IsCharacterSheetOpen() && Sheet.GetActiveTab() == EAcCharacterSheetTab::Information)
		{
			Sheet.ShowActivePage();
		}
	}
	/** The domain's information changes under the page, with nothing marking it stale (a qualities update). */
	static void ReplaceInformationQuietly(UAcCharacterSheetWidget& Sheet,
		const AcCore::FPlayerDescriptionQualities& Qualities, int32 Weight, int32 Capacity)
	{
		Sheet.TestInformation = AcRetailCharacter::ReadInformation(Qualities, Weight, Capacity);
	}
	static bool RefreshInformationIfSocietyChanged(UAcCharacterSheetWidget& Sheet)
	{
		return Sheet.RefreshInformationIfSocietyChanged();
	}
	static void ClearInformation(UAcCharacterSheetWidget& Sheet)
	{
		Sheet.TestInformation.Reset();
		Sheet.MarkPageStale(EAcCharacterSheetTab::Information);
		if (Sheet.IsCharacterSheetOpen() && Sheet.GetActiveTab() == EAcCharacterSheetTab::Information)
		{
			Sheet.ShowActivePage();
		}
	}
	static bool IsFooterShown(const UAcCharacterSheetWidget& Sheet)
	{
		return Sheet.Footer != nullptr && Sheet.Footer->GetVisibility() == ESlateVisibility::Visible;
	}
	/** The rich tooltip of the row showing Kind and Id, as the shared tooltip would show it now. */
	static FAcUiRichTooltipContent RowTooltip(const UAcCharacterSheetWidget& Sheet, EAcCharacterSheetRowKind Kind,
		int32 Id)
	{
		return Sheet.BuildRowTooltip(Kind, Id);
	}
	/**
	 * A training proposal for SkillId, held by Domain as RequestTrain holds one (without the bridge its
	 * gate needs), and asked in the sheet as RequestTrain asks it.
	 */
	static void PlantTrainProposal(UAcCharacterDomain& Domain, UAcCharacterSheetWidget& Sheet, int32 SkillId)
	{
		UAcCharacterModel* Model = Domain.GetModel();
		FAcCharacterSkillValue Skill;
		if (Model == nullptr || !Model->FindSkill(SkillId, Skill) ||
			!FAcUiModelTestAccess::PlantTrainProposal(Domain, Sheet, SkillId, Skill.Name))
		{
			return;
		}
		Sheet.ShowTrainConfirmation(Skill.Name, Skill.TrainCreditCost,
			Model->GetAvailableSkillCredits() - Skill.TrainCreditCost);
	}
	/** The collapsed state the player keeps for Section (what is saved), whatever a search shows. */
	static bool IsSectionCollapsed(const UAcCharacterSheetWidget& Sheet, FName Section)
	{
		return Sheet.IsSectionCollapsed(Section);
	}
	static bool HasUnsavedPreferences(const UAcCharacterSheetWidget& Sheet) { return Sheet.bPreferencesDirty; }
	static void SavePreferences(UAcCharacterSheetWidget& Sheet) { Sheet.SavePreferences(); }

	/** Before the models are bound: the sheet decides its Property buttons with Housing, not the bridge's. */
	static void UseHousingDomain(UAcCharacterSheetWidget& Sheet, UAcHousingDomain& Housing)
	{
		Sheet.TestHousingDomain = &Housing;
	}
	/** What the sheet asks the Housing domain to do goes to Record instead (action, value, name). */
	static void RecordHousingSubmissions(UAcCharacterSheetWidget& Sheet,
		TFunction<void(uint32 Action, bool bValue, const FString& Name)> Record)
	{
		Sheet.TestHousingSubmit = MoveTemp(Record);
	}
	static int64 SelectedGuestIid(const UAcCharacterSheetWidget& Sheet) { return Sheet.SelectedGuestIid; }

	static void ShowTrainPrompt(UAcCharacterSheetWidget& Sheet, const FString& Skill, int32 Cost, int32 Remaining)
	{
		Sheet.ShowTrainConfirmation(Skill, Cost, Remaining);
	}
};

namespace AcCharacterSheetTestData
{
	inline FAcCharacterStatValue Stat(EAcCharacterStatKind Kind, int32 Id, const TCHAR* Name, int32 Base,
		int32 Effective, int32 Current = 0)
	{
		FAcCharacterStatValue Value;
		Value.Kind = Kind;
		Value.Id = Id;
		Value.Name = Name;
		Value.BaseValue = Base;
		Value.EffectiveValue = Effective;
		Value.CurrentValue = Current;
		Value.InvestedXp = 5000;
		Value.CostToRaise1 = 120;
		Value.CostToRaise10 = 1450;
		return Value;
	}

	/** A primary attribute with its innate (creation) value known, as the native backend projects it. */
	inline FAcCharacterStatValue WithInnate(FAcCharacterStatValue Value, int32 Innate)
	{
		Value.InnateValue = Innate;
		Value.bInnateKnown = true;
		return Value;
	}

	/** Flags -1: valid, and trainable when untrained. */
	inline FAcCharacterSkillValue Skill(int32 Id, const TCHAR* Name, EAcCharacterAdvancementClass Class, int32 Order,
		int32 Base, int32 Effective, const TCHAR* Description = TEXT(""), int64 Flags = -1)
	{
		FAcCharacterSkillValue Value;
		Value.Id = Id;
		Value.Name = Name;
		Value.Description = Description;
		Value.AdvancementClass = Class;
		Value.DisplayOrder = Order;
		Value.BaseValue = Base;
		Value.EffectiveValue = Effective;
		Value.GoverningAttribute1 = 4;
		Value.GoverningAttribute2 = 5;
		Value.FormulaDivisor = 3;
		Value.TrainCreditCost = 4;
		Value.Flags = Flags >= 0 ? Flags : AC_CHARACTER_RECORD_VALID |
			(Class == EAcCharacterAdvancementClass::Untrained ? AC_CHARACTER_RECORD_TRAINABLE : 0);
		Value.CostToRaise1 = 90;
		Value.CostToRaise10 = 980;
		return Value;
	}

	inline FAcCharacterAugmentationValue Augmentation(int32 Id, const TCHAR* Name, const TCHAR* Category, int32 Rank,
		int32 MaximumRank, bool bAcquired)
	{
		FAcCharacterAugmentationValue Value;
		Value.CatalogId = Id;
		Value.Name = Name;
		Value.Category = Category;
		Value.Rank = Rank;
		Value.MaximumRank = MaximumRank;
		Value.bAcquired = bAcquired;
		return Value;
	}

	inline FAcTitleValue Title(int32 Id, const TCHAR* Name, bool bCurrent)
	{
		FAcTitleValue Value;
		Value.Id = Id;
		Value.Name = Name;
		Value.bCurrent = bCurrent;
		return Value;
	}

	inline FAcHousingPaymentValue Payment(int32 Wcid, const TCHAR* Singular, const TCHAR* Plural, int64 Required,
		int64 Paid)
	{
		FAcHousingPaymentValue Value;
		Value.Wcid = Wcid;
		Value.SingularName = Singular;
		Value.PluralName = Plural;
		Value.Required = Required;
		Value.Paid = Paid;
		return Value;
	}

	inline FAcHousingGuestValue Guest(int64 Iid, const TCHAR* Name, bool bStorage)
	{
		FAcHousingGuestValue Value;
		Value.Iid = Iid;
		Value.Name = Name;
		Value.bStorage = bStorage;
		return Value;
	}

	/**
	 * Level 10, halfway to 11: three primaries, three vitals, six skills and five augmentations; Arcane Lore at
	 * ArcaneLore (a change a snapshot brings).
	 */
	inline void FillCharacter(UAcCharacterModel& Model, int32 ArcaneLore = 150,
		EAcCharacterAdvancementClass Alchemy = EAcCharacterAdvancementClass::Untrained)
	{
		TArray<int64> Thresholds;
		for (int32 Level = 0; Level <= 10; ++Level)
		{
			Thresholds.Add(Level * 50);
		}
		Thresholds.Add(700);
		FAcUiModelTestAccess::SetCharacter(Model, 10, 600, 250, 6,
			{
				WithInnate(Stat(EAcCharacterStatKind::Primary, 1, TEXT("Strength"), 100, 110), 60),
				Stat(EAcCharacterStatKind::Primary, 2, TEXT("Endurance"), 90, 90),
				Stat(EAcCharacterStatKind::Primary, 3, TEXT("Quickness"), 80, 70),
			},
			{
				Stat(EAcCharacterStatKind::Vital, 1, TEXT("Health"), 100, 100, 80),
				Stat(EAcCharacterStatKind::Vital, 3, TEXT("Stamina"), 150, 160, 160),
				Stat(EAcCharacterStatKind::Vital, 5, TEXT("Mana"), 120, 120, 60),
			},
			{
				Skill(6, TEXT("Melee Defense"), EAcCharacterAdvancementClass::Specialized, 1, 300, 310),
				Skill(14, TEXT("Arcane Lore"), EAcCharacterAdvancementClass::Trained, 2, 150, ArcaneLore,
					TEXT("Identifies magic items and alchemical reagents.")),
				Skill(34, TEXT("Alchemy"), Alchemy, 3, 40, 40,
					TEXT("Combines reagents into potions.")),
				// Untrained, but the client says it cannot be trained now (no TRAINABLE flag).
				Skill(38, TEXT("Cooking"), EAcCharacterAdvancementClass::Untrained, 4, 30, 25, TEXT(""),
					AC_CHARACTER_RECORD_VALID),
				Skill(1, TEXT("Axe"), EAcCharacterAdvancementClass::Unavailable, 5, 0, 0),
				// Retired: the client's skill table has no Bow (#7636), so the sheet does not list it.
				Skill(2, TEXT("Bow"), EAcCharacterAdvancementClass::Unavailable, 7, 0, 0, TEXT(""),
					AC_CHARACTER_RECORD_VALID | AC_CHARACTER_RECORD_UNAVAILABLE),
				Skill(16, TEXT("Mana Conversion"), EAcCharacterAdvancementClass::Trained, 6, 180, 190),
			},
			{
				Augmentation(21, TEXT("Master of the Steel Circle"), TEXT("Skills"), 1, 1, true),
				Augmentation(10, TEXT("Innate Renewal"), TEXT("Attributes"), 2, 5, true),
				Augmentation(30, TEXT("Enduring Enchantment"), TEXT("Other"), 0, 1, false),
				Augmentation(20, TEXT("Jack of All Trades"), TEXT("Skills"), 1, 1, true),
				Augmentation(31, TEXT("Infused Life Magic"), TEXT(""), 0, 1, false),
			},
			Thresholds);
	}

	/** Known player qualities populating every Information tab group (Character, Resistances, Innate, Masteries, Burden). */
	inline AcCore::FPlayerDescriptionQualities MakeInformationQualities()
	{
		AcCore::FPlayerDescriptionQualities Qualities;
		auto& Integers = Qualities.Properties.Integers.Entries;
		Integers[98] = 1782668052; // 2026-06-28 UTC
		Integers[125] = 3 * 86400 + 4 * 3600 + 12 * 60 + 5; // 3 days 4 hours 12 minutes 5 seconds
		Integers[43] = 574; // Deaths
		Integers[390] = 9; // Enlightenment tiers
		Integers[181] = 1525; // Chess rating
		Integers[192] = 42; // Fishing skill
		Integers[354] = 2; // Melee mastery: Swords
		Integers[355] = 12; // Ranged mastery: Magical Spells
		Integers[362] = 1; // Summoning mastery: Primalist
		Integers[230] = 3; // Burden augmentations (+60% capacity)
		Integers[281] = 2; // Society: Eldrytch Web
		Integers[287] = 700; // Celestial Hand standing, not the member society's
		Integers[288] = 1234; // Eldrytch Web standing: Master
		// Strength=100+150=250, Endurance=90+130=220 -> Str+End=470 (Indomitable), Str+2*End=690 (Resilient).
		// Quickness (index 2) != Coordination (index 3) so display order vs raw order is distinguished.
		auto& Attrs = Qualities.Attributes.Attributes;
		Attrs[0].InitialLevel = 100; Attrs[0].Ranks = 150; // Strength
		Attrs[1].InitialLevel = 90;  Attrs[1].Ranks = 130; // Endurance
		Attrs[2].InitialLevel = 60;  Attrs[2].Ranks = 40;  // Quickness
		Attrs[3].InitialLevel = 75;  Attrs[3].Ranks = 50;  // Coordination
		Attrs[4].InitialLevel = 80;  Attrs[4].Ranks = 60;  // Focus
		Attrs[5].InitialLevel = 55;  Attrs[5].Ranks = 70;  // Self
		return Qualities;
	}

	/** Three earned titles, the last one displayed. */
	inline void FillTitles(UAcTitleModel& Model)
	{
		FAcUiModelTestAccess::SetTitles(Model, 12,
			{ Title(1, TEXT("Adventurer"), false), Title(7, TEXT("Knight of the Steel Circle"), false),
				Title(12, TEXT("Master Alchemist"), true) });
	}

	/** A Villa with a paid purchase, maintenance still due, and two named guests (one with storage). */
	inline void FillHouse(UAcHousingModel& Model)
	{
		FAcUiModelTestAccess::SetHousing(Model, true, 2, 0x12345678u, AC_HOUSING_HOOK_VISIBILITY_VISIBLE,
			{ Payment(273, TEXT("Pyreal"), TEXT("Pyreals"), 500, 500) },
			{ Payment(7, TEXT("Trade Note"), TEXT("Trade Notes"), 2, 1) });
		FAcUiModelTestAccess::SetHousingAccess(Model, false, true, false,
			{ Guest(0x50000002, TEXT("Bree"), true), Guest(0x50000003, TEXT("Ander"), false) });
	}

	/**
	 * A user-config section of the test's own for the sheet's preferences: removed on exit, with the
	 * config file left as clean (or dirty) as it was, so nothing the test did reaches the disk.
	 */
	struct FScopedTestPreferences
	{
		FString Section = FString::Printf(TEXT("Mattekar.CharacterSheet.Test.%s"),
			*FGuid::NewGuid().ToString(EGuidFormats::Digits));
		bool bWasDirty = WasDirty();

		static FConfigFile* File()
		{
			return GConfig != nullptr ? GConfig->Find(UMattekarPlayerSettings::GetUserConfigFilename()) : nullptr;
		}

		static bool WasDirty()
		{
			const FConfigFile* Found = File();
			return Found != nullptr && Found->Dirty;
		}

		~FScopedTestPreferences()
		{
			if (FConfigFile* Found = File())
			{
				Found->Remove(Section);
				Found->Dirty = bWasDirty;
			}
		}

		/** The stored value of Key, or empty when it was never written. */
		FString Read(const TCHAR* Key) const
		{
			FString Value;
			if (GConfig != nullptr)
			{
				GConfig->GetString(*Section, Key, Value, UMattekarPlayerSettings::GetUserConfigFilename());
			}
			return Value;
		}
	};

	/**
	 * A character sheet on Viewport's overlay, presented by WindowManager, keeping its preferences
	 * in Preferences' section, over Domain's model; not yet open.
	 */
	inline UAcCharacterSheetWidget* MakeSheet(FAutomationTestBase& Test, FHudLayoutTestViewport& Viewport,
		UAcUiWindowManager& WindowManager, UAcCharacterDomain* Domain, const FScopedTestPreferences& Preferences)
	{
		UAcCharacterSheetWidget* Sheet =
			CreateWidget<UAcCharacterSheetWidget>(Viewport.World, UAcCharacterSheetWidget::StaticClass());
		if (!Test.TestNotNull(TEXT("the character sheet is created"), Sheet))
		{
			return nullptr;
		}
		FAcCharacterSheetWidgetTestAccess::UsePreferences(*Sheet, Preferences.Section);
		Sheet->SetCharacterDomain(Domain);
		WindowManager.Present(Sheet);
		return Sheet;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
