#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"

// Clip shallow framing to the source UV triangles so openings and placement survive.
namespace AcHoltburgFrames
{
struct FPoint { FVector Position; FVector2D Uv; };
struct FStrip { FVector2D A, B; double Width; };
inline void Append(uint32 Surface, const FPoint* Triangle, FVector Normal,
    TArray<FVector>& Positions, TArray<int32>& Indices, TArray<FVector>& Normals,
    TArray<FVector2D>& Uvs, TArray<FProcMeshTangent>& Tangents)
{
    if (Surface != 0x0800074E && Surface != 0x080007E3 && Surface != 0x080007E5) { return; }
    TArray<FStrip> Strips = {
        {{0.035,0},{0.035,1},0.035}, {{0.965,0},{0.965,1},0.035},
        {{0,0.045},{1,0.045},0.045}, {{0,0.955},{1,0.955},0.045}};
    if (Surface == 0x080007E3 || Surface == 0x080007E5)
    {
        Strips.Add({{0.065,0.09},{0.935,0.91},0.038});
        if (Surface == 0x080007E3) { Strips.Add({{0.065,0.91},{0.935,0.09},0.038}); }
    }
    FVector2D Min = Triangle[0].Uv, Max = Min;
    for (int32 I=1; I<3; ++I)
    {
        Min.X=FMath::Min(Min.X,Triangle[I].Uv.X); Min.Y=FMath::Min(Min.Y,Triangle[I].Uv.Y);
        Max.X=FMath::Max(Max.X,Triangle[I].Uv.X); Max.Y=FMath::Max(Max.Y,Triangle[I].Uv.Y);
    }
    // Unusual wrapping is left on the material path, not expanded without bound.
    if (Max.X-Min.X > 8 || Max.Y-Min.Y > 8) { return; }
    // The two-tile triangular gable has one central post and two knee braces.
    // Describe it once rather than repeating square-panel borders at the post.
    const bool bGable = Surface == 0x080007E3 &&
        FMath::IsNearlyEqual(Max.X-Min.X,2.0,0.001) &&
        FMath::IsNearlyEqual(Max.Y-Min.Y,1.0,0.001);
    if (bGable)
    {
        Strips = {{{0,0.035},{2,0.035},0.035},
            {{1,0},{1,1},0.065},
            {{0,0},{1,1},0.035}, {{1,1},{2,0},0.035},
            {{0.5,0.5},{1,0},0.038}, {{1,0},{1.5,0.5},0.038}};
    }
    for (int32 TileY=FMath::FloorToInt(Min.Y); TileY<FMath::CeilToInt(Max.Y); ++TileY)
    for (int32 TileX=FMath::FloorToInt(Min.X);
         TileX<(bGable ? FMath::FloorToInt(Min.X)+1 : FMath::CeilToInt(Max.X)); ++TileX)
    for (const FStrip& Strip : Strips)
    {
        const FVector2D Origin=Strip.A+FVector2D(TileX,TileY);
        const FVector2D Along=(Strip.B-Strip.A).GetSafeNormal();
        const FVector2D Across(-Along.Y,Along.X);
        const double Length=(Strip.B-Strip.A).Size();
        // Three strips give the board a narrow physical bevel along both long edges.
        constexpr double Bevel = 0.008;
        // Braces sit behind rails and posts, producing a readable lapped joint
        // instead of coincident faces at every crossing.
        const bool bPost=FMath::Abs(Along.X)<0.01;
        const bool bRail=FMath::Abs(Along.Y)<0.01;
        const double FaceHeight=bPost ? 5.5 : (bRail ? 4.5 : 3.5);
        const FVector2D U=Triangle[1].Uv-Triangle[0].Uv,V=Triangle[2].Uv-Triangle[0].Uv;
        const double Det=U.X*V.Y-U.Y*V.X;
        if (FMath::Abs(Det)<1e-8) { continue; }
        const FVector PerU=((Triangle[1].Position-Triangle[0].Position)*V.Y-
            (Triangle[2].Position-Triangle[0].Position)*U.Y)/Det;
        const FVector PerV=((Triangle[2].Position-Triangle[0].Position)*U.X-
            (Triangle[1].Position-Triangle[0].Position)*V.X)/Det;
        const FVector Tangent=(PerU*Across.X+PerV*Across.Y).GetSafeNormal();
        const double Cuts[] = {-Strip.Width, -Strip.Width+Bevel, Strip.Width-Bevel, Strip.Width};
        for (int32 Band=0; Band<3; ++Band)
        {
        TArray<FPoint> Polygon={Triangle[0],Triangle[1],Triangle[2]};
        const auto Clip = [&Polygon,Origin](FVector2D Axis, double Bound)
        {
            TArray<FPoint> Output;
            for (int32 I=0; I<Polygon.Num(); ++I)
            {
                const FPoint& A=Polygon[I]; const FPoint& B=Polygon[(I+1)%Polygon.Num()];
                const double DA=FVector2D::DotProduct(A.Uv-Origin,Axis)-Bound;
                const double DB=FVector2D::DotProduct(B.Uv-Origin,Axis)-Bound;
                if (DA<=0) { Output.Add(A); }
                if ((DA<0 && DB>0) || (DA>0 && DB<0))
                {
                    const double T=DA/(DA-DB);
                    Output.Add({FMath::Lerp(A.Position,B.Position,T),FMath::Lerp(A.Uv,B.Uv,T)});
                }
            }
            Polygon=MoveTemp(Output);
        };
        Clip(Along,Length); Clip(-Along,0); Clip(Across,Cuts[Band+1]); Clip(-Across,-Cuts[Band]);
        if (Polygon.Num()<3) { continue; }
        const auto Height = [&](const FPoint& P)
        {
            const double Edge = Strip.Width-FMath::Abs(FVector2D::DotProduct(P.Uv-Origin,Across));
            return FaceHeight-1.0+FMath::Clamp(Edge/Bevel,0.0,1.0);
        };
        const auto Emit = [&](const FPoint& A,const FPoint& B,const FPoint& C,
                              double HA,double HB,double HC,FVector N, bool bTop=false)
        {
            const FVector Area=FVector::CrossProduct(B.Position+Normal*HB-A.Position-Normal*HA,
                C.Position+Normal*HC-A.Position-Normal*HA);
            // Clipping through a panel corner can repeat an endpoint. Do not
            // publish a zero-area face with an undefined shading basis.
            if (Area.SizeSquared()<1e-8) { return; }
            if (bTop)
            {
                N=Area.GetSafeNormal();
                if (FVector::DotProduct(N,Normal)<0) { N=-N; }
            }
            const FPoint Points[]={A,B,C}; const double Heights[]={HA,HB,HC};
            for (int32 I=0; I<3; ++I)
            {
                Indices.Add(Positions.Add(Points[I].Position+Normal*Heights[I]));
                Normals.Add(N);
                const FVector2D UV=Points[I].Uv-Origin;
                Uvs.Add({FVector2D::DotProduct(UV,Across)/(2*Strip.Width)+0.5,FVector2D::DotProduct(UV,Along)/Length});
                FVector FaceTangent=(Tangent-N*FVector::DotProduct(Tangent,N)).GetSafeNormal();
                if (FaceTangent.IsNearlyZero())
                { FaceTangent=FVector::CrossProduct(PerU*Along.X+PerV*Along.Y,N).GetSafeNormal(); }
                Tangents.Add(FProcMeshTangent(FaceTangent,true));
            }
        };
        for (int32 I=1; I+1<Polygon.Num(); ++I)
        { Emit(Polygon[0],Polygon[I],Polygon[I+1],Height(Polygon[0]),Height(Polygon[I]),Height(Polygon[I+1]),Normal,true); }
        for (int32 I=0; I<Polygon.Num(); ++I)
        {
            const FPoint& A=Polygon[I]; const FPoint& B=Polygon[(I+1)%Polygon.Num()];
            const FVector Side=FVector::CrossProduct(B.Position-A.Position,Normal).GetSafeNormal();
            Emit(A,B,B,0,0,Height(B),Side); Emit(A,B,A,0,Height(B),Height(A),Side);
        }
        }
    }
}
}
