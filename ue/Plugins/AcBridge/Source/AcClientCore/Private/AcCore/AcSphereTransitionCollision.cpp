// FSphereTransition: collision against terrain, buildings, BSP, primitives and objects; stepping up and down,
// sliding, and the insertion loop that drives them.
#include "AcCore/AcSphereTransition.h"

#include "AcSphereTransitionSweep.h"

namespace AcCore
{
	ETransitionState FSphereTransition::CollideTerrain(uint32_t Id, ECollisionPass Pass, bool bWasInContact)
	{
		using TransitionGeometry::Epsilon;
		const FDatVector Center = CheckCenterIn(Id);
		const std::optional<FDatPlane> Plane = TerrainPlane(Id, Center);
		if (!Plane)
		{
			return ETransitionState::Okay;
		}
		const TransitionGeometry::FTerrainWater Water = TransitionGeometry::TerrainWater(World.LandBlocks.at(Id >> 16), Id, Center);
		if (Water.bWholeBlockWet && !Input.bAllowEntireWater)
		{
			return ETransitionState::Collided;
		}
		const FDatVector Normal = Plane->Normal;
		const double Low = static_cast<double>(Center.Z) - Input.Sphere.Radius;
		const double Gap = Low * Normal.Z + static_cast<double>(Center.Y) * Normal.Y +
			static_cast<double>(Center.X) * Normal.X + Plane->Distance + Water.Depth;
		if (Gap > Epsilon)
		{
			return ETransitionState::Okay;
		}
		if (Pass == ECollisionPass::Walkable && Gap < -Epsilon)
		{
			return ETransitionState::Collided;
		}
		if (Pass != ECollisionPass::StepDown && bWalkable && Plane->Normal.Z < WalkableSlope)
		{
			if (!bWasInContact)
			{
				CollisionNormal = Plane->Normal;
			}
			return ETransitionState::Okay;
		}
		if (Pass == ECollisionPass::Clearance && !bPlacing && Gap < -Epsilon)
		{
			return ETransitionState::Collided;
		}
		Contact = FTransitionContact{Id, *Plane, Water.bWet};
		if (!bWasInContact && Pass == ECollisionPass::Transition)
		{
			CollisionNormal = Plane->Normal;
			bMissileImpact |= Input.bMissile;
		}
		if (Gap >= -Epsilon)
		{
			return ETransitionState::Okay;
		}
		const double Lift = -Gap / Plane->Normal.Z;
		if (Pass == ECollisionPass::StepDown)
		{
			const double Fraction = ProbeFraction - Lift / ProbeDistance;
			if (!(Fraction < ProbeFraction && Fraction >= -0.1))
			{
				return ETransitionState::Collided;
			}
			ProbeFraction = static_cast<float>(Fraction);
		}
		MoveCheck({0, 0, static_cast<float>(Lift)});
		return ETransitionState::Adjusted;
	}

	ETransitionState FSphereTransition::CollideBuilding(const FDatEnvCell& Cell, ECollisionPass Pass, bool bWasInContact)
	{
		using namespace TransitionGeometry;
		const FDatCellStruct* Shape = World.FindShape(Cell);
		if (!Shape || !Shape->PhysicsBsp)
		{
			return ETransitionState::Okay;
		}
		return CollideBsp({*Shape->PhysicsBsp, Shape->Vertices, Shape->PhysicsPolygons},
			Cell.Position, Cell.Id, 1, Pass, bWasInContact, EBspCollisionSource::Environment);
	}

	ETransitionState FSphereTransition::CollidePart(const FTransitionCollisionPart& Part, ECollisionPass Pass,
		bool bWasInContact, EBspCollisionSource Source)
	{
		const auto Object = World.GfxObjects.find(Part.GfxObjId);
		if (Object == World.GfxObjects.end() || !Object->second.PhysicsBsp ||
			!std::isfinite(Part.Scale) || Part.Scale <= 0)
		{
			return ETransitionState::Okay;
		}
		const FDatGfxObj& Shape = Object->second;
		return CollideBsp({*Shape.PhysicsBsp, Shape.Vertices, Shape.PhysicsPolygons},
			Part.Position, Part.CellId, Part.Scale, Pass, bWasInContact, Source);
	}

	ETransitionState FSphereTransition::CollideBsp(const TransitionGeometry::FPhysicsBsp& Shape, const FDatFrame& Frame,
		uint32_t CellId, float PartScale, ECollisionPass Pass, bool bWasInContact,
		EBspCollisionSource Source)
	{
		using namespace TransitionGeometry;
		const FCellTransform Transform(Frame);
		const float InverseScale = 1.0f / PartScale;
		const auto ToPartSphere = [&](size_t Index)
		{
			// Rebuild from the pose. Cell discovery advances a separately rounded sphere cache.
			const FDatVector Center = Transform.ToLocalPoint(PoseCenterIn(Check, CellId, Index));
			return FDatSphere{Scale(Center, InverseScale), SphereAt(Index).Radius * InverseScale};
		};
		FDatSphere Sphere = ToPartSphere(0);
		const std::optional<FDatSphere> Secondary = Input.SecondarySphere ?
			std::optional<FDatSphere>(ToPartSphere(1)) : std::nullopt;
		if (Source != EBspCollisionSource::Environment && Shape.Root.Sphere && !SpheresOverlap(*Shape.Root.Sphere, Sphere) &&
			(!Secondary || !SpheresOverlap(*Shape.Root.Sphere, *Secondary)))
		{
			return ETransitionState::Okay;
		}
		if (Pass == ECollisionPass::Clearance)
		{
			const bool bCheckSolid = Source != EBspCollisionSource::AttachedBuilding || !bHitsInterior;
			const bool bBlocked = IntersectsSolid(Shape, Sphere, bCheckSolid) ||
				(Secondary && IntersectsSolid(Shape, *Secondary, bCheckSolid));
			return bBlocked ? ETransitionState::Collided : ETransitionState::Okay;
		}
		if (Pass == ECollisionPass::InitialPlacement)
		{
			const bool bCheckSolid = Source != EBspCollisionSource::AttachedBuilding || !bHitsInterior;
			FDatVector Adjustment{};
			if (!TryClearPlacement(Shape, Sphere, Secondary, bCheckSolid, Adjustment))
			{
				return ETransitionState::Collided;
			}
			if (Dot(Adjustment, Adjustment) == 0)
			{
				return ETransitionState::Okay;
			}
			MoveCheck(Scale(Transform.ToBlockVector(Adjustment), PartScale));
			return ETransitionState::Adjusted;
		}
		const FDatVector OriginalCenter = Sphere.Center;
		const FDatVector LocalUp = Transform.ToLocalVector(Up);
		if (Pass == ECollisionPass::Walkable)
		{
			return IsBspWalkable(Shape, Sphere, LocalUp, ProbeSlope) ?
				ETransitionState::Collided : ETransitionState::Okay;
		}
		const FDatVector CurrentCenter = Scale(Transform.ToLocalPoint(CurrentCenterIn(CellId)), InverseScale);
		const FDatVector Motion = Subtract(Sphere.Center, CurrentCenter);
		if (Pass == ECollisionPass::StepDown || AirborneBackup)
		{
			const bool bDescending = Pass == ECollisionPass::StepDown;
			const FDatVector Displacement = bDescending ?
				Scale(LocalUp, -ProbeDistance * ProbeFraction * InverseScale) : Motion;
			const float Allowance = bDescending ? ProbeSlope : ObstructionSlope;
			std::optional<FPolygon> Floor = FindWalkable(Shape, Sphere, Displacement, LocalUp, Allowance, ProbeFraction);
			if (Floor)
			{
				MoveCheck(Scale(Transform.ToBlockVector(Subtract(Sphere.Center, OriginalCenter)), PartScale));
				FDatPlane Plane = Transform.ToBlockPlane(Floor->Plane);
				Plane.Distance = static_cast<float>(Plane.Distance -
					Dot(Plane.Normal, BlockOffset(Check.CellId, CellId)));
				Plane.Distance *= PartScale;
				Contact = FTransitionContact{Check.CellId, Plane};
				if (Input.bAvoidCliffs)
				{
					WalkableFace = FWalkableFace{std::move(*Floor), Sphere, Frame, CellId, PartScale};
				}
				return ETransitionState::Adjusted;
			}
			return ETransitionState::Okay;
		}

		const FSpherePolygonHit PrimaryHit = FindCollision(Shape, Sphere, Motion);
		if (bViewer)
		{
			// Retail perfect clip admits an overlapping polygon even without a forward hit.
			if (!PrimaryHit.Plane)
			{
				return ETransitionState::Okay;
			}
			const std::optional<FDatVector> Clipped = ClipViewerSphere(Shape, Sphere, CurrentCenter, *PrimaryHit.Plane);
			if (!Clipped)
			{
				return ETransitionState::Collided;
			}
			CollisionNormal = Transform.ToBlockVector(PrimaryHit.Plane->Normal);
			MoveCheck(Scale(Transform.ToBlockVector(Subtract(*Clipped, Sphere.Center)), PartScale));
			return ETransitionState::Adjusted;
		}
		if (Input.bMissile && !bWasInContact)
		{
			if (!PrimaryHit.Plane)
			{
				return ETransitionState::Okay;
			}
			CollisionNormal = Transform.ToBlockVector(PrimaryHit.Plane->Normal);
			bMissileImpact |= Source != EBspCollisionSource::ShadowObject;
			return ETransitionState::Collided;
		}
		if (bWasInContact && PrimaryHit.bForward)
		{
			return TryStepUp(Transform.ToBlockVector(PrimaryHit.Plane->Normal));
		}
		if (!bWasInContact && PrimaryHit.Plane)
		{
			AirborneBackup = Check;
			AirborneNormal = Transform.ToBlockVector(PrimaryHit.Plane->Normal);
			ProbeFraction = 1;
			return ETransitionState::Adjusted;
		}
		if (!Secondary)
		{
			return ETransitionState::Okay;
		}

		const FSpherePolygonHit SecondaryHit = FindCollision(Shape, *Secondary, Motion);
		if (SecondaryHit.Plane)
		{
			const FDatVector Normal = Transform.ToBlockVector(SecondaryHit.Plane->Normal);
			if (!bWasInContact)
			{
				CollisionNormal = Normal;
				return ETransitionState::Collided;
			}
			if (SecondaryHit.bForward)
			{
				return Slide(Normal);
			}
			DeferredOverlap = FDeferredOverlap{Scale(Normal, -1), false};
		}
		else if (PrimaryHit.Plane)
		{
			DeferredOverlap = FDeferredOverlap{Scale(Transform.ToBlockVector(PrimaryHit.Plane->Normal), -1), true};
		}
		return ETransitionState::Okay;
	}

	ETransitionState FSphereTransition::TryStepUp(FDatVector Normal)
	{
		const FTransitionPosition Saved = Check;
		Contact.reset();
		const float Height = bWalkable ? Input.StepUpHeight : 0.04f;
		const float Slope = bWalkable ? WalkableSlope : ObstructionSlope;
		if (StepDown(Height, Slope, true))
		{
			return ETransitionState::Okay;
		}
		SetCheck(Saved);
		Contact.reset();
		return Slide(Normal);
	}

	ETransitionState FSphereTransition::Slide(FDatVector Normal, size_t SphereIndex)
	{
		using namespace TransitionGeometry;
		CollisionNormal = Normal;
		const FDatVector Motion = Subtract(CheckCenters[SphereIndex], CurrentCenterIn(Check.CellId, SphereIndex));
		if (Normal.X == 0 && Normal.Y == 0 && Normal.Z == 0)
		{
			MoveCheck(Scale(Motion, -0.5));
			return ETransitionState::Adjusted;
		}
		const FDatVector GroundNormal = Contact ? Contact->Plane.Normal :
			(LastContact ? LastContact->Plane.Normal : Up);
		const FDatVector Line = Cross(Normal, GroundNormal);
		const double Length = Dot(Line, Line);
		if (Length >= Epsilon)
		{
			const FDatVector Projected = Scale(Line, Dot(Motion, Line) / Length);
			if (Dot(Projected, Projected) < Epsilon)
			{
				return ETransitionState::Collided;
			}
			MoveCheck(Subtract(Projected, Motion));
		}
		else
		{
			if (Dot(GroundNormal, Normal) < 0)
			{
				const double Movement = std::sqrt(Dot(Motion, Motion));
				if (Movement > Epsilon)
				{
					CollisionNormal = Scale(Motion, -1 / Movement);
				}
				return ETransitionState::Collided;
			}
			MoveCheck(Scale(Normal, -Dot(Motion, Normal)));
		}
		return ETransitionState::Slid;
	}

	bool FSphereTransition::StepDown(float Height, float Slope, bool bStepUp, bool bWasInContact)
	{
		DeferredOverlap.reset();
		ProbeDistance = Height;
		ProbeSlope = Slope;
		ProbeFraction = 1;
		if (!bStepUp)
		{
			MoveCheck({0, 0, -Height});
		}
		if (Insert(ECollisionPass::StepDown, 5, bWasInContact) != ETransitionState::Okay ||
			!Contact || Contact->Plane.Normal.Z < Slope)
		{
			return false;
		}
		if (Input.bAvoidCliffs && bWalkable && !bStepUp && WalkableFace && !CheckWalkableFace())
		{
			return false;
		}
		return Insert(ECollisionPass::Clearance, 1, bWasInContact) == ETransitionState::Okay;
	}

	bool FSphereTransition::CheckWalkableFace()
	{
		using namespace TransitionGeometry;
		const FCellTransform Transform(WalkableFace->Frame);
		WalkableFace->Sphere.Radius *= 0.5f;
		if (OverlapsWalkablePolygon(WalkableFace->Polygon, WalkableFace->Sphere, Transform.ToLocalVector(Up)))
		{
			return true;
		}
		float Distance = Input.StepDownHeight;
		if (Distance > 2 * Input.Sphere.Radius)
		{
			Distance = (Input.SecondarySphere ? Distance : Input.Sphere.Radius) * 0.5f;
		}
		const FTransitionPosition Saved = Check;
		MoveCheck({0, 0, -Distance});
		const bool bSupported = Insert(ECollisionPass::Walkable, 1, true) != ETransitionState::Okay;
		SetCheck(Saved);
		return bSupported;
	}

	ETransitionState FSphereTransition::SlideFromWalkableFace()
	{
		using namespace TransitionGeometry;
		const FWalkableFace Face = std::move(*WalkableFace);
		WalkableFace.reset();
		const FCellTransform Transform(Face.Frame);
		const std::optional<FDatVector> Edge =
			FindCrossedEdge(Face.Polygon, Face.Sphere.Center, Transform.ToLocalVector(Up));
		if (!Edge)
		{
			return ETransitionState::Collided;
		}
		const FDatVector Normal = Transform.ToBlockVector(*Edge);
		const FDatVector Motion = Subtract(CheckCenters[0], CurrentCenterIn(Check.CellId));
		return Slide(Dot(Motion, Normal) > 0 ? Scale(Normal, -1) : Normal);
	}

	ETransitionState FSphereTransition::SlideAtEdge(const FTransitionPosition& Saved, float Height, float Slope)
	{
		using namespace TransitionGeometry;
		const std::optional<FTransitionContact> FailedContact = Contact;
		SetCheck(Saved);
		Contact.reset();
		if (!Input.bAvoidCliffs || !bWalkable)
		{
			WalkableFace.reset();
			return ETransitionState::Okay;
		}
		if (FailedContact && FailedContact->Plane.Normal.Z < Slope && LastContact)
		{
			WalkableFace.reset();
			const FDatVector Side = Cross(Up, Cross(FailedContact->Plane.Normal, LastContact->Plane.Normal));
			if (const std::optional<FDatVector> Normal = NormalizeCollisionNormal(Side))
			{
				const double Drift = Dot(Subtract(CheckCenters[0], CurrentCenterIn(Check.CellId)), *Normal);
				MoveCheck(Scale(*Normal, -std::abs(Drift)));
				CollisionNormal = Drift > 0 ? Scale(*Normal, -1) : *Normal;
				return ETransitionState::Adjusted;
			}
			return ETransitionState::Okay;
		}
		if (WalkableFace)
		{
			return SlideFromWalkableFace();
		}
		if (FailedContact)
		{
			return ETransitionState::Okay;
		}
		MoveCheck(Subtract(CurrentCenterIn(Check.CellId), CheckCenters[0]));
		StepDown(Height, Slope, false);
		SetCheck(Saved);
		Contact.reset();
		if (!WalkableFace)
		{
			return ETransitionState::Collided;
		}
		const FCellTransform Transform(WalkableFace->Frame);
		const FDatSphere Sphere = LocalSphere(Transform, WalkableFace->CellId, 0);
		WalkableFace->Sphere = {Scale(Sphere.Center, 1.0f / WalkableFace->Scale), Sphere.Radius / WalkableFace->Scale};
		return SlideFromWalkableFace();
	}

	ETransitionState FSphereTransition::FindLowerSupport()
	{
		const FTransitionPosition Saved = Check;
		const float Height = bWalkable ? Input.StepDownHeight : 0.04f;
		const float Slope = bWalkable ? WalkableSlope : ObstructionSlope;
		const float Radius = Input.Sphere.Radius;
		bool bFound = false;
		float ProbeHeight = Height;
		if (Height <= 2 * Radius)
		{
			bFound = StepDown(Height, Slope, false);
		}
		else if (Input.SecondarySphere)
		{
			ProbeHeight = Height * 0.5f;
			bFound = StepDown(ProbeHeight, Slope, false) || StepDown(ProbeHeight, Slope, false);
		}
		else
		{
			ProbeHeight = Radius * 0.5f;
			bFound = StepDown(ProbeHeight, Slope, false);
		}
		return bFound ? ETransitionState::Okay : SlideAtEdge(Saved, ProbeHeight, Slope);
	}

	ETransitionState FSphereTransition::AlignPrimitiveSupport(const TransitionGeometry::FPrimitiveObstacle& Obstacle, FDatVector Relative,
		float Reach, bool bStepDown)
	{
		using namespace TransitionGeometry;
		FDatVector Normal = Up;
		FDatVector Offset{};
		double Fraction = 0;
		if (bStepDown)
		{
			const float Travel = ProbeDistance * ProbeFraction;
			if (std::abs(Travel) < Epsilon)
			{
				return ETransitionState::Collided;
			}
			const double Height = Obstacle.CylinderHeight ?
				*Obstacle.CylinderHeight + Input.Sphere.Radius :
				std::sqrt(static_cast<double>(Reach) * Reach - static_cast<double>(Relative.X) * Relative.X -
					static_cast<double>(Relative.Y) * Relative.Y);
			Offset.Z = static_cast<float>(Height - Relative.Z);
			Fraction = (1 - static_cast<double>(Offset.Z) / Travel) * ProbeFraction;
			if (!Obstacle.CylinderHeight)
			{
				Normal = Scale({Relative.X, Relative.Y, static_cast<float>(Height)}, 1.0 / Reach);
			}
		}
		else
		{
			const FDatVector Reverse = Subtract(CurrentCenterIn(Check.CellId), CheckCenters[0]);
			double Time = 0;
			if (Obstacle.CylinderHeight)
			{
				if (std::abs(Reverse.Z) < Epsilon)
				{
					return ETransitionState::Collided;
				}
				Time = (static_cast<double>(*Obstacle.CylinderHeight) + Input.Sphere.Radius - Relative.Z) /
					Reverse.Z;
			}
			else
			{
				const double LengthSquared = Dot(Reverse, Reverse);
				if (LengthSquared < Epsilon)
				{
					return ETransitionState::Collided;
				}
				const double Along = -Dot(Reverse, Relative);
				const double Root = std::sqrt(Along * Along -
					(Dot(Relative, Relative) - static_cast<double>(Reach) * Reach) * LengthSquared);
				const double Exit = Along + Root;
				Time = (Exit > 1 ? Along - Root : Exit) / LengthSquared;
			}
			const double ScaleTime = Obstacle.CylinderHeight ? static_cast<float>(Time) : Time;
			Offset = Scale(Reverse, ScaleTime);
			Fraction = (1 - Time) * ProbeFraction;
			const FDatVector After = Add(Relative, Offset);
			if (Obstacle.CylinderHeight)
			{
				const float ReducedReach = Reach - Epsilon;
				if (static_cast<double>(After.X) * After.X + static_cast<double>(After.Y) * After.Y >
					static_cast<double>(ReducedReach) * ReducedReach)
				{
					return ETransitionState::Okay;
				}
			}
			else
			{
				Normal = Scale(After, 1.0 / Reach);
			}
		}
		if (!(Fraction < ProbeFraction && Fraction >= -0.1))
		{
			return ETransitionState::Collided;
		}
		if (!Obstacle.CylinderHeight && Normal.Z <= (bStepDown ? ProbeSlope : ObstructionSlope))
		{
			return ETransitionState::Okay;
		}
		FDatVector PlanePoint = Subtract(CheckCenters[0], Scale(Normal, Input.Sphere.Radius));
		if (Obstacle.CylinderHeight)
		{
			PlanePoint.Z += Offset.Z;
		}
		else if (bStepDown)
		{
			PlanePoint = Add(Obstacle.Center, Scale(Normal, Obstacle.Radius));
		}
		Contact = FTransitionContact{Check.CellId, {Normal, static_cast<float>(-Dot(Normal, PlanePoint))}, true};
		ProbeFraction = static_cast<float>(Fraction);
		MoveCheck(Offset);
		return ETransitionState::Adjusted;
	}

	ETransitionState FSphereTransition::CollidePrimitive(const TransitionGeometry::FPrimitiveObstacle& Obstacle, ECollisionPass Pass,
		bool bWasInContact)
	{
		using namespace TransitionGeometry;
		const float CombinedRadius = static_cast<float>(static_cast<double>(Obstacle.Radius) + Input.Sphere.Radius - Epsilon);
		const FDatVector Primary = Subtract(CheckCenters[0], Obstacle.Center);
		const bool bPrimary = Obstacle.Overlaps(Primary, CombinedRadius, Input.Sphere.Radius);
		FDatVector Relative = Primary;
		if (!bPrimary)
		{
			if (!Input.SecondarySphere || (Input.bMissile && !bWasInContact && Pass == ECollisionPass::Transition))
			{
				return ETransitionState::Okay;
			}
			Relative = Subtract(CheckCenters[1], Obstacle.Center);
			if (!Obstacle.Overlaps(Relative, CombinedRadius, Input.SecondarySphere->Radius))
			{
				return ETransitionState::Okay;
			}
		}
		if (Pass == ECollisionPass::Clearance || Pass == ECollisionPass::Walkable)
		{
			return ETransitionState::Collided;
		}
		const float Reach = CombinedRadius + Epsilon;
		if (Pass == ECollisionPass::StepDown || AirborneBackup)
		{
			return AlignPrimitiveSupport(Obstacle, Primary, Reach, Pass == ECollisionPass::StepDown);
		}

		const size_t SphereIndex = bPrimary ? 0 : 1;
		const FDatVector Previous = Subtract(CurrentCenterIn(Check.CellId, SphereIndex), Obstacle.Center);
		FDatVector Direction = Previous;
		if (Obstacle.CylinderHeight)
		{
			const FDatVector Radial{Previous.X, Previous.Y, 0};
			Direction = Dot(Radial, Radial) > static_cast<double>(CombinedRadius) * CombinedRadius ?
				Radial : FDatVector{0, 0, Relative.Z > Previous.Z ? -1.0f : 1.0f};
		}
		const std::optional<FDatVector> Normal = NormalizeCollisionNormal(Direction);
		if (bWasInContact)
		{
			const float Step = Obstacle.CylinderHeight ?
				*Obstacle.CylinderHeight + Input.Sphere.Radius - Primary.Z : Reach - Primary.Z;
			if (bPrimary && Step <= Input.StepUpHeight && (!Obstacle.CylinderHeight || Normal))
			{
				return TryStepUp(Obstacle.CylinderHeight ? *Normal : Direction);
			}
			return Normal ? Slide(*Normal, SphereIndex) : ETransitionState::Collided;
		}
		if (Input.bMissile || bViewer || !bPrimary || !Normal)
		{
			if (Normal)
			{
				CollisionNormal = Normal;
			}
			return ETransitionState::Collided;
		}
		AirborneBackup = Check;
		AirborneNormal = *Normal;
		ProbeFraction = 1;
		return ETransitionState::Adjusted;
	}

	ETransitionState FSphereTransition::CollideObject(const FTransitionCollisionObject& Object, ECollisionPass Pass,
		bool bWasInContact)
	{
		if (Object.bEthereal)
		{
			if (Pass == ECollisionPass::StepDown || Pass == ECollisionPass::Walkable)
			{
				return ETransitionState::Okay;
			}
			Pass = ECollisionPass::Clearance;
		}
		if (!Object.Parts.empty())
		{
			for (const FTransitionCollisionPart& Part : Object.Parts)
			{
				const ETransitionState State = CollidePart(Part, Pass, bWasInContact, EBspCollisionSource::ShadowObject);
				if (State != ETransitionState::Okay)
				{
					return State;
				}
			}
			return ETransitionState::Okay;
		}
		if (!(Object.Scale > 0) || !std::isfinite(Object.Scale))
		{
			return ETransitionState::Okay;
		}
		using namespace TransitionGeometry;
		const FCellTransform Transform(Object.Position);
		const FDatVector Origin = Subtract(Object.Position.Origin, BlockOffset(Object.CellId, Check.CellId));
		const auto ToBlockPoint = [&](FDatVector Local)
		{
			return Add(Origin, Transform.ToBlockVector(Scale(Local, Object.Scale)));
		};
		if (!Object.Cylinders.empty())
		{
			for (const FDatCylinder& Cylinder : Object.Cylinders)
			{
				const ETransitionState State = CollidePrimitive({ToBlockPoint(Cylinder.LowPoint),
					Cylinder.Radius * Object.Scale, Cylinder.Height * Object.Scale}, Pass, bWasInContact);
				if (State != ETransitionState::Okay)
				{
					return State;
				}
			}
			return ETransitionState::Okay;
		}
		if (Object.bIsCreature && (Pass == ECollisionPass::StepDown || Pass == ECollisionPass::Walkable ||
			(Pass == ECollisionPass::Transition && AirborneBackup)))
		{
			return ETransitionState::Okay;
		}
		for (const FDatSphere& Sphere : Object.Spheres)
		{
			const ETransitionState State = CollidePrimitive({ToBlockPoint(Sphere.Center),
				Sphere.Radius * Object.Scale, std::nullopt}, Pass, bWasInContact);
			if (State != ETransitionState::Okay)
			{
				return State;
			}
		}
		return ETransitionState::Okay;
	}

	bool FSphereTransition::OverlapsObject(const FTransitionCollisionObject& Object)
	{
		// The body stays where it stands: a placement-style clearance query against this one object, as solid.
		FTransitionCollisionObject Solid = Object;
		Solid.bEthereal = false;
		return CollideObject(Solid, ECollisionPass::Clearance, false) != ETransitionState::Okay;
	}

	bool FSphereTransitionWorld::OverlapsObject(const FTransitionCollisionObject& Object,
		const FTransitionPosition& Position, const FDatSphere& Sphere, const std::optional<FDatSphere>& SecondarySphere) const
	{
		if (!IsValidSphere(Sphere) || (SecondarySphere && !IsValidSphere(*SecondarySphere)))
		{
			return false;
		}
		FSphereTransitionInput Input{};
		Input.Start = Position;
		Input.Target = Position;
		Input.Sphere = Sphere;
		Input.SecondarySphere = SecondarySphere;
		FSphereTransition Transition(*this, Input);
		return Transition.OverlapsObject(Object);
	}

	bool FSphereTransitionWorld::OverlapsNonStaticObject(const FTransitionPosition& Position,
		const FDatSphere& Sphere, const std::optional<FDatSphere>& SecondarySphere, uint32_t MovingObjectId,
		uint32_t MovingDescriptionFlags) const
	{
		if (!Position.CellId || !HasCell(Position.CellId) || !IsFinite(Position.Origin) ||
			!IsValidSphere(Sphere) || (SecondarySphere && !IsValidSphere(*SecondarySphere)))
		{
			return false;
		}
		FSphereTransitionInput Input{};
		Input.Start = Position;
		Input.Target = Position;
		Input.Sphere = Sphere;
		Input.SecondarySphere = SecondarySphere;
		Input.MovingObjectId = MovingObjectId;
		Input.MovingDescriptionFlags = MovingDescriptionFlags;
		FSphereTransition Transition(*this, Input);
		for (const uint32_t CellId : Transition.FindShadowCells())
		{
			const auto Objects = CollisionObjects.find(CellId);
			if (Objects == CollisionObjects.end())
			{
				continue;
			}
			for (const FTransitionCollisionObject& Object : Objects->second)
			{
				if (Object.bStatic || Object.bMissile || Object.bEthereal ||
					(Object.ObjectId && Object.ObjectId == MovingObjectId) ||
					TransitionGeometry::CanPlayersOverlap(MovingDescriptionFlags, Object.DescriptionFlags))
				{
					continue;
				}
				if (Transition.OverlapsObject(Object))
				{
					return true;
				}
			}
		}
		return false;
	}

	ETransitionState FSphereTransition::Collide(uint32_t Id, ECollisionPass Pass, bool bWasInContact)
	{
		if (World.IsHouseEntryBlocked(Id, Current, Input, CollisionNormal))
		{
			bHitHouseBarrier = true;
			return ETransitionState::Collided;
		}
		const bool bOutdoor = IsOutdoor(Id);
		ETransitionState State = bOutdoor ? CollideTerrain(Id, Pass, bWasInContact) :
			CollideBuilding(World.InteriorCells.at(Id), Pass, bWasInContact);
		if (bOutdoor && State == ETransitionState::Okay)
		{
			const auto Building = World.BuildingCollision.find(Id);
			if (Building != World.BuildingCollision.end())
			{
				State = CollidePart(Building->second, Pass, bWasInContact, EBspCollisionSource::AttachedBuilding);
			}
		}
		if (State == ETransitionState::Okay && Pass != ECollisionPass::InitialPlacement)
		{
			const auto Objects = World.CollisionObjects.find(Id);
			if (Objects != World.CollisionObjects.end())
			{
				for (const FTransitionCollisionObject& Object : Objects->second)
				{
					if (Object.bMissile || (!Object.bStatic && (Input.bMovingEthereal || (Input.bMissile && Object.bEthereal))) ||
						(Object.ObjectId && Object.ObjectId == Input.MovingObjectId) || (Input.bIgnoreNonPlayerCreatures && IsNonPlayerCreature(Object)) ||
						TransitionGeometry::CanPlayersOverlap(Input.MovingDescriptionFlags, Object.DescriptionFlags))
					{
						continue;
					}
					State = CollideObject(Object, Pass, bWasInContact);
					if (State != ETransitionState::Okay)
					{
					bMissileImpact |= Input.bMissile && (Object.bStatic || !Object.bIgnoresCollisionReports)
						&& Pass == ECollisionPass::Transition;
						return State;
					}
				}
			}
		}
		return State;
	}

	ETransitionState FSphereTransition::Insert(ECollisionPass Pass, unsigned Limit, bool bWasInContact)
	{
		using namespace TransitionGeometry;
		if (!bCheckCellResolved)
		{
			return ETransitionState::Okay;
		}
		ETransitionState State = ETransitionState::Collided;
		const unsigned Attempts = Pass == ECollisionPass::InitialPlacement ? 1 : Limit;
		for (unsigned Attempt = 0; Attempt < Attempts; ++Attempt)
		{
			for (unsigned CellAttempt = 0; CellAttempt < Limit; ++CellAttempt)
			{
				State = Collide(Check.CellId, Pass, bWasInContact);
				ClearSlidContact(State);
				if (State == ETransitionState::Okay || State == ETransitionState::Collided)
				{
					break;
				}
			}
			if (State == ETransitionState::Collided)
			{
				break;
			}
			if (State != ETransitionState::Okay)
			{
				continue;
			}
			const std::vector<uint32_t> Candidates = FindCandidates();
			const uint32_t Selected = SelectCell(Candidates);
			for (const uint32_t Id : Candidates)
			{
				if (Id != Check.CellId)
				{
					State = Collide(Id, Pass, bWasInContact);
					ClearSlidContact(State);
					if (State != ETransitionState::Okay)
					{
						DeferredOverlap.reset();
						break;
					}
				}
			}
			if (State == ETransitionState::Collided)
			{
				return ETransitionState::Collided;
			}
			if (State != ETransitionState::Okay)
			{
				continue;
			}
			if (!Selected)
			{
				if (Pass != ECollisionPass::Transition)
				{
					return ETransitionState::Collided;
				}
				bCheckCellResolved = false;
			}
			else
			{
				MoveCheck(BlockOffset(Selected, Check.CellId));
				Check.CellId = Selected;
				bCheckCellResolved = true;
			}
			if (Pass == ECollisionPass::Transition)
			{
				if (AirborneBackup)
				{
					const FTransitionPosition Saved = *AirborneBackup;
					AirborneBackup.reset();
					if (!Contact || Insert(ECollisionPass::Clearance, Limit, false) != ETransitionState::Okay)
					{
						SetCheck(Saved);
						Contact.reset();
						if (LastContact)
						{
							bClearedVelocity = true;
							LastContact.reset();
						}
						else
						{
							CollisionNormal = AirborneNormal;
						}
						return ETransitionState::Collided;
					}
				}
				else if (DeferredOverlap)
				{
					const FDeferredOverlap Overlap = *DeferredOverlap;
					DeferredOverlap.reset();
					// The deferred sphere slide retries with the contact from the completed cell pass.
					State = Overlap.bStepUp ? TryStepUp(Overlap.Normal) : Slide(Overlap.Normal);
					continue;
				}
				else if (bCheckCellResolved && bWasInContact && !Contact && Input.bAllowStepDown)
				{
					State = FindLowerSupport();
					if (State == ETransitionState::Adjusted || State == ETransitionState::Slid)
					{
						continue;
					}
					return State;
				}
			}
			return ETransitionState::Okay;
		}
		AirborneBackup.reset();
		DeferredOverlap.reset();
		return State;
	}
}
