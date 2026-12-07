#include "AcMessageShadowDomain.h"

#include "AcBridgeInstance.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcInventoryEvents.h"
#include "AcDomainSources.h"
#include "AcPresentationFrame.h"
#include "AcWriterStartToken.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"

#include <algorithm>

THIRD_PARTY_INCLUDES_START
#include "ac_message_ring.h"
THIRD_PARTY_INCLUDES_END

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY(LogAcMessageShadow);

static TAutoConsoleVariable<int32> CVarPhysicsShadow(
	TEXT("ac.PhysicsShadow"), 0, TEXT("Record and compare retail physics in the native shadow."));

static constexpr uint32 GameEventType = 0xF7B0u;
static constexpr uint32 GameActionType = 0xF7B1u;

static uint32 ReadU32(const uint8* Bytes)
{
	uint32 Value = 0;
	FMemory::Memcpy(&Value, Bytes, sizeof(Value));
	return Value;
}

void UAcMessageShadowDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	BridgeReader = Owner.GetReader();
	Payload.SetNumUninitialized(AC_MESSAGE_RING_MAX_PAYLOAD);
}

void UAcMessageShadowDomain::Deinitialize()
{
	LogSummary();
	Close();
}

const AcCore::FPlayerDescriptionQualities* UAcMessageShadowDomain::FindPlayerQualities(uint32 PlayerId) const
{
	if (BridgeReader && BridgeReader->IsNative())
	{
		return BridgeReader->FindNativePlayerQualities(PlayerId);
	}
	const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = Shadow.GetQualities();
	return PlayerId && Shadow.GetPlayerId() == PlayerId && Qualities ? &*Qualities : nullptr;
}

void UAcMessageShadowDomain::OnBridgeLost()
{
	PlayerOptionBridgeEpoch = 0;
	if (BridgeReader && !BridgeReader->IsNative())
	{
		BridgeReader->ClearCoreInventory();
		BridgeReader->ClearCoreCommerce();
		BridgeReader->ClearCoreFellowship();
		BridgeReader->ClearCoreTitles();
		BridgeReader->ClearCoreFriends();
		BridgeReader->ClearCoreAllegiance();
		BridgeReader->ClearCoreMagic();
		BridgeReader->ClearCoreHousing();
		BridgeReader->ClearCoreBook();
		BridgeReader->ClearCoreJournal();
		InvalidateCharacter();
	}
	// Keep the section open. OnBridgeLost also runs on ordinary out-of-world transitions while the
	// same client keeps writing, and reopening would replay or skip records. A new client (or a
	// reloaded bridge) opens this same named section while we hold it and starts a new epoch, which
	// the reader resynchronizes on.
}

void UAcMessageShadowDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	PlayerOptionBridgeEpoch = 0;
	const bool bNative = Ctx.Reader && Ctx.Reader->IsNative();
	const bool bEnablePhysicsShadow = !bNative && CVarPhysicsShadow.GetValueOnGameThread() != 0;
	if (bPhysicsShadowEnabled && !bEnablePhysicsShadow)
	{
		PhysicsObserver.Disable();
	}
	bPhysicsShadowEnabled = bEnablePhysicsShadow;
	if (bNative)
	{
		return;
	}
	ObserveInventoryWorldPresence(Ctx.bInWorld);
	const double Now = FPlatformTime::Seconds();
	uint32 ActiveWriterPid = 0;
	if (!Ctx.Reader || !Ctx.Reader->GetWriterPid(ActiveWriterPid))
	{
		bInventoryDirty = true;
		if (Ctx.Reader)
		{
			Ctx.Reader->ClearCoreInventory();
			Ctx.Reader->ClearCoreCommerce();
			Ctx.Reader->ClearCoreFellowship();
			Ctx.Reader->ClearCoreTitles();
			Ctx.Reader->ClearCoreFriends();
			Ctx.Reader->ClearCoreAllegiance();
			Ctx.Reader->ClearCoreMagic();
			Ctx.Reader->ClearCoreHousing();
			Ctx.Reader->ClearCoreBook();
			Ctx.Reader->ClearCoreJournal();
		}
		InvalidateCharacter();
		return;
	}
	if (Now >= NextOpenSeconds ||
		(MatchedWriterPid != 0 && MatchedWriterPid != ActiveWriterPid))
	{
		NextOpenSeconds = Now + OpenRetrySeconds;
		// Read the ring of the bridge writer the subsystem mirrors: the same pid AND the same process
		// instance (its creation time), so a reused pid never passes. A new client that gets the name
		// we hold rewrites our section's writer identity and starts a new epoch, and nothing moves;
		// one that ended up in the other namespace (Global vs Local) is found here. With no live
		// writer we keep whatever we hold.
		const uint64 ActiveWriterToken = AcQueryWriterStartToken(ActiveWriterPid);
		MatchedWriterPid = ActiveWriterToken ? ActiveWriterPid : 0;
		MatchedWriterToken = ActiveWriterToken;
		if (MatchedWriterToken && !IsHeldBy(MatchedWriterPid, MatchedWriterToken) &&
			TryOpen(MatchedWriterPid, MatchedWriterToken))
		{
			NextSummarySeconds = Now + SummarySeconds;
		}
	}
	if (ActiveWriterPid != MatchedWriterPid || !MatchedWriterToken ||
		!IsHeldBy(MatchedWriterPid, MatchedWriterToken))
	{
		bInventoryDirty = true;
		Ctx.Reader->ClearCoreInventory();
		Ctx.Reader->ClearCoreCommerce();
		Ctx.Reader->ClearCoreFellowship();
		Ctx.Reader->ClearCoreTitles();
		Ctx.Reader->ClearCoreFriends();
		Ctx.Reader->ClearCoreAllegiance();
		Ctx.Reader->ClearCoreMagic();
		Ctx.Reader->ClearCoreHousing();
		Ctx.Reader->ClearCoreBook();
		Ctx.Reader->ClearCoreJournal();
		InvalidateCharacter();
		return;
	}
	if (bPhysicsShadowEnabled)
	{
		PhysicsObserver.Tick(Section, MatchedWriterPid, MatchedWriterToken, Now);
	}
	if (DrainForFrame(Ctx) && IsHeldBy(MatchedWriterPid, MatchedWriterToken))
	{
		PublishInventory(Ctx);
		PublishCharacter(Ctx);
		if (Ctx.bInWorld && bRingIntact && bCoreInventorySeeded && Shadow.GetPlayerId() == Ctx.PlayerGuid)
		{
			Ctx.Reader->PublishCoreCommerce(Shadow);
			Ctx.Reader->PublishCoreFellowship(Shadow);
			Ctx.Reader->PublishCoreTitles(Shadow);
			Ctx.Reader->PublishCoreFriends(Shadow);
			Ctx.Reader->PublishCoreAllegiance(Shadow);
			if (Ctx.Reader->TryPublishCoreMagic(Shadow, PendingMagicUpdateMs))
			{
				PendingMagicUpdateMs.Reset();
			}
			if (SpellBarPlayerState.IsSet() && SpellBarPlayerId == Ctx.PlayerGuid)
			{
				PlayerOptionBridgeEpoch = Ctx.BridgeEpoch;
				Ctx.Reader->PublishCoreSpellBars(SpellBarPlayerState.GetValue());
			}
			Ctx.Reader->PublishCoreHousing(Shadow, Ctx.BridgeEpoch);
			Ctx.Reader->PublishCoreBook(Shadow, Ctx.BridgeEpoch);
			Ctx.Reader->PublishCoreJournal(Shadow, Ctx.BridgeEpoch);
		}
		else
		{
			Ctx.Reader->ClearCoreCommerce();
			Ctx.Reader->ClearCoreFellowship();
			Ctx.Reader->ClearCoreTitles();
			Ctx.Reader->ClearCoreFriends();
			Ctx.Reader->ClearCoreAllegiance();
			Ctx.Reader->ClearCoreMagic();
			Ctx.Reader->ClearCoreHousing();
			Ctx.Reader->ClearCoreBook();
			Ctx.Reader->ClearCoreJournal();
		}
		Comparison.Compare(Shadow, Ctx, Now);
	}
	else
	{
		Ctx.Reader->ClearCoreInventory();
		Ctx.Reader->ClearCoreCommerce();
		Ctx.Reader->ClearCoreFellowship();
		Ctx.Reader->ClearCoreTitles();
		Ctx.Reader->ClearCoreFriends();
		Ctx.Reader->ClearCoreAllegiance();
		Ctx.Reader->ClearCoreMagic();
		Ctx.Reader->ClearCoreHousing();
		Ctx.Reader->ClearCoreBook();
		Ctx.Reader->ClearCoreJournal();
		bInventoryDirty = true;
		InvalidateCharacter();
	}
	if (Now >= NextSummarySeconds)
	{
		NextSummarySeconds = Now + SummarySeconds;
		LogSummary();
	}
}

bool UAcMessageShadowDomain::IsHeldBy(uint32 WriterPid, uint64 WriterStartToken) const
{
	if (!Section)
	{
		return false;
	}
	const AcMessageRingHeader* Header = reinterpret_cast<const AcMessageRingHeader*>(Section);
	return Header->writer_pid == WriterPid && AcMessageRing_WriterStartToken(Header) == WriterStartToken;
}

bool UAcMessageShadowDomain::TryOpen(uint32 WriterPid, uint64 WriterStartToken)
{
#if PLATFORM_WINDOWS
	const char* Bases[2] = { AC_MESSAGE_RING_SHMEM_NAME, AC_MESSAGE_RING_SHMEM_NAME_LOCAL };
	for (const char* Base : Bases)
	{
		const FString Name = AcBridgeInstance::Name(Base);
		HANDLE Handle = Name.IsEmpty() ? nullptr : OpenFileMappingW(FILE_MAP_READ, false, *Name);
		if (!Handle)
		{
			continue;
		}
		const void* View = MapViewOfFile(Handle, FILE_MAP_READ, 0, 0, AC_MESSAGE_RING_SECTION_BYTES);
		if (!View)
		{
			CloseHandle(Handle);
			continue;
		}
		const AcMessageRingHeader* Header = static_cast<const AcMessageRingHeader*>(View);
		const bool bValid = Header->magic == AC_MESSAGE_RING_MAGIC && Header->version == AC_MESSAGE_RING_VERSION &&
			Header->data_bytes == AC_MESSAGE_RING_DATA_BYTES;
		const bool bWanted = Header->writer_pid == WriterPid &&
			AcMessageRing_WriterStartToken(Header) == WriterStartToken;
		if (!bValid || !bWanted)
		{
			UnmapViewOfFile(View);
			CloseHandle(Handle);
			continue;
		}
		Close();
		MappingHandle = Handle;
		Section = static_cast<const uint8*>(View);
		bOwnsView = true;
		ReaderAttached = 0;
		UE_LOG(LogAcMessageShadow, Log, TEXT("reading the raw message ring %s (writer pid %u)"), *Name,
			Header->writer_pid);
		return true;
	}
#endif
	return false;
}

void UAcMessageShadowDomain::Close()
{
	PhysicsObserver.Close();
#if PLATFORM_WINDOWS
	if (Section && bOwnsView)
	{
		UnmapViewOfFile(Section);
	}
	if (MappingHandle)
	{
		CloseHandle(MappingHandle);
	}
#endif
	MappingHandle = nullptr;
	Section = nullptr;
	bOwnsView = false;
	ReaderAttached = 0;
	ResetShadow();
}

void UAcMessageShadowDomain::ResetShadow()
{
	bCoreInventorySeeded = false;
	bRingIntact = false;
	bInventoryDirty = true;
	InvalidateCharacter();
	if (BridgeReader)
	{
		BridgeReader->ClearCoreCommerce();
		BridgeReader->ClearCoreFellowship();
		BridgeReader->ClearCoreTitles();
		BridgeReader->ClearCoreFriends();
		BridgeReader->ClearCoreAllegiance();
		BridgeReader->ClearCoreMagic();
		BridgeReader->ClearCoreHousing();
		BridgeReader->ClearCoreBook();
		BridgeReader->ClearCoreJournal();
	}
	RetailCharacterSequence = 0;
	RetailCharacter = {};
	Shadow.Reset();
	SpellBarPlayerState.Reset();
	PlayerOptionBridgeEpoch = 0;
	PendingMagicUpdateMs.Reset();
	SpellBarPlayerId = 0;
	PendingInventoryOrder.Reset();
	Comparison.Reset();
}

void UAcMessageShadowDomain::ObserveInventoryWorldPresence(bool bInWorld)
{
	if (bInWorld)
	{
		bObservedInWorld = true;
		ConsecutiveOutOfWorldFrames = 0;
	}
	else if (bObservedInWorld && ++ConsecutiveOutOfWorldFrames >= 3u)
	{
		// As in the teleport gate, filter the transient census gaps at login and under load.
		// Once a departure settles, wait for the next PlayerDescription, even for the same id.
		bCoreInventorySeeded = false;
		bObservedInWorld = false;
	}
}

void UAcMessageShadowDomain::PublishInventory(const FAcFrameContextV2& Context)
{
	FAcBridgeReader& Reader = *Context.Reader;
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Inventory) || !Context.bInWorld ||
		!bRingIntact || !bCoreInventorySeeded || Shadow.GetPlayerId() != Context.PlayerGuid)
	{
		Reader.ClearCoreInventory();
		PendingInventoryOrder.Reset();
		bInventoryDirty = true;
		return;
	}
	if (bInventoryDirty || PublishedDecoded != Stats.Decoded || PublishedEpoch != Context.BridgeEpoch)
	{
		Reader.PublishCoreInventory(Shadow, Context.BridgeEpoch, PendingInventoryOrder);
		PublishedDecoded = Stats.Decoded;
		PublishedEpoch = Context.BridgeEpoch;
		bInventoryDirty = false;
	}
}

void UAcMessageShadowDomain::InvalidateCharacter()
{
	bCharacterDirty = true;
	if (BridgeReader)
	{
		BridgeReader->ClearCoreCharacter();
	}
}

bool UAcMessageShadowDomain::EnsureCharacterTables()
{
	if (!bTriedCharacterTables)
	{
		bTriedCharacterTables = true;
		CharacterTables.Emplace();
		if (!AcLoadCoreCharacterTables(CharacterTables.GetValue()))
		{
			CharacterTables.Reset();
			UE_LOG(LogAcBridge, Warning, TEXT("Core character formula tables unavailable. Using bridge character state."));
		}
	}
	return CharacterTables.IsSet();
}

TOptional<float> UAcMessageShadowDomain::ReadSkillRaiseProgress(uint32 PlayerId, uint32 SkillId)
{
	const AcCore::FPlayerDescriptionQualities* Qualities = FindPlayerQualities(PlayerId);
	if (!Qualities || !EnsureCharacterTables())
	{
		return {};
	}
	const auto Found = Qualities->Skills.Entries.find(SkillId);
	if (Found == Qualities->Skills.Entries.end() || Found->second.AdvancementClass < 2)
	{
		return {};
	}
	const AcCore::FPlayerDescriptionSkill& Skill = Found->second;
	const auto& Thresholds = Skill.AdvancementClass == 3
		? CharacterTables->Qualities.SpecializedExperience : CharacterTables->Qualities.TrainedExperience;
	const uint64 Experience = uint64{Skill.WireExperienceSpent} + (Skill.WireVersion ? 0 : Skill.WireInitialLevel);
	const auto Next = std::upper_bound(Thresholds.begin(), Thresholds.end(), Experience);
	if (Next == Thresholds.begin() || Next == Thresholds.end() || *Next == *(Next - 1))
	{
		return 0.0f;
	}
	return static_cast<float>(static_cast<double>(Experience - *(Next - 1)) / (*Next - *(Next - 1)));
}

TOptional<uint32> UAcMessageShadowDomain::ReadRawCharacterSkill(uint32 PlayerId, uint32 SkillId)
{
	const AcCore::FPlayerDescriptionQualities* Qualities = FindPlayerQualities(PlayerId);
	if (!Qualities || !EnsureCharacterTables())
	{
		return {};
	}
	// A raw query ignores enchantments, including attribute enchantments in its formula.
	const AcCore::FEnchantmentRegistry Unenchanted;
	const AcCore::FDerivedQualities View(*Qualities, Unenchanted, CharacterTables->Qualities);
	const std::optional<uint32_t> Raw = View.GetSkill(SkillId, true);
	return Raw ? TOptional<uint32>(*Raw) : TOptional<uint32>();
}

void UAcMessageShadowDomain::PublishCharacter(const FAcFrameContextV2& Context)
{
	FAcBridgeReader& Reader = *Context.Reader;
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Character) || !Context.bInWorld ||
		!bRingIntact || !bCoreInventorySeeded || Shadow.GetPlayerId() != Context.PlayerGuid)
	{
		InvalidateCharacter();
		RetailCharacterSequence = 0;
		RetailCharacter = {};
		return;
	}
	if (!EnsureCharacterTables())
	{
		return;
	}
	bCharacterDirty |= Reader.ReadBridgeCharacter(RetailCharacterSequence, RetailCharacter);
	if (!bCharacterDirty)
	{
		return;
	}
	bCharacterDirty = false;
	if (RetailCharacter.BridgeEpoch != Context.BridgeEpoch ||
		!AcProjectCoreCharacter(Shadow, CharacterTables.GetValue(), RetailCharacter,
			Reader.CoreCharacter, Reader.CoreCharacterSplit))
	{
		Reader.ClearCoreCharacter();
		return;
	}
	Reader.CoreCharacterSequence += 2;
	if (!Reader.CoreCharacterSequence)
	{
		Reader.CoreCharacterSequence = 2;
	}
}

bool UAcMessageShadowDomain::DrainForFrame(const FAcFrameContextV2& Context)
{
	if (Context.bInWorld)
	{
		// The tap records replies before their retail handlers publish stored state.
		// Sample the retail generations before draining so each projection has the
		// wire messages that made that snapshot visible.
		Context.Reader->SampleRetailCommerce(Context.BridgeEpoch);
		Context.Reader->SampleRetailFellowship(Context.BridgeEpoch);
		Context.Reader->SampleRetailTitles(Context.BridgeEpoch);
		Context.Reader->SampleRetailFriends(Context.BridgeEpoch);
		Context.Reader->SampleRetailAllegiance(Context.BridgeEpoch);
		Context.Reader->SampleRetailMagic(Context.BridgeEpoch);
	}
	if (Context.bInWorld && AcDomainSources::UsesCore(EAcStoredDomain::Inventory))
	{
		// The tap publishes inbound records before retail handles them. Sample
		// the mailbox generation first so it cannot confirm an operation whose
		// wire reply arrived just after this frame's drain.
		if (Context.Reader->RefreshRetailInventoryEnvelope(Context.BridgeEpoch))
		{
			// The new sample replaces the prior list. Changes decoded by
			// the upcoming drain may be newer than this sample.
			PendingInventoryOrder.Reset();
			bInventoryDirty = true;
		}
	}
	return Drain();
}

bool UAcMessageShadowDomain::Drain()
{
#if PLATFORM_WINDOWS
	const AcMessageRingHeader* Header = reinterpret_cast<const AcMessageRingHeader*>(Section);
	const uint8* Data = Section + sizeof(AcMessageRingHeader);
	AcMessageRingReader Reader{ReaderCursor, ReaderEpoch, ReaderLaps, ReaderAttached};
	bool bCaughtUp = false;
	for (int32 Index = 0; Index < MaxRecordsPerTick; ++Index)
	{
		const bool bAttaching = !Reader.attached || Reader.epoch != Header->epoch;
		const bool bWrapped = bAttaching && Header->reserve_cursor > AC_MESSAGE_RING_DATA_BYTES;
		AcMessageRecord Record{};
		const int Result = AcMessageRing_ReadNext(Header, Data, &Reader, &Record, Payload.GetData(),
			static_cast<uint32>(Payload.Num()));
		if (bAttaching && Reader.attached)
		{
			ResetShadow();
			bRingIntact = !bWrapped;
			ReaderProducerDrops = 0;
			Stats.PartialAttaches += bWrapped ? 1u : 0u;
		}
		const uint32 ProducerDrops = Header->records_dropped;
		if (Reader.epoch == Header->epoch && ProducerDrops != ReaderProducerDrops)
		{
			Stats.ProducerDrops += ProducerDrops - ReaderProducerDrops;
			ReaderProducerDrops = ProducerDrops;
			ResetShadow();
		}
		if (Result == AC_MESSAGE_READ_RECORD)
		{
			FAcShadowMessageCounts& Counts = Count(Record.direction, Payload.GetData(), Record.payload_bytes);
			if (Record.direction == AC_MESSAGE_DIR_INBOUND)
			{
				Decode(Payload.GetData(), Record.payload_bytes, Record.client_time, Counts);
			}
			else if (Record.direction == AC_MESSAGE_DIR_OUTBOUND)
			{
				DecodePlayerStateAction(Payload.GetData(), Record.payload_bytes);
			}
			continue;
		}
		if (Result == AC_MESSAGE_READ_TOO_LARGE)
		{
			++Stats.TooLarge;
			ResetShadow();
			continue;
		}
		if (Result == AC_MESSAGE_READ_LAPPED)
		{
			ResetShadow();
			continue;
		}
		bCaughtUp = Result == AC_MESSAGE_READ_NONE;
		break;
	}
	ReaderCursor = Reader.cursor;
	ReaderEpoch = Reader.epoch;
	ReaderLaps = Reader.laps;
	ReaderAttached = Reader.attached;
	Stats.Laps = Reader.laps;
	return bCaughtUp;
#else
	return false;
#endif
}

static bool HasTimedEnchantmentUpdate(const AcCore::FMagicCombatEvent& Event, const AcCore::FShadowState& State)
{
	const auto IsTimed = [&State](const AcCore::FPlayerDescriptionEnchantment& Effect)
	{
		return Effect.Duration >= 0.0 && !State.IsCooldownOrVitae(Effect.EnchantmentId);
	};
	using EventType = AcCore::EMagicCombatEventType;
	if (Event.Type == EventType::UpdateEnchantment)
	{
		return IsTimed(std::get<AcCore::FPlayerDescriptionEnchantment>(Event.Payload));
	}
	if (Event.Type == EventType::UpdateMultipleEnchantments)
	{
		for (const AcCore::FPlayerDescriptionEnchantment& Effect :
			std::get<std::vector<AcCore::FPlayerDescriptionEnchantment>>(Event.Payload))
		{
			if (IsTimed(Effect))
			{
				return true;
			}
		}
	}
	return false;
}

void UAcMessageShadowDomain::Decode(const uint8* Bytes, uint32 PayloadBytes, double ReceivedAt,
	FAcShadowMessageCounts& Counts)
{
	AcCore::FInboundMessage Message{};
	const AcCore::EInboundDecode Result = Shadow.Consume(Bytes, PayloadBytes, Message, ReceivedAt);
	if (Result == AcCore::EInboundDecode::Decoded)
	{
		if (AcCore::FPlayerDescription* Description = std::get_if<AcCore::FPlayerDescription>(&Message.Payload))
		{
			PlayerOptionBits = AcCore::GetPlayerOptionBits(Description->Options);
			SpellBarPlayerState.Emplace(MoveTemp(Description->Options));
			SpellBarPlayerId = Shadow.GetPlayerId();
			PendingMagicUpdateMs = AcBridge_ClientClockMs(ReceivedAt);
			bCoreInventorySeeded = true;
			bCharacterDirty = true;
			PendingInventoryOrder.Reset();
			++PlayerDescriptionCount;
		}
		if (const AcCore::FMagicCombatEvent* Magic = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload);
			Magic && (!Message.ObjectId || Message.ObjectId == Shadow.GetPlayerId()))
		{
			if (HasTimedEnchantmentUpdate(*Magic, Shadow))
			{
				PendingMagicUpdateMs = AcBridge_ClientClockMs(ReceivedAt);
			}
			if (Magic->Type == AcCore::EMagicCombatEventType::RemoveSpell && SpellBarPlayerState.IsSet() &&
				SpellBarPlayerId == Shadow.GetPlayerId())
			{
				const uint32 SpellId = std::get<AcCore::FSpellbookChange>(Magic->Payload).SpellId;
				for (int32 Bar = 0; Bar < AcCore::SpellFavoriteBarCount; ++Bar)
				{
					SpellBarPlayerState->RemoveSpellFavorite(Bar, SpellId);
				}
			}
		}
		if (const AcCore::FInventoryEvent* Inventory = std::get_if<AcCore::FInventoryEvent>(&Message.Payload))
		{
			using InventoryEvent = AcCore::EInventoryEventType;
			switch (Inventory->Type)
			{
			case InventoryEvent::PutInContainer:
			{
				const AcCore::FPutInContainerEvent& Put = std::get<AcCore::FPutInContainerEvent>(Inventory->Payload);
				if (Put.Placement.Slot >= 0)
				{
					const FAcInventoryPosition Destination{Put.Placement.ContainerId,
						Put.ContainerProperties ? AC_INVENTORY_SLOT_CONTAINER : AC_INVENTORY_SLOT_ITEM,
						static_cast<uint32>(Put.Placement.Slot)};
					PendingInventoryOrder.Add({Put.Placement.ItemId, TOptional<FAcInventoryPosition>{Destination}});
				}
				break;
			}
			case InventoryEvent::Wield:
				PendingInventoryOrder.Add({std::get<AcCore::FWieldItem>(Inventory->Payload).ItemId, {}});
				break;
			case InventoryEvent::Remove:
			case InventoryEvent::Drop:
				PendingInventoryOrder.Add({std::get<uint32>(Inventory->Payload), {}});
				break;
			case InventoryEvent::ViewContents:
			{
				const AcCore::FContainerContents& Contents = std::get<AcCore::FContainerContents>(Inventory->Payload);
				PendingInventoryOrder.Add({0, {}, Contents.ContainerId});
				uint32 ItemOrdinal = 0;
				uint32 PackOrdinal = 0;
				for (const AcCore::FContentProfile& Item : Contents.Items)
				{
					const bool bIsPack = Item.ContainerProperties != 0;
					const FAcInventoryPosition Destination{Contents.ContainerId,
						bIsPack ? AC_INVENTORY_SLOT_CONTAINER : AC_INVENTORY_SLOT_ITEM,
						bIsPack ? PackOrdinal++ : ItemOrdinal++};
					PendingInventoryOrder.Add({Item.ObjectId, TOptional<FAcInventoryPosition>{Destination}});
				}
				break;
			}
			default:
				break;
			}
		}
		bCharacterDirty |= std::holds_alternative<AcCore::FPrivateQualityUpdate>(Message.Payload) ||
			std::holds_alternative<AcCore::FQualityDelta>(Message.Payload) ||
			std::holds_alternative<AcCore::FMagicCombatEvent>(Message.Payload);
		++Stats.Decoded;
		++Counts.Decoded;
		return;
	}
	const bool bUnknown = Result == AcCore::EInboundDecode::Unknown;
	if (!bUnknown)
	{
		bRingIntact = false;
	}
	++(bUnknown ? Stats.Unknown : Stats.Malformed);
	++(bUnknown ? Counts.Unknown : Counts.Malformed);
	const TCHAR* Status = bUnknown ? TEXT("unknown") : TEXT("malformed");
	const FAcShadowGroup Group{Message.Type.Opcode, Message.Type.Event, Message.ObjectId, FName(Status)};
	if (uint64* Count = Stats.DecodeGaps.Find(Group))
	{
		++*Count;
	}
	else if (Stats.DecodeGaps.Num() < 4096)
	{
		Stats.DecodeGaps.Add(Group, 1);
		UE_LOG(LogAcMessageShadow, Log, TEXT("decode=%s message=0x%04x event=0x%04x object=0x%08x bytes=%u"),
			Status, Group.Opcode, Group.Event, Group.ObjectId, PayloadBytes);
	}
}

bool UAcMessageShadowDomain::ReadCorePlayerOptionBits(uint32 BridgeEpoch, uint32 PlayerId, uint64& OutBits) const
{
	if (!PlayerOptionBridgeEpoch || BridgeEpoch != PlayerOptionBridgeEpoch || PlayerId != SpellBarPlayerId)
	{
		return false;
	}
	OutBits = PlayerOptionBits;
	return true;
}

void UAcMessageShadowDomain::DecodePlayerStateAction(const uint8* Bytes, uint32 PayloadBytes)
{
	if (!SpellBarPlayerState.IsSet() || SpellBarPlayerId != Shadow.GetPlayerId() ||
		PayloadBytes < 12u || ReadU32(Bytes) != GameActionType)
	{
		return;
	}
	AcCore::FGameActionEnvelope Envelope{};
	AcCore::FPlayerStateAction Action;
	if (!AcCore::DecodePlayerStateAction(Bytes, PayloadBytes, Envelope, Action))
	{
		return;
	}
	if (const AcCore::FAddSpellFavorite* Add = std::get_if<AcCore::FAddSpellFavorite>(&Action))
	{
		const int32 Position = Add->Position <= MAX_int32 ? static_cast<int32>(Add->Position) : INDEX_NONE;
		SpellBarPlayerState->AddSpellFavorite(Add->Bar, Add->SpellId, Position);
	}
	else if (const AcCore::FRemoveSpellFavorite* Remove = std::get_if<AcCore::FRemoveSpellFavorite>(&Action))
	{
		SpellBarPlayerState->RemoveSpellFavorite(Remove->Bar, Remove->SpellId);
	}
	else if (AcCore::FPlayerDescriptionOptions* Options = std::get_if<AcCore::FPlayerDescriptionOptions>(&Action))
	{
		PlayerOptionBits = AcCore::GetPlayerOptionBits(*Options);
		SpellBarPlayerState.Emplace(MoveTemp(*Options));
	}
	else if (const AcCore::FPlayerOptionChange* Change = std::get_if<AcCore::FPlayerOptionChange>(&Action))
	{
		PlayerOptionBits = AcCore::ApplyObservedPlayerOption(PlayerOptionBits, *Change);
	}
}

FAcShadowMessageCounts& UAcMessageShadowDomain::Count(uint8 Direction, const uint8* Bytes, uint32 PayloadBytes)
{
	const bool bInbound = Direction == AC_MESSAGE_DIR_INBOUND;
	if (bInbound)
	{
		++Stats.InboundRecords;
		Stats.InboundBytes += PayloadBytes;
	}
	else
	{
		++Stats.OutboundRecords;
		Stats.OutboundBytes += PayloadBytes;
	}
	uint32 Type = 0xFFFFFFFFu;
	uint32 SubType = 0;
	if (PayloadBytes >= 4)
	{
		Type = ReadU32(Bytes);
		if (Type == GameEventType && PayloadBytes >= 16)
		{
			SubType = ReadU32(Bytes + 12);
		}
		else if (Type == GameActionType && PayloadBytes >= 12)
		{
			SubType = ReadU32(Bytes + 8);
		}
	}
	FAcShadowMessageCounts& Counts = Stats.CountsByType.FindOrAdd({Direction, Type, SubType});
	++Counts.Records;
	return Counts;
}

void UAcMessageShadowDomain::LogSummary()
{
	if (Stats.InboundRecords + Stats.OutboundRecords == 0)
	{
		return;
	}
	UE_LOG(LogAcMessageShadow, Log,
		TEXT("raw messages: %llu in, %llu out, %llu decoded, %llu unknown, %llu malformed, %u laps, %u too large, %llu drops, %llu partial attaches"),
		Stats.InboundRecords, Stats.OutboundRecords, Stats.Decoded, Stats.Unknown, Stats.Malformed,
		Stats.Laps, Stats.TooLarge, Stats.ProducerDrops, Stats.PartialAttaches);
	if (UE_LOG_ACTIVE(LogAcMessageShadow, Verbose))
	{
		for (const TPair<FAcShadowMessageType, FAcShadowMessageCounts>& Entry : Stats.CountsByType)
		{
			const FAcShadowMessageType& Type = Entry.Key;
			const FAcShadowMessageCounts& Counts = Entry.Value;
			UE_LOG(LogAcMessageShadow, Verbose,
				TEXT("message totals direction=%u opcode=0x%04x subtype=0x%04x records=%llu decoded=%llu unknown=%llu malformed=%llu"),
				static_cast<uint32>(Type.Direction), Type.Opcode, Type.Subtype, Counts.Records, Counts.Decoded,
				Counts.Unknown, Counts.Malformed);
		}
	}
	Comparison.LogSummary();
}
