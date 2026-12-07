#include "AcEnvironmentInteractionDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWeatherDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvironmentDemandLeaseTest,
	"Mattekar.Environment.P1.DemandLeaseIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEnvironmentDemandLeaseTest::RunTest(const FString& Parameters)
{
	UAcEnvironmentInteractionDomain* Domain = NewObject<UAcEnvironmentInteractionDomain>();
	FEnvironmentContactDemandV1 Demand;
	Demand.bPrecisePlayerFeetKnees = true;
	Demand.bCreatureBodySweeps = true;
	Demand.CreatureRadiusCm = 54400.0f;
	Demand.CreatureCount = 24;
	const FEnvironmentContactDemandLeaseV1 First = Domain->AcquireDemand(TEXT("snow"), Demand);
	TestTrue(TEXT("first lease is valid"), First.IsValid());
	const FEnvironmentContactDemandLeaseV1 Replacement =
		Domain->AcquireDemand(TEXT("snow"), Demand);
	TestTrue(TEXT("replacement gets a new serial"), Replacement.LeaseSerial != First.LeaseSerial);
	TestFalse(TEXT("stale release rejects"), Domain->ReleaseDemand(First));
	TestTrue(TEXT("current release succeeds"), Domain->ReleaseDemand(Replacement));
	TestTrue(TEXT("release is idempotent"), Domain->ReleaseDemand(Replacement));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterRainRouteCursorTest,
	"Mattekar.Environment.P1.WaterRainRouteExactlyOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterRainRouteCursorTest::RunTest(const FString& Parameters)
{
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("water"), TEXT("p0"),
		TEXT("contracts_v1")));
	TArray<uint8> Acwb;
	TArray<uint8> Acwt;
	TArray<uint8> Acwm;
	TestTrue(TEXT("ACWB fixture loads"), FFileHelper::LoadFileToArray(
		Acwb, *FPaths::Combine(FixtureDirectory, TEXT("water_index.acwb"))));
	TestTrue(TEXT("ACWT fixture loads"), FFileHelper::LoadFileToArray(
		Acwt, *FPaths::Combine(FixtureDirectory, TEXT("water_tiles.acwt"))));
	TestTrue(TEXT("ACWM fixture loads"), FFileHelper::LoadFileToArray(
		Acwm, *FPaths::Combine(FixtureDirectory, TEXT("water_masks.acwm"))));
	FString Error;
	const TSharedPtr<const FAcWaterArtifactPair, ESPMode::ThreadSafe> Index =
		FAcWaterArtifactPair::Parse(Acwb, Acwt, Error);
	TestTrue(TEXT("validated ACWB index is available"), Index.IsValid());
	if (!Index) { return false; }
	const TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> Masks =
		FAcWaterMaskArtifact::Parse(*Index, Acwm, Error);
	TestTrue(TEXT("ACWM binds to the validated ownership regions"), Masks.IsValid());
	if (!Masks) { return false; }
	TestTrue(TEXT("fixture exposes at least one ownership region"),
		!Index->GetOwnershipRegions().IsEmpty());
	if (Index->GetOwnershipRegions().IsEmpty()) { return false; }
	const FAcWaterOwnershipRegionV1& Region = Index->GetOwnershipRegions()[0];
	FVector ManagedPosition = FVector::ZeroVector;
	bool bFoundManagedPosition = false;
	for (int32 BlockX = 0; BlockX <= 0xfe && !bFoundManagedPosition; ++BlockX)
	{
		for (int32 BlockY = 0; BlockY <= 0xfe; ++BlockY)
		{
			const FVector Candidate(
				BlockX * 19200.0 + 9600.0, -(BlockY * 19200.0 + 9600.0), 0.0);
			FAcWaterDigest Resolved;
			if (Masks->ResolveOwnershipRegion(Candidate, Resolved) &&
				Resolved == Region.RegionId)
			{
				ManagedPosition = Candidate;
				bFoundManagedPosition = true;
				break;
			}
		}
	}
	TestTrue(TEXT("fixture exposes managed water for the selected ACWM region"),
		bFoundManagedPosition);
	if (!bFoundManagedPosition) { return false; }

	UAcSurfaceResponseDomain* Domain = NewObject<UAcSurfaceResponseDomain>();
	TestTrue(TEXT("validated ACWM activates every Classic ownership route"),
		Domain->ConfigureClassicWaterRainRoutes(Masks, Error));
	const FWaterRainRouteHandleV1* ConfiguredClassic =
		Domain->ClassicWaterRainRouteHandles.Find(Region.RegionId);
	TestNotNull(TEXT("selected ACWM region has a Classic route"), ConfiguredClassic);
	if (ConfiguredClassic == nullptr) { return false; }
	FWaterRainRouteHandleV1 Classic = *ConfiguredClassic;
	FAcRainImpactEventV1 Impact;
	Impact.ImpactEpoch = 7;
	Impact.ImpactId = 1;
	Impact.AbsolutePositionCm = ManagedPosition;
	Impact.bValid = true;
	// The cursor-window revision is what the water binding pass keys its stationary skip on:
	// it must move on every consumed impact and stay put on a rejected or idle frame.
	const uint64 RevisionBeforeConsume = Domain->GetWaterRainCursorWindowRevision();
	TestTrue(TEXT("first impact resolves through ACWM and submits"),
		Domain->TryConsumeWaterRainImpact(*Masks, Classic, Impact));
	const uint64 RevisionAfterConsume = Domain->GetWaterRainCursorWindowRevision();
	TestTrue(TEXT("a consumed impact moves the cursor-window revision"),
		RevisionAfterConsume != RevisionBeforeConsume);
	TestFalse(TEXT("duplicate impact rejects"),
		Domain->TryConsumeWaterRainImpact(*Masks, Classic, Impact));
	TestEqual(TEXT("a rejected duplicate leaves the revision alone"),
		Domain->GetWaterRainCursorWindowRevision(), RevisionAfterConsume);
	Domain->MaintainWaterRainRouteCursors(0.5);
	TestEqual(TEXT("an idle maintenance pass leaves the revision alone"),
		Domain->GetWaterRainCursorWindowRevision(), RevisionAfterConsume);
	FAcRainImpactEventV1 DryImpact = Impact;
	DryImpact.ImpactId = 2;
	// Fixture sample (0,0) is invalid; move from the center to that sample's center.
	DryImpact.AbsolutePositionCm += FVector(-7200.0, 7200.0, 0.0);
	TestFalse(TEXT("invalid ACWM sample cannot advance a route cursor"),
		Domain->TryConsumeWaterRainImpact(*Masks, Classic, DryImpact));

	FWaterRainRouteHandleV1 Dedicated;
	TestTrue(TEXT("route transfers"), Domain->TransferWaterRainRoute(
		Classic, EAcWaterRainRouteV1::DedicatedWater, Dedicated));
	Impact.ImpactId = 2;
	TestFalse(TEXT("frozen Classic handle rejects"),
		Domain->TryConsumeWaterRainImpact(*Masks, Classic, Impact));
	TestTrue(TEXT("dedicated route retains cursor and accepts next"),
		Domain->TryConsumeWaterRainImpact(*Masks, Dedicated, Impact));
	TestFalse(TEXT("dedicated duplicate rejects"),
		Domain->TryConsumeWaterRainImpact(*Masks, Dedicated, Impact));
	Impact.ImpactEpoch = 8;
	Impact.ImpactId = 1;
	TestTrue(TEXT("new impact epoch resets only the impact cursor"),
		Domain->TryConsumeWaterRainImpact(*Masks, Dedicated, Impact));
	Impact.ImpactId = 3;
	TestTrue(TEXT("newest-first rendering can submit a later id"),
		Domain->TryConsumeWaterRainImpact(*Masks, Dedicated, Impact));
	Impact.ImpactId = 2;
	TestTrue(TEXT("a live hole below the high watermark remains consumable"),
		Domain->TryConsumeWaterRainImpact(*Masks, Dedicated, Impact));
	Impact.ImpactId = 3;
	TestFalse(TEXT("sparse consumption still rejects a duplicate"),
		Domain->TryConsumeWaterRainImpact(*Masks, Dedicated, Impact));
	Impact.ImpactEpoch = 7;
	Impact.ImpactId = 2;
	TestFalse(TEXT("an older impact epoch cannot roll the cursor backward"),
		Domain->TryConsumeWaterRainImpact(*Masks, Dedicated, Impact));
	Impact.ImpactEpoch = 8;
	Impact.ImpactId = 1;
	TestTrue(TEXT("dedicated unregister succeeds"),
		Domain->UnregisterWaterRainRoute(Dedicated));
	Domain->MaintainWaterRainRouteCursors(1.999);
	FWaterRainRouteHandleV1 ReopenedClassic;
	TestTrue(TEXT("region can reopen inside the consumer horizon"),
		Domain->RegisterWaterRainRoute(*Masks, Region.RegionId,
			EAcWaterRainRouteV1::TerrainClassic,
			ReopenedClassic));
	TestFalse(TEXT("unregistered handle cannot revive after reopen"),
		Domain->TryConsumeWaterRainImpact(*Masks, Dedicated, Impact));
	TestFalse(TEXT("cursor is retained inside the consumer horizon"),
		Domain->TryConsumeWaterRainImpact(*Masks, ReopenedClassic, Impact));
	TestTrue(TEXT("reopened Classic unregister succeeds"),
		Domain->UnregisterWaterRainRoute(ReopenedClassic));
	Domain->MaintainWaterRainRouteCursors(4.0);
	FWaterRainRouteHandleV1 ExpiredClassic;
	TestTrue(TEXT("expired region can register with a non-ABA handle"),
		Domain->RegisterWaterRainRoute(*Masks, Region.RegionId,
			EAcWaterRainRouteV1::TerrainClassic, ExpiredClassic));
	TestTrue(TEXT("consumer-horizon expiry drops the old cursor"),
		Domain->TryConsumeWaterRainImpact(*Masks, ExpiredClassic, Impact));
	TestFalse(TEXT("pre-expiry handle stays stale after key reuse"),
		Domain->TryConsumeWaterRainImpact(*Masks, ReopenedClassic, Impact));
	TestTrue(TEXT("configured routes can be rebuilt for rollback coverage"),
		Domain->ConfigureClassicWaterRainRoutes(Masks, Error));
	FWaterRainRouteHandleV1 ConfiguredDedicated;
	TestTrue(TEXT("configured route enters dedicated ownership"),
		Domain->TransferConfiguredWaterRainRoute(
			Region.RegionId, EAcWaterRainRouteV1::DedicatedWater,
			ConfiguredDedicated));
	FWaterRainRouteHandleV1 EmergencyClassic;
	TestTrue(TEXT("same-owner emergency rollback restores Classic"),
		Domain->EmergencySetConfiguredWaterRainRouteOwner(
			Region.RegionId, EAcWaterRainRouteV1::TerrainClassic,
			EmergencyClassic));
	TestEqual(TEXT("emergency rollback publishes Classic owner"),
		EmergencyClassic.Renderer, EAcWaterRainRouteV1::TerrainClassic);
	return true;
}
#endif
