#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"

// Rounded, uneven thatch bundles below the source roof; no collision or raised ridge.
namespace AcHoltburgThatch
{
// Uneven compressed courses run across the slope, with a short rounded overlap.
inline double Relief(FVector P)
{
    const double Warp=0.06*FMath::Sin(P.X*.012+P.Y*.009)
        +0.04*FMath::Sin(P.X*.037-P.Y*.021);
    const double Phase=P.Z/65.0+Warp;
    const double T=Phase-FMath::FloorToDouble(Phase);
    const double Lip=FMath::SmoothStep(0.0,0.28,T)*(1.0-T);
    // Compressed reed ends leave short, shallow overlaps rather than broad waves.
    const double Patch=FMath::SmoothStep(-0.35,0.65,
        FMath::Sin(P.X*.047+P.Y*.039)*FMath::Sin(P.Z*.033+P.X*.017));
    return 1.0+Lip*(0.5+1.4*Patch);
}
inline FVector SurfaceNormal(FVector P,FVector N)
{
    const FVector G((Relief(P+FVector(1,0,0))-Relief(P-FVector(1,0,0)))*.5,
        (Relief(P+FVector(0,1,0))-Relief(P-FVector(0,1,0)))*.5,
        (Relief(P+FVector(0,0,1))-Relief(P-FVector(0,0,1)))*.5);
    return (N-G+N*FVector::DotProduct(G,N)).GetSafeNormal();
}
inline double BundleNoise(FVector P,double Scale)
{
    const double X=P.X/Scale,Y=P.Y/Scale;
    const double IX=FMath::FloorToDouble(X),IY=FMath::FloorToDouble(Y);
    const double FX=FMath::SmoothStep(0.0,1.0,X-IX),FY=FMath::SmoothStep(0.0,1.0,Y-IY);
    const auto Hash=[](double A,double B)
    {
        const double V=FMath::Sin(A*127.1+B*311.7)*43758.5453;
        return V-FMath::FloorToDouble(V);
    };
    return FMath::Lerp(FMath::Lerp(Hash(IX,IY),Hash(IX+1,IY),FX),
        FMath::Lerp(Hash(IX,IY+1),Hash(IX+1,IY+1),FX),FY);
}
inline void ShapeEave(TArray<FVector>& Positions,TArray<FVector>& Normals,int32 BaseVertexCount)
{
    if (BaseVertexCount<=0) { return; }
    // Anchor the shared warp to the roof grid, never to generated reed tips.
    // Warp the attached skirt too, so its roots stay joined to the roof.
    double Low=Positions[0].Z;
    for (int32 I=0; I<BaseVertexCount; ++I) { Low=FMath::Min(Low,Positions[I].Z); }
    const auto Offset=[Low](FVector P)
    {
        const double Fade=1.0-FMath::SmoothStep(Low+45.0,Low+200.0,P.Z);
        // Only extend the edge: lifting the source roof bottom can expose wall gaps.
        // Approved eave audition retains 20% of the original droop. Apply it at
        // generation time, avoiding a second mesh and numerical unwarping pass.
        return (-4.0-BundleNoise(P,23.0)*32.0-BundleNoise(P+FVector(17,-23,0),8.0)*12.0)*Fade*.2;
    };
    for (int32 I=0; I<Positions.Num(); ++I)
    {
        FVector& P=Positions[I];
        if (P.Z>Low+200.0) { continue; }
        const double DX=(Offset(P+FVector(1,0,0))-Offset(P-FVector(1,0,0)))*.5;
        const double DY=(Offset(P+FVector(0,1,0))-Offset(P-FVector(0,1,0)))*.5;
        const double DZ=(Offset(P+FVector(0,0,1))-Offset(P-FVector(0,0,1)))*.5;
        const FVector N=Normals[I];
        const double NZ=N.Z/(1.0+DZ);
        Normals[I]=FVector(N.X-NZ*DX,N.Y-NZ*DY,NZ).GetSafeNormal();
        P.Z+=Offset(P);
    }
}
struct FEdge
{
    FVector A, B, Normal;
    FVector NormalA, NormalB;
    FVector2D U, V;
    int32 Count=0;
};
class FEdges
{
    TMap<FString,FEdge> Edges;
public:
    void Add(FVector A,FVector B,FVector2D U,FVector2D V,FVector Interior,FVector NormalA,FVector NormalB)
    {
        const auto Key=[](FVector P) { return FString::Printf(TEXT("%d,%d,%d"),
            FMath::RoundToInt(P.X*10),FMath::RoundToInt(P.Y*10),FMath::RoundToInt(P.Z*10)); };
        FString KA=Key(A),KB=Key(B);
        if (KA>KB) { Swap(KA,KB); Swap(A,B); Swap(U,V); Swap(NormalA,NormalB); }
        FEdge& E=Edges.FindOrAdd(KA+TEXT("/")+KB);
        if (!E.Count)
        {
            E.A=A; E.B=B; E.U=U; E.V=V;
            E.NormalA=NormalA; E.NormalB=NormalB;
            E.Normal=FVector::CrossProduct((B-A).GetSafeNormal(),FVector::UpVector).GetSafeNormal();
            if (FVector::DotProduct(E.Normal,Interior-(A+B)*.5)>0) { E.Normal=-E.Normal; }
        }
        ++E.Count;
    }
    void Append(TArray<FVector>& Positions,TArray<int32>& Indices,TArray<FVector>& Normals,
        TArray<FVector2D>& Uvs,TArray<FProcMeshTangent>& Tangents) const
    {
        for (const auto& Pair:Edges)
        {
            const FEdge& E=Pair.Value;
            if (E.Count!=1) { continue; }
            const FVector Along=(E.B-E.A).GetSafeNormal();
            const FVector N=E.Normal;
            if (N.IsNearlyZero()) { continue; }
            const int32 Steps=FMath::Max(1,FMath::CeilToInt((E.B-E.A).Size()/5.0));
            for (int32 Step=0; Step<Steps; ++Step)
            {
                const double T0=double(Step)/Steps,T1=double(Step+1)/Steps;
                const FVector RawA=FMath::Lerp(E.A,E.B,T0),RawB=FMath::Lerp(E.A,E.B,T1);
                const FVector A=RawA+FMath::Lerp(E.NormalA,E.NormalB,T0).GetSafeNormal()*Relief(RawA);
                const FVector B=RawB+FMath::Lerp(E.NormalA,E.NormalB,T1).GetSafeNormal()*Relief(RawB);
                const auto Depth=[](FVector P) { return 30.0+5.0*FMath::Sin(P.X*.11+P.Y*.13)
                    +3.0*FMath::Sin(P.X*.79-P.Y*.53); };
                const FVector2D U=FMath::Lerp(E.U,E.V,T0),V=FMath::Lerp(E.U,E.V,T1);
                const FVector2D Profile[]={{0,0},{9,.25},{11,.70},{3,1}};
                for (int32 Face=0; Face<3; ++Face)
                {
                    const FVector2D P=Profile[Face],Q=Profile[Face+1];
                    const FVector Points[]={A+N*P.X-FVector(0,0,Depth(A)*P.Y),
                        B+N*P.X-FVector(0,0,Depth(B)*P.Y),
                        B+N*Q.X-FVector(0,0,Depth(B)*Q.Y),
                        A+N*Q.X-FVector(0,0,Depth(A)*Q.Y)};
                    const FVector2D Tex[]={U+FVector2D(0,P.Y*.06),V+FVector2D(0,P.Y*.06),
                        V+FVector2D(0,Q.Y*.06),U+FVector2D(0,Q.Y*.06)};
                    const FVector FaceNormal=(N*(Q.Y-P.Y)*30+FVector::UpVector*(Q.X-P.X)).GetSafeNormal();
                    const int32 Order[]={0,1,2,0,2,3};
                    for (int32 I:Order)
                    {
                        Indices.Add(Positions.Add(Points[I])); Normals.Add(FaceNormal); Uvs.Add(Tex[I]);
                        Tangents.Add(FProcMeshTangent(Along,true));
                    }
                }
                // Short tapered reed ends overlap the skirt and break its solid lower edge.
                // Position-derived variation stays stable across rebuilds and edge ordering.
                for (int32 Reed=0; Reed<3; ++Reed)
                {
                    const double T=(Reed+.5)/3.0;
                    const FVector Root=FMath::Lerp(A,B,T);
                    const auto Seed=[&Root](double Salt)
                    {
                        const double V=FMath::Sin(Root.X*1.731+Root.Y*2.317+Root.Z*.719+Salt)*43758.5453;
                        return V-FMath::FloorToDouble(V);
                    };
                    const double HalfWidth=.45+Seed(3)*1.4;
                    const double Length=5.0+Seed(11)*15.0+(Seed(41)>.8 ? 7.0 : 0.0);
                    const FVector Base=Root+N*10.0-FVector::UpVector*(Depth(Root)*.68);
                    const FVector Tip=Root+N*(4.0+Seed(23)*5.0)
                        +Along*((Seed(31)-.5)*3.0)-FVector::UpVector*(Depth(Root)+Length);
                    const FVector2D Tex=FMath::Lerp(U,V,T);
                    const FVector Points[]={Base-Along*HalfWidth,Base+Along*HalfWidth,Tip};
                    const FVector2D ReedUvs[]={Tex+FVector2D(-.0005,.04),
                        Tex+FVector2D(.0005,.04),Tex+FVector2D(0,.065+Length*.001)};
                    FVector ReedNormal=FVector::CrossProduct(Points[1]-Points[0],Points[2]-Points[0]).GetSafeNormal();
                    if (FVector::DotProduct(ReedNormal,N)<0) { ReedNormal=-ReedNormal; }
                    for (int32 I=0; I<3; ++I)
                    {
                        Indices.Add(Positions.Add(Points[I])); Normals.Add(ReedNormal);
                        Uvs.Add(ReedUvs[I]); Tangents.Add(FProcMeshTangent(Along,true));
                    }
                }
            }
        }
    }
};
}
