#include "AcBiomeSurfaceResponse.h"

#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr ANSICHAR ArtifactIdentityDomain[] = "MattekarBiomeResponseArtifactV1";
	constexpr ANSICHAR GroupKeyDomain[] = "MattekarBiomeResponseGroupV1";
	constexpr float HistoryBuildPerSecond = 0.24f;
	constexpr float HistoryMeltPerSecond = 0.045f;
	constexpr float StampLifetimeSeconds = 0.65f;
	constexpr float MaxContactSweepCm = 600.0f;
	constexpr float MaxWindMagnitude = 1.0f;

	bool SameDigest(const FAcBiomeDigest& A, const FAcBiomeDigest& B)
	{
		return A == B;
	}
}

FAcBiomeDigest AcMakeBiomeResponseArtifactIdentity(
	const FAcBiomeArtifactIdentities& Identities, const FAcBiomeDigest& DynamicBoundsIdentity,
	const FString& ProviderCandidateIdentity)
{
	SHA256_CTX Context;
	SHA256_Init(&Context);
	SHA256_Update(&Context, ArtifactIdentityDomain, sizeof(ArtifactIdentityDomain));
	for (const FAcBiomeDigest* Digest : {
		&Identities.Source, &Identities.Input, &Identities.Registry, &Identities.Bounds,
		&Identities.Water, &Identities.Exclusion, &Identities.Classifier, &Identities.Recipe,
		&Identities.Producer, &DynamicBoundsIdentity})
	{
		SHA256_Update(&Context, Digest->Bytes.GetData(), Digest->Bytes.Num());
	}
	// ProviderCandidateIdentity is ADR 0028's SHA-256 identity over the semantic
	// candidate, Local PackContentId, and dependency closure. Binding it here makes
	// the ADR 0030 artifact tuple expire history when the accepted pack changes.
	FTCHARToUTF8 ProviderUtf8(*ProviderCandidateIdentity);
	const uint32 ProviderBytes = static_cast<uint32>(ProviderUtf8.Length());
	SHA256_Update(&Context, &ProviderBytes, sizeof(ProviderBytes));
	if (ProviderBytes != 0)
	{
		SHA256_Update(&Context, ProviderUtf8.Get(), ProviderBytes);
	}
	FAcBiomeDigest Result;
	SHA256_Final(Result.Bytes.GetData(), &Context);
	return Result;
}

uint64 AcMakeBiomeResponseGroupKey(uint32 Landblock, const FAcBiomeDigest& ZoneId,
	EAcBiomeDressingLayer Layer, const FString& SpeciesSemanticTarget,
	EAcBiomeResponseClass ResponseClass)
{
	SHA256_CTX Context;
	SHA256_Init(&Context);
	SHA256_Update(&Context, GroupKeyDomain, sizeof(GroupKeyDomain));
	SHA256_Update(&Context, &Landblock, sizeof(Landblock));
	SHA256_Update(&Context, ZoneId.Bytes.GetData(), ZoneId.Bytes.Num());
	const uint8 LayerByte = static_cast<uint8>(Layer);
	const uint8 ResponseByte = static_cast<uint8>(ResponseClass);
	SHA256_Update(&Context, &LayerByte, sizeof(LayerByte));
	SHA256_Update(&Context, &ResponseByte, sizeof(ResponseByte));
	FTCHARToUTF8 SpeciesUtf8(*SpeciesSemanticTarget);
	SHA256_Update(&Context, SpeciesUtf8.Get(), SpeciesUtf8.Length());
	FAcBiomeDigest Digest;
	SHA256_Final(Digest.Bytes.GetData(), &Context);
	uint64 Result = 0;
	for (int32 Byte = 0; Byte < 8; ++Byte)
	{
		Result |= static_cast<uint64>(Digest.Bytes[Byte]) << (Byte * 8);
	}
	return Result != 0 ? Result : 0xB10E000000000001ull;
}

bool FAcBiomeSurfaceResponseRegistryV1::SameIdentity(
	const FAcBiomeDigest& A, const FAcBiomeDigest& B)
{
	return SameDigest(A, B);
}

bool FAcBiomeSurfaceResponseRegistryV1::IsCanonicalPlacementTable(
	const TArray<FAcBiomeDigest>& Keys)
{
	if (Keys.IsEmpty()) { return false; }
	for (int32 Index = 0; Index < Keys.Num(); ++Index)
	{
		if (Keys[Index].IsZero() || (Index > 0 && !(Keys[Index - 1] < Keys[Index])))
		{
			return false;
		}
	}
	return true;
}

float FAcBiomeSurfaceResponseRegistryV1::AdvanceHistory(float Current, float Target, float Dt)
{
	Current = FMath::Clamp(Current, 0.0f, 1.0f);
	Target = FMath::Clamp(Target, 0.0f, 1.0f);
	const float Rate = Target >= Current ? HistoryBuildPerSecond : HistoryMeltPerSecond;
	return FMath::FInterpConstantTo(Current, Target, FMath::Max(Dt, 0.0f), Rate);
}

void FAcBiomeSurfaceResponseRegistryV1::BeginArtifact(
	const FAcBiomeArtifactGenerationV2& Artifact)
{
	if (!Artifact.IsValid())
	{
		ResetWorld();
		return;
	}
	const bool bChanged = !SameIdentity(ActiveArtifact.Identity, Artifact.Identity) ||
		!SameIdentity(ActiveArtifact.TownWearIdentity, Artifact.TownWearIdentity);
	ReleaseRegistrations();
	ActiveArtifact = Artifact;
	if (bChanged)
	{
		MicroHistory.Reset();
		MesoHistory.Reset();
	}
	RefreshCounts();
}

void FAcBiomeSurfaceResponseRegistryV1::AdvanceRuntimeGeneration(uint64 RuntimeGeneration)
{
	if (ActiveArtifact.IsValid() && RuntimeGeneration != 0)
	{
		ActiveArtifact.RuntimeGeneration = RuntimeGeneration;
	}
}

void FAcBiomeSurfaceResponseRegistryV1::BeginEnvironment(
	int64 PresentationGeneration, uint64 EnvironmentStateGeneration)
{
	if (ActivePresentationGeneration == PresentationGeneration &&
		ActiveEnvironmentStateGeneration == EnvironmentStateGeneration)
	{
		return;
	}
	Status.GenerationInvalidationCount += Registrations.Num();
	Registrations.Reset();
	ActivePresentationGeneration = PresentationGeneration;
	ActiveEnvironmentStateGeneration = EnvironmentStateGeneration;
	RefreshCounts();
}

bool FAcBiomeSurfaceResponseRegistryV1::Register(
	const FBiomeSurfaceResponseRegistrationV1& Registration,
	FBiomeSurfaceResponseHandleV1& OutHandle, FString& OutError)
{
	OutHandle = {};
	OutError.Reset();
	if (!ActiveArtifact.IsValid() ||
		!SameIdentity(Registration.Artifact.Identity, ActiveArtifact.Identity) ||
		!SameIdentity(Registration.Artifact.TownWearIdentity, ActiveArtifact.TownWearIdentity) ||
		Registration.Artifact.RuntimeGeneration != ActiveArtifact.RuntimeGeneration ||
		Registration.StableGroupKey == 0 || Registration.StreamGeneration == 0 ||
		Registration.EnvironmentStateGeneration == 0 ||
		Registration.PresentationGeneration != ActivePresentationGeneration ||
		Registration.EnvironmentStateGeneration != ActiveEnvironmentStateGeneration ||
		Registration.CustomDataFloatCount != CustomDataSchemaFloats ||
		Registration.LandblockWord > 0xFEFE ||
		!IsCanonicalPlacementTable(Registration.PlacementKeys))
	{
		++Status.InvalidRegisterRejectCount;
		OutError = TEXT("invalid or stale ACBD-HISM-v1 registration");
		return false;
	}
	if (Registrations.Contains(Registration.StableGroupKey))
	{
		++Status.DuplicateRegisterRejectCount;
		OutError = TEXT("duplicate biome response group key");
		return false;
	}
	if (Registrations.Num() >= static_cast<int32>(MaxRegisteredGroups) ||
		Registration.PlacementKeys.Num() >
			static_cast<int32>(MaxRegisteredPlacements - Status.RegisteredPlacementCount))
	{
		++Status.RegistrationCapRejectCount;
		OutError = TEXT("biome response registration cap exceeded");
		return false;
	}

	FRegistrationRecord Record;
	Record.Registration = Registration;
	Record.Handle.ArtifactIdentity = Registration.Artifact.Identity;
	Record.Handle.StableGroupKey = Registration.StableGroupKey;
	Record.Handle.StreamGeneration = Registration.StreamGeneration;
	Record.Handle.PresentationGeneration = Registration.PresentationGeneration;
	Record.Handle.EnvironmentStateGeneration = Registration.EnvironmentStateGeneration;
	Record.Handle.RegistrationSerial = NextRegistrationSerial++;
	checkf(NextRegistrationSerial != 0, TEXT("biome response registration serial exhausted"));
	OutHandle = Record.Handle;
	Registrations.Add(Registration.StableGroupKey, MoveTemp(Record));
	Status.RegisteredPlacementCount += Registration.PlacementKeys.Num();

	if (Registration.ResponseClass == EAcBiomeResponseClass::MicroAggregate &&
		!MicroHistory.Contains(Registration.StableGroupKey))
	{
		if (MicroHistory.Num() >= static_cast<int32>(MaxMicroHistoryGroups))
		{
			uint64 Largest = 0;
			for (const TPair<uint64, FHistoryRecord>& Pair : MicroHistory)
			{
				Largest = FMath::Max(Largest, Pair.Key);
			}
			if (Registration.StableGroupKey < Largest)
			{
				if (FRegistrationRecord* Evicted = Registrations.Find(Largest))
				{
					Evicted->EvictedMicroHistory01 = MicroHistory.FindChecked(Largest).History01;
					Evicted->bMicroHistoryEvicted = true;
				}
				MicroHistory.Remove(Largest);
				MicroHistory.Add(Registration.StableGroupKey);
			}
			else if (FRegistrationRecord* Rejected =
				Registrations.Find(Registration.StableGroupKey))
			{
				Rejected->bMicroHistoryEvicted = true;
			}
			++Status.MicroHistoryEvictionCount;
		}
		else
		{
			MicroHistory.Add(Registration.StableGroupKey);
		}
	}
	else if (Registration.ResponseClass == EAcBiomeResponseClass::MesoPlacement)
	{
		for (const FAcBiomeDigest& Key : Registration.PlacementKeys)
		{
			if (MesoHistory.Contains(Key)) { continue; }
			if (MesoHistory.Num() >= static_cast<int32>(MaxMesoHistoryPlacements))
			{
				++Status.MesoHistoryFallbackCount;
				continue;
			}
			MesoHistory.Add(Key);
		}
	}
	RefreshTableCounts();
	return true;
}

bool FAcBiomeSurfaceResponseRegistryV1::Resolve(
	const FBiomeSurfaceResponseHandleV1& Handle,
	const FRegistrationRecord*& OutRecord) const
{
	OutRecord = Registrations.Find(Handle.StableGroupKey);
	return OutRecord != nullptr && Handle.IsValid() &&
		OutRecord->Handle.RegistrationSerial == Handle.RegistrationSerial &&
		OutRecord->Handle.StreamGeneration == Handle.StreamGeneration &&
		OutRecord->Handle.PresentationGeneration == Handle.PresentationGeneration &&
		OutRecord->Handle.EnvironmentStateGeneration == Handle.EnvironmentStateGeneration &&
		SameIdentity(OutRecord->Handle.ArtifactIdentity, Handle.ArtifactIdentity);
}

bool FAcBiomeSurfaceResponseRegistryV1::Unregister(
	const FBiomeSurfaceResponseHandleV1& Handle)
{
	const FRegistrationRecord* Record = nullptr;
	if (!Resolve(Handle, Record))
	{
		++Status.StaleUnregisterRejectCount;
		return false;
	}
	Status.RegisteredPlacementCount -= Record->Registration.PlacementKeys.Num();
	Registrations.Remove(Handle.StableGroupKey);
	RefreshTableCounts();
	return true;
}

void FAcBiomeSurfaceResponseRegistryV1::ReleaseRegistrations()
{
	Registrations.Reset();
	RefreshCounts();
}

void FAcBiomeSurfaceResponseRegistryV1::ResetWorld()
{
	Registrations.Reset();
	MicroHistory.Reset();
	MesoHistory.Reset();
	ActiveArtifact = {};
	ActivePresentationGeneration = 0;
	ActiveEnvironmentStateGeneration = 0;
	RefreshCounts();
}

bool FAcBiomeSurfaceResponseRegistryV1::AdvanceMicroHistory(
	const FBiomeSurfaceResponseHandleV1& Handle, float Target01, float Dt,
	float& OutHistory01)
{
	const FRegistrationRecord* Record = nullptr;
	if (!Resolve(Handle, Record) ||
		Record->Registration.ResponseClass != EAcBiomeResponseClass::MicroAggregate)
	{
		return false;
	}
	FHistoryRecord* History = MicroHistory.Find(Handle.StableGroupKey);
	if (History == nullptr)
	{
		FRegistrationRecord* Evicted = Registrations.Find(Handle.StableGroupKey);
		if (!Evicted || !Evicted->bMicroHistoryEvicted) { return false; }
		Evicted->EvictedMicroHistory01 = AdvanceHistory(
			Evicted->EvictedMicroHistory01, 0.0f, Dt);
		OutHistory01 = Evicted->EvictedMicroHistory01;
		return true;
	}
	History->History01 = AdvanceHistory(History->History01, Target01, Dt);
	OutHistory01 = History->History01;
	return true;
}

bool FAcBiomeSurfaceResponseRegistryV1::AdvanceMesoHistory(
	const FBiomeSurfaceResponseHandleV1& Handle, const FAcBiomeDigest& PlacementKey,
	float Target01, float Dt, float& OutHistory01, bool& bOutAggregateFallback)
{
	bOutAggregateFallback = false;
	const FRegistrationRecord* Record = nullptr;
	if (!Resolve(Handle, Record) ||
		Record->Registration.ResponseClass != EAcBiomeResponseClass::MesoPlacement ||
		!Record->Registration.PlacementKeys.Contains(PlacementKey))
	{
		return false;
	}
	FHistoryRecord* History = MesoHistory.Find(PlacementKey);
	if (History == nullptr)
	{
		bOutAggregateFallback = true;
		OutHistory01 = FMath::Clamp(Target01, 0.0f, 1.0f);
		return true;
	}
	History->History01 = AdvanceHistory(History->History01, Target01, Dt);
	OutHistory01 = History->History01;
	return true;
}

void FAcBiomeSurfaceResponseRegistryV1::RefreshCounts()
{
	Status.RegisteredPlacementCount = 0;
	for (const TPair<uint64, FRegistrationRecord>& Pair : Registrations)
	{
		Status.RegisteredPlacementCount += Pair.Value.Registration.PlacementKeys.Num();
	}
	RefreshTableCounts();
}

void FAcBiomeSurfaceResponseRegistryV1::RefreshTableCounts()
{
	Status.RegisteredGroupCount = Registrations.Num();
	Status.MicroHistoryCount = MicroHistory.Num();
	Status.MesoHistoryCount = MesoHistory.Num();
}

void FAcBiomeDeformationFieldV1::AdvanceEpoch()
{
	checkf(FieldEpoch != MAX_uint64, TEXT("biome deformation field epoch exhausted"));
	++FieldEpoch;
	Stamps.Reset();
}

void FAcBiomeDeformationFieldV1::Reset()
{
	Wind = FVector2D::ZeroVector;
	ActiveSourceEpoch = {};
	ActiveWorldEpoch = 0;
	ConsumedContactGeneration = 0;
	bReduced = false;
	bWasValid = false;
	AdvanceEpoch();
}

void FAcBiomeDeformationFieldV1::Update(
	const FAcEnvironmentPresentationState& Environment,
	const FAcEnvironmentContactFrame& Contacts, bool bReducedMotion, float Dt)
{
	const bool bEnvironmentEdge = ActiveWorldEpoch != Environment.WorldEpoch ||
		(ActiveSourceEpoch.IsValid() && Contacts.SourceEpoch.IsValid() &&
			!(ActiveSourceEpoch == Contacts.SourceEpoch));
	const bool bValid = Contacts.bValid && Environment.bValid && Environment.bWeatherValid;
	if (bEnvironmentEdge || Contacts.bDiscontinuity || bWasValid != bValid ||
		bReduced != bReducedMotion)
	{
		AdvanceEpoch();
	}
	ActiveWorldEpoch = Environment.WorldEpoch;
	ActiveSourceEpoch = Contacts.SourceEpoch;
	ConsumedContactGeneration = Contacts.ContactGeneration;
	bReduced = bReducedMotion;
	bWasValid = bValid;
	Wind = bReducedMotion ? FVector2D::ZeroVector :
		Environment.SurfaceWind.GetClampedToMaxSize(MaxWindMagnitude);

	for (FAcBiomeDeformationStampV1& Stamp : Stamps)
	{
		Stamp.RemainingSeconds -= FMath::Max(Dt, 0.0f);
		Stamp.Strength01 = FMath::Clamp(
			Stamp.RemainingSeconds / StampLifetimeSeconds, 0.0f, 1.0f);
	}
	Stamps.RemoveAllSwap([](const FAcBiomeDeformationStampV1& Stamp)
	{
		return Stamp.RemainingSeconds <= 0.0f;
	});
	if (bReducedMotion || !bValid || Contacts.bDiscontinuity) { return; }

	TArray<const FAcEnvironmentMoverContactV1*> Ordered;
	for (const FAcEnvironmentMoverContactV1& Contact : Contacts.Movers)
	{
		if (Contact.bHasSweep && Contact.Confidence != EAcEnvironmentContactConfidenceV1::Invalid &&
			FVector::Dist(Contact.StartAbsoluteCm, Contact.EndAbsoluteCm) <= MaxContactSweepCm)
		{
			Ordered.Add(&Contact);
		}
	}
	Ordered.Sort([](const FAcEnvironmentMoverContactV1& A,
		const FAcEnvironmentMoverContactV1& B)
	{
		if (A.MoverClass != B.MoverClass)
		{
			return A.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody;
		}
		return A.SourceObjectId < B.SourceObjectId;
	});
	uint32 PlayerCount = 0;
	uint32 CreatureCount = 0;
	for (const FAcEnvironmentMoverContactV1* Contact : Ordered)
	{
		const bool bPlayer = Contact->MoverClass == EAcEnvironmentMoverClassV1::PlayerBody;
		uint32& Count = bPlayer ? PlayerCount : CreatureCount;
		const uint32 Cap = bPlayer ? MaxPlayerStampsPerFrame : MaxCreatureStampsPerFrame;
		if (Count >= Cap) { continue; }
		++Count;
		FAcBiomeDeformationStampV1 Stamp;
		Stamp.SourceObjectId = Contact->SourceObjectId;
		Stamp.ObjectEpoch = Contact->ObjectEpoch;
		Stamp.CenterAbsoluteCm = Contact->EndAbsoluteCm;
		Stamp.Direction = (Contact->EndAbsoluteCm - Contact->StartAbsoluteCm).GetSafeNormal();
		Stamp.RadiusCm = FMath::Clamp(Contact->RadiusCm * 1.35f, 25.0f, 240.0f);
		Stamp.Strength01 = 1.0f;
		Stamp.RemainingSeconds = StampLifetimeSeconds;
		Stamp.bPlayer = bPlayer;
		const int32 Existing = Stamps.IndexOfByPredicate([&Stamp](
			const FAcBiomeDeformationStampV1& Candidate)
		{
			return Candidate.SourceObjectId == Stamp.SourceObjectId &&
				Candidate.ObjectEpoch == Stamp.ObjectEpoch;
		});
		if (Existing != INDEX_NONE) { Stamps[Existing] = Stamp; }
		else { Stamps.Add(Stamp); }
	}
	Stamps.Sort([](const FAcBiomeDeformationStampV1& A,
		const FAcBiomeDeformationStampV1& B)
	{
		if (A.bPlayer != B.bPlayer) { return A.bPlayer; }
		if (!FMath::IsNearlyEqual(A.Strength01, B.Strength01))
		{
			return A.Strength01 > B.Strength01;
		}
		return A.SourceObjectId < B.SourceObjectId;
	});
	if (Stamps.Num() > static_cast<int32>(MaxRetainedStamps))
	{
		Stamps.SetNum(MaxRetainedStamps, EAllowShrinking::No);
	}
}

void FAcBiomeDeformationFieldV1::GetShaderStamps(
	TArray<FAcBiomeDeformationStampV1>& Out) const
{
	Out = Stamps;
	if (Out.Num() > static_cast<int32>(MaxShaderStamps))
	{
		Out.SetNum(MaxShaderStamps, EAllowShrinking::No);
	}
}
