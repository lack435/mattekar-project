#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcPlayerDescription.h"
#include "AcCore/AcUiPanel.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Where the retail client keeps its in-game windows' layout and its UI lock (re/wire/ui-layout-state.md): the gameplay
// layout's windows, their options in the player module's gameplay archive, and the local layout files.
namespace AcCore
{
	// The gameplay layout (classic_gameplay) whose root's children are the in-game windows.
	constexpr uint32_t UiGameplayLayoutId = 0x21000005u;
	constexpr uint32_t UiGameplayRootKey = 0x10000495u;
	// The property naming a window's id, which keys its saved options.
	constexpr uint32_t UiWindowIdProperty = 0x1000007Eu;
	// Player option 51: the UI lock (bit 0x01000000 of the secondary options word).
	constexpr uint32_t UiLockPlayerOption = 51u;

	// A window's saved options (the player module's per-window struct); a field absent keeps the layout's default.
	struct FUiWindowOptions
	{
		std::optional<int32_t> X;
		std::optional<int32_t> Y;
		std::optional<int32_t> Width;
		std::optional<int32_t> Height;
		std::optional<uint8_t> Visibility;
		std::optional<float> Opacity;
		std::optional<float> InactiveOpacity;
		std::optional<uint64_t> ChatTextFilter;
		std::optional<std::u16string> ChatTitle;
	};

	// The options a window id has saved; all empty when the archive has none for it.
	AC_CORE_API FUiWindowOptions FindUiWindowOptions(const FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId);
	// Stores a window's position or size as its MoveTo and ResizeTo do: the per-window array and the window's struct are
	// created when absent (the array growing with empty structs up to the window). True when a stored value changed,
	// which is when retail marks the module dirty. False for window id 0.
	AC_CORE_API bool SetUiWindowPosition(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId, int32_t X, int32_t Y);
	AC_CORE_API bool SetUiWindowSize(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId, int32_t Width,
		int32_t Height);
	// Whether a window keeps its visibility (0x1000008A) in the module: the main chat, the four floating chats, the
	// toolbar, the indicators and the power bar. Only these read it at login and write it at logoff.
	AC_CORE_API bool IsUiWindowVisibilityKept(uint32_t WindowId);
	// Whether a window keeps its position and size in the module. Every window but the 3D view (0x10) does: its wrapper
	// (UIElement_SmartBoxWrapper) has no UpdateFromPlayerModule, and its ResizeTo and MoveTo only set the render
	// viewport, so a box some other client stored for it (often at 1920 x 1080) never places it (#7342).
	AC_CORE_API bool IsUiWindowBoxKept(uint32_t WindowId);
	// Stores a window's visibility as its logoff write does (a byte, 1 shown, 0 hidden), creating the array and the
	// struct as SetUiWindowPosition does. True when the stored value changed. False for window id 0.
	AC_CORE_API bool SetUiWindowVisibility(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId, bool bShown);
	// Stores a chat window's text-type filter (0x1000007F) whole, as the Chat options page's flag groups store it through
	// SetChatWindowOption, creating the array and the struct as SetUiWindowPosition does. True when the stored value
	// changed. False for window id 0.
	AC_CORE_API bool SetUiWindowChatTextFilter(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId,
		uint64_t Mask);
	// The floating chat's literal StringInfo title (0x1000008D), 1-98 UTF-16 units, window ids 2-5.
	AC_CORE_API bool SetUiWindowChatTitle(FPlayerDescriptionGameplayOptions& Options, uint32_t WindowId,
		std::u16string_view Title);

	// One flag group of the Chat options page (re/wire/ui-options-chat-config.md): the filter bits its check box covers.
	// bFloatingOnly rows show only for the four floating chats.
	struct FUiChatFilterRow
	{
		const char* Name = nullptr;
		uint64_t Bits = 0;
		bool bFloatingOnly = false;
	};
	// The page's flag groups in its order.
	AC_CORE_API const std::vector<FUiChatFilterRow>& GetUiChatFilterRows();
	// The filter the page's Defaults button writes for a chat window (main 0x08, floating 0x02-0x05); 0 for any other.
	AC_CORE_API uint64_t GetUiChatFilterDefault(uint32_t WindowId);
	// A flag group's check box toggled (BitUtils::SetBitsOnOrOff): its bits set or cleared, every other bit kept.
	AC_CORE_API uint64_t ToggleUiChatFilterRow(uint64_t Mask, uint64_t RowBits, bool bOn);
	// How a flag group's check box shows a mask: ticked when any of its bits is set, with the partial image when only
	// some are (UIOption_CheckboxBitfield64::Refresh).
	enum class EUiChatFilterRowState : uint8_t
	{
		Off,
		Partial,
		On,
	};
	AC_CORE_API EUiChatFilterRowState FindUiChatFilterRowState(uint64_t Mask, uint64_t RowBits);

	// A chat window's two opacities, as ChatInterface keeps them: at rest, and while active.
	struct FUiChatOpacity
	{
		float Resting = 0.5f;
		float Active = 1.0f;
	};
	// ChatInterface::SetDefaultOpacity and SetActiveOpacity: the value set wins, and the other follows it when needed so
	// the resting value stays at or below the active one.
	AC_CORE_API void SetUiChatRestingOpacity(FUiChatOpacity& Opacity, float Resting);
	AC_CORE_API void SetUiChatActiveOpacity(FUiChatOpacity& Opacity, float Active);
	// The global gameplay options 0x10000080 (resting) and 0x10000081 (active): f32 properties at the top level of the
	// archive, not the per-window struct's fields of the same names. Each is absent until the Chat page writes it.
	struct FUiSavedChatOpacity
	{
		std::optional<float> Resting;
		std::optional<float> Active;
	};
	AC_CORE_API FUiSavedChatOpacity FindUiChatOpacity(const FPlayerDescriptionGameplayOptions& Options);
	// Stores both global opacities as the Chat page's sliders do (SetOption). True when a stored value changed.
	AC_CORE_API bool SetUiChatOpacity(FPlayerDescriptionGameplayOptions& Options, float Resting, float Active);
	// A chat window's opacities after its login read: its built-in pair, then each saved value present passed to its
	// setter, resting first and then active.
	AC_CORE_API FUiChatOpacity ApplyUiChatOpacity(const FUiChatOpacity& BuiltIn, const FUiSavedChatOpacity& Saved);
	// Every value the Chat options page writes (the five chat windows' filters and the two global opacities) copied from
	// Source into Options; a value Source lacks is removed from Options, every other option is kept. True when Options
	// changed. The page's unapplied edits are reverted, or left out of a save, with it.
	AC_CORE_API bool CopyUiChatOptions(FPlayerDescriptionGameplayOptions& Options,
		const FPlayerDescriptionGameplayOptions& Source);

	AC_CORE_API bool IsUiLocked(const FPlayerDescriptionOptions& Options);

	// One window of a local layout file: the element id its tag names and its screen box.
	struct FUiLayoutFileEntry
	{
		uint32_t ElementId = 0;
		int32_t X = 0;
		int32_t Y = 0;
		int32_t Width = 0;
		int32_t Height = 0;
	};

	// The 16 gameplay windows a layout file names, in the order SaveScreenLayout writes them: each tag ("SBOX") and its
	// element id.
	struct FUiLayoutFileWindow
	{
		const char* Tag = nullptr;
		uint32_t ElementId = 0;
	};
	AC_CORE_API const std::vector<FUiLayoutFileWindow>& GetUiLayoutFileWindows();

	// LoadScreenLayout's reading: every line that holds a known tag and its four numbers, in file order; other lines are
	// skipped.
	AC_CORE_API std::vector<FUiLayoutFileEntry> ParseUiLayoutFile(std::string_view Text);
	// SaveScreenLayout's writing: one line per window in the table's order, for the windows Entries has.
	AC_CORE_API std::string FormatUiLayoutFile(const std::vector<FUiLayoutFileEntry>& Entries);

	// A gameplay window as the gameplay layout places it for the screen: its element and window ids, its default box in
	// screen pixels and whether it starts shown.
	struct FUiGameplayWindow
	{
		uint32_t ElementId = 0;
		uint32_t WindowId = 0;
		FUiRect Box;
		bool bShown = false;
		FUiWindowLimits Limits{};
	};
	// The gameplay root's windows (every child naming a window id) from its panel built at the screen size.
	AC_CORE_API std::vector<FUiGameplayWindow> FindUiGameplayWindows(const FUiPanel& GameplayRoot);

	// Where a window ends up: its default box, then a loaded layout file's box (resize, then move), or else the saved
	// position and size of a window that keeps them (IsUiWindowBoxKept); for a window that keeps its visibility (IsUiWindowVisibilityKept) the saved visibility shows or
	// hides it either way, and every other window keeps its layout default. The window's own limits still apply when it
	// resizes.
	struct FUiWindowPlacement
	{
		int32_t X = 0;
		int32_t Y = 0;
		int32_t Width = 0;
		int32_t Height = 0;
		bool bShown = false;
	};
	AC_CORE_API FUiWindowPlacement PlaceUiWindow(const FUiGameplayWindow& Window, const FUiWindowOptions& Saved,
		const FUiLayoutFileEntry* LoadedFile);

	// Every gameplay window placed as PlaceUiWindow does, in Windows' order: the saved options when there are any, and
	// a loaded layout file's line for the window when it has one. With bFileReplacesSaved (the automatic layout opened
	// with the PlayerDescription, the player system's +0x240 flag) no window reads its saved position or size, so one the
	// file leaves out keeps its default box; saved visibility still applies.
	AC_CORE_API std::vector<FUiWindowPlacement> PlaceUiGameplayWindows(const std::vector<FUiGameplayWindow>& Windows,
		const FPlayerDescriptionGameplayOptions* Saved, const std::vector<FUiLayoutFileEntry>& LoadedFile,
		bool bFileReplacesSaved = false);
	// A loaded layout file's boxes stored as LoadScreenLayout's ResizeTo and MoveTo store them: each line's size, then
	// its position, under its window's id. True when a stored value changed.
	AC_CORE_API bool StoreUiLayoutFile(FPlayerDescriptionGameplayOptions& Options,
		const std::vector<FUiGameplayWindow>& Windows, const std::vector<FUiLayoutFileEntry>& LoadedFile);
	// SaveScreenLayout's lines: every window's current box (Placements in Windows' order).
	AC_CORE_API std::vector<FUiLayoutFileEntry> CaptureUiLayoutFile(const std::vector<FUiGameplayWindow>& Windows,
		const std::vector<FUiWindowPlacement>& Placements);

	// The automatic layout's name, loaded at login and after a screen size change.
	constexpr std::string_view UiAutoLayoutName = "#auto";
	// A layout file's name inside the preferences directory: the automatic layout's
	// "UI-<world>-<character>-<width>-<height>.txt", "UI-Default.txt" for an empty name, else "<name>.txt".
	AC_CORE_API std::string MakeUiLayoutFileName(std::string_view Name, std::string_view World,
		std::string_view Character, int32_t Width, int32_t Height);
}
