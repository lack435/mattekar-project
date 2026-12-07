#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"

namespace AcHoltburgTrim
{
struct FEdge
{
    FVector A, B, Normal;
    bool bTouchesRoof=false;
    int32 Count=0;
    bool bCrease=false;
};
class FEdges
{
    TMap<FString,FEdge> Edges;
public:
    void Add(FVector A,FVector B,FVector Normal,bool bRoof=false)
    {
        const auto Key=[](FVector P) { return FString::Printf(TEXT("%d,%d,%d"),
            FMath::RoundToInt(P.X*10),FMath::RoundToInt(P.Y*10),FMath::RoundToInt(P.Z*10)); };
        FString KA=Key(A),KB=Key(B);
        if (KA>KB) { Swap(KA,KB); Swap(A,B); }
        FEdge& E=Edges.FindOrAdd(KA+TEXT("/")+KB);
        if (E.Count==0) { E.A=A; E.B=B; E.Normal=Normal; }
        else { E.bCrease |= FMath::Abs(FVector::DotProduct(E.Normal,Normal))<0.95; }
        E.bTouchesRoof |= bRoof;
        ++E.Count;
    }
    void Append(TArray<FVector>& Positions,TArray<int32>& Indices,TArray<FVector>& Normals,
        TArray<FVector2D>& Uvs,TArray<FProcMeshTangent>& Tangents) const
    {
        // Narrow fascia/edge boards with a bevel, centered on the actual mesh boundary.
        const FVector2D Profile[]={{-4,0},{4,0},{5,1},{5,3},{4,4},{-4,4},{-5,3},{-5,1}};
        for (const auto& Pair:Edges)
        {
            const FEdge& E=Pair.Value;
            if (E.bTouchesRoof || (E.Count!=1 && !E.bCrease) || (E.B-E.A).Size()<30) { continue; }
            const FVector Along=(E.B-E.A).GetSafeNormal();
            FVector LiftNormal=E.Normal;
            const FVector Across=FVector::CrossProduct(Along,LiftNormal).GetSafeNormal();
            if (Across.IsNearlyZero()) { continue; }
            for (int32 Face=0; Face<8; ++Face)
            {
                const FVector2D P=Profile[Face],Q=Profile[(Face+1)%8];
                const FVector OffsetP=Across*P.X+LiftNormal*P.Y,OffsetQ=Across*Q.X+LiftNormal*Q.Y;
                const FVector V[]={E.A+OffsetP,E.B+OffsetP,E.B+OffsetQ,E.A+OffsetQ};
                FVector N=FVector::CrossProduct(Along,OffsetQ-OffsetP).GetSafeNormal();
                if (FVector::DotProduct(N,Across*(P.X+Q.X)+LiftNormal*(P.Y+Q.Y-4))<0) { N=-N; }
                const int32 Order[]={0,1,2,0,2,3};
                const FVector2D UV[]={{0,0},{0,1},{1,1},{1,0}};
                for (int32 I:Order)
                {
                    Indices.Add(Positions.Add(V[I])); Normals.Add(N); Uvs.Add(UV[I]);
                    Tangents.Add(FProcMeshTangent(Across,true));
                }
            }
        }
    }
};
}
