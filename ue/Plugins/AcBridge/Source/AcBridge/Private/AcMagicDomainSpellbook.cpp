#include "AcMagicDomain.h"

#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcMessageShadowDomain.h"
#include "AcPresentationFrame.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcSpellbookDispatch, Log, All);

void UAcMagicDomain::ResetRetailSpellbook()
{
	RetailSpellbook = {};
	PendingSpellbookEdits.Reset();
	SpellbookRequestSequence = 0u;
	AttemptedComponentLevelRepairs.Reset();
}

void UAcMagicDomain::UpdateRetailSpellbook(const FAcFrameContextV2& Context)
{
	if (!Context.bInWorld || UsesNativeCasting())
	{
		if (RetailSpellbook.player_iid != 0u)
		{
			ResetRetailSpellbook();
		}
		return;
	}
	AcSpellbookSnapshot Snapshot{};
	if (!Subsystem->GetReader()->ReadRetailSpellbook(Snapshot))
	{
		return;
	}
	if (Snapshot.player_iid != Context.PlayerGuid || Snapshot.bridge_epoch != Context.BridgeEpoch)
	{
		ResetRetailSpellbook();
		return;
	}
	if (Snapshot.player_iid != RetailSpellbook.player_iid || Snapshot.bridge_epoch != RetailSpellbook.bridge_epoch ||
		Snapshot.player_epoch != RetailSpellbook.player_epoch)
	{
		ResetRetailSpellbook();
	}
	RetailSpellbook = Snapshot;
	if (PendingSpellbookEdits.IsEmpty())
	{
		return;
	}
	FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	if (!Writer)
	{
		return;
	}
	if (SpellbookRequestSequence != 0u)
	{
		uint32 Result = AC_SPELLBOOK_DISPATCH_NONE;
		if (Writer->ReadRetailSpellbookDispatch(SpellbookRequestSequence, PendingSpellbookEdits[0], Result))
		{
			if (Result != AC_SPELLBOOK_DISPATCH_APPLIED)
			{
				UE_LOG(LogAcSpellbookDispatch, Verbose, TEXT("Retail spellbook request %u ended at dispatch with result %u"),
					PendingSpellbookEdits[0].operation, Result);
			}
			// The bridge publishes the live word and component levels before acknowledging.
			// Keep the head edit until a read after the acknowledgement can observe that state.
			if (Subsystem->GetReader()->ReadRetailSpellbook(Snapshot) &&
				Snapshot.player_iid == RetailSpellbook.player_iid && Snapshot.bridge_epoch == RetailSpellbook.bridge_epoch &&
				Snapshot.player_epoch == RetailSpellbook.player_epoch)
			{
				RetailSpellbook = Snapshot;
				PendingSpellbookEdits.RemoveAt(0);
				SpellbookRequestSequence = 0u;
			}
		}
		return;
	}
	if ((RetailSpellbook.flags & AC_SPELLBOOK_FILTER_VALID) != 0u)
	{
		Writer->SubmitRetailSpellbook(PendingSpellbookEdits[0], SpellbookRequestSequence);
	}
}

bool UAcMagicDomain::CanEditSpellbook() const
{
	return UsesNativeCasting() || (RetailSpellbook.flags & AC_SPELLBOOK_FILTER_VALID) != 0u;
}

bool UAcMagicDomain::QueueRetailSpellbook(uint32 Operation, uint32 Id, int32 Value)
{
	constexpr int32 MaximumQueuedEdits = 16;
	if ((RetailSpellbook.flags & AC_SPELLBOOK_FILTER_VALID) == 0u || PendingSpellbookEdits.Num() >= MaximumQueuedEdits)
	{
		return false;
	}
	AcSpellbookRequest Edit{};
	Edit.operation = Operation;
	Edit.bridge_epoch = RetailSpellbook.bridge_epoch;
	Edit.player_epoch = RetailSpellbook.player_epoch;
	Edit.player_iid = RetailSpellbook.player_iid;
	Edit.id = Id;
	Edit.value = Value;
	if (!AcSpellbook_ValidRequest(&Edit))
	{
		return false;
	}
	PendingSpellbookEdits.Add(Edit);
	return true;
}

bool UAcMagicDomain::ToggleSpellbookFilter(uint32 Bit)
{
	AcSpellbookRequest Check{};
	Check.operation = AC_SPELLBOOK_SET_FILTER;
	Check.id = Bit;
	if (!AcSpellbook_ValidRequest(&Check))
	{
		return false;
	}
	const uint32 Filters = GetSpellbookFilterMask();
	if (UsesNativeCasting())
	{
		return SetNativeSpellFilterWord(Filters ^ Bit);
	}
	bool bEnabled = (Filters & Bit) != 0u;
	for (int32 Index = PendingSpellbookEdits.Num() - 1; Index >= 0; --Index)
	{
		const AcSpellbookRequest& Pending = PendingSpellbookEdits[Index];
		if (Pending.operation == AC_SPELLBOOK_SET_FILTER && Pending.id == Bit)
		{
			bEnabled = Pending.value != 0;
			break;
		}
	}
	return QueueRetailSpellbook(AC_SPELLBOOK_SET_FILTER, Bit, bEnabled ? 0 : 1);
}

bool UAcMagicDomain::ForgetSpellbookSpell(int64 SpellId)
{
	if (SpellId <= 0 || SpellId > MAX_uint32)
	{
		return false;
	}
	return UsesNativeCasting() ? ForgetNativeSpell(SpellId)
		: QueueRetailSpellbook(AC_SPELLBOOK_REMOVE_SPELL, static_cast<uint32>(SpellId), 0);
}

int32 UAcMagicDomain::RefreshSpellbookComponentLevel(uint32 WeenieClass)
{
	const bool bNative = UsesNativeCasting();
	const bool bRetailLive = (RetailSpellbook.flags & AC_SPELLBOOK_COMPONENTS_VALID) != 0u;
	int32 Level = 0;
	if (bNative)
	{
		Level = GetNativeComponentLevel(WeenieClass);
	}
	else if (bRetailLive)
	{
		for (int32 Index = PendingSpellbookEdits.Num() - 1; Index >= 0; --Index)
		{
			const AcSpellbookRequest& Pending = PendingSpellbookEdits[Index];
			if (Pending.operation == AC_SPELLBOOK_SET_COMPONENT_LEVEL && Pending.id == WeenieClass)
			{
				return Pending.value;
			}
		}
		const uint32 Count = FMath::Min(RetailSpellbook.component_count, AC_SPELLBOOK_COMPONENT_CAPACITY);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcSpellbookComponentLevel& Component = RetailSpellbook.components[Index];
			if (Component.weenie_class == WeenieClass)
			{
				Level = Component.level;
				break;
			}
		}
	}
	else if (const UAcMessageShadowDomain* Shadow = Subsystem ? Subsystem->GetDomain<UAcMessageShadowDomain>() : nullptr;
		Shadow && LastPlayerIid != 0u && Shadow->GetShadow().GetPlayerId() == LastPlayerIid)
	{
		if (const std::optional<AcCore::FPlayerDescriptionOptions>& Options = Shadow->GetShadow().GetPlayerOptions())
		{
			const auto Found = Options->DesiredComponents.Entries.find(WeenieClass);
			Level = Found == Options->DesiredComponents.Entries.end() ? 0 : Found->second;
		}
	}
	if (AcSpellbook_ValidComponentLevel(Level))
	{
		if (bNative || bRetailLive)
		{
			AttemptedComponentLevelRepairs.Remove(WeenieClass);
		}
		return Level;
	}
	if (AttemptedComponentLevelRepairs.FindRef(WeenieClass) != Level)
	{
		bool bSubmitted = false;
		if (bNative)
		{
			if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
			{
				bSubmitted = AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeRefreshComponent{WeenieClass}});
			}
		}
		else if (bRetailLive)
		{
			bSubmitted = QueueRetailSpellbook(AC_SPELLBOOK_REPAIR_COMPONENT_LEVEL, WeenieClass, Level);
		}
		if (bSubmitted)
		{
			AttemptedComponentLevelRepairs.Add(WeenieClass, Level);
		}
	}
	return 0;
}

bool UAcMagicDomain::SetSpellbookComponentLevel(uint32 WeenieClass, int32 Level)
{
	return UsesNativeCasting() ? SetNativeComponentLevel(WeenieClass, Level)
		: QueueRetailSpellbook(AC_SPELLBOOK_SET_COMPONENT_LEVEL, WeenieClass, Level);
}
