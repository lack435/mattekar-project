#if WITH_DEV_AUTOMATION_TESTS

#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerVolcanicGround.h"
#include "AcWorldStreamerVolcanicClutter.h"
#include "Misc/AutomationTest.h"

using AcWorldStreamerPrivate::VolcanicIslandLandblockCount;
using AcWorldStreamerPrivate::IsVolcanicStudyLandblock;
using AcWorldStreamerPrivate::IsVolcanicThermalCandidateEligible;
using AcWorldStreamerPrivate::ClampVolcanicThermalVisibleCount;
using AcWorldStreamerPrivate::IsVolcanicThermalShadowKey;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcVolcanicTerrainPolicyTest,
	"Mattekar.World.VolcanicTerrain.Policy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVolcanicTerrainPolicyTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("study center is admitted"), IsVolcanicStudyLandblock(0xB9EEu));
	TestTrue(TEXT("original 3x3 corner is admitted"), IsVolcanicStudyLandblock(0xB8EDu));
	TestTrue(TEXT("western mesa is admitted"), IsVolcanicStudyLandblock(0xB4ECu));
	TestTrue(TEXT("west coast land is admitted"), IsVolcanicStudyLandblock(0xB3EAu));
	TestTrue(TEXT("northern spit is admitted"), IsVolcanicStudyLandblock(0xB9F4u));
	TestTrue(TEXT("east coast land is admitted"), IsVolcanicStudyLandblock(0xBFF0u));
	TestFalse(TEXT("sea corner inside the box is rejected"), IsVolcanicStudyLandblock(0xB3E8u));
	TestFalse(TEXT("sea corner inside the box is rejected"), IsVolcanicStudyLandblock(0xBFF4u));
	TestFalse(TEXT("lake bay inside the box is rejected"), IsVolcanicStudyLandblock(0xB9ECu));
	TestFalse(TEXT("sea west of the island is rejected"), IsVolcanicStudyLandblock(0xB2EEu));
	TestFalse(TEXT("sea east of the island is rejected"), IsVolcanicStudyLandblock(0xC0EEu));
	TestFalse(TEXT("sea south of the island is rejected"), IsVolcanicStudyLandblock(0xB9E7u));
	TestFalse(TEXT("sea north of the island is rejected"), IsVolcanicStudyLandblock(0xB9F5u));
	int32 Admitted = 0;
	for (uint32 X = 0xB0u; X <= 0xC2u; ++X)
	{
		for (uint32 Y = 0xE5u; Y <= 0xF7u; ++Y)
		{
			Admitted += IsVolcanicStudyLandblock((X << 8) | Y) ? 1 : 0;
		}
	}
	TestEqual(TEXT("exactly the 123 island landblocks are admitted"), Admitted,
		VolcanicIslandLandblockCount);

	// Auto-discovered volcanic ground envelopes: Aerlinthe plus any active lava/ash (25/26) site,
	// excluding dry-obsidian-only (6) blocks.
	auto MakeBlock = [](uint8 FillType)
	{
		FAcLandblockTerrain Block;
		Block.Height.Init(0, 81);
		Block.Terrain.Init(static_cast<uint16>(static_cast<uint16>(FillType & 0x1Fu) << 2), 81);
		return Block;
	};
	TMap<uint32, FAcLandblockTerrain> SyntheticWorld;
	// Active lava crater at SW corner of 0x710A (like the Vissidal volcano in #7327).
	FAcLandblockTerrain Vissidal = MakeBlock(21);
	Vissidal.Terrain[1 * 9 + 0] = static_cast<uint16>(25u << 2);
	Vissidal.Terrain[0 * 9 + 0] = static_cast<uint16>(26u << 2);
	Vissidal.Terrain[0 * 9 + 1] = static_cast<uint16>(26u << 2);
	SyntheticWorld.Add(0x710Au, MoveTemp(Vissidal));
	// Dry obsidian-only block at 0xD156 (Lin/Mayoi) must not trigger volcanic ground.
	SyntheticWorld.Add(0xD156u, MakeBlock(6));

	TMap<uint32, FAcVolcanicGroundEnvelope> Envelopes;
	AcWorldStreamerVolcanic::BuildVolcanicGroundEnvelopes(SyntheticWorld, 9, 24.0f, Envelopes);
	TestTrue(TEXT("island ground stays volcanic"), Envelopes.Contains(0xB9EEu));
	TestTrue(TEXT("discovered active volcano block is admitted"), Envelopes.Contains(0x710Au));
	TestTrue(TEXT("south neighbour touching the corner lava is admitted"), Envelopes.Contains(0x7109u));
	TestTrue(TEXT("west neighbour touching the corner ash is admitted"), Envelopes.Contains(0x700Au));
	TestFalse(TEXT("far non-volcanic block is plain ground"), Envelopes.Contains(0x710Cu));
	TestFalse(TEXT("dry obsidian without lava/ash stays on dry obsidian plains"), Envelopes.Contains(0xD156u));
	TestFalse(TEXT("discovered crater is not an island study block"), IsVolcanicStudyLandblock(0x710Au));
	if (const FAcVolcanicGroundEnvelope* Env = Envelopes.Find(0x710Au))
	{
		// Coastal SemiBarrenRock strip at y=96 m north of the SW corner lies outside the envelope.
		const float CoastXcm = 0x71 * 19200.0f + 2400.0f;
		const float CoastYcm = -(0x0A * 19200.0f + 9600.0f);
		const float Dist = FMath::Sqrt(
			FMath::Square((CoastXcm - Env->CenterXcm) / Env->RadiusXcm) +
			FMath::Square((CoastYcm - Env->CenterYcm) / Env->RadiusYcm));
		TestTrue(TEXT("coastal rock 96 m north is outside the volcanic ellipse"), Dist > 1.0f);
	}

	TestTrue(TEXT("base lava is eligible"),
		IsVolcanicThermalCandidateEligible(25, 6, 0.20f, 0.0f, 1.0f));
	TestTrue(TEXT("overlay lava is eligible"),
		IsVolcanicThermalCandidateEligible(6, 25, 0.80f, 0.0f, 1.0f));
	TestFalse(TEXT("thin lava is rejected"),
		IsVolcanicThermalCandidateEligible(6, 25, 0.50f, 0.0f, 1.0f));
	TestFalse(TEXT("road is rejected"),
		IsVolcanicThermalCandidateEligible(25, 6, 0.20f, 0.13f, 1.0f));
	TestFalse(TEXT("vertical wall is rejected"),
		IsVolcanicThermalCandidateEligible(25, 6, 0.20f, 0.0f, 0.57f));

	TestEqual(TEXT("visible pool is capped"), ClampVolcanicThermalVisibleCount(12), 8);
	TestEqual(TEXT("small pool is unchanged"), ClampVolcanicThermalVisibleCount(3), 3);
	TestTrue(TEXT("first two lights cast shadows"),
		IsVolcanicThermalShadowKey(0) && IsVolcanicThermalShadowKey(1));
	TestFalse(TEXT("fills do not cast shadows"), IsVolcanicThermalShadowKey(2));

	// Volcanic ash ground clutter eligibility (#7356): low-profile scree, scoria, and crust slabs.
	TestEqual(TEXT("flat pure ash admits scree patch"),
		AcVolcanicAshClutter::SelectClutterKind(26, 26, 0.0f, 0.0f, 0.995f, 0.25f, 0.80f), 0);
	TestEqual(TEXT("flat pure ash admits scoria cluster"),
		AcVolcanicAshClutter::SelectClutterKind(26, 26, 0.0f, 0.0f, 0.995f, 0.25f, 0.30f), 1);
	TestEqual(TEXT("sloped ash admits crust slab"),
		AcVolcanicAshClutter::SelectClutterKind(26, 26, 0.0f, 0.0f, 0.86f, 0.25f, 0.10f), 2);
	TestEqual(TEXT("road texel is rejected for clutter"),
		AcVolcanicAshClutter::SelectClutterKind(26, 26, 0.0f, 0.10f, 0.95f, 0.25f, 0.10f), -1);
	TestEqual(TEXT("grass texel is rejected for clutter"),
		AcVolcanicAshClutter::SelectClutterKind(1, 1, 0.0f, 0.0f, 0.95f, 0.25f, 0.10f), -1);
	TestEqual(TEXT("water texel is rejected for clutter"),
		AcVolcanicAshClutter::SelectClutterKind(26, 17, 0.20f, 0.0f, 0.95f, 0.25f, 0.10f), -1);
	TestEqual(TEXT("lava texel is rejected for clutter"),
		AcVolcanicAshClutter::SelectClutterKind(25, 26, 0.20f, 0.0f, 0.95f, 0.25f, 0.10f), -1);
	TestEqual(TEXT("cliff steeper than 56 deg is rejected"),
		AcVolcanicAshClutter::SelectClutterKind(26, 26, 0.0f, 0.0f, 0.50f, 0.25f, 0.10f), -1);
	TestEqual(TEXT("outside volcanic ellipse is rejected"),
		AcVolcanicAshClutter::SelectClutterKind(26, 26, 0.0f, 0.0f, 0.95f, 1.05f, 0.10f), -1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
