#include "AcRetailKeymap.h"

#include "AcInputActionCatalog.h"
#include "AcBridgeLog.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "InputCoreTypes.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

static TAutoConsoleVariable<FString> CVarKeymapDirectory(
	TEXT("ac.Keybinds.KeymapDirectory"), TEXT(""),
	TEXT("#3700: the folder the keymap import looks in, instead of Documents\\Asheron's Call (tests, live checks)."),
	ECVF_Default);

namespace
{
	/** A parsed keymap node: a word, or a bracketed list of nodes. */
	struct FKeymapNode
	{
		FString Word;
		TArray<FKeymapNode> Children;
		bool bList = false;
	};
}

/** The keymap's tokens: brackets, quoted strings (kept with their quotes) and words; '#' comments to the line's end. */
static bool Tokenize(const FString& Text, TArray<FString>& OutTokens, FString& OutError)
{
	int32 Index = 0;
	const int32 Length = Text.Len();
	while (Index < Length)
	{
		const TCHAR Char = Text[Index];
		if (FChar::IsWhitespace(Char))
		{
			++Index;
		}
		else if (Char == TEXT('#'))
		{
			while (Index < Length && Text[Index] != TEXT('\n'))
			{
				++Index;
			}
		}
		else if (Char == TEXT('[') || Char == TEXT(']'))
		{
			OutTokens.Add(FString(1, &Text[Index]));
			++Index;
		}
		else if (Char == TEXT('"'))
		{
			const int32 Start = Index++;
			while (Index < Length && Text[Index] != TEXT('"'))
			{
				++Index;
			}
			if (Index >= Length)
			{
				OutError = TEXT("a quoted name never ends");
				return false;
			}
			++Index;
			OutTokens.Add(Text.Mid(Start, Index - Start));
		}
		else
		{
			const int32 Start = Index;
			while (Index < Length && !FChar::IsWhitespace(Text[Index]) && Text[Index] != TEXT('[') &&
				Text[Index] != TEXT(']') && Text[Index] != TEXT('#'))
			{
				++Index;
			}
			OutTokens.Add(Text.Mid(Start, Index - Start));
		}
	}
	return true;
}

/** A keymap nests four lists deep (Bindings, a section, a binding, its control); deeper text is not one. */
static constexpr int32 MaxKeymapNesting = 8;

/** The nodes from Tokens[InOutIndex] to the closing bracket of the list they are in (or the end at the top). */
static bool ParseNodes(const TArray<FString>& Tokens, int32& InOutIndex, int32 Depth, TArray<FKeymapNode>& OutNodes,
	FString& OutError)
{
	const bool bInList = Depth > 0;
	if (Depth > MaxKeymapNesting)
	{
		OutError = TEXT("its brackets nest deeper than a keymap's");
		return false;
	}
	while (InOutIndex < Tokens.Num())
	{
		const FString& Token = Tokens[InOutIndex++];
		if (Token == TEXT("]"))
		{
			if (!bInList)
			{
				OutError = TEXT("a closing bracket has no opening one");
				return false;
			}
			return true;
		}
		FKeymapNode& Node = OutNodes.AddDefaulted_GetRef();
		if (Token == TEXT("["))
		{
			Node.bList = true;
			if (!ParseNodes(Tokens, InOutIndex, Depth + 1, Node.Children, OutError))
			{
				return false;
			}
		}
		else
		{
			Node.Word = Token;
		}
	}
	if (bInList)
	{
		OutError = TEXT("a bracket is never closed");
		return false;
	}
	return true;
}

/** Pairs of a word and the list after it (Devices [ Keyboard [ .. ] ... ]); false when the list is not that shape. */
static bool ForEachPair(const TArray<FKeymapNode>& Nodes, TFunctionRef<bool(const FString&, const FKeymapNode&)> Visit)
{
	if (Nodes.Num() % 2 != 0)
	{
		return false;
	}
	for (int32 Index = 0; Index < Nodes.Num(); Index += 2)
	{
		if (Nodes[Index].bList || !Nodes[Index + 1].bList || !Visit(Nodes[Index].Word, Nodes[Index + 1]))
		{
			return false;
		}
	}
	return true;
}

static bool ParseHex(const FString& Word, uint32& OutValue)
{
	if (!Word.StartsWith(TEXT("0x")) || Word.Len() < 3 || Word.Len() > 10)
	{
		return false;
	}
	uint32 Value = 0;
	for (int32 Index = 2; Index < Word.Len(); ++Index)
	{
		const TCHAR Char = Word[Index];
		if (!FChar::IsHexDigit(Char))
		{
			return false;
		}
		Value = Value * 16 + static_cast<uint32>(FParse::HexDigit(Char));
	}
	OutValue = Value;
	return true;
}

static bool ParseDeviceIndex(const FString& Word, const TArray<FString>& Devices, FString& OutDevice)
{
	if (Word.IsEmpty() || !Word.IsNumeric())
	{
		return false;
	}
	const int32 Index = FCString::Atoi(*Word);
	if (!Devices.IsValidIndex(Index))
	{
		return false;
	}
	OutDevice = Devices[Index];
	return true;
}

namespace AcRetailKeymap
{
	bool Parse(const FString& Text, FKeymap& Out, FString& OutError)
	{
		Out = FKeymap();
		TArray<FString> Tokens;
		TArray<FKeymapNode> Top;
		int32 Index = 0;
		if (!Tokenize(Text, Tokens, OutError) || !ParseNodes(Tokens, Index, 0, Top, OutError))
		{
			return false;
		}
		// Retail's reader takes exactly four top nodes: the name with its GUID, Devices, MetaKeys and Bindings.
		if (Top.Num() != 8 || !Top[0].Word.StartsWith(TEXT("\"")) || !Top[1].bList || Top[2].Word != TEXT("Devices") ||
			Top[4].Word != TEXT("MetaKeys") || Top[6].Word != TEXT("Bindings") || !Top[3].bList || !Top[5].bList ||
			!Top[7].bList)
		{
			OutError = TEXT("it is not an Asheron's Call keymap (a name, Devices, MetaKeys and Bindings)");
			return false;
		}
		// A binding names its device by its place in this list, which differs by machine (one entry per joystick).
		TArray<FString> Devices;
		if (!ForEachPair(Top[3].Children, [&Devices](const FString& Type, const FKeymapNode&)
			{
				Devices.Add(Type);
				return true;
			}))
		{
			OutError = TEXT("its Devices list is malformed");
			return false;
		}
		FKeymap Result;
		if (!ForEachPair(Top[5].Children, [&Result, &Devices](const FString& Number, const FKeymapNode& Control)
			{
				// N [ <device> <control> ]: holding that control sets mask bit N-1.
				FMetaKey MetaKey;
				MetaKey.Index = FCString::Atoi(*Number);
				if (!Number.IsNumeric() || MetaKey.Index < 1 || MetaKey.Index > 32 || Control.Children.Num() != 2 ||
					!ParseDeviceIndex(Control.Children[0].Word, Devices, MetaKey.Device) || Control.Children[1].bList)
				{
					return false;
				}
				MetaKey.Control = Control.Children[1].Word;
				Result.MetaKeys.Add(MetaKey);
				return true;
			}))
		{
			OutError = TEXT("its MetaKeys list is malformed");
			return false;
		}
		const bool bBindingsParsed = ForEachPair(Top[7].Children, [&Result, &Devices](const FString& Section,
			const FKeymapNode& Entries)
			{
				return ForEachPair(Entries.Children, [&Result, &Devices, &Section](const FString& Action,
					const FKeymapNode& Spec)
					{
						// [ "" [ <device> <control> [AxisPositive|AxisNegative] ] [<mask>] [Analog|MouseDblClick] ]
						// Anything else in a binding (a second mask, a flag before the mask, an unknown word) is not a
						// keymap's, and the whole file is refused rather than imported in part.
						const TArray<FKeymapNode>& Parts = Spec.Children;
						if (Parts.Num() < 2 || Parts.Num() > 4 || Parts[0].bList || Parts[0].Word != TEXT("\"\"") ||
							!Parts[1].bList || Parts[1].Children.Num() < 2 || Parts[1].Children.Num() > 3)
						{
							return false;
						}
						FBinding Binding;
						Binding.Section = Section;
						Binding.Action = Action;
						const TArray<FKeymapNode>& Control = Parts[1].Children;
						if (!ParseDeviceIndex(Control[0].Word, Devices, Binding.Device) || Control[1].bList)
						{
							return false;
						}
						Binding.Control = Control[1].Word;
						Binding.bAxis = Control.Num() == 3;
						if (Binding.bAxis && (Control[2].bList || (Control[2].Word != TEXT("AxisPositive") &&
							Control[2].Word != TEXT("AxisNegative"))))
						{
							return false;
						}
						// Then an optional mask, then an optional flag, in that order.
						int32 Part = 2;
						if (Part < Parts.Num() && !Parts[Part].bList && ParseHex(Parts[Part].Word, Binding.Mask))
						{
							++Part;
						}
						if (Part < Parts.Num() && !Parts[Part].bList &&
							(Parts[Part].Word == TEXT("Analog") || Parts[Part].Word == TEXT("MouseDblClick")))
						{
							Binding.Flag = Parts[Part].Word;
							++Part;
						}
						if (Part != Parts.Num())
						{
							return false;
						}
						Result.Bindings.Add(MoveTemp(Binding));
						return true;
					});
			});
		if (!bBindingsParsed)
		{
			OutError = TEXT("its Bindings list is malformed");
			return false;
		}
		Out = MoveTemp(Result);
		return true;
	}
}

/** DirectInput's key names (dinput.h, and the client's aliases: DIK_UPARROW beside DIK_UP) as keys. */
static const TMap<FString, FKey>& KeyboardControls()
{
	static const TMap<FString, FKey> Controls = []
	{
		TMap<FString, FKey> Result;
		const FKey Letters[] = {EKeys::A, EKeys::B, EKeys::C, EKeys::D, EKeys::E, EKeys::F, EKeys::G, EKeys::H,
			EKeys::I, EKeys::J, EKeys::K, EKeys::L, EKeys::M, EKeys::N, EKeys::O, EKeys::P, EKeys::Q, EKeys::R,
			EKeys::S, EKeys::T, EKeys::U, EKeys::V, EKeys::W, EKeys::X, EKeys::Y, EKeys::Z};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Letters); ++Index)
		{
			Result.Add(FString::Printf(TEXT("DIK_%c"), TEXT('A') + Index), Letters[Index]);
		}
		const FKey Digits[] = {EKeys::Zero, EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five,
			EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine};
		const FKey NumPad[] = {EKeys::NumPadZero, EKeys::NumPadOne, EKeys::NumPadTwo, EKeys::NumPadThree,
			EKeys::NumPadFour, EKeys::NumPadFive, EKeys::NumPadSix, EKeys::NumPadSeven, EKeys::NumPadEight,
			EKeys::NumPadNine};
		for (int32 Index = 0; Index < 10; ++Index)
		{
			Result.Add(FString::Printf(TEXT("DIK_%d"), Index), Digits[Index]);
			Result.Add(FString::Printf(TEXT("DIK_NUMPAD%d"), Index), NumPad[Index]);
		}
		const FKey Functions[] = {EKeys::F1, EKeys::F2, EKeys::F3, EKeys::F4, EKeys::F5, EKeys::F6, EKeys::F7,
			EKeys::F8, EKeys::F9, EKeys::F10, EKeys::F11, EKeys::F12};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Functions); ++Index)
		{
			Result.Add(FString::Printf(TEXT("DIK_F%d"), Index + 1), Functions[Index]);
		}
		const TPair<const TCHAR*, FKey> Named[] = {
			{TEXT("DIK_ESCAPE"), EKeys::Escape}, {TEXT("DIK_MINUS"), EKeys::Hyphen}, {TEXT("DIK_EQUALS"), EKeys::Equals},
			{TEXT("DIK_BACK"), EKeys::BackSpace}, {TEXT("DIK_BACKSPACE"), EKeys::BackSpace}, {TEXT("DIK_TAB"), EKeys::Tab},
			{TEXT("DIK_LBRACKET"), EKeys::LeftBracket}, {TEXT("DIK_RBRACKET"), EKeys::RightBracket},
			{TEXT("DIK_RETURN"), EKeys::Enter}, {TEXT("DIK_NUMPADENTER"), AcInputKeys::NumPadEnter},
			{TEXT("DIK_LCONTROL"), EKeys::LeftControl},
			{TEXT("DIK_RCONTROL"), EKeys::RightControl}, {TEXT("DIK_SEMICOLON"), EKeys::Semicolon},
			{TEXT("DIK_APOSTROPHE"), EKeys::Apostrophe}, {TEXT("DIK_GRAVE"), EKeys::Tilde},
			{TEXT("DIK_LSHIFT"), EKeys::LeftShift}, {TEXT("DIK_RSHIFT"), EKeys::RightShift},
			{TEXT("DIK_BACKSLASH"), EKeys::Backslash}, {TEXT("DIK_COMMA"), EKeys::Comma}, {TEXT("DIK_PERIOD"), EKeys::Period},
			{TEXT("DIK_SLASH"), EKeys::Slash}, {TEXT("DIK_MULTIPLY"), EKeys::Multiply},
			{TEXT("DIK_NUMPADSTAR"), EKeys::Multiply}, {TEXT("DIK_LMENU"), EKeys::LeftAlt}, {TEXT("DIK_LALT"), EKeys::LeftAlt},
			{TEXT("DIK_RMENU"), EKeys::RightAlt}, {TEXT("DIK_RALT"), EKeys::RightAlt}, {TEXT("DIK_SPACE"), EKeys::SpaceBar},
			{TEXT("DIK_CAPITAL"), EKeys::CapsLock}, {TEXT("DIK_CAPSLOCK"), EKeys::CapsLock},
			{TEXT("DIK_NUMLOCK"), EKeys::NumLock}, {TEXT("DIK_SCROLL"), EKeys::ScrollLock},
			{TEXT("DIK_SUBTRACT"), EKeys::Subtract}, {TEXT("DIK_NUMPADMINUS"), EKeys::Subtract},
			{TEXT("DIK_ADD"), EKeys::Add}, {TEXT("DIK_NUMPADPLUS"), EKeys::Add}, {TEXT("DIK_DECIMAL"), EKeys::Decimal},
			{TEXT("DIK_NUMPADPERIOD"), EKeys::Decimal}, {TEXT("DIK_DIVIDE"), EKeys::Divide},
			{TEXT("DIK_NUMPADSLASH"), EKeys::Divide}, {TEXT("DIK_PAUSE"), EKeys::Pause}, {TEXT("DIK_HOME"), EKeys::Home},
			{TEXT("DIK_END"), EKeys::End}, {TEXT("DIK_UP"), EKeys::Up}, {TEXT("DIK_UPARROW"), EKeys::Up},
			{TEXT("DIK_DOWN"), EKeys::Down}, {TEXT("DIK_DOWNARROW"), EKeys::Down}, {TEXT("DIK_LEFT"), EKeys::Left},
			{TEXT("DIK_LEFTARROW"), EKeys::Left}, {TEXT("DIK_RIGHT"), EKeys::Right}, {TEXT("DIK_RIGHTARROW"), EKeys::Right},
			{TEXT("DIK_PRIOR"), EKeys::PageUp}, {TEXT("DIK_PGUP"), EKeys::PageUp}, {TEXT("DIK_NEXT"), EKeys::PageDown},
			{TEXT("DIK_PGDN"), EKeys::PageDown}, {TEXT("DIK_INSERT"), EKeys::Insert}, {TEXT("DIK_DELETE"), EKeys::Delete},
		};
		for (const TPair<const TCHAR*, FKey>& Pair : Named)
		{
			Result.Add(Pair.Key, Pair.Value);
		}
		return Result;
	}();
	return Controls;
}

static FKey MouseControl(const FString& Control)
{
	static const TPair<const TCHAR*, FKey> Buttons[] = {
		{TEXT("DIMOFS_BUTTON0"), EKeys::LeftMouseButton}, {TEXT("DIMOFS_BUTTON1"), EKeys::RightMouseButton},
		{TEXT("DIMOFS_BUTTON2"), EKeys::MiddleMouseButton}, {TEXT("DIMOFS_BUTTON3"), EKeys::ThumbMouseButton},
		{TEXT("DIMOFS_BUTTON4"), EKeys::ThumbMouseButton2},
	};
	for (const TPair<const TCHAR*, FKey>& Button : Buttons)
	{
		if (Control == Button.Key)
		{
			return Button.Value;
		}
	}
	return FKey();
}

/**
 * Retail's keymap actions (re/offsets/retail-keymap.md "Factory bindings") by section, as catalog actions. A section
 * picks the combat mode: MeleeCombat's and MissileCombat's attack keys are both combat.attack_*, run in melee and
 * missile mode.
 */
static const TMap<FString, FName>& RetailActions()
{
	static const TMap<FString, FName> Actions = []
	{
		TMap<FString, FName> Result;
		const TPair<const TCHAR*, const TCHAR*> Pairs[] = {
			{TEXT("MovementCommands/MovementJump"), TEXT("move.jump")},
			{TEXT("MovementCommands/MovementForward"), TEXT("move.forward")},
			{TEXT("MovementCommands/MovementBackup"), TEXT("move.backward")},
			{TEXT("MovementCommands/MovementTurnLeft"), TEXT("move.turn_left")},
			{TEXT("MovementCommands/MovementTurnRight"), TEXT("move.turn_right")},
			{TEXT("MovementCommands/MovementStrafeLeft"), TEXT("move.strafe_left")},
			{TEXT("MovementCommands/MovementStrafeRight"), TEXT("move.strafe_right")},
			{TEXT("MovementCommands/MovementWalkMode"), TEXT("move.run")},
			{TEXT("MovementCommands/MovementRunLock"), TEXT("move.autorun")},
			{TEXT("MovementCommands/MovementStop"), TEXT("move.stop")},
			{TEXT("MovementCommands/Ready"), TEXT("posture.ready")},
			{TEXT("MovementCommands/Sitting"), TEXT("combat.sit")},
			{TEXT("MovementCommands/Crouch"), TEXT("posture.crouch")},
			{TEXT("MovementCommands/Sleeping"), TEXT("posture.sleep")},
			{TEXT("ItemSelectionCommands/SelectionPickUp"), TEXT("selected.pick_up")},
			{TEXT("ItemSelectionCommands/SelectionSplitStack"), TEXT("selected.split_stack")},
			{TEXT("QuickslotCommands/CreateShortcut"), TEXT("item_shortcut.create")},
			{TEXT("ItemSelectionCommands/SelectionPreviousSelection"), TEXT("select.previous_selection")},
			{TEXT("ItemSelectionCommands/SelectionClosestCompassItem"), TEXT("select.closest_compass")},
			{TEXT("ItemSelectionCommands/SelectionPreviousCompassItem"), TEXT("select.previous_compass")},
			{TEXT("ItemSelectionCommands/SelectionNextCompassItem"), TEXT("select.next_compass")},
			{TEXT("ItemSelectionCommands/SelectionClosestItem"), TEXT("select.closest_item")},
			{TEXT("ItemSelectionCommands/SelectionPreviousItem"), TEXT("select.previous_item")},
			{TEXT("ItemSelectionCommands/SelectionNextItem"), TEXT("select.next_item")},
			{TEXT("ItemSelectionCommands/SelectionClosestMonster"), TEXT("select.closest_monster")},
			{TEXT("ItemSelectionCommands/SelectionPreviousMonster"), TEXT("select.previous_monster")},
			{TEXT("ItemSelectionCommands/SelectionNextMonster"), TEXT("select.next_monster")},
			{TEXT("ItemSelectionCommands/SelectionLastAttacker"), TEXT("select.last_attacker")},
			{TEXT("ItemSelectionCommands/SelectionClosestPlayer"), TEXT("select.closest_player")},
			{TEXT("ItemSelectionCommands/SelectionPreviousPlayer"), TEXT("select.previous_player")},
			{TEXT("ItemSelectionCommands/SelectionNextPlayer"), TEXT("select.next_player")},
			{TEXT("ItemSelectionCommands/SelectionPreviousFellow"), TEXT("select.previous_fellow")},
			{TEXT("ItemSelectionCommands/SelectionNextFellow"), TEXT("select.next_fellow")},
			{TEXT("UICommands/SelectionExamine"), TEXT("selected.examine")},
			{TEXT("UICommands/USE"), TEXT("selected.use")},
			{TEXT("UICommands/CaptureScreenshot"), TEXT("ui.screenshot")},
			{TEXT("UICommands/ToggleAllegiancePanel"), TEXT("ui.allegiance")},
			{TEXT("UICommands/ToggleFellowshipPanel"), TEXT("ui.fellowship")},
			{TEXT("UICommands/ToggleSpellbookPanel"), TEXT("ui.magic")},
			{TEXT("UICommands/ToggleSpellComponentsPanel"), TEXT("ui.spell_components")},
			{TEXT("UICommands/ToggleAttributesPanel"), TEXT("ui.attributes")},
			{TEXT("UICommands/ToggleSkillsPanel"), TEXT("ui.skills")},
			// Retail's world panel has no Mattekar window; its key opens the map, as in the Classic preset (retail's World
			// page while Original View hosts retail's UI).
			{TEXT("UICommands/ToggleWorldPanel"), TEXT("ui.map")},
			{TEXT("UICommands/ToggleOptionsPanel"), TEXT("ui.options")},
			{TEXT("UICommands/ToggleInventoryPanel"), TEXT("ui.inventory")},
			{TEXT("ChatCommands/EnterChatMode"), TEXT("ui.chat_focus")},
			{TEXT("ToggleChatEntry/ToggleChatEntry"), TEXT("ui.chat_entry_toggle")},
			{TEXT("UICommands/ToggleFloatingChatWindow1"), TEXT("ui.floating_chat.1")},
			{TEXT("UICommands/ToggleFloatingChatWindow2"), TEXT("ui.floating_chat.2")},
			{TEXT("UICommands/ToggleFloatingChatWindow3"), TEXT("ui.floating_chat.3")},
			{TEXT("UICommands/ToggleFloatingChatWindow4"), TEXT("ui.floating_chat.4")},
			{TEXT("Combat/CombatToggleCombat"), TEXT("combat.toggle")},
			{TEXT("MeleeCombat/CombatDecreaseAttackPower"), TEXT("combat.power_decrease")},
			{TEXT("MeleeCombat/CombatIncreaseAttackPower"), TEXT("combat.power_increase")},
			{TEXT("MeleeCombat/CombatLowAttack"), TEXT("combat.attack_low")},
			{TEXT("MeleeCombat/CombatMediumAttack"), TEXT("combat.attack_medium")},
			{TEXT("MeleeCombat/CombatHighAttack"), TEXT("combat.attack_high")},
			{TEXT("MissileCombat/CombatDecreaseMissileAccuracy"), TEXT("combat.power_decrease")},
			{TEXT("MissileCombat/CombatIncreaseMissileAccuracy"), TEXT("combat.power_increase")},
			{TEXT("MissileCombat/CombatAimLow"), TEXT("combat.attack_low")},
			{TEXT("MissileCombat/CombatAimMedium"), TEXT("combat.attack_medium")},
			{TEXT("MissileCombat/CombatAimHigh"), TEXT("combat.attack_high")},
			{TEXT("MagicCombat/CombatPrevSpellTab"), TEXT("spell_tab.previous")},
			{TEXT("MagicCombat/CombatNextSpellTab"), TEXT("spell_tab.next")},
			{TEXT("MagicCombat/CombatFirstSpellTab"), TEXT("spell_tab.first")},
			{TEXT("MagicCombat/CombatLastSpellTab"), TEXT("spell_tab.last")},
			{TEXT("MagicCombat/CombatPrevSpell"), TEXT("spell.select_previous")},
			{TEXT("MagicCombat/CombatCastCurrentSpell"), TEXT("spell.cast_selected")},
			{TEXT("MagicCombat/CombatNextSpell"), TEXT("spell.select_next")},
			{TEXT("MagicCombat/CombatFirstSpell"), TEXT("spell.select_first")},
			{TEXT("MagicCombat/CombatLastSpell"), TEXT("spell.select_last")},
			{TEXT("Emotes/PointState"), TEXT("emote.point")},
			{TEXT("Emotes/Laugh"), TEXT("emote.laugh")},
			{TEXT("Emotes/Wave"), TEXT("emote.wave")},
			{TEXT("Emotes/Cheer"), TEXT("emote.cheer")},
			{TEXT("Emotes/Cry"), TEXT("emote.cry")},
			{TEXT("CameraControls/CameraInstantMouseLook"), TEXT("camera.look")},
			{TEXT("CameraControls/CameraRotateLeft"), TEXT("camera.rotate_left")},
			{TEXT("CameraControls/CameraRotateRight"), TEXT("camera.rotate_right")},
			{TEXT("CameraControls/CameraRotateUp"), TEXT("camera.rotate_up")},
			{TEXT("CameraControls/CameraRotateDown"), TEXT("camera.rotate_down")},
			{TEXT("CameraControls/CameraMoveToward"), TEXT("camera.move_toward")},
			{TEXT("CameraControls/CameraMoveAway"), TEXT("camera.move_away")},
			{TEXT("CameraControls/CameraViewDefault"), TEXT("camera.view_default")},
			{TEXT("CameraControls/CameraViewLookDown"), TEXT("camera.look_down")},
			{TEXT("CameraControls/CameraViewFirstPerson"), TEXT("camera.first_person")},
			{TEXT("CameraControls/CameraViewMapMode"), TEXT("camera.map_view")},
			{TEXT("CameraControls/CameraActivateAlternateMode"), TEXT("camera.alternate_mode")},
		};
		for (const TPair<const TCHAR*, const TCHAR*>& Pair : Pairs)
		{
			Result.Add(Pair.Key, FName(Pair.Value));
		}
		for (int32 Slot = 1; Slot <= AcInputActionCatalog::ItemShortcutKeyCount; ++Slot)
		{
			Result.Add(FString::Printf(TEXT("QuickslotCommands/UseQuickSlot_%d"), Slot),
				FName(*FString::Printf(TEXT("item_shortcut.%d"), Slot)));
		}
		for (int32 Slot = 1; Slot <= 9; ++Slot)
		{
			Result.Add(FString::Printf(TEXT("MagicCombat/UseSpellSlot_%d"), Slot),
				FName(*FString::Printf(TEXT("action_bar.%d"), Slot)));
		}
		return Result;
	}();
	return Actions;
}

/**
 * Retail actions with no Mattekar action (docs/settings-catalog.md "Retail actions not ported"). CameraAlternateControls
 * is the map the held camera.alternate_mode turns on; its arrow keys are fixed there, not imported.
 */
static bool IsUnportedAction(const FString& Section, const FString& Action)
{
	static const TSet<FString> Unported = {
		TEXT("UICommands/ToggleHelp"),
		TEXT("UICommands/TogglePluginManager"),
	};
	return Unported.Contains(Section + TEXT("/") + Action) || Section == TEXT("CameraAlternateControls");
}

/**
 * Bindings Mattekar's own UI and pointer own, not keymap actions: text editing, dialogs, window keys, the mouse
 * pointer and its clicks, and the keys Mattekar reserves (Escape, Shift+Escape). They are neither imported nor
 * reported.
 */
static bool IsMattekarOwned(const FString& Section, const FString& Action)
{
	static const TSet<FString> Sections = {TEXT("EditControls"), TEXT("CopyAndPasteControls"), TEXT("DialogBoxes"),
		TEXT("SystemKeys"), TEXT("MouseCommands"), TEXT("TargetedUsage"), TEXT("ScrollableControls")};
	return Sections.Contains(Section) ||
		(Section == TEXT("UICommands") && (Action == TEXT("EscapeKey") || Action == TEXT("LOGOUT")));
}

/** A binding's chord: its key and the modifiers its mask holds (through the keymap's metakeys). */
static bool ToChord(const AcRetailKeymap::FKeymap& Keymap, const AcRetailKeymap::FBinding& Binding,
	FAcInputChord& OutChord, AcRetailKeymap::ESkipReason& OutReason)
{
	using AcRetailKeymap::ESkipReason;
	if (Binding.Device != TEXT("Keyboard") && Binding.Device != TEXT("Mouse"))
	{
		OutReason = ESkipReason::OtherDevice;
		return false;
	}
	if (Binding.bAxis || !Binding.Flag.IsEmpty())
	{
		OutReason = ESkipReason::PointerGesture;
		return false;
	}
	FAcInputChord Chord;
	if (Binding.Device == TEXT("Keyboard"))
	{
		const FKey* Key = KeyboardControls().Find(Binding.Control);
		Chord.Key = Key ? *Key : FKey();
	}
	else
	{
		Chord.Key = MouseControl(Binding.Control);
	}
	if (!Chord.Key.IsValid())
	{
		OutReason = ESkipReason::UnknownControl;
		return false;
	}
	for (int32 Bit = 0; Bit < 32; ++Bit)
	{
		if ((Binding.Mask & (1u << Bit)) == 0)
		{
			continue;
		}
		bool bKnown = false;
		for (const AcRetailKeymap::FMetaKey& MetaKey : Keymap.MetaKeys)
		{
			if (MetaKey.Index != Bit + 1)
			{
				continue;
			}
			if (MetaKey.Device != TEXT("Keyboard"))
			{
				OutReason = ESkipReason::MouseModifier;
				return false;
			}
			const FString& Control = MetaKey.Control;
			if (Control == TEXT("DIK_LSHIFT") || Control == TEXT("DIK_RSHIFT"))
			{
				Chord.bShift = bKnown = true;
			}
			else if (Control == TEXT("DIK_LCONTROL") || Control == TEXT("DIK_RCONTROL"))
			{
				Chord.bControl = bKnown = true;
			}
			else if (Control == TEXT("DIK_LMENU") || Control == TEXT("DIK_RMENU") || Control == TEXT("DIK_LALT") ||
				Control == TEXT("DIK_RALT"))
			{
				Chord.bAlt = bKnown = true;
			}
			else if (Control == TEXT("DIK_LWIN") || Control == TEXT("DIK_RWIN"))
			{
				Chord.bCommand = bKnown = true;
			}
		}
		if (!bKnown)
		{
			OutReason = ESkipReason::UnknownControl;
			return false;
		}
	}
	OutChord = Chord;
	return true;
}

namespace AcRetailKeymap
{
	void Import(const FKeymap& Keymap, FAcInputBindingSet& OutBindings, FImportResult& OutResult)
	{
		OutResult = FImportResult();
		OutBindings.ResetToPreset(EAcInputPreset::Classic);
		const auto Skip = [&OutResult](ESkipReason Reason, const FBinding& Binding)
		{
			OutResult.Skipped.Add({Reason, FString::Printf(TEXT("%s/%s %s"), *Binding.Section, *Binding.Action,
				*Binding.Control)});
		};
		// Each action's keys in the keymap's order (an action is listed once per key), and the keys it frees.
		TArray<FName> Order;
		TMap<FName, TArray<TPair<FAcInputChord, const FBinding*>>> Chords;
		TArray<FAcInputChord> Freed;
		for (const FBinding& Binding : Keymap.Bindings)
		{
			if (IsMattekarOwned(Binding.Section, Binding.Action))
			{
				continue;
			}
			const FName* ActionId = RetailActions().Find(Binding.Section + TEXT("/") + Binding.Action);
			const bool bDoNothing = Binding.Action == TEXT("DoNothing");
			if (!ActionId && !bDoNothing)
			{
				Skip(IsUnportedAction(Binding.Section, Binding.Action) ? ESkipReason::NoMattekarAction
					: ESkipReason::UnknownAction, Binding);
				continue;
			}
			FAcInputChord Chord;
			ESkipReason Reason = ESkipReason::UnknownControl;
			if (!ToChord(Keymap, Binding, Chord, Reason))
			{
				Skip(Reason, Binding);
				continue;
			}
			if (bDoNothing)
			{
				Freed.Add(Chord);
				continue;
			}
			TArray<TPair<FAcInputChord, const FBinding*>>& ActionChords = Chords.FindOrAdd(*ActionId);
			if (ActionChords.IsEmpty())
			{
				Order.Add(*ActionId);
			}
			// The melee and missile sections both bind the attack and power keys: one Mattekar action, once.
			if (!ActionChords.ContainsByPredicate([&Chord](const TPair<FAcInputChord, const FBinding*>& Existing)
				{
					return Existing.Key.Equals(Chord);
				}))
			{
				ActionChords.Add({Chord, &Binding});
			}
		}
		// The keymap's actions lose their Classic keys, and its DoNothing keys lose whatever Classic put on them.
		for (FAcInputBindingEntry& Entry : OutBindings.Entries)
		{
			if (Entry.Device == EAcInputBindingDevice::KeyboardMouse && (Chords.Contains(Entry.ActionId) ||
				Freed.ContainsByPredicate([&Entry](const FAcInputChord& Key) { return Key.Equals(Entry.Chord); })))
			{
				Entry.Chord = FAcInputChord();
			}
		}
		for (const FName ActionId : Order)
		{
			int32 Assigned = 0;
			for (const TPair<FAcInputChord, const FBinding*>& Pair : Chords[ActionId])
			{
				if (Assigned == 2)
				{
					Skip(ESkipReason::ExtraKey, *Pair.Value);
					continue;
				}
				const EAcInputBindingSlot Slot = Assigned == 0 ? EAcInputBindingSlot::Primary : EAcInputBindingSlot::Secondary;
				FName ConflictAction;
				EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
				EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
				if (OutBindings.TryAssign(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot, Pair.Key, ConflictAction,
					ConflictDevice, ConflictSlot))
				{
					++Assigned;
					continue;
				}
				FName Reserved;
				if (ConflictAction.IsNone() || AcInputActionCatalog::IsReservedChord(Pair.Key, Reserved))
				{
					Skip(ESkipReason::NotAllowed, *Pair.Value);
				}
				else if (Chords.Contains(ConflictAction))
				{
					// Two of the keymap's own actions on one key Mattekar cannot run together: the first keeps it.
					Skip(ESkipReason::Conflict, *Pair.Value);
				}
				else if (OutBindings.ReplaceConflictAndAssign(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot,
					Pair.Key))
				{
					// A Classic key the keymap gives to another action: the keymap's.
					++Assigned;
				}
				else
				{
					Skip(ESkipReason::NotAllowed, *Pair.Value);
				}
			}
			OutResult.Imported += Assigned;
		}
		OutBindings.ValidateAndRepair();
	}

	FText DescribeResult(const FImportResult& Result, const FString& FileName)
	{
		const FText Imported = FText::Format(NSLOCTEXT("MattekarSettings", "KeymapImported",
			"Imported {0} {0}|plural(one=key,other=keys) from {1}."), FText::AsNumber(Result.Imported),
			FText::FromString(FileName));
		if (Result.Skipped.IsEmpty())
		{
			return Imported;
		}
		struct FReasonText
		{
			ESkipReason Reason;
			FText Text;
		};
		const FReasonText Reasons[] = {
			{ESkipReason::NoMattekarAction, NSLOCTEXT("MattekarSettings", "KeymapSkipNoAction", "{0} with no Mattekar action")},
			{ESkipReason::ExtraKey, NSLOCTEXT("MattekarSettings", "KeymapSkipExtra", "{0} beyond two keys for an action")},
			{ESkipReason::OtherDevice, NSLOCTEXT("MattekarSettings", "KeymapSkipDevice", "{0} on a joystick")},
			{ESkipReason::MouseModifier, NSLOCTEXT("MattekarSettings", "KeymapSkipMouseModifier", "{0} held with a mouse button")},
			{ESkipReason::PointerGesture, NSLOCTEXT("MattekarSettings", "KeymapSkipGesture", "{0} double clicks or axes")},
			{ESkipReason::NotAllowed, NSLOCTEXT("MattekarSettings", "KeymapSkipNotAllowed", "{0} Mattekar does not allow")},
			{ESkipReason::Conflict, NSLOCTEXT("MattekarSettings", "KeymapSkipConflict", "{0} on a key already taken")},
			{ESkipReason::UnknownAction, NSLOCTEXT("MattekarSettings", "KeymapSkipUnknownAction", "{0} unknown actions")},
			{ESkipReason::UnknownControl, NSLOCTEXT("MattekarSettings", "KeymapSkipUnknownControl", "{0} unknown keys")},
		};
		TArray<FText> Parts;
		for (const FReasonText& Reason : Reasons)
		{
			const int32 Count = Result.Skipped.FilterByPredicate([&Reason](const FSkipped& Skipped)
				{
					return Skipped.Reason == Reason.Reason;
				}).Num();
			if (Count > 0)
			{
				Parts.Add(FText::Format(Reason.Text, FText::AsNumber(Count)));
			}
		}
		return FText::Format(NSLOCTEXT("MattekarSettings", "KeymapImportedSkipped", "{0} Skipped {1}: {2}."), Imported,
			FText::AsNumber(Result.Skipped.Num()), FText::Join(NSLOCTEXT("MattekarSettings", "KeymapSkipJoin", ", "), Parts));
	}

	FString KeymapDirectory()
	{
		const FString Override = CVarKeymapDirectory.GetValueOnGameThread();
		if (!Override.IsEmpty())
		{
			return Override;
		}
		// UserDir is Documents as Windows resolves it (SHGetKnownFolderPath(FOLDERID_Documents)): OneDrive included.
		return FPaths::Combine(FPlatformProcess::UserDir(), TEXT("Asheron's Call"));
	}

	TArray<FKeymapFile> FindKeymapsIn(const FString& Directory)
	{
		TArray<FKeymapFile> Result;
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *FPaths::Combine(Directory, TEXT("*.keymap")), true, false);
		// The active keymap is named in the client's preferences (relative to this folder).
		FString Active;
		const FString Preferences = FPaths::Combine(Directory, TEXT("UserPreferences.ini"));
		FString PreferencesText;
		if (FFileHelper::LoadFileToString(PreferencesText, *Preferences))
		{
			FConfigFile Config;
			Config.ProcessInputFileContents(PreferencesText, Preferences);
			Config.GetString(TEXT("Input"), TEXT("KeymapFile"), Active);
		}
		Names.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::IgnoreCase) < 0; });
		for (const FString& Name : Names)
		{
			FKeymapFile& File = Result.AddDefaulted_GetRef();
			File.Name = Name;
			File.Path = FPaths::Combine(Directory, Name);
			File.bActive = !Active.IsEmpty() && Name.Equals(FPaths::GetCleanFilename(Active), ESearchCase::IgnoreCase);
		}
		Result.StableSort([](const FKeymapFile& A, const FKeymapFile& B) { return A.bActive && !B.bActive; });
		return Result;
	}

	TArray<FKeymapFile> FindKeymaps()
	{
		return FindKeymapsIn(KeymapDirectory());
	}

	bool LoadFile(const FString& Path, FKeymap& Out, FString& OutError)
	{
		// A keymap is a few kilobytes of text; anything far bigger is not one.
		const int64 Size = IFileManager::Get().FileSize(*Path);
		FString Text;
		if (Size < 0 || Size > 1024 * 1024 || !FFileHelper::LoadFileToString(Text, *Path))
		{
			OutError = TEXT("it could not be read");
			return false;
		}
		if (!Parse(Text, Out, OutError))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Keymap %s is not importable: %s"), *Path, *OutError);
			return false;
		}
		return true;
	}
}
