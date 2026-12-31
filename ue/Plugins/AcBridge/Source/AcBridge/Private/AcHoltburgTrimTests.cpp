#include "AcHoltburgTrim.h"
#include "AcHoltburgThatch.h"
#include "AcHoltburgRoofClip.h"
#include "AcHoltburgFrames.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgRoofTrimTest,
    "Mattekar.Holtburg.RoofTrimClearance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgRoofTrimTest::RunTest(const FString&)
{
    const FVector A(0,0,0),B(200,0,0);
    const FVector Left=FVector(0,.65,.76).GetSafeNormal();
    const FVector Right=FVector(0,-.8,.6).GetSafeNormal();
    const auto Build=[&](bool bRoof,bool bSharedWall)
    {
        AcHoltburgTrim::FEdges Edges;
        Edges.Add(A,B,Left,bRoof);
        if (bSharedWall) { Edges.Add(B,A,Right,false); }
        TArray<FVector> P,N;
        TArray<int32> I;
        TArray<FVector2D> U;
        TArray<FProcMeshTangent> T;
        Edges.Append(P,I,N,U,T);
        return P;
    };
    TestEqual(TEXT("roof boundary has no timber"),Build(true,false).Num(),0);
    TestEqual(TEXT("shared wall and roof edge has no timber"),Build(true,true).Num(),0);
    const TArray<FVector> Wall=Build(false,false);
    TestEqual(TEXT("exposed wall retains its beveled board"),Wall.Num(),48);
    double Minimum=100;
    for (FVector V:Wall) { Minimum=FMath::Min(Minimum,FVector::DotProduct(V,Left)); }
    TestTrue(TEXT("wall trim keeps its original base plane"),FMath::Abs(Minimum)<.001);
    // A wall board straddling the roof plane must retain only its lower part.
    TArray<FVector> ClipP={FVector(2,2,-2),FVector(4,2,-2),FVector(3,2,2)};
    TArray<int32> ClipI={0,1,2};
    TArray<FVector> ClipN={FVector(0,-1,0),FVector(0,-1,0),FVector(0,-1,0)};
    TArray<FVector2D> ClipU={FVector2D(0,0),FVector2D(1,0),FVector2D(.5,1)};
    TArray<FProcMeshTangent> ClipT;
    ClipT.Init(FProcMeshTangent(FVector(1,0,0),false),3);
    TArray<AcHoltburgRoofClip::FRoof> Roofs={{FVector(0,0,0),FVector(10,0,0),FVector(0,10,0),FVector(0,0,1)}};
    AcHoltburgRoofClip::ClipWallFraming(ClipP,ClipI,ClipN,ClipU,ClipT,Roofs);
    TestTrue(TEXT("exposed wall framing remains"),!ClipP.IsEmpty());
    bool bBelow=true;
    for (FVector V:ClipP) { bBelow &= V.Z<=-.349; }
    TestTrue(TEXT("wall framing cannot protrude through shingles"),bBelow);
    TArray<FVector> Base={FVector(0,0,100),FVector(20,0,180)};
    TArray<FVector> WithReeds=Base;
    WithReeds.Add(FVector(0,0,-100));
    TArray<FVector> BaseNormals,ReedNormals;
    BaseNormals.Init(FVector::UpVector,2); ReedNormals.Init(FVector::UpVector,3);
    AcHoltburgThatch::ShapeEave(Base,BaseNormals,2);
    AcHoltburgThatch::ShapeEave(WithReeds,ReedNormals,2);
    TestTrue(TEXT("reed length does not move the roof warp reference"),
        Base[0].Equals(WithReeds[0]) && Base[1].Equals(WithReeds[1]));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgFrameJointTest,
    "Mattekar.Holtburg.FrameJoints",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgFrameJointTest::RunTest(const FString&)
{
    // A clipped half-panel represents the boundary of a source opening.
    const AcHoltburgFrames::FPoint Panel[]={
        {FVector(0,0,0),FVector2D(0,0)},
        {FVector(300,0,0),FVector2D(1,0)},
        {FVector(0,0,300),FVector2D(0,1)}};
    TArray<FVector> P,N;
    TArray<int32> I;
    TArray<FVector2D> U;
    TArray<FProcMeshTangent> T;
    AcHoltburgFrames::Append(0,Panel,FVector(0,-1,0),P,I,N,U,T);
    TestTrue(TEXT("unknown surfaces keep their native route"),P.IsEmpty());
    AcHoltburgFrames::Append(0x080007E3,Panel,FVector(0,-1,0),P,I,N,U,T);
    TestTrue(TEXT("known framing is generated"),!P.IsEmpty());
    bool bClipped=true,bBasis=true,bPost=false,bRail=false,bBrace=false;
    for (int32 V=0; V<P.Num(); ++V)
    {
        bClipped &= P[V].X>=-.001 && P[V].Z>=-.001 && P[V].X+P[V].Z<=300.001;
        bBasis &= !N[V].ContainsNaN() && !T[V].TangentX.ContainsNaN() &&
            N[V].IsNormalized() && T[V].TangentX.IsNormalized() &&
            FMath::Abs(FVector::DotProduct(N[V],T[V].TangentX))<.001;
        bPost |= FMath::IsNearlyEqual(-P[V].Y,5.5,.001);
        bRail |= FMath::IsNearlyEqual(-P[V].Y,4.5,.001);
        bBrace |= FMath::IsNearlyEqual(-P[V].Y,3.5,.001);
    }
    TestTrue(TEXT("framing projection cannot fill the source opening"),bClipped);
    TestTrue(TEXT("bevel and side tangent frames remain orthonormal"),bBasis);
    TestTrue(TEXT("posts rails and braces have distinct joint depths"),bPost && bRail && bBrace);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoltburgWindowCornersTest,
    "Mattekar.Holtburg.WindowCorners",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoltburgWindowCornersTest::RunTest(const FString&)
{
    // Rectangular window cutout on +X wall: Y in [100, 210], Z in [200, 350].
    // Plaster sits outside all four cutout edges (concave opening corners).
    const FVector WallN(1, 0, 0);
    const FVector BL(0, 100, 200), BR(0, 210, 200), TR(0, 210, 350), TL(0, 100, 350);
    const FVector Above(0, 155, 400), Below(0, 155, 150), Left(0, 50, 275), Right(0, 260, 275);
    AcHoltburgTrim::FEdges Opening;
    Opening.Add(TL, TR, WallN, false, &Above); // lintel
    Opening.Add(BL, BR, WallN, false, &Below); // sill
    Opening.Add(BL, TL, WallN, false, &Left);  // left post
    Opening.Add(BR, TR, WallN, false, &Right); // right post
    TArray<FVector> P, N;
    TArray<int32> I;
    TArray<FVector2D> U;
    TArray<FProcMeshTangent> T;
    TArray<FColor> C;
    Opening.Append(P, I, N, U, T, &C);
    TestEqual(TEXT("every trim vertex has a color"), C.Num(), P.Num());
    double MinY = 1e9, MaxY = -1e9, MaxX = -1e9;
    bool bHasEndCap = false, bHasBoardSide = false, bPostCoplanarAtLintel = false;
    bool bLintelGrainHorizontal = false, bPostGrainVertical = false;
    for (int32 Tri = 0; Tri + 2 < I.Num(); Tri += 3)
    {
        const FVector A = P[I[Tri]], B = P[I[Tri + 1]], D = P[I[Tri + 2]];
        const FVector2D UA = U[I[Tri]], UB = U[I[Tri + 1]], UD = U[I[Tri + 2]];
        const FVector TriN = N[I[Tri]];
        const uint8 Alpha = C[I[Tri]].A;
        bHasEndCap |= (Alpha == 128);
        bHasBoardSide |= (Alpha == 0);
        for (const FVector& V : {A, B, D})
        {
            MinY = FMath::Min(MinY, V.Y);
            MaxY = FMath::Max(MaxY, V.Y);
            MaxX = FMath::Max(MaxX, V.X);
        }
        // No post end cap may lie coplanar with the lintel underside (Z=345) above the back shoulder (X>1.01).
        if (Alpha == 128 && FMath::Abs(TriN.Z) > 0.95 &&
            FMath::Max3(A.X, B.X, D.X) > 1.01 &&
            (FMath::IsNearlyEqual(A.Z, 345.0, 0.05) || FMath::IsNearlyEqual(A.Z, 205.0, 0.05)))
        {
            bPostCoplanarAtLintel = true;
        }
        // Front face of lintel (X=5, Z around 350): UV.y must vary with Y (horizontal grain).
        if (Alpha == 0 && FMath::IsNearlyEqual(A.X, 5.0, 0.05) &&
            FMath::IsNearlyEqual(B.X, 5.0, 0.05) && FMath::IsNearlyEqual(D.X, 5.0, 0.05) && A.Z > 340.0)
        {
            const double DY = FMath::Max3(A.Y, B.Y, D.Y) - FMath::Min3(A.Y, B.Y, D.Y);
            const double DV = FMath::Max3(UA.Y, UB.Y, UD.Y) - FMath::Min3(UA.Y, UB.Y, UD.Y);
            bLintelGrainHorizontal |= (DY > 100.0 && DV > 0.3);
        }
        // Front face of left post (X=4, Y around 100): UV.y must vary with Z (vertical grain), Z trimmed to [205,345].
        if (Alpha == 0 && FMath::IsNearlyEqual(A.X, 4.0, 0.05) &&
            FMath::IsNearlyEqual(B.X, 4.0, 0.05) && FMath::IsNearlyEqual(D.X, 4.0, 0.05) && A.Y < 110.0)
        {
            const double MinZ = FMath::Min3(A.Z, B.Z, D.Z), MaxZ = FMath::Max3(A.Z, B.Z, D.Z);
            const double MinV = FMath::Min3(UA.Y, UB.Y, UD.Y), MaxV = FMath::Max3(UA.Y, UB.Y, UD.Y);
            const double DV = MaxV - MinV;
            TestTrue(TEXT("post butts strictly between sill and lintel"), MinZ >= 204.99 && MaxZ <= 345.01);
            TestTrue(TEXT("single jamb stays inside one unbroken plank V span"), MinV > 0.01 && MaxV < 0.99);
            bPostGrainVertical |= (MaxZ - MinZ > 100.0 && DV > 0.3);
        }
        if (Alpha == 0)
        {
            for (const FVector2D& UV : {UA, UB, UD})
            {
                const double FracU = UV.X - FMath::FloorToDouble(UV.X);
                TestTrue(TEXT("board UV.x stays inside clean plank interior"), FracU >= 0.12 && FracU <= 0.88);
            }
        }
    }
    TestTrue(TEXT("lintel and sill extend flush across posts"), FMath::IsNearlyEqual(MinY, 95.0, 0.05) && FMath::IsNearlyEqual(MaxY, 215.0, 0.05));
    TestTrue(TEXT("lintel and sill sit one bevel prouder than posts"), FMath::IsNearlyEqual(MaxX, 5.0, 0.05));
    TestTrue(TEXT("exposed ends receive end-grain caps and sides receive board alpha"), bHasEndCap && bHasBoardSide);
    TestFalse(TEXT("no coplanar post cap inside lintel or sill underside"), bPostCoplanarAtLintel);
    TestTrue(TEXT("lintel grain runs horizontally and post grain runs vertically"), bLintelGrainHorizontal && bPostGrainVertical);

    // Non-opening convex corner (doorway jamb down to floor + bottom wall edge) and gable slope must stay untouched.
    AcHoltburgTrim::FEdges DoorFoot;
    const FVector FloorLeft(0, 0, 0), DoorBase(0, 100, 0), DoorTop(0, 100, 200), SlopeTop(0, 200, 300);
    const FVector PlasterLeft(0, 50, 100);
    DoorFoot.Add(FloorLeft, DoorBase, WallN, false, &PlasterLeft);
    DoorFoot.Add(DoorBase, DoorTop, WallN, false, &PlasterLeft);
    DoorFoot.Add(DoorTop, SlopeTop, WallN, false, &PlasterLeft);
    TArray<FVector> DP, DN;
    TArray<int32> DI;
    TArray<FVector2D> DU;
    TArray<FProcMeshTangent> DT;
    TArray<FColor> DC;
    DoorFoot.Append(DP, DI, DN, DU, DT, &DC);
    double DoorMaxX = -1e9, DoorMinZ = 1e9;
    bool bDoorEndCap = false;
    for (int32 K = 0; K < DP.Num(); ++K)
    {
        DoorMaxX = FMath::Max(DoorMaxX, DP[K].X);
        DoorMinZ = FMath::Min(DoorMinZ, DP[K].Z);
        bDoorEndCap |= (DC[K].A == 128);
    }
    TestTrue(TEXT("convex door foot and gable slope keep base depth"), FMath::IsNearlyEqual(DoorMaxX, 4.0, 0.05));
    TestTrue(TEXT("floor-standing door jamb is not trimmed short"), DoorMinZ <= 0.01);
    TestFalse(TEXT("non-opening corners add no extra end caps"), bDoorEndCap);
    return true;
}
#endif
