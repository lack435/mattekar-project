#include "AcRetailExaminationDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcCore/AcSpellDat.h"
#include "AcExaminationRetailLayout.h"
#include "AcInscriptionDomain.h"
#include "AcInventoryDomain.h"
#include "AcOriginalViewPaperDoll.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailBackendTestScope.h"
#include "AcRetailWindowSurface.h"
#include "AcTargetAppraisalContent.h"
#include "AcTargetedUseDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "Engine/World.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ac_bridge_protocol.h"

// #5403: retail's floating examination window on Original View's retail UI host (re/wire/ui-examination.md): what opens
// it, what fills its item, creature, character and spell pages, what follows the selection and what closes it.

// The examination window as the domain fills it: the texts, documents, states and visibility it last set.
class FAcExaminationTestWindow final : public IAcOriginalViewRetailWindow
{
public:
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override { Texts.Add(ElementId, Text); }
	void SetWrappedText(uint32 ElementId, const FString& Text) override { SetText(ElementId, Text); }
	void SetState(uint32 ElementId, uint32 State) override { States.Add(ElementId, State); }
	void SetVisible(uint32 ElementId, bool bVisible) override { Visible.Add(ElementId, bVisible); }
	void MoveElementTo(uint32 ElementId, const FIntPoint& Position) override { Positions.Add(ElementId, Position); }
	void ResizeElement(uint32 ElementId, const FIntPoint& Size) override { Sizes.Add(ElementId, Size); }
	void SetElementItemIcon(uint32 ElementId, const FAcOriginalViewItemSlot& Slot) override { Icons.Add(ElementId, Slot); }
	void SetTextDocument(uint32 ElementId, const TArray<FString>& Lines) override { Documents.Add(ElementId, Lines); }
	void ScrollLogToOffset(uint32 ElementId, int32 Offset) override { Scrolls.Add(ElementId, Offset); }
	bool FindElementRect(uint32 ElementId, FIntRect& OutRect) const override
	{
		if (ElementId != AcExaminationRetail::InscriptionText || !Shows(ElementId))
		{
			return false;
		}
		OutRect = FIntRect(5, 321, 280, 378);
		return true;
	}
	void SetLayoutList(uint32 ListElementId, uint32 EntryLayoutId, const TArray<FAcRetailListRow>& Rows,
		int32 Selected) override
	{
		LayoutRows.Add(ListElementId, Rows);
		TArray<FString>& Shown = Lists.Add(ListElementId);
		for (const FAcRetailListRow& Row : Rows)
		{
			FString Label;
			FString Value;
			for (const FAcRetailListField& Field : Row.Fields)
			{
				(Field.ElementId == AcExaminationRetail::RowLabel ? Label : Value) = Field.Text.Get(FString());
			}
			Shown.Add(Label.IsEmpty() && Value.IsEmpty() ? FString() : Label + TEXT(" | ") + Value);
		}
	}
	const FSlateBrush& GetBrush() override { return Brush; }

	const TArray<FString>& Body() const { return Find(Documents, AcExaminationRetail::ItemText); }
	const TArray<FString>& Document(uint32 ElementId) const { return Find(Documents, ElementId); }
	/** A list's rows as "Label | Value" joined by "; ", a blank row empty. */
	FString RowText(uint32 ListElementId) const { return FString::Join(Find(Lists, ListElementId), TEXT("; ")); }
	bool Shows(uint32 ElementId) const { return Visible.FindRef(ElementId); }
	bool IsScrolledToTop(uint32 ElementId) const
	{
		const int32* Offset = Scrolls.Find(ElementId);
		return Offset && *Offset == 0;
	}

	TMap<uint32, FString> Texts;
	TMap<uint32, uint32> States;
	TMap<uint32, bool> Visible;
	TMap<uint32, TArray<FString>> Documents;
	TMap<uint32, int32> Scrolls;
	TMap<uint32, TArray<FString>> Lists;
	TMap<uint32, TArray<FAcRetailListRow>> LayoutRows;
	TMap<uint32, FIntPoint> Positions;
	TMap<uint32, FIntPoint> Sizes;
	TMap<uint32, FAcOriginalViewItemSlot> Icons;

private:
	static const TArray<FString>& Find(const TMap<uint32, TArray<FString>>& Map, uint32 ElementId)
	{
		static const TArray<FString> None;
		const TArray<FString>* Lines = Map.Find(ElementId);
		return Lines ? *Lines : None;
	}

	FSlateBrush Brush;
};

static FAcUiAppraisal MakeItemAppraisal(int64 Iid, const TCHAR* Name, int32 Value, int32 Burden)
{
	FAcUiAppraisal Appraisal;
	Appraisal.Iid = Iid;
	Appraisal.bSuccess = true;
	Appraisal.bHasName = true;
	Appraisal.Name = Name;
	Appraisal.bHasValue = true;
	Appraisal.Value = Value;
	Appraisal.bHasEncumbrance = true;
	Appraisal.Encumbrance = Burden;
	return Appraisal;
}

static FAcUiSelection MakeSelection(int64 Iid)
{
	FAcUiSelection Selection;
	Selection.bValid = true;
	Selection.bHasTarget = Iid != 0;
	Selection.SelectedIid = Iid;
	return Selection;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailExaminationWindowTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Examination",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailExaminationWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	namespace Retail = AcExaminationRetail;
	UWorld* World = CreateRetailBackendTestWorld();
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailExaminationDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailExaminationDomain>() : nullptr;
	UAcUiModel* UiModel = Bridge ? Bridge->GetUiModel() : nullptr;
	if (!TestNotNull(TEXT("a game world has the examination window"), Domain) ||
		!TestNotNull(TEXT("and the UI model"), UiModel))
	{
		return false;
	}
	const TSharedRef<FAcExaminationTestWindow> Window = MakeShared<FAcExaminationTestWindow>();
	Domain->Window = Window;
	ON_SCOPE_EXIT { Domain->Release(); };
	constexpr int64 Sword = 0x80000101;
	constexpr int64 Ring = 0x80000102;
	constexpr int64 Drudge = 0x80000103;
	constexpr int64 Gem = 0x80000104;
	constexpr int64 Queen = 0x80000105;
	const auto Examine = [Bridge](int64 Iid) { Bridge->SendObjectCommand(AC_USE_VERB_EXAMINE, static_cast<uint32>(Iid)); };
	const auto Answer = [UiModel](const FAcUiAppraisal& Appraisal) { UiModel->OnAppraisal.Broadcast(Appraisal); };

	// A background appraisal (the Inventory's queue, the world tooltip's) never opens the window.
	Answer(MakeItemAppraisal(Sword, TEXT("Long Sword"), 1234, 250));
	TestFalse(TEXT("A background appraisal leaves the window shut"), Domain->IsOpen());

	// The player's Examine waits for its answer, which opens the window on the item page.
	Examine(Sword);
	TestFalse(TEXT("An examine alone opens nothing yet"), Domain->IsOpen());
	TestEqual(TEXT("Dispatch immediately sets the awaited object"), Domain->AwaitingIid, Sword);
	Answer(MakeItemAppraisal(Ring, TEXT("Ring"), 50, 5));
	TestFalse(TEXT("Another object's answer is not the examine's"), Domain->IsOpen());
	TestEqual(TEXT("The unrelated reply keeps the examine pending"), Domain->AwaitingIid, Sword);
	Answer(MakeItemAppraisal(Sword, TEXT("Long Sword"), 1234, 250));
	TestEqual(TEXT("The matching reply finishes the pending examine"), Domain->AwaitingIid, int64{0});
	if (!TestTrue(TEXT("The examine's answer opens the window"), Domain->IsOpen()) ||
		!TestEqual(TEXT("on the examined object"), Domain->GetShownIid(), Sword))
	{
		return false;
	}
	Domain->SyncPage();
	TestEqual(TEXT("The title is the object's name"), Window->Texts.FindRef(Retail::DisplayedName), FString(TEXT("Long Sword")));
	TestTrue(TEXT("The item page shows"), Window->Shows(Retail::ItemPage));
	TestFalse(TEXT("the creature page does not"), Window->Shows(Retail::CreaturePage));
	TestFalse(TEXT("nor the spell page"), Window->Shows(Retail::SpellPage));
	TestTrue(TEXT("The page's text starts with the value"), !Window->Body().IsEmpty() &&
		Window->Body()[0] == TEXT("Value: 1,234"));
	TestTrue(TEXT("and gives the burden"), Window->Body().Contains(TEXT("Burden: 250")));
	TestTrue(TEXT("A new object's text starts at the top"), Window->IsScrolledToTop(Retail::ItemText));
	TestFalse(TEXT("An item that takes no inscription shows no inscription field"), Window->Shows(Retail::InscriptionText));

	// A later answer for the object shown fills the page again; a background answer for another object does not.
	Window->Scrolls.Reset();
	Answer(MakeItemAppraisal(Sword, TEXT("Long Sword"), 2000, 250));
	Answer(MakeItemAppraisal(Ring, TEXT("Ring"), 50, 5));
	Domain->SyncPage();
	TestEqual(TEXT("A new answer for the object shown refills it"), Window->Body()[0], FString(TEXT("Value: 2,000")));
	TestEqual(TEXT("and keeps the title"), Window->Texts.FindRef(Retail::DisplayedName), FString(TEXT("Long Sword")));
	TestFalse(TEXT("without moving its text back to the top"), Window->Scrolls.Contains(Retail::ItemText));

	// A new examine replaces the content.
	Examine(Ring);
	Answer(MakeItemAppraisal(Ring, TEXT("Ring"), 50, 5));
	Domain->SyncPage();
	TestEqual(TEXT("A new examine shows its object"), Domain->GetShownIid(), Ring);
	TestEqual(TEXT("under its name"), Window->Texts.FindRef(Retail::DisplayedName), FString(TEXT("Ring")));
	TestEqual(TEXT("with its lines"), Window->Body()[0], FString(TEXT("Value: 50")));
	TestTrue(TEXT("from the top"), Window->IsScrolledToTop(Retail::ItemText));
	Answer(MakeItemAppraisal(Sword, TEXT("Long Sword"), 2000, 250));
	Domain->SyncPage();
	TestEqual(TEXT("The object shown before no longer refills it"), Window->Texts.FindRef(Retail::DisplayedName),
		FString(TEXT("Ring")));

	// While it shows, a new selection is examined in turn and no selection hides it.
	Domain->FollowSelection(MakeSelection(Ring));
	TestEqual(TEXT("Selecting the object shown examines nothing"), Domain->AwaitingIid, int64{0});
	Domain->FollowSelection(MakeSelection(Gem));
	TestEqual(TEXT("A new selection is examined"), Domain->AwaitingIid, Gem);
	Answer(MakeItemAppraisal(Gem, TEXT("Gem"), 300, 10));
	TestEqual(TEXT("and its answer shows"), Domain->GetShownIid(), Gem);
	Domain->FollowSelection(MakeSelection(0));
	TestFalse(TEXT("No selection hides the window"), Domain->IsOpen());
	Domain->FollowSelection(MakeSelection(Sword));
	TestEqual(TEXT("A selection while it is shut examines nothing"), Domain->AwaitingIid, int64{0});

	UAcUiInventoryModel* Inventory = Bridge->GetInventoryModel();
	if (!TestNotNull(TEXT("the item page has an inventory detail model"), Inventory))
	{
		return false;
	}
	const auto ShowItem = [&](const FAcUiAppraisal& Appraisal, FAcUiInventoryDetail Detail)
	{
		Examine(Appraisal.Iid);
		Answer(Appraisal);
		Detail.Iid = Appraisal.Iid;
		Detail.State = EAcUiInventoryDetailState::Known;
		Inventory->SetItemDetail(Detail);
		Domain->SyncPage();
		return FString::Join(Window->Body(), TEXT("\n"));
	};
	FAcUiInventoryDetail Shirt;
	Shirt.Extras.Lines.ValidLocations = 0x1Au;
	Shirt.Extras.Lines.ClothingPriority = 0x68u;
	Shirt.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	Shirt.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_DYEABLE;
	TestEqual(TEXT("Burden, coverage and an unpunctuated Properties line follow stock's paragraphs"),
		ShowItem(MakeItemAppraisal(0x80000106, TEXT("Shirt"), 15, 75), Shirt),
		FString(TEXT("Value: 15\nBurden: 75\n\nCovers Chest, Upper Arms, Lower Arms\n\nProperties: Dyeable")));

	const FAcUiAppraisal Sack = MakeItemAppraisal(0x80000107, TEXT("Sack"), 65, 15);
	FAcUiInventoryDetail Pack;
	Pack.Extras.Use.Present = AC_ITEM_USE_CAPACITY;
	Pack.Extras.Use.ItemsCapacity = 24;
	TestEqual(TEXT("stock's capacity starts after three blank lines"),
		ShowItem(Sack, Pack), FString(TEXT("Value: 65\nBurden: 15\n\n\n\nCan hold up to 24 items.")));
	Pack.Extras.Use.ContainersCapacity = 1;
	TestTrue(TEXT("stock names both kinds of slots when they exist"),
		ShowItem(Sack, Pack).EndsWith(TEXT("Can hold up to 24 items and 1 containers.")));
	Pack.Extras.Use.ItemsCapacity = 0;
	TestTrue(TEXT("stock has a containers-only capacity line"),
		ShowItem(Sack, Pack).EndsWith(TEXT("Can hold up to 1 containers.")));
	Pack.Extras.Use.ContainersCapacity = 0;
	TestEqual(TEXT("no capacity leaves no blank lines at the end"),
		ShowItem(Sack, Pack), FString(TEXT("Value: 65\nBurden: 15")));

	FAcUiInventoryDetail CallingStone;
	CallingStone.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ | AC_ITEM_DETAIL_EXTRA_ATTUNED | AC_ITEM_DETAIL_EXTRA_BONDED;
	CallingStone.Extras.Attuned = 1;
	CallingStone.Extras.Bonded = 1;
	TestEqual(TEXT("a gem joins its properties on the stock line"),
		ShowItem(MakeItemAppraisal(Gem, TEXT("Calling Stone"), 0, 5), CallingStone),
		FString(TEXT("Value: 0\nBurden: 5\n\n\nProperties: Attuned, Bonded")));
	CallingStone.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD;
	TestTrue(TEXT("the sale restriction is a sentence after Properties"),
		ShowItem(MakeItemAppraisal(0x80000108, TEXT("Foci of Artifice"), 500, 400), CallingStone)
		.EndsWith(TEXT("Properties: Attuned, Bonded\n\nThis item cannot be sold.")));

	FAcUiAppraisal Weapon = MakeItemAppraisal(Sword, TEXT("Long Sword"), 1234, 250);
	Weapon.bHasWeapon = true;
	Weapon.WeaponDamage = 10;
	Weapon.DamageVariance = 0.5f;
	FAcUiInventoryDetail WeaponDetail;
	WeaponDetail.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	WeaponDetail.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_UNENCHANTABLE | AC_ITEM_DETAIL_ITEM_RETAINED;
	const FString WeaponBody = ShowItem(Weapon, WeaponDetail);
	TestTrue(TEXT("the weapon starts on the paragraph after Burden"), WeaponBody.Contains(TEXT("Burden: 250\n\nDamage:")));
	TestTrue(TEXT("weapon property siblings share the same unpunctuated label"),
		WeaponBody.EndsWith(TEXT("Properties: Unenchantable, Retained")));
	WeaponDetail.Iid = Sword;
	WeaponDetail.State = EAcUiInventoryDetailState::Known;
	TestTrue(TEXT("Remastered Details keeps its property punctuation"), AcTargetAppraisalContent::Build(Weapon,
		&WeaponDetail, nullptr).ToText().ToString().Contains(TEXT("Properties: Unenchantable, Retained.")));
	Domain->HandleButtonClicked(Retail::CloseButton);

	// Its close button hides it; a later answer for the object shown does not bring it back.
	Examine(Sword);
	Answer(MakeItemAppraisal(Sword, TEXT("Long Sword"), 2000, 250));
	TestTrue(TEXT("The window opens again"), Domain->IsOpen());
	Domain->HandleButtonClicked(Retail::CloseButton);
	TestFalse(TEXT("The close button hides it"), Domain->IsOpen());
	Answer(MakeItemAppraisal(Sword, TEXT("Long Sword"), 2000, 250));
	TestFalse(TEXT("and an answer for the object shown leaves it shut"), Domain->IsOpen());

	// A creature's answer shows the creature page (gmExaminationUI::SetAppraiseInfo: a creature profile without a
	// character's title), filled as BasicCreatureExamineUI and CreatureExamineUI fill it, the client's words as the
	// bridge carries them.
	const auto Receive = [UiModel](const FAcUiAppraisalEvent& Event)
	{
		FAcUiModelTestAccess::ReceiveAppraisalEvent(*UiModel, Event);
	};
	const auto Headline = [](uint8 Kind, const TCHAR* Value)
	{
		FAcUiExamineTextEntry Entry;
		Entry.Kind = Kind;
		Entry.Value = Value;
		return Entry;
	};
	const auto MiscLine = [](const TCHAR* Label, const TCHAR* Value)
	{
		FAcUiExamineTextEntry Entry;
		Entry.Kind = AC_UI_EXAMINE_LINE;
		Entry.Label = Label;
		Entry.Value = Value;
		return Entry;
	};
	FAcUiAppraisalEvent Creature;
	Creature.Iid = static_cast<uint32>(Drudge);
	Creature.Flags = AC_APPRAISAL_SUCCESS | AC_APPRAISAL_HAS_NAME | AC_APPRAISAL_HAS_CREATURE |
		AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES | AC_APPRAISAL_HAS_LEVEL | AC_APPRAISAL_HAS_EXAMINE_TEXT;
	Creature.Name = TEXT("Drudge Skulker");
	Creature.CreatureLevel = 8;
	Creature.CreatureStrength = 70;
	Creature.CreatureEndurance = 60;
	Creature.CreatureCoordination = 90;
	Creature.CreatureQuickness = 110;
	Creature.CreatureFocus = 15;
	Creature.CreatureSelf = 15;
	Creature.CreatureHealth = 21;
	Creature.CreatureHealthMax = 42;
	Creature.CreatureStamina = 80;
	Creature.CreatureStaminaMax = 80;
	Creature.CreatureMana = 15;
	Creature.CreatureManaMax = 15;
	Creature.Examine = {Headline(AC_UI_EXAMINE_SPECIES, TEXT("Drudge"))};
	Examine(Drudge);
	Receive(Creature);
	if (!TestTrue(TEXT("An examined creature opens the window"), Domain->IsOpen()) ||
		!TestEqual(TEXT("on the creature"), Domain->GetShownIid(), Drudge))
	{
		return false;
	}
	Domain->SyncPage();
	TestTrue(TEXT("The creature page shows with its header"), Window->Shows(Retail::CreaturePage) &&
		Window->Shows(Retail::CreatureHeader));
	TestTrue(TEXT("the item page, the character header and the spell page do not"), !Window->Shows(Retail::ItemPage) &&
		!Window->Shows(Retail::CharacterHeader) && !Window->Shows(Retail::SpellPage));
	TestEqual(TEXT("The title is the creature's name"), Window->Texts.FindRef(Retail::DisplayedName),
		FString(TEXT("Drudge Skulker")));
	TestEqual(TEXT("The header gives its type"), Window->Texts.FindRef(Retail::CreatureType), FString(TEXT("Drudge")));
	TestEqual(TEXT("The level shows"), Window->Texts.FindRef(Retail::LevelValue), FString(TEXT("8")));
	TestEqual(TEXT("The attributes list the six in retail's order, then the vitals, health with its share"),
		Window->RowText(Retail::AttributeList), FString(TEXT("Strength | 70; Endurance | 60; Coordination | 90; "
			"Quickness | 110; Focus | 15; Self | 15; Health | 21/42 (50 %); Stamina | 80/80; Mana | 15/15")));
	TestTrue(TEXT("A creature without misc rows lists none"), Window->Lists.Contains(Retail::MiscInfoList) &&
		Window->RowText(Retail::MiscInfoList).IsEmpty());

	const TSharedPtr<AcOriginalView::FPaperDoll> HeldPortrait = MakeShared<AcOriginalView::FPaperDoll>();
	Domain->Portrait = HeldPortrait;
	Receive(Creature);
	TestTrue(TEXT("A background update for the creature keeps its portrait"), Domain->Portrait == HeldPortrait);
	Examine(Drudge);
	TestTrue(TEXT("The old portrait stays while the new request is pending"), Domain->Portrait == HeldPortrait);
	Receive(Creature);
	TestFalse(TEXT("Explicitly examining the same creature again releases its held portrait"), Domain->Portrait.IsValid());

	// A player's answer (string 5 or int 261) shows the character page: the client's character page wrote the rank title
	// over the window, the header and the misc rows.
	constexpr int64 Player = 0x50000001;
	FAcUiAppraisalEvent Character = Creature;
	Character.Iid = static_cast<uint32>(Player);
	Character.Name = TEXT("Kaito Ren");
	Character.CreatureLevel = 126;
	Character.Examine = {Headline(AC_UI_EXAMINE_TITLE, TEXT("Knight Kaito Ren")), Headline(AC_UI_EXAMINE_HERITAGE,
		TEXT("Male Sho")), Headline(AC_UI_EXAMINE_PROFESSION, TEXT("Life Caster")), Headline(AC_UI_EXAMINE_PK_STATUS,
		TEXT("Non-Player Killer")), Headline(AC_UI_EXAMINE_ALLEGIANCE, TEXT("The Silver Hand")), MiscLine(TEXT(""), TEXT("")),
		MiscLine(TEXT("Head/Chest/Groin"), TEXT("AL: 0/100/100")), MiscLine(TEXT(""), TEXT("")),
		MiscLine(TEXT("* = Unenchantable"), TEXT(""))};
	Examine(Player);
	Receive(Character);
	Domain->SyncPage();
	TestEqual(TEXT("A player's answer shows"), Domain->GetShownIid(), Player);
	TestTrue(TEXT("on the character page"), Window->Shows(Retail::CreaturePage) && Window->Shows(Retail::CharacterHeader) &&
		!Window->Shows(Retail::CreatureHeader) && !Window->Shows(Retail::ItemPage));
	TestEqual(TEXT("under the rank title and name"), Window->Texts.FindRef(Retail::DisplayedName),
		FString(TEXT("Knight Kaito Ren")));
	TestTrue(TEXT("with heritage, profession, PK status and allegiance"),
		Window->Texts.FindRef(Retail::HeritageText) == TEXT("Male Sho") &&
		Window->Texts.FindRef(Retail::ProfessionText) == TEXT("Life Caster") &&
		Window->Texts.FindRef(Retail::PlayerKillerText) == TEXT("Non-Player Killer") &&
		Window->Texts.FindRef(Retail::AllegianceText) == TEXT("The Silver Hand"));
	TestEqual(TEXT("and its level"), Window->Texts.FindRef(Retail::LevelValue), FString(TEXT("126")));
	TestEqual(TEXT("The misc rows keep their order and blanks"), Window->RowText(Retail::MiscInfoList),
		FString(TEXT("; Head/Chest/Groin | AL: 0/100/100; ; * = Unenchantable | ")));
	TestTrue(TEXT("The creature header's type is cleared"), Window->Texts.FindRef(Retail::CreatureType).IsEmpty());

	// The native backend has no client page to read: its title marks the character, and the headers stay empty.
	FAcUiAppraisalEvent NativeCharacter = Character;
	NativeCharacter.Examine.Reset();
	NativeCharacter.Flags &= ~AC_APPRAISAL_HAS_EXAMINE_TEXT;
	NativeCharacter.bCharacterTitle = true;
	Receive(NativeCharacter);
	Domain->SyncPage();
	TestTrue(TEXT("A native answer with a character's title refills the character page"),
		Window->Shows(Retail::CharacterHeader) && !Window->Shows(Retail::CreatureHeader));
	TestEqual(TEXT("under the name"), Window->Texts.FindRef(Retail::DisplayedName), FString(TEXT("Kaito Ren")));
	TestTrue(TEXT("with no header lines"), Window->Texts.FindRef(Retail::HeritageText).IsEmpty() &&
		Window->Texts.FindRef(Retail::AllegianceText).IsEmpty());

	// Switching between an item and a creature swaps the pages.
	Examine(Sword);
	Answer(MakeItemAppraisal(Sword, TEXT("Long Sword"), 2000, 250));
	Domain->SyncPage();
	TestTrue(TEXT("An item after a creature shows the item page"), Window->Shows(Retail::ItemPage) &&
		!Window->Shows(Retail::CreaturePage));
	TestTrue(TEXT("with its lines from the top"), !Window->Body().IsEmpty() && Window->Body()[0] == TEXT("Value: 2,000") &&
		Window->IsScrolledToTop(Retail::ItemText));
	Domain->FollowSelection(MakeSelection(Drudge));
	TestEqual(TEXT("Selecting a creature while it shows examines it"), Domain->AwaitingIid, Drudge);
	Receive(Creature);
	Domain->SyncPage();
	TestTrue(TEXT("and its answer brings the creature page back"), Window->Shows(Retail::CreaturePage) &&
		Window->Shows(Retail::CreatureHeader) && !Window->Shows(Retail::ItemPage));
	TestEqual(TEXT("under its name"), Window->Texts.FindRef(Retail::DisplayedName), FString(TEXT("Drudge Skulker")));
	TestTrue(TEXT("and no allegiance"), Window->Texts.FindRef(Retail::AllegianceText).IsEmpty());

	// A failed creature answer (ACE sends health alone) still shows the creature page: health's share, "???" for the
	// rest and for the level (Attribute2ndInfoRegion::Update, AttributeInfoRegion::Update).
	FAcUiAppraisalEvent Failed;
	Failed.Iid = static_cast<uint32>(Queen);
	Failed.Flags = AC_APPRAISAL_HAS_NAME | AC_APPRAISAL_HAS_CREATURE | AC_APPRAISAL_HAS_EXAMINE_TEXT;
	Failed.Name = TEXT("Olthoi Queen");
	Failed.CreatureHealth = 154;
	Failed.CreatureHealthMax = 308;
	Failed.Examine = {Headline(AC_UI_EXAMINE_SPECIES, TEXT("Olthoi"))};
	Examine(Queen);
	Receive(Failed);
	Domain->SyncPage();
	TestTrue(TEXT("A failed creature answer opens the creature page"), Domain->IsOpen() &&
		Domain->GetShownIid() == Queen && Window->Shows(Retail::CreaturePage) && !Window->Shows(Retail::ItemPage));
	TestEqual(TEXT("with no level"), Window->Texts.FindRef(Retail::LevelValue), FString(TEXT("???")));
	TestEqual(TEXT("unknown attributes and health's share alone"), Window->RowText(Retail::AttributeList),
		FString(TEXT("Strength | ???; Endurance | ???; Coordination | ???; Quickness | ???; Focus | ???; Self | ???; "
			"Health | 50 %; Stamina | ???; Mana | ???")));
	const TArray<FAcRetailListRow>& FailedRows = Window->LayoutRows.FindChecked(Retail::AttributeList);
	for (const FAcRetailListRow& Row : FailedRows)
	{
		TestFalse(TEXT("The failed assessment keeps the label's template color"), Row.Fields[0].TextColor.IsSet());
		TestEqual(TEXT("The failed assessment draws the value in yellow"), Row.Fields[1].TextColor.Get(0u),
			0xFFFFFF00u);
	}
	Examine(Drudge);
	Receive(Creature);
	Domain->SyncPage();
	for (const FAcRetailListRow& Row : Window->LayoutRows.FindChecked(Retail::AttributeList))
	{
		TestFalse(TEXT("A successful assessment restores the value's template color"), Row.Fields[1].TextColor.IsSet());
	}

	// An answer with no creature profile is an item's page, whatever its item type (InqCreature decides).
	FAcUiAppraisal Profileless;
	Profileless.Iid = Drudge;
	Profileless.bHasItemType = true;
	Profileless.ItemType = 0x10;
	Examine(Drudge);
	Answer(Profileless);
	Domain->SyncPage();
	TestTrue(TEXT("A creature answer without a profile shows the item page"), Domain->IsOpen() &&
		Window->Shows(Retail::ItemPage) && !Window->Shows(Retail::CreaturePage));
	Examine(Queen);
	Domain->OnBridgeLost();
	TestEqual(TEXT("Session loss clears the awaited object"), Domain->AwaitingIid, int64{0});
	return true;
}

// The installed spell and component tables as the spell page reads them.
class FAcExaminationTestAppearance final : public IAcOriginalViewUiAppearance
{
public:
	FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem&, EAcOriginalViewItemArtUse) const override { return {}; }
	FSlateFontInfo ResolveFont(FName, const FSlateFontInfo& StockFont) const override { return StockFont; }
	bool FindRetailSpellComponentById(uint32 ComponentId, FAcRetailSpellComponent& Out) const override
	{
		const FAcRetailSpellComponent* Found = Components.Find(ComponentId);
		if (Found)
		{
			Out = *Found;
		}
		return Found != nullptr;
	}
	const AcCore::FSpellBase* FindRetailSpell(uint32 SpellId) const override { return Spells.Find(SpellId); }

	TMap<uint32, AcCore::FSpellBase> Spells;
	TMap<uint32, FAcRetailSpellComponent> Components;
};

static FAcUiInventoryItem MakeHeldItem(int64 Iid, int64 Wcid, int32 Ordinal)
{
	FAcUiInventoryItem Item;
	Item.Iid = Iid;
	Item.Wcid = Wcid;
	Item.ParentIid = 0x50000001;
	Item.Ordinal = Ordinal;
	Item.StackSize = 5;
	Item.MaxStackSize = 100;
	return Item;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailExaminationInscriptionTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ExaminationInscription",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailExaminationInscriptionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = CreateRetailBackendTestWorld();
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailExaminationDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailExaminationDomain>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetInventoryDomain() : nullptr;
	UAcInscriptionDomain* Authority = Inventory ? Inventory->GetInscription() : nullptr;
	if (!TestNotNull(TEXT("The world has Examine"), Domain) || !TestNotNull(TEXT("The world has inscription authority"), Authority))
	{
		return false;
	}

	constexpr int64 Book = 0x80000321;
	Inventory->GetModel()->ReplaceSnapshot(true, true, 0, 1, 1, 0x50000001u, 1, 0,
		1000, 0, 100, 6, 102, 7, 1, 0, 1, {MakeHeldItem(Book, 364, 0)});
	FAcUiInventoryDetail Detail{};
	Detail.Iid = Book;
	Detail.PlayerEpoch = 1;
	Detail.State = EAcUiInventoryDetailState::Known;
	Detail.Extras.Inscription.Flags = AC_ITEM_INSCRIPTION_READ | AC_ITEM_INSCRIPTION_INSCRIBABLE;
	Inventory->GetModel()->SetItemDetail(Detail);
	TArray<int64> SentItems;
	TArray<FString> SentTexts;
	Authority->ConnectForTesting(Inventory, nullptr,
		[&](uint32, uint32 Iid, const FString& Words, uint32& OutSequence)
		{
			SentItems.Add(Iid);
			SentTexts.Add(Words);
			OutSequence = 1;
			return true;
		});

	const TSharedRef<FAcExaminationTestWindow> Window = MakeShared<FAcExaminationTestWindow>();
	Domain->Window = Window;
	ON_SCOPE_EXIT { Domain->Release(); };
	Bridge->SendObjectCommand(AC_USE_VERB_EXAMINE, static_cast<uint32>(Book));
	Domain->HandleAppraisal(MakeItemAppraisal(Book, TEXT("Book"), 450, 460));
	Domain->SyncPage();
	UAcRetailWindowSurface* Surface = Domain->EnsureSurface();
	if (!TestNotNull(TEXT("The hosted window has a surface"), Surface) ||
		!TestTrue(TEXT("The owned book's field takes a press"), Surface->OnEditPressed({60, 340})))
	{
		return false;
	}
	Surface->OnEditCharacter(TEXT('A'));
	Domain->SyncPage();
	TestEqual(TEXT("Typing previews the draft"), Window->Texts.FindRef(AcExaminationRetail::InscriptionText), FString(TEXT("A")));
	TestTrue(TEXT("Typing does not send"), SentItems.IsEmpty());
	TestFalse(TEXT("A press outside the field ends the edit"), Surface->OnEditPressed({60, 100}));
	Surface->OnEditFocusLost();
	TestTrue(TEXT("Leaving the field sends its book and draft exactly once"),
		SentItems == TArray<int64>{Book} && SentTexts == TArray<FString>{TEXT("A")});

	Authority->OnBridgeLost();
	Detail.Extras.Inscription.ScribeName = TEXT("Another Scribe");
	Inventory->GetModel()->SetItemDetail(Detail);
	Domain->SyncPage();
	TestFalse(TEXT("The field rejects edits to another scribe's book"), Surface->OnEditPressed({60, 340}));
	TestFalse(TEXT("Its field does not take typing"), Surface->OnEditCharacter(TEXT('B')));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailExaminationSpellPageTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ExaminationSpellPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailExaminationSpellPageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	namespace Retail = AcExaminationRetail;
	UWorld* World = CreateRetailBackendTestWorld();
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailExaminationDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailExaminationDomain>() : nullptr;
	UAcUiModel* UiModel = Bridge ? Bridge->GetUiModel() : nullptr;
	UAcUiInventoryModel* Inventory = Bridge ? Bridge->GetInventoryModel() : nullptr;
	UAcCharacterModel* Character = Bridge ? Bridge->GetCharacterModel() : nullptr;
	UAcTargetedUseDomain* TargetedUse = Bridge ? Bridge->GetDomain<UAcTargetedUseDomain>() : nullptr;
	if (!TestNotNull(TEXT("a game world has the examination window"), Domain) || !TestNotNull(TEXT("the UI model"), UiModel) ||
		!TestNotNull(TEXT("the inventory"), Inventory) || !TestNotNull(TEXT("the character"), Character) ||
		!TestNotNull(TEXT("and the target modes"), TargetedUse))
	{
		return false;
	}
	const TSharedRef<FAcExaminationTestWindow> Window = MakeShared<FAcExaminationTestWindow>();
	const TSharedRef<FAcExaminationTestAppearance> Appearance = MakeShared<FAcExaminationTestAppearance>();
	Domain->Window = Window;
	Domain->WindowAppearance = Appearance;
	ON_SCOPE_EXIT { Domain->Release(); };

	// A war spell of three components, the first of which the player holds; War Magic at 100.
	constexpr uint32 FrostBolt = 0x1234;
	constexpr uint32 Shortest = 0x1235;
	constexpr uint32 LeadScarab = 1;
	constexpr uint32 RedTaper = 63;
	constexpr uint32 Hyssop = 7;
	constexpr uint32 Unknown = 999;
	AcCore::FSpellBase& Spell = Appearance->Spells.Add(FrostBolt);
	Spell.Name = "Frost Bolt";
	Spell.Description = "Shoots a bolt of cold.";
	Spell.School = 1;
	Spell.Icon = 0x06001234u;
	Spell.Flags = 0x10;
	Spell.BaseMana = 1200;
	Spell.ManaPerTarget = 10;
	Spell.Duration = 1800.0;
	Spell.BaseRange = 5.0f;
	Spell.RangePerSkill = 0.5f;
	Spell.Formula = {LeadScarab, RedTaper, Hyssop};
	Appearance->Components.Add(LeadScarab, {LeadScarab, 0, 0x06002001u, TEXT("Lead Scarab"), 691});
	Appearance->Components.Add(RedTaper, {RedTaper, 3, 0x06002002u, TEXT("Red Taper"), 1000});
	Appearance->Components.Add(Hyssop, {Hyssop, 1, 0x06002003u, TEXT("Hyssop"), 1001});
	FAcCharacterSkillValue WarMagic;
	WarMagic.Id = 34;
	// #5697: the range reads retail's skill level (start and ranks), not the base value with its attribute part.
	WarMagic.BaseValue = 160;
	WarMagic.Level = 100;
	WarMagic.bLevelKnown = true;
	FAcUiModelTestAccess::SetCharacter(*Character, 50, 0, 0, 0, {}, {}, {WarMagic}, {}, {});
	const auto Hold = [Inventory](TArray<FAcUiInventoryItem> Items)
	{
		const int32 Count = Items.Num();
		Inventory->ReplaceSnapshot(true, true, 0, 1, 1, 0x50000001u, static_cast<uint64>(Inventory->GetGeneration() + 1), 0,
			1000, 0, 100, 6, 102, 7, Count, 0, Count, MoveTemp(Items));
	};
	Hold({MakeHeldItem(0x80000301, 691, 0)});

	// The spell bar's examine: the window shows the spell page at once, with no appraisal to wait for.
	constexpr int64 Sword = 0x80000101;
	const auto Examine = [Bridge](int64 Iid) { Bridge->SendObjectCommand(AC_USE_VERB_EXAMINE, static_cast<uint32>(Iid)); };
	Examine(Sword);
	Domain->ExamineSpell(FrostBolt);
	if (!TestTrue(TEXT("Examining a spell opens the window"), Domain->IsOpen()) ||
		!TestEqual(TEXT("on the spell"), Domain->GetShownSpellId(), FrostBolt))
	{
		return false;
	}
	TestEqual(TEXT("and drops the object examine waited on"), Domain->AwaitingIid, int64{0});
	Domain->SyncPage();
	TestTrue(TEXT("The spell page shows, the others do not"), Window->Shows(Retail::SpellPage) &&
		!Window->Shows(Retail::ItemPage) && !Window->Shows(Retail::CreaturePage));
	TestEqual(TEXT("The title is the spell's name"), Window->Texts.FindRef(Retail::DisplayedName), FString(TEXT("Frost Bolt")));
	TestEqual(TEXT("The school"), Window->Texts.FindRef(Retail::SchoolText), FString(TEXT("School: War Magic")));
	TestEqual(TEXT("The mana and its cost per target"), Window->Texts.FindRef(Retail::ManaText),
		FString(TEXT("Mana: 1,200 + 10 per target")));
	TestEqual(TEXT("The duration in whole minutes"), Window->Texts.FindRef(Retail::DurationText),
		FString(TEXT("Duration: 30 min.")));
	TestEqual(TEXT("The range from the school's skill level, in yards"), Window->Texts.FindRef(Retail::RangeText),
		FString(TEXT("Range: 60.1 yds.")));
	const FAcOriginalViewItemSlot* Icon = Window->Icons.Find(Retail::SpellIcon);
	TestTrue(TEXT("The icon is the spell's, with its scarab's level and its bitfield"), Icon && Icon->bSpell &&
		Icon->Icon == 0x06001234u && Icon->SpellPowerLevel == 1u && Icon->SpellBitfield == 0x10u);
	TestEqual(TEXT("The text is the description, then the components"), FString::Join(Window->Document(Retail::SpellText),
		TEXT("|")), FString(TEXT("Shoots a bolt of cold.||COMPONENTS:|     Lead Scarab|     Red Taper|     Hyssop")));
	TestTrue(TEXT("from its top"), Window->IsScrolledToTop(Retail::SpellText));
	TestEqual(TEXT("The formula list is centred on its spot, an icon wide per component"),
		Window->Positions.FindRef(Retail::FormulaList), FIntPoint(102, 298));
	TestEqual(TEXT("three icons wide"), Window->Sizes.FindRef(Retail::FormulaList), FIntPoint(96, 32));
	const auto Formula = [&Window]()
	{
		// Each row as "<icon>:<ghosted>", ghosted when its overlay shows.
		TArray<FString> Shown;
		for (const FAcRetailListRow& Row : Window->LayoutRows.FindRef(Retail::FormulaList))
		{
			uint32 RowIcon = 0;
			bool bGhosted = false;
			for (const FAcRetailListField& Field : Row.Fields)
			{
				RowIcon = Field.ItemIcon ? Field.ItemIcon->Icon : RowIcon;
				bGhosted |= Field.ElementId == Retail::FormulaGhost && Field.bVisible.Get(false);
			}
			Shown.Add(FString::Printf(TEXT("%08X:%d"), RowIcon, bGhosted ? 1 : 0));
		}
		return FString::Join(Shown, TEXT(" "));
	};
	TestEqual(TEXT("A formula row per component, ghosted where the player holds none"), Formula(),
		FString(TEXT("06002001:0 06002002:1 06002003:1")));

	// The ghosting follows the inventory.
	Window->Scrolls.Reset();
	Hold({MakeHeldItem(0x80000301, 691, 0), MakeHeldItem(0x80000302, 1001, 1)});
	Domain->SyncPage();
	TestEqual(TEXT("A component picked up is no longer ghosted"), Formula(), FString(TEXT("06002001:0 06002002:1 06002003:0")));
	TestFalse(TEXT("and the text keeps its place"), Window->Scrolls.Contains(Retail::SpellText));

	// The boundaries: under a minute reads in seconds, a minute in minutes, no duration or range leaves the line empty;
	// an unknown component has neither a row nor a line.
	AcCore::FSpellBase& Brief = Appearance->Spells.Add(Shortest);
	Brief.Name = "Brief";
	Brief.Duration = 59.9;
	Brief.Formula = {Unknown};
	Domain->ExamineSpell(Shortest);
	Domain->SyncPage();
	TestEqual(TEXT("59 s reads in seconds"), Window->Texts.FindRef(Retail::DurationText), FString(TEXT("Duration: 59 sec.")));
	TestTrue(TEXT("no range, no line"), Window->Texts.FindRef(Retail::RangeText).IsEmpty());
	TestEqual(TEXT("no mana reads 0"), Window->Texts.FindRef(Retail::ManaText), FString(TEXT("Mana: 0")));
	TestEqual(TEXT("an unknown component is left out"), FString::Join(Window->Document(Retail::SpellText), TEXT("|")),
		FString(TEXT("|COMPONENTS:")));
	TestTrue(TEXT("and has no row"), Window->LayoutRows.FindRef(Retail::FormulaList).IsEmpty());
	Brief.Duration = 60.0;
	Domain->SyncPage();
	TestEqual(TEXT("60 s reads as a minute"), Window->Texts.FindRef(Retail::DurationText), FString(TEXT("Duration: 1 min.")));
	Brief.Duration = -1.0;
	Domain->SyncPage();
	TestTrue(TEXT("no duration, no line"), Window->Texts.FindRef(Retail::DurationText).IsEmpty());
	Brief.Icon = 0x06001235u;
	Brief.Formula = {193}; // The highest scarab keys backdrop 10 for a level VIII spell.
	Domain->SyncPage();
	const FAcOriginalViewItemSlot HighLevelIcon = Window->Icons.FindRef(Retail::SpellIcon);
	TestTrue(TEXT("A level VIII spell gets its formula's tier 10 backdrop"),
		HighLevelIcon.bHasItem && HighLevelIcon.SpellPowerLevel == 10u);

	// An object's examine answered replaces the spell page.
	Examine(Sword);
	UiModel->OnAppraisal.Broadcast(MakeItemAppraisal(Sword, TEXT("Long Sword"), 1234, 250));
	Domain->SyncPage();
	TestEqual(TEXT("An object examined later shows its page"), Domain->GetShownSpellId(), 0u);
	TestTrue(TEXT("the item page"), Window->Shows(Retail::ItemPage) && !Window->Shows(Retail::SpellPage));
	TestEqual(TEXT("under its name"), Window->Texts.FindRef(Retail::DisplayedName), FString(TEXT("Long Sword")));

	// The examine target mode: a spell slot's pick examines the spell and ends the mode; the other modes take no spell.
	if (TestTrue(TEXT("The toolbar's Examine arms"), TargetedUse->BeginPick(EAcTargetMode::Examine)))
	{
		TestTrue(TEXT("a spell slot's pick is taken"), TargetedUse->AcquireSpell(FrostBolt));
		TestTrue(TEXT("and shows the spell page"), Domain->GetShownSpellId() == FrostBolt && Domain->IsOpen());
		TestFalse(TEXT("the mode is over"), TargetedUse->IsArmed());
	}
	if (TestTrue(TEXT("Use arms"), TargetedUse->BeginPick(EAcTargetMode::Use)))
	{
		Domain->ExamineSpell(Shortest);
		TestFalse(TEXT("Use takes no spell"), TargetedUse->AcquireSpell(FrostBolt));
		TestEqual(TEXT("and examines nothing"), Domain->GetShownSpellId(), Shortest);
		TargetedUse->Cancel();
	}
	return true;
}

#endif
