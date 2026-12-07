// Developer console commands the capture tools (mcp/fx_video.py, mcp/music_capture.py) drive the native session
// with (#7333): the combat stance, a spell cast and an appraisal, each answered on the caller's output device.

#include "AcNativeConsoleCommands.h"

#if !UE_BUILD_SHIPPING
#include "AcBridgeSubsystem.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "Engine/World.h"
#include "Templates/UniquePtr.h"
#include "AcNativeSessionTypes.h"
#include "AcNativeSpellbook.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CString.h"
#include "Misc/OutputDevice.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

/** The whole argument as one unsigned 32-bit number (decimal or 0x hex), else false: 0x100000001 is not 1. */
static bool AcParseNativeCommandNumber(const FString& Text, uint32& OutValue)
{
	TCHAR* End = nullptr;
	const uint64 Parsed = FCString::Strtoui64(*Text, &End, 0);
	if (!End || *End != TEXT('\0') || End == *Text || Parsed > MAX_uint32)
	{
		return false;
	}
	OutValue = static_cast<uint32>(Parsed);
	return true;
}

/** The native session's published combat mode (1 peace, 2 melee, 4 missile, 8 magic), 0 while unknown. */
static uint32 AcReadNativeCombatMode(const UAcLobbyDomain& Lobby)
{
	uint32 Revision = 0;
	uint32 Mode = 0;
	AcCombatBar Bar{};
	FAcNativeSpellFavorites Favorites;
	return Lobby.ReadNativeCombatBar(Revision, Mode, Bar, Favorites) ? Mode : 0u;
}

/** The native session's selected object id, 0 for none (an unknown id selects nothing). */
static uint32 AcReadNativeSelectionId(const UAcLobbyDomain& Lobby)
{
	uint32 Revision = 0;
	uint32 ObjectId = 0;
	FString Name;
	AcSelectionUse Use{};
	bool bHealthValid = false;
	float HealthFraction = 0.0f;
	AcSelectionMana Mana{};
	uint32 CastFlags = 0;
	return Lobby.ReadNativeSelection(Revision, ObjectId, Name, Use, bHealthValid, HealthFraction, Mana, CastFlags)
		? ObjectId : 0u;
}

// The stance toggles as the combat key does: to peace, or from peace to the mode the wielded item gives (a held
// caster gives magic). A caller wanting another mode wields for it first; this reports the mode it reached.
static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcNativeStanceCommand(
	TEXT("ac.Native.Stance"),
	TEXT("Report the native session's combat mode (AC_NATIVE_STANCE mode=<1 peace, 2 melee, 4 missile, 8 magic; 0 unknown>), ")
	TEXT("or toggle it as the combat key does: ac.Native.Stance toggle."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		const bool bToggle = Args.Num() == 1 && Args[0].Equals(TEXT("toggle"), ESearchCase::IgnoreCase);
		if (!Lobby || !Lobby->IsNativeBackend() || (!Args.IsEmpty() && !bToggle))
		{
			AcReportNativeResult(Output, false, TEXT("ac.Native.Stance: refused (needs a native session; no argument or toggle)"));
			return;
		}
		if (bToggle)
		{
			const EAcNativeGameplayResult Requested = Lobby->RequestNativeCombat({EAcNativeCombatInputKind::Toggle});
			AcReportNativeResult(Output, Requested == EAcNativeGameplayResult::Queued,
				FString::Printf(TEXT("ac.Native.Stance: %s"), AcDescribeNativeResult(Requested)));
		}
		Output.Logf(TEXT("AC_NATIVE_STANCE mode=%u"), AcReadNativeCombatMode(*Lobby));
	}));

// Casts as the spell bar does, at the selection: a target id selects it first, none keeps the current selection.
static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcNativeCastCommand(
	TEXT("ac.Native.Cast"),
	TEXT("Cast a known spell from the native session, as the spell bar does: ac.Native.Cast <spell id> [target object id]."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		uint32 SpellId = 0;
		uint32 TargetId = 0;
		const bool bParsed = (Args.Num() == 1 || Args.Num() == 2) && AcParseNativeCommandNumber(Args[0], SpellId) &&
			SpellId != 0 && (Args.Num() == 1 || (AcParseNativeCommandNumber(Args[1], TargetId) && TargetId != 0));
		if (!Lobby || !Lobby->IsNativeBackend() || !bParsed)
		{
			AcReportNativeResult(Output, false, TEXT("ac.Native.Cast: refused (needs a native session and a spell id)"));
			return;
		}
		if (TargetId != 0)
		{
			const uint32 PreviousSelectionId = AcReadNativeSelectionId(*Lobby);
			Lobby->SetNativeSelection(TargetId);
			if (AcReadNativeSelectionId(*Lobby) != TargetId)
			{
				// The selection drops an object the session does not know; casting then would go out with no target.
				Lobby->SetNativeSelection(PreviousSelectionId);
				AcReportNativeResult(Output, false,
					FString::Printf(TEXT("ac.Native.Cast: refused (target 0x%08x is not a known object)"), TargetId));
				return;
			}
		}
		const uint32 CastTargetId = AcReadNativeSelectionId(*Lobby);
		const EAcNativeGameplayResult Requested = Lobby->RequestNativeSpellCast(SpellId);
		AcReportNativeResult(Output, Requested == EAcNativeGameplayResult::Queued,
			FString::Printf(TEXT("ac.Native.Cast: %s: spell %u target 0x%08x"), AcDescribeNativeResult(Requested), SpellId,
				CastTargetId));
	}));

// Wields an owned item by its weenie class (what @ci gives), as a drop on the paper doll's place for it does, so a
// capture can hold a caster for the magic stance. Prints AC_NATIVE_WIELD state=submitted|wielded|missing|refused.
static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcNativeWieldCommand(
	TEXT("ac.Native.Wield"),
	TEXT("Wield an owned item of a weenie class from the native session, as the paper doll does: ac.Native.Wield 2472 ")
	TEXT("(a wand). Already wielded is reported, not sent again."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		const UAcBridgeSubsystem* Bridge = Lobby ? Lobby->GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcInventoryDomain* Inventory = Bridge ? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
		uint32 Wcid = 0;
		if (!Inventory || !Lobby->IsNativeBackend() || Args.Num() != 1 || !AcParseNativeCommandNumber(Args[0], Wcid) ||
			Wcid == 0)
		{
			AcReportNativeResult(Output, false, TEXT("ac.Native.Wield: refused (needs a native session and one weenie class id)"));
			return;
		}
		// The snapshot is large (every node of every pack), so it lives on the heap for this one read.
		TUniquePtr<AcInventorySnapshot> Snapshot = MakeUnique<AcInventorySnapshot>();
		uint32 Revision = 0;
		const AcInventoryNode* Found = nullptr;
		const bool bCopied = Lobby->CopyNativeInventory(Revision, *Snapshot);
		const uint32 Count = bCopied ? FMath::Min<uint32>(Snapshot->header.node_count, AC_INVENTORY_MAX_NODES) : 0u;
		uint32 Unwieldable = 0;
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcInventoryNode& Node = Snapshot->nodes[Index];
			if (Node.wcid != Wcid)
			{
				continue;
			}
			Unwieldable += Node.valid_wield_locations == 0;
			if (Node.valid_wield_locations != 0 && (!Found || Node.wielded))
			{
				Found = &Node;
			}
		}
		if (!Found)
		{
			// Say why. An @ci item that would take the player past the burden limit is announced on the Audit channel
			// as created in the inventory, but the server does not keep it (#7419).
			const uint32 Burden = bCopied ? Snapshot->header.current_burden : 0u;
			const uint32 Capacity = bCopied ? Snapshot->header.maximum_burden : 0u;
			FString Reason = TEXT("");
			if (!bCopied)
			{
				Reason = TEXT(" (the session has no inventory yet)");
			}
			else if (Unwieldable != 0)
			{
				Reason = FString::Printf(TEXT(" (%u owned, none of them wieldable)"), Unwieldable);
			}
			else if (Capacity != 0 && Burden >= Capacity)
			{
				Reason = FString::Printf(TEXT(" (carrying %u of %u burden: the server drops a created item past its burden "
					"limit, though it says it created it; raise Strength or drop something)"), Burden, Capacity);
			}
			AcReportNativeResult(Output, false, FString::Printf(
				TEXT("ac.Native.Wield: missing: no owned wieldable item of weenie class %u%s"), Wcid, *Reason));
			Output.Logf(TEXT("AC_NATIVE_WIELD state=missing wcid=%u items=%u burden=%u/%u"), Wcid, Count, Burden, Capacity);
			return;
		}
		if (Found->wielded)
		{
			Output.Logf(TEXT("AC_NATIVE_WIELD state=wielded wcid=%u iid=0x%08x location=0x%x"), Wcid, Found->iid,
				Found->current_wield_location);
			return;
		}
		// The lowest place it takes: one for a weapon or caster; a ring's or bracelet's left one.
		const uint32 Location = Found->valid_wield_locations & (~Found->valid_wield_locations + 1u);
		const bool bSubmitted = Inventory->EquipItemToSlot(Found->iid, Location);
		AcReportNativeResult(Output, bSubmitted, FString::Printf(TEXT("ac.Native.Wield: %s: 0x%08x at 0x%x"),
			bSubmitted ? TEXT("submitted") : TEXT("refused"), Found->iid, Location));
		Output.Logf(TEXT("AC_NATIVE_WIELD state=%s wcid=%u iid=0x%08x location=0x%x"),
			bSubmitted ? TEXT("submitted") : TEXT("refused"), Wcid, Found->iid, Location);
	}));

// Appraises as a selection's examine does, which makes it the server's last appraised object: the one admin commands
// such as @monsterspell act from.
static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcNativeAppraiseCommand(
	TEXT("ac.Native.Appraise"),
	TEXT("Select and appraise a world object by its server id from the native session: ac.Native.Appraise 0x80000123."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		uint32 ObjectId = 0;
		if (!Lobby || !Lobby->IsNativeBackend() || Args.Num() != 1 || !AcParseNativeCommandNumber(Args[0], ObjectId) ||
			ObjectId == 0)
		{
			AcReportNativeResult(Output, false, TEXT("ac.Native.Appraise: refused (needs a native session and one object id)"));
			return;
		}
		Lobby->SetNativeSelection(ObjectId);
		const EAcNativeGameplayResult Requested = Lobby->RequestNativeAppraise(ObjectId);
		AcReportNativeResult(Output, Requested == EAcNativeGameplayResult::Queued,
			FString::Printf(TEXT("ac.Native.Appraise: %s: 0x%08x"), AcDescribeNativeResult(Requested), ObjectId));
	}));
#endif
