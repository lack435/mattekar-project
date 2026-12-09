#pragma once

#include "AcCore/AcUiLayoutState.h"
#include "AcOriginalViewWindowPlacement.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"

#include <optional>
#include <string>
#include <vector>

/**
 * Retail's UI layout as Original View keeps it (re/wire/ui-layout-state.md): a retail client at Original View's own
 * screen size. Each gameplay window starts at the gameplay layout's box for the screen, then takes the player module's
 * saved options, or the automatic layout file's box when that file is found for the character, world and screen size.
 * @saveui and @loadui save and load layout files in the retail client's preferences folder. Mattekar's HUD layout
 * neither reads nor writes any of it.
 */
class FAcRetailUiLayout final
{
public:
	/** The character's layout state as the session gives it. */
	struct FSource
	{
		uint32 PlayerId = 0;
		/** A PlayerDescription has arrived (for this player); false out of world. */
		bool bHasDescription = false;
		/** The player module's gameplay options archive; null when the description carried none. */
		const AcCore::FPlayerDescriptionGameplayOptions* Saved = nullptr;
		/** Changes with each PlayerDescription, when retail reads the options and the automatic layout file again. */
		uint32 DescriptionRevision = 0;
		/**
		 * The session the description came from: a native session counts its descriptions from the start, so a new
		 * session's description is new even with the same player and revision (a logoff and login).
		 */
		uint32 Session = 0;
		/**
		 * Changes when the module's options change within the session (the window moves this or another client stored):
		 * the options are read again, without the automatic layout file.
		 */
		uint32 OptionsRevision = 0;
		bool bLocked = false;
		/** Player option 19, SideBySideVitals: which of the two vitals windows shows (re/wire/ui-vitals.md). */
		bool bSideBySideVitals = false;
		std::string World;
		std::string Character;
	};

	/**
	 * Places the windows for the screen, from the gameplay layout's boxes for it (Defaults). The automatic layout file in
	 * Directory loads when a PlayerDescription arrives and when the screen size changes. True when a placement changed.
	 */
	bool Update(const FSource& Source, const FIntPoint& Screen, const TArray<FAcOriginalViewWindowPlacement>& Defaults,
		const FString& Directory, bool bDefaultsChanged = false);
	/** @saveui: every window's current box to the named file (the automatic one for "#auto", UI-Default for ""). */
	bool SaveFile(const FString& Name, const FString& Directory) const;
	/** @loadui: the named file's boxes, stored in the options as the windows' own ResizeTo and MoveTo store them. */
	bool LoadFile(const FString& Name, const FString& Directory);
	/**
	 * A window moved by its own control (its drag bar): its MoveTo puts it at X, Y over whatever placed it, and stores
	 * the position in the options. The window's id (what the module keys it by), or 0 when ElementId is not placed.
	 */
	uint32 MoveWindow(uint32 ElementId, int32 X, int32 Y);
	/**
	 * A window resized by its own control (a resize bar): its ResizeTo and then its MoveTo put it at Box over whatever
	 * placed it, and store the size and the position in the options. The window's id, or 0 when ElementId is not placed.
	 */
	uint32 ResizeWindow(uint32 ElementId, const FIntRect& Box);

	/** The main chat size box changes its live geometry without editing the player module. */
	bool ToggleMainChatSizeBox(const FAcRetailWindowLimits& Limits);
	bool IsMainChatExpanded() const { return MainChatRestoreBox.IsSet(); }
	void ClearMainChatSizeBox();
	FIntRect GetDisplayedBox(const FAcOriginalViewWindowPlacement& Placement) const;
	/** The shown SmartBox frame, fitted to the screen like any window so every resize bar can be reached. */
	const FIntRect& GetSmartBoxFrameBox() const { return SmartBoxFrameBox; }
	/** The SmartBox placement before screen fitting, as read by Decal layout tools. */
	const FIntRect& GetSmartBoxLayoutBox() const { return SmartBoxLayoutBox; }

	const TArray<FAcOriginalViewWindowPlacement>& GetPlacements() const { return Placements; }
	/** Loaded windows' effective boxes, awaiting admission to the session that owns the player module. */
	TArray<FAcOriginalViewWindowPlacement> GetPendingFilePlacements() const;
	void ClearPendingFilePlacements() { PendingFileWindows.Reset(); }
	/** Changes whenever a placement does. */
	uint32 GetRevision() const { return Revision; }
	/** How many PlayerDescriptions' options were read: retail's windows read their saved visibility with each. */
	uint32 GetDescriptionLoads() const { return DescriptionLoads; }
	/** The session whose description the options were last read from (FSource::Session). */
	uint32 GetSession() const { return Session; }
	/**
	 * The global chat opacities (0x10000080, 0x10000081) as the last PlayerDescription's options held them: the chat
	 * windows read them once at login (PlayerModule::InqOption), so a change within the session shows at the next one.
	 */
	const AcCore::FUiSavedChatOpacity& GetChatOpacity() const { return ChatOpacity; }
	bool IsLocked() const { return bLocked; }
	bool IsSideBySideVitals() const { return bSideBySideVitals; }

private:
	FString MakeFilePath(const FString& Name, const FString& Directory) const;
	bool ReadFile(const FString& Path, std::vector<AcCore::FUiLayoutFileEntry>& OutEntries) const;
	bool Place();
	void RememberFileWindows(const std::vector<AcCore::FUiLayoutFileEntry>& Entries);

	uint32 PlayerId = 0;
	uint32 Session = 0;
	uint32 DescriptionRevision = 0;
	uint32 OptionsRevision = 0;
	bool bHasOptions = false;
	/** The automatic layout opened: no window reads its saved position or size. */
	bool bAutoFileOpened = false;
	/** The screen size changed since the PlayerDescription: no window reads its saved position or size until the next. */
	bool bScreenRelaid = false;
	bool bLocked = false;
	bool bSideBySideVitals = false;
	std::string World;
	std::string Character;
	FIntPoint Screen{0, 0};
	std::vector<AcCore::FUiGameplayWindow> Windows;
	AcCore::FPlayerDescriptionGameplayOptions Options;
	AcCore::FUiSavedChatOpacity ChatOpacity;
	std::vector<AcCore::FUiLayoutFileEntry> LoadedFile;
	TArray<FAcOriginalViewWindowPlacement> Placements;
	/** Each window's box as placed, before it is fitted to the screen (a screen change keeps the floating chats' boxes). */
	std::vector<AcCore::FUiLayoutFileEntry> UnfittedBoxes;
	FIntRect SmartBoxFrameBox{0, 0, 0, 0};
	FIntRect SmartBoxLayoutBox{0, 0, 0, 0};
	TOptional<FIntRect> MainChatDisplayBox;
	TOptional<FIntRect> MainChatRestoreBox;
	TArray<uint32> PendingFileWindows;
	uint32 Revision = 0;
	uint32 DescriptionLoads = 0;
};

/** What a line typed into the hosted chat asks of retail's UI (re/wire/ui-layout-state.md, "Local layout files"). */
enum class EAcRetailUiCommand : uint8
{
	/** Not one of retail's local UI commands: the line goes on to the session. */
	None,
	/** @saveui [name], @saveautoui (the file "#auto"). */
	SaveLayout,
	/** @loadui [name], @loadautoui. */
	LoadLayout,
	/** @lockui: the UI lock the other way. */
	ToggleLock,
	/** One of them with arguments it does not take: nothing is done, and retail's Usage line shows. */
	Refused,
};

struct FAcRetailUiCommand
{
	EAcRetailUiCommand Kind = EAcRetailUiCommand::None;
	/** The layout file's name (SaveLayout, LoadLayout). */
	FString FileName;
	/** Retail's own line for a refused command (its type 0x1A). */
	FString Usage;
};

/** Reads Text ("@" or "/" ahead of the verb, any case) as retail's local UI commands take their arguments. */
FAcRetailUiCommand AcParseRetailUiCommand(const FString& Text);
