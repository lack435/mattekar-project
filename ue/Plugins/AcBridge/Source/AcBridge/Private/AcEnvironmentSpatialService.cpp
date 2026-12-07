#include "AcEnvironmentSpatialService.h"

#include "Math/UnrealMathUtility.h"
#include "Util/AcFrameMath.h"

static bool IsExteriorLandblockWord(uint32 LandblockWord)
{
	return LandblockWord <= 0xFEFE && ((LandblockWord >> 8) & 0xFF) <= 0xFE &&
		(LandblockWord & 0xFF) <= 0xFE;
}

bool FAcEnvironmentSpatialServiceV1::SameRegistration(
	const FAcEnvironmentSpatialRegistrationV1& Left,
	const FAcEnvironmentSpatialRegistrationV1& Right)
{
	return Left.OwnerId == Right.OwnerId && Left.StableGroupKey == Right.StableGroupKey &&
		Left.LandblockWord == Right.LandblockWord && Left.PlacementCount == Right.PlacementCount &&
		Left.StreamGeneration == Right.StreamGeneration &&
		Left.PresentationGeneration == Right.PresentationGeneration &&
		Left.EnvironmentStateGeneration == Right.EnvironmentStateGeneration &&
		Left.Kind == Right.Kind && Left.ResponseClass == Right.ResponseClass;
}

void FAcEnvironmentSpatialServiceV1::ClearRegistrations()
{
	Status.InvalidatedRegistrationCount += Registrations.Num();
	Registrations.Reset();
	Status.RegisteredGroupCount = 0;
	Status.RegisteredPlacementCount = 0;
}

uint64 FAcEnvironmentSpatialServiceV1::AllocateSerial()
{
	checkf(NextRegistrationSerial != 0,
		TEXT("environment spatial registration serial exhausted"));
	return NextRegistrationSerial++;
}

void FAcEnvironmentSpatialServiceV1::BeginFrame(uint64 EnvironmentStateGeneration,
	int64 PresentationGeneration, bool bAvailable)
{
	Status.MutationsThisFrame = 0;
	Status.QueriesThisFrame = 0;
	ConsumerQueriesThisFrame.Reset();
	const bool bUsable = bAvailable && EnvironmentStateGeneration != 0;
	const bool bGenerationChanged = Status.EnvironmentStateGeneration != EnvironmentStateGeneration ||
		Status.PresentationGeneration != PresentationGeneration;
	if (Status.bAvailable != bUsable || bGenerationChanged)
	{
		ClearRegistrations();
		checkf(Status.ServiceGeneration != MAX_uint64,
			TEXT("environment spatial service generation exhausted"));
		++Status.ServiceGeneration;
	}
	Status.EnvironmentStateGeneration = EnvironmentStateGeneration;
	Status.PresentationGeneration = PresentationGeneration;
	Status.bAvailable = bUsable;
}

bool FAcEnvironmentSpatialServiceV1::WouldAdmitNewGroup(uint32 PlacementCount) const
{
	return Status.RegisteredPlacementCount <= MaxRegisteredPlacements &&
		PlacementCount <= MaxRegisteredPlacements - Status.RegisteredPlacementCount;
}

bool FAcEnvironmentSpatialServiceV1::Register(
	const FAcEnvironmentSpatialRegistrationV1& Registration,
	FAcEnvironmentSpatialRegistrationHandleV1& OutHandle)
{
	OutHandle = {};
	if (!Status.bAvailable)
	{
		++Status.UnavailableRejectCount;
		return false;
	}
	if (Registration.EnvironmentStateGeneration != Status.EnvironmentStateGeneration ||
		Registration.PresentationGeneration != Status.PresentationGeneration)
	{
		++Status.GenerationRejectCount;
		return false;
	}
	if (Registration.OwnerId.IsNone() ||
		Registration.StableGroupKey == 0 || Registration.StreamGeneration == 0 ||
		Registration.PlacementCount == 0 ||
		!IsExteriorLandblockWord(Registration.LandblockWord))
	{
		++Status.InvalidRequestCount;
		return false;
	}
	const FRegistrationKey Key{Registration.OwnerId, Registration.StableGroupKey};
	if (const FRegistrationRecord* Existing = Registrations.Find(Key))
	{
		if (SameRegistration(Existing->Registration, Registration))
		{
			OutHandle = Existing->Handle;
			return true;
		}
		if (Registration.StreamGeneration <= Existing->Registration.StreamGeneration)
		{
			++Status.IdentityConflictRejectCount;
			return false;
		}
		const uint32 PlacementsWithoutExisting = Status.RegisteredPlacementCount -
			Existing->Registration.PlacementCount;
		if (Registration.PlacementCount > MaxRegisteredPlacements - PlacementsWithoutExisting)
		{
			++Status.RegistrationCapRejectCount;
			return false;
		}
		if (Status.MutationsThisFrame >= MaxMutationsPerFrame)
		{
			++Status.MutationBudgetRejectCount;
			return false;
		}
		FRegistrationRecord Replacement;
		Replacement.Registration = Registration;
		Replacement.Handle.OwnerId = Registration.OwnerId;
		Replacement.Handle.StableGroupKey = Registration.StableGroupKey;
		Replacement.Handle.StreamGeneration = Registration.StreamGeneration;
		Replacement.Handle.PresentationGeneration = Registration.PresentationGeneration;
		Replacement.Handle.EnvironmentStateGeneration =
			Registration.EnvironmentStateGeneration;
		Replacement.Handle.RegistrationSerial = AllocateSerial();
		OutHandle = Replacement.Handle;
		Status.RegisteredPlacementCount = PlacementsWithoutExisting +
			Registration.PlacementCount;
		Registrations.Add(Key, MoveTemp(Replacement));
		++Status.MutationsThisFrame;
		++Status.ReplacementCount;
		return true;
	}
	if (!WouldAdmitNewGroup(Registration.PlacementCount))
	{
		++Status.RegistrationCapRejectCount;
		return false;
	}
	if (Status.MutationsThisFrame >= MaxMutationsPerFrame)
	{
		++Status.MutationBudgetRejectCount;
		return false;
	}

	FRegistrationRecord Record;
	Record.Registration = Registration;
	Record.Handle.OwnerId = Registration.OwnerId;
	Record.Handle.StableGroupKey = Registration.StableGroupKey;
	Record.Handle.StreamGeneration = Registration.StreamGeneration;
	Record.Handle.PresentationGeneration = Registration.PresentationGeneration;
	Record.Handle.EnvironmentStateGeneration = Registration.EnvironmentStateGeneration;
	Record.Handle.RegistrationSerial = AllocateSerial();
	OutHandle = Record.Handle;
	Registrations.Add(Key, MoveTemp(Record));
	++Status.MutationsThisFrame;
	Status.RegisteredGroupCount = Registrations.Num();
	Status.RegisteredPlacementCount += Registration.PlacementCount;
	return true;
}

bool FAcEnvironmentSpatialServiceV1::Unregister(
	const FAcEnvironmentSpatialRegistrationHandleV1& Handle)
{
	if (!Handle.IsValid() || !Status.bAvailable ||
		Handle.EnvironmentStateGeneration != Status.EnvironmentStateGeneration ||
		Handle.PresentationGeneration != Status.PresentationGeneration)
	{
		++Status.StaleHandleRejectCount;
		return false;
	}
	const FRegistrationKey Key{Handle.OwnerId, Handle.StableGroupKey};
	FRegistrationRecord* Existing = Registrations.Find(Key);
	if (!Existing || Existing->Handle.StreamGeneration != Handle.StreamGeneration ||
		Existing->Handle.RegistrationSerial != Handle.RegistrationSerial)
	{
		++Status.StaleHandleRejectCount;
		return false;
	}
	if (Status.MutationsThisFrame >= MaxMutationsPerFrame)
	{
		++Status.MutationBudgetRejectCount;
		return false;
	}
	Status.RegisteredPlacementCount -= Existing->Registration.PlacementCount;
	Registrations.Remove(Key);
	++Status.MutationsThisFrame;
	Status.RegisteredGroupCount = Registrations.Num();
	return true;
}

bool FAcEnvironmentSpatialServiceV1::AdmitSemanticQuery(FName OwnerId,
	uint64 EnvironmentStateGeneration)
{
	if (!Status.bAvailable)
	{
		++Status.UnavailableRejectCount;
		return false;
	}
	if (EnvironmentStateGeneration != Status.EnvironmentStateGeneration)
	{
		++Status.GenerationRejectCount;
		return false;
	}
	if (OwnerId.IsNone())
	{
		++Status.InvalidRequestCount;
		return false;
	}
	if (Status.QueriesThisFrame >= MaxQueriesPerFrame)
	{
		++Status.QueryBudgetRejectCount;
		return false;
	}
	uint32& ConsumerCount = ConsumerQueriesThisFrame.FindOrAdd(OwnerId);
	if (ConsumerCount >= MaxQueriesPerConsumerPerFrame)
	{
		++Status.ConsumerQueryBudgetRejectCount;
		return false;
	}
	++ConsumerCount;
	++Status.QueriesThisFrame;
	return true;
}

bool FAcEnvironmentSpatialServiceV1::ResolveAbsoluteSample(const FVector& AbsoluteWorldCm,
	uint32& OutLandblockWord, FVector& OutAcLocalOrigin)
{
	OutLandblockWord = 0;
	OutAcLocalOrigin = FVector::ZeroVector;
	if (!FMath::IsFinite(AbsoluteWorldCm.X) || !FMath::IsFinite(AbsoluteWorldCm.Y) ||
		!FMath::IsFinite(AbsoluteWorldCm.Z))
	{
		return false;
	}
	const double AcToUeScale = static_cast<double>(AcUtil::AcToUe);
	const double LandblockMeters = static_cast<double>(AcUtil::AcLandblockMeters);
	const double AcX = AbsoluteWorldCm.X / AcToUeScale;
	const double AcY = -AbsoluteWorldCm.Y / AcToUeScale;
	const double WorldExtent = static_cast<double>(AcUtil::AcExteriorLandblockCount) *
		LandblockMeters;
	if (AcX < 0.0 || AcX >= WorldExtent || AcY < 0.0 || AcY >= WorldExtent)
	{
		return false;
	}
	const int32 BlockX = FMath::FloorToInt(AcX / LandblockMeters);
	const int32 BlockY = FMath::FloorToInt(AcY / LandblockMeters);
	OutLandblockWord = (static_cast<uint32>(BlockX) << 8) | static_cast<uint32>(BlockY);
	OutAcLocalOrigin = FVector(
		AcX - static_cast<double>(BlockX) * LandblockMeters,
		AcY - static_cast<double>(BlockY) * LandblockMeters,
		AbsoluteWorldCm.Z / AcToUeScale);
	return true;
}
