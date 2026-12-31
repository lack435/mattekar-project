#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"

namespace AcHoltburgTrim
{
struct FEdge
{
    FVector A, B, Normal, Inward=FVector::ZeroVector;
    bool bTouchesRoof=false;
    int32 Count=0;
    bool bCrease=false;
    bool bHasInward=false;
};
class FEdges
{
    TMap<FString,FEdge> Edges;
    static FString PointKey(FVector P)
    {
        return FString::Printf(TEXT("%d,%d,%d"),
            FMath::RoundToInt(P.X*10),FMath::RoundToInt(P.Y*10),FMath::RoundToInt(P.Z*10));
    }
public:
    void Add(FVector A,FVector B,FVector Normal,bool bRoof=false,const FVector* FaceCenter=nullptr)
    {
        FString KA=PointKey(A),KB=PointKey(B);
        if (KA>KB) { Swap(KA,KB); Swap(A,B); }
        FEdge& E=Edges.FindOrAdd(KA+TEXT("/")+KB);
        if (E.Count==0)
        {
            E.A=A; E.B=B; E.Normal=Normal;
            if (FaceCenter)
            {
                const FVector Along=(B-A).GetSafeNormal();
                FVector In=*FaceCenter-(A+B)*0.5;
                In-=Along*FVector::DotProduct(In,Along);
                In-=Normal*FVector::DotProduct(In,Normal);
                if (!In.IsNearlyZero()) { E.Inward=In.GetSafeNormal(); E.bHasInward=true; }
            }
        }
        else { E.bCrease |= FMath::Abs(FVector::DotProduct(E.Normal,Normal))<0.95; }
        E.bTouchesRoof |= bRoof;
        ++E.Count;
    }
    void Append(TArray<FVector>& Positions,TArray<int32>& Indices,TArray<FVector>& Normals,
        TArray<FVector2D>& Uvs,TArray<FProcMeshTangent>& Tangents,TArray<FColor>* Colors=nullptr) const
    {
        // Narrow fascia/edge boards with a bevel, centered on the actual mesh boundary.
        const FVector2D BaseProfile[]={{-4,0},{4,0},{5,1},{5,3},{4,4},{-4,4},{-5,3},{-5,1}};
        constexpr int32 ProfileCount=UE_ARRAY_COUNT(BaseProfile);
        double HalfWidth=0.0,FrontDepth=0.0;
        for (const FVector2D& Pt:BaseProfile)
        {
            HalfWidth=FMath::Max(HalfWidth,FMath::Abs(Pt.X));
            FrontDepth=FMath::Max(FrontDepth,Pt.Y);
        }
        double FrontHalfWidth=0.0,OuterShoulderY=FrontDepth;
        for (const FVector2D& Pt:BaseProfile)
        {
            if (FMath::IsNearlyEqual(Pt.Y,FrontDepth,1e-4))
            {
                FrontHalfWidth=FMath::Max(FrontHalfWidth,FMath::Abs(Pt.X));
            }
            if (FMath::IsNearlyEqual(FMath::Abs(Pt.X),HalfWidth,1e-4))
            {
                OuterShoulderY=FMath::Min(OuterShoulderY,Pt.Y);
            }
        }
        const double Bevel=FMath::Max(0.0,HalfWidth-FrontHalfWidth);
        FVector2D ProudProfile[ProfileCount];
        for (int32 K=0; K<ProfileCount; ++K)
        {
            ProudProfile[K]=BaseProfile[K];
            if (ProudProfile[K].Y>OuterShoulderY+1e-4) { ProudProfile[K].Y+=Bevel; }
        }
        struct FActiveEdge
        {
            const FEdge* Edge;
            FVector Along,Across;
            FString KeyA,KeyB;
            bool bOpenWall=false,bHoriz=false,bVert=false;
        };
        TArray<FActiveEdge> Active;
        TMap<FString,TArray<int32>> ByVertex;
        Active.Reserve(Edges.Num());
        for (const auto& Pair:Edges)
        {
            const FEdge& E=Pair.Value;
            if (E.bTouchesRoof || (E.Count!=1 && !E.bCrease) || (E.B-E.A).Size()<30) { continue; }
            const FVector Along=(E.B-E.A).GetSafeNormal();
            const FVector Across=FVector::CrossProduct(Along,E.Normal).GetSafeNormal();
            if (Across.IsNearlyZero()) { continue; }
            FActiveEdge Item;
            Item.Edge=&E; Item.Along=Along; Item.Across=Across;
            Item.KeyA=PointKey(E.A); Item.KeyB=PointKey(E.B);
            Item.bOpenWall=E.Count==1 && !E.bCrease && E.bHasInward && FMath::Abs(E.Normal.Z)<0.05;
            Item.bHoriz=FMath::Abs(Along.Z)<0.05;
            Item.bVert=FMath::Abs(Along.Z)>0.95;
            const int32 Idx=Active.Add(MoveTemp(Item));
            ByVertex.FindOrAdd(Active[Idx].KeyA).Add(Idx);
            ByVertex.FindOrAdd(Active[Idx].KeyB).Add(Idx);
        }
        const auto IsOpeningCorner=[&](int32 CurIdx,bool bEndB) -> bool
        {
            const FActiveEdge& Cur=Active[CurIdx];
            if (!Cur.bOpenWall || (!Cur.bHoriz && !Cur.bVert)) { return false; }
            const FString& EndKey=bEndB ? Cur.KeyB : Cur.KeyA;
            const TArray<int32>* Incident=ByVertex.Find(EndKey);
            if (!Incident || Incident->Num()<2) { return false; }
            // Boards continuing through this vertex are not an opening L-corner.
            for (int32 OtherIdx:*Incident)
            {
                if (OtherIdx!=CurIdx && FMath::Abs(FVector::DotProduct(Cur.Along,Active[OtherIdx].Along))>0.95)
                {
                    return false;
                }
            }
            const FVector CurDir=bEndB ? -Cur.Along : Cur.Along;
            for (int32 MateIdx:*Incident)
            {
                if (MateIdx==CurIdx) { continue; }
                const FActiveEdge& Mate=Active[MateIdx];
                if (!Mate.bOpenWall || FVector::DotProduct(Cur.Edge->Normal,Mate.Edge->Normal)<=0.95) { continue; }
                if (!((Cur.bHoriz && Mate.bVert) || (Cur.bVert && Mate.bHoriz))) { continue; }
                const FVector MateDir=(Mate.KeyB==EndKey) ? -Mate.Along : Mate.Along;
                // Only concave corners enclosing an opening (plaster sits outside both edges).
                if (FVector::DotProduct(Cur.Edge->Inward,MateDir)>=-0.5 ||
                    FVector::DotProduct(Mate.Edge->Inward,CurDir)>=-0.5) { continue; }
                bool bMateContinues=false;
                for (int32 ThirdIdx:*Incident)
                {
                    if (ThirdIdx!=MateIdx && FMath::Abs(FVector::DotProduct(Mate.Along,Active[ThirdIdx].Along))>0.95)
                    {
                        bMateContinues=true; break;
                    }
                }
                if (!bMateContinues) { return true; }
            }
            return false;
        };
        const auto EmitVertex=[&](const FVector& Pos,const FVector& N,const FVector2D& Uv,
            const FVector& Tan,const FColor& Col)
        {
            Indices.Add(Positions.Add(Pos)); Normals.Add(N); Uvs.Add(Uv);
            Tangents.Add(FProcMeshTangent(Tan,true));
            if (Colors) { Colors->Add(Col); }
        };
        const auto EmitCap=[&](const FVector& EndPos,const FVector& CapN,const FVector& Across,
            const FVector& LiftNormal,const FVector2D* Pts,int32 Count,int32 BoardRow)
        {
            const FColor CapColor(255,255,255,128);
            for (int32 K=1; K+1<Count; ++K)
            {
                const FVector2D P0=Pts[0],P1=Pts[K],P2=Pts[K+1];
                FVector V0=EndPos+Across*P0.X+LiftNormal*P0.Y;
                FVector V1=EndPos+Across*P1.X+LiftNormal*P1.Y;
                FVector V2=EndPos+Across*P2.X+LiftNormal*P2.Y;
                FVector2D U0(BoardRow+0.5+P0.X/16.0,P0.Y/16.0);
                FVector2D U1(BoardRow+0.5+P1.X/16.0,P1.Y/16.0);
                FVector2D U2(BoardRow+0.5+P2.X/16.0,P2.Y/16.0);
                if (FVector::DotProduct(FVector::CrossProduct(V1-V0,V2-V0),CapN)<0)
                {
                    Swap(V1,V2); Swap(U1,U2);
                }
                EmitVertex(V0,CapN,U0,Across,CapColor);
                EmitVertex(V1,CapN,U1,Across,CapColor);
                EmitVertex(V2,CapN,U2,Across,CapColor);
            }
        };
        for (int32 CurIdx=0; CurIdx<Active.Num(); ++CurIdx)
        {
            const FActiveEdge& Cur=Active[CurIdx];
            const FEdge& E=*Cur.Edge;
            const FVector Along=Cur.Along,LiftNormal=E.Normal,Across=Cur.Across;
            const bool bCornerA=IsOpeningCorner(CurIdx,false);
            const bool bCornerB=IsOpeningCorner(CurIdx,true);
            FVector StartPos=E.A,EndPos=E.B;
            const bool bProudHoriz=Cur.bHoriz && (bCornerA || bCornerB);
            const bool bButtedVert=Cur.bVert && (bCornerA || bCornerB);
            if (bProudHoriz)
            {
                if (bCornerA) { StartPos-=Along*HalfWidth; }
                if (bCornerB) { EndPos+=Along*HalfWidth; }
            }
            else if (bButtedVert)
            {
                if (bCornerA) { StartPos+=Along*HalfWidth; }
                if (bCornerB) { EndPos-=Along*HalfWidth; }
                if (FVector::DotProduct(EndPos-StartPos,Along)<=1e-3) { continue; }
            }
            const FVector2D* Profile=bProudHoriz ? ProudProfile : BaseProfile;
            const double ProfileMaxY=bProudHoriz ? (FrontDepth+Bevel) : FrontDepth;
            // Continuous physical-cm perimeter coordinate centered on the front face (indices 4..5).
            double SignedS[ProfileCount];
            SignedS[4]=FrontHalfWidth; SignedS[5]=-FrontHalfWidth;
            SignedS[3]=SignedS[4]+(Profile[3]-Profile[4]).Size();
            SignedS[2]=SignedS[3]+(Profile[2]-Profile[3]).Size();
            SignedS[1]=SignedS[2]+(Profile[1]-Profile[2]).Size();
            SignedS[6]=SignedS[5]-(Profile[6]-Profile[5]).Size();
            SignedS[7]=SignedS[6]-(Profile[7]-Profile[6]).Size();
            SignedS[0]=SignedS[7]-(Profile[0]-Profile[7]).Size();
            const FVector Mid=(E.A+E.B)*0.5;
            const int32 BoardRow=FMath::Abs(FMath::RoundToInt(Mid.X/17.0)*73+
                FMath::RoundToInt(Mid.Y/17.0)*151+FMath::RoundToInt(Mid.Z/17.0)*283)%251;
            // Keep boards shorter than one 280 cm plank inside (0.03, 0.97) so V never wraps mid-board.
            const double SpanV=(EndPos-StartPos).Size()/280.0;
            const double MaxStartV=FMath::Max(0.0,0.94-SpanV);
            const double AlongA=0.03+(static_cast<double>((BoardRow*37)%100)/100.0)*MaxStartV;
            const double AlongB=AlongA+SpanV;
            const FColor SideColor(255,255,255,0);
            for (int32 Face=0; Face<ProfileCount; ++Face)
            {
                const int32 Next=(Face+1)%ProfileCount;
                const FVector2D P=Profile[Face],Q=Profile[Next];
                const FVector OffsetP=Across*P.X+LiftNormal*P.Y,OffsetQ=Across*Q.X+LiftNormal*Q.Y;
                const FVector V[]={StartPos+OffsetP,EndPos+OffsetP,EndPos+OffsetQ,StartPos+OffsetQ};
                FVector N=FVector::CrossProduct(Along,OffsetQ-OffsetP).GetSafeNormal();
                const bool bFlipped=FVector::DotProduct(N,Across*(P.X+Q.X)+LiftNormal*(P.Y+Q.Y-ProfileMaxY))<0;
                if (bFlipped) { N=-N; }
                const double Ua=BoardRow+0.5+FMath::Clamp((Face==0 ? -FrontHalfWidth : SignedS[Face])/24.0,-0.36,0.36);
                const double Ub=BoardRow+0.5+FMath::Clamp((Face==0 ? FrontHalfWidth : SignedS[Next])/24.0,-0.36,0.36);
                const FVector2D UV[]={{Ua,AlongA},{Ua,AlongB},{Ub,AlongB},{Ub,AlongA}};
                const int32 OrderFwd[]={0,1,2,0,2,3};
                const int32 OrderRev[]={0,2,1,0,3,2};
                const int32* Order=bFlipped ? OrderRev : OrderFwd;
                for (int32 K=0; K<6; ++K)
                {
                    const int32 I=Order[K];
                    EmitVertex(V[I],N,UV[I],Across,SideColor);
                }
            }
            if (bProudHoriz)
            {
                if (bCornerA) { EmitCap(StartPos,-Along,Across,LiftNormal,Profile,ProfileCount,BoardRow); }
                if (bCornerB) { EmitCap(EndPos,Along,Across,LiftNormal,Profile,ProfileCount,BoardRow); }
            }
            else if (bButtedVert)
            {
                // Seal only the back bevel undercut (Y <= OuterShoulderY) tucked behind the lintel/sill shoulder.
                const FVector2D BackCap[]={BaseProfile[0],BaseProfile[1],BaseProfile[2],BaseProfile[7]};
                if (bCornerA) { EmitCap(StartPos,-Along,Across,LiftNormal,BackCap,4,BoardRow); }
                if (bCornerB) { EmitCap(EndPos,Along,Across,LiftNormal,BackCap,4,BoardRow); }
            }
        }
    }
};
}
