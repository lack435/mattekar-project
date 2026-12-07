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
#endif
