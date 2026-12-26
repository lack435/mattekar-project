#include "AcWeaponElement.h"
#include "AcEnvironmentPresentationState.h"
#include "AcWeaponElementPlacement.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeaponElementWindExposureTest,
	"AcBridge.WeaponElement.WindExposure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWeaponElementWindExposureTest::RunTest(const FString&)
{
	FAcEnvironmentPresentationState Environment;
	TestEqual(TEXT("no environment publication is still air"), AcWeaponElement::GetWindExposure(Environment), 0.0f);

	Environment.bValid = true;
	Environment.bWeatherValid = true;
	Environment.ExteriorExposure = 0.6f;
	Environment.ShelterAmount = 0.5f;
	TestEqual(TEXT("outside, shelter takes the conservative share"), AcWeaponElement::GetWindExposure(Environment), 0.5f);

	Environment.bIndoors = true;
	TestEqual(TEXT("an interior of unknown kind stays still"), AcWeaponElement::GetWindExposure(Environment), 0.0f);

	Environment.ExteriorExposure = 0.15f;
	Environment.ShelterAmount = 0.85f;
	Environment.bDungeonBreeze = true;
	TestEqual(TEXT("a dungeon's own breeze ignores the shelter floor"), AcWeaponElement::GetWindExposure(Environment), 1.0f);

	Environment.bWeatherValid = false;
	TestEqual(TEXT("invalid weather stills the breeze too"), AcWeaponElement::GetWindExposure(Environment), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeaponElementWarmUpTest,
	"AcBridge.WeaponElement.WarmUp", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWeaponElementWarmUpTest::RunTest(const FString&)
{
	TestEqual(TEXT("one just lit builds up from nothing"), AcWeaponElement::GetWarmUpTicks(0.0), 0);
	TestEqual(TEXT("a clock that went back warms nothing"), AcWeaponElement::GetWarmUpTicks(-5.0), 0);
	TestEqual(TEXT("one lit a second ago gets a second"), AcWeaponElement::GetWarmUpTicks(1.05), 10);
	TestEqual(TEXT("one lit long ago gets no more than the longest"), AcWeaponElement::GetWarmUpTicks(3600.0),
		AcWeaponElement::GetWarmUpTicks(AcWeaponElement::MaxWarmUpSeconds));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeaponElementTest,
	"AcBridge.WeaponElement.Blade", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** A sword along Direction: a 20 cm grip behind the origin, a 16 cm guard at it, and a 90 cm blade 4 cm wide (across
 *  Width) and 0.6 cm thick, its flat across Width. BowCm curves the blade across Width, peaking halfway up. */
static TArray<FVector3f> AcMakeSword(const FVector& Direction, const FVector& Width, double BowCm = 0.0)
{
	const FVector Thickness = Direction ^ Width;
	TArray<FVector3f> Vertices;
	auto AddBox = [&](double From, double To, double HalfWidth, double HalfThickness)
	{
		for (const double Along : {From, To})
		{
			for (const double Across : {-HalfWidth, HalfWidth})
			{
				for (const double Through : {-HalfThickness, HalfThickness})
				{
					Vertices.Add(FVector3f(Direction * Along + Width * Across + Thickness * Through));
				}
			}
		}
	};
	AddBox(-20.0, 0.0, 1.5, 1.5);
	AddBox(-1.0, 1.0, 8.0, 1.5);
	// A real blade carries many more vertices than its guard: a ring every 10 cm.
	for (double Along = 0.0; Along <= 90.0; Along += 10.0)
	{
		const double Fraction = Along / 90.0;
		const FVector Bow = Width * (BowCm * 4.0 * Fraction * (1.0 - Fraction));
		for (const double Across : {-2.0, 2.0})
		{
			for (const double Through : {-0.3, 0.3})
			{
				Vertices.Add(FVector3f(Direction * Along + Bow + Width * Across + Thickness * Through));
			}
		}
	}
	return Vertices;
}

/** An arrow (#3567): a shaft with rings only at its ends and an arrowhead of a few vertices, its hook at the point. Too
 *  sparse to be a ball, the head is solved with its hook, a small ball at the point, not one mid-shaft; the tip is the
 *  arrow's front third, however wide its fletching at the nock (a guard to a sword's solve). */
static void AcTestArrowHead(FAutomationTestBase& Test)
{
	TArray<FVector3f> Arrow;
	for (const double Along : {0.0, 92.0})
	{
		for (const double Round : {0.0, 0.5 * UE_DOUBLE_PI, UE_DOUBLE_PI, 1.5 * UE_DOUBLE_PI})
		{
			Arrow.Add(FVector3f(0.4 * FMath::Cos(Round), 0.4 * FMath::Sin(Round), Along));
		}
	}
	Arrow.Append({FVector3f(1.0f, 0.0f, 95.0f), FVector3f(-1.0f, 0.0f, 95.0f), FVector3f(0.0f, 0.0f, 100.0f)});
	// Fletching at the nock, wide enough to read as a guard.
	for (const float Along : {1.0f, 13.0f})
	{
		Arrow.Append({FVector3f(3.5f, 0.0f, Along), FVector3f(-3.5f, 0.0f, Along), FVector3f(0.0f, 3.5f, Along),
			FVector3f(0.0f, -3.5f, Along)});
	}
	const TArray<FVector> Hooks = {FVector(0.0, 0.0, 100.0)};
	AcWeaponElement::FBlade Blade;
	Test.TestTrue(TEXT("an arrow's head solves"),
		AcWeaponElement::SolveBlade(Hooks, Arrow, AcWeaponElement::EBladeExtent::Head, Blade));
	Test.TestTrue(TEXT("an arrowhead is a small ball"), Blade.LengthCm <= 8.0);
	Test.TestTrue(TEXT("at the point, not mid-shaft"), (Blade.Start + Blade.Axis * (0.5 * Blade.LengthCm)).Z > 93.0);

	// The ammo's tip: the front third or so of the arrow, from the shaft behind the head to the point.
	Test.TestTrue(TEXT("an arrow's tip solves"),
		AcWeaponElement::SolveBlade(Hooks, Arrow, AcWeaponElement::EBladeExtent::Tip, Blade));
	Test.TestEqual(TEXT("the tip starts a third of the way back from the point"), Blade.Start.Z, 65.0, 1.0);
	Test.TestEqual(TEXT("and reaches the point"), Blade.Start.Z + Blade.LengthCm, 100.0, 1.0);

	// The fire arrows' Setup (0x020003CE) has its origin at the head, its shaft and fletching reaching away from it, and
	// retail's hooks at the head (#4566): the tip is still the head's end, not the far end of the shaft.
	TArray<FVector3f> HeadFirst;
	for (const FVector3f& Point : Arrow)
	{
		HeadFirst.Add(FVector3f(Point.X, Point.Y, Point.Z - 100.0f));
	}
	const TArray<FVector> HeadHooks = {FVector(0.0, 0.0, -2.0)};
	Test.TestTrue(TEXT("an arrow with its origin at the head solves"),
		AcWeaponElement::SolveBlade(HeadHooks, HeadFirst, AcWeaponElement::EBladeExtent::Tip, Blade));
	Test.TestTrue(TEXT("its tip runs toward the head"), Blade.Axis.Z > 0.9);
	Test.TestEqual(TEXT("from a third of the way back"), Blade.Start.Z, -35.0, 1.0);
	Test.TestEqual(TEXT("to the point"), Blade.Start.Z + Blade.LengthCm, 0.0, 1.0);
}

/** The core profile (#3276): a straight blade's is its profile; a spike standing off the blade's side between two
 *  stations (the Weeping Bow's limbs) widens the profile, whose stretch reaches it, and not the core, the metal at the
 *  station itself. */
static void AcTestCoreProfile(FAutomationTestBase& Test, const TArray<FVector3f>& Sword, const TArray<FVector>& Hooks)
{
	constexpr int32 Middle = AcWeaponElement::BladeProfileStations / 2;
	AcWeaponElement::FBlade Blade;
	Test.TestTrue(TEXT("a sword solves for its core"),
		AcWeaponElement::SolveBlade(Hooks, Sword, AcWeaponElement::EBladeExtent::Hooks, Blade));
	for (const FVector4f& Station : Blade.CoreProfile)
	{
		Test.TestEqual(TEXT("a straight blade's core has its width"), Station.Z, 2.0f, 1e-3f);
	}
	TArray<FVector3f> Spiked = Sword;
	for (const float Across : {2.0f, 12.0f})
	{
		for (const float Through : {-0.3f, 0.3f})
		{
			Spiked.Add(FVector3f(Through, Across, 50.0f));
		}
	}
	Test.TestTrue(TEXT("a spiked sword solves"),
		AcWeaponElement::SolveBlade(Hooks, Spiked, AcWeaponElement::EBladeExtent::Hooks, Blade));
	Test.TestTrue(TEXT("the spike widens the profile beside it"), Blade.Profile[Middle].Z > 4.0f);
	Test.TestEqual(TEXT("but not the core"), Blade.CoreProfile[Middle].Z, 2.0f, 1e-3f);
	// The spike moves (and tilts a little) the blade's line off the sword's own, so the centre is measured in the
	// sword's frame: on the 4 cm blade, not out toward the spike.
	const double CoreAcross = (Blade.Start | Blade.WidthAxis) + Blade.CoreProfile[Middle].X;
	Test.TestEqual(TEXT("whose centre stays on the blade"), CoreAcross, 0.0, 1.0);
}

/** Sources in open air move onto the metal (#3276, the Good Flaming Isparian and Acid Crossbows), measured to its
 *  surface. A limb of boxes along Z; beyond the top and bottom hooks, two small pieces 28 cm apart, whose middle lies
 *  about 14 cm from both; a spur beside the top end, outside the end piece's reach but nearer its middle than the pieces
 *  are; a hook 4 cm beside the thin limb, as retail's hooks on the Classic mesh hang beside a Remastered one of another
 *  shape; and one inside a thick piece, 3 cm from its surface, which stays. Without triangles nothing moves. */
static void AcTestEndSourceOnMetal(FAutomationTestBase& Test)
{
	TArray<FVector3f> Mesh;
	TArray<uint32> Triangles;
	// A box from (X - Half, Y - Half, From) to (X + Half, Y + Half, To), its six faces as twelve triangles.
	const auto AddBox = [&Mesh, &Triangles](float X, float Y, float From, float To, float Half)
	{
		const uint32 First = static_cast<uint32>(Mesh.Num());
		for (const float Along : {From, To})
		{
			Mesh.Append({FVector3f(X - Half, Y - Half, Along), FVector3f(X + Half, Y - Half, Along),
				FVector3f(X + Half, Y + Half, Along), FVector3f(X - Half, Y + Half, Along)});
		}
		const uint32 Quads[6][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
		for (const auto& Quad : Quads)
		{
			Triangles.Append({First + Quad[0], First + Quad[1], First + Quad[2], First + Quad[0], First + Quad[2],
				First + Quad[3]});
		}
	};
	AddBox(0.0f, 0.0f, -80.0f, 80.0f, 1.0f);
	for (const float Sign : {1.0f, -1.0f})
	{
		AddBox(0.0f, 0.0f, Sign * 82.0f - 0.5f, Sign * 82.0f + 0.5f, 1.0f);
		AddBox(0.0f, 0.0f, Sign * 110.0f - 0.5f, Sign * 110.0f + 0.5f, 1.0f);
	}
	AddBox(10.0f, 0.0f, 95.5f, 96.5f, 0.5f);
	AddBox(0.0f, 0.0f, -45.0f, -35.0f, 6.0f);
	const FVector Beside(0, 5, 40);
	const FVector Inside(3, 0, -40);
	const TArray<FVector> Hooks = {FVector(0, 0, 80), FVector(0, 0, -80), Beside, Inside};
	AcWeaponElement::FBlade Blade;
	Test.TestTrue(TEXT("a limb with split end pieces solves"),
		AcWeaponElement::SolveBlade(Hooks, Mesh, AcWeaponElement::EBladeExtent::Hooks, Blade, Triangles));
	Test.TestEqual(TEXT("every hook is a source"), Blade.HookCount, 4);
	const auto SourceAt = [&Blade](int32 Hook)
	{
		return Blade.Start + Blade.Axis * Blade.Hooks[Hook].X + Blade.WidthAxis * Blade.Hooks[Hook].Y +
			(Blade.Axis ^ Blade.WidthAxis) * Blade.Hooks[Hook].Z;
	};
	int32 Moved = 0;
	for (int32 Hook = 0; Hook < Blade.HookCount; ++Hook)
	{
		const FVector Source = SourceAt(Hook);
		if (Blade.Hooks[Hook].W > 0.0f)
		{
			++Moved;
			// On one of the end piece's own boxes, not the spur beside it nearer its middle.
			const double End = FMath::Abs(Source.Z);
			Test.TestTrue(TEXT("an end source in open air moves onto its own piece"),
				FMath::Abs(Source.X) <= 1.01 && FMath::Abs(Source.Y) <= 1.01 &&
				((End >= 81.49 && End <= 82.51) || (End >= 109.49 && End <= 110.51)));
		}
		else if (Source.Z > 0.0)
		{
			Test.TestTrue(TEXT("a hook beside the thin limb moves onto its surface"),
				FVector::Dist(Source, FVector(0, 1, 40)) < 0.01);
		}
		else
		{
			Test.TestTrue(TEXT("a hook inside a thick piece stays"), FVector::Dist(Source, Inside) < 0.01);
		}
	}
	Test.TestEqual(TEXT("both tip hooks move onto their end pieces"), Moved, 2);

	// Without triangles there is no surface to measure, and the hook beside the limb stays where retail put it.
	Test.TestTrue(TEXT("the limb solves without its triangles"),
		AcWeaponElement::SolveBlade(Hooks, Mesh, AcWeaponElement::EBladeExtent::Hooks, Blade));
	bool bBeside = false;
	for (int32 Hook = 0; Hook < Blade.HookCount; ++Hook)
	{
		bBeside |= FVector::Dist(SourceAt(Hook), Beside) < 0.01;
	}
	Test.TestTrue(TEXT("without triangles the hook beside the limb stays"), bBeside);
}

bool FAcWeaponElementTest::RunTest(const FString& Parameters)
{
	constexpr AcWeaponElement::EBladeExtent ByHooks = AcWeaponElement::EBladeExtent::Hooks;
	constexpr AcWeaponElement::EBladeExtent WholeWeapon = AcWeaponElement::EBladeExtent::WholeWeapon;
	// Flaming Tachi-like: hooks up the blade from 30 to 90 cm.
	const TArray<FVector3f> Sword = AcMakeSword(FVector::UpVector, FVector::RightVector);
	const TArray<FVector> Hooks = {FVector(0, 0, 30), FVector(0, 0, 50), FVector(0, 0, 70), FVector(0, 0, 90)};
	AcWeaponElement::FBlade Blade;
	TestTrue(TEXT("a sword with hooks solves"), AcWeaponElement::SolveBlade(Hooks, Sword, ByHooks, Blade));
	TestTrue(TEXT("the blade runs up the sword"), Blade.Axis.Equals(FVector::UpVector, 1e-3));
	TestEqual(TEXT("it starts just past the guard despite high hooks"), Blade.Start.Z, 1.5, 1e-3);
	TestEqual(TEXT("it ends at the tip"), Blade.Start.Z + Blade.LengthCm, 90.0, 1e-3);
	TestEqual(TEXT("its width is the blade's, not the guard's"), Blade.HalfWidthCm, 2.0, 1e-3);
	TestTrue(TEXT("its flat lies across the blade's width"), FMath::Abs(Blade.WidthAxis | FVector::RightVector) > 0.999);
	TestEqual(TEXT("its thickness is the blade's"), Blade.HalfThicknessCm, 0.5, 1e-3);
	constexpr int32 Middle = AcWeaponElement::BladeProfileStations / 2;
	constexpr int32 Tip = AcWeaponElement::BladeProfileStations - 1;
	for (const FVector4f& Station : Blade.Profile)
	{
		TestTrue(TEXT("a straight blade's profile stays on its line"), FMath::Abs(Station.X) < 0.05f && FMath::Abs(Station.Y) < 0.05f);
		TestEqual(TEXT("a straight blade's profile has its width"), Station.Z, 2.0f, 1e-3f);
	}
	TestEqual(TEXT("four hooks are all handed on"), Blade.HookCount, 4);
	TestTrue(TEXT("the hooks sit in the blade's frame, from its start"),
		FVector3f(Blade.Hooks[0]).Equals(FVector3f(28.5f, 0.0f, 0.0f), 1e-3f) &&
		FVector3f(Blade.Hooks[3]).Equals(FVector3f(88.5f, 0.0f, 0.0f), 1e-3f));
	TestEqual(TEXT("a hook with nothing beyond it keeps the metal's own radius"), Blade.Hooks[3].W, 0.0f);

	// A bow's card and motes share their hooks (tips and grip); a sword with more hooks than fit keeps its ends.
	const TArray<FVector> Shared = {FVector(0, 0, 88), FVector(0, 0, 88.5), FVector(0, 0, 40), FVector(0, 0, 40.2)};
	TestTrue(TEXT("shared hooks solve"), AcWeaponElement::SolveBlade(Shared, Sword, ByHooks, Blade));
	TestEqual(TEXT("coincident hooks are one point"), Blade.HookCount, 2);
	const TArray<FVector> Many = {FVector(0, 0, 10), FVector(0, 0, 25), FVector(0, 0, 40), FVector(0, 0, 55),
		FVector(0, 0, 70), FVector(0, 0, 85)};
	TestTrue(TEXT("many hooks solve"), AcWeaponElement::SolveBlade(Many, Sword, ByHooks, Blade));
	TestEqual(TEXT("at most four hooks are handed on"), Blade.HookCount, AcWeaponElement::MaxBladeHooks);
	TestEqual(TEXT("the nearest hook is kept"), Blade.Hooks[0].X + static_cast<float>(Blade.Start.Z), 10.0f, 1e-3f);
	TestEqual(TEXT("the farthest hook moves onto the end beyond it"), Blade.Hooks[3].X + static_cast<float>(Blade.Start.Z),
		90.0f, 1e-3f);
	TestTrue(TEXT("the kept hooks run along the blade"), Blade.Hooks[1].X < Blade.Hooks[2].X);
	TestTrue(TEXT("hooks re-solve on the Tachi"), AcWeaponElement::SolveBlade(Hooks, Sword, ByHooks, Blade));
	const TArray<FVector4f> OverlayHooks = AcWeaponElement::GetOverlayHooks(Blade);
	TestEqual(TEXT("the overlay gets every hook"), OverlayHooks.Num(), 4);
	TestTrue(TEXT("an overlay hook keeps its point"), FVector3f(OverlayHooks[1]).Equals(FVector3f(Blade.Hooks[1]), 1e-3f));
	TestEqual(TEXT("its radius is the metal's there, with room for a set gem"), OverlayHooks[1].W, 2.0f * 1.3f, 1e-3f);

	// A bow: a thin limb with a crystal on each tip. Retail hooks each crystal at its base (and one at the grip); the
	// effect's source is the crystal itself, the end piece beyond the hook, and the grip hook stays put.
	TArray<FVector3f> Bow;
	auto AddRing = [&Bow](double Along, double Half)
	{
		for (const double Across : {-Half, Half})
		{
			for (const double Through : {-Half, Half})
			{
				Bow.Add(FVector3f(FVector(Across, Through, Along)));
			}
		}
	};
	for (double Along = -80.0; Along <= 80.0; Along += 10.0)
	{
		AddRing(Along, 1.0);
	}
	for (const double Along : {80.0, 86.0, 92.0})
	{
		AddRing(Along, 3.0);
		AddRing(-Along, 3.0);
	}
	const TArray<FVector> BowHooks = {FVector(0, 0, 80), FVector(0, 0, -80), FVector(0, 0, 0)};
	TestTrue(TEXT("a bow solves"), AcWeaponElement::SolveBlade(BowHooks, Bow, ByHooks, Blade));
	TestEqual(TEXT("a bow keeps its three sources"), Blade.HookCount, 3);
	int32 Moved = 0;
	for (int32 Hook = 0; Hook < Blade.HookCount; ++Hook)
	{
		const FVector World = Blade.Start + Blade.Axis * Blade.Hooks[Hook].X + Blade.WidthAxis * Blade.Hooks[Hook].Y +
			(Blade.Axis ^ Blade.WidthAxis) * Blade.Hooks[Hook].Z;
		if (Blade.Hooks[Hook].W > 0.0f)
		{
			++Moved;
			TestTrue(TEXT("a tip source sits in its crystal, beyond the hook"), FMath::Abs(World.Z) > 86.0);
			TestTrue(TEXT("a tip source's radius is its crystal's"), Blade.Hooks[Hook].W > 3.0f);
		}
		else
		{
			TestTrue(TEXT("the grip source stays on the grip"), World.Size() < 0.5);
		}
	}
	TestEqual(TEXT("both tips move onto their crystals"), Moved, 2);
	// Held in its middle, hooks out both ways (#3276): crystal to crystal, not from the near hook (a crossbow lost its
	// near arm's tip).
	TestEqual(TEXT("a bow's blade starts at its near crystal"), FMath::Abs(Blade.Start.Z), 92.0, 1e-3);
	TestEqual(TEXT("and runs to the far one"), Blade.LengthCm, 184.0, 1e-3);

	// A curved blade (a tachi's bow): one straight line has to widen to hold it; the profile follows the metal.
	const TArray<FVector3f> Curved = AcMakeSword(FVector::UpVector, FVector::RightVector, 6.0);
	TestTrue(TEXT("a curved sword solves"), AcWeaponElement::SolveBlade(Hooks, Curved, ByHooks, Blade));
	TestTrue(TEXT("a bow widens the straight-line extent"), Blade.HalfWidthCm > 3.0);
	float LowestCentre = TNumericLimits<float>::Max();
	float HighestCentre = TNumericLimits<float>::Lowest();
	for (const FVector4f& Station : Blade.Profile)
	{
		LowestCentre = FMath::Min(LowestCentre, Station.X);
		HighestCentre = FMath::Max(HighestCentre, Station.X);
		TestTrue(TEXT("the profile keeps the metal's own width"), Station.Z < 2.4f);
	}
	TestTrue(TEXT("the profile's centre line follows the bow"), HighestCentre - LowestCentre > 3.0f);
	TestTrue(TEXT("the profile bows back in to the tip"), Blade.Profile[Middle].X - Blade.Profile[Tip].X > 3.0f);
	AcTestCoreProfile(*this, Sword, Hooks);
	AcTestEndSourceOnMetal(*this);

	// Hooks right down to the guard (the Flaming Tachi's live frame): the guard's quillons must not set the width.
	const TArray<FVector> LowHooks = {FVector(0, 0, 3), FVector(0, 0, 45), FVector(0, 0, 88)};
	TestTrue(TEXT("hooks at the guard solve"), AcWeaponElement::SolveBlade(LowHooks, Sword, ByHooks, Blade));
	TestEqual(TEXT("the stretch starts just past the guard, not on it"), Blade.Start.Z, 1.5, 1e-3);
	TestEqual(TEXT("the guard does not widen the blade"), Blade.HalfWidthCm, 2.0, 1e-3);
	TestEqual(TEXT("nor its profile at the hilt end"), Blade.Profile[0].Z, 2.0f, 1e-3f);

	// Hooks low on the blade, nearer the hilt than the mesh's middle (the Flaming Long Sword): the blade still runs
	// to the tip, the side reaching farther from the grip, not back over the guard and grip.
	const TArray<FVector> HiltHooks = {FVector(0, 0, 5), FVector(0, 0, 15), FVector(0, 0, 25)};
	TestTrue(TEXT("hilt-heavy hooks solve"), AcWeaponElement::SolveBlade(HiltHooks, Sword, ByHooks, Blade));
	TestTrue(TEXT("hilt-heavy hooks still point the blade at the tip"), Blade.Axis.Equals(FVector::UpVector, 1e-3));
	TestEqual(TEXT("hilt-heavy hooks start past the guard"), Blade.Start.Z, 1.5, 1e-3);
	TestEqual(TEXT("hilt-heavy hooks reach the tip"), Blade.Start.Z + Blade.LengthCm, 90.0, 1e-3);
	TestEqual(TEXT("hilt-heavy hooks keep the blade's width"), Blade.HalfWidthCm, 2.0, 1e-3);

	// A lone hook on the grip itself: the blade is the long side, and the effect does not run into the hilt.
	const TArray<FVector> GripHook = {FVector::ZeroVector};
	TestTrue(TEXT("a hook on the grip solves"), AcWeaponElement::SolveBlade(GripHook, Sword, ByHooks, Blade));
	TestTrue(TEXT("a grip hook still points the blade at the tip"), Blade.Axis.Equals(FVector::UpVector, 1e-3));
	TestTrue(TEXT("a grip hook's stretch stays off the hilt"), Blade.Start.Z > -1e-3);
	TestEqual(TEXT("a grip hook's stretch reaches the tip"), Blade.Start.Z + Blade.LengthCm, 90.0, 1e-3);

	// The same sword held the other way round: the hooks still pick the striking end.
	const TArray<FVector3f> Reversed = AcMakeSword(-FVector::ForwardVector, FVector::UpVector);
	const TArray<FVector> ReversedHooks = {FVector(-60, 0, 0)};
	TestTrue(TEXT("a lone hook solves"), AcWeaponElement::SolveBlade(ReversedHooks, Reversed, ByHooks, Blade));
	TestTrue(TEXT("the blade points at the hook's end"), Blade.Axis.Equals(-FVector::ForwardVector, 1e-3));
	TestTrue(TEXT("a lone hook still reaches the tip"), FMath::IsNearlyEqual(-(Blade.Start.X - Blade.LengthCm), 90.0, 1e-3));
	TestTrue(TEXT("and begins before the hook"), -Blade.Start.X < 60.0);
	TestEqual(TEXT("the reversed sword also reaches its guard"), -Blade.Start.X, 1.5, 1e-3);
	TestEqual(TEXT("rotation does not swap blade width and thickness"), Blade.HalfWidthCm, 2.0, 1e-3);

	// Lightning Tachi regression: the grip is the origin, the guard is above it, and the first hook is halfway up.
	TArray<FVector3f> RaisedGuard = Sword;
	for (FVector3f& Vertex : RaisedGuard)
	{
		Vertex.Z += 8.0f;
	}
	const TArray<FVector> HighHooks = {FVector(0, 0, 55), FVector(0, 0, 90)};
	TestTrue(TEXT("sparse high hooks with a raised guard solve"), AcWeaponElement::SolveBlade(HighHooks, RaisedGuard, ByHooks, Blade));
	TestEqual(TEXT("coverage extends to the raised guard"), Blade.Start.Z, 9.5, 1e-3);
	TestEqual(TEXT("extended coverage keeps the same tip"), Blade.Start.Z + Blade.LengthCm, 98.0, 1e-3);

	// A broad feature on only one side is not a sword guard (for example a small axe head).
	TArray<FVector3f> OneSided = Sword;
	for (FVector3f& Vertex : OneSided)
	{
		Vertex.Y = FMath::Max(Vertex.Y, -2.0f);
	}
	TestTrue(TEXT("a one-sided protrusion solves"), AcWeaponElement::SolveBlade(HighHooks, OneSided, ByHooks, Blade));
	TestTrue(TEXT("a one-sided protrusion retains hook-based coverage"), Blade.Start.Z > 30.0);

	TArray<FVector3f> RoundShaft = Sword;
	for (FVector3f& Vertex : RoundShaft)
	{
		Vertex.X *= 6.0f;
	}
	TestTrue(TEXT("a round shaft solves"), AcWeaponElement::SolveBlade(HighHooks, RoundShaft, ByHooks, Blade));
	TestTrue(TEXT("a round shaft retains hook-based coverage"), Blade.Start.Z > 30.0);

	// Lightning electrifies the whole weapon beyond the hand. A single spark hook at the tip (the Lightning Spear's
	// one emitter point) only says which end strikes: a sword starts just past its guard, a shaft at the grip.
	const TArray<FVector> TipHook = {FVector(0, 0, 88)};
	TestTrue(TEXT("a lone tip hook solves the whole weapon"), AcWeaponElement::SolveBlade(TipHook, Sword, WholeWeapon, Blade));
	TestEqual(TEXT("the whole sword starts just past its guard"), Blade.Start.Z, 1.5, 1e-3);
	TestEqual(TEXT("the whole sword reaches its tip"), Blade.Start.Z + Blade.LengthCm, 90.0, 1e-3);
	TestTrue(TEXT("a round shaft with a tip hook solves the whole weapon"),
		AcWeaponElement::SolveBlade(TipHook, RoundShaft, WholeWeapon, Blade));
	TestEqual(TEXT("the whole shaft starts at the grip"), Blade.Start.Z, 0.0, 1e-3);
	TestEqual(TEXT("the whole shaft reaches its end"), Blade.Start.Z + Blade.LengthCm, 90.0, 1e-3);
	TestTrue(TEXT("by its hooks the same shaft covers only the tip"),
		AcWeaponElement::SolveBlade(TipHook, RoundShaft, ByHooks, Blade) && Blade.Start.Z > 60.0);

	// Stormwood reaches back past the hand to the hooks there (#3367): a bow held in its middle, hooks at both tips and
	// the grip, is covered tip to tip, while the whole-weapon rule stops at the hand.
	TArray<FVector3f> HeldBow;
	for (double Along = -70.0; Along <= 70.0; Along += 10.0)
	{
		for (const double Across : {-1.5, 1.5})
		{
			for (const double Through : {-1.0, 1.0})
			{
				HeldBow.Add(FVector3f(0.0f, static_cast<float>(Across), static_cast<float>(Along)) +
					FVector3f(static_cast<float>(Through), 0.0f, 0.0f));
			}
		}
	}
	const TArray<FVector> HeldBowHooks = {FVector(0, 0, 68), FVector(0, 0, 0), FVector(0, 0, -68)};
	constexpr AcWeaponElement::EBladeExtent WithHooks = AcWeaponElement::EBladeExtent::WholeWeaponAndHooks;
	TestTrue(TEXT("a bow reaching back to its hooks solves"), AcWeaponElement::SolveBlade(HeldBowHooks, HeldBow, WithHooks, Blade));
	TestTrue(TEXT("it covers the bow tip to tip"), Blade.LengthCm > 136.0);
	TestTrue(TEXT("the whole-weapon rule covers one limb"),
		AcWeaponElement::SolveBlade(HeldBowHooks, HeldBow, WholeWeapon, Blade) && Blade.LengthCm < 72.0);
	// The Singularity bows' emitters sit partway down a limb (#3299): end to end still covers the bow tip to tip,
	// where reaching back to the hooks stops short of the lower tip.
	const TArray<FVector> LimbHooks = {FVector(0, 0, 40), FVector(0, 0, -30)};
	TestTrue(TEXT("end to end covers the bow tip to tip"),
		AcWeaponElement::SolveBlade(LimbHooks, HeldBow, AcWeaponElement::EBladeExtent::EndToEnd, Blade) && Blade.LengthCm > 136.0);
	TestTrue(TEXT("reaching back to those hooks stops short"),
		AcWeaponElement::SolveBlade(LimbHooks, HeldBow, WithHooks, Blade) && Blade.LengthCm < 120.0);
	const TArray<FVector> UpperLimbHooks = {FVector(0, 0, 12), FVector(0, 0, 34)};
	TestTrue(TEXT("end to end covers the bow tip to tip with every hook on one limb"),
		AcWeaponElement::SolveBlade(UpperLimbHooks, HeldBow, AcWeaponElement::EBladeExtent::EndToEnd, Blade) &&
		Blade.LengthCm > 136.0);
	TestTrue(TEXT("end to end still starts a sword just past its guard"),
		AcWeaponElement::SolveBlade(Hooks, Sword, AcWeaponElement::EBladeExtent::EndToEnd, Blade) &&
		FMath::IsNearlyEqual(Blade.Start.Z, 1.5, 1e-3));
	TestTrue(TEXT("a sword whose hooks sit beyond the hand still starts just past its guard"),
		AcWeaponElement::SolveBlade(Hooks, Sword, WithHooks, Blade) && FMath::IsNearlyEqual(Blade.Start.Z, 1.5, 1e-3));
	// A held orb (the Orb of Black Fire, #3299): a 10 cm ball 8 cm out from the hand, its retail hooks round its rim. The
	// orb extent centres the effect on the ball and spans it, where the hooks' own stretch is a few centimetres off to
	// one side.
	const FVector Ball(0.0, 8.0, 3.0);
	TArray<FVector3f> Orb;
	for (int32 Latitude = -3; Latitude <= 3; ++Latitude)
	{
		for (int32 Longitude = 0; Longitude < 12; ++Longitude)
		{
			const double Up = Latitude * UE_DOUBLE_PI / 6.0;
			const double Round = Longitude * UE_DOUBLE_PI / 6.0;
			Orb.Add(FVector3f(Ball + 5.0 * FVector(FMath::Cos(Up) * FMath::Cos(Round), FMath::Cos(Up) * FMath::Sin(Round),
				FMath::Sin(Up))));
		}
	}
	const TArray<FVector> RimHooks = {FVector(4.0, 6.0, 5.0), FVector(-3.5, 10.0, 1.0), FVector(0.5, 4.0, -1.0)};
	TestTrue(TEXT("an orb solves"), AcWeaponElement::SolveBlade(RimHooks, Orb, AcWeaponElement::EBladeExtent::Orb, Blade));
	TestTrue(TEXT("the orb's blade runs out from the hand through the ball"),
		Blade.Axis.Equals(Ball.GetSafeNormal(), 1e-3));
	TestEqual(TEXT("the orb's blade spans the ball"), Blade.LengthCm, 10.0, 1e-3);
	TestTrue(TEXT("its middle is the ball's centre"), (Blade.Start + Blade.Axis * 5.0).Equals(Ball, 1e-3));
	TestTrue(TEXT("it is as wide and thick as the ball"),
		FMath::IsNearlyEqual(Blade.HalfWidthCm, 5.0, 1e-3) && FMath::IsNearlyEqual(Blade.HalfThicknessCm, 5.0, 1e-3));
	// The ball's vertices near its middle slice are sparse, so the sampled girth is the ball's to within a little.
	TestTrue(TEXT("its middle station is the ball's girth"),
		FMath::Abs(Blade.Profile[Middle].X) < 0.6f && FMath::Abs(Blade.Profile[Middle].Y) < 0.6f &&
		Blade.Profile[Middle].Z > 4.0f && Blade.Profile[Middle].Z < 5.01f);
	TestTrue(TEXT("its one source is the ball's centre, with the ball's radius"), Blade.HookCount == 1 &&
		FMath::IsNearlyEqual(Blade.Hooks[0].X, 5.0f, 1e-3f) && FMath::Abs(Blade.Hooks[0].Y) < 0.6f &&
		FMath::Abs(Blade.Hooks[0].Z) < 0.6f && FMath::IsNearlyEqual(Blade.Hooks[0].W, 5.0f, 1e-3f));

	// A wand's head (the Wand of Black Fire, #3299): a 1 cm shaft up 25 cm from the hand to a 6 cm ball, its retail hook
	// on the ball. The head extent gathers the effect round the ball, not along the shaft.
	const FVector Head(0.0, 0.0, 28.0);
	TArray<FVector3f> Wand;
	for (double Along = 0.0; Along <= 25.0; Along += 2.5)
	{
		for (const double Round : {0.0, 0.5 * UE_DOUBLE_PI, UE_DOUBLE_PI, 1.5 * UE_DOUBLE_PI})
		{
			Wand.Add(FVector3f(0.5 * FMath::Cos(Round), 0.5 * FMath::Sin(Round), Along));
		}
	}
	for (int32 Latitude = -3; Latitude <= 3; ++Latitude)
	{
		for (int32 Longitude = 0; Longitude < 12; ++Longitude)
		{
			const double Up = Latitude * UE_DOUBLE_PI / 6.0;
			const double Round = Longitude * UE_DOUBLE_PI / 6.0;
			Wand.Add(FVector3f(Head + 3.0 * FVector(FMath::Cos(Up) * FMath::Cos(Round), FMath::Cos(Up) * FMath::Sin(Round),
				FMath::Sin(Up))));
		}
	}
	const TArray<FVector> HeadHooks = {FVector(0.0, 0.0, 27.0)};
	TestTrue(TEXT("a wand's head solves"), AcWeaponElement::SolveBlade(HeadHooks, Wand, AcWeaponElement::EBladeExtent::Head, Blade));
	TestTrue(TEXT("the head's blade spans the head, not the shaft"), FMath::IsNearlyEqual(Blade.LengthCm, 6.0, 0.3));
	TestTrue(TEXT("its middle is the head's centre"), (Blade.Start + Blade.Axis * (0.5 * Blade.LengthCm)).Equals(Head, 0.3));
	AcTestArrowHead(*this);

	// The Stormwood Sword's glint sits on the grip itself: a hook at the hand is not one behind it.
	const TArray<FVector> GripAndBladeHooks = {FVector(0, 0, 0), FVector(0, 0, 50)};
	TestTrue(TEXT("a sword with a grip hook still starts just past its guard"),
		AcWeaponElement::SolveBlade(GripAndBladeHooks, Sword, WithHooks, Blade) &&
		FMath::IsNearlyEqual(Blade.Start.Z, 1.5, 1e-3));

	// A mesh whose near end lies well past the actor origin (grip 40-60 cm, guard at 60, tip at 150): the guard is
	// still found from the mesh's hilt end, so the whole weapon starts just past it rather than on the grip.
	TArray<FVector3f> Offset = Sword;
	for (FVector3f& Vertex : Offset)
	{
		Vertex.Z += 60.0f;
	}
	const TArray<FVector> OffsetTipHook = {FVector(0, 0, 148)};
	TestTrue(TEXT("an offset sword solves the whole weapon"),
		AcWeaponElement::SolveBlade(OffsetTipHook, Offset, WholeWeapon, Blade));
	TestEqual(TEXT("an offset sword starts just past its guard"), Blade.Start.Z, 61.5, 1e-3);
	TestEqual(TEXT("an offset sword reaches its tip"), Blade.Start.Z + Blade.LengthCm, 150.0, 1e-3);

	// No mesh (a missing corpus entry): the blade spans the hooks.
	TestTrue(TEXT("hooks alone solve"), AcWeaponElement::SolveBlade(Hooks, {}, ByHooks, Blade));
	TestTrue(TEXT("hooks alone run along their line"), FMath::Abs(Blade.Axis | FVector::UpVector) > 0.999);
	TestTrue(TEXT("hooks alone cover every hook"), Blade.LengthCm >= 60.0);
	TestEqual(TEXT("hooks alone give a straight profile of the blade's width"), Blade.Profile[Middle].Z,
		static_cast<float>(Blade.HalfWidthCm), 1e-3f);
	TestFalse(TEXT("no hook, no blade"), AcWeaponElement::SolveBlade({}, Sword, ByHooks, Blade));

	// The gaps between a weapon's floating pieces (#3366). In the default blade frame the effect frame is the mesh's.
	TArray<FVector3f> Vertices;
	TArray<uint32> Indices;
	auto AddQuad = [&Vertices, &Indices](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
	{
		const uint32 First = Vertices.Num();
		Vertices.Append({A, B, C, D});
		Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
	};
	// A haft about 77 cm along X, a single quad with no vertex along its length (a low-poly mesh); its cap is the
	// corner at (77, 1).
	AddQuad(FVector3f(0, -1, 0), FVector3f(76, -1, 0), FVector3f(77, 1, 0), FVector3f(0.5f, 1, 0));
	AcWeaponElement::FBlade Bridged;
	AcWeaponElement::FindBridges(Vertices, Indices, Bridged);
	TestEqual(TEXT("one piece has no gap"), Bridged.BridgeCount, 0);
	// A crescent floating beside it from x 40 to 72: its lower tip 4 cm off the haft, its upper tip curling 17 cm out.
	AddQuad(FVector3f(40, 5, 0), FVector3f(70, 6, 0), FVector3f(72, 18, 0), FVector3f(42, 17, 0));
	AcWeaponElement::FindBridges(Vertices, Indices, Bridged);
	TestEqual(TEXT("a crescent beside a haft is bridged twice"), Bridged.BridgeCount, 2);
	// A gap starts at its free end.
	auto Spans = [&Bridged](int32 Bridge, const FVector3f& Start, const FVector3f& End)
	{
		return Bridged.BridgeStarts[Bridge].Equals(Start, 0.01f) && Bridged.BridgeEnds[Bridge].Equals(End, 0.01f);
	};
	TestTrue(TEXT("the shorter gap first, from the crescent's lower tip to the haft between its vertices"),
		Spans(0, FVector3f(40, 5, 0), FVector3f(40, 1, 0)));
	TestTrue(TEXT("the second from the haft's cap to the crescent, not from the haft's side"),
		Spans(1, FVector3f(77, 1, 0), FVector3f(70, 6, 0)));
	// The landing span: on the haft either side of where the 4 cm gap lands, as wide as the long haft allows (10 cm).
	TestTrue(TEXT("a landing span's sides lie on the far piece either side of the landing"),
		(Bridged.BridgeLefts[0].Equals(FVector3f(30, 1, 0), 0.01f) && Bridged.BridgeRights[0].Equals(FVector3f(50, 1, 0), 0.01f)) ||
		(Bridged.BridgeLefts[0].Equals(FVector3f(50, 1, 0), 0.01f) && Bridged.BridgeRights[0].Equals(FVector3f(30, 1, 0), 0.01f)));
	// A piece sharing the haft's corner positions (its own vertices, repeated per face) touches it: no gap.
	AddQuad(FVector3f(0, 1, 0), FVector3f(0, -1, 0), FVector3f(-6, -1, 0), FVector3f(-6, 1, 0));
	AcWeaponElement::FindBridges(Vertices, Indices, Bridged);
	TestEqual(TEXT("a piece touching the haft adds no gap"), Bridged.BridgeCount, 2);
	// A piece far beyond the crescent (a bow's other end): too far to bridge.
	AddQuad(FVector3f(150, 40, 0), FVector3f(160, 40, 0), FVector3f(160, 50, 0), FVector3f(150, 50, 0));
	AcWeaponElement::FindBridges(Vertices, Indices, Bridged);
	TestEqual(TEXT("a far piece adds no gap"), Bridged.BridgeCount, 2);
	AcWeaponElement::FindBridges(Vertices, {}, Bridged);
	TestEqual(TEXT("without triangles there are no pieces"), Bridged.BridgeCount, 0);
	// Again from the haft and crescent alone, with a pommel gem a centimetre off the haft's butt (a seam, not a gap to
	// string threads across) and a chip floating in the crescent's lower gap (a gap through a third piece is none).
	Vertices.Reset();
	Indices.Reset();
	AddQuad(FVector3f(0, -1, 0), FVector3f(76, -1, 0), FVector3f(77, 1, 0), FVector3f(0.5f, 1, 0));
	AddQuad(FVector3f(40, 5, 0), FVector3f(70, 6, 0), FVector3f(72, 18, 0), FVector3f(42, 17, 0));
	AddQuad(FVector3f(-1, 1, 0), FVector3f(-1, -1, 0), FVector3f(-5, -1, 0), FVector3f(-5, 1, 0));
	AcWeaponElement::FindBridges(Vertices, Indices, Bridged);
	TestEqual(TEXT("a pommel gem a centimetre off adds no gap"), Bridged.BridgeCount, 2);
	AddQuad(FVector3f(39.5f, 2.7f, 0), FVector3f(40.5f, 2.7f, 0), FVector3f(40.5f, 3.3f, 0), FVector3f(39.5f, 3.3f, 0));
	AcWeaponElement::FindBridges(Vertices, Indices, Bridged);
	TestEqual(TEXT("a gap through a third piece is dropped"), Bridged.BridgeCount, 1);
	TestTrue(TEXT("the haft's cap keeps its gap"), Spans(0, FVector3f(77, 1, 0), FVector3f(70, 6, 0)));
	// Two bars 20 cm apart along X with a wall 1 mm thick across the gap at x 13.75, between where eight samples of
	// it would fall: no thread runs from one bar to the other through the wall.
	Vertices.Reset();
	Indices.Reset();
	AddQuad(FVector3f(0, -1, 0), FVector3f(10, -1, 0), FVector3f(10, 1, 0), FVector3f(0, 1, 0));
	AddQuad(FVector3f(30, -1, 0), FVector3f(40, -1, 0), FVector3f(40, 1, 0), FVector3f(30, 1, 0));
	AddQuad(FVector3f(13.7f, -3, -1), FVector3f(13.8f, -3, -1), FVector3f(13.8f, 3, 1), FVector3f(13.7f, 3, 1));
	AcWeaponElement::FindBridges(Vertices, Indices, Bridged);
	bool bThroughWall = false;
	for (int32 Bridge = 0; Bridge < Bridged.BridgeCount; ++Bridge)
	{
		const float Near = FMath::Min(Bridged.BridgeStarts[Bridge].X, Bridged.BridgeEnds[Bridge].X);
		const float Far = FMath::Max(Bridged.BridgeStarts[Bridge].X, Bridged.BridgeEnds[Bridge].X);
		bThroughWall |= Near <= 10.01f && Far >= 29.99f;
	}
	TestFalse(TEXT("a gap through a thin wall between samples is dropped"), bThroughWall);

	// The crystal's profile (quiddity): on an 80 cm blade along X, a crescent of crystal from x 40 to 72 beside a haft
	// of metal. The haft's stations keep no extent; the head's are the crescent's own bounds, not the haft's with it.
	AcWeaponElement::FBlade Crystal;
	Crystal.LengthCm = 80.0;
	TestFalse(TEXT("no crystal point leaves the profile"), AcWeaponElement::FollowCrystal({}, Crystal));
	TArray<FVector3f> Crescent;
	for (int32 Step = 0; Step <= 16; ++Step)
	{
		const float T = Step / 16.0f;
		Crescent.Add(FMath::Lerp(FVector3f(40, 5, 0), FVector3f(70, 6, 0), T));
		Crescent.Add(FMath::Lerp(FVector3f(42, 17, 0), FVector3f(72, 18, 0), T));
	}
	TestTrue(TEXT("a crystal crescent sets the profile"), AcWeaponElement::FollowCrystal(Crescent, Crystal));
	TestTrue(TEXT("the profile is marked the crystal's"), Crystal.bCrystalProfile);
	TestTrue(TEXT("a station on the haft alone has no crystal"), Crystal.Profile[1].Z < 0.01f);
	// Station 6 (x 60) samples x 54 to 66: the lower edge's points from y 5.5 to the upper edge's at 17.75.
	TestEqual(TEXT("a station on the crescent is centred on it"), Crystal.Profile[6].X, 11.625f, 0.01f);
	TestEqual(TEXT("and spans it, not the haft beside it"), Crystal.Profile[6].Z, 6.125f, 0.01f);
	return true;
}
#endif
