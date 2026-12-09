#include "AcRetailUiDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcInventoryRetailSurface.h"
#include "AcChatRetailLayout.h"
#include "AcCinematicCameraDomain.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcUiLayoutState.h"
#include "AcExaminationRetailLayout.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcMessageShadowDomain.h"
#include "AcNativePlayerState.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcOverlayComposite.h"
#include "AcPlayerOptionCatalog.h"
#include "AcRetailKeymap.h"
#include "AcRetailTooltipDisplay.h"
#include "AcRetailUiHostWidget.h"
#include "AcRetailUiLayout.h"
#include "AcRetailWindowControls.h"
#include "AcRetailWindowSurface.h"
#include "AcUiModel.h"
#include "AcUiZBands.h"
#include "AcWorldTooltipDomain.h"
#include "Algo/Find.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/Widget.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "UnrealClient.h"

// Dialogs stand over every retail window, whose Z order is its place in the gameplay layout's drawing order (far fewer
// than this many windows).
static constexpr int32 GAcRetailUiDialogZOrder = 1000;
// Below the hosted windows and the viewport's screen notices.
static constexpr int32 GAcSmartBoxFrameZOrder = -2;
// Player option 51: the UI lock (re/wire/ui-layout-state.md).
static constexpr uint32 GAcRetailUiLockOption = 51u;
static constexpr uint32 GAcRetailUiWorldTooltipsOption = 8u;

static bool HasPlayerOption(uint64 OptionBits, uint32 OptionId)
{
	return (OptionBits & (uint64{1} << OptionId)) != 0u;
}

struct FAcRetailWorldTooltipState
{
	FAcRetailTooltipDisplay Display;
	TWeakPtr<const IAcOriginalViewUiAppearance> Appearance;
	TSharedPtr<IAcOriginalViewRetailWindow> Template;
	bool bEnabled = false;
};

/**
 * A window request the retail client's bridge has not taken yet: a resize (A, B = width, height), a move (x, y) or a
 * show or hide (A = 1 show, 0 hide); Op is the protocol's AcRetailUiWindowOp.
 */
struct FAcRetailUiPendingRequest
{
	uint32 ElementId = 0;
	uint32 Op = AC_RETAIL_UI_WINDOW_OP_MOVE;
	int32 A = 0;
	int32 B = 0;
};

struct FAcRetailUiLayoutState
{
	FAcRetailUiLayout Layout;
	/** The native session's copy of the player module, kept between its changes. */
	uint32 NativeRevision = 0;
	TOptional<FAcNativePlayerState> Native;
	/** The retail client's layout as the bridge last published it, and its options as a module would hold them. */
	uint32 RetailSeq = 0;
	FAcRetailUiLayoutSnapshot Retail;
	AcCore::FPlayerDescriptionGameplayOptions RetailOptions;
	/** Window requests the bridge has not taken yet (it answers one at a time), in order. */
	TArray<FAcRetailUiPendingRequest> PendingRetailRequests;
	/** The kept windows' visibility the native session last took (window id bits); reset out of world. */
	uint32 SentKeptKnown = 0;
	uint32 SentKeptShown = 0;
	/**
	 * The retail client's player options as it publishes them (the UI lock and the vitals option change there without a
	 * message in), and the player whose options they are: they hold only for that player.
	 */
	uint32 PlayerOptionsSeq = 0;
	uint32 RetailOptionsPlayer = 0;
	TOptional<uint64> RetailOptionBits;
	/** The player, world and character names the last frame read (FindPlayerFileNames). */
	uint32 NamesPlayer = 0;
	FString WorldName;
	FString CharacterName;
};

/** The retail client's saved boxes as the player module's options archive holds them (re/wire/ui-layout-state.md). */
static AcCore::FPlayerDescriptionGameplayOptions MakeRetailOptions(const FAcRetailUiLayoutSnapshot& Retail)
{
	AcCore::FPlayerDescriptionGameplayOptions Options;
	for (const FAcRetailUiWindowState& Window : Retail.Windows)
	{
		if (Window.bHasPosition)
		{
			AcCore::SetUiWindowPosition(Options, Window.WindowId, Window.X, Window.Y);
		}
		if (Window.bHasSize)
		{
			AcCore::SetUiWindowSize(Options, Window.WindowId, Window.Width, Window.Height);
		}
		// v195: the module's visibility byte, which only the windows that keep it read.
		if (Window.bHasSavedVisibility)
		{
			AcCore::SetUiWindowVisibility(Options, Window.WindowId, Window.bSavedVisible);
		}
	}
	return Options;
}

void UAcRetailUiDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Layout = MakePimpl<FAcRetailUiLayoutState>();
	WorldTooltip = MakePimpl<FAcRetailWorldTooltipState>();
}

void UAcRetailUiDomain::Deinitialize()
{
	OnBridgeLost();
	Host = nullptr;
	Subsystem = nullptr;
	Layout.Reset();
	WorldTooltip.Reset();
}

void UAcRetailUiDomain::OnBridgeLost()
{
	if (const UObject* Owner = TooltipOwner.Get())
	{
		HideTooltip(*Owner);
	}
	for (const TPair<uint32, TObjectPtr<UWidget>>& Entry : Windows)
	{
		ReleaseControls(Entry.Key);
		if (Host && Entry.Value)
		{
			Host->Remove(*Entry.Value);
		}
	}
	for (const TPair<TObjectPtr<UWidget>, FAcRetailDialogPlacement>& Entry : Dialogs)
	{
		if (Host && Entry.Key)
		{
			Host->Remove(*Entry.Key);
		}
	}
	Windows.Reset();
	RetailWindows.Reset();
	Dialogs.Reset();
	PanelPage = nullptr;
	PanelPageActions = {};
	RememberedPanelPage.Reset();
	ReopenRememberedPanelPage = nullptr;
	DisplacedPanelPages.Reset();
	ShowHost(false);
	if (Layout)
	{
		Layout->Layout.ClearMainChatSizeBox();
		Layout->NativeRevision = 0;
		Layout->Native.Reset();
	}
}

bool UAcRetailUiDomain::IsHosting() const
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	return Legacy && Legacy->IsRetailUiHosted();
}

bool UAcRetailUiDomain::HostsPanel(FName PanelId)
{
	static const FName InventoryId(TEXT("Inventory"));
	static const FName MagicId(TEXT("Magic"));
	static const FName SalvageId(TEXT("CraftingSalvage"));
	static const FName SlumlordId(TEXT("HousingContext"));
	static const FName CharacterSheetId(TEXT("CharacterSheet"));
	static const FName SocialId(TEXT("Social"));
	// The Map is retail's World page (UAcRetailMapDomain), the Chess window its Game Center page
	// (UAcRetailMiniGameDomain).
	static const FName MapId(TEXT("Map"));
	static const FName MiniGameId(TEXT("MiniGame"));
	static const FName BookId(TEXT("Book"));
	// The Journal is retail's Quest Journal page (UAcRetailJournalDomain).
	static const FName JournalId(TEXT("Journal"));
	return PanelId == InventoryId || PanelId == MagicId || PanelId == SalvageId || PanelId == SlumlordId ||
		PanelId == CharacterSheetId || PanelId == SocialId || PanelId == MapId || PanelId == MiniGameId || PanelId == BookId ||
		PanelId == JournalId;
}

void UAcRetailUiDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Ctx.bInWorld && Layout)
	{
		// Each native session counts its player state's revisions from the start: the copy of the last one goes with it.
		Layout->NativeRevision = 0;
		Layout->Native.Reset();
		// Each login's session starts without the host's visibility; it is sent again in world.
		Layout->SentKeptKnown = 0;
		Layout->SentKeptShown = 0;
	}
	// The bridge takes one window request at a time: the ones it has not taken yet go again.
	SendPendingRetailRequests();
	const bool bHosting = IsHosting();
	ShowHost(bHosting && (Ctx.bInWorld || !Windows.IsEmpty() || !Dialogs.IsEmpty()));
	if (bHosting)
	{
		WorldTooltip->bEnabled = false;
		PlaceWindows(&Ctx);
		SyncWorldTooltip();
		if (Ctx.bInWorld)
		{
			SyncKeptWindowVisibility();
		}
	}
	if (UAcOverlayComposite* Decal = Subsystem ? Subsystem->GetDomain<UAcOverlayComposite>() : nullptr)
	{
		Decal->PublishNativeUiGeometry(*this, Ctx.bInWorld);
	}
}

void UAcRetailUiDomain::ReadLayoutSource(const FAcFrameContextV2& Ctx, const FIntPoint& Screen)
{
	FAcRetailUiLayout::FSource Source;
	Source.PlayerId = Ctx.PlayerGuid;
	// The native session keeps the player module itself; with the retail client, the message ring's shadow of it.
	const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	FAcNativePlayerState Native;
	if (Lobby && AcLobbyNativePlayerState::CopyPlayerState(*Lobby, Layout->NativeRevision, Native))
	{
		Layout->Native = MoveTemp(Native);
	}
	if (Lobby && Lobby->IsNativeBackend() && Layout->Native)
	{
		const FAcNativePlayerState& State = *Layout->Native;
		Source.bHasDescription = State.DescriptionRevision != 0u;
		Source.Saved = State.GameplayOptions ? &*State.GameplayOptions : nullptr;
		Source.DescriptionRevision = State.DescriptionRevision;
		Source.Session = Lobby->GetNativeSessionEpoch();
		Source.bLocked = State.bUiLocked;
		Source.bSideBySideVitals = HasPlayerOption(State.OptionBits, AcPlayerOptionCatalog::SideBySideVitalsOptionId);
		WorldTooltip->bEnabled = State.PlayerId == Ctx.PlayerGuid && Source.bHasDescription &&
			HasPlayerOption(State.OptionBits, GAcRetailUiWorldTooltipsOption);
		// The world names this player's files (layout, journal) only once the state is this player's: a snapshot left
		// from a login on another world stays closed until it catches up.
		if (State.PlayerId == Ctx.PlayerGuid)
		{
			Source.World = State.WorldName;
		}
		Source.OptionsRevision = Layout->NativeRevision;
	}
	else if (const UAcMessageShadowDomain* Shadow = Subsystem->GetDomain<UAcMessageShadowDomain>())
	{
		const std::optional<AcCore::FPlayerDescriptionOptions>& Options = Shadow->GetShadow().GetPlayerOptions();
		Source.bHasDescription = Options.has_value();
		Source.Saved = Options && Options->GameplayOptions ? &*Options->GameplayOptions : nullptr;
		Source.DescriptionRevision = Shadow->GetPlayerDescriptionCount();
		Source.bLocked = Options && AcCore::IsUiLocked(*Options);
		Source.bSideBySideVitals =
			Options && HasPlayerOption(AcCore::GetPlayerOptionBits(*Options), AcPlayerOptionCatalog::SideBySideVitalsOptionId);
		WorldTooltip->bEnabled = Options && Shadow->GetShadow().GetPlayerId() == Ctx.PlayerGuid &&
			HasPlayerOption(AcCore::GetPlayerOptionBits(*Options), GAcRetailUiWorldTooltipsOption);
		if (Shadow->GetShadow().GetPlayerId() == Ctx.PlayerGuid)
		{
			Source.World = Shadow->GetShadow().GetWorldName();
		}
		// v182: the client's own module and world name, read in the client, when the bridge publishes them. They hold
		// what the shadow cannot see: a login before the ring was read, and the windows moved since.
		const FAcBridgeReader* Reader = Subsystem->GetReader();
		FAcRetailUiLayoutSnapshot Retail;
		if (Reader && Reader->ReadRetailUiLayout(Layout->RetailSeq, Retail))
		{
			Layout->Retail = MoveTemp(Retail);
			Layout->RetailOptions = MakeRetailOptions(Layout->Retail);
		}
		if (Layout->Retail.bValid)
		{
			Source.bHasDescription = true;
			Source.DescriptionRevision = FMath::Max(Source.DescriptionRevision, 1u);
			Source.Saved = &Layout->RetailOptions;
			Source.OptionsRevision = Layout->Retail.Generation;
			if (!Layout->Retail.WorldName.IsEmpty())
			{
				Source.World = TCHAR_TO_ANSI(*Layout->Retail.WorldName);
			}
		}
		FAcPlayerOptionState PlayerOptions;
		if (Reader && Reader->ReadPlayerOptions(Layout->PlayerOptionsSeq, PlayerOptions))
		{
			Layout->RetailOptionBits.Reset();
			Layout->RetailOptionsPlayer = 0u;
			if (PlayerOptions.bValid && PlayerOptions.bComplete && PlayerOptions.PlayerIid != 0u)
			{
				Layout->RetailOptionsPlayer = PlayerOptions.PlayerIid;
				Layout->RetailOptionBits = PlayerOptions.ValueBits;
			}
		}
		if (Layout->RetailOptionBits && Layout->RetailOptionsPlayer == Ctx.PlayerGuid)
		{
			Source.bLocked = HasPlayerOption(*Layout->RetailOptionBits, GAcRetailUiLockOption);
			Source.bSideBySideVitals = HasPlayerOption(*Layout->RetailOptionBits, AcPlayerOptionCatalog::SideBySideVitalsOptionId);
			WorldTooltip->bEnabled = HasPlayerOption(*Layout->RetailOptionBits, GAcRetailUiWorldTooltipsOption);
		}
	}
	// The automatic layout file names the character as the world names it (with any '+').
	const UAcWorldTooltipDomain* Names = Subsystem->GetDomain<UAcWorldTooltipDomain>();
	if (Names && Ctx.PlayerGuid != 0u)
	{
		Source.Character = TCHAR_TO_ANSI(*Names->FindOwnName(Ctx.PlayerGuid));
	}
	Layout->NamesPlayer = Ctx.PlayerGuid;
	Layout->WorldName = ANSI_TO_TCHAR(Source.World.c_str());
	Layout->CharacterName = ANSI_TO_TCHAR(Source.Character.c_str());
	Layout->Layout.Update(Source, Screen, Defaults, AcRetailKeymap::KeymapDirectory(), bDefaultsDirty);
	bDefaultsDirty = false;
	StoreLoadedWindowBoxes();
}

bool UAcRetailUiDomain::FindPlayerFileNames(uint32 PlayerId, FString& OutWorld, FString& OutCharacter) const
{
	if (!Layout || PlayerId == 0u || Layout->NamesPlayer != PlayerId || Layout->WorldName.IsEmpty() ||
		Layout->CharacterName.IsEmpty())
	{
		return false;
	}
	OutWorld = Layout->WorldName;
	OutCharacter = Layout->CharacterName;
	return true;
}

void UAcRetailUiDomain::MoveWindow(uint32 ElementId, const FIntPoint& Pixel)
{
	PreviewBoxes.Remove(ElementId);
	const uint32 WindowId = Layout ? Layout->Layout.MoveWindow(ElementId, Pixel.X, Pixel.Y) : 0u;
	if (WindowId != 0u && AcCore::IsUiWindowBoxKept(WindowId))
	{
		StoreWindowBox(ElementId, WindowId, FIntRect(Pixel, Pixel), false);
	}
	PlaceWindows(nullptr);
}

void UAcRetailUiDomain::ResizeWindow(uint32 ElementId, const FIntRect& Box)
{
	PreviewBoxes.Remove(ElementId);
	const uint32 WindowId = Layout ? Layout->Layout.ResizeWindow(ElementId, Box) : 0u;
	// The 3D view's own ResizeTo writes nothing to the player module: its box lasts the session, or a layout file.
	if (WindowId != 0u && ElementId != AcRetailUiWindow::SmartBox)
	{
		StoreWindowBox(ElementId, WindowId, Box, true);
	}
	PlaceWindows(nullptr);
}

void UAcRetailUiDomain::ToggleMainChatSizeBox()
{
	const TSharedPtr<IAcOriginalViewRetailWindow> MainChat = RetailWindows.FindRef(AcRetailUiWindow::MainChat).Pin();
	if (Layout && MainChat && Layout->Layout.ToggleMainChatSizeBox(MainChat->GetWindowLimits()))
	{
		PlaceWindows(nullptr);
	}
}

void UAcRetailUiDomain::StoreLoadedWindowBoxes()
{
	const TArray<FAcOriginalViewWindowPlacement> Placements = Layout->Layout.GetPendingFilePlacements();
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->IsNativeBackend())
	{
		FAcNativeWindowLayout Edit;
		for (const FAcOriginalViewWindowPlacement& Placement : Placements)
		{
			const FIntRect& Box = Placement.Box;
			Edit.Windows.Add({Placement.WindowId, Box.Min.X, Box.Min.Y, Box.Width(), Box.Height()});
		}
		// Admission can precede the in-world player state. Keep the import for the next source read if it is refused.
		if (!Edit.Windows.IsEmpty() && !AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {MoveTemp(Edit)}))
		{
			return;
		}
	}
	else
	{
		for (const FAcOriginalViewWindowPlacement& Placement : Placements)
		{
			StoreWindowBox(Placement.ElementId, Placement.WindowId, Placement.Box, true);
		}
	}
	Layout->Layout.ClearPendingFilePlacements();
}

void UAcRetailUiDomain::StoreWindowBox(uint32 ElementId, uint32 WindowId, const FIntRect& Box, bool bResized)
{
	// The box goes where the module is kept: the native session's player state, or the retail client's own window,
	// whose ResizeTo and MoveTo store it (re/wire/ui-layout-state.md), in that order.
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->IsNativeBackend())
	{
		AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeWindowMove{WindowId, Box.Min.X, Box.Min.Y,
			bResized ? Box.Width() : 0, bResized ? Box.Height() : 0}});
		return;
	}
	if (bResized)
	{
		Layout->PendingRetailRequests.Add({ElementId, AC_RETAIL_UI_WINDOW_OP_RESIZE, Box.Width(), Box.Height()});
	}
	Layout->PendingRetailRequests.Add({ElementId, AC_RETAIL_UI_WINDOW_OP_MOVE, Box.Min.X, Box.Min.Y});
	SendPendingRetailRequests();
}

void UAcRetailUiDomain::ForwardWindowVisibility(uint32 ElementId, bool bShown)
{
	// Only a floating chat is shown or hidden by the player on the host; the power bar follows the combat mode on both
	// sides. The native session needs nothing here: it stores what the host shows at logoff (SyncKeptWindowVisibility).
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (!Layout || !Algo::Find(AcRetailUiWindow::FloatingChat, ElementId) || (Lobby && Lobby->IsNativeBackend()))
	{
		return;
	}
	Layout->PendingRetailRequests.Add({ElementId, AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE, bShown ? 1 : 0, 0});
	SendPendingRetailRequests();
}

void UAcRetailUiDomain::FindChatOpacity(uint32 ElementId, float& OutRest, float& OutActive) const
{
	// A floating chat keeps ChatInterface's constructor values; the main chat rests opaque, as the live client's does
	// (re/wire/ui-layout-state.md).
	OutRest = ElementId == AcRetailUiWindow::MainChat ? 1.0f : 0.5f;
	OutActive = 1.0f;
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Layout && Lobby && Lobby->IsNativeBackend())
	{
		// The global options the Chat options page writes, as this login's PlayerDescription held them: each chat
		// window passes them to its setters at login (re/wire/ui-options-chat-config.md). A description left from the
		// last session is not this login's.
		if (Layout->Layout.GetSession() == Lobby->GetNativeSessionEpoch())
		{
			const AcCore::FUiChatOpacity Opacity =
				AcCore::ApplyUiChatOpacity({OutRest, OutActive}, Layout->Layout.GetChatOpacity());
			OutRest = Opacity.Resting;
			OutActive = Opacity.Active;
		}
		return;
	}
	if (!Layout || !Layout->Retail.bValid)
	{
		return;
	}
	for (const FAcRetailUiWindowState& Window : Layout->Retail.Windows)
	{
		if (Window.ElementId == ElementId && Window.bHasOpacity)
		{
			OutRest = Window.DefaultOpacity;
			OutActive = Window.ActiveOpacity;
			return;
		}
	}
}

bool UAcRetailUiDomain::SetChatWindowFilter(uint32 WindowId, uint64 Mask)
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() && AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeChatFilterEdit{WindowId, Mask}});
}

bool UAcRetailUiDomain::SetChatWindowTitle(uint32 WindowId, const FString& Title)
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() && AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeChatTitleEdit{WindowId, Title}});
}

bool UAcRetailUiDomain::SetChatOpacity(float Resting, float Active)
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() &&
		AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeChatOpacityEdit{Resting, Active}});
}

bool UAcRetailUiDomain::SaveChatOptions()
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() && AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeOptionEdits{{}, true, EAcNativeOptionPreview::Apply, EAcNativeOptionPage::Chat}});
}

bool UAcRetailUiDomain::ResetChatOptions()
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() && AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeOptionEdits{{}, false, EAcNativeOptionPreview::Reset, EAcNativeOptionPage::Chat}});
}

const AcCore::FPlayerDescriptionGameplayOptions* UAcRetailUiDomain::FindNativeGameplayOptions() const
{
	return Layout && Layout->Native && Layout->Native->GameplayOptions ? &*Layout->Native->GameplayOptions : nullptr;
}

void UAcRetailUiDomain::FindKeptWindowVisibility(uint32& OutKnown, uint32& OutShown) const
{
	OutKnown = 0u;
	OutShown = 0u;
	if (!Layout)
	{
		return;
	}
	const auto IsHostedShown = [this](uint32 ElementId)
	{
		const TObjectPtr<UWidget>* Window = Windows.Find(ElementId);
		const ESlateVisibility Visibility = Window && *Window ? (*Window)->GetVisibility() : ESlateVisibility::Collapsed;
		return Visibility != ESlateVisibility::Collapsed && Visibility != ESlateVisibility::Hidden;
	};
	for (const FAcOriginalViewWindowPlacement& Placement : Layout->Layout.GetPlacements())
	{
		if (Placement.WindowId == 0u || Placement.WindowId >= 32u || !AcCore::IsUiWindowVisibilityKept(Placement.WindowId))
		{
			continue;
		}
		const uint32 Bit = 1u << Placement.WindowId;
		bool bKnown = false;
		bool bShown = false;
		if (Algo::Find(AcRetailUiWindow::FloatingChat, Placement.ElementId))
		{
			// Its owner, the main chat, hosts it only while it shows.
			bKnown = Windows.Contains(AcRetailUiWindow::MainChat);
			bShown = IsHostedShown(Placement.ElementId);
		}
		else if (Placement.ElementId == AcRetailUiWindow::PowerBar)
		{
			// Hosted by its owner only while it shows.
			bKnown = true;
			bShown = IsHostedShown(Placement.ElementId);
		}
		else
		{
			bKnown = Windows.Contains(Placement.ElementId);
			bShown = Placement.bShown;
		}
		if (bKnown)
		{
			OutKnown |= Bit;
			OutShown |= bShown ? Bit : 0u;
		}
	}
}

void UAcRetailUiDomain::SyncKeptWindowVisibility()
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (!Layout || !Lobby || !Lobby->IsNativeBackend())
	{
		return;
	}
	uint32 Known = 0u;
	uint32 Shown = 0u;
	FindKeptWindowVisibility(Known, Shown);
	if (Known == Layout->SentKeptKnown && Shown == Layout->SentKeptShown)
	{
		return;
	}
	// The session keeps it for its logoff; a refused command (not in world yet) goes again next frame.
	if (AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeWindowVisibility{Known, Shown}}))
	{
		Layout->SentKeptKnown = Known;
		Layout->SentKeptShown = Shown;
	}
}

void UAcRetailUiDomain::PreviewWindowMove(uint32 ElementId, const FIntPoint& Pixel)
{
	FIntRect Box;
	if (FindWindowBox(ElementId, Box))
	{
		PreviewWindowBox(ElementId, FIntRect(Pixel, Pixel + Box.Size()));
	}
}

void UAcRetailUiDomain::PreviewWindowBox(uint32 ElementId, const FIntRect& Box)
{
	PreviewBoxes.Add(ElementId, Box);
	PlaceWindows(nullptr);
}

void UAcRetailUiDomain::SendPendingRetailRequests()
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	if (!Layout || !Writer || !Writer->EnsureOpen())
	{
		return;
	}
	// The bridge takes one request at a time, in order: the next goes once it took the last.
	while (!Layout->PendingRetailRequests.IsEmpty())
	{
		const FAcRetailUiPendingRequest& Request = Layout->PendingRetailRequests[0];
		if (!Writer->RequestRetailUiWindow(Request.ElementId, Request.Op, Request.A, Request.B))
		{
			return;
		}
		Layout->PendingRetailRequests.RemoveAt(0);
	}
}

bool UAcRetailUiDomain::ConsumeSavedVisibility(uint32 ElementId, uint32& InOutSeenLoads, bool& bOutShown) const
{
	if (!Layout || Layout->Layout.GetDescriptionLoads() == InOutSeenLoads)
	{
		return false;
	}
	// After a logoff and login, the layout still holds the last session's description until the new one is read: its
	// saved visibility is not this login's.
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->IsNativeBackend() && Layout->Layout.GetSession() != Lobby->GetNativeSessionEpoch())
	{
		return false;
	}
	for (const FAcOriginalViewWindowPlacement& Placement : Layout->Layout.GetPlacements())
	{
		if (Placement.ElementId == ElementId)
		{
			InOutSeenLoads = Layout->Layout.GetDescriptionLoads();
			bOutShown = Placement.bShown;
			return true;
		}
	}
	return false;
}

bool UAcRetailUiDomain::IsUiLocked() const
{
	return Layout && Layout->Layout.IsLocked();
}

bool UAcRetailUiDomain::IsSideBySideVitals() const
{
	return Layout && Layout->Layout.IsSideBySideVitals();
}

void UAcRetailUiDomain::ToggleUiLock()
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->IsNativeBackend())
	{
		// Keep both clicks of a quick pair: the worker resolves each toggle against its current option.
		AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeToggleUiLock{}});
	}
	else if (Subsystem)
	{
		// The retail client's own command turns its lock and sends the option.
		Subsystem->RequestChatCommand(TEXT("@lockui"));
	}
}

void UAcRetailUiDomain::SyncControls(uint32 ElementId, UWidget& Window, IAcOriginalViewRetailWindow& Framed,
	bool bShown)
{
	if (!Host)
	{
		return;
	}
	// UpdateLockedStatus: the window shows its locked frame or its bars.
	const bool bLocked = IsUiLocked();
	Framed.SetWindowLocked(bLocked);
	TObjectPtr<UAcRetailWindowControls>& Bars = Controls.FindOrAdd(ElementId);
	if (!Bars)
	{
		Bars = CreateWidget<UAcRetailWindowControls>(Host, UAcRetailWindowControls::StaticClass());
		Bars->Bind(*this, ElementId);
	}
	if (!Host->SetControls(Window, *Bars))
	{
		return;
	}
	// A window its owner hides (a radar with nothing to show) takes no press on its bars either.
	const ESlateVisibility WindowVisibility = Window.GetVisibility();
	const bool bWindowShows = WindowVisibility != ESlateVisibility::Collapsed && WindowVisibility != ESlateVisibility::Hidden;
	TArray<FAcRetailWindowBar> Handles = Framed.GetWindowBars();
	// A floating chat window's and the examination window's close button stand in their title row, over its drag bar.
	uint32 CloseButton = 0;
	if (Algo::Find(AcRetailUiWindow::FloatingChat, ElementId))
	{
		CloseButton = AcChatRetail::FloatingClose;
	}
	else if (ElementId == AcRetailUiWindow::Examination)
	{
		CloseButton = AcExaminationRetail::CloseButton;
	}
	static_assert(AcChatRetail::FloatingTitleDrag == AcExaminationRetail::TitleDrag, "one title drag bar element");
	FIntRect Close(0, 0, 0, 0);
	if (CloseButton != 0 && Framed.FindElementRect(CloseButton, Close))
	{
		for (FAcRetailWindowBar& Handle : Handles)
		{
			if (Handle.ElementId == AcChatRetail::FloatingTitleDrag)
			{
				// The close button takes presses in the right end of the title row.
				Handle.Box.Max.X = FMath::Clamp(Close.Min.X, Handle.Box.Min.X, Handle.Box.Max.X);
				Handle.bVisible &= Handle.Box.Width() > 0;
			}
		}
	}
	Bars->Sync(Handles, Framed.GetWindowLimits(), bShown && bWindowShows && !bLocked);
}

void UAcRetailUiDomain::ReleaseControls(uint32 ElementId)
{
	TObjectPtr<UAcRetailWindowControls> Bars;
	if (Controls.RemoveAndCopyValue(ElementId, Bars) && Bars)
	{
		Bars->Sync({}, {}, false);
		Bars->RemoveFromParent();
	}
	Shells.Remove(ElementId);
	TObjectPtr<UImage> ShellImage;
	if (ShellImages.RemoveAndCopyValue(ElementId, ShellImage) && ShellImage)
	{
		ShellImage->RemoveFromParent();
	}
}

TSharedPtr<IAcOriginalViewRetailWindow> UAcRetailUiDomain::FindShell(uint32 ElementId)
{
	// The panels window's owner draws its page (the inventory); the window around it, its frame and bars, is its own
	// layout's (re/wire/ui-layout-state.md, "Window controls").
	if (ElementId != AcRetailUiWindow::Panels)
	{
		return nullptr;
	}
	if (const TSharedPtr<IAcOriginalViewRetailWindow>* Found = Shells.Find(ElementId))
	{
		return *Found;
	}
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Shell =
		Appearance ? Appearance->CreateRetailWindowFrame(AcRetailUiWindow::PanelsLayout, AcRetailUiWindow::PanelsKey) : nullptr;
	if (Shell)
	{
		// The panels window's layout hides it until it opens; on the host it shows while its page does (SyncShell).
		Shell->SetVisible(AcRetailUiWindow::PanelsKey, true);
		Shells.Add(ElementId, Shell);
	}
	return Shell;
}

void UAcRetailUiDomain::SyncShell(uint32 ElementId, UWidget& Window, IAcOriginalViewRetailWindow& Shell,
	IAcOriginalViewRetailWindow* Page, const FIntPoint& Size)
{
	if (!Host)
	{
		return;
	}
	Shell.ResizeRoot(Size);
	// The page stands in the frame's page container and takes its size (re-anchored with the window's): a page whose
	// own layout is taller (the spellbook's 300 x 600) is fitted to it as the panels window fits its pages.
	FIntRect Container;
	const bool bContainer = Shell.FindElementRect(AcRetailUiWindow::PanelsPageContainer, Container);
	if (Page)
	{
		Page->ResizeRoot(bContainer ? Container.Size() : FIntPoint::ZeroValue);
		// Drawn now, so the frame below knows where the page covers it this frame.
		Page->GetBrush();
	}
	// Where the page draws, its drawing replaces the frame's, so the frame's background does not darken it (#7399).
	Shell.SetReplacedElement(Page && bContainer ? AcRetailUiWindow::PanelsPageContainer : 0u, Page);
	TObjectPtr<UImage>& Image = ShellImages.FindOrAdd(ElementId);
	if (!Image)
	{
		Image = NewObject<UImage>(Host);
	}
	FSlateBrush Brush = Shell.GetBrush();
	// Keep the size in the brush: moving to the incoming page can rebuild the shell's Slate image.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Host);
	const float Units = Scale > 0.0f ? 1.0f / Scale : 1.0f;
	Brush.ImageSize = Brush.ImageSize * Units;
	Image->SetBrush(Brush);
	// The frame shows while its window does (the panels window's is its owner's open state).
	const ESlateVisibility WindowVisibility = Window.GetVisibility();
	const bool bWindowShows = WindowVisibility != ESlateVisibility::Collapsed && WindowVisibility != ESlateVisibility::Hidden;
	Image->SetVisibility(bWindowShows ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	Host->SetShell(Window, *Image, bContainer ? Container.Min : FIntPoint::ZeroValue);
}

bool UAcRetailUiDomain::HandleLayoutCommand(const FString& Text)
{
	if (!Layout || !IsHosting())
	{
		return false;
	}
	const FAcRetailUiCommand Command = AcParseRetailUiCommand(Text);
	// re/wire/ui-layout-state.md: the layout files of a retail client at Original View's screen size.
	switch (Command.Kind)
	{
	case EAcRetailUiCommand::None:
		return false;
	case EAcRetailUiCommand::SaveLayout:
		Layout->Layout.SaveFile(Command.FileName, AcRetailKeymap::KeymapDirectory());
		break;
	case EAcRetailUiCommand::LoadLayout:
		if (Layout->Layout.LoadFile(Command.FileName, AcRetailKeymap::KeymapDirectory()))
		{
			StoreLoadedWindowBoxes();
			PlaceWindows(nullptr);
		}
		break;
	case EAcRetailUiCommand::ToggleLock:
		ToggleUiLock();
		break;
	case EAcRetailUiCommand::Refused:
		if (UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr)
		{
			UiModel->ShowLocalNotice(Command.Usage);
		}
		break;
	}
	return true;
}

void UAcRetailUiDomain::SyncWorldTooltip()
{
	if (!Host)
	{
		return;
	}
	const UAcWorldTooltipDomain* Names = Subsystem->GetDomain<UAcWorldTooltipDomain>();
	if (!WorldTooltip->bEnabled || !Names || !Names->GetRetailHover())
	{
		WorldTooltip->Display.Reset(*Host);
		return;
	}
	const UAcWorldTooltipDomain::FRetailHover& Hover = *Names->GetRetailHover();
	const UAcLegacyViewDomain* Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>();
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = Legacy->GetNativeUiPreviewAppearance();
	if (WorldTooltip->Appearance.Pin() != Appearance)
	{
		WorldTooltip->Display.ClearTemplates(*Host);
		WorldTooltip->Appearance = Appearance;
		WorldTooltip->Template = Appearance->CreateRetailWindow(0x21000041u, 0x10000395u);
	}
	const double Now = FPlatformTime::Seconds();
	WorldTooltip->Display.UpdateWorld(*Host, Hover.ObjectId, Hover.Name, WorldTooltip->Template.Get(),
		Hover.PointerScreen, FSlateApplication::Get().GetPressedMouseButtons().Num() != 0,
		Hover.bItemDrag, Hover.bPosed, Now);
}

void UAcRetailUiDomain::ShowHost(bool bShown)
{
	// A tooltip whose owner is gone goes with it.
	if (TooltipOwner.IsStale() || (!bShown && TooltipOwner.IsValid()))
	{
		TooltipOwner.Reset();
		if (Host)
		{
			Host->SetTooltip(nullptr, FVector2D::ZeroVector);
		}
	}
	if (!bShown)
	{
		if (Host)
		{
			if (SmartBoxFrameImage)
			{
				Host->Remove(*SmartBoxFrameImage);
				SmartBoxFrameImage = nullptr;
			}
			SmartBoxFrame.Reset();
			SmartBoxFrameAppearance.Reset();
			if (WorldTooltip)
			{
				WorldTooltip->Display.ResetWorld(*Host);
			}
			Host->SetScreenNotices(nullptr);
			Host->SetDragIcon(nullptr, FVector2D::ZeroVector);
			if (Host->IsInViewport())
			{
				Host->RemoveFromParent();
			}
		}
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!Host && World)
	{
		Host = CreateWidget<UAcRetailUiHostWidget>(World, UAcRetailUiHostWidget::StaticClass());
	}
	if (Host)
	{
		const UAcCinematicCameraDomain* Cinematic = Subsystem ? Subsystem->GetDomain<UAcCinematicCameraDomain>() : nullptr;
		Host->SetCleanFeed(Cinematic && Cinematic->IsCleanFeedActive());
		if (!Host->IsInViewport())
		{
			Host->AddToViewport(AcUiZBands::RetailUi);
		}
	}
}

void UAcRetailUiDomain::SyncSmartBoxFrame(bool bInWorld,
	const TSharedPtr<const IAcOriginalViewUiAppearance>& Appearance)
{
	// A resize bar dragging the 3D view's edge moves the frame with the pointer.
	const FIntRect* Preview = PreviewBoxes.Find(AcRetailUiWindow::SmartBox);
	const FIntRect Box = Preview ? *Preview : Layout->Layout.GetSmartBoxFrameBox();
	FIntRect Visible = Box;
	Visible.Clip(FIntRect(FIntPoint::ZeroValue, DefaultsScreen));
	const auto HideFrame = [this]()
	{
		if (SmartBoxFrameImage)
		{
			SmartBoxFrameImage->SetVisibility(ESlateVisibility::Collapsed);
		}
		if (SmartBoxControls)
		{
			SmartBoxControls->Sync({}, {}, false);
		}
	};
	if (!bInWorld || IsUiLocked() || !Appearance || Visible.IsEmpty())
	{
		HideFrame();
		return;
	}

	const FIntRect Crop(Visible.Min - Box.Min, Visible.Max - Box.Min);
	const FIntPoint Size = Box.Size();
	if (SmartBoxFrameAppearance.Pin() != Appearance || SmartBoxFrameSize != Size || SmartBoxFrameCrop != Crop)
	{
		SmartBoxFrame = Appearance->CreateSmartBoxFrame(Size, Crop);
		SmartBoxFrameAppearance = Appearance;
		SmartBoxFrameSize = Size;
		SmartBoxFrameCrop = Crop;
	}
	const FSlateBrush* Drawn = SmartBoxFrame ? &SmartBoxFrame->GetBrush() : nullptr;
	if (!Drawn || !Drawn->GetResourceObject())
	{
		HideFrame();
		return;
	}
	if (!SmartBoxFrameImage)
	{
		SmartBoxFrameImage = NewObject<UImage>(Host);
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Host);
	const FVector2D BrushSize = Drawn->ImageSize / (Scale > 0.0f ? Scale : 1.0f);
	const FSlateBrush& Current = SmartBoxFrameImage->GetBrush();
	if (Current.GetResourceObject() != Drawn->GetResourceObject() || Current.ImageSize != BrushSize)
	{
		FSlateBrush Brush = *Drawn;
		Brush.ImageSize = BrushSize;
		SmartBoxFrameImage->SetBrush(Brush);
	}
	SmartBoxFrameImage->SetVisibility(ESlateVisibility::HitTestInvisible);
	Host->Place(*SmartBoxFrameImage, Visible.Min, true, GAcSmartBoxFrameZOrder);

	// The frame's resize bars take presses as a window's do (re/wire/ui-layout-state.md, "SmartBox edge frame"); there is
	// no drag bar. They stand where the frame's raster shows them, from its visible corner.
	if (!SmartBoxControls)
	{
		SmartBoxControls = CreateWidget<UAcRetailWindowControls>(Host, UAcRetailWindowControls::StaticClass());
		SmartBoxControls->Bind(*this, AcRetailUiWindow::SmartBox);
	}
	if (!Host->SetControls(*SmartBoxFrameImage, *SmartBoxControls))
	{
		return;
	}
	TArray<FAcRetailWindowBar> Bars = SmartBoxFrame->GetWindowBars();
	for (FAcRetailWindowBar& Bar : Bars)
	{
		Bar.Box -= Crop.Min;
	}
	// Its DAT maximum does not hold the 3D view short of the screen (#7091).
	FAcRetailWindowLimits Limits = SmartBoxFrame->GetWindowLimits();
	Limits.MaxWidth = FMath::Max(Limits.MaxWidth.Get(DefaultsScreen.X), DefaultsScreen.X);
	Limits.MaxHeight = FMath::Max(Limits.MaxHeight.Get(DefaultsScreen.Y), DefaultsScreen.Y);
	SmartBoxControls->Sync(Bars, Limits, true);
}

bool UAcRetailUiDomain::FindSmartBoxViewBox(const FIntPoint& Viewport, FIntRect& OutBox) const
{
	if (!Layout || Viewport != DefaultsScreen || Viewport.X <= 0 || Viewport.Y <= 0)
	{
		return false;
	}
	const FIntRect* Preview = PreviewBoxes.Find(AcRetailUiWindow::SmartBox);
	FIntRect Box = Preview ? *Preview : Layout->Layout.GetSmartBoxFrameBox();
	Box.Clip(FIntRect(FIntPoint::ZeroValue, Viewport));
	if (Box.IsEmpty())
	{
		return false;
	}
	OutBox = Box;
	return true;
}

void UAcRetailUiDomain::HostWindow(uint32 ElementId, UWidget& Window,
	const TSharedPtr<IAcOriginalViewRetailWindow>& RetailWindow)
{
	RetailWindows.Add(ElementId, RetailWindow);
	for (auto It = Windows.CreateIterator(); It; ++It)
	{
		if (It->Value == &Window && It->Key != ElementId)
		{
			// The same surface hosted as another window (the vitals' option swap): the old window's bars, frame and
			// retail window go with it, as ReleaseWindow lets them go.
			ReleaseControls(It->Key);
			RetailWindows.Remove(It->Key);
			It.RemoveCurrent();
		}
		else if (It->Key == ElementId && It->Value != &Window)
		{
			// A newer surface for the same window (its owner was rebuilt) replaces the old one on the canvas.
			if (Host && It->Value)
			{
				Host->Remove(*It->Value);
			}
			It.RemoveCurrent();
		}
	}
	Windows.Add(ElementId, &Window);
	ShowHost(true);
	PlaceWindows(nullptr);
}

bool UAcRetailUiDomain::SetDragIcon(UTexture2D* Icon, const FVector2D& PointerScreen)
{
	if (!Host || !Host->IsInViewport() || (Icon && !IsHosting()))
	{
		return false;
	}
	Host->SetDragIcon(Icon, PointerScreen);
	return true;
}

void UAcRetailUiDomain::HostDialog(UWidget& Window, const FIntPoint& SizePixels, TOptional<FIntPoint> Origin)
{
	FAcRetailDialogPlacement& Placement = Dialogs.FindOrAdd(&Window);
	Placement.Size = SizePixels;
	Placement.Origin = Origin;
	ShowHost(true);
	PlaceWindows(nullptr);
}

void UAcRetailUiDomain::HostPanelPage(UWidget& Page, const TSharedPtr<IAcOriginalViewRetailWindow>& RetailWindow,
	FAcRetailPanelPageActions Actions)
{
	// A replaced page comes back only once its owner has closed it: one that kept it open would take the window back
	// every frame.
	if (DisplacedPanelPages.Contains(&Page))
	{
		return;
	}
	// gmPanelUI::RecvNotice_SetPanelVisibility: a page that shows hides the one before, whose owner closes it.
	UWidget* const Before = PanelPage;
	const bool bNewPresentation = Before != &Page ||
		RetailWindows.FindRef(AcRetailUiWindow::Panels).Pin() != RetailWindow;
	TFunction<void()> CloseBefore;
	if (Before != &Page)
	{
		RememberedPanelPage.Reset();
		ReopenRememberedPanelPage = nullptr;
		if (Before)
		{
			DisplacedPanelPages.Add(Before);
			CloseBefore = MoveTemp(PanelPageActions.Close);
			if (Actions.bRemembersPage && !PanelPageActions.bRemembersPage)
			{
				RememberedPanelPage = Before;
				ReopenRememberedPanelPage = MoveTemp(PanelPageActions.Reopen);
			}
		}
	}
	PanelPage = &Page;
	PanelPageActions = MoveTemp(Actions);
	HostWindow(AcRetailUiWindow::Panels, Page, RetailWindow);
	// HostWindow builds the Slate surface and SyncShell fits the page to the current container.
	// Present incoming art before Slate can paint it. The owner still refreshes its open page.
	if (bNewPresentation && Host && Host->Holds(Page))
	{
		if (UAcRetailWindowSurface* Surface = Cast<UAcRetailWindowSurface>(&Page))
		{
			Surface->Present();
		}
		else if (UAcInventoryRetailSurface* Inventory = Cast<UAcInventoryRetailSurface>(&Page))
		{
			Inventory->Present();
		}
	}
	if (CloseBefore)
	{
		CloseBefore();
	}
}

void UAcRetailUiDomain::ReleasePanelPage(UWidget& Page)
{
	// Only the page showing takes the window with it; a replaced page is already gone, and may show again.
	DisplacedPanelPages.Remove(&Page);
	if (PanelPage != &Page)
	{
		return;
	}
	const TWeakObjectPtr<UWidget> PreviousPage = RememberedPanelPage;
	TFunction<void()> Reopen = MoveTemp(ReopenRememberedPanelPage);
	ReleaseWindow(Page);
	if (PreviousPage.IsValid() && Reopen)
	{
		DisplacedPanelPages.Remove(PreviousPage);
		Reopen();
	}
}

void UAcRetailUiDomain::ReleaseWindow(UWidget& Window)
{
	HideTooltipWithin(Window);
	// A page let go of outright (its owner left the host) may show again when it comes back.
	DisplacedPanelPages.Remove(&Window);
	if (PanelPage == &Window || RememberedPanelPage.Get() == &Window)
	{
		RememberedPanelPage.Reset();
		ReopenRememberedPanelPage = nullptr;
	}
	if (PanelPage == &Window)
	{
		PanelPage = nullptr;
		PanelPageActions = {};
	}
	Dialogs.Remove(&Window);
	for (auto It = Windows.CreateIterator(); It; ++It)
	{
		if (It->Value == &Window)
		{
			if (Layout && It->Key == AcRetailUiWindow::MainChat)
			{
				Layout->Layout.ClearMainChatSizeBox();
			}
			ReleaseControls(It->Key);
			RetailWindows.Remove(It->Key);
			It.RemoveCurrent();
		}
	}
	if (Host)
	{
		Host->Remove(Window);
	}
	if (Windows.IsEmpty() && Dialogs.IsEmpty())
	{
		ShowHost(false);
	}
}

#if WITH_EDITOR
TArray<uint32> UAcRetailUiDomain::GetVisibleWindowIdsForDiagnostics() const
{
	TArray<uint32> Visible;
	if (IsHosting() && Host && Host->IsVisible())
	{
		for (const TPair<uint32, TObjectPtr<UWidget>>& Entry : Windows)
		{
			if (Entry.Value && Entry.Value->IsVisible())
			{
				Visible.Add(Entry.Key);
			}
		}
	}
	Visible.Sort();
	return Visible;
}
#endif

bool UAcRetailUiDomain::IsHosted(const UWidget& Window) const
{
	if (Dialogs.Contains(&Window))
	{
		return true;
	}
	for (const TPair<uint32, TObjectPtr<UWidget>>& Entry : Windows)
	{
		if (Entry.Value == &Window)
		{
			return true;
		}
	}
	return false;
}

static const FAcOriginalViewWindowPlacement* FindPlacementIn(const TArray<FAcOriginalViewWindowPlacement>& Placements,
	uint32 ElementId)
{
	return Placements.FindByPredicate(
		[ElementId](const FAcOriginalViewWindowPlacement& Placement) { return Placement.ElementId == ElementId; });
}

bool UAcRetailUiDomain::FindWindowBox(uint32 ElementId, FIntRect& OutBox) const
{
	// Until the layout has placed anything (its first frame), the gameplay layout's own boxes.
	const TArray<FAcOriginalViewWindowPlacement>& Placements =
		Layout && !Layout->Layout.GetPlacements().IsEmpty() ? Layout->Layout.GetPlacements() : Defaults;
	if (const FAcOriginalViewWindowPlacement* Placement = FindPlacementIn(Placements, ElementId))
	{
		OutBox = Layout ? Layout->Layout.GetDisplayedBox(*Placement) : Placement->Box;
		return true;
	}
	return false;
}

bool UAcRetailUiDomain::FindVisibleWindowBox(uint32 ElementId, FIntRect& OutBox) const
{
	const UWidget* Window = Windows.FindRef(ElementId);
	const UPanelWidget* Frame = Window ? Window->GetParent() : nullptr;
	if (!Host || !Host->IsInViewport() || !Host->IsVisible() || !Frame || !Frame->IsVisible() || !Window->IsVisible())
	{
		return false;
	}
	if (const FIntRect* Preview = PreviewBoxes.Find(ElementId))
	{
		OutBox = *Preview;
		return true;
	}
	return FindWindowBox(ElementId, OutBox);
}

bool UAcRetailUiDomain::FindDecalWindowBox(uint32 ElementId, FIntRect& OutBox) const
{
	if (ElementId == AcRetailUiWindow::SmartBox && Layout)
	{
		const FIntRect Box = Layout->Layout.GetSmartBoxLayoutBox();
		if (Box.Width() > 0 && Box.Height() > 0)
		{
			OutBox = Box;
			return true;
		}
	}
	return FindVisibleWindowBox(ElementId, OutBox) || FindWindowBox(ElementId, OutBox);
}

void UAcRetailUiDomain::PlaceWindows(const FAcFrameContextV2* Ctx)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	const bool bAppearanceChanged = DefaultsAppearance.Pin() != Appearance;
	FIntPoint Screen(0, 0);
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		Screen = GEngine->GameViewport->Viewport->GetSizeXY();
	}
	if (Appearance && (bAppearanceChanged || Screen != DefaultsScreen) && Screen.X > 0 && Screen.Y > 0)
	{
		if (bAppearanceChanged)
		{
			ReleaseControls(AcRetailUiWindow::Panels);
		}
		// Retail lays its gameplay layout out for the screen in pixels (re/wire/ui-layout-state.md).
		Defaults = Appearance->FindGameplayWindows(Screen);
		DefaultsScreen = Screen;
		DefaultsAppearance = Appearance;
		bDefaultsDirty = true;
	}
	if (Ctx && Layout && (bDefaultsDirty || !Defaults.IsEmpty()))
	{
		ReadLayoutSource(*Ctx, DefaultsScreen);
	}
	if (!Host)
	{
		return;
	}
	if (Ctx && Layout && Appearance)
	{
		SyncSmartBoxFrame(Ctx->bInWorld, Appearance);
	}
	if (TooltipOwner.IsStale())
	{
		// Its owner went without hiding it.
		TooltipOwner.Reset();
		Host->SetTooltip(nullptr, FVector2D::ZeroVector);
	}
	for (auto It = Windows.CreateIterator(); It; ++It)
	{
		// A window whose owner left the viewport (its domain tore it down) leaves the host with it; a window no widget
		// owns (the toolbar's) is its domain's to release.
		const UUserWidget* Owner = It->Value ? It->Value->GetTypedOuter<UUserWidget>() : nullptr;
		if (!It->Value || (Owner && !Owner->IsInViewport()))
		{
			ReleaseControls(It->Key);
			if (It->Value)
			{
				HideTooltipWithin(*It->Value);
				Host->Remove(*It->Value);
			}
			if (It->Value == PanelPage)
			{
				PanelPage = nullptr;
				PanelPageActions = {};
				RememberedPanelPage.Reset();
				ReopenRememberedPanelPage = nullptr;
			}
			It.RemoveCurrent();
			continue;
		}
		const TArray<FAcOriginalViewWindowPlacement>& Placements =
			Layout && !Layout->Layout.GetPlacements().IsEmpty() ? Layout->Layout.GetPlacements() : Defaults;
		const FAcOriginalViewWindowPlacement* Placement = FindPlacementIn(Placements, It->Key);
		const FAcOriginalViewWindowPlacement* Default = FindPlacementIn(Defaults, It->Key);
		if (!Placement)
		{
			Host->Place(*It->Value, FIntPoint::ZeroValue, true);
			continue;
		}
		// A window its bars are moving or resizing follows the pointer.
		const FIntRect* PreviewBox = PreviewBoxes.Find(It->Key);
		const FIntRect DisplayedBox = Layout ? Layout->Layout.GetDisplayedBox(*Placement) : Placement->Box;
		const FIntRect Box = PreviewBox ? *PreviewBox : DisplayedBox;
		const bool bFloatingChat = Algo::Find(AcRetailUiWindow::FloatingChat, It->Key) != nullptr;
		// Floating chat starts at the gameplay element's size. Other windows restore their template's box
		// when the placement returns to its default size.
		const FIntPoint Size = bFloatingChat || (Default && Box.Size() != Default->Box.Size()) ? Box.Size() : FIntPoint::ZeroValue;
		const TSharedPtr<IAcOriginalViewRetailWindow> RetailWindow = RetailWindows.FindRef(It->Key).Pin();
		const TSharedPtr<IAcOriginalViewRetailWindow> Shell = FindShell(It->Key);
		if (RetailWindow && !Shell)
		{
			RetailWindow->ResizeRoot(Size);
			if (Layout && It->Key == AcRetailUiWindow::MainChat)
			{
				RetailWindow->SetState(AcChatRetail::MaximizeButton,
					Layout->Layout.IsMainChatExpanded() ? AcChatRetail::Maximized : AcChatRetail::Restored);
			}
		}
		// Saved visibility shows or hides the windows that keep it (the placement); every other window shows by its
		// layout default. The panels window's is its owner's open state. Floating chats (seeded by their saved
		// visibility, ConsumeSavedVisibility), the environment panel, the combat panel, the power bar and the
		// examination window are hosted by their owners only while shown.
		const bool bShown = It->Key == AcRetailUiWindow::Panels || It->Key == AcRetailUiWindow::EnvPanel ||
			It->Key == AcRetailUiWindow::CombatPanel || It->Key == AcRetailUiWindow::PowerBar ||
			It->Key == AcRetailUiWindow::Examination || bFloatingChat || Placement->bShown;
		// #6692: overlapping windows stack as retail's gameplay root orders its children, which the defaults keep (the
		// toolbar over the combat panel's spellcasting bar), not in the order their owners hosted them. Retail never
		// changes that order (re/wire/ui-layout-state.md "The windows").
		const int32 Stacking = Default ? static_cast<int32>(Default - Defaults.GetData()) : 0;
		Host->Place(*It->Value, Box.Min, bShown, Stacking);
		if (!bShown)
		{
			// A hidden window's tooltip goes with it.
			HideTooltipWithin(*It->Value);
		}
		if (Shell)
		{
			SyncShell(It->Key, *It->Value, *Shell, RetailWindow.Get(), Size);
			SyncControls(It->Key, *It->Value, *Shell, bShown);
		}
		else if (RetailWindow)
		{
			SyncControls(It->Key, *It->Value, *RetailWindow, bShown);
		}
	}
	for (auto It = Dialogs.CreateIterator(); It; ++It)
	{
		const UUserWidget* Owner = It->Key ? It->Key->GetTypedOuter<UUserWidget>() : nullptr;
		if (!It->Key || (Owner && !Owner->IsInViewport()))
		{
			if (It->Key)
			{
				Host->Remove(*It->Key);
			}
			It.RemoveCurrent();
			continue;
		}
		const FAcRetailDialogPlacement& Placement = It->Value;
		const FIntPoint Corner = Placement.Origin.Get((Screen - Placement.Size) / 2);
		Host->Place(*It->Key, Corner, true, GAcRetailUiDialogZOrder);
	}
}

bool UAcRetailUiDomain::IsOnHost(const UWidget& Widget) const
{
	return Host && (Host.Get() == &Widget || Host->Contains(Widget));
}

void UAcRetailUiDomain::SetScreenNotices(const FSlateBrush* Brush)
{
	if (Host)
	{
		Host->SetScreenNotices(Brush);
	}
}

void UAcRetailUiDomain::ShowTooltip(const UObject& Owner, const FSlateBrush& Brush, const FVector2D& PointerScreen)
{
	TooltipOwner = &Owner;
	if (Host)
	{
		Host->SetTooltip(&Brush, PointerScreen);
	}
}

void UAcRetailUiDomain::HideTooltipWithin(const UWidget& Window)
{
	// The tooltip's owner is the window, a widget placed inside it, or a widget a user widget inside it built.
	const UObject* Owner = TooltipOwner.Get();
	bool bWithin = Owner && Owner->IsIn(&Window);
	for (const UWidget* Walk = Cast<UWidget>(Owner); Walk && !bWithin; Walk = Walk->GetParent())
	{
		bWithin = Walk == &Window;
	}
	if (bWithin)
	{
		HideTooltip(*Owner);
	}
}

void UAcRetailUiDomain::HideTooltip(const UObject& Owner)
{
	if (TooltipOwner.Get() != &Owner)
	{
		return;
	}
	TooltipOwner.Reset();
	if (Host)
	{
		Host->SetTooltip(nullptr, FVector2D::ZeroVector);
	}
}
