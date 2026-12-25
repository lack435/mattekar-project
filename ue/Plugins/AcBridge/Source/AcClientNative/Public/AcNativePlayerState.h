#pragma once

#include "AcCore/AcPlayerStateActions.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

#include <optional>
#include <string>

struct FAcNativePlayerState
{
	uint32 PlayerId = 0;
	uint64 OptionBits = 0;
	uint32 OptionRevision = 0;
	uint32 SpellbookFilters = 0;
	TArray<AcCore::FPlayerDescriptionShortcut> Shortcuts;
	TMap<uint32, int32> DesiredComponents;
	/** Retail's UI layout state (re/wire/ui-layout-state.md): the windows' saved options, the UI lock, the world. */
	uint32 DescriptionRevision = 0;
	std::optional<AcCore::FPlayerDescriptionGameplayOptions> GameplayOptions;
	bool bUiLocked = false;
	std::string WorldName;
};

struct FAcNativeComponentDefinition
{
	uint32 Id = 0;
	FString Name;
};

enum class EAcNativeOptionPreview : uint8
{
	None,
	Update,
	Apply,
	Reset,
};

/** Whose previews an Apply or Reset (EAcNativeOptionPreview) ends: the Character page's player options, or the Chat page's. */
enum class EAcNativeOptionPage : uint8
{
	Character,
	Chat,
};

struct FAcNativeOptionEdits
{
	TArray<AcCore::FPlayerOptionChange> Options;
	bool bSave = false;
	EAcNativeOptionPreview Preview = EAcNativeOptionPreview::None;
	EAcNativeOptionPage Page = EAcNativeOptionPage::Character;
};

/** The Radar's immediate UI lock toggle, resolved against the worker's current option 51. */
struct FAcNativeToggleUiLock
{
};

struct FAcNativeShortcutEdit
{
	uint32 ObjectId = 0;
	int32 Slot = -1;
	int32 SourceSlot = -1;
};

struct FAcNativeCreateItemShortcut
{
	uint32 ObjectId = 0;
	// The side pack Original View's inventory has open, for a world item the shortcut picks up first.
	uint32 OpenPackId = 0;
};

struct FAcNativeFavoriteEdit
{
	uint32 SpellId = 0;
	int32 Bar = -1;
	int32 Position = -1;
	int32 SourceBar = -1;
	bool bForce = false;
	/** The favorite SpellId takes the place of (AcCore's ReplaceSpellFavorite); Position and the rest are not read then. */
	uint32 ReplacedId = 0;
};

struct FAcNativeFilterEdit
{
	uint32 EnabledBits = 0;
};

struct FAcNativeForgetSpell
{
	uint32 SpellId = 0;
};

struct FAcNativeRefreshComponent
{
	uint32 WeenieClass = 0;
};

/**
 * #5387: a retail gameplay window moved, or resized and moved, by its own control on Original View's retail UI host. The
 * size (when Width and Height are positive) and then the position are stored in the player module's options as the
 * window's ResizeTo and MoveTo store them (re/wire/ui-layout-state.md); the options go to the server with the module's
 * next 0x01A1 save (480 s after the first change, or at logoff).
 */
struct FAcNativeWindowMove
{
	uint32 WindowId = 0;
	int32 X = 0;
	int32 Y = 0;
	int32 Width = 0;
	int32 Height = 0;
};

/** A local layout file's effective window boxes, merged into the worker's current module in one edit. */
struct FAcNativeWindowLayout
{
	TArray<FAcNativeWindowMove> Windows;
};

/**
 * #5387: whether each retail gameplay window that keeps its visibility shows on Original View's retail UI host now, by
 * window id bit (1 << window id): the windows KnownMask names, shown or not by ShownMask. The session keeps the latest
 * and changes nothing else; its logoff stores each known window's visibility in the player module (0x1000008A) before
 * the logoff save, as retail's windows write theirs then (re/wire/ui-layout-state.md).
 */
struct FAcNativeWindowVisibility
{
	uint32 KnownMask = 0;
	uint32 ShownMask = 0;
};

/**
 * #5954: the retail Chat options page changed a chat window's text-type filter (0x1000007F; main chat 0x08, floating
 * chats 0x02-0x05). The whole mask is stored in the player module at once, as the page's SetChatWindowOption does
 * (re/wire/ui-options-chat-config.md), as a preview: a save sends the page's values from before its first edit until
 * the page's Apply (FAcNativeOptionEdits, Page Chat) commits them; its Reset, or the logoff, restores them.
 */
struct FAcNativeChatFilterEdit
{
	uint32 WindowId = 0;
	uint64 Mask = 0;
};

struct FAcNativeChatTitleEdit
{
	uint32 WindowId = 0;
	FString Title;
};

/**
 * #5954: the retail Chat options page's opacity sliders: the global gameplay options 0x10000080 (resting) and
 * 0x10000081 (active), stored together at once as the page's SetOption does, previewed as FAcNativeChatFilterEdit is.
 * The page keeps resting at or below active (AcCore::SetUiChatRestingOpacity); the chat windows read them at the next
 * login.
 */
struct FAcNativeChatOpacityEdit
{
	float Resting = 0.5f;
	float Active = 1.0f;
};

// UI intent. The worker resolves it against the current player before encoding.
struct FAcNativePlayerStateCommand
{
	std::variant<FAcNativeOptionEdits, FAcNativeShortcutEdit, FAcNativeCreateItemShortcut, AcCore::FRemoveItemShortcut,
		FAcNativeFavoriteEdit, AcCore::FRemoveSpellFavorite, FAcNativeFilterEdit,
		AcCore::FSetDesiredComponent, FAcNativeForgetSpell, FAcNativeWindowMove, FAcNativeRefreshComponent,
		FAcNativeWindowVisibility, FAcNativeChatFilterEdit, FAcNativeChatOpacityEdit, FAcNativeChatTitleEdit,
		FAcNativeWindowLayout, FAcNativeToggleUiLock> Edit;
};
