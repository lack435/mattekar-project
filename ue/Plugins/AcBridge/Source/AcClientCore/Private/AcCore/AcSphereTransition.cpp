#include "AcCore/AcSphereTransition.h"

#include "AcSphereTransitionSweep.h"

namespace AcCore
{
	FSphereTransitionResult FSphereTransition::Run()
	{
		using namespace TransitionGeometry;
		if (!HasCell(Current.CellId) || !Input.Target.CellId || !IsFinite(Current.Origin) ||
			!IsFinite(Input.Target.Origin) || !IsValidSphere(Input.Sphere) ||
			(Input.SecondarySphere && !IsValidSphere(*Input.SecondarySphere)) ||
			!std::isfinite(Input.StepUpHeight) || Input.StepUpHeight < 0 ||
			!std::isfinite(Input.StepDownHeight) || Input.StepDownHeight < 0)
		{
			return Result(false);
		}
		const FDatVector Offset = Subtract(Add(Input.Target.Origin,
			BlockOffset(Current.CellId, Input.Target.CellId)), Current.Origin);
		const double Length = std::sqrt(Dot(Offset, Offset));
		if (Length == 0 || (bViewer && Length <= Epsilon))
		{
			return Result(true);
		}
		const double RadiusSteps = Length / Input.Sphere.Radius;
		const double Steps = bViewer ? std::floor(RadiusSteps) + 1 : std::ceil(RadiusSteps);
		if (!std::isfinite(Steps) || Steps > std::numeric_limits<uint32_t>::max())
		{
			return Result(false);
		}
		const uint32_t Count = static_cast<uint32_t>(Steps);
		const FDatVector Increment = Scale(Offset, bViewer ? 1 / RadiusSteps : 1 / Steps);
		for (uint32_t Step = 0; Step < Count; ++Step)
		{
			const FDatVector Delta = bViewer && Step + 1 == Count ? Scale(Offset, 1 - Step / RadiusSteps) : Increment;
			const FDatVector Adjusted = AdjustOffset(Delta);
			if (!bViewer && Dot(Adjusted, Adjusted) < static_cast<double>(Epsilon) * Epsilon)
			{
				return Result(Step != 0);
			}
			const bool bWasInContact = Contact.has_value();
			Contact.reset();
			SlidingNormal.reset();
			MoveCheck(Adjusted);
			ValidateStep(Insert(ECollisionPass::Transition, 3, bWasInContact), bWasInContact);
			if (StationaryFallFrames != 0 || ((Input.bMissile || bViewer) && CollisionNormal))
			{
				break;
			}
		}
		return Result(!bViewer || bCurrentCellResolved);
	}

	FSphereTransitionResult FSphereTransition::RunPlacement()
	{
		bPlacing = true;
		if (!Input.Target.CellId || !IsFinite(Input.Target.Origin) || !IsValidSphere(Input.Sphere) ||
			(Input.SecondarySphere && !IsValidSphere(*Input.SecondarySphere)) ||
			!std::isfinite(Input.StepDownHeight) || Input.StepDownHeight < 0)
		{
			return {};
		}
		FSphereTransitionResult Unresolved{};
		const FTransitionPosition Destination = World.ResolvePlacementDestination(Input.Target, Input.Sphere.Center,
			&Unresolved.MissingDestination);
		if (!Destination.CellId)
		{
			return Unresolved;
		}
		SetCheck(Destination);
		bHitsInterior = !IsOutdoor(Destination.CellId);
		ETransitionState Initial = Insert(ECollisionPass::InitialPlacement, 3, false);
		if (Initial == ETransitionState::Adjusted || Initial == ETransitionState::Slid)
		{
			Initial = Insert(ECollisionPass::InitialPlacement, 3, false);
		}
		if (Initial != ETransitionState::Okay)
		{
			return {};
		}
		const FTransitionPosition Base = Check;
		if (!TryPlacementAt(Base, {}) && !SearchPlacement(Base))
		{
			return {};
		}
		if (Input.bAllowStepDown)
		{
			ProbePlacementSupport();
		}
		Current = Check;
		bWalkable = Contact && Contact->Plane.Normal.Z >= WalkableSlope;
		return {Current, Contact, bWalkable, true};
	}

	void FSphereTransition::ValidateStep(ETransitionState State, bool bWasInContact)
	{
		using namespace TransitionGeometry;
		bool bProgressed = false;
		if (State == ETransitionState::Okay)
		{
			bProgressed = Check.CellId != Current.CellId ||
				std::abs(static_cast<double>(Check.Origin.X) - Current.Origin.X) > Epsilon ||
				std::abs(static_cast<double>(Check.Origin.Y) - Current.Origin.Y) > Epsilon ||
				std::abs(static_cast<double>(Check.Origin.Z) - Current.Origin.Z) > Epsilon;
			Current = Check;
			bCurrentCellResolved = bCheckCellResolved;
		}
		else
		{
			if (LastContact)
			{
				bClearedVelocity = true;
				const FDatVector Center = CurrentCenterIn(LastContact->CellId);
				if (std::abs(Distance(LastContact->Plane, Center)) <
					static_cast<double>(Input.Sphere.Radius) + Epsilon)
				{
					Contact = LastContact;
					bProgressed = bWalkable;
				}
			}
			if (!CollisionNormal)
			{
				CollisionNormal = Up;
			}
		}
		SetCheck(Current);
		bCheckCellResolved = bCurrentCellResolved;
		if (CollisionNormal)
		{
			SlidingNormal = MakeSlidingNormal(*CollisionNormal);
		}
		if (Input.bGravity)
		{
			if (bProgressed)
			{
				StationaryFallFrames = 0;
			}
			else if (StationaryFallFrames < 2)
			{
				++StationaryFallFrames;
			}
			else
			{
				StationaryFallFrames = 3;
				Contact = FTransitionContact{Current.CellId, {Up, Input.Sphere.Radius - CheckCenters[0].Z}};
				if (!bWasInContact)
				{
					CollisionNormal = Up;
				}
			}
		}
		LastContact = Contact;
		bWalkable = Contact && Contact->Plane.Normal.Z >= WalkableSlope;
	}

	bool FSphereTransition::TryPlacementAt(const FTransitionPosition& Base, FDatVector Offset)
	{
		Current = Base;
		SetCheck(Base);
		MoveCheck(Offset);
		Contact.reset();
		SlidingNormal.reset();
		bHitsInterior = !IsOutdoor(Base.CellId);
		return Insert(ECollisionPass::Clearance, 3, false) == ETransitionState::Okay;
	}

	bool FSphereTransition::SearchPlacement(const FTransitionPosition& Base)
	{
		const float Radius = Input.Sphere.Radius;
		const float Reach = Radius < 0.125f ? 2.0f : 4.0f;
		const float EffectiveRadius = Radius < 0.125f ? Radius : std::max(Radius, 0.48f);
		const float RingRatio = Reach / EffectiveRadius;
		if (RingRatio < 1.0f || RingRatio >= static_cast<double>(std::numeric_limits<int32_t>::max()))
		{
			return false;
		}
		const int32_t Rings = static_cast<int32_t>(std::ceil(RingRatio));
		const float Spacing = Reach / static_cast<float>(Rings);
		const float AngularGrowth = static_cast<float>(static_cast<double>(Spacing) / EffectiveRadius * 3.1416f);
		float Distance = 0;
		float AngularSamples = 0;
		for (int32_t Ring = 0; Ring < Rings; ++Ring)
		{
			Distance += Spacing;
			AngularSamples += AngularGrowth;
			const double Samples = 2 * std::ceil(AngularSamples);
			const float HeadingStep = static_cast<float>(360 / Samples);
			for (double Index = 0; Index < Samples; ++Index)
			{
				const float Heading = static_cast<float>(Index * HeadingStep);
				const double Radians = Heading * (3.141592653589793 / 180);
				const FDatVector Offset{static_cast<float>(std::sin(Radians) * Distance),
					static_cast<float>(std::cos(Radians) * Distance), 0};
				if (TransitionGeometry::Dot(Offset, Offset) >=
					static_cast<double>(TransitionGeometry::Epsilon) * TransitionGeometry::Epsilon &&
					TryPlacementAt(Base, Offset))
				{
					return true;
				}
			}
		}
		return false;
	}

	void FSphereTransition::ProbePlacementSupport()
	{
		Current = Check;
		const float Diameter = Input.Sphere.Radius * 2;
		float Height = Input.StepDownHeight;
		if (!Input.SecondarySphere && Height > Diameter)
		{
			Height = Input.Sphere.Radius * 0.5f;
		}
		const bool bSplit = Height > Diameter;
		if (bSplit)
		{
			Height *= 0.5f;
		}
		if (!StepDown(Height, ObstructionSlope, false, false) &&
			(!bSplit || !StepDown(Height, ObstructionSlope, false, false)))
		{
			SetCheck(Current);
			Contact.reset();
		}
	}

	void FSphereTransition::AddCandidate(std::vector<uint32_t>& OutCells, uint32_t Id) const
	{
		for (const uint32_t Existing : OutCells)
		{
			if (Existing == Id)
			{
				return;
			}
		}
		if (HasCell(Id))
		{
			OutCells.push_back(Id);
		}
	}

	void FSphereTransition::AddOutdoorCandidates(std::vector<uint32_t>& OutCells) const
	{
		for (size_t Index = 0; Index < SphereCount(); ++Index)
		{
			if (!AddOutdoorSphereCells(OutCells, CheckCenters[Index], SphereAt(Index).Radius))
			{
				break;
			}
		}
	}

	bool FSphereTransition::AddOutdoorSphereCells(std::vector<uint32_t>& OutCells, FDatVector Center, float Radius) const
	{
		const double LocalX = std::floor(static_cast<double>(Center.X) / CellWidth);
		const double LocalY = std::floor(static_cast<double>(Center.Y) / CellWidth);
		const double GlobalX = static_cast<double>((Check.CellId >> 24) * 8) + LocalX;
		const double GlobalY = static_cast<double>(((Check.CellId >> 16) & 0xFF) * 8) + LocalY;
		if (!(GlobalX >= 0 && GlobalX < WorldCells && GlobalY >= 0 && GlobalY < WorldCells))
		{
			return false;
		}
		const int X = static_cast<int>(GlobalX);
		const int Y = static_cast<int>(GlobalY);
		const float RemainderX = static_cast<float>(Center.X - LocalX * CellWidth);
		const float RemainderY = static_cast<float>(Center.Y - LocalY * CellWidth);
		const float Upper = CellWidth - Radius;
		const auto Add = [&](int CellX, int CellY)
		{
			if (CellX >= 0 && CellX < WorldCells && CellY >= 0 && CellY < WorldCells)
			{
				const uint32_t UnsignedX = static_cast<uint32_t>(CellX);
				const uint32_t UnsignedY = static_cast<uint32_t>(CellY);
				const uint32_t Id = ((UnsignedX / 8) << 24) | ((UnsignedY / 8) << 16) |
					(1 + (UnsignedX % 8) * 8 + UnsignedY % 8);
				AddCandidate(OutCells, Id);
			}
		};

		const bool bNorth = Upper < RemainderY;
		const bool bSouth = RemainderY < Radius;
		Add(X, Y);
		for (const int Direction : {1, -1})
		{
			if ((Direction > 0 && Upper < RemainderX) || (Direction < 0 && RemainderX < Radius))
			{
				Add(X + Direction, Y);
				if (bNorth) { Add(X + Direction, Y + 1); }
				if (bSouth) { Add(X + Direction, Y - 1); }
			}
		}
		if (bNorth) { Add(X, Y + 1); }
		if (bSouth) { Add(X, Y - 1); }
		return true;
	}

	bool FSphereTransition::AddInteriorCandidate(std::vector<uint32_t>& OutCells, uint32_t Id) const
	{
		using namespace TransitionGeometry;
		const auto Interior = World.InteriorCells.find(Id);
		if (Interior == World.InteriorCells.end())
		{
			return false;
		}
		const FDatEnvCell& Cell = Interior->second;
		if (const FDatCellStruct* Shape = World.FindShape(Cell))
		{
			const FCellTransform Transform(Cell.Position);
			for (size_t Index = 0; Index < SphereCount(); ++Index)
			{
				if (Shape->CellBsp && OverlapsCell(Shape->CellBsp.get(), LocalSphere(Transform, Id, Index)))
				{
					AddCandidate(OutCells, Id);
					return true;
				}
			}
		}
		return false;
	}

	std::vector<uint32_t> FSphereTransition::FindCandidates()
	{
		using namespace TransitionGeometry;
		std::vector<uint32_t> Candidates;
		bool bHasOutdoor = IsOutdoor(Check.CellId);
		bHitsInterior = !bHasOutdoor;
		if (bHasOutdoor)
		{
			AddOutdoorCandidates(Candidates);
		}
		else
		{
			AddCandidate(Candidates, Check.CellId);
		}
		for (size_t Index = 0; Index < Candidates.size(); ++Index)
		{
			const uint32_t Id = Candidates[Index];
			if (IsOutdoor(Id))
			{
				const auto [First, End] = World.BuildingEntrances.equal_range(Id);
				for (auto Entrance = First; Entrance != End; ++Entrance)
				{
					bHitsInterior |= AddInteriorCandidate(Candidates, Entrance->second);
				}
				continue;
			}
			const FDatEnvCell& Cell = World.InteriorCells.at(Id);
			const FDatCellStruct* Shape = World.FindShape(Cell);
			if (!Shape)
			{
				continue;
			}
			const FCellTransform Transform(Cell.Position);
			bool bAppendOutdoor = false;
			for (const FDatCellPortal& Portal : Cell.Portals)
			{
				if (!(Portal.Flags & 4))
				{
					AddInteriorCandidate(Candidates, (Id & 0xFFFF0000) | Portal.OtherCellId);
				}
				else if (!bHasOutdoor && !bAppendOutdoor)
				{
					const auto Polygon = Shape->Polygons.find(Portal.PolygonId);
					if (Polygon != Shape->Polygons.end())
					{
						const FPolygon Face = ReadPolygon(Shape->Vertices, Polygon->second);
						for (size_t SphereIndex = 0; Face.Vertices.size() >= 3 && SphereIndex < SphereCount(); ++SphereIndex)
						{
							const FDatSphere Sphere{CheckCenterIn(Id, SphereIndex), SphereAt(SphereIndex).Radius};
							if (Transform.OverlapsPortalPlane(Face.Plane, Sphere))
							{
								bAppendOutdoor = true;
								break;
							}
						}
					}
				}
			}
			if (bAppendOutdoor)
			{
				AddOutdoorCandidates(Candidates);
				bHasOutdoor = true;
			}
		}
		return Candidates;
	}

	uint32_t FSphereTransition::SelectCell(const std::vector<uint32_t>& Candidates) const
	{
		using namespace TransitionGeometry;
		uint32_t Selected = 0;
		for (const uint32_t Id : Candidates)
		{
			const FDatVector Center = CheckCenterIn(Id);
			if (IsOutdoor(Id))
			{
				if (TerrainPlane(Id, Center))
				{
					Selected = Id;
				}
			}
			else
			{
				const FDatEnvCell& Cell = World.InteriorCells.at(Id);
				if (const FDatCellStruct* Shape = World.FindShape(Cell))
				{
					const FCellTransform Transform(Cell.Position);
					if (Shape->CellBsp && ContainsPoint(Shape->CellBsp.get(), Transform.ToLocalPoint(Center)))
					{
						return Id;
					}
				}
			}
		}
		return Selected;
	}

	FDatVector FSphereTransition::AdjustOffset(FDatVector Step)
	{
		using namespace TransitionGeometry;
		const bool bSliding = SlidingNormal && Dot(Step, *SlidingNormal) < 0;
		if (!bSliding)
		{
			SlidingNormal.reset();
		}
		if (!Contact)
		{
			return bSliding ? Subtract(Step, Scale(*SlidingNormal, Dot(Step, *SlidingNormal))) : Step;
		}

		const FDatVector Normal = Contact->Plane.Normal;
		if (bSliding)
		{
			const FDatVector Line = Cross(*SlidingNormal, Normal);
			const double Length = Dot(Line, Line);
			Step = Length > static_cast<double>(Epsilon) * Epsilon ? Scale(Line, Dot(Step, Line) / Length) :
				FDatVector{};
		}
		else
		{
			const double Along = Dot(Step, Normal);
			if (Along <= 0)
			{
				const float StoredAlong = static_cast<float>(Along);
				Step = {
					static_cast<float>(Step.X - static_cast<double>(StoredAlong) * Normal.X),
					static_cast<float>(Step.Y - static_cast<double>(StoredAlong) * Normal.Y),
					static_cast<float>(Step.Z - static_cast<double>(StoredAlong) * Normal.Z)};
			}
			else if (std::abs(Normal.Z) > Epsilon)
			{
				const double Horizontal = static_cast<double>(Step.X) * Normal.X +
					static_cast<double>(Step.Y) * Normal.Y;
				const double InverseZ = 1.0 / Normal.Z;
				Step.Z = static_cast<float>(-((Horizontal + Contact->Plane.Distance) * InverseZ) +
					Contact->Plane.Distance * InverseZ);
			}
		}
		const double Gap = Distance(Contact->Plane, CheckCenterIn(Contact->CellId));
		if (!Contact->bIsWater && Contact->CellId && Gap < static_cast<double>(Input.Sphere.Radius) - Epsilon)
		{
			const double Lift = (Input.Sphere.Radius - Gap) / Normal.Z;
			if (std::abs(Lift) < Input.Sphere.Radius)
			{
				MoveCheck({0, 0, static_cast<float>(Lift)});
			}
		}
		return Step;
	}

	std::vector<uint32_t> FSphereTransitionWorld::FindSphereCells(uint32_t HomeCell, const FDatSphere& Sphere) const
	{
		if (!IsValidSphere(Sphere))
		{
			return {};
		}
		FSphereTransitionInput Input{};
		Input.Start.CellId = HomeCell;
		Input.Sphere = Sphere;
		return FSphereTransition(*this, Input).FindShadowCells();
	}

	FSphereTransitionResult FSphereTransitionWorld::Sweep(const FSphereTransitionInput& Input) const
	{
		return FSphereTransition(*this, Input).Run();
	}

	FSphereTransitionResult FSphereTransitionWorld::SweepViewer(FTransitionPosition Pivot,
		const FTransitionPosition& Sought, uint32_t PlayerId, uint32_t DescriptionFlags) const
	{
		if (!IsOutdoor(Pivot.CellId))
		{
			const FTransitionPosition Visible = ResolvePlacementDestination(Pivot, {});
			if (Visible.CellId)
			{
				Pivot = Visible;
			}
		}
		FSphereTransitionInput Input{};
		Input.Start = Pivot;
		Input.Target = Sought;
		Input.Sphere = {{}, 0.30f};
		Input.MovingObjectId = PlayerId;
		Input.MovingDescriptionFlags = DescriptionFlags;
		Input.bAllowStepDown = false;
		return FSphereTransition(*this, Input, true).Run();
	}

	FSphereTransitionResult FSphereTransitionWorld::Place(const FSpherePlacementInput& Input) const
	{
		FSphereTransitionInput Path{};
		Path.Target = Input.Destination;
		Path.MovingObjectId = Input.MovingObjectId;
		Path.MovingDescriptionFlags = Input.MovingDescriptionFlags;
		Path.Sphere = Input.Sphere;
		Path.SecondarySphere = Input.SecondarySphere;
		Path.StepDownHeight = Input.StepDownHeight;
		Path.bAllowStepDown = Input.bAllowStepDown;
		Path.bEtherealMissile = Input.bEtherealMissile;
		Path.bAllowEntireWater = !Input.bAllowStepDown;
		return FSphereTransition(*this, Path).RunPlacement();
	}
}
