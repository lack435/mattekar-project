#include "AcNativeLinkStatus.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

static AcCore::FTransportStep MakeLinkStep(AcCore::ETransportState State,
	std::optional<AcCore::ETransportReceiveResult> Received = std::nullopt,
	std::optional<double> RoundTrip = std::nullopt, std::optional<double> EchoElapsed = std::nullopt)
{
	AcCore::FTransportStep Step;
	Step.State = State;
	if (Received)
	{
		Step.ReceiveObservation.emplace().Result = *Received;
	}
	Step.RoundTripTime = RoundTrip;
	Step.EchoElapsed = EchoElapsed;
	return Step;
}

static bool HasLinkFlag(const AcLinkStatusSnapshot& Sample, uint32 Flag)
{
	return (Sample.flags & Flag) != 0u;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLinkStatusSampleTest,
	"Mattekar.NativeCore.LinkStatus.Sample",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLinkStatusSampleTest::RunTest(const FString& Parameters)
{
	using AcCore::ETransportReceiveResult;
	using AcCore::ETransportState;
	FAcNativeLinkStatusTracker Tracker;

	// Connecting: a valid sample in the connecting state, with no measurements.
	Tracker.Observe(MakeLinkStep(ETransportState::AwaitingConnect), 99.0);
	AcLinkStatusSnapshot Sample = Tracker.Build(99.0);
	TestEqual(TEXT("connecting state"), Sample.connection_state, static_cast<uint32>(AC_LINK_CONNECTION_CONNECTING));
	TestEqual(TEXT("connecting carries only VALID"), Sample.flags, static_cast<uint32>(AC_LINK_STATUS_VALID));

	// Connected and fresh: the confirmation stamps the heartbeat, an echo response the latency.
	Tracker.Observe(MakeLinkStep(ETransportState::Connected, ETransportReceiveResult::Confirmed), 100.0);
	Tracker.Observe(MakeLinkStep(ETransportState::Connected, ETransportReceiveResult::Accepted, 0.045, 0.047), 101.0);
	Sample = Tracker.Build(101.5);
	TestEqual(TEXT("contract schema"), Sample.schema, static_cast<uint32>(AC_LINK_STATUS_SCHEMA));
	TestEqual(TEXT("contract size"), Sample.byte_size, static_cast<uint32>(sizeof(AcLinkStatusSnapshot)));
	TestTrue(TEXT("a valid sample names an epoch"), Sample.bridge_epoch != 0u);
	TestEqual(TEXT("connected state"), Sample.connection_state, static_cast<uint32>(AC_LINK_CONNECTION_CONNECTED));
	TestEqual(TEXT("connected and fresh flags"), Sample.flags, static_cast<uint32>(AC_LINK_STATUS_VALID |
		AC_LINK_STATUS_CONNECTED | AC_LINK_STATUS_HEARTBEAT_VALID | AC_LINK_STATUS_LATENCY_VALID));
	TestEqual(TEXT("heartbeat age since the last accepted packet"), Sample.heartbeat_age_ms, 500u);
	TestEqual(TEXT("latency is the round trip less the server's holding time"), Sample.latency_ms, 45u);
	TestEqual(TEXT("latency sample age"), Sample.sample_age_ms, 500u);
	TestFalse(TEXT("packet loss is not counted natively"), HasLinkFlag(Sample, AC_LINK_STATUS_PACKET_LOSS_VALID));
	TestEqual(TEXT("no loss value"), Sample.packet_loss_ppm, 0u);
	TestFalse(TEXT("no game-level ping"), HasLinkFlag(Sample, AC_LINK_STATUS_PING_PENDING));

	// Steps without an accepted packet do not refresh the heartbeat.
	Tracker.Observe(MakeLinkStep(ETransportState::Connected), 103.0);
	Tracker.Observe(MakeLinkStep(ETransportState::Connected, ETransportReceiveResult::RejectedPacket), 104.0);
	Tracker.Observe(MakeLinkStep(ETransportState::Connected, ETransportReceiveResult::ProvisionalAcknowledgment), 104.5);
	Sample = Tracker.Build(108.0);
	TestTrue(TEXT("aging heartbeat stays valid"), HasLinkFlag(Sample, AC_LINK_STATUS_HEARTBEAT_VALID));
	TestEqual(TEXT("aging heartbeat"), Sample.heartbeat_age_ms, 7000u);
	TestTrue(TEXT("a 7 s old echo is still fresh"), HasLinkFlag(Sample, AC_LINK_STATUS_LATENCY_VALID));

	// Stale echo: past the window the latency is withdrawn, the heartbeat stays.
	Sample = Tracker.Build(101.0 + FAcNativeLinkStatusTracker::LatencyStaleSeconds + 0.5);
	TestFalse(TEXT("stale echo is invalid"), HasLinkFlag(Sample, AC_LINK_STATUS_LATENCY_VALID));
	TestEqual(TEXT("stale echo carries no latency"), Sample.latency_ms, 0u);
	TestEqual(TEXT("stale echo carries no sample age"), Sample.sample_age_ms, 0u);
	TestTrue(TEXT("heartbeat outlives a stale echo"), HasLinkFlag(Sample, AC_LINK_STATUS_HEARTBEAT_VALID));

	// An echo whose holding time was not valid still measures the elapsed round trip.
	Tracker.Observe(MakeLinkStep(ETransportState::Connected, ETransportReceiveResult::Accepted, std::nullopt, 0.120), 115.0);
	Sample = Tracker.Build(115.0);
	TestEqual(TEXT("elapsed echo fallback"), Sample.latency_ms, 120u);
	TestEqual(TEXT("an accepted packet refreshes the heartbeat"), Sample.heartbeat_age_ms, 0u);

	// Disconnected: a valid sample in the disconnected state, every measurement withdrawn.
	Tracker.Observe(MakeLinkStep(ETransportState::TimedOut), 116.0);
	Sample = Tracker.Build(116.0);
	TestEqual(TEXT("disconnected state"), Sample.connection_state,
		static_cast<uint32>(AC_LINK_CONNECTION_DISCONNECTED));
	TestEqual(TEXT("disconnected carries only VALID"), Sample.flags, static_cast<uint32>(AC_LINK_STATUS_VALID));
	TestEqual(TEXT("disconnected carries no heartbeat age"), Sample.heartbeat_age_ms, 0u);

	// Reconnect: the new connection starts its own heartbeat; latency waits for a new echo.
	Tracker.Observe(MakeLinkStep(ETransportState::AwaitingConnect), 200.0);
	Tracker.Observe(MakeLinkStep(ETransportState::AwaitingConfirmation, ETransportReceiveResult::Accepted), 200.2);
	Tracker.Observe(MakeLinkStep(ETransportState::Connected, ETransportReceiveResult::Confirmed), 200.5);
	Sample = Tracker.Build(201.0);
	TestEqual(TEXT("reconnected state"), Sample.connection_state, static_cast<uint32>(AC_LINK_CONNECTION_CONNECTED));
	TestEqual(TEXT("reconnected heartbeat is the new connection's"), Sample.heartbeat_age_ms, 500u);
	TestFalse(TEXT("reconnect forgets the old echo"), HasLinkFlag(Sample, AC_LINK_STATUS_LATENCY_VALID));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLinkStatusRateTest,
	"Mattekar.NativeCore.LinkStatus.Rate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLinkStatusRateTest::RunTest(const FString& Parameters)
{
	using AcCore::ETransportReceiveResult;
	using AcCore::ETransportState;
	FAcNativeLinkStatusTracker Tracker;
	Tracker.Observe(MakeLinkStep(ETransportState::Connected, ETransportReceiveResult::Confirmed), 10.0);
	Tracker.Observe(MakeLinkStep(ETransportState::Connected, ETransportReceiveResult::Accepted, 0.030), 10.0);
	AcLinkStatusSnapshot Sample{};
	TestTrue(TEXT("the first sample is due at once"), Tracker.TakeSample(10.0, Sample));
	TestFalse(TEXT("an unchanged state waits for the interval"), Tracker.TakeSample(10.5, Sample));
	TestTrue(TEXT("a sample a second"), Tracker.TakeSample(11.0, Sample));
	TestEqual(TEXT("the sample is current"), Sample.heartbeat_age_ms, 1000u);
	TestFalse(TEXT("still within the interval"), Tracker.TakeSample(11.2, Sample));
	TestTrue(TEXT("the next interval"), Tracker.TakeSample(19.9, Sample));
	TestTrue(TEXT("a 9.9 s old echo is fresh"), HasLinkFlag(Sample, AC_LINK_STATUS_LATENCY_VALID));
	// A flag change publishes at once: here the echo goes stale 0.2 s into the interval.
	TestTrue(TEXT("a stale echo publishes at once"), Tracker.TakeSample(20.1, Sample));
	TestFalse(TEXT("stale echo published"), HasLinkFlag(Sample, AC_LINK_STATUS_LATENCY_VALID));
	Tracker.Observe(MakeLinkStep(ETransportState::Closed), 20.2);
	TestTrue(TEXT("a state change publishes at once"), Tracker.TakeSample(20.2, Sample));
	TestEqual(TEXT("closed is disconnected"), Sample.connection_state,
		static_cast<uint32>(AC_LINK_CONNECTION_DISCONNECTED));
	return true;
}

#endif
