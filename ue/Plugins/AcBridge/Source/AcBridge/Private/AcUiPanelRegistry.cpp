#include "AcUiPanelRegistry.h"

#include "AcBookDomain.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcEditHudDomain.h"
#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "AcInventoryWidget.h"
#include "AcLobbyScreen.h"
#include "AcMagicDomain.h"
#include "AcPreWorldScreen.h"
#include "AcRetailCreationScreen.h"
#include "AcRetailRosterScreen.h"
#include "AcRetailEnvPanelDomain.h"
#include "AcRetailJournalDomain.h"
#include "AcRetailMapDomain.h"
#include "AcRetailMiniGameDomain.h"
#include "AcRetailUiDomain.h"
#include "AcSettingsWidget.h"
#include "AcSocialDomain.h"
#include "AcUiFocusPolicy.h"
#include "AcUiWindowManager.h"
#include "MattekarMapSubsystem.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/GameViewportSubsystem.h"
#include "Blueprint/UserWidget.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Layout/Geometry.h"
#include "Slate/SGameLayerManager.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SViewport.h"

static const FName GAcUiSystemMenuId(TEXT("SystemMenu"));
static const FName GAcUiPreWorldId(TEXT("PreWorld"));
/** ADR 0054: the built-in server lobby, a shell like the pre-world. */
static const FName GAcUiLobbyId(TEXT("Lobby"));
static const FName GAcUiMapId(TEXT("Map"));
static const FName GAcUiInventoryId(TEXT("Inventory"));
static const FName GAcUiCharacterSheetId(TEXT("CharacterSheet"));
static const FName GAcUiMagicId(TEXT("Magic"));
static const FName GAcUiSocialId(TEXT("Social"));
static const FName GAcUiMiniGameId(TEXT("MiniGame"));
static const FName GAcUiBookId(TEXT("Book"));
static const FName GAcUiJournalId(TEXT("Journal"));

static FName UiLayoutSourceName(EAcLayoutSource Source)
{
	switch (Source)
	{
	case EAcLayoutSource::Character: return TEXT("character");
	case EAcLayoutSource::Account: return TEXT("account");
	case EAcLayoutSource::Game: break;
	}
	return TEXT("game");
}

TConstArrayView<FAcUiPanelDescriptor> AcUiPanels::GetDescriptors()
{
	using ETier = EAcUiTier;
	using EZone = EAcUiZone;
	using EControl = EAcUiPanelControl;
	// Ids are the panels' own GetHudPanelId() values (ADR 0046: stable persistence and
	// registry keys). Toggle actions are AcInputActionCatalog ids. Sizes are outer frame sizes
	// in layout units, default then minimum (ADR 0046 P3 section 6.3).
	static const FAcUiPanelDescriptor Descriptors[] = {
		{TEXT("Vitals"), ETier::Hud, EZone::PlayerColumn, EControl::ReadOnly},
		// P4-6 (#2220): the helpful and harmful effects indicators under the vitals; a click opens Magic.
		{TEXT("Effects"), ETier::Hud, EZone::PlayerColumn, EControl::ReadOnly},
		// #2190: the effects the player pinned, a row under the effects indicator; a click opens Magic on one.
		{TEXT("EffectPins"), ETier::Hud, EZone::PlayerColumn, EControl::ReadOnly},
		// #2401: the fellowship, a row per member under the pinned effects; shown only in a fellowship.
		{TEXT("Fellowship"), ETier::Hud, EZone::PlayerColumn, EControl::ReadOnly},
		{TEXT("Target"), ETier::Hud, EZone::AwarenessColumn, EControl::ReadOnly},
		{TEXT("Radar"), ETier::Hud, EZone::AwarenessColumn, EControl::ReadOnly},
		// ADR 0039 / P4-5: the link status dot in the radar's top-right corner (#2248); read-only, its details in its tooltip.
		{TEXT("LinkStatus"), ETier::Hud, EZone::AwarenessColumn, EControl::ReadOnly},
		// #8743: the Remote Arrow, the destination arrow at 3x on its own; shown while the Radar's option is on. No zone:
		// it first sits centred, its top at 12% of the screen's height, over the window band, and is placed by Edit HUD.
		{TEXT("RemoteArrow"), ETier::Hud, EZone::None, EControl::ReadOnly},
		{TEXT("ActionBar"), ETier::Hud, EZone::CombatCluster, EControl::ReadOnly},
		{TEXT("JumpBar"), ETier::Hud, EZone::CombatCluster, EControl::ReadOnly},
		// The user's call of 2026-11-16: bottom-right, over the menu bar.
		{TEXT("ItemShortcuts"), ETier::Hud, EZone::MenuBar, EControl::ReadOnly},
		{TEXT("Chat"), ETier::Hud, EZone::ChatCorner, EControl::ReadOnly, NAME_None, true},
		{TEXT("Chat.Combat"), ETier::Hud, EZone::ChatCorner, EControl::ReadOnly, NAME_None, true, true},
		// F6b: the game's own lines, in its words (server-authored text); read-only, never placed.
		{TEXT("Notifications"), ETier::Hud, EZone::Notifications, EControl::ReadOnly, NAME_None, true},
		// #2414: a fellowship invitation while the Social window is closed (the inviter's name is the server's),
		// under the game's lines and above every window; Accept and Decline take the pointer. Never placed.
		{TEXT("FellowshipInvite"), ETier::Hud, EZone::Notifications, EControl::ReadOnly, NAME_None, true},
		{TEXT("AllegianceRequest"), ETier::Hud, EZone::Notifications, EControl::ReadOnly, NAME_None, true},
		// #2902: the server's popups and yes/no questions (its words), centred a little high as retail's dialogs, above
		// every window; OK, or Yes and No, take the pointer. Never placed.
		{TEXT("ServerDialog"), ETier::Hud, EZone::Notifications, EControl::ReadOnly, NAME_None, true},
		// #9506: the shortcuts or spells under a held gamepad trigger, over the action bar and above every window, only
		// while it is held. Never placed.
		{TEXT("GamepadCross"), ETier::Hud, EZone::Notifications, EControl::ReadOnly},
		// #2209: the name of what is under the pointer (names the server authored); read-only, it places
		// itself and passes the pointer through.
		{TEXT("WorldTooltip"), ETier::Hud, EZone::WorldTooltip, EControl::ReadOnly, NAME_None, true},
		// P4-7 (#2225): the menu bar, bottom-right; its buttons toggle windows through their own keys' owners.
		{TEXT("MenuBar"), ETier::Hud, EZone::MenuBar, EControl::ReadOnly},
		// #2624: the experience bar, a thin meter centred at the very bottom under the combat cluster; read-only, its
		// numbers in its tooltip.
		{TEXT("Experience"), ETier::Hud, EZone::CombatCluster, EControl::ReadOnly},
		// ADR 0046 P5-1: the Edit HUD toolbar (Done, Reset, Cancel), shown only while the HUD is being edited;
		// opening it enters Edit HUD, closing it is Done. It places itself (top centre) and is never placed.
		{AcUiPanels::EditHudPanelId, ETier::Hud, EZone::None, EControl::OpenClose, TEXT("ui.edit_hud")},
		// On the kit since P3-14: the pack column replaced the details pane, so it is narrower.
		// #8710: the window sizes to its occupied rows up to DefaultSize.Y; MinSize.Y is the collapsed-band minimum
		// (GetEffectiveResizeMinimumSize keeps at least one row under an open paper doll).
		{GAcUiInventoryId, ETier::Window, EZone::WindowBand, EControl::OpenClose, TEXT("ui.inventory"), false, false,
			FVector2D(484.0, 680.0), FVector2D(400.0, 300.0)},
		// On the kit since P3-21: it opens at its size before the kit and resizes down to a minimum
		// its six tabs fit at Text Scale 1.5 (they wrap there), narrow enough to bring its columns together.
		{GAcUiCharacterSheetId, ETier::Window, EZone::WindowBand, EControl::OpenClose, TEXT("ui.character_sheet"),
			false, false, FVector2D(820.0, 640.0), FVector2D(540.0, 420.0)},
		// Magic, Social and Journal are on the kit: each opens at its size and resizes down to it
		// (Magic's and Social's sizes before the kit; the Journal takes Magic's, for its vellum pages).
		{TEXT("Magic"), ETier::Window, EZone::WindowBand, EControl::ToggleOnly, TEXT("ui.magic"), false, false,
			FVector2D(540.0, 650.0), FVector2D(540.0, 650.0)},
		{TEXT("Social"), ETier::Window, EZone::WindowBand, EControl::ToggleOnly, TEXT("ui.social"), false, false,
			FVector2D(430.0, 570.0), FVector2D(430.0, 570.0)},
		{TEXT("Journal"), ETier::Window, EZone::WindowBand, EControl::ToggleOnly, TEXT("ui.journal"), false, false,
			FVector2D(540.0, 650.0), FVector2D(540.0, 650.0)},
		{GAcUiMapId, ETier::Window, EZone::ViewportCentre, EControl::OpenClose, TEXT("ui.map")},
		// #2903: the barber's window, opened by the server's barber session (no key) and closed by Cancel; centred
		// on screen (the user's call), not docked. It resizes down to a minimum its rows and the face still fit.
		{TEXT("Barber"), ETier::Window, EZone::ViewportCentre, EControl::CloseOnly, NAME_None, false, false,
			FVector2D(780.0, 560.0), FVector2D(620.0, 440.0)},
		// #3225: the chess board, shown while retail's chess window is (using a game board in the world opens it; no
		// key) and closed by hiding it (the game goes on); centred on screen, the game being the player's focus. It
		// resizes down to a minimum the board, its status line and the footer still fit (the board scales).
		{TEXT("MiniGame"), ETier::Window, EZone::ViewportCentre, EControl::CloseOnly, NAME_None, false, false,
			FVector2D(440.0, 540.0), FVector2D(360.0, 460.0)},
		// #3987: the book being read, shown while retail's book window is (using a book, note or letter opens it; no
		// key) and closed by hiding it, which closes the book; centred on screen, the reading being the player's focus.
		// Sized for a page of about 1,000 characters at the page's prose size; a longer page scrolls. The page's
		// words are the server's (bServerAuthoredText).
		{TEXT("Book"), ETier::Window, EZone::ViewportCentre, EControl::CloseOnly, NAME_None, true, false,
			FVector2D(460.0, 600.0), FVector2D(360.0, 440.0)},
		// #7423: the feedback window, opened from the System Menu's Feedback, /feedback or /bug (no key) and
		// centred on screen while the player writes. Sized for the message, the screenshot's preview and the
		// privacy note; a short frame scrolls.
		{TEXT("Feedback"), ETier::Window, EZone::ViewportCentre, EControl::CloseOnly, NAME_None, true, false,
			FVector2D(520.0, 690.0), FVector2D(440.0, 480.0)},
		// P3-27c: the chat colours, opened from a chat window's log or tab menu (no key), placed in the
		// window zone's cascade as the other windows are. Not "Chat.Settings": a Chat.<id> panel id is a
		// chat tab's window.
		{TEXT("ChatSettings"), ETier::Window, EZone::WindowBand, EControl::OpenClose, NAME_None, false, false,
			FVector2D(640.0, 480.0), FVector2D(560.0, 440.0)},
		{TEXT("MusicLab"), ETier::Window, EZone::WindowBand, EControl::OpenClose, NAME_None, false, false,
			FVector2D(480.0, 620.0), FVector2D(400.0, 400.0)},
		// #8743: Find Target (find_target.md), in the window cascade; its key, ui.find_target, is unbound by default (Ctrl+F
		// is the window search's) and does nothing while Settings > Interface's Enable Find Target is off.
		{TEXT("FindTarget"), ETier::Window, EZone::WindowBand, EControl::OpenClose, TEXT("ui.find_target"), false, false,
			FVector2D(460.0, 476.0), FVector2D(400.0, 400.0)},
		// The contextual windows dock beside the Inventory (ADR 0046 P3, AcUiWindowManagerDocking*.cpp):
		// Vendor, Crafting and Housing on its left, the loot tray below it (else on its left). Each
		// window reads its size and minimum here (the loot window since P3-15, the Vendor since P3-18,
		// Crafting since P3-23, Housing since P3-24), which docking lays out. The Vendor's close ends
		// the session through the client (P3-18a); Housing's is a local dismiss until the marker is
		// used again (P3-24). The Vendor's minimum width (640) lets docking shrink it beside the
		// Inventory inside the 1080p window zone (1239 wide beside the native target frame, ADR 0046 P4-2:
		// 755 left of the Inventory) rather than spill the pair over the player column; the minimum still
		// matters at a smaller layout (UI Scale 1.25 on 1280x720). Salvage's minimum is one row of its slots under
		// the hint, over its footer (the slots reflow and scroll): a player who salvages a few items at a time keeps
		// it small.
		{TEXT("Vendor"), ETier::Contextual, EZone::BesideInventory, EControl::CloseOnly, NAME_None, false, false,
			FVector2D(840.0, 620.0), FVector2D(640.0, 500.0), GAcUiInventoryId, {EAcUiDockEdge::Left}},
		// #8710: starts at one row of slots (with 14-unit ACUI glow clearance) and grows to its content up to 3 rows.
		{TEXT("ExternalContainer"), ETier::Contextual, EZone::BesideInventory, EControl::CloseOnly, NAME_None, false, false,
			FVector2D(760.0, 131.0), FVector2D(560.0, 120.0), GAcUiInventoryId, {EAcUiDockEdge::Below, EAcUiDockEdge::Left},
			true},
		{TEXT("CraftingSalvage"), ETier::Contextual, EZone::BesideInventory, EControl::CloseOnly, NAME_None, false, false,
			FVector2D(520.0, 560.0), FVector2D(300.0, 230.0), GAcUiInventoryId, {EAcUiDockEdge::Left}},
		{TEXT("HousingContext"), ETier::Contextual, EZone::BesideInventory, EControl::CloseOnly, NAME_None, false, false,
			FVector2D(500.0, 560.0), FVector2D(400.0, 360.0), GAcUiInventoryId, {EAcUiDockEdge::Left}},
		// #3019: the trade window, opened by the game when a trade registers (no key) and closed by ending the trade.
		{TEXT("Trade"), ETier::Contextual, EZone::BesideInventory, EControl::CloseOnly, NAME_None, false, false,
			FVector2D(420.0, 520.0), FVector2D(340.0, 400.0), GAcUiInventoryId, {EAcUiDockEdge::Left}},
		{GAcUiSystemMenuId, ETier::Shell, EZone::None, EControl::OpenClose},
		{GAcUiPreWorldId, ETier::Shell, EZone::None, EControl::ReadOnly},
		{GAcUiLobbyId, ETier::Shell, EZone::None, EControl::ReadOnly},
	};
	return MakeArrayView(Descriptors);
}

EAcUiZone AcUiPanels::FindPlacementZone(FName Id, bool bFramed)
{
	const FAcUiPanelDescriptor* Descriptor = FindDescriptor(Id);
	return Descriptor != nullptr ? Descriptor->DefaultZone : bFramed ? EAcUiZone::WindowBand : EAcUiZone::None;
}

bool AcUiPanels::IsWindowZone(EAcUiZone Zone)
{
	return Zone == EAcUiZone::WindowBand || Zone == EAcUiZone::BesideInventory;
}

const FAcUiPanelDescriptor* AcUiPanels::FindDescriptor(FName Id)
{
	for (const FAcUiPanelDescriptor& Descriptor : GetDescriptors())
	{
		if (Descriptor.Id == Id)
		{
			return &Descriptor;
		}
	}
	if (IsChatTabPanelId(Id))
	{
		// Every chat tab's window is what the listed Chat.Combat is (the Combat tab's).
		static const FAcUiPanelDescriptor ChatTab{TEXT("Chat.Tab"), EAcUiTier::Hud, EAcUiZone::ChatCorner,
			EAcUiPanelControl::ReadOnly, NAME_None, true, true};
		return &ChatTab;
	}
	if (IsSpellBarWindowPanelId(Id))
	{
		// #2590: every split spell bar window is a HUD element beside the spell bar, made only by a drag.
		static const FAcUiPanelDescriptor SpellBarWindow{TEXT("ActionBar.Window"), EAcUiTier::Hud,
			EAcUiZone::CombatCluster, EAcUiPanelControl::ReadOnly, NAME_None, false, true};
		return &SpellBarWindow;
	}
	return nullptr;
}

bool AcUiPanels::IsListedPanelId(FName Id)
{
	return GetDescriptors().ContainsByPredicate([Id](const FAcUiPanelDescriptor& Descriptor)
	{
		return Descriptor.Id == Id;
	});
}

bool AcUiPanels::IsChatTabPanelId(FName Id)
{
	const FString Key = Id.ToString();
	const FString Prefix = FString(AcLayoutProfileFormat::ChatPanelKey) + TEXT(".");
	// Panel ids compare ignoring case (FName, and the profile's keys).
	return Key.StartsWith(Prefix, ESearchCase::IgnoreCase) &&
		AcLayoutProfileFormat::IsValidChatTabId(Key.RightChop(Prefix.Len()));
}

bool AcUiPanels::IsSpellBarWindowPanelId(FName Id)
{
	int32 MainTab = 0;
	return AcLayoutProfileFormat::ParseSpellBarWindowKey(Id.ToString(), MainTab);
}

FText AcUiPanels::GetDisplayName(FName Id)
{
	static const TPair<const TCHAR*, FText> Names[] = {
		{TEXT("Vitals"), NSLOCTEXT("MattekarPanels", "Vitals", "Vitals")},
		{TEXT("Effects"), NSLOCTEXT("MattekarPanels", "Effects", "Effects")},
		{TEXT("EffectPins"), NSLOCTEXT("MattekarPanels", "EffectPins", "Pinned Effects")},
		{TEXT("Fellowship"), NSLOCTEXT("MattekarPanels", "Fellowship", "Fellowship")},
		{TEXT("Target"), NSLOCTEXT("MattekarPanels", "Target", "Target")},
		{TEXT("Radar"), NSLOCTEXT("MattekarPanels", "Radar", "Radar")},
		{TEXT("LinkStatus"), NSLOCTEXT("MattekarPanels", "LinkStatus", "Connection")},
		{TEXT("RemoteArrow"), NSLOCTEXT("MattekarPanels", "RemoteArrow", "Remote Arrow")},
		{TEXT("ActionBar"), NSLOCTEXT("MattekarPanels", "ActionBar", "Action Bar")},
		{TEXT("JumpBar"), NSLOCTEXT("MattekarPanels", "JumpBar", "Jump Meter")},
		{TEXT("ItemShortcuts"), NSLOCTEXT("MattekarPanels", "ItemShortcuts", "Item Shortcuts")},
		{TEXT("GamepadCross"), NSLOCTEXT("MattekarPanels", "GamepadCross", "Gamepad Shortcuts")},
		{TEXT("Chat"), NSLOCTEXT("MattekarPanels", "Chat", "Chat")},
		{TEXT("Notifications"), NSLOCTEXT("MattekarPanels", "Notifications", "Messages")},
		{TEXT("FellowshipInvite"), NSLOCTEXT("MattekarPanels", "FellowshipInvite", "Fellowship Invitation")},
		{TEXT("AllegianceRequest"), NSLOCTEXT("MattekarPanels", "AllegianceRequest", "Allegiance Request")},
		{TEXT("ServerDialog"), NSLOCTEXT("MattekarPanels", "ServerDialog", "Game Message")},
		{TEXT("WorldTooltip"), NSLOCTEXT("MattekarPanels", "WorldTooltip", "World Tooltip")},
		{TEXT("MenuBar"), NSLOCTEXT("MattekarPanels", "MenuBar", "Menu Bar")},
		{TEXT("Experience"), NSLOCTEXT("MattekarPanels", "Experience", "Experience")},
		{TEXT("EditHud"), NSLOCTEXT("MattekarPanels", "EditHud", "Edit HUD")},
		{TEXT("Inventory"), NSLOCTEXT("MattekarPanels", "Inventory", "Inventory")},
		{TEXT("CharacterSheet"), NSLOCTEXT("MattekarPanels", "CharacterSheet", "Character")},
		{TEXT("Magic"), NSLOCTEXT("MattekarPanels", "Magic", "Magic")},
		{TEXT("Social"), NSLOCTEXT("MattekarPanels", "Social", "Social")},
		{TEXT("Journal"), NSLOCTEXT("MattekarPanels", "Journal", "Journal")},
		{TEXT("Map"), NSLOCTEXT("MattekarPanels", "Map", "Map")},
		{TEXT("Barber"), NSLOCTEXT("MattekarPanels", "Barber", "Barber")},
		{TEXT("MiniGame"), NSLOCTEXT("MattekarPanels", "MiniGame", "Chess")},
		{TEXT("Book"), NSLOCTEXT("MattekarPanels", "Book", "Book")},
		{TEXT("Feedback"), NSLOCTEXT("MattekarPanels", "Feedback", "Send Feedback")},
		{TEXT("ChatSettings"), NSLOCTEXT("MattekarPanels", "ChatSettings", "Chat Settings")},
		{TEXT("FindTarget"), NSLOCTEXT("MattekarPanels", "FindTarget", "Find Target")},
		{TEXT("Vendor"), NSLOCTEXT("MattekarPanels", "Vendor", "Vendor")},
		{TEXT("ExternalContainer"), NSLOCTEXT("MattekarPanels", "ExternalContainer", "Container")},
		{TEXT("CraftingSalvage"), NSLOCTEXT("MattekarPanels", "CraftingSalvage", "Salvage")},
		{TEXT("HousingContext"), NSLOCTEXT("MattekarPanels", "HousingContext", "Housing")},
		{TEXT("Trade"), NSLOCTEXT("MattekarPanels", "Trade", "Trade")},
		{TEXT("SystemMenu"), NSLOCTEXT("MattekarPanels", "SystemMenu", "System Menu")},
		{TEXT("PreWorld"), NSLOCTEXT("MattekarPanels", "PreWorld", "Character Select")},
		{TEXT("Lobby"), NSLOCTEXT("MattekarPanels", "Lobby", "Server Lobby")},
	};
	for (const TPair<const TCHAR*, FText>& Name : Names)
	{
		if (Id == FName(Name.Key))
		{
			return Name.Value;
		}
	}
	if (IsChatTabPanelId(Id))
	{
		return NSLOCTEXT("MattekarPanels", "ChatTab", "Chat Window");
	}
	int32 SpellTab = 0;
	if (AcLayoutProfileFormat::ParseSpellBarWindowKey(Id.ToString(), SpellTab))
	{
		// Named by its main tab's number, as the spell bar's strip shows it.
		return FText::Format(NSLOCTEXT("MattekarPanels", "SpellBarWindow", "Spell Bar {0}"), FText::AsNumber(SpellTab));
	}
	return NSLOCTEXT("MattekarPanels", "Unregistered", "Interface Mod");
}

FName AcUiPanels::IdForSurface(const UObject* Surface)
{
	if (const UAcHudPanel* Panel = Cast<UAcHudPanel>(Surface))
	{
		return Panel->GetHudPanelId();
	}
	if (Cast<UAcEditHudDomain>(Surface))
	{
		// ADR 0046 P5: the Edit HUD session takes Escape (Cancel) while it is open.
		return EditHudPanelId;
	}
	if (Cast<UAcSettingsWidget>(Surface))
	{
		return GAcUiSystemMenuId;
	}
	if (Cast<UAcPreWorldScreen>(Surface) || Cast<UAcRetailCreationScreen>(Surface) || Cast<UAcRetailRosterScreen>(Surface))
	{
		return GAcUiPreWorldId;
	}
	if (Cast<UAcLobbyScreen>(Surface))
	{
		return GAcUiLobbyId;
	}
	return NAME_None;
}

void AcUiPanels::BuildEscapeOrder(TConstArrayView<FAcUiEscapeStep> Plan, TArray<FName>& OutOrder)
{
	OutOrder.Reset();
	for (const FAcUiEscapeStep& Step : Plan)
	{
		switch (Step.Kind)
		{
		case EAcUiEscapeStepKind::SystemMenu:
			OutOrder.Add(GAcUiSystemMenuId);
			break;
		case EAcUiEscapeStepKind::Surface:
		case EAcUiEscapeStepKind::ClaimDismiss:
		case EAcUiEscapeStepKind::TextEntry:
		case EAcUiEscapeStepKind::WindowDismiss:
		case EAcUiEscapeStepKind::WindowClose:
			OutOrder.AddUnique(Step.Id);
			break;
		case EAcUiEscapeStepKind::PassToDragDrop:
		case EAcUiEscapeStepKind::DismissMenus:
		case EAcUiEscapeStepKind::OpenSystemMenu:
			break;
		}
	}
}

/** Added to this world's game viewport, and not a template or a dying object. */
static bool IsUiSurfaceLiveInWorld(const UUserWidget& Widget, const UWorld& World,
	const UGameViewportSubsystem& Viewport)
{
	return IsValid(&Widget) && Widget.GetWorld() == &World &&
		!Widget.HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) &&
		Viewport.IsWidgetAdded(&Widget);
}

void AcUiPanels::ForEachLivePanel(UWorld& World, TFunctionRef<void(UAcHudPanel&)> Visitor)
{
	const UGameViewportSubsystem* Viewport = UGameViewportSubsystem::Get();
	if (!Viewport)
	{
		return;
	}
	TSet<FName> Seen;
	for (TObjectIterator<UAcHudPanel> It; It; ++It)
	{
		UAcHudPanel* Panel = *It;
		if (!Panel || !IsUiSurfaceLiveInWorld(*Panel, World, *Viewport))
		{
			continue;
		}
		bool bAlreadySeen = false;
		Seen.Add(Panel->GetHudPanelId(), &bAlreadySeen);
		if (!bAlreadySeen)
		{
			Visitor(*Panel);
		}
	}
}

template <typename ShellType>
static ShellType* FindLiveUiShell(UWorld& World)
{
	const UGameViewportSubsystem* Viewport = UGameViewportSubsystem::Get();
	if (!Viewport)
	{
		return nullptr;
	}
	for (TObjectIterator<ShellType> It; It; ++It)
	{
		if (*It && IsUiSurfaceLiveInWorld(**It, World, *Viewport))
		{
			return *It;
		}
	}
	return nullptr;
}

/** Every live surface of the world by panel id: HUD panels, then the two shells. */
static TMap<FName, UUserWidget*> CollectLiveUiSurfaces(UWorld& World)
{
	TMap<FName, UUserWidget*> Surfaces;
	AcUiPanels::ForEachLivePanel(World, [&Surfaces](UAcHudPanel& Panel)
	{
		Surfaces.Add(Panel.GetHudPanelId(), &Panel);
	});
	if (UAcSettingsWidget* Menu = FindLiveUiShell<UAcSettingsWidget>(World))
	{
		Surfaces.Add(GAcUiSystemMenuId, Menu);
	}
	if (UAcPreWorldScreen* PreWorld = FindLiveUiShell<UAcPreWorldScreen>(World))
	{
		Surfaces.Add(GAcUiPreWorldId, PreWorld);
	}
	else if (UAcRetailCreationScreen* Creator = FindLiveUiShell<UAcRetailCreationScreen>(World))
	{
		Surfaces.Add(GAcUiPreWorldId, Creator);
	}
	else if (UAcRetailRosterScreen* Roster = FindLiveUiShell<UAcRetailRosterScreen>(World))
	{
		Surfaces.Add(GAcUiPreWorldId, Roster);
	}
	if (UAcLobbyScreen* Lobby = FindLiveUiShell<UAcLobbyScreen>(World))
	{
		Surfaces.Add(GAcUiLobbyId, Lobby);
	}
	return Surfaces;
}

UUserWidget* AcUiPanels::FindLiveSurface(UWorld& World, FName Id)
{
	if (Id == GAcUiSystemMenuId)
	{
		return FindLiveUiShell<UAcSettingsWidget>(World);
	}
	if (Id == GAcUiPreWorldId)
	{
		if (UAcPreWorldScreen* PreWorld = FindLiveUiShell<UAcPreWorldScreen>(World))
		{
			return PreWorld;
		}
		if (UAcRetailCreationScreen* Creator = FindLiveUiShell<UAcRetailCreationScreen>(World))
		{
			return Creator;
		}
		return FindLiveUiShell<UAcRetailRosterScreen>(World);
	}
	if (Id == GAcUiLobbyId)
	{
		return FindLiveUiShell<UAcLobbyScreen>(World);
	}
	UUserWidget* Found = nullptr;
	ForEachLivePanel(World, [Id, &Found](UAcHudPanel& Panel)
	{
		if (!Found && Panel.GetHudPanelId() == Id)
		{
			Found = &Panel;
		}
	});
	return Found;
}

namespace
{
	/**
	 * The two spaces a rect is reported in (contract 3): viewport pixels, measured from the
	 * SViewport's absolute origin, and layout units, measured in the game-layer host that
	 * the panels' viewport canvases are laid out in.
	 */
	struct FAcUiViewportFrame
	{
		FVector2D OriginAbsolute = FVector2D::ZeroVector;
		FGeometry Host;
		bool bHasHost = false;
	};
}

bool AcUiPanels::GetViewportOriginAbsolute(UWorld& World, FVector2D& OutOrigin)
{
	OutOrigin = FVector2D::ZeroVector;
	const UGameViewportClient* Client = World.GetGameViewport();
	const TSharedPtr<SViewport> ViewportWidget = Client != nullptr
		? Client->GetGameViewportWidget() : nullptr;
	if (!ViewportWidget)
	{
		return false;
	}
	OutOrigin = FVector2D(ViewportWidget->GetTickSpaceGeometry().GetAbsolutePosition());
	return true;
}

FIntRect AcUiPanels::AbsoluteToViewportPx(const FVector2D& ViewportOrigin,
	const FVector2D& AbsolutePosition, const FVector2D& AbsoluteSize)
{
	const FIntPoint Min(FMath::RoundToInt(AbsolutePosition.X - ViewportOrigin.X),
		FMath::RoundToInt(AbsolutePosition.Y - ViewportOrigin.Y));
	return FIntRect(Min, Min + FIntPoint(FMath::RoundToInt(AbsoluteSize.X),
		FMath::RoundToInt(AbsoluteSize.Y)));
}

static double UiRoundToTenth(double Value)
{
	return FMath::RoundToDouble(Value * 10.0) / 10.0;
}

static void FillUiPanelRect(const FAcUiViewportFrame& Frame, FVector2D Position, FVector2D Size,
	FAcUiPanelState& State)
{
	if (Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return;
	}
	State.bHasRect = true;
	State.AbsoluteRect = FSlateRect(Position, Position + Size);
	State.RectPx = AcUiPanels::AbsoluteToViewportPx(Frame.OriginAbsolute, Position, Size);
	const float HostScale = Frame.Host.GetAccumulatedLayoutTransform().GetScale();
	if (Frame.bHasHost && HostScale > 0.0f)
	{
		const FVector2D Local = FVector2D(Frame.Host.AbsoluteToLocal(Position));
		const FVector2D LocalSize = Size / HostScale;
		const FVector2D UnitsMin(UiRoundToTenth(Local.X), UiRoundToTenth(Local.Y));
		State.RectUnits = FBox2D(UnitsMin,
			UnitsMin + FVector2D(UiRoundToTenth(LocalSize.X), UiRoundToTenth(LocalSize.Y)));
	}
}

static void FillUiPanelPresence(UWorld& World, const FAcUiViewportFrame& Frame, UUserWidget& Surface,
	FAcUiPanelState& State)
{
	State.bPresent = true;
	State.Surface = &Surface;
	State.ClassName = Surface.GetClass()->GetName();
	const UAcHudPanel* Panel = Cast<UAcHudPanel>(&Surface);
	const bool bShown = Surface.IsInViewport() && Surface.IsVisible();
	State.bOpen = bShown;
	if (State.Id == GAcUiMapId)
	{
		// Original View hides the map window while the map itself stays open.
		const UGameInstance* GameInstance = World.GetGameInstance();
		const UMattekarMapSubsystem* Map = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
		State.bOpen = Map != nullptr && Map->IsMapOpen();
	}
	// HUD panels also sit behind Unreal's ShowHUD gate; the shells do not.
	State.bVisible = State.bOpen &&
		(Panel != nullptr ? AcHudVisibility::IsEffectivelyVisibleForWorld(bShown, &World) : bShown);
	if (const UGameViewportSubsystem* Viewport = UGameViewportSubsystem::Get())
	{
		State.ZOrder = Viewport->GetWidgetSlot(&Surface).ZOrder;
	}
	State.bKeyboardFocus = Surface.HasKeyboardFocus() || Surface.HasFocusedDescendants();
	if (Panel != nullptr)
	{
		const FAcHudPanelDiagnostics Diagnostics = Panel->GetHudPanelDiagnostics();
		// ADR 0046 section 6: a panel keeps the keyboard only while it holds the window
		// manager's Confirmation claim.
		const UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(&World);
		State.bKeepsKeyboardFocus = WindowManager && WindowManager->GetKeyboardClaimOwner() == Panel;
		State.bMovableAlways = Diagnostics.bAlwaysMovable;
		State.bResizable = Diagnostics.bResizable;
		State.bHasDefaultSize = Diagnostics.bResizable && Diagnostics.bCapturedDefaultResizableSize;
		State.DefaultSizeUnits = State.bHasDefaultSize ? Diagnostics.DefaultResizableSize : FVector2D::ZeroVector;
		State.bInteractionActive = Diagnostics.bInteractionActive;
		State.bEditHudOverlap = Panel->IsEditHudOverlapping();
		State.bTakesElementAppearance = Panel->TakesElementAppearance();
		State.bElementHidden = Panel->IsElementHidden();
		State.ElementScale = Panel->GetElementScale();
		State.ElementOpacity = Panel->GetElementOpacity();
		TArray<FAcHudElementOption> Options;
		Panel->GetElementOptions(Options);
		for (const FAcHudElementOption& Option : Options)
		{
			const int32 Choice = Panel->GetElementOptionChoice(Option.Key);
			if (Option.Choices.IsValidIndex(Choice))
			{
				State.ElementOptions.Emplace(Option.Key, Option.Choices[Choice].Value);
			}
		}
		if (State.bVisible && Diagnostics.bHasFrame)
		{
			FillUiPanelRect(Frame, Diagnostics.FrameAbsolutePosition, Diagnostics.FrameAbsoluteSize, State);
		}
		return;
	}
	// The System Menu, Settings, and pre-world screens own the keyboard outright.
	State.bKeepsKeyboardFocus = true;
	if (State.bVisible)
	{
		const FGeometry& Geometry = Surface.GetCachedGeometry();
		FillUiPanelRect(Frame, FVector2D(Geometry.GetAbsolutePosition()),
			FVector2D(Geometry.GetAbsoluteSize()), State);
	}
}

static void FillUiPanelKeyHint(UWorld& World, FAcUiPanelState& State)
{
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
	if (Input != nullptr && !State.ToggleAction.IsNone())
	{
		State.KeyHint = Input->GetCommittedActionDisplayString(State.ToggleAction);
	}
}

/** The last Escape's consumer as the snapshot reports it (FAcUiSnapshot::LastEscapeConsumer). */
static FName DescribeLastUiEscapeConsumer(const UMattekarSettingsSubsystem& Settings)
{
	UObject* Surface = nullptr;
	switch (Settings.GetLastEscapeOutcome(Surface))
	{
	case EAcEscapeOutcome::Surface:
	{
		// A consumer without a panel id (a raw surface) is named by its class.
		const FName Id = AcUiPanels::IdForSurface(Surface);
		return !Id.IsNone() || Surface == nullptr ? Id : Surface->GetClass()->GetFName();
	}
	case EAcEscapeOutcome::DragDropPassed: return TEXT("DragDrop(passed)");
	case EAcEscapeOutcome::MenusDismissed: return TEXT("Menus(dismissed)");
	case EAcEscapeOutcome::SystemMenuHandled: return TEXT("SystemMenu(handled)");
	case EAcEscapeOutcome::SystemMenuOpened: return TEXT("SystemMenu(opened)");
	case EAcEscapeOutcome::SystemMenuNotOpened:
	case EAcEscapeOutcome::None:
		break;
	}
	return NAME_None;
}

bool AcUiPanels::Snapshot(UWorld& World, FAcUiSnapshot& OutSnapshot)
{
	OutSnapshot = FAcUiSnapshot();
	UGameViewportClient* Client = World.GetGameViewport();
	if (Client == nullptr)
	{
		return false;
	}
	FVector2D ViewportSize = FVector2D::ZeroVector;
	Client->GetViewportSize(ViewportSize);
	OutSnapshot.ViewportPx = FIntPoint(FMath::RoundToInt(ViewportSize.X), FMath::RoundToInt(ViewportSize.Y));
	FAcUiViewportFrame Frame;
	GetViewportOriginAbsolute(World, Frame.OriginAbsolute);
	if (const TSharedPtr<IGameLayerManager> Layers = Client->GetGameLayerManager())
	{
		Frame.Host = Layers->GetViewportWidgetHostGeometry();
		Frame.bHasHost = true;
		OutSnapshot.ViewportUnits = FVector2D(Frame.Host.GetLocalSize());
	}
	OutSnapshot.bViewportDrawing = OutSnapshot.ViewportPx.X > 0 && OutSnapshot.ViewportPx.Y > 0 &&
		OutSnapshot.ViewportUnits.X > 0.0 && OutSnapshot.ViewportUnits.Y > 0.0;
	OutSnapshot.bLayoutUnlocked = UAcHudPanel::IsHudLayoutUnlockedIn(&World);

	const TMap<FName, UUserWidget*> Surfaces = CollectLiveUiSurfaces(World);
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	if (Bridge != nullptr && Bridge->WasLastFrameInWorld())
	{
		OutSnapshot.Presentation = EAcUiPresentation::InWorld;
	}
	else if (Surfaces.Contains(GAcUiPreWorldId))
	{
		OutSnapshot.Presentation = EAcUiPresentation::PreWorld;
	}

	const UGameInstance* GameInstance = World.GetGameInstance();
	if (const UMattekarSettingsSubsystem* Settings = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr)
	{
		OutSnapshot.KeyboardFocus = AcUiFocusPolicy::DescribeKeyboardFocus(*Settings);
		TArray<FAcUiEscapeStep> Plan;
		TArray<UObject*> EscapeSurfaces;
		Settings->BuildEscapePlan(Plan, EscapeSurfaces);
		BuildEscapeOrder(Plan, OutSnapshot.EscapeStack);
		OutSnapshot.LastEscapeConsumer = DescribeLastUiEscapeConsumer(*Settings);
	}

	const UAcUiWindowManager* WindowManager = Bridge != nullptr ? Bridge->GetDomain<UAcUiWindowManager>() : nullptr;
	const UAcRetailUiDomain* RetailHost = Bridge ? Bridge->GetDomain<UAcRetailUiDomain>() : nullptr;
	const UAcCharacterDomain* RetailCharacter = RetailHost && RetailHost->IsHosting() ? Bridge->GetDomain<UAcCharacterDomain>() : nullptr;
	const UAcMagicDomain* RetailMagic = RetailHost && RetailHost->IsHosting() ? Bridge->GetDomain<UAcMagicDomain>() : nullptr;
	const UAcSocialDomain* RetailSocial = RetailHost && RetailHost->IsHosting() ? Bridge->GetSocialDomain() : nullptr;
	const UAcRetailMapDomain* RetailMap = RetailHost && RetailHost->IsHosting() ? Bridge->GetDomain<UAcRetailMapDomain>() : nullptr;
	const UAcRetailMiniGameDomain* RetailMiniGame =
		RetailHost && RetailHost->IsHosting() ? Bridge->GetDomain<UAcRetailMiniGameDomain>() : nullptr;
	const UAcBookDomain* RetailBook = RetailHost && RetailHost->IsHosting() ? Bridge->GetDomain<UAcBookDomain>() : nullptr;
	const UAcRetailJournalDomain* RetailJournal =
		RetailHost && RetailHost->IsHosting() ? Bridge->GetDomain<UAcRetailJournalDomain>() : nullptr;
	const UAcRetailEnvPanelDomain* RetailEnvPanel =
		RetailHost && RetailHost->IsHosting() ? Bridge->GetDomain<UAcRetailEnvPanelDomain>() : nullptr;
	const UAcHudPanel* ClaimOwner = WindowManager ? WindowManager->GetKeyboardClaimOwner() : nullptr;
	OutSnapshot.KeyboardClaim = ClaimOwner ? ClaimOwner->GetHudPanelId() : NAME_None;
	const FAcLayoutProfileStore* Profiles = WindowManager ? &WindowManager->GetLayoutProfiles() : nullptr;
	if (Profiles != nullptr && Profiles->IsActive())
	{
		OutSnapshot.Profile.bActive = true;
		OutSnapshot.Profile.Source = UiLayoutSourceName(Profiles->GetProfileSource());
		OutSnapshot.Profile.Gid = Profiles->GetGid();
		OutSnapshot.Profile.Generation = Profiles->GetGeneration();
		OutSnapshot.Profile.bWritable = Profiles->IsWritable();
		OutSnapshot.Profile.Account = Profiles->GetAccountToken();
	}
	auto AddRecord = [&](FAcUiPanelState&& State)
	{
		FillUiPanelKeyHint(World, State);
		State.EscapeIndex = OutSnapshot.EscapeStack.IndexOfByKey(State.Id);
		if (Profiles != nullptr && Profiles->IsActive() && State.Tier != EAcUiTier::Shell)
		{
			State.LayoutSource = UiLayoutSourceName(Profiles->FindSource(State.Id));
		}
		if (UUserWidget* const* Surface = Surfaces.Find(State.Id))
		{
			FillUiPanelPresence(World, Frame, **Surface, State);
			if (WindowManager != nullptr)
			{
				State.StackIndex = WindowManager->GetStackIndex(Cast<UAcHudPanel>(*Surface));
			}
		}
		// These hosted pages report their own open state and the shared panels window's box.
		const bool bRetailCharacter = RetailCharacter && State.Id == GAcUiCharacterSheetId;
		const bool bRetailMagic = RetailMagic && State.Id == GAcUiMagicId;
		const bool bRetailSocial = RetailSocial && State.Id == GAcUiSocialId;
		const bool bRetailMap = RetailMap && State.Id == GAcUiMapId;
		const bool bRetailMiniGame = RetailMiniGame && State.Id == GAcUiMiniGameId;
		const bool bRetailBook = RetailBook && State.Id == GAcUiBookId;
		const bool bRetailJournal = RetailJournal && State.Id == GAcUiJournalId;
		if (bRetailCharacter || bRetailMagic || bRetailSocial || bRetailMap || bRetailMiniGame || bRetailBook ||
			bRetailJournal)
		{
			State.Surface.Reset();
			State.bOpen = bRetailSocial ? RetailSocial->IsSocialWindowOpen() :
				bRetailMap ? RetailMap->IsOpen() :
				bRetailJournal ? RetailJournal->IsOpen() :
				bRetailMiniGame ? RetailMiniGame->IsPageShown() :
				bRetailBook ? RetailBook->IsWindowShown() :
				bRetailCharacter ? RetailCharacter->IsCharacterSheetVisible() : RetailMagic->IsMagicWindowOpen();
			State.bVisible = State.bOpen;
			FIntRect Box;
			if (State.bVisible && RetailHost->FindWindowBox(AcRetailUiWindow::Panels, Box))
			{
				FillUiPanelRect(Frame, Frame.OriginAbsolute + FVector2D(Box.Min), FVector2D(Box.Size()), State);
			}
		}
		// #5887: the Inventory's retail page and the environment panel's pages stand on the host while their own
		// windows stay collapsed behind the HUD gate; they report the retail window that shows them and its box.
		uint32 HostedWindow = 0u;
		if (RetailEnvPanel && RetailEnvPanel->ShowsPanel(State.Id))
		{
			HostedWindow = AcRetailUiWindow::EnvPanel;
		}
		else if (const UAcInventoryWidget* Inventory = RetailHost && RetailHost->IsHosting() && State.Id == GAcUiInventoryId
			? Cast<UAcInventoryWidget>(State.Surface.Get()) : nullptr)
		{
			HostedWindow = Inventory->IsRetailPageHosted() ? AcRetailUiWindow::Panels : 0u;
		}
		if (HostedWindow != 0u)
		{
			State.Surface.Reset();
			State.bOpen = true;
			State.bVisible = true;
			FIntRect Box;
			if (RetailHost->FindWindowBox(HostedWindow, Box))
			{
				FillUiPanelRect(Frame, Frame.OriginAbsolute + FVector2D(Box.Min), FVector2D(Box.Size()), State);
			}
		}
		FAcUiDockReport Dock;
		if (WindowManager != nullptr && WindowManager->DescribeDock(State.Id, Dock))
		{
			State.bDocked = Dock.bDocked;
			State.DockHost = Dock.Host;
			State.DockEdge = Dock.Edge;
			State.DockRung = Dock.Rung;
			State.UndockReason = Dock.UndockReason;
			State.DockGuests = Dock.Guests;
			State.bOpenedByDocking = Dock.bOpenedByDocking;
			State.DockTarget = Dock.SnapTarget;
		}
		OutSnapshot.Panels.Add(MoveTemp(State));
	};
	for (const FAcUiPanelDescriptor& Descriptor : GetDescriptors())
	{
		FAcUiPanelState State;
		State.Id = Descriptor.Id;
		State.bRegistered = true;
		State.Tier = Descriptor.Tier;
		State.DefaultZone = Descriptor.DefaultZone;
		State.Control = Descriptor.Control;
		State.ToggleAction = Descriptor.ToggleAction;
		AddRecord(MoveTemp(State));
	}
	for (const TPair<FName, UUserWidget*>& Pair : Surfaces)
	{
		if (IsListedPanelId(Pair.Key))
		{
			continue;
		}
		// A mod's panel is unregistered; a player's chat tab window is a registered HUD element.
		FAcUiPanelState State;
		State.Id = Pair.Key;
		if (const FAcUiPanelDescriptor* Descriptor = FindDescriptor(Pair.Key))
		{
			State.bRegistered = true;
			State.Tier = Descriptor->Tier;
			State.DefaultZone = Descriptor->DefaultZone;
			State.Control = Descriptor->Control;
		}
		AddRecord(MoveTemp(State));
	}
	return true;
}

bool AcUiPanels::DescribePanel(UWorld& World, FName Id, FAcUiPanelState& OutState)
{
	FAcUiSnapshot Current;
	if (!AcUiPanels::Snapshot(World, Current))
	{
		return false;
	}
	for (FAcUiPanelState& State : Current.Panels)
	{
		if (State.Id == Id)
		{
			OutState = MoveTemp(State);
			return true;
		}
	}
	return false;
}

static const TCHAR* UiTierJsonName(EAcUiTier Tier)
{
	switch (Tier)
	{
	case EAcUiTier::Hud: return TEXT("hud");
	case EAcUiTier::Window: return TEXT("window");
	case EAcUiTier::Contextual: return TEXT("contextual");
	case EAcUiTier::Shell: return TEXT("shell");
	}
	return TEXT("hud");
}

static const TCHAR* UiZoneJsonName(EAcUiZone Zone)
{
	switch (Zone)
	{
	case EAcUiZone::None: return TEXT("none");
	case EAcUiZone::PlayerColumn: return TEXT("player_column");
	case EAcUiZone::AwarenessColumn: return TEXT("awareness_column");
	case EAcUiZone::WindowBand: return TEXT("window_band");
	case EAcUiZone::BesideInventory: return TEXT("beside_inventory");
	case EAcUiZone::ViewportCentre: return TEXT("viewport_centre");
	case EAcUiZone::ChatCorner: return TEXT("chat_corner");
	case EAcUiZone::CombatCluster: return TEXT("combat_cluster");
	case EAcUiZone::Notifications: return TEXT("notifications");
	case EAcUiZone::WorldTooltip: return TEXT("world_tooltip");
	case EAcUiZone::MenuBar: return TEXT("menu_bar");
	}
	return TEXT("none");
}

static const TCHAR* UiControlJsonName(EAcUiPanelControl Control)
{
	switch (Control)
	{
	case EAcUiPanelControl::OpenClose: return TEXT("open_close");
	case EAcUiPanelControl::ToggleOnly: return TEXT("toggle_only");
	case EAcUiPanelControl::CloseOnly: return TEXT("close_only");
	case EAcUiPanelControl::ReadOnly: return TEXT("read_only");
	}
	return TEXT("read_only");
}

static const TCHAR* UiFocusKindJsonName(EAcUiFocusKind Kind)
{
	switch (Kind)
	{
	case EAcUiFocusKind::None: return TEXT("none");
	case EAcUiFocusKind::GameViewport: return TEXT("game_viewport");
	case EAcUiFocusKind::Panel: return TEXT("panel");
	case EAcUiFocusKind::TextEntry: return TEXT("text_entry");
	case EAcUiFocusKind::Shell: return TEXT("shell");
	case EAcUiFocusKind::OutsideGame: return TEXT("outside_game");
	}
	return TEXT("none");
}

static const TCHAR* UiPresentationJsonName(EAcUiPresentation Presentation)
{
	switch (Presentation)
	{
	case EAcUiPresentation::InWorld: return TEXT("in_world");
	case EAcUiPresentation::PreWorld: return TEXT("pre_world");
	case EAcUiPresentation::None: return TEXT("none");
	}
	return TEXT("none");
}

static TSharedPtr<FJsonValue> UiJsonStringOrNull(const FString& Value)
{
	if (Value.IsEmpty())
	{
		return MakeShared<FJsonValueNull>();
	}
	return MakeShared<FJsonValueString>(Value);
}

static TSharedPtr<FJsonValue> UiJsonNameOrNull(FName Name)
{
	return UiJsonStringOrNull(Name.IsNone() ? FString() : Name.ToString());
}

/** The dock names ac_ui state prints; empty (null) for none. */
static const TCHAR* UiDockEdgeJsonName(EAcUiDockEdge Edge)
{
	switch (Edge)
	{
	case EAcUiDockEdge::Left: return TEXT("left");
	case EAcUiDockEdge::Below: return TEXT("below");
	case EAcUiDockEdge::None: break;
	}
	return TEXT("");
}

static const TCHAR* UiDockRungJsonName(EAcUiDockRung Rung)
{
	switch (Rung)
	{
	case EAcUiDockRung::Defaults: return TEXT("defaults");
	case EAcUiDockRung::GuestShrunk: return TEXT("guest_shrunk");
	case EAcUiDockRung::OverPlayerColumn: return TEXT("over_player_column");
	case EAcUiDockRung::OverBothColumns: return TEXT("over_both_columns");
	case EAcUiDockRung::HostShrunk: return TEXT("host_shrunk");
	case EAcUiDockRung::None: break;
	}
	return TEXT("");
}

static const TCHAR* UiUndockReasonJsonName(EAcUiUndockReason Reason)
{
	switch (Reason)
	{
	case EAcUiUndockReason::NoRoom: return TEXT("no_room");
	case EAcUiUndockReason::EdgeHeld: return TEXT("edge_held");
	case EAcUiUndockReason::HostClosed: return TEXT("host_closed");
	case EAcUiUndockReason::PlayerPlaced: return TEXT("player_placed");
	case EAcUiUndockReason::None: break;
	}
	return TEXT("");
}

static TSharedPtr<FJsonValue> UiJsonIndexOrNull(int32 Value)
{
	if (Value == INDEX_NONE)
	{
		return MakeShared<FJsonValueNull>();
	}
	return MakeShared<FJsonValueNumber>(Value);
}

static TArray<TSharedPtr<FJsonValue>> UiJsonIntegers(std::initializer_list<int32> Values)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	for (const int32 Value : Values)
	{
		Array.Add(MakeShared<FJsonValueNumber>(Value));
	}
	return Array;
}

/** Layout units print with one decimal (the JSON writer would print 17 digits). */
static TArray<TSharedPtr<FJsonValue>> UiJsonUnits(std::initializer_list<double> Values)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	for (const double Value : Values)
	{
		Array.Add(MakeShared<FJsonValueNumberString>(FString::Printf(TEXT("%.1f"), Value)));
	}
	return Array;
}

TSharedRef<FJsonObject> AcUiPanels::PanelStateToJson(const FAcUiPanelState& State)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), State.Id.ToString());
	Json->SetField(TEXT("class"), UiJsonStringOrNull(State.ClassName));
	Json->SetBoolField(TEXT("registered"), State.bRegistered);
	Json->SetField(TEXT("tier"), UiJsonStringOrNull(State.bRegistered ? UiTierJsonName(State.Tier) : TEXT("")));
	Json->SetStringField(TEXT("control"), UiControlJsonName(State.Control));
	Json->SetField(TEXT("default_zone"), UiJsonStringOrNull(State.bRegistered ? UiZoneJsonName(State.DefaultZone) : TEXT("")));
	Json->SetField(TEXT("toggle_action"), UiJsonNameOrNull(State.ToggleAction));
	Json->SetField(TEXT("key_hint"), UiJsonStringOrNull(State.KeyHint));
	Json->SetBoolField(TEXT("present"), State.bPresent);
	Json->SetBoolField(TEXT("open"), State.bOpen);
	Json->SetBoolField(TEXT("visible"), State.bVisible);
	if (State.bHasRect)
	{
		const FIntPoint Size = State.RectPx.Size();
		Json->SetArrayField(TEXT("rect_px"),
			UiJsonIntegers({State.RectPx.Min.X, State.RectPx.Min.Y, Size.X, Size.Y}));
		const FVector2D UnitsSize = State.RectUnits.GetSize();
		Json->SetArrayField(TEXT("rect_units"),
			UiJsonUnits({State.RectUnits.Min.X, State.RectUnits.Min.Y, UnitsSize.X, UnitsSize.Y}));
	}
	else
	{
		Json->SetField(TEXT("rect_px"), MakeShared<FJsonValueNull>());
		Json->SetField(TEXT("rect_units"), MakeShared<FJsonValueNull>());
	}
	Json->SetField(TEXT("z"), UiJsonIndexOrNull(State.ZOrder));
	Json->SetField(TEXT("escape_index"), UiJsonIndexOrNull(State.EscapeIndex));
	Json->SetField(TEXT("stack_index"), UiJsonIndexOrNull(State.StackIndex));
	Json->SetField(TEXT("layout_source"), UiJsonNameOrNull(State.LayoutSource));
	Json->SetBoolField(TEXT("keyboard_focus"), State.bKeyboardFocus);
	Json->SetBoolField(TEXT("keeps_keyboard_focus"), State.bKeepsKeyboardFocus);
	Json->SetBoolField(TEXT("movable_always"), State.bMovableAlways);
	Json->SetBoolField(TEXT("resizable"), State.bResizable);
	if (State.bHasDefaultSize)
	{
		Json->SetArrayField(TEXT("default_size_units"),
			UiJsonUnits({State.DefaultSizeUnits.X, State.DefaultSizeUnits.Y}));
	}
	else
	{
		Json->SetField(TEXT("default_size_units"), MakeShared<FJsonValueNull>());
	}
	Json->SetBoolField(TEXT("interaction_active"), State.bInteractionActive);
	Json->SetBoolField(TEXT("edit_hud_overlap"), State.bEditHudOverlap);
	// ADR 0046 P5-3: a HUD element's look; null for a panel that takes none (a window, a shell).
	if (State.bTakesElementAppearance)
	{
		Json->SetBoolField(TEXT("element_hidden"), State.bElementHidden);
		Json->SetNumberField(TEXT("element_scale"), State.ElementScale);
		Json->SetNumberField(TEXT("element_opacity"), State.ElementOpacity);
		// #2402: the element's own options, each its applied choice ({"layout": "horizontal"}); {} with none.
		TSharedRef<FJsonObject> Options = MakeShared<FJsonObject>();
		for (const TPair<FString, FString>& Option : State.ElementOptions)
		{
			Options->SetStringField(Option.Key, Option.Value);
		}
		Json->SetObjectField(TEXT("element_options"), Options);
	}
	else
	{
		Json->SetField(TEXT("element_hidden"), MakeShared<FJsonValueNull>());
		Json->SetField(TEXT("element_scale"), MakeShared<FJsonValueNull>());
		Json->SetField(TEXT("element_opacity"), MakeShared<FJsonValueNull>());
		Json->SetField(TEXT("element_options"), MakeShared<FJsonValueNull>());
	}
	// ADR 0046 P3 docking.
	Json->SetBoolField(TEXT("docked"), State.bDocked);
	Json->SetField(TEXT("dock_host"), UiJsonNameOrNull(State.DockHost));
	Json->SetField(TEXT("dock_edge"), UiJsonStringOrNull(UiDockEdgeJsonName(State.DockEdge)));
	Json->SetField(TEXT("dock_rung"), UiJsonStringOrNull(UiDockRungJsonName(State.DockRung)));
	Json->SetField(TEXT("undock_reason"), UiJsonStringOrNull(UiUndockReasonJsonName(State.UndockReason)));
	TArray<TSharedPtr<FJsonValue>> Guests;
	for (const FName Guest : State.DockGuests)
	{
		Guests.Add(MakeShared<FJsonValueString>(Guest.ToString()));
	}
	Json->SetArrayField(TEXT("dock_guests"), Guests);
	Json->SetBoolField(TEXT("opened_by_docking"), State.bOpenedByDocking);
	Json->SetField(TEXT("dock_target"), UiJsonStringOrNull(UiDockEdgeJsonName(State.DockTarget)));
	return Json;
}

TSharedRef<FJsonObject> AcUiPanels::FocusReportToJson(const FAcUiFocusReport& Report)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("kind"), UiFocusKindJsonName(Report.Kind));
	Json->SetField(TEXT("panel"), UiJsonNameOrNull(Report.PanelId));
	Json->SetBoolField(TEXT("application_inactive"), Report.bApplicationInactive);
	Json->SetBoolField(TEXT("gameplay_suppressed"), Report.bGameplaySuppressed);
	return Json;
}

TSharedRef<FJsonObject> AcUiPanels::SnapshotToJson(const FAcUiSnapshot& Current)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("presentation"), UiPresentationJsonName(Current.Presentation));
	Json->SetArrayField(TEXT("viewport_px"),
		UiJsonIntegers({Current.ViewportPx.X, Current.ViewportPx.Y}));
	Json->SetArrayField(TEXT("viewport_units"),
		UiJsonUnits({Current.ViewportUnits.X, Current.ViewportUnits.Y}));
	Json->SetBoolField(TEXT("viewport_drawing"), Current.bViewportDrawing);
	Json->SetBoolField(TEXT("hud_layout_unlocked"), Current.bLayoutUnlocked);
	Json->SetObjectField(TEXT("keyboard_focus"), FocusReportToJson(Current.KeyboardFocus));
	TArray<TSharedPtr<FJsonValue>> Escape;
	for (const FName Id : Current.EscapeStack)
	{
		Escape.Add(MakeShared<FJsonValueString>(Id.ToString()));
	}
	Json->SetArrayField(TEXT("escape_stack"), Escape);
	Json->SetField(TEXT("last_escape_consumer"), UiJsonNameOrNull(Current.LastEscapeConsumer));
	Json->SetField(TEXT("keyboard_claim"), UiJsonNameOrNull(Current.KeyboardClaim));
	const TSharedRef<FJsonObject> Profile = MakeShared<FJsonObject>();
	Profile->SetBoolField(TEXT("active"), Current.Profile.bActive);
	Profile->SetField(TEXT("source"), UiJsonNameOrNull(Current.Profile.Source));
	Profile->SetField(TEXT("gid"), Current.Profile.bActive
		? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueString>(FString::Printf(TEXT("%08X"), Current.Profile.Gid)))
		: StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
	Profile->SetNumberField(TEXT("generation"), Current.Profile.Generation);
	Profile->SetBoolField(TEXT("writable"), Current.Profile.bWritable);
	Profile->SetStringField(TEXT("account"), Current.Profile.Account);
	Json->SetObjectField(TEXT("profile"), Profile);
	TArray<TSharedPtr<FJsonValue>> Panels;
	for (const FAcUiPanelState& State : Current.Panels)
	{
		Panels.Add(MakeShared<FJsonValueObject>(PanelStateToJson(State)));
	}
	Json->SetArrayField(TEXT("panels"), Panels);
	return Json;
}
