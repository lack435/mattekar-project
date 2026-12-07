#include "AcEnvironmentSpatialService.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

#include <limits>

static FAcEnvironmentSpatialRegistrationV1 Registration(uint64 StableGroupKey,
	uint32 PlacementCount = 1)
{
	FAcEnvironmentSpatialRegistrationV1 Value;
	Value.OwnerId = TEXT("P2BTest");
	Value.StableGroupKey = StableGroupKey;
	Value.LandblockWord = 0x1234;
	Value.PlacementCount = PlacementCount;
	Value.StreamGeneration = 9;
	Value.PresentationGeneration = 3;
	Value.EnvironmentStateGeneration = 7;
	Value.Kind = PlacementCount == 1
		? EAcEnvironmentSpatialPlacementKindV1::StaticComponent
		: EAcEnvironmentSpatialPlacementKindV1::HismGroup;
	Value.ResponseClass = EAcEnvironmentSpatialResponseClassV1::PlacementHistory;
	return Value;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvironmentSpatialRegistrationTest,
	"Mattekar.Environment.P2B.SpatialRegistration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEnvironmentSpatialRegistrationTest::RunTest(const FString& Parameters)
{
	FAcEnvironmentSpatialServiceV1 Service;
	Service.BeginFrame(7, 3, true);
	FAcEnvironmentSpatialRegistrationHandleV1 First;
	TestTrue(TEXT("valid registration succeeds"), Service.Register(Registration(1), First));
	TestTrue(TEXT("registration returns a valid handle"), First.IsValid());
	FAcEnvironmentSpatialRegistrationHandleV1 Duplicate;
	TestTrue(TEXT("identical registration is idempotent"),
		Service.Register(Registration(1), Duplicate));
	TestEqual(TEXT("idempotent registration preserves serial"),
		Duplicate.RegistrationSerial, First.RegistrationSerial);
	TestEqual(TEXT("idempotent registration consumes one mutation"),
		Service.GetStatus().MutationsThisFrame, uint32{1});

	FAcEnvironmentSpatialRegistrationV1 Conflict = Registration(1);
	Conflict.LandblockWord = 0x1235;
	FAcEnvironmentSpatialRegistrationHandleV1 Rejected;
	TestFalse(TEXT("same owner key cannot be overwritten"), Service.Register(Conflict, Rejected));
	FAcEnvironmentSpatialRegistrationV1 Replacement = Registration(1, 2);
	Replacement.StreamGeneration = 10;
	FAcEnvironmentSpatialRegistrationHandleV1 ReplacementHandle;
	TestTrue(TEXT("newer stream generation replaces the same stable group"),
		Service.Register(Replacement, ReplacementHandle));
	TestTrue(TEXT("replacement mints a new registration serial"),
		ReplacementHandle.RegistrationSerial != First.RegistrationSerial);
	TestFalse(TEXT("replaced handle is stale immediately"), Service.Unregister(First));
	TestTrue(TEXT("cap boundary registration succeeds"), Service.Register(Registration(2,
		FAcEnvironmentSpatialServiceV1::MaxRegisteredPlacements - 2), Rejected));
	TestEqual(TEXT("placement cap is exact"), Service.GetStatus().RegisteredPlacementCount,
		FAcEnvironmentSpatialServiceV1::MaxRegisteredPlacements);
	TestFalse(TEXT("placement beyond cap is rejected"), Service.Register(Registration(3), Rejected));
	FAcEnvironmentSpatialRegistrationV1 ReservedWord = Registration(4);
	ReservedWord.LandblockWord = 0xFF01;
	TestFalse(TEXT("reserved exterior row is rejected"),
		Service.Register(ReservedWord, Rejected));

	Service.BeginFrame(8, 3, true);
	TestEqual(TEXT("environment generation invalidates all registrations"),
		Service.GetStatus().RegisteredGroupCount, uint32{0});
	TestFalse(TEXT("old handle cannot unregister a later generation"), Service.Unregister(First));
	TestTrue(TEXT("invalidation is counted"),
		Service.GetStatus().InvalidatedRegistrationCount >= uint64{2});
	FAcEnvironmentSpatialRegistrationHandleV1 StaticBudget;
	FAcEnvironmentSpatialRegistrationV1 StaticPopulation = Registration(5, 16384);
	StaticPopulation.EnvironmentStateGeneration = 8;
	TestTrue(TEXT("legacy static budget fits in the shared service"),
		Service.Register(StaticPopulation, StaticBudget));
	FAcEnvironmentSpatialRegistrationHandleV1 RemasteredCoverage;
	FAcEnvironmentSpatialRegistrationV1 CoveragePopulation = Registration(6, 15923);
	CoveragePopulation.EnvironmentStateGeneration = 8;
	CoveragePopulation.OwnerId = TEXT("BiomeDressing");
	CoveragePopulation.ResponseClass =
		EAcEnvironmentSpatialResponseClassV1::AggregateHistory;
	TestTrue(TEXT("bounded remastered coverage fits beside the legacy static budget"),
		Service.Register(CoveragePopulation, RemasteredCoverage));
	Service.BeginFrame(8, 3, false);
	FAcEnvironmentSpatialRegistrationV1 Unavailable = Registration(4);
	Unavailable.EnvironmentStateGeneration = 8;
	TestFalse(TEXT("unavailable service rejects registration"),
		Service.Register(Unavailable, Rejected));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvironmentSpatialBudgetTest,
	"Mattekar.Environment.P2B.SpatialBudgets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEnvironmentSpatialBudgetTest::RunTest(const FString& Parameters)
{
	FAcEnvironmentSpatialServiceV1 Service;
	Service.BeginFrame(7, 3, true);
	for (uint32 Index = 0;
		Index < FAcEnvironmentSpatialServiceV1::MaxQueriesPerConsumerPerFrame; ++Index)
	{
		TestTrue(TEXT("first consumer query admitted"),
			Service.AdmitSemanticQuery(TEXT("ConsumerA"), 7));
	}
	TestFalse(TEXT("per-consumer query cap rejects the next query"),
		Service.AdmitSemanticQuery(TEXT("ConsumerA"), 7));
	for (uint32 Index = 0;
		Index < FAcEnvironmentSpatialServiceV1::MaxQueriesPerConsumerPerFrame; ++Index)
	{
		TestTrue(TEXT("second consumer query admitted"),
			Service.AdmitSemanticQuery(TEXT("ConsumerB"), 7));
	}
	TestFalse(TEXT("global query cap rejects the next consumer"),
		Service.AdmitSemanticQuery(TEXT("ConsumerC"), 7));

	Service.BeginFrame(7, 3, true);
	FAcEnvironmentSpatialRegistrationHandleV1 FirstHandle;
	for (uint32 Index = 0; Index < FAcEnvironmentSpatialServiceV1::MaxMutationsPerFrame; ++Index)
	{
		FAcEnvironmentSpatialRegistrationHandleV1 Handle;
		TestTrue(TEXT("mutation within frame cap succeeds"),
			Service.Register(Registration(Index + 1), Handle));
		if (Index == 0)
		{
			FirstHandle = Handle;
		}
	}
	FAcEnvironmentSpatialRegistrationHandleV1 Rejected;
	TestFalse(TEXT("mutation beyond frame cap is rejected"),
		Service.Register(Registration(1000), Rejected));
	TestFalse(TEXT("unregister beyond mutation cap remains retryable"),
		Service.Unregister(FirstHandle));
	Service.BeginFrame(7, 3, true);
	TestTrue(TEXT("budget-rejected unregister succeeds next frame"),
		Service.Unregister(FirstHandle));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvironmentSpatialCoordinateTest,
	"Mattekar.Environment.P2B.AbsoluteCoordinates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEnvironmentSpatialCoordinateTest::RunTest(const FString& Parameters)
{
	uint32 Word = 0;
	FVector Local = FVector::ZeroVector;
	const FVector Absolute((5.0 * 192.0 + 12.0) * 100.0,
		-(7.0 * 192.0 + 34.0) * 100.0, 250.0);
	TestTrue(TEXT("finite in-world sample resolves"),
		FAcEnvironmentSpatialServiceV1::ResolveAbsoluteSample(Absolute, Word, Local));
	TestEqual(TEXT("landblock word uses AC x/y"), Word, uint32{0x0507});
	TestTrue(TEXT("local x preserved"), FMath::IsNearlyEqual(Local.X, 12.0));
	TestTrue(TEXT("local y preserved"), FMath::IsNearlyEqual(Local.Y, 34.0));
	TestTrue(TEXT("local z preserved"), FMath::IsNearlyEqual(Local.Z, 2.5));
	TestTrue(TEXT("half-open boundary enters the next landblock"),
		FAcEnvironmentSpatialServiceV1::ResolveAbsoluteSample(
			FVector(19200.0, -1.0, 0.0), Word, Local));
	TestEqual(TEXT("boundary word"), Word, uint32{0x0100});
	TestTrue(TEXT("boundary local x is zero"), FMath::IsNearlyZero(Local.X));
	TestFalse(TEXT("negative AC x fails closed"),
		FAcEnvironmentSpatialServiceV1::ResolveAbsoluteSample(
			FVector(-1.0, -1.0, 0.0), Word, Local));
	TestFalse(TEXT("outside AC y fails closed"),
		FAcEnvironmentSpatialServiceV1::ResolveAbsoluteSample(
			FVector(1.0, 1.0, 0.0), Word, Local));
	TestFalse(TEXT("reserved exterior column fails closed"),
		FAcEnvironmentSpatialServiceV1::ResolveAbsoluteSample(
			FVector(255.0 * 192.0 * 100.0, -1.0, 0.0), Word, Local));
	TestFalse(TEXT("non-finite sample fails closed"),
		FAcEnvironmentSpatialServiceV1::ResolveAbsoluteSample(
			FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), Word, Local));
	return true;
}
#endif
