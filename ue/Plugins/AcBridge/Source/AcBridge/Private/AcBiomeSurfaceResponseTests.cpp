#if WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeSurfaceResponse.h"
#include "AcEnvironmentSpatialService.h"
#include "Misc/AutomationTest.h"

namespace
{
	FAcBiomeDigest TestDigest(uint8 Seed)
	{
		FAcBiomeDigest Result;
		for (int32 Index = 0; Index < Result.Bytes.Num(); ++Index)
		{
			Result.Bytes[Index] = static_cast<uint8>(Seed + Index);
		}
		return Result;
	}

	FBiomeSurfaceResponseRegistrationV1 TestRegistration(
		const FAcBiomeArtifactGenerationV2& Artifact, uint64 GroupKey,
		EAcBiomeResponseClass ResponseClass, int32 PlacementCount = 2)
	{
		FBiomeSurfaceResponseRegistrationV1 Result;
		Result.Artifact = Artifact;
		Result.StableGroupKey = GroupKey;
		Result.LandblockWord = 0x0F5A;
		Result.StreamGeneration = GroupKey + 100;
		Result.PresentationGeneration = 7;
		Result.EnvironmentStateGeneration = 11;
		Result.ResponseClass = ResponseClass;
		Result.CustomDataFloatCount =
			FAcBiomeSurfaceResponseRegistryV1::CustomDataSchemaFloats;
		for (int32 Index = 0; Index < PlacementCount; ++Index)
		{
			Result.PlacementKeys.Add(TestDigest(static_cast<uint8>(GroupKey + Index + 1)));
		}
		Result.PlacementKeys.Sort();
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeSurfaceResponseRegistryTest,
	"AcBridge.Biome.Response.Registry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeTownWearHistoryTest,
	"AcBridge.Biome.TownWear.HistoryInvalidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeTownWearHistoryTest::RunTest(const FString&)
{
	FAcBiomeSurfaceResponseRegistryV1 Registry;
	FAcBiomeArtifactGenerationV2 Generation{TestDigest(1), 3, TestDigest(2)};
	Registry.BeginArtifact(Generation);
	Registry.BeginEnvironment(7, 11);
	const auto Registration = TestRegistration(Generation, 10, EAcBiomeResponseClass::MicroAggregate);
	FBiomeSurfaceResponseHandleV1 Handle;
	FString Error;
	TestTrue(TEXT("wear-bound generation registers"), Registry.Register(Registration, Handle, Error));
	float History = 0;
	TestTrue(TEXT("history accumulates"), Registry.AdvanceMicroHistory(Handle, 1, 1, History));
	Generation.TownWearIdentity = TestDigest(3);
	Registry.BeginArtifact(Generation);
	TestEqual(TEXT("changed wear invalidates retained history"), Registry.GetStatus().MicroHistoryCount, 0u);
	TestFalse(TEXT("old wear handle cannot write history"), Registry.AdvanceMicroHistory(Handle, 1, 1, History));
	TestFalse(TEXT("old wear registration is rejected"), Registry.Register(Registration, Handle, Error));
	return true;
}

bool FAcBiomeSurfaceResponseRegistryTest::RunTest(const FString&)
{
	FAcBiomeArtifactIdentities Dependencies;
	Dependencies.Source = TestDigest(1);
	Dependencies.Input = TestDigest(2);
	Dependencies.Registry = TestDigest(3);
	Dependencies.Bounds = TestDigest(4);
	Dependencies.Water = TestDigest(5);
	Dependencies.Exclusion = TestDigest(6);
	Dependencies.Classifier = TestDigest(7);
	Dependencies.Recipe = TestDigest(8);
	Dependencies.Producer = TestDigest(9);
	TestNotEqual(TEXT("ADR 0028 provider identity binds Local PackContentId into history"),
		AcMakeBiomeResponseArtifactIdentity(Dependencies, TestDigest(10), TEXT("candidate-a")),
		AcMakeBiomeResponseArtifactIdentity(Dependencies, TestDigest(10), TEXT("candidate-b")));
	const FAcBiomeDigest Zone = TestDigest(90);
	const uint64 SemanticKey = AcMakeBiomeResponseGroupKey(0x0F5A, Zone,
		EAcBiomeDressingLayer::Micro, TEXT("Tree.Deciduous"),
		EAcBiomeResponseClass::MicroAggregate);
	TestEqual(TEXT("semantic group key is deterministic across runtime cost changes"),
		SemanticKey, AcMakeBiomeResponseGroupKey(0x0F5A, Zone,
			EAcBiomeDressingLayer::Micro, TEXT("Tree.Deciduous"),
			EAcBiomeResponseClass::MicroAggregate));
	TestNotEqual(TEXT("full zone identity participates in the group key"), SemanticKey,
		AcMakeBiomeResponseGroupKey(0x0F5A, TestDigest(91),
			EAcBiomeDressingLayer::Micro, TEXT("Tree.Deciduous"),
			EAcBiomeResponseClass::MicroAggregate));
	FAcBiomeSurfaceResponseRegistryV1 Registry;
	const FAcBiomeArtifactGenerationV2 Artifact{TestDigest(1), 3};
	Registry.BeginArtifact(Artifact);
	Registry.BeginEnvironment(7, 11);
	FString Error;
	FBiomeSurfaceResponseHandleV1 MicroHandle;
	const FBiomeSurfaceResponseRegistrationV1 Micro = TestRegistration(
		Artifact, 10, EAcBiomeResponseClass::MicroAggregate);
	TestTrue(TEXT("canonical Micro group registers"),
		Registry.Register(Micro, MicroHandle, Error));
	FBiomeSurfaceResponseHandleV1 Duplicate;
	TestFalse(TEXT("duplicate exact tuple rejects instead of aliasing a handle"),
		Registry.Register(Micro, Duplicate, Error));
	TestEqual(TEXT("duplicate rejection is counted"),
		Registry.GetStatus().DuplicateRegisterRejectCount, static_cast<uint64>(1));
	const uint32 MicroPlacements = Registry.GetStatus().RegisteredPlacementCount;
	TestEqual(TEXT("a registration counts its placements"), MicroPlacements,
		static_cast<uint32>(Micro.PlacementKeys.Num()));
	const FBiomeSurfaceResponseRegistrationV1 Second = TestRegistration(Artifact, 40, EAcBiomeResponseClass::Rigid);
	FBiomeSurfaceResponseHandleV1 SecondHandle;
	TestTrue(TEXT("a second group registers"), Registry.Register(Second, SecondHandle, Error));
	TestEqual(TEXT("placements add up"), Registry.GetStatus().RegisteredPlacementCount,
		MicroPlacements + static_cast<uint32>(Second.PlacementKeys.Num()));
	TestTrue(TEXT("the second group unregisters"), Registry.Unregister(SecondHandle));
	TestEqual(TEXT("its placements are given back"), Registry.GetStatus().RegisteredPlacementCount, MicroPlacements);
	TestEqual(TEXT("one group is left"), Registry.GetStatus().RegisteredGroupCount, 1u);

	float History = 0.0f;
	TestTrue(TEXT("registered Micro group advances aggregate history"),
		Registry.AdvanceMicroHistory(MicroHandle, 1.0f, 1.0f, History));
	TestTrue(TEXT("Micro history accumulates gradually"), History > 0.0f && History < 1.0f);
	Registry.ReleaseRegistrations();
	TestEqual(TEXT("Off releases live groups"), Registry.GetStatus().RegisteredGroupCount, 0u);
	TestEqual(TEXT("Off retains bounded Micro history"), Registry.GetStatus().MicroHistoryCount, 1u);
	Registry.BeginArtifact({Artifact.Identity, 4});
	Registry.BeginEnvironment(7, 11);
	FBiomeSurfaceResponseHandleV1 RestoredHandle;
	TestTrue(TEXT("same immutable artifact can re-register at a new runtime generation"),
		Registry.Register(TestRegistration({Artifact.Identity, 4}, 10,
			EAcBiomeResponseClass::MicroAggregate), RestoredHandle, Error));
	float RestoredHistory = 0.0f;
	TestTrue(TEXT("same-artifact Off/on history remains addressable"),
		Registry.AdvanceMicroHistory(RestoredHandle, 0.0f, 0.01f, RestoredHistory));
	TestTrue(TEXT("same-artifact history was not reset"), RestoredHistory > 0.0f);

	Registry.BeginEnvironment(8, 12);
	TestEqual(TEXT("environment generation invalidates live handles"),
		Registry.GetStatus().RegisteredGroupCount, 0u);
	TestFalse(TEXT("stale unregister rejects"), Registry.Unregister(RestoredHandle));
	TestEqual(TEXT("stale unregister is counted"),
		Registry.GetStatus().StaleUnregisterRejectCount, static_cast<uint64>(1));
	Registry.BeginArtifact({TestDigest(70), 5});
	TestEqual(TEXT("different artifact identity expires Micro history"),
		Registry.GetStatus().MicroHistoryCount, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeDeformationFieldTest,
	"AcBridge.Biome.Response.Deformation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeDeformationFieldTest::RunTest(const FString&)
{
	FAcBiomeDeformationFieldV1 Field;
	FAcEnvironmentPresentationState Environment;
	Environment.WorldEpoch = 2;
	Environment.EnvironmentStateGeneration = 4;
	Environment.SurfaceWind = FVector2D(0.6f, 0.8f);
	Environment.bValid = true;
	Environment.bWeatherValid = true;
	FAcEnvironmentContactFrame Contacts;
	Contacts.SourceEpoch = {1, 2, 3};
	Contacts.ContactGeneration = 9;
	Contacts.bValid = true;
	for (uint32 Index = 0; Index < 12; ++Index)
	{
		FAcEnvironmentMoverContactV1 Contact;
		Contact.SourceObjectId = 100 + Index;
		Contact.ObjectEpoch = 1;
		Contact.MoverClass = Index == 0 ? EAcEnvironmentMoverClassV1::PlayerBody :
			EAcEnvironmentMoverClassV1::CreatureBody;
		Contact.StartAbsoluteCm = FVector(Index * 20.0f, 0.0f, 0.0f);
		Contact.EndAbsoluteCm = Contact.StartAbsoluteCm + FVector(20.0f, 0.0f, 0.0f);
		Contact.RadiusCm = 40.0f;
		Contact.Confidence = EAcEnvironmentContactConfidenceV1::BodySweep;
		Contact.bHasSweep = true;
		Contacts.Movers.Add(Contact);
	}
	Field.Update(Environment, Contacts, false, 0.016f);
	TestTrue(TEXT("ambient wind remains bounded"),
		Field.GetWind().Size() <= 1.0f + KINDA_SMALL_NUMBER);
	TestEqual(TEXT("one player plus deterministic creature cap is retained per frame"),
		Field.GetStampCount(), 9);
	TArray<FAcBiomeDeformationStampV1> ShaderStamps;
	Field.GetShaderStamps(ShaderStamps);
	TestEqual(TEXT("shader field exposes only its frozen stamp cap"),
		ShaderStamps.Num(), static_cast<int32>(FAcBiomeDeformationFieldV1::MaxShaderStamps));
	TestTrue(TEXT("player contact has deterministic first priority"),
		!ShaderStamps.IsEmpty() && ShaderStamps[0].bPlayer);

	const uint64 BeforeDiscontinuity = Field.GetFieldEpoch();
	Contacts.bDiscontinuity = true;
	Field.Update(Environment, Contacts, false, 0.016f);
	TestTrue(TEXT("discontinuity advances the transient field epoch"),
		Field.GetFieldEpoch() > BeforeDiscontinuity);
	TestEqual(TEXT("discontinuity clears stale stamps"), Field.GetStampCount(), 0);
	Contacts.bDiscontinuity = false;
	Field.Update(Environment, Contacts, true, 0.016f);
	TestTrue(TEXT("reduced motion publishes neutral wind"),
		Field.GetWind().IsNearlyZero());
	TestEqual(TEXT("reduced motion suppresses contact stamps"), Field.GetStampCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeRetailHistoryIsolationTest,
	"AcBridge.Biome.Response.RetailHistoryIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeRetailHistoryIsolationTest::RunTest(const FString&)
{
	FAcEnvironmentSpatialServiceV1 Service;
	Service.BeginFrame(21, 8, true);
	FAcEnvironmentSpatialRegistrationV1 Retail;
	Retail.OwnerId = TEXT("SurfaceResponse.StaticSnow");
	Retail.StableGroupKey = 1;
	Retail.LandblockWord = 0x0F5A;
	Retail.PlacementCount = FAcEnvironmentSpatialServiceV1::MaxRegisteredPlacements;
	Retail.StreamGeneration = 1;
	Retail.PresentationGeneration = 8;
	Retail.EnvironmentStateGeneration = 21;
	Retail.Kind = EAcEnvironmentSpatialPlacementKindV1::HismGroup;
	Retail.ResponseClass = EAcEnvironmentSpatialResponseClassV1::PlacementHistory;
	FAcEnvironmentSpatialRegistrationHandleV1 RetailHandle;
	TestTrue(TEXT("retail table fills its unchanged 16,384-entry cap"),
		Service.Register(Retail, RetailHandle));
	FAcEnvironmentSpatialRegistrationV1 Biome = Retail;
	Biome.OwnerId = TEXT("BiomeDressing");
	Biome.StableGroupKey = 2;
	Biome.StreamGeneration = 2;
	Biome.PlacementCount = 1;
	FAcEnvironmentSpatialRegistrationHandleV1 BiomeHandle;
	TestFalse(TEXT("biome pressure rejects rather than evicting retail history"),
		Service.Register(Biome, BiomeHandle));
	TestEqual(TEXT("retail placement count remains exactly 16,384"),
		Service.GetStatus().RegisteredPlacementCount,
		FAcEnvironmentSpatialServiceV1::MaxRegisteredPlacements);
	TestTrue(TEXT("retail handle remains live after biome pressure"),
		Service.Unregister(RetailHandle));
	return true;
}

#endif
