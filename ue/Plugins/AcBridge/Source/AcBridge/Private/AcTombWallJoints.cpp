#include "AcTombWallJoints.h"
#include "AcRuntimeTexture.h"

#include "AcWorldStreamerTypes.h"
#include "Algo/BinarySearch.h"
#include "Algo/MinElement.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "Misc/Crc.h"

// See tomb_wall_borders.py. The cooked kit carries only silhouettes; the
// fitted meshes keep their normal GPU buffers and LODs.
static float BorderFloat(const uint8* Data)
{
	float Value = 0;
	FMemory::Memcpy(&Value, Data, sizeof(Value));
	return Value;
}

static FVector AxisVector(int32 Axis, double Sign)
{
	return Axis == 0 ? FVector(Sign, 0, 0) : FVector(0, Sign, 0);
}

void UAcTombWallJoints::Collect(TArray<FAcTombWallCut>& OutCuts, UStaticMeshComponent& Draw,
	const TArray<uint8>& Borders, const FAcEnvCell& Cell, uint32 CellId,
	const FTransform& LocalMount, const FTransform& CellFrame, bool bPassage)
{
	float CountParameter = 0.f;
	UMaterialInterface* Material = Draw.GetMaterial(0);
	if (LocalMount.GetScale3D().Z <= 0. || LocalMount.GetRotation().GetAxisZ().Z<.999 ||
		!Material || !Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("WallJointCount")), CountParameter)) { return; }
	const int32 InitialCount = OutCuts.Num();
	for (int32 Offset = 0; Offset + 12 <= Borders.Num();)
	{
		const uint8* Data = Borders.GetData() + Offset;
		uint32 Count = 0;
		FMemory::Memcpy(&Count, Data + 8, sizeof(Count));
		Offset += 12;
		if (Count < 2 || Count > uint32((Borders.Num() - Offset) / 36) || Data[0] > 1) { break; }
		const uint8* First = Borders.GetData() + Offset;
		Offset += int32(Count) * 36;
		const int32 Axis = Data[0];
		const double Plane = BorderFloat(Data + 4);
		const uint8* Middle = First + Count / 2 * 36;
		FVector LocalMark = AxisVector(Axis, Plane) + AxisVector(1-Axis, BorderFloat(Middle+4));
		LocalMark.Z = BorderFloat(Middle);
		FVector Mark = LocalMount.TransformPosition(LocalMark) * .01;
		FVector Across = LocalMount.TransformVector(AxisVector(Axis, 1)).GetSafeNormal();
		Mark.Y *= -1.;
		Across.Y *= -1.;
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (!Portal.bHasBounds || Portal.OtherCell == 0xffff || FMath::Abs(Across.Z) > .001) { continue; }
			const FVector Size = Portal.Max - Portal.Min;
			const FVector Normal = Portal.bHasPlane ? Portal.PlaneNormal :
				(Size.X < .02 ? FVector::ForwardVector : (Size.Y < .02 ? FVector::RightVector : FVector::ZeroVector));
			const double Distance = Portal.bHasPlane ? Portal.PlaneDistance : FVector::DotProduct(Normal, Portal.Min);
			if (FMath::Abs(FVector::DotProduct(Across, Normal)) < .998 ||
				FMath::Abs(FVector::DotProduct(Mark, Normal)-Distance) > .018 ||
				Mark.X < Portal.Min.X-.85 || Mark.X > Portal.Max.X+.85 ||
				Mark.Y < Portal.Min.Y-.85 || Mark.Y > Portal.Max.Y+.85 ||
				Mark.Z < Portal.Min.Z-.12 || Mark.Z > Portal.Max.Z+.12) { continue; }
			FAcTombWallCut& Cut = OutCuts.AddDefaulted_GetRef();
			Cut.Draw = &Draw;
			Cut.Finish = Material;
			Cut.Frame = LocalMount * CellFrame;
			Cut.Neighbor = (CellId & 0xffff0000) | Portal.OtherCell;
			Cut.Axis = Axis;
			Cut.Inside = int8(Data[1]);
			Cut.Front = int8(Data[2]);
			Cut.Kind = Data[3];
			Cut.Plane = Plane;
			Cut.bDoorway = Size.Size2D() < 9.9;
			Cut.bPassage = bPassage;
			Cut.Rows.Reserve(Count);
			for (uint32 Index = 0; Index < Count; ++Index)
			{
				const uint8* Row = First + Index * 36;
				FAcTombWallSample& Sample = Cut.Rows.AddDefaulted_GetRef();
				Sample.Position = AxisVector(Axis, Plane) + AxisVector(1-Axis, BorderFloat(Row+4));
				Sample.Position.Z = BorderFloat(Row);
				Sample.Uv = FVector2D(BorderFloat(Row+8), BorderFloat(Row+12));
				Sample.Back = BorderFloat(Row+16);
				Sample.Gradient = FVector2D(BorderFloat(Row+20),BorderFloat(Row+24));
				Sample.Tint = FLinearColor(Row[28]/255.f, Row[29]/255.f, Row[30]/255.f, Row[31]/255.f);
				Sample.Normal = FVector(int8(Row[32]), int8(Row[33]), int8(Row[34])).GetSafeNormal();
			}
			break;
		}
	}
	if (OutCuts.Num() > InitialCount)
	{
		// Native camera hulls have a small shrink about the cell origin.
		if (const USceneComponent* Shell = Draw.GetAttachParent())
		{
			Draw.SetWorldTransform(LocalMount * FTransform(Shell->GetComponentQuat(), Shell->GetComponentLocation()));
		}
	}
}

static bool AtHeight(const FAcTombWallCut& Cut, double WorldZ, FAcTombWallSample& Out)
{
	const double Z = (WorldZ - Cut.Frame.GetLocation().Z) / Cut.Frame.GetScale3D().Z;
	const int32 Next = Algo::LowerBoundBy(Cut.Rows, Z, [](const FAcTombWallSample& Row) { return Row.Position.Z; });
	if (Next == 0 || Next == Cut.Rows.Num()) { return false; }
	const FAcTombWallSample& A = Cut.Rows[Next-1];
	const FAcTombWallSample& B = Cut.Rows[Next];
	const double Span = B.Position.Z - A.Position.Z;
	if (Span <= 0. || Span > 3.1) { return false; }
	const double Weight = (Z-A.Position.Z)/Span;
	Out.Position = FMath::Lerp(A.Position, B.Position, Weight);
	Out.Normal = FMath::Lerp(A.Normal, B.Normal, Weight).GetSafeNormal();
	Out.Uv = FMath::Lerp(A.Uv, B.Uv, Weight);
	Out.Gradient = FMath::Lerp(A.Gradient,B.Gradient,Weight);
	Out.Tint = FMath::Lerp(A.Tint, B.Tint, float(Weight));
	return true;
}

static double WorldZ(const FAcTombWallCut& Cut, const FAcTombWallSample& Row)
{
	return Cut.Frame.TransformPosition(Row.Position).Z;
}

// A brick course can rise slightly on an independently fitted bay. Register
// distinctive mortar valleys before welding their profiles, keeping the map
// monotone and pinning both ends of the overlapping height interval.
static TArray<double> CourseBeds(const FAcTombWallCut& Cut, double Low, double High)
{
	TArray<double> Result;
	for (int32 Index=4; Index+4<Cut.Rows.Num(); ++Index)
	{
		const FAcTombWallSample& Row = Cut.Rows[Index];
		const double Height = WorldZ(Cut,Row);
		if (Height<Low+18 || Height>High-18 || (!Result.IsEmpty() && Height-Result.Last()<22)) { continue; }
		const int32 DepthAxis = 1-Cut.Axis;
		const double Depth = Row.Position[DepthAxis]*Cut.Front;
		bool bValley = true;
		for (int32 J=Index-3; J<=Index+3; ++J)
		{
			bValley &= Cut.Rows[J].Position[DepthAxis]*Cut.Front >= Depth;
		}
		const double Rise = FMath::Min(Cut.Rows[Index-4].Position[DepthAxis]*Cut.Front,
			Cut.Rows[Index+4].Position[DepthAxis]*Cut.Front)-Depth;
		if (bValley && Rise>4.) { Result.Add(Height); }
	}
	return Result;
}

static TArray<FVector2D> CoursePairs(const FAcTombWallCut& A, const FAcTombWallCut& B)
{
	const double Low = FMath::Max(WorldZ(A,A.Rows[0]),WorldZ(B,B.Rows[0]));
	const double High = FMath::Min(WorldZ(A,A.Rows.Last()),WorldZ(B,B.Rows.Last()));
	TArray<FVector2D> Pairs{FVector2D(Low,Low)};
	if (A.Kind == 0)
	{
		const TArray<double> Left = CourseBeds(A,Low,High);
		const TArray<double> Right = CourseBeds(B,Low,High);
		for (double Z : Left)
		{
			const double* Candidate = Algo::MinElementBy(Right,[Z](double H){return FMath::Abs(H-Z);});
			if (!Candidate || FMath::Abs(*Candidate-Z)>16. || *Candidate<=Pairs.Last().Y+8.) { continue; }
			const double OtherZ = *Candidate;
			const double* Reverse = Algo::MinElementBy(Left,[OtherZ](double H){return FMath::Abs(H-OtherZ);});
			if (Reverse && *Reverse==Z) { Pairs.Emplace(Z,OtherZ); }
		}
	}
	Pairs.Emplace(High,High);
	return Pairs;
}

static FVector WallTangent(const FAcTombWallCut& Cut)
{
	TArray<double> Slopes;
	for (const FAcTombWallSample& Row : Cut.Rows)
	{
		const double Facing = Row.Normal[1-Cut.Axis];
		if (FMath::Abs(Facing)>.4 && FMath::Abs(Row.Normal.Z)<.65)
		{
			Slopes.Add(-Row.Normal[Cut.Axis]/Facing);
		}
	}
	Slopes.Sort();
	double Slope = Slopes.IsEmpty() ? 0. : Slopes[Slopes.Num()/2];
	if (FMath::Abs(Slope)<.22) { Slope=0.; }
	else if (FMath::Abs(FMath::Abs(Slope)-1.)<.25) { Slope=FMath::Sign(Slope); }
	return Cut.Frame.TransformVector(AxisVector(Cut.Axis,Cut.Inside)+AxisVector(1-Cut.Axis,Cut.Inside*Slope)).GetSafeNormal2D();
}

static double MatchDistance(const FAcTombWallCut& A, const FAcTombWallCut& B)
{
	if (A.Kind != B.Kind || !A.Draw.IsValid() || !B.Draw.IsValid()) { return DBL_MAX; }
	const FVector InsideA = A.Frame.TransformVector(AxisVector(A.Axis,A.Inside)).GetSafeNormal();
	const FVector InsideB = B.Frame.TransformVector(AxisVector(B.Axis,B.Inside)).GetSafeNormal();
	const FVector FrontA = A.Frame.TransformVector(AxisVector(1-A.Axis,A.Front)).GetSafeNormal();
	const FVector FrontB = B.Frame.TransformVector(AxisVector(1-B.Axis,B.Front)).GetSafeNormal();
	if (FVector::DotProduct(InsideA,InsideB) > -.995 || FVector::DotProduct(FrontA,FrontB) < .995) { return DBL_MAX; }
	const double Low = FMath::Max(WorldZ(A,A.Rows[0]),WorldZ(B,B.Rows[0]));
	const double High = FMath::Min(WorldZ(A,A.Rows.Last()),WorldZ(B,B.Rows.Last()));
	if (High-Low < 4.) { return DBL_MAX; }
	double Sum = 0.;
	int32 Count = 0;
	for (int32 Index = 1; Index < 8; ++Index)
	{
		FAcTombWallSample Left, Right;
		const double Z = FMath::Lerp(Low,High,Index/8.);
		if (AtHeight(A,Z,Left) && AtHeight(B,Z,Right))
		{
			// Test the live placement too: coverage probes and the actual room
			// can coexist in one world with the same cell identity.
			const FVector Delta = A.Draw->GetComponentTransform().TransformPosition(Left.Position)
				- B.Draw->GetComponentTransform().TransformPosition(Right.Position);
			if (FMath::Abs(Delta.Z) > 2. || FMath::Abs(FVector::DotProduct(Delta,InsideA)) > 2.) { return DBL_MAX; }
			Sum += Delta.Size2D();
			++Count;
		}
	}
	return Count && Sum/Count < 70. ? Sum/Count : DBL_MAX;
}

// Five rows per end carry geometry, chart, tint, normal and UV gradient. The first
// two columns hold the local cut plane and the height range. Both the vertex
// and pixel shader sample the same physical socket.
static constexpr int32 WallTableWidth = 256;
static constexpr int32 WallDataStart = 2;
static constexpr int32 WallLayerCount = 5;

static bool AppendJoint(const FAcTombWallCut& A, const FAcTombWallCut& B, bool bDonor,
	TArray<FLinearColor>& Pixels)
{
	const double Low = A.Rows[0].Position.Z;
	const double High = A.Rows.Last().Position.Z;
	const int32 Start = Pixels.AddZeroed(WallTableWidth*WallLayerCount);
	FLinearColor* Geometry = Pixels.GetData()+Start;
	FLinearColor* Chart = Geometry+WallTableWidth;
	FLinearColor* Colour = Chart+WallTableWidth;
	FLinearColor* Shading = Colour+WallTableWidth;
	FLinearColor* Grain = Shading+WallTableWidth;
	Geometry[0] = FLinearColor(A.Axis,A.Plane,A.Inside,A.Kind);
	Geometry[1] = FLinearColor(Low,High,A.Front,0);
	const TArray<FVector2D> Pairs = CoursePairs(A,B);
	const FVector Direction = WallTangent(A);
	const FVector OtherDirection = WallTangent(B);
	const double Determinant = FVector::CrossProduct(Direction,OtherDirection).Z;
	bool bDifferent = false;
	for (int32 X = WallDataStart; X < WallTableWidth; ++X)
	{
		const double Z = FMath::Lerp(Low+.001,High-.001,(X-WallDataStart)/double(WallTableWidth-1-WallDataStart));
		const double Height = A.Frame.GetLocation().Z + Z*A.Frame.GetScale3D().Z;
		FAcTombWallSample Left, Right;
		const int32 Upper = Algo::LowerBoundBy(Pairs,Height,[](const FVector2D& Pair){return Pair.X;});
		if (Upper==0 || Upper==Pairs.Num()) { continue; }
		const FVector2D& From = Pairs[Upper-1];
		const FVector2D& To = Pairs[Upper];
		const double OtherHeight = FMath::Lerp(From.Y,To.Y,(Height-From.X)/(To.X-From.X));
		if (!AtHeight(A,Height,Left) || !AtHeight(B,OtherHeight,Right)) { continue; }
		const FVector Peer = A.Frame.InverseTransformPosition(B.Frame.TransformPosition(Right.Position));
		const FVector Front = AxisVector(1-A.Axis,A.Front);
		const double Step = FVector::DotProduct(Peer-Left.Position,Front);
		if (FMath::Abs(Step) > 70.) { continue; }
		// Seat the taller lip into the other face. A cut cannot grow farther
		// into the player's space. Both native mouths own the same joint plane.
		FVector Offset = Front * FMath::Min(0.,Step) + AxisVector(A.Axis,(Peer[A.Axis]-A.Plane)*.5);
		if (FMath::Abs(Determinant)>.25)
		{
			const FVector Delta = B.Frame.TransformPosition(Right.Position)-A.Frame.TransformPosition(Left.Position);
			const double Run = FVector::CrossProduct(Delta,OtherDirection).Z/Determinant;
			const double OtherRun = FVector::CrossProduct(Delta,Direction).Z/Determinant;
			if (FMath::Max(FMath::Abs(Run),FMath::Abs(OtherRun))<65.)
			{
				// Extend each board along its own line to the common miter.
				Offset = A.Frame.InverseTransformVector(Direction*Run);
			}
		}
		const FVector2D UV = bDonor ? Left.Uv : Right.Uv;
		const FVector2D Gradient = bDonor ? Left.Gradient*A.Inside :
			Right.Gradient*(-B.Inside*FMath::Abs(A.Frame.GetScale3D()[A.Axis]/B.Frame.GetScale3D()[B.Axis]));
		const FVector OtherNormal = A.Frame.InverseTransformVector(B.Frame.TransformVector(Right.Normal)).GetSafeNormal();
		const FVector Normal = (Left.Normal + OtherNormal).GetSafeNormal();
		const FLinearColor Tint = bDonor ? Left.Tint : Right.Tint;
		Geometry[X] = FLinearColor(Offset.X,Offset.Y,Left.Position[1-A.Axis],1);
		Chart[X] = FLinearColor(UV.X,UV.Y,(bDonor ? 0. : OtherHeight-Height)/A.Frame.GetScale3D().Z,0);
		Colour[X] = Tint;
		Shading[X] = FLinearColor(Normal.X,Normal.Y,Normal.Z,1);
		Grain[X] = FLinearColor(Gradient.X,Gradient.Y,0,0);
		bDifferent |= FMath::Abs(Step) > .45 || FMath::Abs(Peer[A.Axis]-A.Plane)>.03 ||
			FMath::Abs(OtherHeight-Height)>.05 || !Left.Tint.Equals(Right.Tint,.065f)
			|| !Left.Uv.Equals(Right.Uv,.055) || FVector::DotProduct(OtherNormal,Left.Normal)<.98;
	}
	if (!bDifferent) { Pixels.SetNum(Start,EAllowShrinking::No); }
	return bDifferent;
}

// At a doorway a cut may legitimately meet air. Close its own stone or board
// back to its measured rear edge. No vertex is introduced in the opening.
static UProceduralMeshComponent* DoorReturn(const FAcTombWallCut& Cut, const FAcTombWallCut* Peer)
{
	UStaticMeshComponent* Draw = Cut.Draw.Get();
	if (!Draw || !Cut.Finish.IsValid()) { return nullptr; }
	TArray<FVector> Points, Normals;
	TArray<int32> Faces;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Tints;
	int32 Last = INDEX_NONE;
	for (int32 I=0; I<Cut.Rows.Num(); ++I)
	{
		const FAcTombWallSample& Sample = Cut.Rows[I];
		FVector Back = Sample.Position;
		Back[1-Cut.Axis] = Sample.Back;
		if (Peer)
		{
			FAcTombWallSample Other;
			if (!AtHeight(*Peer,WorldZ(Cut,Sample),Other)) { Last=INDEX_NONE; continue; }
			Back = Cut.Frame.InverseTransformPosition(Peer->Frame.TransformPosition(Other.Position));
		}
		const double Thickness = (Sample.Position[1-Cut.Axis]-Back[1-Cut.Axis])*Cut.Front;
		if (FMath::Abs(Thickness)<.15 || FMath::Abs(Thickness)>85. || (!Peer && Thickness<0.)) { Last=INDEX_NONE; continue; }
		const FVector Normal = AxisVector(Cut.Axis,-Cut.Inside*FMath::Sign(Thickness));
		const FVector Bias = Normal*.12;
		const int32 Front = Points.Add(Sample.Position+Bias);
		Points.Add(Back+Bias);
		Normals.Add(Normal); Normals.Add(Normal);
		UVs.Emplace(Sample.Position[1-Cut.Axis]*.01,Sample.Position.Z*.01);
		UVs.Emplace(Back[1-Cut.Axis]*.01,Back.Z*.01);
		Tints.Add(Sample.Tint); Tints.Add(Sample.Tint);
		if (Last!=INDEX_NONE && Sample.Position.Z-Points[Last].Z < 3.1)
		{
			const FVector Cross = FVector::CrossProduct(Points[Last+1]-Points[Last], Points[Front]-Points[Last]);
			if (FVector::DotProduct(Cross,Normal)<0.)
			{
				Faces.Append({Last,Last+1,Front, Front,Last+1,Front+1});
			}
			else { Faces.Append({Last,Front,Last+1, Front,Front+1,Last+1}); }
		}
		Last=Front;
	}
	if (Faces.IsEmpty()) { return nullptr; }
	UProceduralMeshComponent* Cap = NewObject<UProceduralMeshComponent>(Draw->GetOwner());
	Cap->SetupAttachment(Draw);
	Cap->SetVisibility(Draw->IsVisible());
	Cap->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
	Cap->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Cap->SetCanEverAffectNavigation(false);
	Cap->SetVisibleInRayTracing(false);
	Cap->LightingChannels = Draw->LightingChannels;
	Cap->ComponentTags.Add(TEXT("MattekarTombWallReturn"));
	Cap->CreateMeshSection_LinearColor(0,Points,Faces,Normals,UVs,Tints,{},false,false);
	Cap->SetMaterial(0,Cut.Finish.Get());
	if (Cut.Kind==3)
	{
		if (UMaterialInstanceDynamic* Wood = Cap->CreateAndSetMaterialInstanceDynamic(0))
		{
			Wood->SetScalarParameterValue(TEXT("WallEndGrain"),1.f);
		}
	}
	Cap->RegisterComponent();
	return Cap;
}

void UAcTombWallJoints::Fit(UAcTombWallMount& Mount)
{
	TSet<int32> Doorways;
	TMap<UStaticMeshComponent*,TArray<FLinearColor>> Maps;
	for (int32 Index=0; Index<Mount.Cuts.Num(); ++Index)
	{
		const FAcTombWallCut& Cut = Mount.Cuts[Index];
		UStaticMeshComponent* Draw = Cut.Draw.Get();
		if (!Draw) { continue; }
		const FAcTombWallCut* Best = nullptr;
		double Distance = DBL_MAX;
		for (auto It = Cells.CreateConstKeyIterator(Cut.Neighbor); It; ++It)
		{
			const UAcTombWallMount* Other = It.Value().Get();
			if (!Other) { continue; }
			for (const FAcTombWallCut& Peer : Other->Cuts)
			{
				if (Peer.Neighbor != Mount.Cell) { continue; }
				const double Error = MatchDistance(Cut,Peer);
				if (Error < Distance) { Distance=Error; Best=&Peer; }
			}
		}
		if (Best)
		{
			const FAcTombWallCut* Reverse = nullptr;
			double ReverseDistance = DBL_MAX;
			for (const FAcTombWallCut& Candidate : Mount.Cuts)
			{
				if (Candidate.Neighbor != Cut.Neighbor) { continue; }
				const double Error = MatchDistance(*Best,Candidate);
				if (Error < ReverseDistance) { ReverseDistance=Error; Reverse=&Candidate; }
			}
			if (Reverse != &Cut) { continue; }
		}
		const bool bShoulder = Best && (((Cut.bDoorway || Best->bDoorway) && Cut.bPassage!=Best->bPassage) ||
			(Cut.Kind==3 && Distance>1.5 && FMath::Abs(FVector::DotProduct(WallTangent(Cut),WallTangent(*Best)))>.97));
		if (Best && !bShoulder) { AppendJoint(Cut,*Best, Mount.Cell < Cut.Neighbor, Maps.FindOrAdd(Draw)); }
		else if ((!Best && Cut.bDoorway) || (bShoulder && Mount.Cell<Cut.Neighbor))
		{
			Doorways.Add(Index);
			UStaticMeshComponent* Peer = Best ? Best->Draw.Get() : nullptr;
			FAcTombJointReturn* Previous = Mount.Returns.Find(Index);
			if (!Previous || Previous->Peer.Get()!=Peer)
			{
				if (Previous && Previous->Cap.IsValid()) { Previous->Cap->DestroyComponent(); }
				Mount.Returns.Add(Index,{Peer,DoorReturn(Cut,Best)});
			}
		}
	}
	for (auto It=Mount.Returns.CreateIterator(); It; ++It)
	{
		if (!Doorways.Contains(It.Key()))
		{
			if (USceneComponent* Previous = It.Value().Cap.Get()) { Previous->DestroyComponent(); }
			It.RemoveCurrent();
		}
	}
	for (auto& Pair : Mount.Finishes)
	{
		const TArray<FLinearColor>* Data = Maps.Find(Pair.Key.Get());
		if ((!Data || Data->IsEmpty()) && Pair.Value.Layers)
		{
			if (UMaterialInstanceDynamic* Material = Pair.Value.Material.Get())
			{
				Material->SetScalarParameterValue(TEXT("WallJointCount"),0.f);
				Material->SetTextureParameterValue(TEXT("WallJointData"),nullptr);
			}
			Pair.Value.Layers = 0;
			if (UStaticMeshComponent* Draw = Pair.Key.Get())
			{
				Draw->ComponentTags.Remove(TEXT("MattekarTombWallJoint"));
				Draw->MarkRenderStateDirty();
			}
		}
	}
	for (auto& Pair : Maps)
	{
		if (Pair.Value.IsEmpty()) { continue; }
		const int32 Height = Pair.Value.Num()/WallTableWidth;
		FAcTombJointFinish& Saved = Mount.Finishes.FindOrAdd(Pair.Key);
		const uint32 Checksum = FCrc::MemCrc32(Pair.Value.GetData(),Pair.Value.Num()*sizeof(FLinearColor));
		if (Saved.Material.IsValid() && Saved.Checksum==Checksum && Saved.Layers==Height) { continue; }
		UTexture2D* Table = UTexture2D::CreateTransient(WallTableWidth,Height,PF_A32B32G32R32F,NAME_None,
			TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Pair.Value.GetData()),int64(Pair.Value.Num())*sizeof(FLinearColor)));
		if (!Table) { continue; }
		Table->SRGB = false;
		Table->Filter = TF_Nearest;
		Table->NeverStream = true;
		FAcRuntimeTexture::FreeMipsOnUpload(*Table->GetPlatformData());
		Table->UpdateResource();
		UMaterialInstanceDynamic* Material = Saved.Material.Get();
		if (!Material) { Material = Pair.Key->CreateAndSetMaterialInstanceDynamic(0); Saved.Material=Material; }
		if (Material)
		{
			Material->SetTextureParameterValue(TEXT("WallJointData"),Table);
			Material->SetScalarParameterValue(TEXT("WallJointCount"),Height/WallLayerCount);
			Saved.Checksum = Checksum;
			Saved.Layers = Height;
			Pair.Key->ComponentTags.AddUnique(TEXT("MattekarTombWallJoint"));
			Pair.Key->MarkRenderStateDirty();
		}
	}
}

void UAcTombWallJoints::RefitNeighbors(const UAcTombWallMount& Mount)
{
	TSet<uint32> Neighbors;
	for (const FAcTombWallCut& Cut : Mount.Cuts) { Neighbors.Add(Cut.Neighbor); }
	for (uint32 Cell : Neighbors)
	{
		for (auto It=Cells.CreateConstKeyIterator(Cell); It; ++It)
		{
			if (UAcTombWallMount* Other = It.Value().Get()) { Fit(*Other); }
		}
	}
}

void UAcTombWallJoints::Mount(UStaticMeshComponent& Shell, uint32 Cell, TArray<FAcTombWallCut>&& Cuts)
{
	UAcTombWallMount* Entry = NewObject<UAcTombWallMount>(Shell.GetOwner());
	Entry->Cell = Cell;
	Entry->Cuts = MoveTemp(Cuts);
	Entry->RegisterComponent();
	Cells.Add(Cell,Entry);
	Fit(*Entry);
	RefitNeighbors(*Entry);
}

void UAcTombWallJoints::Unmount(UAcTombWallMount& Mount)
{
	Cells.RemoveSingle(Mount.Cell,&Mount);
	if (!GetWorld()->bIsTearingDown) { RefitNeighbors(Mount); }
}

void UAcTombWallMount::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (UWorld* World = GetWorld())
	{
		if (UAcTombWallJoints* Joints = World->GetSubsystem<UAcTombWallJoints>()) { Joints->Unmount(*this); }
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTombWallSocketTest, "Mattekar.Dungeons.Tomb.WallSockets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTombWallSocketTest::RunTest(const FString& Parameters)
{
	FAcTombWallCut Left, Right;
	Right.Inside = -1;
	for (int32 Z=0; Z<=90; Z+=3)
	{
		FAcTombWallSample Row;
		Row.Position = FVector(0,12,Z);
		Row.Normal = FVector::RightVector;
		Row.Uv = FVector2D(10,Z*.01);
		Row.Gradient = FVector2D(.01,0);
		Row.Tint = FLinearColor(.6f,.4f,0.f,1.f);
		Left.Rows.Add(Row);
		Right.Rows.Add(Row);
	}
	TArray<FLinearColor> A,B;
	TestFalse(TEXT("An already bonded cut keeps its original finish"),AppendJoint(Left,Right,true,A));
	for (FAcTombWallSample& Row : Right.Rows) { Row.Position.Y += 10; Row.Uv.X=0; }
	if (!TestTrue(TEXT("Mismatched straight cuts bind"),AppendJoint(Left,Right,true,A) && AppendJoint(Right,Left,false,B))) { return false; }
	constexpr int32 Middle = WallTableWidth/2;
	TestTrue(TEXT("Both cut lips seat on the recessed face"),FMath::IsNearlyEqual(12.f+A[Middle].G,22.f+B[Middle].G));
	TestEqual(TEXT("Both cuts sample the same actual chart"),A[WallTableWidth+Middle].R,B[WallTableWidth+Middle].R);
	TestEqual(TEXT("Chart continues across the cut at the authored scale"),
		A[4*WallTableWidth+Middle].R,-B[4*WallTableWidth+Middle].R);
	Left.Kind=3; Right.Kind=3;
	for (FAcTombWallSample& Row : Right.Rows) { Row.Normal=FVector(1,1,0).GetSafeNormal(); }
	A.Reset(); B.Reset();
	AppendJoint(Left,Right,true,A); AppendJoint(Right,Left,false,B);
	TestTrue(TEXT("Angled timber meets on a single miter"),
		FMath::IsNearlyEqual(A[Middle].R,B[Middle].R) && FMath::IsNearlyEqual(12.f+A[Middle].G,22.f+B[Middle].G));
	TestTrue(TEXT("Neither board bends away from its own tangent"),
		FMath::IsNearlyZero(A[Middle].G) && FMath::IsNearlyZero(B[Middle].R+B[Middle].G));
	Right.Rows.RemoveAt(10,4);
	FAcTombWallSample Gap;
	TestFalse(TEXT("A missing course cannot be interpolated across a doorway"),AtHeight(Right,35,Gap));
	return true;
}
#endif
