#include "AcDungeonFrame.h"

#include "AcAuthoredPropPolicy.h"
#include "AcBridgeLog.h"
#include "AcDarkChamber.h"
#include "AcDrudgeCitadel.h"
#include "AcDungeonAmbientChannels.h"
#include "AcDungeonFeatures.h"
#include "AcEnvCellPatch.h"
#include "AcHoltburgDetailMesh.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcMineElbow.h"
#include "AcMinePassageFrame.h"
#include "AcMineShaft.h"
#include "AcRetiredMarkers.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "Math/RandomStream.h"
#include "MeshDescription.h"
#include "ProceduralMeshComponent.h"
#include "Util/AcMeshCollision.h"

// The straight descent runs along cell Y, even when rotated in the world.
// Use the actual plane for course heights, timber seats and material blending.
static const FAcEnvCellPatch* PassageSlope(const FAcEnvCell& Cell)
{
	return Cell.Patches.FindByPredicate([](const FAcEnvCellPatch& Patch)
	{
		return Patch.Normal.Z > .8 && Patch.Normal.Z < .999 && FMath::Abs(Patch.Normal.X) < .001;
	});
}

bool FAcDungeonFrameBay::Matches(const FAcEnvCell& Cell) const
{
	if (Shape != Cell.ShapeKey) { return false; }
	const FAcEnvCellPatch* Slope = IsPassage() ? PassageSlope(Cell) : nullptr;
	bool bWall = false;
	bool bDeck = false;
	bool bUpperWall = false;
	bool bRoof = false;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot)) { return false; }
		const uint32 Surface = Cell.Surfaces[Patch.Slot];
		if (bSplayed)
		{
			// The shoulders of the vault tip nearly as far as the grade.
			// Identify the two wall courses by their drawn bindings first.
			const double Up = Patch.Normal.Z;
			if (Surface == Wall && Up >= -.001 && Up < .25) { bWall = true; }
			else if (Surface == UpperWall && Up <= .001 && Up > -.82) { bUpperWall = true; }
			else if (Surface == Deck && Up > .84) { bDeck = true; }
			else if (Surface == Roof && Up < -.84) { bRoof = true; }
			else { return false; }
		}
		else if (IsPassage() && FMath::Abs(Patch.Normal.Z) < .001)
		{
			// In the vertical patch frame the second coordinate is height in metres.
			if (Patch.Outline.IsEmpty()) { return false; }
			double Height = 0.;
			const double AlongY = AcEnvCellPatch::Along(Patch.Normal).Y;
			for (const FVector2D& Point : Patch.Outline)
			{
				Height += Point.Y - (Slope ? AcMinePassageFrame::PassageHeight(*Slope, Point.X * AlongY) : 0.);
			}
			const bool bHigh = Height > 1.5 * Patch.Outline.Num();
			if (Surface != (bHigh ? UpperWall : Wall)) { return false; }
			bUpperWall |= bHigh;
			bWall |= !bHigh;
		}
		else if (Slope)
		{
			if (Surface == Deck && Patch.Normal.Equals(Slope->Normal, .001) &&
				FMath::IsNearlyEqual(Patch.Distance, Slope->Distance, .01)) { bDeck = true; }
			else if (Surface == Roof && Patch.Normal.Equals(-Slope->Normal, .001) &&
				FMath::IsNearlyEqual(AcMinePassageFrame::PassageHeight(Patch, 0.) - AcMinePassageFrame::PassageHeight(*Slope, 0.), 3., .01)) { bRoof = true; }
			else { return false; }
		}
		else if (IsPassage() && Patch.Normal.Z < -.999 && Surface == Roof) { bRoof = true; }
		else if (Wall && FMath::Abs(Patch.Normal.Z) < .001 && Surface == Wall) { bWall = true; }
		else if ((bUpper ? -Patch.Normal.Z : Patch.Normal.Z) > .999 && Surface == Deck) { bDeck = true; }
		// A recessed gallery cap can also have sloping returns and a vertical
		// cheek, all in the lid finish. Still require a level overhead face.
		else if (bUpper && bFlatRoof && !Wall && Surface == Deck && Patch.Normal.Z <= .001) { continue; }
		else { return false; }
	}
	// A reducer's two small side wedges contain just the wall courses.
	if (bSplayed && (Shape == 0x017F0001 || Shape == 0x017F0002)) { return bWall && bUpperWall; }
	if (IsPassage()) { return bDeck && bWall && bUpperWall && bRoof; }
	if (bShaft && !Deck) { return bWall; }
	return bDeck && (bWall || (bFlatRoof && !Wall));
}

const FAcDungeonRecipeKit* AcDungeonFrame::FindKit(const TArray<FAcDungeonRecipeKit>& Kits, const FAcEnvCell& Cell)
{
	return Kits.FindByPredicate([&Cell](const FAcDungeonRecipeKit& Kit)
	{
		return Kit.FrameBays.ContainsByPredicate([&Cell](const FAcDungeonFrameBay& Bay) { return Bay.Matches(Cell); });
	});
}

static const FName DungeonFrameTag(TEXT("MattekarDungeonFrame"));

UAcDungeonFrameFinish& UAcDungeonFrameFinish::ForShell(const UMeshComponent& Shell)
{
	AActor* Owner = Shell.GetOwner();
	if (UAcDungeonFrameFinish* Existing = Owner->FindComponentByClass<UAcDungeonFrameFinish>()) { return *Existing; }
	UAcDungeonFrameFinish* Binding = NewObject<UAcDungeonFrameFinish>(Owner);
	Owner->AddInstanceComponent(Binding);
	Binding->RegisterComponent();
	return *Binding;
}

void UAcDungeonFrameFinish::Install(UMeshComponent& Shell, UMaterialInterface& Material, UStaticMesh* PassageMember,
	UStaticMesh* DoorFrame)
{
	UAcDungeonFrameFinish& Binding = ForShell(Shell);
	Binding.Finish = &Material;
	Binding.Crossbeam = PassageMember;
	Binding.Surround = DoorFrame;
	for (const auto& [Weak, ModelId] : Binding.PendingSupports)
	{
		if (UMeshComponent* Support = Weak.Get()) { Binding.DressSupport(*Support, ModelId); }
	}
	Binding.PendingSupports.Reset();
}

void UAcDungeonFrameFinish::BindSupport(const UMeshComponent& Shell, UMeshComponent& Support, uint32 ModelId)
{
	UAcDungeonFrameFinish& Binding = ForShell(Shell);
	if (Binding.Finish) { Binding.DressSupport(Support, ModelId); }
	else { Binding.PendingSupports.Add(&Support, ModelId); }
}

void UAcDungeonFrameFinish::DressSupport(UMeshComponent& Support, uint32 ModelId) const
{
	const bool bDoor = ModelId == AcDrudgeCitadel::DoorFrameSetup;
	UStaticMesh* Mesh = bDoor ? Surround.Get() : Crossbeam.Get();
	if (!Mesh || UAcHoltburgPresentationComponent::ReplacesSource(Support)) { return; }
	// The surround shares the retail pivot. Only the generic upright needs
	// rotating and scaling to fit the placed crossbeam.
	FTransform Frame = FTransform::Identity;
	if (!bDoor)
	{
		const FBox Native = Support.CalcBounds(FTransform::Identity).GetBox();
		const FVector Size = Native.GetSize();
		if (Size.GetMin() <= 0.) { return; }
		const bool bAlongX = Size.X >= Size.Y;
		const FVector Axis = bAlongX ? FVector::XAxisVector : FVector::YAxisVector;
		const FQuat Rotation = FRotationMatrix::MakeFromXZ(-FVector::UpVector, Axis).ToQuat();
		const FBox Member = Mesh->GetBoundingBox();
		const FVector Scale = FVector(Size.Z, bAlongX ? Size.Y : Size.X, bAlongX ? Size.X : Size.Y) / Member.GetSize();
		Frame = FTransform(Rotation, Native.GetCenter() - Rotation.RotateVector(Member.GetCenter() * Scale), Scale);
	}
	if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Support, Support, Mesh,
		EAcPresentationLighting::SourceProxy, NAME_None, Frame, Finish))
	{
		AcDungeonAmbientChannels::SelectArchitecturePiece(*Addition);
		AcUtil::OptOutOfCameraCollision(*Addition);
		UAcHoltburgPresentationComponent::ReplaceSource(Support, nullptr, EAcPresentationLighting::SourceProxy);
	}
}

UMaterialInterface* UAcDungeonFrameFinish::Find(const UMeshComponent& Shell)
{
	if (!Shell.ComponentHasTag(DungeonFrameTag) || !Shell.GetOwner()) { return nullptr; }
	const UAcDungeonFrameFinish* Binding = Shell.GetOwner()->FindComponentByClass<UAcDungeonFrameFinish>();
	return Binding ? Binding->Finish.Get() : nullptr;
}

bool AcDungeonFrame::IsTimber(uint32 ModelId)
{
	using AcAuthoredProp::ERole;
	const ERole Role = AcAuthoredProp::Role(ModelId);
	return Role == ERole::HallPost || Role == ERole::HallCorner || Role == ERole::HallBrace;
}

bool AcDungeonFrame::MatchesStack(const FAcDungeonRecipeKit& Kit, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcDungeonFrameBay* Bay = Kit.FrameBays.FindByPredicate([&Cell](const FAcDungeonFrameBay& Entry)
		{ return Entry.Matches(Cell); });
	if (!Bay) { return false; }
	if (Bay->bShaft) { return AcMineShaft::Measure(Kit.FrameBays, Cell, FindCell) != AcMineShaft::EPart::None; }
	if (!Bay->bUpper && !Bay->bFlatRoof) { return true; }
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bHasBounds || Portal.OtherCell == 0xffff || Portal.Max.Z - Portal.Min.Z > .01 ||
			(Bay->bUpper ? Portal.Max.Z > .01 : Portal.Min.Z < .01))
		{
			continue;
		}
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (Other && Kit.FrameBays.ContainsByPredicate([Other, Bay](const FAcDungeonFrameBay& Entry)
			{ return !Entry.bShaft && Entry.bUpper != Bay->bUpper && Entry.bFlatRoof == Bay->bFlatRoof && Entry.Matches(*Other); }))
		{
			return true;
		}
	}
	return Bay->bUpper && Bay->bFlatRoof && AcMineShaft::Measure(Kit.FrameBays, Cell, FindCell) == AcMineShaft::EPart::Cap;
}

// The placement origin of a wall hanging sits at its back. Fit behind the
// nearest mount over this opening, even before the prop mesh streams in.
double AcDungeonFrame::LintelDepth(const FAcEnvCell& Cell, const AcDungeonFeatures::FOpening& Door, double FullDepth)
{
	const FVector In(Door.Inward, 0.);
	const FVector Along = (Door.JambB - Door.JambA).GetSafeNormal();
	const FVector Middle = (Door.JambA + Door.JambB) * .5;
	const double HalfSpan = Door.Width() * .5;
	double Depth = FullDepth;
	for (const FAcScenePlacement& Item : Cell.Statics)
	{
		const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
		const FVector Offset = Local - Middle;
		const double Projection = Offset.Dot(In);
		if (Projection >= -.01 && FMath::Abs(Offset.Dot(Along)) <= HalfSpan &&
			FMath::Abs(Local.Z - (Door.Head() + .23)) <= .45)
		{
			// Place embeds the back centimetre in the wall. Omit a flush sliver.
			Depth = FMath::Min(Depth, Projection);
		}
	}
	return Depth > .03 ? Depth : 0.;
}

// Only parallel timbers compete for a seat. A post can meet a plate or a
// lintel without replacing it. Work in AC metres in the placement's frame.
static bool OverlapsPlacedTimber(const FAcEnvCell& Cell, const FVector& Start, const FVector& End,
	const FVector& In, double Width, double Depth)
{
	const FVector Center = Cell.AcPos + Cell.AcRot.RotateVector((Start + End) * .5 + In * (Depth * .5 - .01));
	const FVector Axis = Cell.AcRot.RotateVector((End - Start).GetSafeNormal());
	const FVector Across = Axis.Cross(Cell.AcRot.RotateVector(In)).GetSafeNormal();
	const FVector Normal = Across.Cross(Axis);
	const double HalfLength = FVector::Dist(Start, End) * .5;
	for (const FAcScenePlacement& Item : Cell.Statics)
	{
		if (!AcDungeonFrame::IsTimber(Item.ModelId)) { continue; }
		const auto Occupied = [&](const FVector& Offset, const FVector& Direction, double Length, double Thickness)
		{
			if (FMath::Abs(Axis.Dot(Item.AcRot.RotateVector(Direction))) < .96) { return false; }
			const FVector Delta = Center - Item.AcPos - Item.AcRot.RotateVector(Offset * Item.Scale);
			return FMath::Abs(Delta.Dot(Axis)) < HalfLength + Length * Item.Scale * .5 &&
				FMath::Abs(Delta.Dot(Across)) < Width * .5 + .62 * Item.Scale &&
				FMath::Abs(Delta.Dot(Normal)) < (Depth + Thickness * Item.Scale) * .5;
		};
		// hall_timber.py: the paired lower post is centred on its pivot.
		// The upper brace has an upright at its back and a bolster at its head.
		const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Item.ModelId);
		if (Role == AcAuthoredProp::ERole::HallPost)
		{
			if (Occupied(FVector::ZeroVector, FVector::UpVector, 6., .48)) { return true; }
			continue;
		}
		const auto Brace = [&](const FVector& Pivot, const FVector& Out)
		{
			return Occupied(Pivot - Out * 1.975, FVector::UpVector, 4., .45) ||
				Occupied(Pivot + FVector::UpVector * 1.75, Out, 4.4, .50);
		};
		if (Role == AcAuthoredProp::ERole::HallCorner)
		{
			// The corner carries two braces at right angles (AC Y mirrors the mesh).
			if (Brace(FVector(-.03, -.775, 0.), FVector::XAxisVector) ||
				Brace(FVector(-.775, -.03, 0.), FVector::YAxisVector)) { return true; }
		}
		else if (Brace(FVector::ZeroVector, FVector::XAxisVector)) { return true; }
	}
	return false;
}

// Keep the member behind the edges of the opening and shallow at player height.
// Width and depth are in AC metres, like the extracted wall runs.
static void FitFrame(const FAcEnvCell& Cell, const AcDungeonFeatures::FShapeFeatures& Shape, bool bUpper,
	TFunctionRef<void(FVector, FVector, FVector, double, double)> Place)
{
	constexpr double PostWidth = .96;
	constexpr double PostInset = PostWidth * .5 + .01;
	constexpr double JambInset = PostWidth * .5 + .03;
	constexpr double SupportFraction = .28;
	const double Bottom = Shape.Bounds.Min.Z;
	for (const AcDungeonFeatures::FWallRun& Run : Shape.Tops)
	{
		const double Height = Run.A.Z - Bottom;
		const double Length = Run.Length();
		if (Height < 2.5 || Length < 2.) { continue; }
		const FVector Along = (Run.B - Run.A) / Length;
		const FVector In(Run.Inward, 0.);
		const FVector Base = Run.A - FVector::UpVector * Height;
		const auto Post = [&](double Offset)
		{
			const FVector Foot = Base + Along * Offset;
			Place(Foot, Foot + FVector::UpVector * Height, In, PostWidth, .18);
		};
		Post(PostInset);
		Post(Length - PostInset);
		// Keep the same support lines on the solid return and above the doorway.
		double Left = Length * SupportFraction;
		double Right = Length - Left;
		for (const AcDungeonFeatures::FOpening& Opening : Shape.Openings)
		{
			if (!Opening.bResolved || Opening.Kind != AcDungeonFeatures::EOpening::Side ||
				!Run.Inward.Equals(Opening.Inward, .001) || FMath::Abs((Opening.JambA - Base).Dot(In)) > .01)
			{
				continue;
			}
			Left = (Opening.JambA - Base).Dot(Along) - JambInset;
			Right = (Opening.JambB - Base).Dot(Along) + JambInset;
			const double Depth = AcDungeonFrame::LintelDepth(Cell, Opening, .13);
			if (Depth > 0.)
			{
				const FVector Rise = FVector::UpVector * (Opening.Head() - Opening.Sill() + .22);
				Place(Opening.JambA + Rise, Opening.JambB + Rise, In, .41, Depth);
			}
		}
		if (Left > PostInset + PostWidth && Right < Length - PostInset - PostWidth && Right - Left > PostWidth)
		{
			Post(Left);
			Post(Right);
		}
		const FVector Drop = FVector::UpVector * .32;
		Place(Run.A - Drop, Run.B - Drop, In, .63, .24);
	}
	if (bUpper)
	{
		// Beams across the cap sit just below the ceiling and meet the wall plates.
		const FVector Span = Shape.Bounds.GetSize();
		for (const double Fraction : {SupportFraction, 1. - SupportFraction})
		{
			const FVector Start(Shape.Bounds.Min.X + Span.X * Fraction, Shape.Bounds.Min.Y, Shape.Bounds.Max.Z);
			Place(Start, Start + FVector::YAxisVector * Span.Y, -FVector::UpVector, .68, .50);
		}
	}
}

// A centre bay has no walls, so its drawn faces alone have zero height.
// Use the horizontal portal to the matched lid for the beam seats.
static double GalleryHeight(const FAcEnvCell& Cell, const AcDungeonFeatures::FShapeFeatures& Shape)
{
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (Portal.bHasBounds && Portal.OtherCell != 0xffff &&
			Portal.Min.Z > Shape.MainFloor + .01 && Portal.Max.Z - Portal.Min.Z <= .01)
		{
			return Portal.Min.Z;
		}
	}
	return Shape.Bounds.Max.Z;
}

// Cut the square grid back to the diagonal wall in a chamfered gallery.
// Only the full-height sides of the bay can end a beam.
static bool FitGallerySpan(const AcDungeonFeatures::FShapeFeatures& Shape, FVector& OutStart, FVector& OutEnd)
{
	for (const AcDungeonFeatures::FWallRun& Run : Shape.Tops)
	{
		if (Run.A.Z < OutStart.Z - .01) { continue; }
		const FVector In(Run.Inward, 0.);
		const double A = (OutStart - Run.A).Dot(In);
		const double B = (OutEnd - Run.A).Dot(In);
		if (A < -.001 && B < -.001) { return false; }
		if (A < -.001) { OutStart = FMath::Lerp(OutStart, OutEnd, A / (A - B)); }
		else if (B < -.001) { OutEnd = FMath::Lerp(OutEnd, OutStart, B / (B - A)); }
	}
	return FVector::Dist(OutStart, OutEnd) > .10;
}

// Small fans from spillage and roof falls. Test the whole patch against
// the sides and existing furniture; the highest chip is under five cm.
static void FitGallerySpoil(UStaticMeshComponent& Shell, UStaticMesh& Spoil, const FAcEnvCell& Cell,
	const AcDungeonFeatures::FShapeFeatures& Shape)
{
	FVector Middle = Shape.Bounds.GetCenter();
	Middle.Z = Shape.MainFloor;
	FRandomStream Pattern = AcMinePassageFrame::TimberPattern(Cell, Middle + FVector::UpVector);
	const int32 Count = Pattern.RandRange(2, 5);
	const FVector Mirror(1., -1., 1.);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FVector Foot = Middle;
		Foot.X += Pattern.FRandRange(-3.7, 3.7);
		Foot.Y += Pattern.FRandRange(-3.7, 3.7);
		if (Shape.Bases.ContainsByPredicate([&](const AcDungeonFeatures::FWallRun& Run)
			{ return (Foot - Run.A).Dot(FVector(Run.Inward, 0.)) < 1.2; }) ||
			Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
			{ return FVector::Dist(Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos), Foot) < 1.65; }))
		{
			continue;
		}
		const FQuat Facing(FVector::UpVector, Pattern.FRandRange(0., UE_DOUBLE_TWO_PI));
		const double Spread = Pattern.FRandRange(.65, 1.25);
		const FVector Scale(Spread, Pattern.FRandRange(.85, 1.65), Pattern.FRandRange(.50, .98));
		const FTransform Frame(Facing, Foot * Mirror * 100., Scale);
		if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell,
			&Spoil, EAcPresentationLighting::SourceProxy, NAME_None, Frame))
		{
			AcUtil::OptOutOfCameraCollision(*Addition);
		}
	}
}

// Continue the passage wall to the inside edge of a leaning gallery post.
// Work in cm, with positive depth into the room and positive relief into
// the opening. The native corner at depth zero must stay inside the bank.
static bool FitJambBank(UStaticMeshComponent& Shell, UStaticMesh& Corner, const FVector& Jamb,
	const FVector& IntoRoom, const FVector& IntoOpening, const FVector& Base, const FVector& Head, double Width,
	double PostDepth)
{
	UMaterialInterface* Earth = Corner.GetMaterial(0);
	if (!Earth) { return false; }
	const FVector Mirror(1., -1., 1.);
	const FVector Front = IntoRoom * Mirror;
	const FVector Side = IntoOpening * Mirror;
	const bool bSwap = Side.Cross(Front).Z < 0.;
	const FQuat Rotation = FRotationMatrix::MakeFromXZ(bSwap ? Front : Side, FVector::UpVector).ToQuat();
	// Keep the full flare on the passage chart of the two-axis corner
	// material. Its chart boundary is the local X=Y diagonal.
	constexpr double Origin = 60.;
	const double ReturnDepth = PostDepth * 100. - 6.;
	const FTransform Frame(Rotation, Jamb * Mirror * 100. + Front * Origin);
	const auto Point = [&](double Depth, double Height)
	{
		const double Alpha = (Jamb.Z + Height * .01 - Base.Z) / (Head.Z - Base.Z);
		const FVector Post = FMath::Lerp(Base, Head, Alpha);
		const double End = (Post - Jamb).Dot(IntoOpening) * 100. + Width * 50. - 4.5;
		// Ease out from behind the flat wall over its last 80 cm. Cross
		// the original edge 2 cm proud, then end inside the timber.
		// Both curves have the same tangent at the opening.
		const double Change = End - 2.;
		const double T = (Depth + 80.) / 80.;
		const double U = Depth / ReturnDepth;
		const double Relief = Depth < 0.
			? FMath::CubicInterp(-1., 0., 2., Change * 40. / ReturnDepth, T)
			: 2. + Change * U * (.5 + .5 * U);
		return bSwap ? FVector(Depth - Origin, Relief, Height) : FVector(Relief, Depth - Origin, Height);
	};

	FProcMeshSection Strip;
	constexpr int32 Columns = 16;
	for (int32 Row = 0; Row <= 10; ++Row)
	{
		const double Height = Row * 30.;
		for (int32 Column = 0; Column <= Columns; ++Column)
		{
			const double Depth = Column <= 10 ? (Column - 10) * 8. : (Column - 10) * (ReturnDepth / 6.);
			const FVector Along = (Point(Depth + .1, Height) - Point(Depth - .1, Height)).GetSafeNormal();
			const FVector Up = Point(Depth, Height + .1) - Point(Depth, Height - .1);
			FProcMeshVertex& Vertex = Strip.ProcVertexBuffer.AddDefaulted_GetRef();
			Vertex.Position = Point(Depth, Height);
			Vertex.Normal = (bSwap ? Up.Cross(Along) : Along.Cross(Up)).GetSafeNormal();
			Vertex.Tangent = FProcMeshTangent(Along, bSwap);
			Vertex.UV0 = FVector2D(Depth, Height) / 480.;
			if (!Row || !Column) { continue; }
			const uint32 D = Strip.ProcVertexBuffer.Num() - 1;
			const uint32 A = D - Columns - 2;
			const uint32 B = bSwap ? A + 1 : D - 1;
			const uint32 C = bSwap ? D - 1 : A + 1;
			Strip.ProcIndexBuffer.Append({A, B, D, A, D, C});
		}
	}

	FMeshDescription Description;
	if (!AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Strip, 1), Description)) { return false; }
	UStaticMesh* Mesh = AcHoltburgDetailMesh::Create(&Shell, AcHoltburgDetailMesh::BuildRenderData(Description, 1),
		MakeArrayView(&Earth, 1), false);
	if (!Mesh) { return false; }
	UStaticMeshComponent* Bank = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell,
		Mesh, EAcPresentationLighting::SourceProxy, NAME_None, Frame);
	if (!Bank) { return false; }
	AcUtil::OptOutOfCameraCollision(*Bank);
	return true;
}

// A gallery or shaft owns the opening from inside the room, an Earthen
// threshold from inside the passage.
static bool FitPassageSurround(UStaticMeshComponent& Shell, UStaticMesh* Corner,
	const FAcEnvCell& Cell, const FAcEnvCell& Other,
	const AcDungeonFeatures::FOpening& Door, const FVector& Facing,
	TFunctionRef<void(FVector, FVector, FVector, double, double)> Place, bool bShaft = false)
{
	const FVector Up = FVector::UpVector;
	const FVector Foot = (Door.JambA + Door.JambB) * .5;
	const FVector WorldFoot = Cell.AcPos + Cell.AcRot.RotateVector(Foot);
	const FVector WorldOut = Cell.AcRot.RotateVector(Facing);
	// Reserve the frame on both faces of the opening for a retail door,
	// hanging or fixture.
	const double Half = Door.Width() * .5;
	const FVector Right = Up.Cross(WorldOut);
	const auto Occupied = [&](const FAcScenePlacement& Item)
	{
		const FVector Delta = Item.AcPos - WorldFoot;
		const double Across = FMath::Abs(Delta.Dot(Right));
		return FMath::Abs(Delta.Dot(WorldOut) - .13) < .73 && Across < Half + .75 &&
			Delta.Z > -.4 && Delta.Z < 3.85 && (Item.ModelId == AcDrudgeCitadel::DoorFrameSetup ||
			Across > Half - .6 || Delta.Z > 2.);
	};
	if (Other.Statics.ContainsByPredicate(Occupied) || Cell.Statics.ContainsByPredicate(Occupied)) { return false; }

	// Seat the posts mostly outside the retail opening. The cap catches
	// the exposed ends of both roof plates, leaving the path unobstructed.
	const FVector Along = (Door.JambB - Door.JambA).GetSafeNormal();
	FRandomStream Pattern = AcMinePassageFrame::TimberPattern(Cell, Foot);
	const double LowSide = Pattern.RandRange(0, 1) ? 1. : -1.;
	const double Fall = Pattern.FRandRange(.09, .16);
	const auto Cap = [&](double Offset)
	{
		return Foot + Along * Offset + Up * (2.94 - LowSide * Fall * Offset / (2. * Half));
	};
	const double LeftEnd = Half + Pattern.FRandRange(.29, .48);
	const double RightEnd = Half + Pattern.FRandRange(.29, .48);
	// A shaft carries a full post above the lintel. Keep the jamb broad
	// enough for that bearing and flush with the bracket's original seat.
	const double Depth = bShaft ? .18 : .32;
	Place(Cap(-LeftEnd), Cap(RightEnd), Facing, .42, Depth + .04);
	for (const double Side : {-1., 1.})
	{
		const FVector Across = Along * Side;
		const bool bSettled = Side == LowSide;
		const double Width = (bSettled ? .36 : .31) + (bShaft ? .19 : 0.);
		const double Flush = Half + Width * .5;
		double Seat = Flush - (bSettled ? .115 : .085) + (Corner ? .04 : 0.);
		const double Wear = Pattern.FRand();
		const double Splay = bSettled ? FMath::Lerp(.15, .24, Wear) : FMath::Lerp(.04, .11, Wear);
		FVector Base = Foot + Across * (Seat + Splay) - Up * .025;
		FVector Head = Cap(Side * Seat) - Up * .13;
		if (!Corner || !FitJambBank(Shell, *Corner, Foot + Across * Half, Facing, -Across, Base, Head, Width, Depth))
		{
			// Keep the wood over the edge where a return cannot be fitted.
			// Where the shaft meets a short room threshold, let both posts
			// rack toward the low side while covering the clay at both ends.
			Seat = Flush - (bShaft ? (bSettled ? .045 : .135) : (bSettled ? .115 : .085));
			const double Cover = bShaft && bSettled ? FMath::Lerp(.12, .14, Wear) : FMath::Lerp(.045, .065, Wear);
			Base = Foot + Across * (Flush - Cover) - Up * .025;
			Head = Cap(Side * Seat) - Up * .13;
		}
		Place(Base, Head, Facing, Width, Depth);
		// A longer replacement knee carries the low end of the cap.
		const double Reach = bSettled ? Pattern.FRandRange(.91, 1.06) : Pattern.FRandRange(.53, .67);
		const double Height = bSettled ? Pattern.FRandRange(2.16, 2.25) : Pattern.FRandRange(2.11, 2.19);
		const FVector Socket = FMath::Lerp(Base, Head, (Foot.Z + Height - Base.Z) / (Head.Z - Base.Z));
		Place(Socket - Across * .09, Cap(Side * (Seat - Reach)) - Up * .14, Facing, bSettled ? .21 : .155, .23);
	}
	return true;
}

static const FAcEnvCell* PassageNeighbour(const FAcEnvCell& Cell, const AcDungeonFeatures::FOpening& Door,
	double Floor, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (!FMath::IsNearlyEqual(Door.Width(), 10. / 3., .02) ||
		!FMath::IsNearlyEqual(Door.Head() - Door.Sill(), 3., .02) ||
		!FMath::IsNearlyEqual(Door.Sill(), Floor, .02)) { return nullptr; }
	const FAcEnvCellPortal* Link = Cell.Portals.FindByPredicate([&](const FAcEnvCellPortal& Portal)
		{ return Portal.PolygonId == Door.PolygonId && Portal.OtherCell != 0xffff; });
	return Link ? FindCell(Link->OtherCell) : nullptr;
}

static bool FitMineOpening(UStaticMeshComponent& Shell, const FAcDungeonRecipeKit& Kit, const FAcEnvCell& Cell,
	const AcDungeonFeatures::FOpening& Door, double Floor, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TFunctionRef<void(FVector, FVector, FVector, double, double)> Place, bool bShaft)
{
	const FAcEnvCell* Other = PassageNeighbour(Cell, Door, Floor, FindCell);
	if (!Other) { return false; }
	const bool bPassage = Kit.FrameBays.ContainsByPredicate([Other](const FAcDungeonFrameBay& Bay)
		{ return Bay.IsPassage() && Bay.Matches(*Other); });
	if (!bPassage && !(bShaft && AcMineShaft::IsRoomThreshold(*Other))) { return false; }
	// The 80 cm return would overshoot a short threshold or hang over a descent.
	UStaticMesh* Corner = bPassage && !PassageSlope(*Other) ? Cast<UStaticMesh>(Kit.PassageCorner.ResolveObject()) : nullptr;
	return FitPassageSurround(Shell, Corner, Cell, *Other, Door, FVector(Door.Inward, 0.), Place, bShaft);
}

// Build the frame from the floor below the independently rotated roof,
// where the posts, doorways and existing furniture are known.
template<typename PlaceTimberType>
static void FitGallery(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const AcDungeonFeatures::FShapeFeatures& Shape,
	const FAcDungeonRecipeKit& Kit, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	bool bOpenDeck, UStaticMesh* BrokenTimber, PlaceTimberType Place)
{
	// The hall's existing posts stand 1.47 m from each end of a ten-metre bay.
	// Cross the whole room on those lines, regardless of each cell's local yaw.
	constexpr double Inset = 1.47;
	const FVector Up = FVector::UpVector;
	FVector Roof = Shape.Bounds.GetCenter();
	Roof.Z = GalleryHeight(Cell, Shape);
	const FVector X = Cell.AcRot.UnrotateVector(FVector::XAxisVector);
	const FVector Y = Cell.AcRot.UnrotateVector(FVector::YAxisVector);
	const double Radius = Shape.Bounds.GetExtent().X;
	if (bOpenDeck)
	{
		// Carry the hoist between the two continuous girders. The underside
		// meets the iron shoe 24 cm below the ceiling.
		const FVector Span = X * (Radius - Inset);
		Place(Roof - Span, Roof + Span, -Up, .50, .25);
	}
	FRandomStream Wear = AcMinePassageFrame::TimberPattern(Cell, Roof);
	const int32 DamagedSide = Wear.RandRange(0, 5);
	for (const double Sign : {-1., 1.})
	{
		const FVector Girder = Roof + X * (Sign * (Radius - Inset));
		const FVector Joist = Roof + Y * (Sign * (Radius - Inset));
		FVector Start = Girder - Y * Radius;
		FVector End = Girder + Y * Radius;
		if (FitGallerySpan(Shape, Start, End)) { Place(Start, End, -Up, .62, .52); }
		Start = Joist - X * Radius;
		End = Joist + X * Radius;
		if (!FitGallerySpan(Shape, Start, End)) { continue; }
		// Fail one secondary tie between girders. Keep both bay edges
		// seated and never sacrifice a shortened corner or a lantern seat.
		if (BrokenTimber && DamagedSide == (Sign < 0. ? 0 : 1) &&
			FVector::Dist(Start, End) > 2. * Radius - .01)
		{
			const bool bLowLeft = Wear.RandRange(0, 1) != 0;
			for (const double Side : {-1., 1.})
			{
				const FVector Edge = Joist + X * (Side * Radius);
				const FVector Seat = Edge - X * (Side * Inset);
				Place(Edge, Seat, -Up, .37, .24);
				const bool bLow = (Side < 0.) == bLowLeft;
				const double Reach = bLow ? Wear.FRandRange(2.4, 3.6) : Wear.FRandRange(.85, 1.65);
				const double Fall = bLow ? Wear.FRandRange(.54, 1.05) : .12;
				Place(Seat, Seat - X * (Side * Reach) - Up * Fall, -Up, .37, .24, BrokenTimber);
			}
		}
		else { Place(Start, End, -Up, .37, .24); }
	}

	for (const AcDungeonFeatures::FWallRun& Run : Shape.Tops)
	{
		const double Length = Run.Length();
		if (Length < 2. * Inset || Run.A.Z < Roof.Z - .01) { continue; }
		const FVector Along = (Run.B - Run.A) / Length;
		const FVector In(Run.Inward, 0.);
		const FVector Bottom = Run.A - Up * (Run.A.Z - Shape.MainFloor);
		const auto HasPost = [&](const FVector& Point)
		{
			return Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
			{
				const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Item.ModelId);
				return (Role == AcAuthoredProp::ERole::HallPost || Role == AcAuthoredProp::ERole::HallCorner) &&
					FVector::Dist2D(Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos), Point) < .85;
			});
		};
		Place(Run.A - Up * .31, Run.B - Up * .31, In, .60, .40);
		const bool bDiagonal = FMath::Abs(Along.X * Along.Y) > .01;
		const double SeatInset = bDiagonal ? Inset * UE_SQRT_2 : Inset;
		const FVector Left = Bottom + Along * SeatInset;
		const FVector Right = Bottom + Along * (Length - SeatInset);
		for (const FVector& Foot : {Left, Right})
		{
			const FVector Head = Foot + Up * (Run.A.Z - Shape.MainFloor);
			if (!HasPost(Foot)) { Place(Foot, Head, In, .96, .18); }
			// Keep the knees above the three-metre door heads and wall-mounted flames.
			FRandomStream Pattern = AcMinePassageFrame::TimberPattern(Cell, Head);
			const FVector Knee = Head - Along * .15;
			const double Drop = Pattern.FRandRange(1.34, 2.04);
			const double Reach = Pattern.FRandRange(1.46, 2.24);
			// At a mitre the perpendicular points into empty space. Follow
			// the incoming girder instead, ending inside its underside.
			const FVector Brace = bDiagonal ? Y * FMath::Sign(In.Dot(Y)) : In;
			Place(Knee - Up * Drop + In * .10, Knee - Up * .20 + Brace * Reach, Along, Pattern.FRandRange(.28, .38), .32);
		}

		const AcDungeonFeatures::FOpening* Door = Shape.Openings.FindByPredicate([&](const AcDungeonFeatures::FOpening& Opening)
		{
			return Opening.bResolved && Opening.Kind == AcDungeonFeatures::EOpening::Side &&
				Run.Inward.Equals(Opening.Inward, .001) && FMath::Abs((Opening.JambA - Bottom).Dot(In)) < .01;
		});
		if (Door)
		{
			if (FitMineOpening(Shell, Kit, Cell, *Door, Shape.MainFloor, FindCell, Place, false)) { continue; }
			// Retain a shallow lintel behind a shield or beside a crowded jamb.
			const double Depth = AcDungeonFrame::LintelDepth(Cell, *Door, .22);
			if (Depth > 0.)
			{
				const FVector Lift = Up * (Door->Head() - Door->Sill() + .24);
				Place(Door->JambA + Lift, Door->JambB + Lift, In, .44, Depth);
			}
			continue;
		}

		// Keep adjacent bays related, with occasional low retaining courses instead of
		// repeating a diagonal in every panel. Leave the walking plane untouched.
		const FVector Middle = Cell.AcPos + Cell.AcRot.RotateVector((Left + Right) * .5);
		const uint32 Pattern = HashCombineFast(GetTypeHash(FMath::RoundToInt(Middle.X)), GetTypeHash(FMath::RoundToInt(Middle.Y)));
		if (bDiagonal)
		{
			// Shore the long return in two panels. Leave one bank exposed.
			const FVector Foot = (Left + Right) * .5;
			const FVector Head = Foot + Up * (Run.A.Z - Shape.MainFloor);
			FRandomStream Repair = AcMinePassageFrame::TimberPattern(Cell, Head);
			if (!HasPost(Foot)) { Place(Foot + Along * Repair.FRandRange(-.24, .24), Head, In, .72, .19); }
			const FVector End = (Pattern & 1) ? Left : Right;
			Place(End + Up * 1.18, Foot + Up * Repair.FRandRange(4.6, 5.4), In, .39, .14);
		}
		else if (Pattern % 3 == 0)
		{
			for (const double Height : {.29, .85, 1.41})
			{
				Place(Left + Up * Height, Right + Up * Height, In, .53, .12);
			}
		}
		else if (Pattern % 3 == 1)
		{
			const bool bReverse = (Pattern & 4) != 0;
			Place((bReverse ? Left : Right) + Up * 1.25, (bReverse ? Right : Left) + Up * 5.50, In, .40, .14);
		}
	}
}

using FBackPassagePost = TFunctionRef<bool(const FVector&, const FVector&, double)>;

// The seven cleats share one mesh. Fit its footprint to the flight and
// preserve the authored relief above the native plane, including at the lips.
static void FitRampCleats(UStaticMeshComponent& Shell, UStaticMesh& Cleats, const FBox& Bounds,
	const FAcEnvCellPatch& Floor)
{
	const FVector Center = Bounds.GetCenter();
	const FVector Anchor(Center.X, -Center.Y, AcMinePassageFrame::PassageHeight(Floor, Center.Y));
	const FVector Normal(Floor.Normal.X, -Floor.Normal.Y, Floor.Normal.Z);
	const FVector Across = Floor.Normal.Y < 0. ? FVector::XAxisVector : -FVector::XAxisVector;
	const FQuat Facing = FRotationMatrix::MakeFromZX(Normal, Across).ToQuat();
	// The donor spans a 10 m run, 6 m rise and one third of a tile in width.
	const FVector Size = Bounds.GetSize();
	const FVector Scale(Size.X * .3, Size.Y / (Floor.Normal.Z * FMath::Sqrt(136.)), 1.);
	const FTransform Frame(Facing, Anchor * 100., Scale);
	if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, &Cleats,
		EAcPresentationLighting::SourceProxy, NAME_None, Frame))
	{
		AcUtil::OptOutOfCameraCollision(*Addition);
	}
}

// Fit overlapping deposits to the actual wall feet. Measure distances in
// the tread plane so the same patch can run down either side of a flight.
template<typename PlaceTimberType>
static void FitBankScree(UStaticMeshComponent& Shell, UStaticMesh& Scree, const FAcEnvCell& Cell,
	const AcDungeonFeatures::FShapeFeatures& Shape, const FAcEnvCellPatch* Slope, TConstArrayView<FVector> Posts,
	const PlaceTimberType& Place, UStaticMesh* Spoil = nullptr, UStaticMesh* Broken = nullptr, uint32 RoomId = 0)
{
	const FVector Mirror(1., -1., 1.);
	const FVector Up = Slope ? Slope->Normal : FVector::UpVector;
	const auto FitRun = [&](FVector Start, FVector End, FVector Inward, bool bCollapse, bool bGravel)
	{
		const double Length = FVector::Dist(Start, End);
		if (Length < 1.8) { return; }
		const FVector Along = (End - Start) / Length;
		const FVector Middle = Cell.AcPos + Cell.AcRot.RotateVector((Start + End) * .5);
		FRandomStream Pattern(HashCombineFast(GetTypeHash(FMath::RoundToInt(Middle.X * 10.)),
			GetTypeHash(FMath::RoundToInt(Middle.Y * 10.))));
		const FQuat Facing = FRotationMatrix::MakeFromXZ(Inward * Mirror, Up * Mirror).ToQuat();
		const int32 Count = FMath::Max(1, FMath::RoundToInt(Length / 3.2));
		const double Span = Length / Count;
		// A paired hall post pivots halfway up its six-metre height.
		// Let fines meet the post, but keep the larger spill and broken
		// board in a free span. Loose props can still veto that span below.
		FRandomStream Falls = AcMinePassageFrame::TimberPattern(Cell, (Start + End) * .5);
		int32 Fall = INDEX_NONE;
		if (Spoil && (bCollapse || bGravel) && (Count > 1 || Falls.FRand() < .58f))
		{
			const int32 FirstChoice = Falls.RandRange(0, Count - 1);
			for (int32 Attempt = 0; Attempt < Count; ++Attempt)
			{
				const int32 Candidate = (FirstChoice + Attempt) % Count;
				const FVector Center = Start + Along * (Span * (Candidate + .5));
				if (!Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
				{
					if (AcAuthoredProp::Role(Item.ModelId) != AcAuthoredProp::ERole::HallPost) { return false; }
					const FVector Offset = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) - Center;
					return FMath::Abs(Offset.Dot(Up)) <= 3. * Item.Scale + .2 &&
						FMath::Abs(Offset.Dot(Inward)) < .85 && FMath::Abs(Offset.Dot(Along)) < Span * .5 + .62 * Item.Scale;
				}))
				{
					Fall = Candidate;
					break;
				}
			}
		}
		double Joint = 0.;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			// Overlap the buried tails within a run. At openings leave room
			// for the upslope lean of the crest and keep the jambs clear.
			const double First = Index == 0 ? .06 : Joint - .24;
			Joint = Index + 1 == Count ? Length : Span * (Index + 1 + Pattern.FRandRange(-.14, .14));
			const double Last = Index + 1 == Count ? Length - .06 : Joint + .24;
			const double Reach = (Last - First) * .5;
			const FVector Foot = Start + Along * ((First + Last) * .5);
			const bool bAtPost = Posts.ContainsByPredicate([&](const FVector& Post)
			{
				const FVector Offset = Post - Foot;
				return FMath::Abs(Offset.Dot(Along)) < Reach && FMath::Abs(Offset.Dot(Inward)) < .25;
			});
			if (Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
			{
				const FVector Offset = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) - Foot;
				if (FMath::Abs(Offset.Dot(Along)) > Reach + .55) { return false; }
				return Item.ModelId == AcDrudgeCitadel::DoorFrameSetup ||
					(FMath::Abs(Offset.Dot(Up)) < (Index == Fall ? 1.5 : .8) && FMath::Abs(Offset.Dot(Inward)) < .85);
			})) { continue; }
			const double Height = bAtPost ? 1. : Pattern.FRandRange(.63, 1.);
			FVector Scale(bAtPost ? 1. : Pattern.FRandRange(.75, 1.), Reach, Height);
			if (Index == Fall && Spoil)
			{
				if (bCollapse)
				{
					Scale.X = Falls.FRandRange(1.34f, 1.72f);
					Scale.Z = Falls.FRandRange(1.03f, 1.47f);
				}
				AcMinePassageFrame::FitFall(Shell, *Spoil, Broken, Foot, Along, Inward, Up, Reach, bAtPost, bGravel, Falls, Place);
			}
			const FTransform Frame(Facing, Foot * Mirror * 100., Scale);
			if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell,
				&Scree, EAcPresentationLighting::SourceProxy, NAME_None, Frame))
			{
				AcUtil::OptOutOfCameraCollision(*Addition);
			}
		}
	};
	if (Slope)
	{
		const FBox& Bounds = Shape.Floors.IsEmpty() ? Shape.Bounds : Shape.Floors[0].Bounds;
		for (const double X : {Bounds.Min.X, Bounds.Max.X})
		{
			FitRun(FVector(X, Bounds.Min.Y, AcMinePassageFrame::PassageHeight(*Slope, Bounds.Min.Y)),
				FVector(X, Bounds.Max.Y, AcMinePassageFrame::PassageHeight(*Slope, Bounds.Max.Y)),
				X == Bounds.Min.X ? FVector::XAxisVector : -FVector::XAxisVector, true, false);
		}
		return;
	}
	const AcMinePassageFrame::FRoomSpills Spills = AcMinePassageFrame::SelectRoomSpills(Cell, Shape, RoomId);
	for (const AcDungeonFeatures::FWallRun& Run : Shape.Bases)
	{
		FitRun(Run.A, Run.B, FVector(Run.Inward, 0.), !RoomId || &Run == Spills.Collapse, &Run == Spills.Gravel);
	}
}

static void FitDescent(const FAcEnvCell& Cell, const FBox& Bounds, const FAcEnvCellPatch& Floor, bool bPlacedBeams,
	FBackPassagePost BackPost,
	TFunctionRef<void(FVector, FVector, FVector, double, double)> Place)
{
	const auto Roof = [&Floor](double X, double Y) { return FVector(X, Y, AcMinePassageFrame::PassageHeight(Floor, Y) + 3.); };
	for (const double X : {Bounds.Min.X + .105, Bounds.Max.X - .105})
	{
		Place(Roof(X, Bounds.Min.Y), Roof(X, Bounds.Max.Y), -Floor.Normal, .23, .21);
	}
	if (bPlacedBeams) { return; }
	// Seat the ties normal to the soffit and leave the low side clear of braces.
	for (const double Side : {-1., 1.})
	{
		const double Y = Bounds.GetCenter().Y + Side * Bounds.GetExtent().Y * .394;
		const FVector Start = Roof(Bounds.Min.X, Y);
		const FVector End = Roof(Bounds.Max.X, Y);
		if (Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
		{
			const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
			return FMath::PointDistToSegment(Local, Start, End) < 1.1;
		})) { continue; }
		Place(Start, End, -Floor.Normal, .33, .29);
		// Keep the repair uphill of the mid-flight torch. The boards
		// follow the tread, but the shore stands plumb under the tie.
		if (Side * Floor.Normal.Y < 0.)
		{
			const FVector Foot = Start - FVector::UpVector * 3.;
			if (BackPost(Foot, FVector::XAxisVector, .78))
			{
				// Bury the foot across the fall under the width of the post.
				Place(Foot - FVector::UpVector * .09, Start - FVector::UpVector * .20,
					FVector::XAxisVector, .22, .17);
			}
		}
	}
}

// On level spans prefer the bank facing a retail torch. The descent
// provides its own midpoint torch. Reserve both jambs of a placed door.
static bool CanRetainBank(const FAcEnvCell& Cell, const FVector& Foot, const FVector& Inward, double Reach, bool bNeedsTorch)
{
	bool bLitAcross = false;
	const FVector Along = FVector::UpVector.Cross(Inward);
	for (const FAcScenePlacement& Item : Cell.Statics)
	{
		if (Item.ModelId == AcDrudgeCitadel::CeilingBeamModel) { continue; }
		const FVector Offset = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) - Foot;
		const double Depth = Offset.Dot(Inward);
		if (FMath::Abs(Offset.Dot(Along)) < Reach + .65 &&
			(Depth < .75 || Item.ModelId == AcDrudgeCitadel::DoorFrameSetup)) { return false; }
		if (Depth > 2.5 && AcAuthoredProp::Role(Item.ModelId) == AcAuthoredProp::ERole::FortTorch)
		{
			bLitAcross = true;
		}
	}
	return !bNeedsTorch || bLitAcross;
}

// The cut is only three metres high. Keep the sides open and run plates just
// under the roof, following the actual wall runs around the bend.
template<typename PlaceTimberType>
static void FitPassage(const FAcEnvCell& Cell, const AcDungeonFeatures::FShapeFeatures& Shape, bool bPlacedBeams,
	bool bContinues, FBackPassagePost BackPost, UStaticMesh* BrokenTimber, const PlaceTimberType& Place)
{
	const FVector Up = FVector::UpVector;
	constexpr double PlateDepth = .21;
	constexpr double PostWidth = .26;
	// The last section of an elbow is square. Measure the wall runs to find
	// the crossing direction even when the spans differ by rounding alone.
	double AlongX = 0.;
	double AlongY = 0.;
	for (const AcDungeonFeatures::FWallRun& Run : Shape.Tops)
	{
		if (Run.A.Z < Shape.Bounds.Max.Z - .01) { continue; }
		AlongX += FMath::Abs(Run.B.X - Run.A.X);
		AlongY += FMath::Abs(Run.B.Y - Run.A.Y);
		const FVector Offset = FVector(Run.Inward, 0.) * (PlateDepth * .5);
		Place(Run.A + Offset, Run.B + Offset, -Up, .23, PlateDepth);

		// Only the arriving plate owns the upright. Leave tees, open ends
		// and the sculpted outside bank clear.
		if (Run.EndEnd.Kind != AcDungeonFeatures::EEnd::InsideCorner)
		{
			continue;
		}
		const AcDungeonFeatures::FWallRun& Next = Shape.Tops[Run.EndEnd.Other];
		if (!Next.A.Equals(Run.B, .02) || FMath::Abs(FVector2D::DotProduct(Run.Inward, Next.Inward)) > .001 ||
			Run.Length() < PostWidth || Next.Length() < PostWidth)
		{
			continue;
		}
		const FVector Foot(Run.B.X, Run.B.Y, Shape.Bounds.Min.Z);
		const FVector WorldFoot = Cell.AcPos + Cell.AcRot.RotateVector(Foot);
		if (Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
			{ return FVector::Dist2D(WorldFoot, Item.AcPos) < .60; }))
		{
			continue;
		}
		// Sink the sides slightly into both banks and seat the head in the plates.
		const FVector Side = FVector(Next.Inward, 0.) * (PostWidth * .5 - .01);
		Place(Foot + Side, Run.B + Side - Up * (PlateDepth - .03), FVector(Run.Inward, 0.), PostWidth, PostWidth);
	}
	const FVector Half = Shape.Bounds.GetExtent();
	const FVector Roof = Shape.Bounds.GetCenter() + Up * Half.Z;
	const bool bAlongY = AlongY > AlongX;
	const FVector Across = bAlongY ? FVector::XAxisVector * Half.X : FVector::YAxisVector * Half.Y;
	const FVector Along = bAlongY ? FVector::YAxisVector * Half.Y : FVector::XAxisVector * Half.X;
	const auto IsBlocked = [&](const FVector& Start, const FVector& End)
	{
		return Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
		{
			const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
			// Retail door frames reach the ceiling from a floor-level origin.
			const bool bAtRoof = Item.ModelId == AcDrudgeCitadel::DoorFrameSetup || Local.Z >= Roof.Z - 1.1;
			return bAtRoof && FMath::PointDistToSegment(FVector(Local.X, Local.Y, Roof.Z), Start, End) < .60;
		});
	};
	const bool bLongCut = Along.Size() > 2.5 * Across.Size();
	// Reinforce one span per pair. Choose in world space so the rhythm
	// continues when the next straight uses the opposite cell rotation.
	const FVector Direction = Along.GetSafeNormal();
	const FVector WorldDirection = Cell.AcRot.RotateVector(Direction);
	const FVector Preferred = WorldDirection.X + WorldDirection.Y < 0. ? Along : -Along;
	const int32 Span = FMath::RoundToInt((Cell.AcPos.X + Cell.AcPos.Y) / (2. * Along.Size()));
	// Only sacrifice the spare tie above a fully shored run. The alternating
	// single supports leave an intact bay between neighbouring failures.
	FRandomStream Damage = AcMinePassageFrame::TimberPattern(Cell, Roof);
	const bool bBroken = BrokenTimber && bContinues && !bPlacedBeams && bLongCut &&
		Half.Z >= 1.49 && Across.Size() >= 1.5 && (Span & 1) != 0 && Damage.RandRange(0, 3) != 0;
	bool bLeanRemnant = bBroken;
	const auto Brace = [&](const FVector& Seat, double LeftDrop, double RightDrop, double Depth)
	{
		if (Half.Z < 1.49 || Across.Size() < 1.5) { return; }
		FRandomStream Pattern = AcMinePassageFrame::TimberPattern(Cell, Seat);
		const double LongSide = Pattern.RandRange(0, 1) ? -1. : 1.;
		for (const double Side : {-1., 1.})
		{
			const FVector Wall = Seat + Across * Side;
			const FVector Inward = -Across.GetSafeNormal() * Side;
			FRandomStream Joint = AcMinePassageFrame::TimberPattern(Cell, Wall);
			const bool bLong = Side == LongSide;
			const double Reach = bLong ? Joint.FRandRange(.76, .96) : Joint.FRandRange(.44, .59);
			const double Drop = bLong ? Joint.FRandRange(.64, .80) : Joint.FRandRange(.78, .90);
			const double Sign = Joint.RandRange(0, 1) ? -1. : 1.;
			const double Lean = Joint.FRandRange(.09, .22) * Sign;
			// A torch can sit below the main beam's clearance test. Reserve
			// the whole wall mount and both jambs of a floor-mounted frame.
			if (Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
			{
				if (Item.ModelId == AcDrudgeCitadel::CeilingBeamModel) { return false; }
				const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
				if (Item.ModelId == AcDrudgeCitadel::DoorFrameSetup)
				{
					return FMath::Abs((Local - Seat).Dot(Direction)) < .75 + FMath::Abs(Lean);
				}
				const FVector Mount(Local.X, Local.Y, Wall.Z);
				return FMath::PointDistToSegment(Mount, Wall, Wall + Inward * Reach) < .70 ||
					FMath::PointDistToSegment(Mount, Wall, Wall + Direction * Lean) < .70;
			})) { continue; }
			// In a run, alternate full frames with a single shore, changing
			// banks between singles. Use world axes so turning a cell 180
			// degrees cannot change the chosen wall. Share the knee's keepout.
			const FVector WorldIn = Cell.AcRot.RotateVector(Inward);
			const bool bSingleSide = (WorldIn.X + WorldIn.Y > 0.) == ((Span & 2) == 0);
			const bool bPost = bContinues && ((Span & 1) != 0 || bSingleSide);
			const double Settle = Side < 0. ? LeftDrop : RightDrop;
			const FVector Head = Wall - Up * (Settle + Depth - .06);
			FVector Socket = Wall - Up * Drop - Inward * .05;
			if (bPost)
			{
				// Move the toe along the bank, keeping the full walking width.
				// Pick the knee socket on the leaning post at its actual height.
				const FVector Foot = Wall - Up * (2. * Half.Z) + Direction * Lean;
				Place(Foot, Head, Inward, Joint.FRandRange(.21, .29), .17);
				Socket = FMath::Lerp(Foot, Head, (Wall.Z - Drop - Foot.Z) / (Head.Z - Foot.Z)) + Inward * .095;
				// A patched bank has already cleared the full board span of
				// fixtures. Occasionally prop the old post just below its head.
				if (BackPost(Foot, Inward, (Span & 1) != 0 ? 1. : .71) && (Span & 1) != 0)
				{
					const FVector Offset = Direction * FMath::Sign(Lean);
					if (bLeanRemnant)
					{
						// Rest a torn length against the shore, inside the cleared
						// board span and no farther out than the face of the post.
						const FVector Base = Foot + Offset * .94 + Inward * .055;
						const FVector Rest = FMath::Lerp(Foot, Head, .55) + Offset * .07 + Inward * .055;
						Place(Base, Rest, Inward, .19, .13, BrokenTimber);
						bLeanRemnant = false;
					}
					else if (Joint.RandRange(0, 2) == 0)
					{
						Place(Foot + Offset * .49, Head - Up * .24 + Offset * .16, Inward, .17, .15);
					}
				}
			}
			const double TieDrop = FMath::Lerp(Settle, LeftDrop + RightDrop - Settle, Reach / (2. * Across.Size()));
			const FVector Top = Wall + Inward * Reach - Up * (TieDrop + Depth - .085);
			const double Thickness = Joint.FRandRange(.14, .20);
			const FVector Centering = Direction * (.01 - Thickness * .5);
			Place(Socket + Centering, Top + Centering, Direction, bLong ? .19 : .145, Thickness);
		}
	};
	// Placed beams get their timber on the prop itself. Use the actual
	// position of the chosen crossbeam, including small placement offsets.
	if (bPlacedBeams)
	{
		if (!bLongCut) { return; }
		for (const FAcScenePlacement& Item : Cell.Statics)
		{
			if (Item.ModelId != AcDrudgeCitadel::CeilingBeamModel) { continue; }
			const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
			if (FVector::Dist(Local, Roof + Preferred * .394) < .40)
			{
				Brace(Roof + Direction * (Local - Roof).Dot(Direction), 0., 0., .29);
				break;
			}
		}
		return;
	}
	// On long straights match the retail pair, roughly two metres either
	// side of centre. Keep the centre span instead if a fixture occupies a seat.
	if (bLongCut)
	{
		const FVector First = Roof - Along * .394;
		const FVector Last = Roof + Along * .394;
		if (!IsBlocked(First - Across, First + Across) && !IsBlocked(Last - Across, Last + Across))
		{
			for (const FVector& Seat : {First, Last})
			{
				// Both ends rest on the wall plates, even when one side has
				// settled. Share those seats with the post and both knees.
				FRandomStream Pattern = AcMinePassageFrame::TimberPattern(Cell, Seat);
				const bool bLowLeft = Pattern.RandRange(0, 1) != 0;
				const double Fall = Pattern.FRandRange(.045, .125);
				const double LeftDrop = bLowLeft ? Fall : 0.;
				const double RightDrop = bLowLeft ? 0. : Fall;
				const double Depth = Pattern.FRandRange(.255, .32);
				const double Width = Pattern.FRandRange(.28, .36);
				const bool bBraced = (Seat - Roof).Dot(Preferred) > 0.;
				if (bBroken && !bBraced)
				{
					// Hang the longer fragment from the high plate. Its lowest
					// splinter stays above the knees, clear of a player's head.
					const FVector High = Across * (bLowLeft ? 1. : -1.);
					const double Length = Damage.FRandRange(.83, 1.07);
					const double Sag = Damage.FRandRange(.31, .49);
					Place(Seat + High, Seat + High * (1. - Length) - Up * Sag, -Up, Width, Depth, BrokenTimber);
					const FVector Stub = Seat - High - Up * Fall;
					Place(Stub, Stub + High * .32 - Up * .05, -Up, Width, Depth, BrokenTimber);
					continue;
				}
				Place(Seat - Across - Up * LeftDrop, Seat + Across - Up * RightDrop, -Up, Width, Depth);
				if (bBraced) { Brace(Seat, LeftDrop, RightDrop, Depth); }
			}
			return;
		}
	}
	if (IsBlocked(Roof - Across, Roof + Across))
	{
		return;
	}
	Place(Roof - Across, Roof + Across, -Up, .33, .29);

	// At a bend the crossbeam meets the inside bank. Turn a shorter
	// member from its middle to the opposite end plate over the open bay.
	for (const AcDungeonFeatures::FWallRun& Run : Shape.Tops)
	{
		const FVector Seat = (Run.A + Run.B) * .5;
		if (Seat.Equals(Roof + Along, .02) || Seat.Equals(Roof - Along, .02))
		{
			const FVector Start = Roof + (Seat - Roof).GetSafeNormal() * .14;
			if (!IsBlocked(Start, Seat))
			{
				Place(Start, Seat, -Up, .28, .26);
			}
			break;
		}
	}
}

TArray<FTransform> AcDungeonFrame::PassageCorners(const FAcDungeonRecipeKit& Kit, const FAcEnvCell& Cell,
	const AcDungeonFeatures::FShapeFeatures& Shape, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	using AcDungeonFeatures::FWallRun;
	TArray<FTransform> Corners;
	// Runs keep the passage on their left. Only the ending run owns the turn.
	// At an outside elbow the next face looks along this run, not back at it.
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (Portal.OtherCell == 0xffff) { continue; }
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other || !Kit.FrameBays.ContainsByPredicate([Other](const FAcDungeonFrameBay& Bay)
			{ return Bay.IsPassage() && Bay.Matches(*Other); })) { continue; }
		const AcDungeonFeatures::FShapeFeatures Adjacent = AcDungeonFeatures::Extract(*Other);
		for (const FWallRun& Run : Shape.Bases)
		{
			if (Run.Length() < .65) { continue; }
			const FVector End = Cell.AcPos + Cell.AcRot.RotateVector(Run.B);
			const FVector Along = Cell.AcRot.RotateVector((Run.B - Run.A).GetSafeNormal());
			if (!Adjacent.Bases.ContainsByPredicate([&](const FWallRun& Next)
			{
				return Next.Length() >= .65 && End.Equals(Other->AcPos + Other->AcRot.RotateVector(Next.A), .02) &&
					Along.Dot(Other->AcRot.RotateVector(FVector(Next.Inward, 0.))) > .999;
			})) { continue; }
			const FVector Facing(Run.Inward.X, -Run.Inward.Y, 0.);
			const FQuat Rotation = FRotationMatrix::MakeFromXZ(Facing, FVector::UpVector).ToQuat();
			Corners.Emplace(Rotation, Run.B * FVector(100., -100., 100.));
		}
	}
	return Corners;
}

// The cut owns the transition. Require a matching opening and a bed at the
// same elevation in the other cell, not just a familiar wall or roof finish.
static bool MeetsEarthFloor(const FAcEnvCell& Room, const FVector& Center, const FVector& Out, double Width)
{
	const FVector Local = Room.AcRot.UnrotateVector(Center - Room.AcPos);
	if (!Room.Patches.ContainsByPredicate([&](const FAcEnvCellPatch& Patch)
	{
		if (Patch.Normal.Z < .999 || !Room.Surfaces.IsValidIndex(Patch.Slot) ||
			!FMath::IsNearlyEqual(Patch.Distance, Local.Z, .02)) { return false; }
		const uint32 Surface = Room.Surfaces[Patch.Slot];
		return Surface == AcDarkChamber::FloorSurface || Surface == AcDarkChamber::OchreFloor;
	})) { return false; }
	const FVector Right = FVector::UpVector.Cross(Out);
	return Room.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Back)
	{
		if (!Back.bHasBounds || !FMath::IsNearlyEqual(Back.Min.Z, Local.Z, .02)) { return false; }
		const FVector Span = Room.AcRot.RotateVector(Back.Max - Back.Min);
		const FVector Foot = (Back.Min + Back.Max - FVector::UpVector * Span.Z) * .5;
		return Foot.Equals(Local, .02) && FMath::IsNearlyEqual(Span.Z, 3., .02) &&
			FMath::Abs(Span.Dot(Out)) < .02 && FMath::IsNearlyEqual(FMath::Abs(Span.Dot(Right)), Width, .02);
	});
}

static void FitEarthThresholds(UStaticMeshComponent& Shell, UStaticMesh& Threshold, const FAcEnvCell& Cell,
	const AcDungeonFeatures::FShapeFeatures& Shape, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TFunctionRef<void(FVector, FVector, FVector, double, double)> Place)
{
	for (const AcDungeonFeatures::FOpening& Door : Shape.Openings)
	{
		if (!Door.bResolved || Door.Kind != AcDungeonFeatures::EOpening::Side) { continue; }
		const FAcEnvCell* Room = PassageNeighbour(Cell, Door, Shape.Bounds.Min.Z, FindCell);
		const FVector Foot = (Door.JambA + Door.JambB) * .5;
		const FVector Out(-Door.Inward, 0.);
		const FVector WorldFoot = Cell.AcPos + Cell.AcRot.RotateVector(Foot);
		const FVector WorldOut = Cell.AcRot.RotateVector(Out);
		if (!Room || !MeetsEarthFloor(*Room, WorldFoot, WorldOut, Door.Width())) { continue; }

		AcMinePassageFrame::PlaceEarthThreshold(Shell, Threshold, Foot, Out, Door.Width());
		FitPassageSurround(Shell, nullptr, Cell, *Room, Door, Out, Place);
	}
}

// One shallow skin crosses the two internal portals. Only the centre
// owns it. The native room remains drawn and supplies collision and GI.
static void FitMineElbow(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, UMaterialInterface& Finish,
	UMaterialInstanceDynamic& Bank)
{
	FRandomStream Pattern = AcMinePassageFrame::TimberPattern(Cell, FVector::ZeroVector);
	FProcMeshSection Strip;
	const auto AddFold = [&](bool bOuter, double Center, int32 HalfColumns)
	{
		const double Phase = Pattern.FRandRange(0.f, 2.f * UE_PI);
		const auto Point = [bOuter, Phase](double Station, double Height)
		{
			return AcMineElbow::BankPoint(Station, Height, bOuter, Phase);
		};
		for (int32 Row = 0; Row <= 31; ++Row)
		{
			const double Height = Row * 10.;
			for (int32 Column = -HalfColumns; Column <= HalfColumns; ++Column)
			{
				const double Station = Center + Column * 6.;
				const FVector Along = (Point(Station + 3., Height) - Point(Station - 3., Height)).GetSafeNormal();
				const FVector Up = Point(Station, Height + 5.) - Point(Station, Height - 5.);
				FProcMeshVertex& Vertex = Strip.ProcVertexBuffer.AddDefaulted_GetRef();
				Vertex.Position = Point(Station, Height);
				Vertex.Normal = (bOuter ? Along.Cross(Up) : Up.Cross(Along)).GetSafeNormal();
				Vertex.Tangent = FProcMeshTangent(Along, !bOuter);
				Vertex.UV0 = FVector2D(Station, Height) / 480.;
				if (!Row || Column == -HalfColumns) { continue; }
				const uint32 D = Strip.ProcVertexBuffer.Num() - 1;
				const uint32 A = D - 2 * HalfColumns - 2;
				const uint32 B = bOuter ? D - 1 : A + 1;
				const uint32 C = bOuter ? A + 1 : D - 1;
				Strip.ProcIndexBuffer.Append({A, B, D, A, D, C});
			}
		}
	};
	AddFold(true, 0., 16);
	AddFold(false, -275., 10);
	AddFold(false, 0., 10);
	AddFold(false, 275., 10);
	FMeshDescription Description;
	if (!AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Strip, 1), Description)) { return; }
	UMaterialInstanceDynamic* Clay = UMaterialInstanceDynamic::Create(&Finish, &Shell);
	Clay->CopyParameterOverrides(&Bank);
	Clay->SetScalarParameterValue(TEXT("Strata"), 3.f);
	UMaterialInterface* Material = Clay;
	UStaticMesh* Mesh = AcHoltburgDetailMesh::Create(&Shell, AcHoltburgDetailMesh::BuildRenderData(Description, 1),
		MakeArrayView(&Material, 1), false);
	if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell,
		Mesh, EAcPresentationLighting::SourceProxy))
	{
		AcUtil::OptOutOfCameraCollision(*Addition);
	}
}

void AcDungeonFrame::Attach(const FAcDungeonRecipeKit& Kit, UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId,
	const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Shell.ComponentHasTag(DungeonFrameTag)) { return; }
	const FAcDungeonFrameBay* Bay = Kit.FrameBays.FindByPredicate([&Cell](const FAcDungeonFrameBay& Entry)
		{ return Entry.Matches(Cell); });
	if (!Bay) { return; }
	UStaticMesh* Member = Cast<UStaticMesh>(Kit.FrameMember.ResolveObject());
	UMaterialInterface* FrameFinish = Cast<UMaterialInterface>(Kit.FrameFinish.ResolveObject());
	UMaterialInterface* Finish = Cast<UMaterialInterface>(Kit.BankFinish.ResolveObject());
	if (!Member || !Finish) { return; }
	const FVector Size = Member->GetBoundingBox().GetSize();
	if (Size.GetMin() <= 0.) { return; }
	const AcDungeonFeatures::FShapeFeatures Shape = AcDungeonFeatures::Extract(Cell);
	const FAcEnvCellPatch* Slope = Bay->IsPassage() ? PassageSlope(Cell) : nullptr;
	const bool bCurve = Bay->IsPassage() && (Cell.ShapeKey >> 16) == 0x00FF;
	// One U-shaped bay has three feet, or four when the door divides the back wall.
	// Use the actual segments so the ground stays continuous across open ends and sills.
	if (Bay->IsPassage() || (!Bay->bUpper && !Shape.Bases.IsEmpty() && Shape.Bases.Num() <= 4))
	{
		UMaterialInstanceDynamic* Bank = UMaterialInstanceDynamic::Create(Finish, &Shell);
		if (Bay->IsPassage()) { Bank->SetScalarParameterValue(TEXT("Strata"), bCurve ? 2.f : 1.f); }
		if (Bay->IsPassage() && (Cell.ShapeKey >> 16) == 0x017F)
		{
			// All five parts share the reducer's local origin and roof profile.
			Bank->SetScalarParameterValue(TEXT("Reducer"), 1.f);
		}
		if (Slope)
		{
			// Mesh-local cm, with UE Y mirrored. Horizontal run extraction
			// does not include the two sloped feet, so supply their plan here.
			Bank->SetVectorParameterValue(TEXT("FloorPlane"), FLinearColor(0., Slope->Normal.Y / Slope->Normal.Z,
				AcMinePassageFrame::PassageHeight(*Slope, 0.) * 100., 0.));
			const FBox& Bounds = Bay->bSplayed && !Shape.Floors.IsEmpty() ? Shape.Floors[0].Bounds : Shape.Bounds;
			const FVector Low = Bounds.Min * 100.;
			const FVector High = Bounds.Max * 100.;
			Bank->SetVectorParameterValue(TEXT("BankFoot0"), FLinearColor(Low.X, -High.Y, Low.X, -Low.Y));
			Bank->SetVectorParameterValue(TEXT("BankFoot1"), FLinearColor(High.X, -Low.Y, High.X, -High.Y));
		}
		for (int32 Index = 0; !Slope && Index < FMath::Min(Shape.Bases.Num(), 4); ++Index)
		{
			const AcDungeonFeatures::FWallRun& Run = Shape.Bases[Index];
			Bank->SetVectorParameterValue(FName(*FString::Printf(TEXT("BankFoot%d"), Index)),
				FLinearColor(Run.A.X * 100., -Run.A.Y * 100., Run.B.X * 100., -Run.B.Y * 100.));
		}
		if (Bay->bSplayed && Cell.ShapeKey == 0x01250000)
		{
			FitMineElbow(Shell, Cell, *Finish, *Bank);
		}
		Finish = Bank;
	}
	for (const TPair<FName, int32>& Slot : Slots)
	{
		if (!Cell.Surfaces.IsValidIndex(Slot.Value)) { continue; }
		const uint32 Surface = Cell.Surfaces[Slot.Value];
		const int32 Index = Shell.GetMaterialIndex(Slot.Key);
		if (Index != INDEX_NONE && (Surface == Bay->Wall || Surface == Bay->Deck ||
			(Bay->IsPassage() && (Surface == Bay->UpperWall || Surface == Bay->Roof))))
		{
			UAcHoltburgPresentationComponent::AddSurface(Shell, Index, Finish);
		}
	}
	Shell.ComponentTags.Add(DungeonFrameTag);
	if (Bay->IsPassage() && !Bay->bSplayed)
	{
		if (UStaticMesh* Corner = Cast<UStaticMesh>(Kit.PassageCorner.ResolveObject()))
		{
			for (const FTransform& Frame : PassageCorners(Kit, Cell, Shape, FindCell))
			{
				if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell,
					Corner, EAcPresentationLighting::SourceProxy, NAME_None, Frame))
				{
					AcUtil::OptOutOfCameraCollision(*Addition);
				}
			}
		}
	}
	const bool bPlacedFrame = Cell.Statics.ContainsByPredicate([](const FAcScenePlacement& Item)
		{ return AcDungeonFrame::IsTimber(Item.ModelId); });
	const bool bPlacedBeams = Bay->IsPassage() && Cell.Statics.ContainsByPredicate([](const FAcScenePlacement& Item)
		{ return Item.ModelId == AcDrudgeCitadel::CeilingBeamModel; });
	const bool bPlacedDoor = Bay->IsPassage() && Cell.Statics.ContainsByPredicate([](const FAcScenePlacement& Item)
		{ return Item.ModelId == AcDrudgeCitadel::DoorFrameSetup; });
	if ((bPlacedFrame || bPlacedBeams || bPlacedDoor) && FrameFinish)
	{
		UAcDungeonFrameFinish::Install(Shell, *FrameFinish, bPlacedBeams ? Member : nullptr,
			bPlacedDoor ? Cast<UStaticMesh>(Kit.PassageDoorFrame.ResolveObject()) : nullptr);
	}
	if (!Bay->IsPassage() && !Bay->bUpper && !Bay->bFlatRoof)
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("%s: fitted timber bay in cell %08X"), *Kit.Name, FullCellId);
	}
	const AcMineShaft::EPart Shaft = Bay->bShaft || (Bay->bFlatRoof && Bay->bUpper)
		? AcMineShaft::Measure(Kit.FrameBays, Cell, FindCell) : AcMineShaft::EPart::None;
	const bool bShaftCap = Shaft == AcMineShaft::EPart::Cap;
	if (Bay->bFlatRoof && Bay->bUpper && !bShaftCap) { return; }
	TArray<FVector, TInlineAllocator<4>> Posts;
	const auto Place = [&](FVector Start, FVector End, FVector In, double Width, double Depth, UStaticMesh* Fragment = nullptr)
	{
		if (bPlacedFrame && !Bay->bFlatRoof && OverlapsPlacedTimber(Cell, Start, End, In, Width, Depth)) { return; }
		const FVector Mirror(1., -1., 1.);
		UStaticMesh* Timber = Fragment ? Fragment : Member;
		const FBox Bounds = Timber->GetBoundingBox();
		const FVector Scale = FVector(Depth, Width, FVector::Dist(Start, End)) * 100. / Bounds.GetSize();
		// Hold the joint axis fixed even when the two seats differ in height.
		const FQuat Rotation = FRotationMatrix::MakeFromZX((End - Start) * Mirror, In * Mirror).ToQuat();
		const FVector Center = ((Start + End) * .5 + In * (Depth * .5 - .01)) * Mirror * 100.;
		const FTransform Frame(Rotation, Center - Rotation.RotateVector(Bounds.GetCenter() * Scale), Scale);
		if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Timber,
			EAcPresentationLighting::SourceProxy, NAME_None, Frame, FrameFinish))
		{
			Addition->ComponentTags.Add(DungeonFrameTag);
			if (End.Z - Start.Z > 2. && FVector::Dist2D(Start, End) < .30)
			{
				Posts.Add(Start);
			}
			AcUtil::OptOutOfCameraCollision(*Addition);
		}
	};
	UStaticMesh* Broken = Cast<UStaticMesh>(Kit.BrokenTimber.ResolveObject());
	if (Broken && Broken->GetBoundingBox().GetSize().GetMin() <= 0.) { Broken = nullptr; }
	// Follow only solid wall feet. At a post the loose boards lie in the
	// spill instead of growing another upright against the existing frame.
	const auto FitWallSpills = [&]()
	{
		if (UStaticMesh* Scree = Cast<UStaticMesh>(Kit.BankScree.ResolveObject()))
		{
			FitBankScree(Shell, *Scree, Cell, Shape, Slope, Posts, Place,
				Cast<UStaticMesh>(Kit.GallerySpoil.ResolveObject()), Broken, Bay->IsPassage() ? 0u : FullCellId);
		}
	};
	if (Bay->bShaft || bShaftCap)
	{
		AcMineShaft::Fit(Cell, Shape, bShaftCap, Broken, Place, [&](const AcDungeonFeatures::FOpening& Door)
		{
			return FitMineOpening(Shell, Kit, Cell, Door, Shape.Bounds.Min.Z, FindCell, Place, true);
		});
		if (Shaft == AcMineShaft::EPart::Foot)
		{
			FitWallSpills();
		}
		else if (Shaft == AcMineShaft::EPart::Wall)
		{
			if (const TOptional<AcMineShaft::FCornerHoist> Hoist = AcMineShaft::CornerHoist(Kit.FrameBays, Cell, FindCell))
			{
				Hoist->Fit(Broken, Place);
			}
		}
		return;
	}
	if (Bay->IsPassage())
	{
		if (Bay->bSplayed)
		{
			AcMinePassageFrame::FitSplayedPassage(Shell, Kit, Cell, Shape, Slope, FindCell, bPlacedBeams || bPlacedDoor, Broken, Place);
			if (Slope && !Shape.Floors.IsEmpty())
			{
				if (UStaticMesh* Cleats = Cast<UStaticMesh>(Kit.RampCleats.ResolveObject()))
				{
					FitRampCleats(Shell, *Cleats, Shape.Floors[0].Bounds, *Slope);
				}
			}
			FitWallSpills();
			return;
		}
		UStaticMesh* Boards = Cast<UStaticMesh>(Kit.RetainingBoards.ResolveObject());
		const auto BackPost = [&](const FVector& Foot, const FVector& Inward, double Scale)
		{
			if (!Boards) { return false; }
			const FVector Mirror(1., -1., 1.);
			const FVector Up = Slope ? Slope->Normal : FVector::UpVector;
			const FQuat Facing = FRotationMatrix::MakeFromXZ(Inward * Mirror, Up * Mirror).ToQuat();
			const FTransform Frame(Facing, Foot * Mirror * 100., FVector(1., Scale, Scale));
			// Include the uphill overhang of the top course in the clearance.
			const FBox Bounds = Boards->GetBoundingBox().TransformBy(Frame.ToMatrixWithScale());
			const FVector Along = FVector::UpVector.Cross(Inward * Mirror);
			const double Reach = FMath::Abs(Along.Dot(Bounds.GetCenter() - Frame.GetLocation())) +
				Along.GetAbs().Dot(Bounds.GetExtent());
			if (!CanRetainBank(Cell, Foot, Inward, Reach * .01, !Slope)) { return false; }
			if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell,
				Boards, EAcPresentationLighting::SourceProxy, NAME_None, Frame))
			{
				AcUtil::OptOutOfCameraCollision(*Addition);
				return true;
			}
			return false;
		};
		if (Slope)
		{
			if (UStaticMesh* Cleats = Cast<UStaticMesh>(Kit.RampCleats.ResolveObject()))
			{
				FitRampCleats(Shell, *Cleats, Shape.Bounds, *Slope);
			}
			FitDescent(Cell, Shape.Bounds, *Slope, bPlacedBeams, BackPost, Place);
		}
		else if (bCurve)
		{
			AcMinePassageFrame::FitCurve(Cell, Shape, FindCell, bPlacedBeams || bPlacedDoor, Place);
		}
		else
		{
			const bool bContinues = Cell.Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Portal)
			{
				const FAcEnvCell* Other = Portal.OtherCell == 0xffff ? nullptr : FindCell(Portal.OtherCell);
				if (!Other) { return false; }
				if (Bay->Matches(*Other)) { return true; }
				return PassageSlope(*Other) && Kit.FrameBays.ContainsByPredicate([Other](const FAcDungeonFrameBay& Entry)
					{ return Entry.IsPassage() && Entry.Matches(*Other); });
			});
			FitPassage(Cell, Shape, bPlacedBeams, bContinues, BackPost, Broken, Place);
			if (UStaticMesh* Threshold = Cast<UStaticMesh>(Kit.EarthThreshold.ResolveObject()))
			{
				FitEarthThresholds(Shell, *Threshold, Cell, Shape, FindCell, Place);
			}
		}
		if (UStaticMesh* Scree = Cast<UStaticMesh>(Kit.BankScree.ResolveObject()))
		{
			FitBankScree(Shell, *Scree, Cell, Shape, Slope, Posts, Place);
		}
	}
	else if (Bay->bFlatRoof)
	{
		Shell.ComponentTags.Add(AcRetiredMarkers::MineGalleryTag);
		FitGallery(Shell, Cell, Shape, Kit, FindCell, !Bay->Wall, Broken, Place);
		// Leave open bays flat for server dressing such as rugs and event displays.
		// Haul wear is in the floor material, so it continues across the whole room.
		if (Bay->Wall)
		{
			if (UStaticMesh* Spoil = Cast<UStaticMesh>(Kit.GallerySpoil.ResolveObject()))
			{
				FitGallerySpoil(Shell, *Spoil, Cell, Shape);
			}
			if (UStaticMesh* Scree = Cast<UStaticMesh>(Kit.BankScree.ResolveObject()))
			{
				FitBankScree(Shell, *Scree, Cell, Shape, nullptr, {}, Place);
			}
		}
	}
	else
	{
		FitFrame(Cell, Shape, Bay->bUpper, Place);
		if (!Bay->bUpper) { FitWallSpills(); }
	}
}
