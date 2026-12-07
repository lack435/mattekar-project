#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

struct FAcInputBindingSet;

/**
 * #3700: importing the player's retail Asheron's Call keymap (an acclient.keymap) into Mattekar's bindings. The format
 * and where the files live are in re/offsets/retail-keymap.md. Read only: the player's files are never written. The
 * parse and the import are pure, so the tests run them on keymap text of their own.
 */
namespace AcRetailKeymap
{
	/** One chord a keymap binds to an action, as written. */
	struct FBinding
	{
		FString Section;
		FString Action;
		/** The device's type name from the Devices list (Keyboard, Mouse, Virtual, Joystick), not its index. */
		FString Device;
		/** A DirectInput control name (DIK_A, DIMOFS_BUTTON2). */
		FString Control;
		/** The metakey mask: bit N-1 is metakey N held. */
		uint32 Mask = 0;
		/** Bound to a direction of an axis (AxisPositive / AxisNegative). */
		bool bAxis = false;
		/** Analog or MouseDblClick; empty for a plain press. */
		FString Flag;
	};

	/** A metakey: one of the controls whose being held sets bit Index-1 of a binding's mask. */
	struct FMetaKey
	{
		int32 Index = 0;
		FString Device;
		FString Control;
	};

	struct FKeymap
	{
		TArray<FMetaKey> MetaKeys;
		TArray<FBinding> Bindings;
	};

	/** Parse a keymap's text. False, with a reason, for anything that is not one (and Out is then empty). */
	bool Parse(const FString& Text, FKeymap& Out, FString& OutError);

	/** Why a keymap binding was not imported; each is counted in the summary. */
	enum class ESkipReason : uint8
	{
		/** Retail has the action and Mattekar has no such action (Help, floating chat windows, Decal's manager). */
		NoMattekarAction,
		/** An action this importer does not know. */
		UnknownAction,
		/** A joystick or other device; Mattekar's keyboard and mouse bindings only. */
		OtherDevice,
		/** Held with a mouse button as a modifier, which a Mattekar chord cannot hold. */
		MouseModifier,
		/** A double click, an axis or an analog binding; Mattekar's pointer gestures are fixed. */
		PointerGesture,
		/** A control name this importer does not know. */
		UnknownControl,
		/** A third or later key for one action: Mattekar keeps two. */
		ExtraKey,
		/** A key Mattekar keeps for itself (Escape) or that the action cannot take (Mouse Look needs a mouse button). */
		NotAllowed,
		/** The keymap gave the key to two actions Mattekar cannot both run on it; the first keeps it. */
		Conflict,
	};

	struct FSkipped
	{
		ESkipReason Reason = ESkipReason::UnknownAction;
		/** What was skipped, for the log ("UICommands/ToggleHelp F1"). */
		FString Detail;
	};

	struct FImportResult
	{
		/** Keys the import bound. */
		int32 Imported = 0;
		TArray<FSkipped> Skipped;
	};

	/**
	 * Mattekar's bindings from a keymap, as retail merges a player's file over its factory map: the Classic preset (the
	 * factory map), every action the keymap binds then on the keymap's keys instead (its first two for each), and the
	 * keys it marks DoNothing freed. The keyboard and mouse only; the gamepad keeps its bindings.
	 */
	void Import(const FKeymap& Keymap, FAcInputBindingSet& OutBindings, FImportResult& OutResult);

	/** "Imported 96 keys from acclient.keymap. Skipped 14: 9 with no Mattekar action, 3 extra keys, 2 joystick." */
	FText DescribeResult(const FImportResult& Result, const FString& FileName);

	/** A keymap file the player has, in the retail client's keymap folder. */
	struct FKeymapFile
	{
		FString Path;
		/** The file's name, as the player knows it (acclient.keymap). */
		FString Name;
		/** The one the retail client uses (UserPreferences.ini [Input] KeymapFile). */
		bool bActive = false;
	};

	/**
	 * The retail client's keymap folder: Documents\Asheron's Call (Documents as Windows resolves it, OneDrive too), or
	 * the ac.Keybinds.KeymapDirectory cvar's folder when it is set.
	 */
	FString KeymapDirectory();
	/** The *.keymap files in Directory, the active one first, then by name. */
	TArray<FKeymapFile> FindKeymapsIn(const FString& Directory);
	/** FindKeymapsIn(KeymapDirectory()). */
	TArray<FKeymapFile> FindKeymaps();

	/** Read and parse the keymap at Path. False, with a reason the player can read, when it cannot be imported. */
	bool LoadFile(const FString& Path, FKeymap& Out, FString& OutError);
}
