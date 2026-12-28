#pragma once

#include <stdint.h>

// Private, local Windows transport between one native character session and its x86 sidecar.
// The session-specific endpoint name is shared with the session's read-only message ring.
// Requests carry typed arguments only. The native session creates all outgoing game messages.
namespace AcDecal
{
	// v28 adds the UtilityBelt option, allegiance, fellowship and tell requests without growing the request.
	inline constexpr uint32_t ActionVersion = 28;
	inline constexpr uint64_t ActionTimeoutMilliseconds = 17000;
	inline constexpr wchar_t ActionsPrefix[] = L"\\\\.\\pipe\\Mattekar.Decal.Actions.v28.";
	// The native session's command endpoint (re/wire/native-command-endpoint.md): the same request and
	// reply messages, RunCommand only, open in every native session without Decal. It carries ActionVersion.
	inline constexpr wchar_t CommandsPrefix[] = L"\\\\.\\pipe\\Mattekar.Commands.v28.";
	// v5 adds a selection snapshot after the ring data (ac_decal_message_ring.h). v6 grows the ring
	// data to NativeMessageDataBytes. v7 adds the replay log. v8 appends the game clock. v9 appends the busy state.
	// v10 appends the simulated player pose. v11 adds ground contact and run rate to that snapshot.
	// The last number is ActionVersion: a host from another version finds no ring and stops at once. With the ring's
	// own version alone it attached, loaded the plugins, and then none of their actions reached the session (#10095).
	inline constexpr wchar_t MessagesPrefix[] = L"Local\\Mattekar.Decal.Messages.v12.28.";

	// Whether a name above ends in ActionVersion and a dot.
	template <uint32_t Size>
	constexpr bool EndsInActionVersion(const wchar_t (&Name)[Size])
	{
		uint32_t End = Size - 2;
		if (Name[End] != L'.')
		{
			return false;
		}
		for (uint32_t Left = ActionVersion; Left != 0; Left /= 10)
		{
			if (End == 0 || Name[--End] != static_cast<wchar_t>(L'0' + Left % 10))
			{
				return false;
			}
		}
		return End != 0 && (Name[End - 1] == L'v' || Name[End - 1] == L'.');
	}
	static_assert(EndsInActionVersion(ActionsPrefix) && EndsInActionVersion(CommandsPrefix)
		&& EndsInActionVersion(MessagesPrefix), "ActionVersion and the names that carry it change together");
	// An automatic host's independent, manual-reset lifecycle event. Signaling requests normal cleanup.
	inline constexpr wchar_t StopPrefix[] = L"Local\\Mattekar.Decal.Stop.v1.";
	// Private records on the native ring. They never enter Decal's network filters.
	inline constexpr uint8_t LocalNoticeDirection = 3;

	enum class ENotice : uint32_t
	{
		VendorClosed = 1,
		// A line the player typed, offered to the plugins first. ObjectId carries the offer's
		// sequence; the line follows the notice as UTF-16LE, at most ChatCommandMaxChars.
		ChatCommand,
		// The player clicked a <Tell:IIDString:id:text> link in a chat line, as the retail client's
		// TextTag_IIDString click reports it. ObjectId carries the link's id; its text follows the
		// notice as UTF-16LE, at most ChatCommandMaxChars.
		ChatClick,
		// Offer sequence in ObjectId, followed by the original server application message.
		// This asks for ChatBoxMessage only; it is not another network-filter dispatch.
		ServerChat,
		// A chat line the session prints that no ServerChat message carries in Decal's form (emotes,
		// channel and chat room speech, error sentences): ObjectId carries the offer sequence, a u32
		// retail chat type follows, then the finished line as UTF-16LE, 1 to ChatTextMaxChars characters,
		// without its final line break (a multi-line text keeps its inner ones). It is answered with
		// ServerChatResult as ServerChat is.
		ServerChatLine,
		// The session's simulation holds ObjectId passable (ObjectEthereal) or solid (ObjectSolid) where the
		// server's state word may say otherwise: a GDLE door opens and closes by its animation's Ethereal hook
		// alone, and a door that closed on the player stays passable until they leave it (#9099, #9103). The
		// sidecar's physics projection follows the latest of these for the object's current instance.
		ObjectEthereal,
		ObjectSolid,
	};
	inline constexpr uint32_t ChatCommandMaxChars = 256;
	static_assert(static_cast<uint32_t>(ENotice::ChatClick) == 3, "Decal notice numbers are append-only");
	static_assert(static_cast<uint32_t>(ENotice::ServerChatLine) == 5, "Decal notice numbers are append-only");
	static_assert(static_cast<uint32_t>(ENotice::ObjectSolid) == 7, "Decal notice numbers are append-only");

	// Decal's IACHooks BusyState values, as the installed Decal.Adapter documentation lists them.
	enum class EBusyState : uint32_t
	{
		Idle = 0,
		CombineStack = 1,
		SplitStack = 2,
		PickUp = 4,
		Move = 5,
		Drop = 6,
		Equip = 7,
	};

	struct FNotice
	{
		ENotice Kind{};
		uint32_t ObjectId = 0;
	};

	static_assert(sizeof(FNotice) == 8, "Decal notice must agree across x86 and x64");

	enum class EAction : uint32_t
	{
		SelectItem = 1,
		CastSpell,
		UseItem,
		ApplyItem,
		Confirm,
		PresentConfirmation,
		// The plugins' answer to a ChatCommand notice: First is its sequence, Second is 1 when a
		// plugin ate the line (the session then never handles it), 0 when none did, or
		// ChatCommandHandling when the sidecar has the line and the plugins are running on it: the
		// session then waits for the final answer up to ActionTimeoutMilliseconds, as retail Decal's
		// parser holds the line until its handlers return (#5647).
		ChatCommandResult,
		// A line a plugin wrote for the player (Decal's AddChatText, AddChatTextRaw or
		// AddStatusText). First is Decal's color, the retail chat type; Second is the chat window
		// Decal names; Third carries ChatTextStatus for status-line text. The line follows the
		// request as UTF-16LE, 1 to ChatTextMaxChars characters. The session shows it locally
		// and never sends it to the server.
		ChatText,
		// Identify an object without selecting it. First carries its object ID.
		Appraise,
		// A command line a plugin ran (Decal's InvokeChatParser) that no plugin ate. The line follows
		// the request as UTF-16LE, 1 to ChatCommandMaxChars characters; the session handles it as a
		// typed line, without offering it to the plugins again (they have seen it).
		RunCommand,
		// First is 1 to start native forward autorun and 0 to stop it.
		SetAutorun,
		// First is the stance Decal's SetCombatMode names (1 peace, 2 melee, 4 missile, 8 magic), the
		// same numbers as the game's combat modes. The session asks the server for it as the stance
		// toggle does; Busy while another stance change waits, Refused when the player cannot enter it.
		SetCombatMode,
		// At the character list, before any character is logged in (PlayerId 0): enter the character First
		// names, as the roster's Enter does (#5956: a filter's character-select clicks). Refused for a character
		// not on the list or not eligible, Busy while another entry or character change is pending, and
		// StaleSession anywhere but the character list.
		EnterCharacter,
		// Queue the native session's normal character logoff; all argument words are zero.
		Logout,
		// First/Second/Third are item/container/slot, with Quantity and optional AutoStack.
		MoveItem,
		// First/Second are source/target stacks, with Quantity; Third and AutoStack are zero.
		MergeStack,
		// First is a ServerChat offer sequence; Second is 0 release, 1 eaten, or 2 handling.
		// The remaining argument words are zero, independently of ChatCommandResult.
		ServerChatResult,
		// Apply the ordinary combat Cancel input. All argument words are zero.
		AbortAutomaticAttack,
		// First/Second are item/recipient, with Quantity. Third, ConfirmationRecord and AutoStack are zero.
		GiveItem,
		// First is the single owned item to add. The remaining argument words are zero.
		SalvagePanelAdd,
		// Submit the open panel's staged items. All argument words are zero.
		SalvagePanelSalvage,
		// First is the f32 compass heading's bits. Second is the Decal boolean flag.
		// The remaining argument words are zero.
		FaceHeading,
		// First is the owned item, Quantity is the selected amount. Other argument words are zero.
		VendorSellListAdd,
		// Clear or submit the current vendor's SDK sell list. All argument words are zero.
		VendorSellListClear,
		VendorSellAll,
		// First is the stock item IID. Second is the signed 32-bit amount. Other words are zero.
		VendorBuyListAdd,
		// Clear or submit the current vendor's SDK buy list. All argument words are zero.
		VendorBuyListClear,
		VendorBuyAll,
		// First is the whole owned item IID; other argument words are zero (selection amount is ignored).
		TradeAdd,
		// First is the SDK selector, Second is the signed 32-bit amount. Other words are zero.
		AddAttributeExp,
		AddSkillExp,
		AddVitalExp,
		// Raw trade operations; all argument words are zero.
		TradeAccept,
		TradeDecline,
		TradeReset,
		TradeEnd,
		// First is the owned item and Quantity is the amount to drop. Other argument words are zero.
		DropItem,
		// First is the known target object IID. Other argument words are zero.
		FellowshipRecruit,
		// First is 1 only for the SDK's VARIANT_TRUE, otherwise 0. Other words are zero.
		FellowshipSetOpen,
		// Quit and disband use their ordinary 0/1 social request, with no argument words.
		FellowshipQuit,
		FellowshipDisband,
		// A plugin's melee attack request (re/wire/decal-combat-api-differential.md). First is the attack
		// height (1 high, 2 medium, 3 low). Begin's Second is the f32 requested power's bits in [0, 1];
		// End's Second is the f32 release power's bits, where only -1 (the ordinary combat-bar release for
		// the player's combat interface) is supported. The remaining argument words are zero.
		AttackRequestBegin,
		AttackRequestEnd,
		// A plugin's automatic wield (re/wire/decal-vtank-auto-wield.md). First is the owned item; Second
		// is the slot side, 0 for the item's own wield location or 1 for the off hand. Other words are zero.
		AutoWield,
		// A plugin's direct fellowship create (re/wire/decal-vtank-fellowship-create.md). First is 1 to share
		// experience, else 0; the name follows the request as UTF-16LE, 1 to ChatCommandMaxChars characters.
		// The remaining argument words are zero.
		FellowshipCreate,
		// The motions a plugin holds through the client's command interpreter (UtilityBelt's setmotion;
		// re/wire/decal-physics-projection.md). First is a mask of PluginMotionButtons: the directions held, with
		// PluginMotionRun unless the plugin asked to walk. Zero releases them. The remaining argument words are zero.
		SetMotion,
		// The f32 heading, extent, forward rate and sidestep rate in First, Second, Third and Quantity.
		// Positive forward means RunForward, negative means backward WalkForward. Positive sidestep means right.
		Jump,
		// The client calls behind UtilityBelt's option, allegiance, fellowship and tell commands
		// (re/offsets/utilitybelt-compatibility.md). First is a player option (AC_PLAYER_OPTION_*); the reply's
		// Detail is its value, 0 or 1. The remaining argument words are zero, here and in the actions below.
		GetPlayerOption,
		// First is a player option, Second its new value, 0 or 1. The session saves it to the server at once.
		SetPlayerOption,
		// First is the other character's IID.
		SwearAllegiance,
		BreakAllegiance,
		FellowshipDismiss,
		FellowshipAssignLeader,
		// A tell to the character or creature First names. Its text follows the request as UTF-16LE, 1 to
		// ChatCommandMaxChars characters. The player's own reply and retell targets stay as they are.
		TalkDirect,
	};
	// AcInputButtons' movement bits (ac_bridge_protocol.h): forward, backward, turn left/right, strafe left/right, run.
	inline constexpr uint32_t PluginMotionRun = 1u << 6;
	inline constexpr uint32_t PluginMotionButtons = 0x3Fu | PluginMotionRun;
	inline constexpr uint32_t ChatTextMaxChars = 1024;
	inline constexpr uint32_t ChatCommandHandling = 2;
	inline constexpr uint32_t ChatTextStatus = 1;

	enum class EResult : uint32_t
	{
		Succeeded = 1,
		InvalidArgument,
		StaleSession,
		StaleConfirmation,
		Busy,
		Unsupported,
		Refused,
		Unavailable,
		TimedOut,
	};

	struct FRequest
	{
		uint32_t Version = ActionVersion;
		uint32_t RequestId = 0;
		uint32_t PlayerId = 0;
		EAction Action{};
		uint32_t First = 0;
		uint32_t Second = 0;
		uint32_t Third = 0;
		uint32_t ConfirmationRecord = 0;
		uint64_t DeadlineMilliseconds = 0;
		uint32_t Quantity = 0;
		uint32_t AutoStack = 0;
	};

	struct FReply
	{
		uint32_t Version = ActionVersion;
		uint32_t RequestId = 0;
		uint32_t PlayerId = 0;
		EResult Result = EResult::Unavailable;
		uint32_t Detail = 0;
	};

	static_assert(sizeof(FRequest) == 48, "Decal request must agree across x86 and x64");
	static_assert(sizeof(FReply) == 20, "Decal reply must agree across x86 and x64");
	static_assert(static_cast<uint32_t>(EAction::ChatText) == 8, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::Appraise) == 9, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::RunCommand) == 10, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::SetAutorun) == 11, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::SetCombatMode) == 12, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::Logout) == 14, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::MoveItem) == 15, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::MergeStack) == 16, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::ServerChatResult) == 17, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::AbortAutomaticAttack) == 18, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::GiveItem) == 19, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::SalvagePanelAdd) == 20, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::SalvagePanelSalvage) == 21, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::FaceHeading) == 22, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::VendorSellListAdd) == 23, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::VendorSellListClear) == 24, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::VendorSellAll) == 25, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::VendorBuyListAdd) == 26, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::VendorBuyListClear) == 27, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::VendorBuyAll) == 28, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::TradeAdd) == 29, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::AddAttributeExp) == 30, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::AddSkillExp) == 31, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::AddVitalExp) == 32, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::TradeAccept) == 33, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::TradeEnd) == 36, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::DropItem) == 37, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::FellowshipRecruit) == 38, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::FellowshipDisband) == 41, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::AttackRequestEnd) == 43, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::AutoWield) == 44, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::FellowshipCreate) == 45, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::SetMotion) == 46, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::Jump) == 47, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::GetPlayerOption) == 48, "Decal action numbers are append-only");
	static_assert(static_cast<uint32_t>(EAction::TalkDirect) == 54, "Decal action numbers are append-only");
	// The largest request message: a ChatText request and its longest line.
	inline constexpr uint32_t MaxRequestBytes = sizeof(FRequest) + ChatTextMaxChars * 2;
	static_assert(MaxRequestBytes == 2096, "Decal request message size must agree across x86 and x64");
}
