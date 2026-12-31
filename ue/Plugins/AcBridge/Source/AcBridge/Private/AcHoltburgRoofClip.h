#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"

namespace AcHoltburgRoofClip
{
struct FRoof { FVector A,B,C,Normal; };
struct FVertex { FVector P,N; FVector2D U; FProcMeshTangent T; FColor C; };
inline void ClipWallFraming(TArray<FVector>& Positions,TArray<int32>& Indices,TArray<FVector>& Normals,
    TArray<FVector2D>& Uvs,TArray<FProcMeshTangent>& Tangents,const TArray<FRoof>& Roofs,
    TArray<FColor>* Colors=nullptr)
{
    const bool bHasColors=Colors && Colors->Num()==Positions.Num();
    TArray<FVertex> Result;
    for (int32 I=0; I<Indices.Num(); I+=3)
    {
        TArray<TArray<FVertex>> Pieces;
        TArray<FVertex> Original;
        for (int32 J=0; J<3; ++J)
        {
            const int32 K=Indices[I+J];
            Original.Add({Positions[K],Normals[K],Uvs[K],Tangents[K],bHasColors ? (*Colors)[K] : FColor::White});
        }
        Pieces.Add(MoveTemp(Original));
        for (const FRoof& Roof:Roofs)
        {
            // Remove only framing inside the roof triangle's footprint and at/above
            // its underside. Framing on the exposed plaster face stays intact.
            const FVector Corners[]={Roof.A,Roof.B,Roof.C};
            FVector PlanePoints[4],PlaneNormals[4];
            for (int32 J=0; J<3; ++J)
            {
                FVector N=FVector::CrossProduct(Corners[(J+1)%3]-Corners[J],Roof.Normal).GetSafeNormal();
                if (FVector::DotProduct(N,Corners[(J+2)%3]-Corners[J])>0) { N=-N; }
                PlaneNormals[J]=N; PlanePoints[J]=Corners[J]+N*.2;
            }
            PlaneNormals[3]=-Roof.Normal; PlanePoints[3]=Roof.A-Roof.Normal*.35;
            TArray<TArray<FVertex>> Kept;
            for (const TArray<FVertex>& Piece:Pieces)
            {
                // Fast reject prevents splitting framing unrelated to this roof face.
                bool bOutside=false;
                for (int32 J=0; J<4; ++J)
                {
                    bool bAllOutside=true;
                    for (const FVertex& V:Piece)
                    { bAllOutside &= FVector::DotProduct(V.P-PlanePoints[J],PlaneNormals[J])>0; }
                    if (bAllOutside) { bOutside=true; break; }
                }
                if (bOutside) { Kept.Add(Piece); continue; }
                TArray<FVertex> Inside=Piece;
                for (int32 J=0; J<4 && Inside.Num()>=3; ++J)
                {
                    TArray<FVertex> Next,Outside;
                    for (int32 K=0; K<Inside.Num(); ++K)
                    {
                        const FVertex& A=Inside[K];
                        const FVertex& B=Inside[(K+1)%Inside.Num()];
                        const double DA=FVector::DotProduct(A.P-PlanePoints[J],PlaneNormals[J]);
                        const double DB=FVector::DotProduct(B.P-PlanePoints[J],PlaneNormals[J]);
                        if (DA<=0) { Next.Add(A); } else { Outside.Add(A); }
                        if ((DA<0 && DB>0) || (DA>0 && DB<0))
                        {
                            const double T=DA/(DA-DB);
                            const FColor InterpC = (A.C==B.C) ? A.C : FColor(
                                FMath::Clamp(FMath::RoundToInt(FMath::Lerp(float(A.C.R),float(B.C.R),float(T))),0,255),
                                FMath::Clamp(FMath::RoundToInt(FMath::Lerp(float(A.C.G),float(B.C.G),float(T))),0,255),
                                FMath::Clamp(FMath::RoundToInt(FMath::Lerp(float(A.C.B),float(B.C.B),float(T))),0,255),
                                FMath::Clamp(FMath::RoundToInt(FMath::Lerp(float(A.C.A),float(B.C.A),float(T))),0,255));
                            const FVertex V={FMath::Lerp(A.P,B.P,T),FMath::Lerp(A.N,B.N,T).GetSafeNormal(),
                                FMath::Lerp(A.U,B.U,T),FProcMeshTangent(
                                    FMath::Lerp(A.T.TangentX,B.T.TangentX,T).GetSafeNormal(),A.T.bFlipTangentY),InterpC};
                            Next.Add(V); Outside.Add(V);
                        }
                    }
                    if (Outside.Num()>=3) { Kept.Add(MoveTemp(Outside)); }
                    Inside=MoveTemp(Next);
                }
            }
            Pieces=MoveTemp(Kept);
            if (Pieces.IsEmpty()) { break; }
        }
        for (const TArray<FVertex>& Piece:Pieces)
        {
            for (int32 J=1; J+1<Piece.Num(); ++J)
            {
                if (FVector::CrossProduct(Piece[J].P-Piece[0].P,Piece[J+1].P-Piece[0].P).SizeSquared()<1e-8) { continue; }
                Result.Add(Piece[0]); Result.Add(Piece[J]); Result.Add(Piece[J+1]);
            }
        }
    }
    Positions.Reset(); Indices.Reset(); Normals.Reset(); Uvs.Reset(); Tangents.Reset();
    if (bHasColors) { Colors->Reset(); }
    for (const FVertex& V:Result)
    {
        Indices.Add(Positions.Add(V.P)); Normals.Add(V.N); Uvs.Add(V.U); Tangents.Add(V.T);
        if (bHasColors) { Colors->Add(V.C); }
    }
}
}
