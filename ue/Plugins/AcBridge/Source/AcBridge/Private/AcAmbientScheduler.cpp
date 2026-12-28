#include "AcAmbientScheduler.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr TCHAR kFrozenAmbientProfilesSha256[] =
		TEXT("616178315e4b81754a08d157ae7cbfdeb4715c0c907c036a667f93f500d23c90");
	constexpr int32 kTerrainSlots = 32;

	bool ReadInt(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int32& Out)
	{
		double Value = 0.0;
		if (!Object.IsValid() || !Object->TryGetNumberField(Field, Value) || !FMath::IsFinite(Value) ||
			Value < 0.0 || Value > static_cast<double>(MAX_int32) || FMath::FloorToDouble(Value) != Value)
		{
			return false;
		}
		Out = static_cast<int32>(Value);
		return true;
	}

	bool ReadFloat(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, float& Out)
	{
		double Value = 0.0;
		if (!Object.IsValid() || !Object->TryGetNumberField(Field, Value) || !FMath::IsFinite(Value) ||
			Value < -static_cast<double>(MAX_flt) || Value > static_cast<double>(MAX_flt))
		{
			return false;
		}
		Out = static_cast<float>(Value);
		return FMath::IsFinite(Out);
	}

	bool ParseDid(const FString& Text, uint32& Out)
	{
		if (Text.Len() != 10 || !Text.StartsWith(TEXT("0x0A"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		for (int32 Index = 2; Index < Text.Len(); ++Index)
		{
			if (!FChar::IsHexDigit(Text[Index]))
			{
				return false;
			}
		}
		Out = FParse::HexNumber(*Text.Mid(2));
		return (Out & 0xff000000u) == 0x0a000000u;
	}

	bool Fail(FString& OutError, const FString& Message)
	{
		OutError = Message;
		return false;
	}
}

bool FAcAmbientScheduler::LoadFrozenFile(const FString& Path, FString& OutError)
{
	// A reload is fail-closed too: no missing, tampered, or malformed replacement may
	// leave a previously loaded contract available to callers.
	Reset();
	Profiles.Reset();
	TerrainToStb.Reset();
	UniqueSoundDids.Reset();
	DescriptorCount = 0;
	TerrainBindingCount = 0;
	bLoaded = false;

	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		return Fail(OutError, FString::Printf(TEXT("ambient profile manifest is missing: %s"), *Path));
	}
	uint8 Digest[SHA256_DIGEST_LENGTH]{};
	if (SHA256(Bytes.GetData(), static_cast<size_t>(Bytes.Num()), Digest) == nullptr)
	{
		return Fail(OutError, TEXT("ambient profile manifest SHA-256 computation failed"));
	}
	FString ActualHash;
	ActualHash.Reserve(SHA256_DIGEST_LENGTH * 2);
	for (const uint8 Byte : Digest)
	{
		ActualHash += FString::Printf(TEXT("%02x"), Byte);
	}
	if (!ActualHash.Equals(kFrozenAmbientProfilesSha256, ESearchCase::IgnoreCase))
	{
		return Fail(OutError, TEXT("ambient profile manifest SHA-256 does not match the frozen P4 contract"));
	}
	FString Json;
	FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num());
	if (!LoadDocument(Json, OutError))
	{
		return false;
	}
	if (Profiles.Num() != 37 || DescriptorCount != 383 || TerrainBindingCount != 1024 ||
		UniqueSoundDids.Num() != 114)
	{
		Reset();
		Profiles.Reset();
		TerrainToStb.Reset();
		UniqueSoundDids.Reset();
		bLoaded = false;
		return Fail(OutError, TEXT("ambient profile manifest frozen counts disagree"));
	}
	return true;
}

bool FAcAmbientScheduler::LoadDocument(const FString& Json, FString& OutError)
{
	Profiles.Reset();
	TerrainToStb.Reset();
	UniqueSoundDids.Reset();
	DescriptorCount = 0;
	TerrainBindingCount = 0;
	bLoaded = false;

	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid())
	{
		return Fail(OutError, TEXT("ambient profile manifest is not valid JSON"));
	}
	FString Generator;
	FString RegionId;
	int32 SchemaVersion = 0;
	int32 StbSetCount = 0;
	int32 DeclaredDescriptorCount = 0;
	int32 TerrainTypeCount = 0;
	int32 SceneTypeCount = 0;
	int32 DeclaredBindingCount = 0;
	int32 TerrainShift = 0;
	int32 TerrainMask = 0;
	int32 SceneShift = 0;
	int32 SceneMask = 0;
	if (!Root->TryGetStringField(TEXT("generator"), Generator) || Generator != TEXT("datpipe") ||
		!Root->TryGetStringField(TEXT("source_region_id"), RegionId) || RegionId != TEXT("0x13000000") ||
		!ReadInt(Root, TEXT("schema_version"), SchemaVersion) || SchemaVersion != 1 ||
		!ReadInt(Root, TEXT("stb_set_count"), StbSetCount) || StbSetCount <= 0 ||
		!ReadInt(Root, TEXT("descriptor_count"), DeclaredDescriptorCount) ||
		!ReadInt(Root, TEXT("terrain_type_count"), TerrainTypeCount) || TerrainTypeCount <= 0 || TerrainTypeCount > 32 ||
		!ReadInt(Root, TEXT("scene_type_count"), SceneTypeCount) || SceneTypeCount <= 0 ||
		!ReadInt(Root, TEXT("terrain_scene_binding_count"), DeclaredBindingCount) || DeclaredBindingCount <= 0 ||
		!ReadInt(Root, TEXT("terrain_type_shift"), TerrainShift) || TerrainShift != 2 ||
		!ReadInt(Root, TEXT("terrain_type_mask"), TerrainMask) || TerrainMask != 0x1f ||
		!ReadInt(Root, TEXT("scene_slot_shift"), SceneShift) || SceneShift != 11 ||
		!ReadInt(Root, TEXT("scene_slot_mask"), SceneMask) || SceneMask != 0x1f)
	{
		return Fail(OutError, TEXT("ambient profile manifest identity/schema is invalid"));
	}

	const TArray<TSharedPtr<FJsonValue>>* StbSets = nullptr;
	if (!Root->TryGetArrayField(TEXT("stb_sets"), StbSets) || StbSets == nullptr ||
		StbSets->Num() != StbSetCount)
	{
		return Fail(OutError, TEXT("ambient profile STB set count disagrees"));
	}
	Profiles.SetNum(StbSetCount);
	for (int32 StbOrdinal = 0; StbOrdinal < StbSets->Num(); ++StbOrdinal)
	{
		const TSharedPtr<FJsonObject> Stb = (*StbSets)[StbOrdinal]->AsObject();
		int32 StbIndex = 0;
		int32 DeclaredStbDescriptors = 0;
		const TArray<TSharedPtr<FJsonValue>>* AmbientSounds = nullptr;
		if (!ReadInt(Stb, TEXT("stb_index"), StbIndex) || StbIndex != StbOrdinal ||
			!ReadInt(Stb, TEXT("descriptor_count"), DeclaredStbDescriptors) ||
			!Stb->TryGetArrayField(TEXT("ambient_sounds"), AmbientSounds) || AmbientSounds == nullptr ||
			AmbientSounds->Num() != DeclaredStbDescriptors)
		{
			return Fail(OutError, FString::Printf(TEXT("ambient STB %d is malformed"), StbOrdinal));
		}
		FProfile& Profile = Profiles[StbOrdinal];
		Profile.Descriptors.Reserve(AmbientSounds->Num());
		for (int32 DescriptorOrdinal = 0; DescriptorOrdinal < AmbientSounds->Num(); ++DescriptorOrdinal)
		{
			const TSharedPtr<FJsonObject> Source = (*AmbientSounds)[DescriptorOrdinal]->AsObject();
			FDescriptor Descriptor;
			int32 SourceStbIndex = 0;
			int32 SourceDescriptorIndex = 0;
			int32 CandidateCount = 0;
			bool bContinuous = false;
			const TArray<TSharedPtr<FJsonValue>>* Candidates = nullptr;
			if (!ReadInt(Source, TEXT("stb_index"), SourceStbIndex) || SourceStbIndex != StbIndex ||
				!ReadInt(Source, TEXT("descriptor_index"), SourceDescriptorIndex) ||
				SourceDescriptorIndex != DescriptorOrdinal ||
				!ReadFloat(Source, TEXT("volume"), Descriptor.Volume) || Descriptor.Volume < 0.0f ||
				!ReadFloat(Source, TEXT("base_chance"), Descriptor.BaseChance) ||
				Descriptor.BaseChance < 0.0f || Descriptor.BaseChance > 1.0f ||
				!ReadFloat(Source, TEXT("min_rate"), Descriptor.MinRate) || Descriptor.MinRate < 0.0f ||
				!ReadFloat(Source, TEXT("max_rate"), Descriptor.MaxRate) || Descriptor.MaxRate < Descriptor.MinRate ||
				!Source->TryGetBoolField(TEXT("continuous"), bContinuous) ||
				!ReadInt(Source, TEXT("candidate_count"), CandidateCount) || CandidateCount <= 0 ||
				!Source->TryGetArrayField(TEXT("candidates"), Candidates) || Candidates == nullptr ||
				Candidates->Num() != CandidateCount)
			{
				return Fail(OutError, FString::Printf(
					TEXT("ambient descriptor %d/%d is malformed"), StbIndex, DescriptorOrdinal));
			}
			Descriptor.DescriptorIndex = DescriptorOrdinal;
			Descriptor.bContinuous = bContinuous;
			if (Descriptor.bContinuous != (Descriptor.BaseChance == 0.0f))
			{
				return Fail(OutError, TEXT("ambient continuous/base_chance identity disagrees"));
			}
			for (int32 CandidateOrdinal = 0; CandidateOrdinal < Candidates->Num(); ++CandidateOrdinal)
			{
				const TSharedPtr<FJsonObject> CandidateObject = (*Candidates)[CandidateOrdinal]->AsObject();
				FCandidate Candidate;
				FString SoundId;
				int32 CandidateIndex = 0;
				if (!ReadInt(CandidateObject, TEXT("candidate_index"), CandidateIndex) ||
					CandidateIndex != CandidateOrdinal ||
					!CandidateObject->TryGetStringField(TEXT("sound_id"), SoundId) ||
					!ParseDid(SoundId, Candidate.SoundDid) ||
					!ReadFloat(CandidateObject, TEXT("priority"), Candidate.Priority) ||
					Candidate.Priority < 0.0f || Candidate.Priority > 1.0f ||
					!ReadFloat(CandidateObject, TEXT("probability"), Candidate.Probability) ||
					Candidate.Probability < 0.0f || Candidate.Probability > 1.0f ||
					!ReadFloat(CandidateObject, TEXT("volume"), Candidate.Volume) || Candidate.Volume < 0.0f)
				{
					return Fail(OutError, TEXT("ambient candidate is malformed"));
				}
				Descriptor.Candidates.Add(Candidate);
				UniqueSoundDids.Add(Candidate.SoundDid);
			}
			Profile.Descriptors.Add(MoveTemp(Descriptor));
			++DescriptorCount;
		}
	}
	if (DescriptorCount != DeclaredDescriptorCount)
	{
		return Fail(OutError, TEXT("ambient descriptor count disagrees"));
	}

	const TArray<TSharedPtr<FJsonValue>>* Bindings = nullptr;
	if (!Root->TryGetArrayField(TEXT("terrain_scene_bindings"), Bindings) || Bindings == nullptr ||
		Bindings->Num() != DeclaredBindingCount)
	{
		return Fail(OutError, TEXT("ambient terrain binding count disagrees"));
	}
	TerrainToStb.Init(INDEX_NONE, kTerrainSlots * kTerrainSlots);
	for (const TSharedPtr<FJsonValue>& BindingValue : *Bindings)
	{
		const TSharedPtr<FJsonObject> Binding = BindingValue->AsObject();
		int32 TerrainType = 0;
		int32 SceneSlot = 0;
		int32 SceneType = 0;
		bool bHasAmbient = false;
		if (!ReadInt(Binding, TEXT("terrain_type_index"), TerrainType) || TerrainType >= TerrainTypeCount ||
			!ReadInt(Binding, TEXT("scene_slot_index"), SceneSlot) || SceneSlot >= kTerrainSlots ||
			!ReadInt(Binding, TEXT("scene_type_index"), SceneType) || SceneType >= SceneTypeCount ||
			!Binding->TryGetBoolField(TEXT("has_ambient"), bHasAmbient))
		{
			return Fail(OutError, TEXT("ambient terrain binding is malformed"));
		}
		const int32 Key = TerrainType * kTerrainSlots + SceneSlot;
		if (TerrainToStb[Key] != INDEX_NONE)
		{
			return Fail(OutError, TEXT("ambient terrain binding is duplicated"));
		}
		if (bHasAmbient)
		{
			int32 StbIndex = 0;
			if (!ReadInt(Binding, TEXT("stb_index"), StbIndex) || !Profiles.IsValidIndex(StbIndex))
			{
				return Fail(OutError, TEXT("ambient terrain binding references an invalid STB"));
			}
			TerrainToStb[Key] = StbIndex;
		}
		else
		{
			TerrainToStb[Key] = -2;
		}
		++TerrainBindingCount;
	}
	if (TerrainBindingCount != DeclaredBindingCount)
	{
		return Fail(OutError, TEXT("ambient terrain binding denominator disagrees"));
	}

	bLoaded = true;
	Reset();
	OutError.Reset();
	return true;
}

void FAcAmbientScheduler::Reset(uint32 Seed)
{
	RandomState = Seed != 0u ? Seed : 1u;
	CurrentStbIndex = INDEX_NONE;
	for (FProfile& Profile : Profiles)
	{
		for (FDescriptor& Descriptor : Profile.Descriptors)
		{
			Descriptor.NextPlaySeconds = 0.0;
		}
	}
}

int32 FAcAmbientScheduler::ResolveStbIndex(uint16 TerrainWord) const
{
	if (!bLoaded || TerrainToStb.Num() != kTerrainSlots * kTerrainSlots)
	{
		return INDEX_NONE;
	}
	const int32 TerrainType = (TerrainWord >> 2) & 0x1f;
	const int32 SceneSlot = (TerrainWord >> 11) & 0x1f;
	const int32 Value = TerrainToStb[TerrainType * kTerrainSlots + SceneSlot];
	return Value >= 0 ? Value : INDEX_NONE;
}

bool FAcAmbientScheduler::TickTerrain(
	uint16 TerrainWord, double NowSeconds, TArray<FAcAmbientPlayDecision>& Out)
{
	return TickStb(ResolveStbIndex(TerrainWord), NowSeconds, Out);
}

bool FAcAmbientScheduler::IsSettlementSound(uint32 SoundDid)
{
	switch (SoundDid)
	{
	case 0x0A000206u: // a rooster
	case 0x0A00022Bu: // wind chimes
	case 0x0A00022Cu: // a hammer on an anvil
	case 0x0A000230u: // a crowd talking
	case 0x0A000231u: // a crowd talking
	case 0x0A0002F1u: // a crowd talking
	case 0x0A000332u: // a crowd, one of them laughing
	case 0x0A000335u: // a crowd, one of them laughing
	case 0x0A0004C2u: // Timaru's low horn
	case 0x0A0003E9u: // a mechanical sound with creaking wood, in Timaru
	case 0x0A00045Cu: // Tumerok drums, in Timaru and on a few islands' forest floor (STB 24)
		return true;
	default:
		return false;
	}
}

bool FAcAmbientScheduler::HasSettlementSounds(int32 StbIndex) const
{
	return Profiles.IsValidIndex(StbIndex) && Profiles[StbIndex].Descriptors.ContainsByPredicate(
		[](const FDescriptor& Descriptor)
		{
			return Descriptor.Candidates.ContainsByPredicate([](const FCandidate& Candidate)
			{
				return IsSettlementSound(Candidate.SoundDid);
			});
		});
}

bool FAcAmbientScheduler::TickStb(
	int32 StbIndex, double NowSeconds, TArray<FAcAmbientPlayDecision>& Out, bool bSettlementOnly)
{
	Out.Reset();
	if (!bLoaded || !Profiles.IsValidIndex(StbIndex) || !FMath::IsFinite(NowSeconds))
	{
		CurrentStbIndex = INDEX_NONE;
		return false;
	}
	FProfile& Profile = Profiles[StbIndex];
	if (CurrentStbIndex != StbIndex)
	{
		CurrentStbIndex = StbIndex;
		for (FDescriptor& Descriptor : Profile.Descriptors)
		{
			Descriptor.NextPlaySeconds = NowSeconds;
		}
	}

	for (FDescriptor& Descriptor : Profile.Descriptors)
	{
		if (NowSeconds < Descriptor.NextPlaySeconds)
		{
			continue;
		}
		// Continuous records encode the bed cadence in min_rate; max_rate is an
		// intermittent jitter bound. A zero authored intermittent interval means
		// "eligible again on the next scheduler tick", not an invented 50 ms floor.
		const float Interval = Descriptor.bContinuous
			? Descriptor.MinRate
			: FMath::Lerp(Descriptor.MinRate, Descriptor.MaxRate, NextUnit());
		Descriptor.NextPlaySeconds = NowSeconds + static_cast<double>(Interval);
		if (!Descriptor.bContinuous && NextUnit() >= Descriptor.BaseChance)
		{
			continue;
		}
		const FCandidate* Candidate = SelectCandidate(Descriptor);
		if (Candidate == nullptr)
		{
			continue;
		}
		FAcAmbientPlayDecision Decision;
		Decision.SoundDid = Candidate->SoundDid;
		Decision.Volume = Descriptor.Volume * Candidate->Volume;
		Decision.Priority = Candidate->Priority;
		Decision.PlacementAngleUnit = NextUnit();
		Decision.PlacementRadiusUnit = NextUnit();
		Decision.StbIndex = StbIndex;
		Decision.DescriptorIndex = Descriptor.DescriptorIndex;
		Decision.bContinuous = Descriptor.bContinuous;
		if (!bSettlementOnly || IsSettlementSound(Decision.SoundDid))
		{
			Out.Add(Decision);
		}
	}
	return true;
}

bool FAcAmbientScheduler::AuditBehavioralCoverage(
	FAcAmbientBehavioralAudit& Out, FString& OutError)
{
	Out = FAcAmbientBehavioralAudit{};
	if (!bLoaded)
	{
		return Fail(OutError, TEXT("ambient behavioral audit requires a loaded profile"));
	}
	constexpr int32 kAuditIterations = 4096;
	TSet<uint64> RepresentativeKeys;
	for (int32 StbIndex = 0; StbIndex < Profiles.Num(); ++StbIndex)
	{
		Reset(0x50340000u + static_cast<uint32>(StbIndex));
		FProfile& Profile = Profiles[StbIndex];
		TArray<bool> SawPass;
		TArray<bool> SawFail;
		SawPass.Init(false, Profile.Descriptors.Num());
		SawFail.Init(false, Profile.Descriptors.Num());
		float StepSeconds = 1.0f;
		for (const FDescriptor& Descriptor : Profile.Descriptors)
		{
			StepSeconds = FMath::Max(StepSeconds, Descriptor.MaxRate + 1.0f);
		}

		for (int32 Iteration = 0; Iteration < kAuditIterations; ++Iteration)
		{
			const double NowSeconds = static_cast<double>(Iteration) * static_cast<double>(StepSeconds);
			TArray<FAcAmbientPlayDecision> Decisions;
			if (!TickStb(StbIndex, NowSeconds, Decisions))
			{
				return Fail(OutError, TEXT("ambient behavioral audit TickStb failed"));
			}
			TArray<bool> Emitted;
			Emitted.Init(false, Profile.Descriptors.Num());
			for (const FAcAmbientPlayDecision& Decision : Decisions)
			{
				if (Decision.StbIndex != StbIndex || !Profile.Descriptors.IsValidIndex(Decision.DescriptorIndex) ||
					Emitted[Decision.DescriptorIndex] ||
					Decision.PlacementAngleUnit < 0.0f || Decision.PlacementAngleUnit >= 1.0f ||
					Decision.PlacementRadiusUnit < 0.0f || Decision.PlacementRadiusUnit >= 1.0f)
				{
					return Fail(OutError, TEXT("ambient behavioral audit emitted an invalid decision"));
				}
				FDescriptor& Descriptor = Profile.Descriptors[Decision.DescriptorIndex];
				bool bCandidateMatched = false;
				for (const FCandidate& Candidate : Descriptor.Candidates)
				{
					if (Candidate.Probability > 0.0f && Candidate.SoundDid == Decision.SoundDid &&
						FMath::IsNearlyEqual(Candidate.Priority, Decision.Priority) &&
						FMath::IsNearlyEqual(Descriptor.Volume * Candidate.Volume, Decision.Volume))
					{
						bCandidateMatched = true;
						break;
					}
				}
				if (!bCandidateMatched || Decision.bContinuous != Descriptor.bContinuous)
				{
					return Fail(OutError, TEXT("ambient behavioral audit decision disagrees with its descriptor"));
				}
				Emitted[Decision.DescriptorIndex] = true;
				SawPass[Decision.DescriptorIndex] = true;
				const uint64 RepresentativeKey =
					(static_cast<uint64>(static_cast<uint32>(Decision.StbIndex)) << 32) |
					static_cast<uint32>(Decision.DescriptorIndex);
				if (!RepresentativeKeys.Contains(RepresentativeKey))
				{
					RepresentativeKeys.Add(RepresentativeKey);
					Out.RepresentativeDecisions.Add(Decision);
				}
			}

			for (int32 DescriptorIndex = 0; DescriptorIndex < Profile.Descriptors.Num(); ++DescriptorIndex)
			{
				const FDescriptor& Descriptor = Profile.Descriptors[DescriptorIndex];
				const double Interval = Descriptor.NextPlaySeconds - NowSeconds;
				if (Descriptor.bContinuous)
				{
					if (!Emitted[DescriptorIndex] ||
						!FMath::IsNearlyEqual(Interval, static_cast<double>(Descriptor.MinRate)))
					{
						return Fail(OutError, TEXT("ambient continuous cadence behavior disagrees"));
					}
				}
				else
				{
					if (Interval < static_cast<double>(Descriptor.MinRate) - UE_DOUBLE_SMALL_NUMBER ||
						Interval > static_cast<double>(Descriptor.MaxRate) + UE_DOUBLE_SMALL_NUMBER)
					{
						return Fail(OutError, TEXT("ambient intermittent cadence escaped authored min/max"));
					}
					if (!Emitted[DescriptorIndex])
					{
						SawFail[DescriptorIndex] = true;
					}
				}
			}
		}

		for (int32 DescriptorIndex = 0; DescriptorIndex < Profile.Descriptors.Num(); ++DescriptorIndex)
		{
			const FDescriptor& Descriptor = Profile.Descriptors[DescriptorIndex];
			++Out.DescriptorCount;
			if (Descriptor.bContinuous)
			{
				++Out.ContinuousCount;
			}
			else
			{
				++Out.IntermittentCount;
				if (SawPass[DescriptorIndex])
				{
					++Out.ChancePassCovered;
				}
				if (Descriptor.BaseChance < 1.0f)
				{
					++Out.ChanceFailExpected;
					if (SawFail[DescriptorIndex])
					{
						++Out.ChanceFailCovered;
					}
				}
			}
			if (!SawPass[DescriptorIndex])
			{
				return Fail(OutError, TEXT("ambient behavioral audit did not emit every descriptor"));
			}
		}
		++Out.StbCount;
	}
	if (Out.StbCount != Profiles.Num() || Out.DescriptorCount != DescriptorCount ||
		Out.RepresentativeDecisions.Num() != DescriptorCount ||
		Out.ChancePassCovered != Out.IntermittentCount ||
		Out.ChanceFailCovered != Out.ChanceFailExpected)
	{
		return Fail(OutError, TEXT("ambient behavioral audit denominator is incomplete"));
	}
	OutError.Reset();
	return true;
}

float FAcAmbientScheduler::NextUnit()
{
	RandomState = RandomState * 1664525u + 1013904223u;
	return static_cast<float>((RandomState >> 8) & 0x00ffffffu) / 16777216.0f;
}

const FAcAmbientScheduler::FCandidate* FAcAmbientScheduler::SelectCandidate(
	const FDescriptor& Descriptor)
{
	float Total = 0.0f;
	for (const FCandidate& Candidate : Descriptor.Candidates)
	{
		Total += Candidate.Probability;
	}
	if (Descriptor.Candidates.IsEmpty() || Total <= 0.0f)
	{
		return nullptr;
	}
	float Roll = NextUnit() * Total;
	const FCandidate* LastPositive = nullptr;
	for (const FCandidate& Candidate : Descriptor.Candidates)
	{
		if (Candidate.Probability <= 0.0f)
		{
			continue;
		}
		LastPositive = &Candidate;
		if (Roll < Candidate.Probability)
		{
			return &Candidate;
		}
		Roll -= Candidate.Probability;
	}
	return LastPositive;
}
