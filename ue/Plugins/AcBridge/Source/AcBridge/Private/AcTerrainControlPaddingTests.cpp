#include "AcTerrainControlPadding.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTerrainControlPaddingTest,
    "Mattekar.World.Terrain.ControlPadding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTerrainControlPaddingTest::RunTest(const FString& Parameters)
{
    constexpr int32 N = 8, Bpt = 2;
    for (int32 Padding : {1, 3})
    {
        const int32 M = N + 2 * Padding;
        TArray<uint8> Padded;
        Padded.SetNumZeroed(M * M * Bpt);
        for (int32 Dy = -1; Dy <= 1; ++Dy)
            for (int32 Dx = -1; Dx <= 1; ++Dx)
            {
                TArray<uint8> Source;
                Source.SetNumUninitialized(N * N * Bpt);
                for (int32 Y = 0; Y < N; ++Y)
                    for (int32 X = 0; X < N; ++X)
                    {
                        Source[(Y * N + X) * Bpt] = 32 + Dx * N + X;
                        Source[(Y * N + X) * Bpt + 1] = 32 + Dy * N + Y;
                    }
                CopyTerrainControlSection(Padded, Source, N, Bpt, Padding, Dx, Dy, true);
            }
        for (int32 Y = 0; Y < M; ++Y)
            for (int32 X = 0; X < M; ++X)
            {
                TestEqual(TEXT("Horizontal neighbour continuity"), int32(Padded[(Y * M + X) * Bpt]), 32 + X - Padding);
                TestEqual(TEXT("Vertical neighbour continuity"), int32(Padded[(Y * M + X) * Bpt + 1]), 32 + Y - Padding);
            }
        TArray<uint8> Center;
        Center.SetNumUninitialized(N * N * Bpt);
        for (int32 I = 0; I < N * N; ++I)
        {
            Center[I * Bpt] = I % N;
            Center[I * Bpt + 1] = I / N;
        }
        for (int32 Dy = -1; Dy <= 1; ++Dy)
            for (int32 Dx = -1; Dx <= 1; ++Dx)
                CopyTerrainControlSection(Padded, Center, N, Bpt, Padding, Dx, Dy, false);
        for (int32 Y = 0; Y < M; ++Y)
            for (int32 X = 0; X < M; ++X)
            {
                TestEqual(TEXT("Missing neighbour clamps X"), int32(Padded[(Y * M + X) * Bpt]), FMath::Clamp(X - Padding, 0, N - 1));
                TestEqual(TEXT("Missing neighbour clamps Y"), int32(Padded[(Y * M + X) * Bpt + 1]), FMath::Clamp(Y - Padding, 0, N - 1));
            }
    }
    return true;
}
#endif
