#pragma once
#include "CoreMinimal.h"
#include "Hash/xxhash.h"
#include "Math/RandomStream.h"
#include "Templates/SharedPointer.h"
#include "AcRoadPaving.h"
#include "AcTerrainGroundCoverage.h"
#include "Util/AcSurfaceMath.h"
#include "Util/AcTerrainMath.h"

// Deterministic world-wide road paving placement, shared by the streamer and its focused tests.
// Courses run along AC +X in 32 cm rows indexed on the global AC north axis. Every landblock lays
// its own courses from a flush start at its west edge and stretches the joints so each course ends
// flush at its east edge, so paving is seamless across every block edge without any block depending
// on a neighbour's sweep. Coverage and height sample a 3x3 block neighbourhood, so footprints that
// cross an edge read real neighbour data. Coordinates are block-local AC centimetres: X east, Y north.
namespace AcRoadPaving
{
constexpr double BlockCm = 19200.0;
constexpr int32 RowsPerBlock = 600;
constexpr double CourseCm = BlockCm / RowsPerBlock;
constexpr double JointCm = 1.4;
constexpr int32 GridDim = 9;

inline double Smooth(double A, double B, double Value)
{
    const double T = FMath::Clamp((Value - A) / (B - A), 0.0, 1.0);
    return T * T * (3 - 2 * T);
}
inline double Shoulder(double Cover) { return 1 - Smooth(.25, .88, Cover); }
inline double ShoulderBurial(double Cover, double Patch)
{
    return Shoulder(Cover) * (1.0 + 7.5 * Smooth(.30, .72, Patch));
}

// Bed line of a global course, in global AC north centimetres.
inline double Bed(int64 Row)
{
    FRandomStream Random(static_cast<int32>((904276 + Row * 7919) & 0x7fffffff));
    return Row * CourseCm - 16 + Random.FRandRange(-3, 3);
}

struct FStoneSlot
{
    double CenterX = 0;
    double Width = 0;
    int32 Prototype = 0;
};

// Lay one course across one block: the prototype sequence and stone centres in block-local east cm.
inline void SweepCourse(int64 Row, int32 LbX, const TArray<FVector>& Sizes, TArray<FStoneSlot>& Out)
{
    Out.Reset();
    if (Sizes.IsEmpty()) { return; }
    FRandomStream Random(static_cast<int32>((904276 + Row * 3571 + LbX * 7907) & 0x7fffffff));
    const double Edge = JointCm * .5;
    TArray<double> Joints;
    double Start = Edge;
    while (true)
    {
        const int32 Prototype = Random.RandRange(0, Sizes.Num() - 1);
        const double Width = Sizes[Prototype].X;
        const double Joint = JointCm + Random.FRandRange(.3, 1.2);
        if (Start + Width > BlockCm - Edge) { break; }
        Out.Add({Start + Width * .5, Width, Prototype});
        Joints.Add(Joint);
        Start += Width + Joint;
    }
    if (Out.IsEmpty()) { return; }
    // Spread the east-edge remainder over the joints so the course ends flush with the block.
    const double End = Out.Last().CenterX + Out.Last().Width * .5;
    const double Remainder = (BlockCm - Edge) - End;
    if (Out.Num() == 1) { Out[0].CenterX += Remainder * .5; return; }
    const double Stretch = Remainder / (Out.Num() - 1);
    double Cursor = Edge;
    for (int32 Index = 0; Index < Out.Num(); ++Index)
    {
        Out[Index].CenterX = Cursor + Out[Index].Width * .5;
        Cursor += Out[Index].Width + Joints[Index] + Stretch;
    }
}

// The paving inputs one landblock contributes to every neighbourhood it is part of.
struct FBlockInputs
{
    TArray<uint8> Weights;
    // The rendered terrain of a surface-building block, which has a hole under each building floor
    // (ADR 0003). Null for an uncut block.
    TSharedPtr<const FAcTerrainGroundCoverage> Ground;
};

// Control planes and 9x9 height grids for a block and its eight neighbours, indexed [DX+1][DY+1].
// Absent neighbours have empty arrays; positions are relative to the centre block.
struct FNeighborhood
{
    uint32 CenterWord = 0;
    int32 Resolution = 0;
    int32 Stride = 0;
    TArray<uint8> Weights[3][3];
    TArray<FVector> Grids[3][3];
    FAcTerrainGroundNeighborhood Ground;

    bool Has(int32 DX, int32 DY) const
    {
        return FMath::Abs(DX) <= 1 && FMath::Abs(DY) <= 1 && Resolution > 0 && Stride >= 2 &&
            Grids[DX + 1][DY + 1].Num() == GridDim * GridDim &&
            Weights[DX + 1][DY + 1].Num() >= static_cast<int64>(Resolution) * Resolution * Stride;
    }
    static int32 BlockOf(double V) { return V < 0 ? -1 : (V >= BlockCm ? 1 : 0); }
    bool Supported(double X, double Y) const
    {
        return X >= -BlockCm && X < 2 * BlockCm && Y >= -BlockCm && Y < 2 * BlockCm && Has(BlockOf(X), BlockOf(Y));
    }
    // Road weight of one control texel. Texel coordinates are relative to the centre block and
    // resolve into neighbours; a tap into an absent block clamps to the centre block's edge.
    double RoadTexel(int32 TX, int32 TY) const
    {
        int32 DX = FMath::FloorToInt(static_cast<double>(TX) / Resolution);
        int32 DY = FMath::FloorToInt(static_cast<double>(TY) / Resolution);
        if (Has(DX, DY)) { TX -= DX * Resolution; TY -= DY * Resolution; }
        else { DX = 0; DY = 0; TX = FMath::Clamp(TX, 0, Resolution - 1); TY = FMath::Clamp(TY, 0, Resolution - 1); }
        return Weights[DX + 1][DY + 1][(TY * Resolution + TX) * Stride + 1] / 255.0;
    }
    // Four-tap bilinear road coverage, the same filter the terrain material applies.
    double Coverage(double X, double Y) const
    {
        if (!Has(0, 0)) { return 0; }
        const auto Sample = [&](double PX, double PY)
        {
            const double GX = PX / BlockCm * Resolution - .5, GY = PY / BlockCm * Resolution - .5;
            const int32 IX = FMath::FloorToInt(GX), IY = FMath::FloorToInt(GY);
            return FMath::Lerp(FMath::Lerp(RoadTexel(IX, IY), RoadTexel(IX + 1, IY), GX - IX),
                FMath::Lerp(RoadTexel(IX, IY + 1), RoadTexel(IX + 1, IY + 1), GX - IX), GY - IY);
        };
        const double HalfTexel = BlockCm * .5 / Resolution;
        return (Sample(X - HalfTexel, Y - HalfTexel) + Sample(X + HalfTexel, Y - HalfTexel) +
            Sample(X - HalfTexel, Y + HalfTexel) + Sample(X + HalfTexel, Y + HalfTexel)) * .25;
    }
    // True when any road texel lies in control row TY (relative to the centre block, resolving
    // north/south into neighbours) of the centre block or its east/west neighbours. Courses in
    // road-free rows are skipped before any per-stone work.
    bool RowMayHaveRoad(int32 TY) const
    {
        const int32 DY = FMath::FloorToInt(static_cast<double>(TY) / Resolution);
        if (!Has(0, DY)) { return false; }
        const int32 LocalTY = TY - DY * Resolution;
        for (int32 DX = -1; DX <= 1; ++DX)
        {
            if (!Has(DX, DY)) { continue; }
            const TArray<uint8>& Plane = Weights[DX + 1][DY + 1];
            for (int32 TX = 0; TX < Resolution; ++TX)
            {
                if (Plane[(LocalTY * Resolution + TX) * Stride + 1] > 0) { return true; }
            }
        }
        return false;
    }
    // Terrain height on the exact source triangle of the containing block; a position outside
    // every present block extrapolates the centre block's edge cell.
    double Height(double X, double Y) const
    {
        int32 DX = BlockOf(X), DY = BlockOf(Y);
        if (Has(DX, DY)) { X -= DX * BlockCm; Y -= DY * BlockCm; }
        else { DX = 0; DY = 0; }
        const TArray<FVector>& Grid = Grids[DX + 1][DY + 1];
        const double Cell = BlockCm / (GridDim - 1);
        const int32 CX = FMath::Clamp(FMath::FloorToInt(X / Cell), 0, GridDim - 2);
        const int32 CY = FMath::Clamp(FMath::FloorToInt(Y / Cell), 0, GridDim - 2);
        const int32 LbX = static_cast<int32>((CenterWord >> 8) & 0xFF) + DX;
        const int32 LbY = static_cast<int32>(CenterWord & 0xFF) + DY;
        return AcTerrainMath::AcTriangleInterpolate(AcTerrainMath::AcSplitDir(LbX, LbY, CX, CY),
            (X - CX * Cell) / Cell, (Y - CY * Cell) / Cell,
            Grid[CX * GridDim + CY].Z, Grid[(CX + 1) * GridDim + CY].Z,
            Grid[CX * GridDim + CY + 1].Z, Grid[(CX + 1) * GridDim + CY + 1].Z);
    }
    // Height of grid vertex (VX, VY) relative to the centre block, read from the neighbour that owns
    // it (adjacent blocks share an edge row). A vertex in a missing neighbour clamps to the centre
    // block's edge vertex, the fallback the terrain mesh uses for its vertex colours.
    float VertexHeight(int32 VX, int32 VY) const
    {
        const auto Owner = [](int32 V) { return V < 0 ? -1 : (V > GridDim - 1 ? 1 : 0); };
        int32 DX = Owner(VX), DY = Owner(VY);
        if (Has(DX, DY)) { VX -= DX * (GridDim - 1); VY -= DY * (GridDim - 1); }
        else
        {
            DX = 0; DY = 0;
            VX = FMath::Clamp(VX, 0, GridDim - 1);
            VY = FMath::Clamp(VY, 0, GridDim - 1);
        }
        return static_cast<float>(Grids[DX + 1][DY + 1][VX * GridDim + VY].Z);
    }
    // Standing-water eligibility of terrain vertex (VX, VY), relative to the centre block: the
    // generated terrain's collection (vertex colour R) times its flat-ground gate (vertex colour G),
    // from the same height neighbourhood, so a stone pools where the terrain under it would.
    float VertexPooling(int32 VX, int32 VY) const
    {
        constexpr double Cell = BlockCm / (GridDim - 1);
        const auto H = [this](int32 X, int32 Y) { return VertexHeight(X, Y); };
        const float Center = H(VX, VY);
        float NeighbourSum = 0.0f;
        for (int32 DX = -1; DX <= 1; ++DX)
        {
            for (int32 DY = -1; DY <= 1; ++DY)
            {
                if (DX != 0 || DY != 0) { NeighbourSum += H(VX + DX, VY + DY); }
            }
        }
        const float Gate = AcTerrainMath::AcPuddleSlopeGate(AcTerrainMath::AcVertexReliefUp(static_cast<float>(Cell),
            Center, H(VX - 1, VY), H(VX + 1, VY), H(VX, VY - 1), H(VX, VY + 1)));
        return AcSurfaceMath::PuddleCollection(Center, NeighbourSum / 8.0f) * Gate;
    }
};

// Vertex pooling over the centre block's grid and a one-vertex ring, interpolated at a stone's centre
// as the terrain mesh interpolates its vertex colours.
struct FPoolingGrid
{
    static constexpr int32 Side = GridDim + 2;
    float Values[Side * Side] = {};

    explicit FPoolingGrid(const FNeighborhood& N)
    {
        for (int32 VX = -1; VX <= GridDim; ++VX)
        {
            for (int32 VY = -1; VY <= GridDim; ++VY)
            {
                Values[(VX + 1) * Side + VY + 1] = N.VertexPooling(VX, VY);
            }
        }
    }
    float At(double X, double Y) const
    {
        constexpr double Cell = BlockCm / (GridDim - 1);
        const int32 CX = FMath::Clamp(FMath::FloorToInt(X / Cell), -1, GridDim - 1);
        const int32 CY = FMath::Clamp(FMath::FloorToInt(Y / Cell), -1, GridDim - 1);
        const float FX = FMath::Clamp(static_cast<float>(X / Cell - CX), 0.0f, 1.0f);
        const float FY = FMath::Clamp(static_cast<float>(Y / Cell - CY), 0.0f, 1.0f);
        const auto V = [this](int32 GX, int32 GY) { return Values[(GX + 1) * Side + GY + 1]; };
        return FMath::BiLerp(V(CX, CY), V(CX + 1, CY), V(CX, CY + 1), V(CX + 1, CY + 1), FX, FY);
    }
};

// One block's paving: per-prototype instance transforms in the terrain actor's frame (X east,
// -Y north), the per-instance shoulder value the stone material reads as custom data, and the
// terrain height under each stone's centre.
struct FLayout
{
    uint64 Digest = 0;
    int32 Count = 0;
    TArray<TArray<FTransform>> Instances;
    TArray<TArray<float>> Shoulders;
    TArray<TArray<float>> Grounds;
    // Standing-water eligibility under each stone (FPoolingGrid), its custom data 1.
    TArray<TArray<float>> Pools;
    // Stones bucketed by the 1 m cell holding their centre, so a point query reads a 3x3 cell
    // neighbourhood instead of the whole block. BucketStart holds BucketsPerSide^2 + 1 offsets into
    // BucketStones, each a (prototype, instance) pair. Empty when the block placed no stones.
    TArray<int32> BucketStart;
    TArray<FIntPoint> BucketStones;
};

constexpr double BucketCm = 100.0;
constexpr int32 BucketsPerSide = static_cast<int32>(BlockCm / BucketCm);

inline int32 BucketIndex(int32 BucketX, int32 BucketY) { return BucketX * BucketsPerSide + BucketY; }

inline void BuildBuckets(FLayout& Layout)
{
    Layout.BucketStart.Reset();
    Layout.BucketStones.Reset();
    if (Layout.Count == 0) { return; }
    auto BucketOf = [](const FVector& Position)
    {
        return BucketIndex(FMath::Clamp(FMath::FloorToInt(Position.X / BucketCm), 0, BucketsPerSide - 1),
            FMath::Clamp(FMath::FloorToInt(-Position.Y / BucketCm), 0, BucketsPerSide - 1));
    };
    Layout.BucketStart.Init(0, BucketsPerSide * BucketsPerSide + 1);
    for (const TArray<FTransform>& Stones : Layout.Instances)
    {
        for (const FTransform& Stone : Stones) { ++Layout.BucketStart[BucketOf(Stone.GetLocation()) + 1]; }
    }
    for (int32 Bucket = 1; Bucket < Layout.BucketStart.Num(); ++Bucket)
    {
        Layout.BucketStart[Bucket] += Layout.BucketStart[Bucket - 1];
    }
    TArray<int32> Fill(Layout.BucketStart.GetData(), Layout.BucketStart.Num() - 1);
    Layout.BucketStones.SetNumUninitialized(Layout.BucketStart.Last());
    for (int32 Prototype = 0; Prototype < Layout.Instances.Num(); ++Prototype)
    {
        for (int32 Index = 0; Index < Layout.Instances[Prototype].Num(); ++Index)
        {
            Layout.BucketStones[Fill[BucketOf(Layout.Instances[Prototype][Index].GetLocation())]++] =
                FIntPoint(Prototype, Index);
        }
    }
}

// How far the paving stands above the terrain at a plan point (layout frame: X east, -Y north, Z up):
// the largest rise of a stone top over the terrain among stones within ReachCm of the point, and the
// terrain height under that stone at the point. A stone's top and the terrain under it are parallel
// planes through its top point and its centre's ground, tilted with the terrain-fitted stone, the top
// also by the prototype's own slope. False when no stone lies that close, which
// includes every point off the paved road.
inline bool StoneRise(const FLayout& Layout, const TArray<FVector>& Sizes, const TArray<FStoneTop>& Tops,
    double X, double Y, double ReachCm, double& OutRiseCm, double& OutGroundZ)
{
    if (Layout.BucketStart.IsEmpty()) { return false; }
    const int32 CenterX = FMath::FloorToInt(X / BucketCm), CenterY = FMath::FloorToInt(-Y / BucketCm);
    bool bFound = false;
    for (int32 BucketX = CenterX - 1; BucketX <= CenterX + 1; ++BucketX)
    {
        for (int32 BucketY = CenterY - 1; BucketY <= CenterY + 1; ++BucketY)
        {
            if (BucketX < 0 || BucketX >= BucketsPerSide || BucketY < 0 || BucketY >= BucketsPerSide) { continue; }
            const int32 Bucket = BucketIndex(BucketX, BucketY);
            for (int32 Slot = Layout.BucketStart[Bucket]; Slot < Layout.BucketStart[Bucket + 1]; ++Slot)
            {
                const FIntPoint Stone = Layout.BucketStones[Slot];
                if (!Sizes.IsValidIndex(Stone.X) || !Tops.IsValidIndex(Stone.X)) { continue; }
                const FTransform& Instance = Layout.Instances[Stone.X][Stone.Y];
                const FVector Center = Instance.GetLocation();
                const FVector Scale = Instance.GetScale3D();
                const double HalfX = Sizes[Stone.X].X * .5 * FMath::Abs(Scale.X);
                const double HalfY = Sizes[Stone.X].Y * .5 * FMath::Abs(Scale.Y);
                const double QX = FMath::Clamp(X, Center.X - HalfX, Center.X + HalfX);
                const double QY = FMath::Clamp(Y, Center.Y - HalfY, Center.Y + HalfY);
                if (FMath::Square(X - QX) + FMath::Square(Y - QY) > FMath::Square(ReachCm)) { continue; }
                const FVector Up = Instance.GetRotation().GetUpVector();
                if (Up.Z <= UE_KINDA_SMALL_NUMBER) { continue; }
                // Height of the plane through Origin with normal Up at plan point (PX, PY).
                auto PlaneZ = [&Up](const FVector& Origin, double PX, double PY)
                {
                    return Origin.Z - (Up.X * (PX - Origin.X) + Up.Y * (PY - Origin.Y)) / Up.Z;
                };
                const FStoneTop& Face = Tops[Stone.X];
                const FVector Local = Instance.InverseTransformPosition(FVector(QX, QY, PlaneZ(Center, QX, QY)));
                const FVector Top = Instance.TransformPosition(
                    FVector(Local.X, Local.Y, Face.HeightCm + Face.SlopeX * Local.X + Face.SlopeY * Local.Y));
                const FVector Ground(Center.X, Center.Y, Layout.Grounds[Stone.X][Stone.Y]);
                const double Rise = PlaneZ(Top, QX, QY) - PlaneZ(Ground, QX, QY);
                if (!bFound || Rise > OutRiseCm)
                {
                    OutRiseCm = Rise;
                    OutGroundZ = PlaneZ(Ground, X, Y);
                    bFound = true;
                }
            }
        }
    }
    return bFound;
}

// Digest of every input placement reads, so a cached layout is reused only for identical inputs.
inline uint64 InputDigest(uint32 Word, const FNeighborhood& N, const TArray<FVector>& Sizes)
{
    FXxHash64Builder Builder;
    Builder.Update(&Word, sizeof(Word));
    Builder.Update(&N.Resolution, sizeof(N.Resolution));
    Builder.Update(&N.Stride, sizeof(N.Stride));
    Builder.Update(Sizes.GetData(), Sizes.Num() * sizeof(FVector));
    for (int32 I = 0; I < 3; ++I)
    {
        for (int32 J = 0; J < 3; ++J)
        {
            const int32 WeightBytes = N.Weights[I][J].Num(), GridEntries = N.Grids[I][J].Num();
            Builder.Update(&WeightBytes, sizeof(WeightBytes));
            Builder.Update(N.Weights[I][J].GetData(), WeightBytes);
            Builder.Update(&GridEntries, sizeof(GridEntries));
            Builder.Update(N.Grids[I][J].GetData(), GridEntries * sizeof(FVector));
            // The terrain cut is loaded once per session, so whether a block has one identifies it.
            const uint8 bCut = N.Ground.Blocks[I][J].IsValid() ? 1 : 0;
            Builder.Update(&bCut, sizeof(bCut));
        }
    }
    return Builder.Finalize().Hash;
}

// Place every stone whose course centre line lies inside the block. Shallow crowns, flatter
// travelled centres, buried margins and terrain-fitted rotation follow the accepted Holtburg recipe.
inline void Place(uint32 Word, const FNeighborhood& N, const TArray<FVector>& Sizes, FLayout& Out)
{
    Out.Count = 0;
    Out.Instances.Reset(); Out.Instances.SetNum(Sizes.Num());
    Out.Shoulders.Reset(); Out.Shoulders.SetNum(Sizes.Num());
    Out.Grounds.Reset(); Out.Grounds.SetNum(Sizes.Num());
    Out.Pools.Reset(); Out.Pools.SetNum(Sizes.Num());
    Out.BucketStart.Reset(); Out.BucketStones.Reset();
    Out.Digest = InputDigest(Word, N, Sizes);
    if (!N.Has(0, 0) || Sizes.IsEmpty()) { return; }
    const int32 LbX = static_cast<int32>((Word >> 8) & 0xFF), LbY = static_cast<int32>(Word & 0xFF);
    const int64 FirstRow = static_cast<int64>(LbY) * RowsPerBlock;
    const double NorthOrigin = LbY * BlockCm;
    // Road-free control rows (with the filter's one-row reach) lay no courses at all.
    TArray<bool> RowRoad;
    RowRoad.Init(false, N.Resolution + 2);
    for (int32 TY = -1; TY <= N.Resolution; ++TY) { RowRoad[TY + 1] = N.RowMayHaveRoad(TY); }
    const bool bAnyCut = N.Ground.HasCut();
    const FPoolingGrid Pooling(N);
    TArray<FStoneSlot> Slots;
    for (int64 Row = FirstRow - 1; Row <= FirstRow + RowsPerBlock; ++Row)
    {
        const double Bed0 = Bed(Row), Bed1 = Bed(Row + 1);
        const double Y = (Bed0 + Bed1) * .5 - NorthOrigin;
        if (Y < 0 || Y >= BlockCm) { continue; } // the course belongs to the block holding its centre line
        const int32 TY = FMath::Clamp(FMath::FloorToInt(Y / BlockCm * N.Resolution), 0, N.Resolution - 1);
        if (!RowRoad[TY] && !RowRoad[TY + 1] && !RowRoad[TY + 2]) { continue; }
        SweepCourse(Row, LbX, Sizes, Slots);
        const double Depth = Bed1 - Bed0 - 1.7;
        for (const FStoneSlot& Slot : Slots)
        {
            const double CX = Slot.CenterX;
            const FVector& Size = Sizes[Slot.Prototype];
            const double Cover = N.Coverage(CX, Y);
            const double Support = Smooth(.10, .78, Cover);
            if (Support < .015) { continue; }
            const double GX = (N.Height(CX + 1, Y) - N.Height(CX - 1, Y)) * .5;
            const double GY = (N.Height(CX, Y + 1) - N.Height(CX, Y - 1)) * .5;
            const double Pitch = FMath::Atan2(GX, 1.0);
            const double Roll = FMath::Atan2(GY, FMath::Sqrt(1 + GX * GX));
            const FRotator Rotation(FMath::RadiansToDegrees(Pitch), 0, FMath::RadiansToDegrees(Roll));
            const FVector Scale(1 / FMath::Cos(Pitch), Depth / Size.Y / FMath::Cos(Roll),
                1 - .2 * Smooth(.72, .98, Cover));
            const double Z = N.Height(CX, Y);
            double Gap = 0;
            // Check the complete footprint against coverage and triangle creases. Bases extend
            // 6 cm below the pavement; reject gaps that would expose them.
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                for (int32 DY = -1; DY <= 1; ++DY)
                {
                    if (DX == 0 && DY == 0) { continue; }
                    const FVector Offset = Rotation.RotateVector(
                        FVector(DX * Size.X * .5, DY * Size.Y * .5, 0) * Scale);
                    const double QX = CX + Offset.X, QY = Y - Offset.Y;
                    if (!N.Supported(QX, QY) || N.Coverage(QX, QY) <= 0) { Gap = 100; continue; }
                    Gap = FMath::Max(Gap, Z + Offset.Z - N.Height(QX, QY));
                }
            }
            if (Gap > 5) { continue; }
            if (bAnyCut)
            {
                FAcTerrainGroundCoverage::FPolygon Footprint;
                for (const FIntPoint Corner : {FIntPoint(-1, -1), FIntPoint(1, -1), FIntPoint(1, 1), FIntPoint(-1, 1)})
                {
                    const FVector Offset = Rotation.RotateVector(
                        FVector(Corner.X * Size.X * .5, Corner.Y * Size.Y * .5, 0) * Scale);
                    Footprint.Emplace(CX + Offset.X, Y - Offset.Y);
                }
                // A stone in a building floor's terrain hole (#2895) stands through the floor.
                if (!N.Ground.Covers(Footprint)) { continue; }
            }
            const double FieldX = CX + LbX * BlockCm, FieldY = Y + NorthOrigin;
            const double Patina = FMath::PerlinNoise2D(FVector2D(FieldX / 115 + 51, FieldY / 115 + 13)) * .5 + .5;
            const double EdgePatch = FMath::PerlinNoise2D(FVector2D(FieldX / 170 + 17, FieldY / 170 + 37)) * .5 + .5;
            const double Burial = (1 - Support) * 6 + Smooth(.64, .83, Patina) * 2 +
                FMath::Max(0.0, Gap - .5) + ShoulderBurial(Cover, EdgePatch);
            Out.Instances[Slot.Prototype].Emplace(Rotation, FVector(CX, -Y, Z - Burial), Scale);
            Out.Shoulders[Slot.Prototype].Add(static_cast<float>(Shoulder(Cover)));
            Out.Grounds[Slot.Prototype].Add(static_cast<float>(Z));
            Out.Pools[Slot.Prototype].Add(Pooling.At(CX, Y));
            ++Out.Count;
        }
    }
    BuildBuckets(Out);
}
}
