#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AcRoadPaving.h"
#include "AcRoadPavingPlacement.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRoadPavingPlacementTest,
    "Mattekar.WorldArt.RoadPavingPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
    // A 3x3 neighbourhood with flat grids at Z and one uniform road byte per block.
    AcRoadPaving::FNeighborhood MakeNeighborhood(uint32 CenterWord, int32 Resolution, const uint8 RoadBytes[3][3],
        const bool Present[3][3], double Z = 100)
    {
        AcRoadPaving::FNeighborhood N;
        N.CenterWord = CenterWord;
        N.Resolution = Resolution;
        N.Stride = 2;
        for (int32 I = 0; I < 3; ++I)
        {
            for (int32 J = 0; J < 3; ++J)
            {
                if (!Present[I][J]) { continue; }
                N.Weights[I][J].Init(0, Resolution * Resolution * 2);
                for (int32 Texel = 0; Texel < Resolution * Resolution; ++Texel)
                {
                    N.Weights[I][J][Texel * 2 + 1] = RoadBytes[I][J];
                }
                N.Grids[I][J].SetNum(AcRoadPaving::GridDim * AcRoadPaving::GridDim);
                for (int32 X = 0; X < AcRoadPaving::GridDim; ++X)
                {
                    for (int32 Y = 0; Y < AcRoadPaving::GridDim; ++Y)
                    {
                        N.Grids[I][J][X * AcRoadPaving::GridDim + Y] = FVector(X * 2400, -Y * 2400, Z + (I - 1) * 50);
                    }
                }
            }
        }
        return N;
    }
}

bool FAcRoadPavingPlacementTest::RunTest(const FString& Parameters)
{
    using namespace AcRoadPaving;
    TestEqual(TEXT("Traveled center keeps its paving"), ShoulderBurial(1, 1), 0.0);
    TestTrue(TEXT("Shoulder burial varies in bounded patches"),
        ShoulderBurial(.2, .9) > ShoulderBurial(.2, .1) && ShoulderBurial(.2, .9) <= 8.5);
    TestEqual(TEXT("Edge is buried"), Smooth(.10, .78, .10), 0.0);
    TestEqual(TEXT("Center is fully supported"), Smooth(.10, .78, 1), 1.0);

    // Courses are global: the bed line depends only on the global row and rises monotonically.
    TestEqual(TEXT("Bed is deterministic"), Bed(107400), Bed(107400));
    TestTrue(TEXT("Consecutive beds keep their course order"), Bed(600) < Bed(601) && Bed(601) - Bed(600) > 20);
    TestTrue(TEXT("Row 600 straddles the first block edge"), Bed(600) < BlockCm && Bed(601) > BlockCm);

    TArray<FVector> Sizes = {FVector(40, 30, 10), FVector(48, 28, 10), FVector(34, 32, 10)};
    TArray<FStoneSlot> Course, Again, Other;
    SweepCourse(1234, 7, Sizes, Course);
    SweepCourse(1234, 7, Sizes, Again);
    SweepCourse(1234, 8, Sizes, Other);
    TestTrue(TEXT("Course fills the block"), Course.Num() > 400);
    TestTrue(TEXT("Course is deterministic"), Course.Num() == Again.Num() && Course[3].CenterX == Again[3].CenterX);
    TestTrue(TEXT("Neighbouring blocks lay different sequences"),
        Other.Num() != Course.Num() || Other[3].Prototype != Course[3].Prototype || Other[3].CenterX != Course[3].CenterX);
    TestTrue(TEXT("Course starts flush at the west edge"),
        FMath::IsNearlyEqual(Course[0].CenterX - Course[0].Width * .5, JointCm * .5, 1e-6));
    TestTrue(TEXT("Course ends flush at the east edge"),
        FMath::IsNearlyEqual(Course.Last().CenterX + Course.Last().Width * .5, BlockCm - JointCm * .5, 1e-6));
    bool bJointsHold = true;
    for (int32 Index = 1; Index < Course.Num(); ++Index)
    {
        const double Joint = (Course[Index].CenterX - Course[Index].Width * .5) -
            (Course[Index - 1].CenterX + Course[Index - 1].Width * .5);
        bJointsHold = bJointsHold && Joint >= JointCm - 1e-6 && Joint < JointCm + 2.0;
    }
    TestTrue(TEXT("Joints stay within the packed range"), bJointsHold);

    // Coverage and height resolve across block edges into present neighbours only.
    const uint8 Roads[3][3] = {{0, 0, 0}, {0, 0, 255}, {0, 0, 0}};  // [DX+1][DY+1]: north neighbour is a full road
    const bool Present[3][3] = {{false, false, false}, {true, true, true}, {false, false, false}};
    const FNeighborhood N = MakeNeighborhood(0xA9B4, 4, Roads, Present);
    TestTrue(TEXT("Centre block is present"), N.Has(0, 0) && N.Supported(9600, 9600));
    TestFalse(TEXT("Absent east neighbour fails closed"), N.Supported(19210, 9600));
    TestTrue(TEXT("Present north neighbour supports footprints"), N.Supported(9600, 19210));
    TestEqual(TEXT("Neighbour controls blend at the shared edge"), N.Coverage(9600, BlockCm), .5);
    TestEqual(TEXT("Interior of the centre block has no road"), N.Coverage(9600, 4800), 0.0);
    TestEqual(TEXT("Interior of the north neighbour is fully covered"), N.Coverage(9600, BlockCm + 9600), 1.0);
    TestEqual(TEXT("Height reads the containing block"), N.Height(9600, BlockCm + 100), 100.0);
    TestEqual(TEXT("Height in the centre block"), N.Height(100, 100), 100.0);

    // A fully paved flat block places seamless courses owned by the block that holds their centre line.
    const uint8 Full[3][3] = {{255, 255, 255}, {255, 255, 255}, {255, 255, 255}};
    const bool All[3][3] = {{true, true, true}, {true, true, true}, {true, true, true}};
    const FNeighborhood Paved = MakeNeighborhood(0xA9B4, 2, Full, All);
    FLayout Layout, Repeat;
    Place(0xA9B4, Paved, Sizes, Layout);
    Place(0xA9B4, Paved, Sizes, Repeat);
    TestTrue(TEXT("A paved block places stones"), Layout.Count > 100000);
    TestEqual(TEXT("Placement is deterministic"), Layout.Count, Repeat.Count);
    TestEqual(TEXT("Input digest is stable"), Layout.Digest, Repeat.Digest);
    bool bInside = true, bShouldersValid = true;
    for (int32 Prototype = 0; Prototype < Sizes.Num(); ++Prototype)
    {
        TestEqual(TEXT("One shoulder value per stone"), Layout.Shoulders[Prototype].Num(), Layout.Instances[Prototype].Num());
        for (const FTransform& Instance : Layout.Instances[Prototype])
        {
            const FVector P = Instance.GetLocation();
            bInside = bInside && P.X >= 0 && P.X < BlockCm && -P.Y >= 0 && -P.Y < BlockCm;
        }
        for (const float Shoulder : Layout.Shoulders[Prototype]) { bShouldersValid = bShouldersValid && Shoulder >= 0 && Shoulder <= 1; }
    }
    TestTrue(TEXT("Every stone centre lies inside its owning block"), bInside);
    TestTrue(TEXT("Shoulder custom data is normalised"), bShouldersValid);
    // Standing-water eligibility (#8064): flat paving keeps only the terrain's micro-pooling floor,
    // while a stone over a real depression pools fully, as the terrain under it would.
    bool bPoolsFlat = true;
    for (int32 Prototype = 0; Prototype < Sizes.Num(); ++Prototype)
    {
        TestEqual(TEXT("One pool value per stone"), Layout.Pools[Prototype].Num(), Layout.Instances[Prototype].Num());
        for (int32 Index = 0; Index < Layout.Instances[Prototype].Num(); Index += 97)
        {
            const FVector P = Layout.Instances[Prototype][Index].GetLocation();
            if (P.X > 4800 && P.X < BlockCm - 4800)
            {
                bPoolsFlat = bPoolsFlat && FMath::IsNearlyEqual(Layout.Pools[Prototype][Index], 0.02f, 1e-3f);
            }
        }
    }
    TestTrue(TEXT("Flat paving keeps the micro-pooling floor"), bPoolsFlat);
    FNeighborhood Dipped = Paved;
    constexpr double PoolCell = BlockCm / (GridDim - 1);
    Dipped.Grids[1][1][4 * GridDim + 4].Z -= 60;
    const FPoolingGrid DippedPools(Dipped);
    TestTrue(TEXT("A 60 cm depression pools fully"), FMath::IsNearlyEqual(DippedPools.At(4 * PoolCell, 4 * PoolCell), 1.0f, 1e-3f));
    TestTrue(TEXT("Pooling fades across the depression's cells"),
        DippedPools.At(4.5 * PoolCell, 4 * PoolCell) < .7f && DippedPools.At(4.5 * PoolCell, 4 * PoolCell) > .1f);
    FLayout Pooled;
    Place(0xA9B4, Dipped, Sizes, Pooled);
    float Deepest = 0.0f;
    bool bPoolsBounded = true;
    for (int32 Prototype = 0; Prototype < Sizes.Num(); ++Prototype)
    {
        for (const float Pool : Pooled.Pools[Prototype])
        {
            Deepest = FMath::Max(Deepest, Pool);
            bPoolsBounded = bPoolsBounded && Pool >= 0.0f && Pool <= 1.0f;
        }
    }
    TestTrue(TEXT("Stones over the depression carry its pooling"), Deepest > .9f);
    TestTrue(TEXT("Pool custom data is normalised"), bPoolsBounded);
    // Pooling heights follow the terrain mesh's vertex lookup: a present neighbour's own vertex past the
    // shared edge, and the centre's edge vertex where the neighbour is missing (no extrapolation).
    FNeighborhood Seam = N;
    Seam.Grids[1][1][(GridDim - 1) * GridDim + 4].Z -= 30;
    Seam.Grids[1][2][4 * GridDim + 1].Z += 40;
    TestEqual(TEXT("A missing neighbour's vertex clamps to the edge vertex"),
        Seam.VertexHeight(GridDim, 4), Seam.VertexHeight(GridDim - 1, 4));
    TestEqual(TEXT("A present neighbour's vertex reads its own grid"),
        Seam.VertexHeight(4, GridDim), static_cast<float>(Seam.Grids[1][2][4 * GridDim + 1].Z));

    const uint8 None[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    FLayout Bare;
    Place(0xA9B4, MakeNeighborhood(0xA9B4, 2, None, All), Sizes, Bare);
    TestTrue(TEXT("A road-free neighbourhood places nothing but keeps a digest"), Bare.Count == 0 && Bare.Digest != Layout.Digest);
    FLayout Edge;
    Place(0xA9B4, N, Sizes, Edge);
    TestTrue(TEXT("Road in the north neighbour reaches the shared edge only"), Edge.Count > 0 && Edge.Count < Layout.Count / 4);

    // Resting objects lift onto the stone tops (#2753): every point of a paved road, joints included,
    // reads the flat terrain at Z 100 and a rise above it no taller than the tallest stone. The east
    // and west neighbours sit 50 cm lower and higher, so the samples stay clear of those edges.
    const TArray<FStoneTop> Tops = {{5.0}, {4.0}, {3.0}};
    bool bEveryPointCovered = true, bGroundsMatch = true, bRisesBounded = true;
    for (double X = 537.0; X < BlockCm - 500.0; X += 997.0)
    {
        for (double Y = 41.0; Y < BlockCm; Y += 1009.0)
        {
            double Rise = 0.0, Ground = 0.0;
            bEveryPointCovered = bEveryPointCovered && StoneRise(Layout, Sizes, Tops, X, -Y, 10.0, Rise, Ground);
            bGroundsMatch = bGroundsMatch && FMath::IsNearlyEqual(Ground, 100.0, 1e-3);
            bRisesBounded = bRisesBounded && Rise > 0.0 && Rise <= 5.0 + 1e-6;
        }
    }
    TestTrue(TEXT("Every point of a paved road finds a stone"), bEveryPointCovered);
    TestTrue(TEXT("The stone reports the terrain under it"), bGroundsMatch);
    TestTrue(TEXT("Stones rise just above the terrain"), bRisesBounded);
    // A worn stone leans: it stands higher on one side of its middle than on the other.
    const FTransform& Leaning = Layout.Instances[0][Layout.Instances[0].Num() / 2];
    const auto RiseBeside = [&](double Offset)
    {
        double Rise = 0.0, Ground = 0.0;
        const FVector Point = Leaning.GetLocation() + FVector(Offset, 0, 0);
        StoneRise(Layout, Sizes, {{5.0, 0.05, 0.0}, {4.0}, {3.0}}, Point.X, Point.Y, 0.5, Rise, Ground);
        return Rise;
    };
    TestEqual(TEXT("A leaning stone is as high as its own slope makes it"), RiseBeside(5.0) - RiseBeside(-5.0),
        0.5 * Leaning.GetScale3D().Z / Leaning.GetScale3D().X, 1e-3);
    TArray<TObjectPtr<UStaticMesh>> Meshes;
    TArray<FVector> MeshSizes;
    TArray<FStoneTop> MeshTops;
    TObjectPtr<UMaterialInterface> Material = nullptr;
    TestTrue(TEXT("The stones load"), LoadPrototypes(Meshes, MeshSizes, MeshTops, Material));
    TestFalse(TEXT("Every stone tells how it leans"),
        MeshTops.ContainsByPredicate([](const FStoneTop& Top) { return Top.SlopeX == 0.0 && Top.SlopeY == 0.0; }));
    double UnusedRise = 0.0, UnusedGround = 0.0;
    TestFalse(TEXT("A road-free block has no stone"),
        StoneRise(Bare, Sizes, Tops, 9600, -9600, 10.0, UnusedRise, UnusedGround));
    TestFalse(TEXT("The centre block of an edge-only road has none mid-block"),
        StoneRise(Edge, Sizes, Tops, 9600, -4800, 10.0, UnusedRise, UnusedGround));

    // Stones keep off building floors (#2895): the rendered terrain of a surface-building block has
    // a hole under each floor, and no stone may enter one, including a neighbour's hole that reaches
    // the shared edge. Holes are given as [X0, X1] x [Y0, Y1] in centre-block cm.
    const double Holes[2][4] = {{9000, 9600, 9000, 9600}, {4000, 4600, BlockCm, BlockCm + 300}};
    const auto GroundAround = [](const double Hole[4], double OffsetY)
    {
        TArray<FVector2D> Triangles;
        const auto AddRectangle = [&Triangles](double X0, double X1, double Y0, double Y1)
        {
            Triangles.Append({FVector2D(X0, Y0), FVector2D(X1, Y0), FVector2D(X1, Y1),
                FVector2D(X0, Y0), FVector2D(X1, Y1), FVector2D(X0, Y1)});
        };
        const double Y0 = Hole[2] - OffsetY, Y1 = Hole[3] - OffsetY;
        AddRectangle(0, Hole[0], 0, BlockCm);
        AddRectangle(Hole[1], BlockCm, 0, BlockCm);
        AddRectangle(Hole[0], Hole[1], 0, Y0);
        AddRectangle(Hole[0], Hole[1], Y1, BlockCm);
        return MakeShared<const FAcTerrainGroundCoverage>(Triangles);
    };
    FNeighborhood Built = Paved;
    Built.Ground.Blocks[1][1] = GroundAround(Holes[0], 0);
    Built.Ground.Blocks[1][2] = GroundAround(Holes[1], BlockCm);
    FLayout Floored;
    Place(0xA9B4, Built, Sizes, Floored);
    TestTrue(TEXT("Paving still covers the ground around the floors"),
        Floored.Count < Layout.Count && Floored.Count > Layout.Count - 1000);
    TestNotEqual(TEXT("A terrain cut changes the input digest"), Floored.Digest, Layout.Digest);
    bool bFloorsClear = true;
    for (int32 Prototype = 0; Prototype < Sizes.Num(); ++Prototype)
    {
        for (const FTransform& Instance : Floored.Instances[Prototype])
        {
            const FVector P = Instance.GetLocation(), Scale = Instance.GetScale3D();
            const double HalfX = Sizes[Prototype].X * .5 * Scale.X - .01;
            const double HalfY = Sizes[Prototype].Y * .5 * Scale.Y - .01;
            for (const double (&Hole)[4] : Holes)
            {
                bFloorsClear = bFloorsClear && (P.X + HalfX <= Hole[0] || P.X - HalfX >= Hole[1] ||
                    -P.Y + HalfY <= Hole[2] || -P.Y - HalfY >= Hole[3]);
            }
        }
    }
    TestTrue(TEXT("No stone footprint enters a building floor"), bFloorsClear);
    TestFalse(TEXT("A floor carries no stone"),
        StoneRise(Floored, Sizes, Tops, 9300, -9300, 10.0, UnusedRise, UnusedGround));
    TestTrue(TEXT("The road outside the floor keeps its stones"),
        StoneRise(Floored, Sizes, Tops, 9300, -8900, 10.0, UnusedRise, UnusedGround));
    return true;
}
#endif
