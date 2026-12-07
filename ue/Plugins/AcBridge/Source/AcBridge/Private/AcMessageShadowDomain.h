#pragma once

#include "AcCoreCharacterProjection.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcDomain.h"
#include "AcInventoryOrderChange.h"
#include "AcMessageShadowComparison.h"
#include "AcPhysicsShadowObserver.h"
#include "Containers/Map.h"
#include "AcMessageShadowDomain.generated.h"

class FAcBridgeReader;

struct FAcShadowMessageType
{
	uint8 Direction = 0;
	uint32 Opcode = 0;
	uint32 Subtype = 0;

	bool operator==(const FAcShadowMessageType& Other) const
	{
		return Direction == Other.Direction && Opcode == Other.Opcode && Subtype == Other.Subtype;
	}

	friend uint32 GetTypeHash(const FAcShadowMessageType& Type)
	{
		return HashCombineFast(HashCombineFast(Type.Direction, Type.Opcode), Type.Subtype);
	}
};

struct FAcShadowMessageCounts
{
	uint64 Records = 0;
	uint64 Decoded = 0;
	uint64 Unknown = 0;
	uint64 Malformed = 0;
};

/** What the shadow domain has read from the raw message ring since it attached. */
struct FAcMessageShadowStats
{
	uint64 InboundRecords = 0;
	uint64 OutboundRecords = 0;
	uint64 InboundBytes = 0;
	uint64 OutboundBytes = 0;
	/** Times the reader fell a whole ring behind or met a torn record (records were lost). */
	uint32 Laps = 0;
	/** Records larger than the read buffer, skipped. */
	uint32 TooLarge = 0;
	uint64 ProducerDrops = 0;
	uint64 PartialAttaches = 0;
	uint64 Decoded = 0;
	uint64 Unknown = 0;
	uint64 Malformed = 0;
	TMap<FAcShadowMessageType, FAcShadowMessageCounts> CountsByType;
	TMap<FAcShadowGroup, uint64> DecodeGaps;
};

/**
 * ADR 0059 stage 1: feeds the raw inbound message ring to the native core and compares
 * its model with the bridge channels. Inventory and character projections are ready before UI ticks.
 * It reads only the ring
 * written by the bridge writer the subsystem mirrors (same pid and process creation time). The
 * section stays open across the subsystem's out-of-world transitions, so the reader keeps its place;
 * a new writer that reuses the held section shows up as a new epoch.
 */
UCLASS()
class UAcMessageShadowDomain final : public UAcDomain
{
	GENERATED_BODY()
public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	const FAcMessageShadowStats& GetStats() const { return Stats; }
	/** The core's model of the retail client's session, as the message ring has shown it. */
	const AcCore::FShadowState& GetShadow() const { return Shadow; }
	/** Local player qualities from the backend this world is mirroring. */
	const AcCore::FPlayerDescriptionQualities* FindPlayerQualities(uint32 PlayerId) const;
	TOptional<uint32> ReadRawCharacterSkill(uint32 PlayerId, uint32 SkillId);
	TOptional<float> ReadSkillRaiseProgress(uint32 PlayerId, uint32 SkillId);
	/** Counts the PlayerDescriptions decoded, so a reader sees each new one. */
	uint32 GetPlayerDescriptionCount() const { return PlayerDescriptionCount; }
	bool HasCorePlayerOptions() const { return PlayerOptionBridgeEpoch != 0; }
	bool ReadCorePlayerOptionBits(uint32 BridgeEpoch, uint32 PlayerId, uint64& OutBits) const;

	/** Most records drained per tick; the rest wait for the next tick. */
	static constexpr int32 MaxRecordsPerTick = 4096;
	/** Seconds between attempts to open the section while it is absent. */
	static constexpr double OpenRetrySeconds = 1.0;
	/** Seconds between summary log lines while records arrive. */
	static constexpr double SummarySeconds = 60.0;

private:
	friend struct FAcMessageShadowTestAccess;
	friend struct FAcCoreMagicTestAccess;
	friend class FAcNativeCharacterRawSkillTest;

	/**
	 * Open the valid section (Global, then Local) whose writer is WriterPid with this process creation
	 * time, replacing the held one. False, keeping the held section, when none matches.
	 */
	bool TryOpen(uint32 WriterPid, uint64 WriterStartToken);
	/** Whether the held section names this writer process instance. */
	bool IsHeldBy(uint32 WriterPid, uint64 WriterStartToken) const;
	void Close();
	/** Read up to MaxRecordsPerTick records. Returns true when caught up. */
	bool Drain();
	bool DrainForFrame(const FAcFrameContextV2& Context);
	FAcShadowMessageCounts& Count(uint8 Direction, const uint8* Payload, uint32 PayloadBytes);
	void Decode(const uint8* Bytes, uint32 PayloadBytes, double ReceivedAt, FAcShadowMessageCounts& Counts);
	void DecodePlayerStateAction(const uint8* Bytes, uint32 PayloadBytes);
	void ResetShadow();
	void ObserveInventoryWorldPresence(bool bInWorld);
	void PublishInventory(const FAcFrameContextV2& Context);
	void PublishCharacter(const FAcFrameContextV2& Context);
	bool EnsureCharacterTables();
	void InvalidateCharacter();
	void LogSummary();

	void* MappingHandle = nullptr;
	/** The mapped section (header + data), or a test buffer. */
	const uint8* Section = nullptr;
	bool bOwnsView = false;
	double NextOpenSeconds = 0.0;
	double NextSummarySeconds = 0.0;
	TArray<uint8> Payload;
	FAcMessageShadowStats Stats;
	AcCore::FShadowState Shadow;
	TOptional<AcCore::FPlayerStateActions> SpellBarPlayerState;
	uint64 PlayerOptionBits = 0;
	uint32 PlayerOptionBridgeEpoch = 0;
	TOptional<uint32> PendingMagicUpdateMs;
	uint32 SpellBarPlayerId = 0;
	TArray<FAcInventoryOrderChange> PendingInventoryOrder;
	FAcMessageShadowComparison Comparison;
	FAcPhysicsShadowObserver PhysicsObserver;
	FAcBridgeReader* BridgeReader = nullptr;
	uint64 PublishedDecoded = 0;
	uint32 PublishedEpoch = 0;
	TOptional<FAcCoreCharacterTables> CharacterTables;
	FAcCharacterSnapshotState RetailCharacter;
	uint32 RetailCharacterSequence = 0;
	uint32 PlayerDescriptionCount = 0;
	bool bTriedCharacterTables = false;
	bool bCharacterDirty = true;
	bool bCoreInventorySeeded = false;
	bool bRingIntact = false;
	bool bInventoryDirty = true;
	bool bObservedInWorld = false;
	bool bPhysicsShadowEnabled = false;
	uint32 ConsecutiveOutOfWorldFrames = 0;
	uint32 MatchedWriterPid = 0;
	uint64 MatchedWriterToken = 0;
	uint32 ReaderProducerDrops = 0;
	// AcMessageRingReader's fields (kept here so this header need not include the C contract).
	uint32 ReaderCursor = 0;
	uint32 ReaderEpoch = 0;
	uint32 ReaderLaps = 0;
	uint32 ReaderAttached = 0;
};
