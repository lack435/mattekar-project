#pragma once

#include "CoreMinimal.h"

/** One due ambience play selected from the frozen ADR 0025 P4 profile contract. */
struct FAcAmbientPlayDecision
{
	uint32 SoundDid = 0;
	float Volume = 0.0f;
	float Priority = 0.0f;
	float PlacementAngleUnit = 0.0f;
	float PlacementRadiusUnit = 0.0f;
	int32 StbIndex = INDEX_NONE;
	int32 DescriptorIndex = INDEX_NONE;
	bool bContinuous = false;
};

/** Runtime-path coverage produced by the compiled P4 proof. */
struct FAcAmbientBehavioralAudit
{
	TArray<FAcAmbientPlayDecision> RepresentativeDecisions;
	int32 StbCount = 0;
	int32 DescriptorCount = 0;
	int32 ContinuousCount = 0;
	int32 IntermittentCount = 0;
	int32 ChancePassCovered = 0;
	int32 ChanceFailExpected = 0;
	int32 ChanceFailCovered = 0;
};

/**
 * Deterministic, world-free scheduler for the retail RegionDesc ambient profiles.
 *
 * The runtime supplies the nearest raw terrain word. Bits 2..6 select the terrain
 * type and bits 11..15 select its scene slot; the frozen mapping resolves that pair
 * to an STB. Continuous descriptors repeat at min_rate. Intermittent descriptors
 * roll their authored base_chance and choose their next interval uniformly in the
 * authored min/max range. Candidate probability and volume remain part of the
 * decision. Geometry placement and playback belong to UAcAudioDomain.
 */
class ACBRIDGE_API FAcAmbientScheduler
{
public:
	/** Load and SHA-256 pin the staged retail manifest. Fails closed on any drift. */
	bool LoadFrozenFile(const FString& Path, FString& OutError);
	/** Parse a structurally complete document. Public for deterministic automation fixtures. */
	bool LoadDocument(const FString& Json, FString& OutError);

	void Reset(uint32 Seed = 0x414d4249u);
	bool TickTerrain(uint16 TerrainWord, double NowSeconds, TArray<FAcAmbientPlayDecision>& Out);
	/** With bSettlementOnly the clocks and draws run as usual, but only settlement sounds come out. */
	bool TickStb(int32 StbIndex, double NowSeconds, TArray<FAcAmbientPlayDecision>& Out, bool bSettlementOnly = false);

	/**
	 * Whether a region ambience wave is the life of a settlement (people, a smithy, chimes, a rooster) rather than
	 * weather or wildlife. Winter's bed replaces every other region wave and keeps these (#10010).
	 */
	static bool IsSettlementSound(uint32 SoundDid);
	bool HasSettlementSounds(int32 StbIndex) const;

	int32 ResolveStbIndex(uint16 TerrainWord) const;
	bool IsLoaded() const { return bLoaded; }
	int32 GetStbSetCount() const { return Profiles.Num(); }
	int32 GetDescriptorCount() const { return DescriptorCount; }
	int32 GetTerrainBindingCount() const { return TerrainBindingCount; }
	int32 GetUniqueWaveCount() const { return UniqueSoundDids.Num(); }
	int32 GetCurrentStbIndex() const { return CurrentStbIndex; }
	const TSet<uint32>& GetSoundDids() const { return UniqueSoundDids; }
	/** Execute every loaded descriptor through TickStb and verify its authored runtime behavior. */
	bool AuditBehavioralCoverage(FAcAmbientBehavioralAudit& Out, FString& OutError);

private:
	struct FCandidate
	{
		uint32 SoundDid = 0;
		float Priority = 0.0f;
		float Probability = 0.0f;
		float Volume = 0.0f;
	};

	struct FDescriptor
	{
		TArray<FCandidate> Candidates;
		float Volume = 0.0f;
		float BaseChance = 0.0f;
		float MinRate = 0.0f;
		float MaxRate = 0.0f;
		double NextPlaySeconds = 0.0;
		int32 DescriptorIndex = INDEX_NONE;
		bool bContinuous = false;
	};

	struct FProfile
	{
		TArray<FDescriptor> Descriptors;
	};

	float NextUnit();
	const FCandidate* SelectCandidate(const FDescriptor& Descriptor);

	TArray<FProfile> Profiles;
	TArray<int32> TerrainToStb;
	TSet<uint32> UniqueSoundDids;
	uint32 RandomState = 0x414d4249u;
	int32 CurrentStbIndex = INDEX_NONE;
	int32 DescriptorCount = 0;
	int32 TerrainBindingCount = 0;
	bool bLoaded = false;
};
