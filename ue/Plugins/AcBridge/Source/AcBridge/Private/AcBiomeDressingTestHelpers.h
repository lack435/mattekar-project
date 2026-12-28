#pragma once

#include "AcBiomeDressingDomain.h"
#include "AcFrameContext.h"
#include "AcPresentationFrame.h"
#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

class FAutomationTestBase;
class UAcTeleportGate;
class UWorld;

// Fakes and byte helpers shared by the split biome dressing automation tests
// (AcBiomeDressing*Tests.cpp). Test-only; compiled out of shipping builds.
namespace AcBiomeDressingTestsPrivate
{
class FBiomeTestPresentationProvider final : public IAcPresentationFrameProvider
{
public:
	void Publish(FAcCoherentPresentationFrameV1 InFrame)
	{
		Frame = MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>(MoveTemp(InFrame));
		FWorldPresentationContextV1 Context;
		Context.SourceEpoch = Frame->SourceEpoch;
		Context.SourceFrameIndex = Frame->SourceFrameIndex;
		Context.bCoherent = Frame->bCoherent;
		Context.bInWorld = Frame->bInWorld;
		WorldContext = MakeShared<FWorldPresentationContextV1, ESPMode::ThreadSafe>(
			MoveTemp(Context));
	}

	TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>
		GetPresentationFrame() const override
	{
		return Frame;
	}

	TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe>
		GetWorldPresentationContext() const override
	{
		return WorldContext;
	}

private:
	TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame;
	TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> WorldContext;
};

inline uint64 ReadTestU64(const uint8* Data)
{
	uint64 Value = 0;
	for (int32 Byte = 0; Byte < 8; ++Byte)
	{
		Value |= static_cast<uint64>(Data[Byte]) << (Byte * 8);
	}
	return Value;
}

inline uint32 ReadTestU32(const uint8* Data)
{
	return static_cast<uint32>(Data[0]) |
		(static_cast<uint32>(Data[1]) << 8) |
		(static_cast<uint32>(Data[2]) << 16) |
		(static_cast<uint32>(Data[3]) << 24);
}

inline void WriteTestU32(uint8* Data, uint32 Value)
{
	for (int32 Byte = 0; Byte < 4; ++Byte)
	{
		Data[Byte] = static_cast<uint8>(Value >> (Byte * 8));
	}
}

// Domain build, stream and quality phases of Mattekar.Biome.P1BStaticRuntime;
// defined in AcBiomeDressingDomainRuntimeTests.cpp.
void CheckBuildAndCull(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain, const FAcFrameContextV2& Context,
	UWorld* World, const FAcBiomeDressingBlock* Complete,
	FBiomeTestPresentationProvider& PresentationProvider, FAcCoherentPresentationFrameV1& Presentation,
	TOptional<FVector>& AbsoluteMesoLocationBeforeRebase);

void CheckStreamOutAndRebuild(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain, const FAcFrameContextV2& Context,
	UWorld* World, const TOptional<FVector>& AbsoluteMesoLocationBeforeRebase);

// CoveringGate hides the world.
void CheckCoveredArrival(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain, const FAcFrameContextV2& Context,
	UAcTeleportGate* CoveringGate);

void CheckResponseTablePressure(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain, const FAcFrameContextV2& Context);

void CheckQualityAndOwnership(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain,
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe>& Prepared,
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& DynamicBounds,
	const TArray<FAcBiomeSpeciesBinding>& Bindings, const FAcFrameContextV2& Context);
}

#endif
