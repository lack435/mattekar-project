// ============================================================================
// Automation tests for the streamed surface-response units: snow-gate climate
// sampling, surface-weather cache pruning, and static-snow binding retirement.
// ============================================================================

#include "AcPresentationFrame.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerSurfaceUtilities.h"
#include "Util/AcSurfaceMath.h"

#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSnowGateClimateSamplingTest,
	"Mattekar.SurfaceResponse.SnowGateClimateSampling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSnowGateClimateSamplingTest::RunTest(const FString&)
{
	struct FCase { const TCHAR* Name; bool Base; bool Overlay; float Override; };
	const FCase Cases[] = {
		{ TEXT("dry authored terrain"), false, false, -1.0f },
		{ TEXT("snow on both layers"), true, true, -1.0f },
		{ TEXT("snow base with dry overlay"), true, false, -1.0f },
		{ TEXT("dry base with snow overlay"), false, true, -1.0f },
		{ TEXT("forced climate still respects roads"), false, false, 0.5f },
		{ TEXT("forced dry snow terrain"), true, true, 0.0f }
	};
	constexpr int32 PaddedRes = 6;
	constexpr int32 OutputRes = 17; // fractional sampling, including the neighboring border texels
	for (const int32 Bpt : { 2, 4 }) // supported control-plane layouts
	{
		TArray<uint8> Weights;
		Weights.SetNumUninitialized(PaddedRes * PaddedRes * Bpt);
		for (int32 I = 0; I < Weights.Num(); ++I) { Weights[I] = static_cast<uint8>(I * 73 + I / 7); }
		for (const FCase& Case : Cases)
		{
			TArray<uint8> Expected;
			TArray<uint8> Actual;
			for (int32 Y = 0; Y < OutputRes; ++Y)
			{
				for (int32 X = 0; X < OutputRes; ++X)
				{
					const float Sx = AcSurfaceMath::CenteredControlCoordinate(X, OutputRes, PaddedRes - 2) + 1.0f;
					const float Sy = AcSurfaceMath::CenteredControlCoordinate(Y, OutputRes, PaddedRes - 2) + 1.0f;
					// Reference is the original eager calculation: always sample both channels before
					// selecting authored/forced climate, then apply exposure and quantize to gate bytes.
					const float Overlay = AcWorldStreamerSurfacePrivate::SampleFourTapControlWeight(Weights, PaddedRes, Bpt, 0, Sx, Sy);
					const float Road = AcWorldStreamerSurfacePrivate::SampleFourTapControlWeight(Weights, PaddedRes, Bpt, 1, Sx, Sy);
					const float Authored = AcSurfaceMath::SnowGate(Case.Base, Case.Overlay, Overlay, Road, 1.0f);
					const float Reference = Case.Override >= 0.0f
						? AcSurfaceMath::Clamp01(Case.Override) * (1.0f - AcSurfaceMath::Clamp01(Road)) : Authored;
					const float Optimized = AcWorldStreamerSurfacePrivate::SampleSnowGateClimate(Case.Base, Case.Overlay,
						Weights, PaddedRes, Bpt, Sx, Sy, Case.Override);
					const float Exposure = static_cast<float>((X + Y) % 5) / 4.0f;
					auto Encode = [Exposure](float Climate)
					{
						return static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Climate * Exposure, 0.0f, 1.0f) * 255.0f));
					};
					Expected.Add(Encode(Reference));
					Actual.Add(Encode(Optimized));
				}
			}
			TestTrue(FString::Printf(TEXT("%s (%d-byte control) matches original gate bytes"), Case.Name, Bpt),
				Actual == Expected);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcWorldStreamerWeatherPruningTest,
	"Mattekar.Streaming.WorldStreamer.WeatherPruning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerWeatherPruningTest::RunTest(const FString&)
{
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UMaterialInstanceDynamic* Source = NewObject<UMaterialInstanceDynamic>(Streamer);
	UMaterialInstanceDynamic* Kept = NewObject<UMaterialInstanceDynamic>(Streamer);
	UMaterialInstanceDynamic* Retired = NewObject<UMaterialInstanceDynamic>(Streamer);
	FAcWeatherMaterialKey KeptKey;
	KeptKey.LandblockWord = 0xA9B4;
	KeptKey.Source = Source;
	FAcWeatherMaterialKey RetiredKey = KeptKey;
	RetiredKey.LandblockWord = 0xA9B3;
	Streamer->SurfaceWeatherMIDCache.Add(KeptKey, Kept);
	Streamer->SurfaceWeatherMIDCache.Add(RetiredKey, Retired);
	Streamer->SurfaceWeatherMIDRoots.Add(Kept);
	Streamer->SurfaceWeatherMIDRoots.Add(Retired);
	Streamer->SurfaceWeatherSourceByWrapper.Add(Kept, Source);
	Streamer->SurfaceWeatherSourceByWrapper.Add(Retired, Source);
	Streamer->SurfaceWeatherSourceByWrapper.Add(TWeakObjectPtr<UMaterialInterface>(), Source);
	Streamer->SurfaceWeatherKeyByWrapper.Add(Kept, KeptKey);
	Streamer->SurfaceWeatherKeyByWrapper.Add(Retired, RetiredKey);
	const TSet<uint32> KeepWords{0xA9B4};
	Streamer->PruneSurfaceWeatherCaches(KeepWords);
	TestEqual(TEXT("out-of-window reusable wrapper is evicted"), Streamer->SurfaceWeatherMIDCache.Num(), 1);
	TestTrue(TEXT("in-window wrapper retains its GC root"), Streamer->SurfaceWeatherMIDRoots.Contains(Kept));
	TestFalse(TEXT("out-of-window wrapper loses its cache root"), Streamer->SurfaceWeatherMIDRoots.Contains(Retired));
	TestEqual(TEXT("shared sources are rooted once"), Streamer->SurfaceWeatherSourceRoots.Num(), 1);
	TestTrue(TEXT("the original dynamic source remains rooted"), Streamer->SurfaceWeatherSourceRoots.Contains(Source));
	TestEqual(TEXT("invalid reverse-map entries are removed"), Streamer->SurfaceWeatherSourceByWrapper.Num(), 2);
	TestTrue(TEXT("a still-live retired wrapper can unwrap while its actor drains"),
		Streamer->SurfaceWeatherSourceByWrapper.Contains(Retired));
	Streamer->PruneSurfaceWeatherCaches(KeepWords);
	TestEqual(TEXT("unchanged windows do not duplicate roots"), Streamer->SurfaceWeatherSourceRoots.Num(), 1);

	struct FIncoherentFrameProvider final : IAcPresentationFrameProvider
	{
		TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
			MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();

		TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>
			GetPresentationFrame() const override { return Frame; }
		TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe>
			GetWorldPresentationContext() const override { return nullptr; }
	};
	const FIncoherentFrameProvider Provider;
	FAcFrameContextV2 Context{};
	Context.PresentationProvider.Provider = &Provider;

	UMaterialInstanceDynamic* DynamicSource = NewObject<UMaterialInstanceDynamic>(Streamer);
	FAcWeatherMaterialKey InstanceKey = KeptKey;
	InstanceKey.Source = DynamicSource;
	InstanceKey.InstanceKey = 1;
	Streamer->RegisterSurfaceWeatherWrapper(InstanceKey,
		*NewObject<UMaterialInstanceDynamic>(Streamer), *DynamicSource);
	InstanceKey.InstanceKey = 2;
	InstanceKey.LandblockWord = 0xA9B5;
	UMaterialInstanceDynamic* Evicted = NewObject<UMaterialInstanceDynamic>(Streamer);
	Streamer->RegisterSurfaceWeatherWrapper(InstanceKey, *Evicted, *DynamicSource);
	const TSet<uint32> BothWords{0xA9B4, 0xA9B5};
	Streamer->PruneSurfaceWeatherCaches(BothWords);
	Streamer->PruneSurfaceWeatherCaches(KeepWords);
	TestFalse(TEXT("the departing instance leaves the reusable cache"),
		Streamer->SurfaceWeatherMIDCache.Contains(InstanceKey));
	Streamer->ReleaseSurfaceWeatherInstance(1);
	Streamer->TickDomain(Context, 0.0f);
	TestTrue(TEXT("a live wrapper keeps the shared source rooted after cache eviction"),
		Streamer->SurfaceWeatherSourceRoots.Contains(DynamicSource));
	Streamer->ReleaseSurfaceWeatherInstance(2);
	Streamer->TickDomain(Context, 0.0f);
	TestFalse(TEXT("despawn clears the previously evicted wrapper's reverse lookup"),
		Streamer->SurfaceWeatherSourceByWrapper.Contains(Evicted));
	TestFalse(TEXT("the last despawn drops the source root without changing windows"),
		Streamer->SurfaceWeatherSourceRoots.Contains(DynamicSource));
	TestTrue(TEXT("other live wrappers keep their source rooted"),
		Streamer->SurfaceWeatherSourceRoots.Contains(Source));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcWorldStreamerBindingRetirementTest,
	"Mattekar.Streaming.WorldStreamer.BindingRetirement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerBindingRetirementTest::RunTest(const FString&)
{
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UStaticMeshComponent* TestComponent = NewObject<UStaticMeshComponent>(Streamer);
	using Kind = EAcStaticSnowSpatialKindV1;
	auto Add = [&](uint32 Word, uint32 Placement, Kind SpatialKind)
	{
		UAcWorldStreamer::FAcStaticSnowBinding Binding;
		Binding.Component = TestComponent;
		Binding.SpatialKind = SpatialKind;
		Streamer->AddStaticSnowBinding(Word, Placement, MoveTemp(Binding));
	};
	Add(0xA8A8, 1, Kind::StaticComponent);
	Add(0xA8A8, 2, Kind::HismGroup);
	Add(0xA8A9, 1, Kind::StaticComponent);
	Add(0xA9B4, 1, Kind::StaticComponent);
	uint64 ConsumerRevision = 0;
	bool bFullSnapshot = false;
	TArray<FAcStaticSnowPlacementSample> Upserts;
	TArray<uint64> RemovedKeys;
	TestTrue(TEXT("first binding read is a full snapshot"),
		Streamer->GetStaticSurfaceSnowPlacementChanges(
			ConsumerRevision, bFullSnapshot, Upserts, RemovedKeys));
	TestTrue(TEXT("first binding read is marked full"), bFullSnapshot);
	TestEqual(TEXT("full snapshot contains every live binding"), Upserts.Num(), 4);
	TestTrue(TEXT("full snapshot has no removals"), RemovedKeys.IsEmpty());
	TSet<uint32> Outgoing;
	Outgoing.Add(0xA8A8);
	Outgoing.Add(0xA8A9);
	const uint64 Before = Streamer->StaticSnowBindingsRevision;
	Streamer->RemoveStaticSnowBindings(Outgoing, Kind::StaticComponent);
	TestEqual(TEXT("multiple outgoing blocks are revoked in one pass"), Streamer->StaticSnowBindings.Num(), 2);
	TestTrue(TEXT("same-block scenery survives scene retirement"),
		Streamer->StaticSnowBindings.Contains(UAcWorldStreamer::StaticSnowKey(0xA8A8, 2)));
	TestTrue(TEXT("destination bindings survive old-window retirement"),
		Streamer->StaticSnowBindings.Contains(UAcWorldStreamer::StaticSnowKey(0xA9B4, 1)));
	TestEqual(TEXT("one batch publishes one binding revision"), Streamer->StaticSnowBindingsRevision, Before + 1);
	TestTrue(TEXT("retirement publishes a delta"),
		Streamer->GetStaticSurfaceSnowPlacementChanges(
			ConsumerRevision, bFullSnapshot, Upserts, RemovedKeys));
	TestFalse(TEXT("synchronized retirement does not rebuild the snapshot"), bFullSnapshot);
	TestTrue(TEXT("retirement delta contains no upserts"), Upserts.IsEmpty());
	TestEqual(TEXT("retirement delta contains only removed static bindings"), RemovedKeys.Num(), 2);
	Streamer->RemoveStaticSnowBindings(Outgoing, Kind::StaticComponent);
	TestEqual(TEXT("already-revoked blocks do not churn the revision"), Streamer->StaticSnowBindingsRevision, Before + 1);
	Streamer->RemoveStaticSnowBindings(0xA8A8, Kind::HismGroup);
	TestEqual(TEXT("single-block refresh/cancellation still removes its own kind"), Streamer->StaticSnowBindings.Num(), 1);
	return true;
}
#endif
