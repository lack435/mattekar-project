#include "Util/AcBareCrownShelter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// ADR 0062 / #7962: the Winter release of a bare-crown tree's baked canopy shelter, and what it leaves alone.

namespace AcBareCrownShelterTestPrivate
{
	constexpr int32 Resolution = 128;
	constexpr float TexelM = 192.0f / Resolution;
	constexpr float RoofBaseM = 20.0f;
	constexpr float RoofRangeM = 20.0f;

	/** Cover the lower layer at every texel whose centre lies in the box, at HeightM, with a soft SDF edge
	 *  one texel outside it as the producer bakes. */
	static void CoverBox(TArray<uint8>& Plane, float MinX, float MinY, float MaxX, float MaxY, float HeightM)
	{
		const uint8 Height = static_cast<uint8>((HeightM - RoofBaseM) / RoofRangeM * 255.0f);
		for (int32 Y = 0; Y < Resolution; ++Y)
		{
			for (int32 X = 0; X < Resolution; ++X)
			{
				const float CX = (X + 0.5f) * TexelM;
				const float CY = (Y + 0.5f) * TexelM;
				const int32 Texel = (Y * Resolution + X) * 4;
				if (CX >= MinX && CX <= MaxX && CY >= MinY && CY <= MaxY)
				{
					Plane[Texel] = 200;
					Plane[Texel + 1] = Height;
				}
				else if (CX >= MinX - TexelM && CX <= MaxX + TexelM && CY >= MinY - TexelM && CY <= MaxY + TexelM &&
					Plane[Texel] < 120)
				{
					Plane[Texel] = 120;
				}
			}
		}
	}

	static uint8 SdfAt(const TArray<uint8>& Plane, float XM, float YM)
	{
		const int32 X = FMath::FloorToInt32(XM / TexelM);
		const int32 Y = FMath::FloorToInt32(YM / TexelM);
		return Plane[(Y * Resolution + X) * 4];
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBareCrownShelterReleaseTest,
	"Mattekar.Seasons.BareCrownShelter.Release",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBareCrownShelterReleaseTest::RunTest(const FString&)
{
	using namespace AcBareCrownShelterTestPrivate;
	TArray<uint8> Plane;
	Plane.Init(0, Resolution * Resolution * 4);
	// A crown 5 m up over a trunk at (80, 100); a porch roof 3 m above that crown, touching it on the east;
	// a house roof well away.
	CoverBox(Plane, 75.0f, 95.0f, 85.0f, 105.0f, 25.0f);
	CoverBox(Plane, 86.0f, 95.0f, 95.0f, 105.0f, 33.0f);
	CoverBox(Plane, 30.0f, 30.0f, 45.0f, 45.0f, 26.0f);
	const TArray<uint8> Baked = Plane;

	TestFalse(TEXT("no crown changes nothing"),
		AcBareCrownShelter::Release(Plane, Resolution, RoofBaseM, RoofRangeM, {}));
	TestTrue(TEXT("no crown leaves the baked plane"), Plane == Baked);

	const AcBareCrownShelter::FCrown Crown{80.0f, 100.0f, 20.0f, 1.0f};
	TestTrue(TEXT("the crown is released"),
		AcBareCrownShelter::Release(Plane, Resolution, RoofBaseM, RoofRangeM, MakeArrayView(&Crown, 1)));
	TestEqual(TEXT("under the trunk is light shelter"), SdfAt(Plane, 80.0f, 100.0f), AcBareCrownShelter::ReleasedSdf);
	TestEqual(TEXT("the crown's rim is light shelter"), SdfAt(Plane, 75.5f, 95.5f), AcBareCrownShelter::ReleasedSdf);
	TestEqual(TEXT("the soft edge outside the crown keeps no ring"), SdfAt(Plane, 80.0f, 93.8f),
		AcBareCrownShelter::ReleasedSdf);
	TestEqual(TEXT("a roof at another height stays sheltered"), SdfAt(Plane, 88.0f, 100.0f), static_cast<uint8>(200));
	TestEqual(TEXT("a distant roof stays sheltered"), SdfAt(Plane, 37.0f, 37.0f), static_cast<uint8>(200));

	// A tree whose crown the bake did not record, 2 m beside a house: its trunk texel is open, so the roof
	// within its reach is not taken for its crown.
	TArray<uint8> Roofed = Baked;
	const AcBareCrownShelter::FCrown Beside{47.0f, 37.0f, 20.0f, 1.0f};
	TestFalse(TEXT("a roof beside an unrecorded crown keeps its shelter"),
		AcBareCrownShelter::Release(Roofed, Resolution, RoofBaseM, RoofRangeM, MakeArrayView(&Beside, 1)));
	TestFalse(TEXT("a malformed plane is left alone"),
		AcBareCrownShelter::Release(Roofed, Resolution + 1, RoofBaseM, RoofRangeM, MakeArrayView(&Crown, 1)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBareCrownShelterJoinedRoofTest,
	"Mattekar.Seasons.BareCrownShelter.JoinedRoof",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBareCrownShelterJoinedRoofTest::RunTest(const FString&)
{
	using namespace AcBareCrownShelterTestPrivate;
	TArray<uint8> Plane;
	Plane.Init(0, Resolution * Resolution * 4);
	// A tree beside a long porch whose roof, at crown height, runs on from the crown well past its reach (eaves
	// over the trunk give the same joined cover): the fill is ambiguous, so nothing is released.
	CoverBox(Plane, 146.0f, 56.0f, 154.0f, 64.0f, 25.0f);
	CoverBox(Plane, 154.0f, 56.0f, 175.0f, 64.0f, 25.5f);
	const TArray<uint8> Baked = Plane;
	const AcBareCrownShelter::FCrown Crown{150.0f, 60.0f, 20.0f, 1.0f};
	TestFalse(TEXT("a crown joined to a roof is left alone"),
		AcBareCrownShelter::Release(Plane, Resolution, RoofBaseM, RoofRangeM, MakeArrayView(&Crown, 1)));
	TestTrue(TEXT("the porch keeps its shelter"), Plane == Baked);

	// Two joined crowns, the second running on into a long roof: they share one surface that runs past both,
	// so neither is released.
	TArray<uint8> Row;
	Row.Init(0, Resolution * Resolution * 4);
	CoverBox(Row, 110.0f, 100.0f, 160.0f, 110.0f, 25.0f);
	const TArray<uint8> RowBaked = Row;
	const AcBareCrownShelter::FCrown Pair[] = {{114.0f, 105.0f, 20.0f, 1.0f}, {122.0f, 105.0f, 20.0f, 1.0f}};
	TestFalse(TEXT("a crown handing on to a joined roof is left alone"),
		AcBareCrownShelter::Release(Row, Resolution, RoofBaseM, RoofRangeM, MakeArrayView(Pair)));
	TestTrue(TEXT("the joined roof keeps its shelter"), Row == RowBaked);

	// A crown whose cover runs into a second crown's reach on a roof edge that is not that crown's canopy: the
	// second crown's own canopy closes apart, but the roof runs on past both, so only the second is released.
	TArray<uint8> Apart;
	Apart.Init(0, Resolution * Resolution * 4);
	CoverBox(Apart, 95.0f, 55.0f, 106.0f, 65.0f, 25.0f);
	CoverBox(Apart, 106.0f, 55.0f, 140.0f, 57.0f, 25.0f);
	CoverBox(Apart, 110.0f, 62.0f, 116.0f, 68.0f, 25.0f);
	const AcBareCrownShelter::FCrown Neighbours[] = {{100.0f, 60.0f, 20.0f, 1.0f}, {113.0f, 65.0f, 20.0f, 1.0f}};
	TestTrue(TEXT("the closed crown is released"),
		AcBareCrownShelter::Release(Apart, Resolution, RoofBaseM, RoofRangeM, MakeArrayView(Neighbours)));
	TestEqual(TEXT("the closed crown is light shelter"), SdfAt(Apart, 113.0f, 65.0f), AcBareCrownShelter::ReleasedSdf);
	TestEqual(TEXT("the crown joined to the roof keeps its shelter"), SdfAt(Apart, 100.0f, 60.0f),
		static_cast<uint8>(200));
	TestEqual(TEXT("the roof keeps its shelter inside the other crown's reach"), SdfAt(Apart, 113.0f, 56.0f),
		static_cast<uint8>(200));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBareCrownShelterOverlapTest,
	"Mattekar.Seasons.BareCrownShelter.Overlap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBareCrownShelterOverlapTest::RunTest(const FString&)
{
	using namespace AcBareCrownShelterTestPrivate;
	TArray<uint8> Plane;
	Plane.Init(0, Resolution * Resolution * 4);
	// Two trees under one joined canopy. The first's reach already releases the second's trunk; the second
	// still fills the far side of the canopy, beyond the first's reach.
	CoverBox(Plane, 110.0f, 100.0f, 131.0f, 110.0f, 25.0f);
	const AcBareCrownShelter::FCrown Crowns[] = {{114.0f, 105.0f, 20.0f, 1.0f}, {122.0f, 105.0f, 20.0f, 1.0f}};
	TestTrue(TEXT("the canopy is released"),
		AcBareCrownShelter::Release(Plane, Resolution, RoofBaseM, RoofRangeM, MakeArrayView(Crowns)));
	TestEqual(TEXT("the second tree's far side is light shelter"), SdfAt(Plane, 130.0f, 105.0f),
		AcBareCrownShelter::ReleasedSdf);
	TestEqual(TEXT("the first tree's side is light shelter"), SdfAt(Plane, 111.0f, 105.0f),
		AcBareCrownShelter::ReleasedSdf);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEvergreenShelterTest,
	"Mattekar.Seasons.BareCrownShelter.Evergreen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEvergreenShelterTest::RunTest(const FString&)
{
	using namespace AcBareCrownShelterTestPrivate;
	using namespace AcBareCrownShelter;
	// Both layers can carry the same evergreen, each with a hard edge. Snow needs both to soften.
	TArray<uint8> Plane;
	Plane.Init(0, Resolution * Resolution * 4);
	CoverBox(Plane, 78.0f, 98.0f, 85.0f, 102.0f, 22.0f);
	for (int32 Index = 0; Index < Plane.Num(); Index += 4)
	{
		Plane[Index + 2] = Plane[Index];
		Plane[Index + 3] = 60;
	}
	const FCrown Fir{81.75f, 99.75f, 20.0f, 1.0f, EvergreenRadius(0x02000256)};
	const TConstArrayView<FCrown> Trees(&Fir, 1);
	TestTrue(TEXT("the fir releases its skirt"), Release(Plane, Resolution, RoofBaseM, RoofRangeM, Trees));
	const uint8 Trunk = SdfAt(Plane, Fir.X, Fir.Y);
	const uint8 Branch = SdfAt(Plane, Fir.X + TexelM, Fir.Y);
	const uint8 Rim = SdfAt(Plane, Fir.X + 2 * TexelM, Fir.Y);
	TestTrue(TEXT("the trunk keeps partial shelter denser than bare wood"), Trunk > ReleasedSdf && Trunk < 165);
	TestTrue(TEXT("shelter falls off toward the skirt"), Trunk > Branch && Branch > Rim && Rim < ReleasedSdf);
	TestTrue(TEXT("no ring outside the skirt"), SdfAt(Plane, Fir.X + 3 * TexelM, Fir.Y) <= Rim);
	const int32 Centre = (66 * Resolution + 54) * 4;
	TestEqual(TEXT("upper cover softened too"), Plane[Centre + 2], Trunk);
	TestEqual(TEXT("upper height unchanged"), Plane[Centre + 3], static_cast<uint8>(60));

	Plane.Init(0, Resolution * Resolution * 4);
	CoverBox(Plane, 83.0f, 98.0f, 85.0f, 102.0f, 23.0f);
	Plane[Centre + 2] = 200;
	Plane[Centre + 3] = 80;
	TestFalse(TEXT("a small roof beside the trunk stays sheltered"),
		Release(Plane, Resolution, RoofBaseM, RoofRangeM, Trees));
	CoverBox(Plane, 80.0f, 98.0f, 95.0f, 102.0f, 23.0f);
	TestFalse(TEXT("a joined porch beyond the skirt stays sheltered"),
		Release(Plane, Resolution, RoofBaseM, RoofRangeM, Trees));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBareCrownShelterModelsTest,
	"Mattekar.Seasons.BareCrownShelter.Models",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBareCrownShelterModelsTest::RunTest(const FString&)
{
	TestTrue(TEXT("the wind broadleaf goes bare"), AcBareCrownShelter::HasBareWinterCrown(0x02000246));
	TestTrue(TEXT("a birch goes bare"), AcBareCrownShelter::HasBareWinterCrown(0x0200062B));
	TestTrue(TEXT("the large green wetland tree goes bare"), AcBareCrownShelter::HasBareWinterCrown(0x020003EE));
	TestTrue(TEXT("the yellow wetland tree goes bare"), AcBareCrownShelter::HasBareWinterCrown(0x020012FD));
	TestTrue(TEXT("the forked water tree goes bare"), AcBareCrownShelter::HasBareWinterCrown(0x02000A38));
	TestFalse(TEXT("a conifer keeps its needles"), AcBareCrownShelter::HasBareWinterCrown(0x020002DA));
	TestFalse(TEXT("a flowering bush keeps its cover"), AcBareCrownShelter::HasBareWinterCrown(0x020007A3));
	TestFalse(TEXT("a giant mushroom has no crown"), AcBareCrownShelter::HasBareWinterCrown(0x02000B38));
	return true;
}

#endif
