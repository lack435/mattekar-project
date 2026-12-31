#include "AcBridgeReader.h"
#include "AcNativePaletteStamps.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

namespace AcBridgeFrameCopyTestPrivate
{
	// Fills every byte of a published frame with a position-dependent pattern so any copied
	// element can be checked against its source without enumerating fields.
	void FillPattern(AcBridgeFrame& Frame, uint8 Salt)
	{
		uint8* Bytes = reinterpret_cast<uint8*>(&Frame);
		for (size_t Index = 0; Index < sizeof(AcBridgeFrame); ++Index)
		{
			Bytes[Index] = static_cast<uint8>((Index * 31u + Salt) & 0xFFu);
		}
	}

	template <typename T, uint32 Capacity>
	bool PrefixEqual(const T (&A)[Capacity], const T (&B)[Capacity], uint32 Count)
	{
		return FMemory::Memcmp(A, B, static_cast<size_t>(FMath::Min(Count, Capacity)) * sizeof(T)) == 0;
	}

	template <typename T, uint32 Capacity>
	bool PrefixDiffers(const T (&A)[Capacity], const T (&B)[Capacity], uint32 Count)
	{
		return FMemory::Memcmp(A, B, static_cast<size_t>(FMath::Min(Count, Capacity)) * sizeof(T)) != 0;
	}

	struct FFixture
	{
		// The frame is ~6.5 MB; both copies live on the heap.
		TUniquePtr<AcBridgeFrame> Source = MakeUnique<AcBridgeFrame>();
		TUniquePtr<AcBridgeFrame> Out = MakeUnique<AcBridgeFrame>();

		FFixture()
		{
			FillPattern(*Source, 3);
			FillPattern(*Out, 200);
			Source->header.seq = 40;
			Source->header.object_count = 37;
			Source->header.override_count = 5;
			Source->header.part_swap_count = 9;
			Source->header.pal_shift_count = 4;
			Source->header.palette_count = 3;
			Source->radar.contact_count = 11;
			Source->particles.emitter_count = 6;
			Source->particle_visuals.emitter_count = 6;
			Source->particle_visuals.state_count = 250;
			Source->particle_cells.count = 70;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBridgeReaderBoundedFrameCopyTest,
	"Mattekar.Bridge.Reader.BoundedFrameCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBridgeReaderBoundedFrameCopyTest::RunTest(const FString&)
{
	using namespace AcBridgeFrameCopyTestPrivate;
	FFixture F;
	const AcBridgeFrame& S = *F.Source;
	AcBridgeFrame& O = *F.Out;

	TestTrue(TEXT("An even seq copies consistently"), FAcBridgeReader::CopyPublishedFrame(S, O));
	TestEqual(TEXT("Header arrives whole"),
		FMemory::Memcmp(&O.header, &S.header, sizeof(AcFrameHeader)), 0);
	TestTrue(TEXT("Objects copied to object_count"), PrefixEqual(O.objects, S.objects, 37));
	TestTrue(TEXT("Overrides copied to override_count"), PrefixEqual(O.overrides, S.overrides, 5));
	TestTrue(TEXT("Part swaps copied to part_swap_count"), PrefixEqual(O.part_swaps, S.part_swaps, 9));
	TestTrue(TEXT("Palette shifts copied to pal_shift_count"), PrefixEqual(O.pal_shifts, S.pal_shifts, 4));
	TestTrue(TEXT("Palettes copied to palette_count"), PrefixEqual(O.palettes, S.palettes, 3));
	TestEqual(TEXT("Radar prefix arrives whole"),
		FMemory::Memcmp(&O.radar, &S.radar, offsetof(AcRadarFrame, contacts)), 0);
	TestTrue(TEXT("Radar contacts copied to contact_count"),
		PrefixEqual(O.radar.contacts, S.radar.contacts, 11));
	TestEqual(TEXT("Weather arrives whole"), FMemory::Memcmp(&O.weather, &S.weather, sizeof(AcWeather)), 0);
	TestEqual(TEXT("Particle prefix arrives whole"),
		FMemory::Memcmp(&O.particles, &S.particles, offsetof(AcParticleFrame, owners)), 0);
	TestTrue(TEXT("Particle owners copied to object_count"),
		PrefixEqual(O.particles.owners, S.particles.owners, 37));
	TestTrue(TEXT("Particle emitters copied to emitter_count"),
		PrefixEqual(O.particles.emitters, S.particles.emitters, 6));
	TestEqual(TEXT("Visual prefix arrives whole"),
		FMemory::Memcmp(&O.particle_visuals, &S.particle_visuals, offsetof(AcParticleVisualFrame, ranges)), 0);
	TestTrue(TEXT("Visual ranges copied to emitter_count"),
		PrefixEqual(O.particle_visuals.ranges, S.particle_visuals.ranges, 6));
	TestTrue(TEXT("Visual states copied to state_count"),
		PrefixEqual(O.particle_visuals.states, S.particle_visuals.states, 250));
	TestEqual(TEXT("Cell prefix arrives whole"),
		FMemory::Memcmp(&O.particle_cells, &S.particle_cells, offsetof(AcParticleCellFrame, cells)), 0);
	TestTrue(TEXT("Cells copied to count"), PrefixEqual(O.particle_cells.cells, S.particle_cells.cells, 70));

	// The copy is bounded: the first entry past each count is NOT the source's. (Out was
	// prefilled with a different pattern, so an over-copy would make these equal.)
	TestTrue(TEXT("Objects past object_count are not copied"),
		FMemory::Memcmp(&O.objects[37], &S.objects[37], sizeof(AcObject)) != 0);
	TestTrue(TEXT("Palettes past palette_count are not copied"),
		FMemory::Memcmp(&O.palettes[3], &S.palettes[3], sizeof(AcPalette)) != 0);
	TestTrue(TEXT("Visual states past state_count are not copied"),
		FMemory::Memcmp(&O.particle_visuals.states[250], &S.particle_visuals.states[250],
			sizeof(AcParticleVisualState)) != 0);
	TestTrue(TEXT("Cells past count are not copied"),
		FMemory::Memcmp(&O.particle_cells.cells[70], &S.particle_cells.cells[70],
			sizeof(AcParticleCellState)) != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBridgeReaderFrameCopyRejectsAndClampsTest,
	"Mattekar.Bridge.Reader.FrameCopyRejectsAndClamps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBridgeReaderFrameCopyRejectsAndClampsTest::RunTest(const FString&)
{
	using namespace AcBridgeFrameCopyTestPrivate;
	{
		FFixture F;
		F.Source->header.seq = 41; // writer mid-update
		TUniquePtr<AcBridgeFrame> Before = MakeUnique<AcBridgeFrame>();
		FMemory::Memcpy(Before.Get(), F.Out.Get(), sizeof(AcBridgeFrame));
		TestFalse(TEXT("An odd seq is refused"), FAcBridgeReader::CopyPublishedFrame(*F.Source, *F.Out));
		TestEqual(TEXT("A refused frame leaves Out untouched"),
			FMemory::Memcmp(Before.Get(), F.Out.Get(), sizeof(AcBridgeFrame)), 0);
	}
	{
		// Counts above capacity (a torn or hostile header) copy the whole array and no more; the
		// published count itself is delivered unchanged so consumers apply their own clamps.
		FFixture F;
		F.Source->header.object_count = AC_BRIDGE_MAX_OBJECTS + 9u;
		F.Source->header.palette_count = 0xFFFFFFFFu;
		F.Source->radar.contact_count = AC_BRIDGE_MAX_RADAR_CONTACTS * 2u;
		F.Source->particles.emitter_count = AC_BRIDGE_MAX_PARTICLE_EMITTERS + 1u;
		F.Source->particle_visuals.emitter_count = AC_BRIDGE_MAX_PARTICLE_EMITTERS + 1u;
		F.Source->particle_visuals.state_count = AC_BRIDGE_MAX_PARTICLE_VISUALS + 1u;
		F.Source->particle_cells.count = AC_BRIDGE_MAX_PARTICLE_CELLS + 1u;
		TestTrue(TEXT("Over-capacity counts still copy"), FAcBridgeReader::CopyPublishedFrame(*F.Source, *F.Out));
		TestEqual(TEXT("Published object_count is delivered as-is"),
			F.Out->header.object_count, AC_BRIDGE_MAX_OBJECTS + 9u);
		TestTrue(TEXT("Every object slot is copied at capacity"),
			PrefixEqual(F.Out->objects, F.Source->objects, AC_BRIDGE_MAX_OBJECTS));
		TestTrue(TEXT("Every palette is copied at capacity"),
			PrefixEqual(F.Out->palettes, F.Source->palettes, AC_BRIDGE_MAX_PALETTES));
		TestTrue(TEXT("Every visual state is copied at capacity"),
			PrefixEqual(F.Out->particle_visuals.states, F.Source->particle_visuals.states,
				AC_BRIDGE_MAX_PARTICLE_VISUALS));
		TestTrue(TEXT("Every cell is copied at capacity"),
			PrefixEqual(F.Out->particle_cells.cells, F.Source->particle_cells.cells,
				AC_BRIDGE_MAX_PARTICLE_CELLS));
	}
	{
		// Zero counts copy the prefixes and nothing else.
		FFixture F;
		F.Source->header.object_count = 0;
		F.Source->header.override_count = 0;
		F.Source->header.part_swap_count = 0;
		F.Source->header.pal_shift_count = 0;
		F.Source->header.palette_count = 0;
		F.Source->radar.contact_count = 0;
		F.Source->particles.emitter_count = 0;
		F.Source->particle_visuals.emitter_count = 0;
		F.Source->particle_visuals.state_count = 0;
		F.Source->particle_cells.count = 0;
		TestTrue(TEXT("An empty frame copies"), FAcBridgeReader::CopyPublishedFrame(*F.Source, *F.Out));
		TestEqual(TEXT("Empty frame header arrives"),
			FMemory::Memcmp(&F.Out->header, &F.Source->header, sizeof(AcFrameHeader)), 0);
		TestTrue(TEXT("Empty frame copies no objects"),
			PrefixDiffers(F.Out->objects, F.Source->objects, 1));
		TestTrue(TEXT("Empty frame copies no palettes"),
			PrefixDiffers(F.Out->palettes, F.Source->palettes, 1));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBridgeReaderHeldPalettesTest,
	"Mattekar.Bridge.Reader.HeldPalettes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBridgeReaderHeldPalettesTest::RunTest(const FString&)
{
	using namespace AcBridgeFrameCopyTestPrivate;
	FFixture F;
	FAcNativePaletteStamps SourceStamps;
	FAcNativePaletteStamps OutStamps;
	SourceStamps.Slots[0] = 1;
	SourceStamps.Slots[1] = 2; // Slot 2 is not numbered.
	const auto Copy = [&F, &SourceStamps, &OutStamps]()
	{
		return FAcBridgeReader::CopyPublishedFrame(*F.Source, *F.Out, nullptr, nullptr, nullptr, nullptr, nullptr,
			nullptr, &SourceStamps, &OutStamps);
	};
	TestTrue(TEXT("The first copy"), Copy());
	TestTrue(TEXT("Every palette arrives"), PrefixEqual(F.Out->palettes, F.Source->palettes, 3));

	const uint32 Held = F.Out->palettes[0].colors[5];
	for (uint32 Slot = 0; Slot < 3; ++Slot)
	{
		F.Source->palettes[Slot].colors[5] ^= 0xFFu;
	}
	SourceStamps.Slots[1] = 3;
	TestTrue(TEXT("The next copy"), Copy());
	TestEqual(TEXT("A palette Out holds is not copied"), F.Out->palettes[0].colors[5], Held);
	TestEqual(TEXT("A new one is"), F.Out->palettes[1].colors[5], F.Source->palettes[1].colors[5]);
	TestEqual(TEXT("One without a number is"), F.Out->palettes[2].colors[5], F.Source->palettes[2].colors[5]);

	OutStamps = {};
	TestTrue(TEXT("A copy into a buffer nothing is known of"), Copy());
	TestTrue(TEXT("Every palette arrives again"), PrefixEqual(F.Out->palettes, F.Source->palettes, 3));
	return true;
}

#endif
