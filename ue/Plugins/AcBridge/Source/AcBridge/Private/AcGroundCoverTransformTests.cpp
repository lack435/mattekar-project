#include "AcBiomeDressingArtifact.h"
#include "AcBiomeLawnClumps.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGroundCoverTransformTest,
    "Mattekar.Biome.GroundCoverTransform",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGroundCoverTransformTest::RunTest(const FString&)
{
    using namespace AcBiomePlacementContract;
    const uint32 Town = AcBiomePlacementFlags::FineTownClearance |
        AcBiomePlacementFlags::RemasteredOnly;
    TestTrue(TEXT("town Micro is admitted"), FlagsValid(Town, EAcBiomeDressingLayer::Micro));
    TestFalse(TEXT("town Meso rejects"), FlagsValid(Town, EAcBiomeDressingLayer::Meso));
    TestFalse(TEXT("town needs Remastered"), FlagsValid(
        AcBiomePlacementFlags::FineTownClearance, EAcBiomeDressingLayer::Micro));
    TestFalse(TEXT("clearance types are exclusive"), FlagsValid(
        Town | AcBiomePlacementFlags::FineStaticClearance, EAcBiomeDressingLayer::Micro));
    TestTrue(TEXT("fine town evidence supersedes coarse settlement mask"), AllowsExcludedParent(Town, 38));
    TestFalse(TEXT("water remains excluded"), AllowsExcludedParent(Town, 38 | (1u << 3)));
    TestFalse(TEXT("Classic skips town props"), IsAdmitted(Town, false));
    // The Holtburg outcrop and its seam grass are the one town-clearance prop left (ADR 0049 P3).
    TestTrue(TEXT("outcrop scope is valid"), TownScopeValid(Town, 3, 0xA9B4, TEXT("species/terrain-outcrop-a9b4")));
    TestTrue(TEXT("outcrop seam grass is valid"), TownScopeValid(Town, 3, 0xA9B4, TEXT("species/short-grass")));
    TestFalse(TEXT("retired town planting cannot claim clearance"),
        TownScopeValid(Town, 3, 0xA9B4, TEXT("species/holtburg-fine-grass")));
    TestFalse(TEXT("retired town schemas cannot claim clearance"),
        TownScopeValid(Town, 6, 0xA9B3, TEXT("species/holtburg-fine-grass")));
    TestFalse(TEXT("other blocks cannot claim the outcrop scope"),
        TownScopeValid(Town, 3, 0xA9B3, TEXT("species/terrain-outcrop-a9b4")));
    TestTrue(TEXT("rows without town clearance need no scope"), TownScopeValid(0, 2, 0xA8B4, TEXT("species/x")));

    FAcBiomeDressingPlacement Placement;
    Placement.Landblock = 0xA9B4;
    Placement.Layer = EAcBiomeDressingLayer::Micro;
    Placement.ScaleQ16_16 = 16384;
    Placement.LocalZcm = 6597;
    Placement.PitchTurnI16 = 2800;
    Placement.RollTurnI16 = -900;
    Placement.SpeciesKey = TEXT("species/holtburg-dry-grass");
    const FTransform Dry = Placement.MakeLocalTransform();
    TestTrue(TEXT("dry grass flattens without widening its clearance footprint"),
        Dry.GetScale3D().Equals(FVector(0.25, 0.25, 0.055), 0.0001));
    const FQuat ExpectedTilt(FRotator(2800 * 360.0 / 32768, 0, -900 * 360.0 / 32768));
    TestTrue(TEXT("flattened grass still follows the terrain plane"),
        Dry.GetRotation().RotateVector(FVector::UpVector).Equals(
            ExpectedTilt.RotateVector(FVector::UpVector), 0.0001));
    struct FPlantCase { const TCHAR* Species; double Height; double Lift; };
    for (const FPlantCase& Plant : {
        FPlantCase{TEXT("species/holtburg-hill-grass"),1.6,2.5},
        FPlantCase{TEXT("species/holtburg-creeping-weed"),.65,0},
        FPlantCase{TEXT("species/holtburg-white-flowers"),.65,0},
        FPlantCase{TEXT("species/holtburg-hill-fern"),1,2.5},
        FPlantCase{TEXT("species/holtburg-hillside-scrub"),1,2.5}})
    {
        Placement.SpeciesKey = Plant.Species;
        const FTransform PlantTransform = Placement.MakeLocalTransform();
        TestTrue(Plant.Species, PlantTransform.GetScale3D().Equals(FVector(.25,.25,.25*Plant.Height),.0001));
        TestTrue(TEXT("species root lift matches its baked inset"),
            FMath::IsNearlyEqual(PlantTransform.GetLocation().Z,6597+Plant.Lift));
    }

    // The fine grass's patch height is world-continuous: no repeat every 192 m, no step at an edge.
    FAcBiomeDressingPlacement Meadow;
    Meadow.SpeciesKey = TEXT("species/holtburg-fine-grass");
    Meadow.ScaleQ16_16 = 65536;
    const auto MeadowHeight = [&Meadow](uint32 Landblock, int32 X, int32 Y)
    {
        Meadow.Landblock = Landblock; Meadow.LocalXcm = X; Meadow.LocalYcm = Y;
        return Meadow.MakeLocalTransform().GetScale3D().Z;
    };
    TestTrue(TEXT("meadow height is continuous across Holtburg's west edge"),
        FMath::IsNearlyEqual(MeadowHeight(0xA8B4, 19199, 7000), MeadowHeight(0xA9B4, -1, 7000), .02));
    int32 Differing = 0;
    double MinimumHeight = 100, MaximumHeight = 0;
    for (int32 X = 500; X < 19200; X += 700)
    {
        Differing += FMath::Abs(MeadowHeight(0xAAB4, X, 7000) - MeadowHeight(0xAAB5, X, 7000)) > .05 ? 1 : 0;
        MinimumHeight = FMath::Min(MinimumHeight, MeadowHeight(0xA9B4, X, 17000));
        MaximumHeight = FMath::Max(MaximumHeight, MeadowHeight(0xA9B4, X, 17000));
    }
    TestTrue(TEXT("meadow heights do not repeat one landblock over"), Differing > 10);
    TestTrue(TEXT("the patch field has short and tall patches"), MinimumHeight < 1 && MaximumHeight > 2);

    // Lawn clumps (clump_share): a key-stable share of the meadow grass draws as clumps, which
    // keep their authored proportions (no patch height, no hill stretch).
    int32 Clumps = 0, Choices = 0;
    TSet<int32> Variants;
    FAcBiomeDigest Key;
    for (int32 Index = 0; Index < 256; ++Index)
    {
        Key.Bytes[7] = static_cast<uint8>(Index);
        Key.Bytes[8] = static_cast<uint8>(Index * 37);
        TestEqual(TEXT("a zero share draws no clump"), AcBiomeLawnClumps::Choose(Key, 0.0), INDEX_NONE);
        TestTrue(TEXT("a full share draws every tuft as a clump"), AcBiomeLawnClumps::Choose(Key, 1.0) != INDEX_NONE);
        const int32 Variant = AcBiomeLawnClumps::Choose(Key, 0.25);
        Clumps += Variant != INDEX_NONE ? 1 : 0;
        ++Choices;
        if (Variant != INDEX_NONE) { Variants.Add(Variant); }
    }
    TestEqual(TEXT("a quarter share draws a quarter of the tufts"), Clumps, Choices / 4);
    TestEqual(TEXT("every clump mesh is used"), Variants.Num(), AcBiomeLawnClumps::Variants);
    TestEqual(TEXT("the lawn's clump channel"), AcBiomeLawnClumps::ShareChannel(TEXT("kit/temperate-lawn")),
        FString(TEXT("kit/temperate-lawn.clump_share")));
    TestTrue(TEXT("accents draw no clumps"), AcBiomeLawnClumps::ShareChannel(TEXT("kit/temperate-meadow-accent")).IsEmpty());
    TestTrue(TEXT("fine and hill grass may draw as clumps"),
        AcBiomeLawnClumps::IsClumpSpecies(TEXT("species/holtburg-fine-grass")) &&
        AcBiomeLawnClumps::IsClumpSpecies(TEXT("species/holtburg-hill-grass")) &&
        !AcBiomeLawnClumps::IsClumpSpecies(TEXT("species/holtburg-white-flowers")));
    for (const TCHAR* Species : {TEXT("species/holtburg-fine-grass"), TEXT("species/holtburg-hill-grass")})
    {
        FAcBiomeDressingPlacement Clump;
        Clump.SpeciesKey = Species;
        Clump.ScaleQ16_16 = 65536;
        Clump.LocalXcm = 9152;
        Clump.ClumpVariant = 1;
        TestTrue(TEXT("a clump keeps its authored proportions"),
            Clump.MakeLocalTransform().GetScale3D().Equals(FVector(1.0), 1e-6));
    }

    // Town wear (ACBW) thins and lowers ground cover in any town; the town-clearance prop keeps its shape.
    Placement.SpeciesKey = TEXT("species/holtburg-fine-grass");
    Placement.LocalXcm = 9152;
    Placement.LocalYcm = 3775;
    // The planner drops what IsWornAway clears and records FieldWear on the rest.
    const FTransform Unworn = Placement.MakeLocalTransform();
    int32 Removed = 0, Kept = 0;
    for (uint8 Grain = 0; Grain < 255; Grain += 5)
    {
        Placement.PlacementKey.Bytes[6] = Grain;
        TestFalse(TEXT("no wear clears nothing"), Placement.IsWornAway(0.0f));
        (Placement.IsWornAway(0.5f) ? Removed : Kept) += 1;
    }
    TestTrue(TEXT("half wear clears about half the plants"), Removed > 15 && Kept > 15);
    Placement.PlacementKey.Bytes[6] = 0;
    TestTrue(TEXT("full wear clears the ground"), Placement.IsWornAway(1.0f));
    Placement.FieldWear = 0.5f;
    const FVector Worn = Placement.MakeLocalTransform().GetScale3D();
    TestTrue(TEXT("kept worn ground cover keeps its radius and lowers"),
        FMath::IsNearlyEqual(Worn.X, Unworn.GetScale3D().X) &&
        FMath::IsNearlyEqual(Worn.Z, Unworn.GetScale3D().Z * (1.0 - 0.5 * 0.78), 1e-4));
    Placement.FieldWear = 0.0f;
    Placement.Flags = Town;
    Placement.SpeciesKey = TEXT("species/terrain-outcrop-a9b4");
    TestFalse(TEXT("the outcrop prop is never worn away"), Placement.IsWornAway(1.0f));
    Placement.Flags = 0;
    Placement.Layer = EAcBiomeDressingLayer::Meso;
    TestFalse(TEXT("Meso dressing is never worn away"), Placement.IsWornAway(1.0f));
    return true;
}
#endif
