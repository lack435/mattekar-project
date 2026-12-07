#include "AcCore/AcSphereTransition.h"

#include "AcTransitionGeometry.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace AcCore
{
	using TransitionGeometry::ContainsTriangle;
	using TransitionGeometry::NormalizeCollisionNormal;

	enum class ETransitionState { Okay, Collided, Adjusted, Slid };
	enum class ECollisionPass { Transition, StepDown, Clearance, Walkable, InitialPlacement };
	enum class EBspCollisionSource { Environment, AttachedBuilding, ShadowObject };

	static constexpr float CellWidth = 24;
	static constexpr float BlockWidth = 192;
	static constexpr int WorldCells = 2040;
	static constexpr float WalkableSlope = 0.66417414f;
	static constexpr float ObstructionSlope = 0.0871557f;
	static constexpr FDatVector Up{0, 0, 1};

	static bool IsOutdoor(uint32_t Id)
	{
		return (Id & 0xFFFF) < 0x100;
	}

	static FDatVector BlockOffset(uint32_t From, uint32_t To)
	{
		const int FromX = static_cast<int>(From >> 24);
		const int ToX = static_cast<int>(To >> 24);
		const int FromY = static_cast<int>((From >> 16) & 0xFF);
		const int ToY = static_cast<int>((To >> 16) & 0xFF);
		return {static_cast<float>(ToX - FromX) * BlockWidth, static_cast<float>(ToY - FromY) * BlockWidth, 0};
	}

	static bool IsFinite(FDatVector Point)
	{
		return std::isfinite(Point.X) && std::isfinite(Point.Y) && std::isfinite(Point.Z);
	}

	static bool IsValidSphere(const FDatSphere& Sphere)
	{
		return IsFinite(Sphere.Center) && std::isfinite(Sphere.Radius) && Sphere.Radius > 0;
	}

	static FDatVector MakeSlidingNormal(FDatVector Normal)
	{
		return NormalizeCollisionNormal({Normal.X, Normal.Y, 0}).value_or(FDatVector{});
	}

	class FSphereTransition final
	{
	public:
		FSphereTransition(const FSphereTransitionWorld& InWorld, const FSphereTransitionInput& InInput, bool bInViewer = false)
			: World(InWorld), Input(InInput), Current(Input.Start), Contact(Input.Contact),
			  LastContact(Input.Contact ? Input.Contact : Input.LastContact), StationaryFallFrames(Input.StationaryFallFrames),
			  bWalkable(Contact && Contact->Plane.Normal.Z >= WalkableSlope), bViewer(bInViewer)
		{
			if (Input.SlidingNormal)
			{
				SlidingNormal = MakeSlidingNormal(*Input.SlidingNormal);
			}
			SetCheck(Current);
		}

		std::vector<uint32_t> FindShadowCells()
		{
			return FindCandidates();
		}

		FSphereTransitionResult Run()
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

		FSphereTransitionResult RunPlacement()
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

	private:
		void ValidateStep(ETransitionState State, bool bWasInContact)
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

		bool TryPlacementAt(const FTransitionPosition& Base, FDatVector Offset)
		{
			Current = Base;
			SetCheck(Base);
			MoveCheck(Offset);
			Contact.reset();
			SlidingNormal.reset();
			bHitsInterior = !IsOutdoor(Base.CellId);
			return Insert(ECollisionPass::Clearance, 3, false) == ETransitionState::Okay;
		}

		bool SearchPlacement(const FTransitionPosition& Base)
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

		void ProbePlacementSupport()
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

		FSphereTransitionResult Result(bool bSucceeded) const
		{
			return {Current, Contact, bWalkable, bSucceeded, CollisionNormal, bHitHouseBarrier ? std::nullopt : SlidingNormal,
				StationaryFallFrames, bClearedVelocity, {}, bMissileImpact};
		}

		bool HasCell(uint32_t Id) const
		{
			return World.HasCell(Id);
		}

		void SetCheck(const FTransitionPosition& Position)
		{
			Check = Position;
			for (size_t Index = 0; Index < SphereCount(); ++Index)
			{
				CheckCenters[Index] = TransitionGeometry::Add(Check.Origin, SphereAt(Index).Center);
			}
		}

		void MoveCheck(FDatVector Offset)
		{
			using TransitionGeometry::Add;
			Check.Origin = Add(Check.Origin, Offset);
			for (size_t Index = 0; Index < SphereCount(); ++Index)
			{
				CheckCenters[Index] = Add(CheckCenters[Index], Offset);
			}
		}

		size_t SphereCount() const
		{
			return Input.SecondarySphere ? 2 : 1;
		}

		const FDatSphere& SphereAt(size_t Index) const
		{
			return Index == 0 ? Input.Sphere : *Input.SecondarySphere;
		}

		FDatVector CheckCenterIn(uint32_t CellId, size_t Index = 0) const
		{
			return TransitionGeometry::Subtract(CheckCenters[Index], BlockOffset(Check.CellId, CellId));
		}

		FDatVector PoseCenterIn(const FTransitionPosition& Pose, uint32_t CellId, size_t Index = 0) const
		{
			using namespace TransitionGeometry;
			return Subtract(Add(Pose.Origin, SphereAt(Index).Center), BlockOffset(Pose.CellId, CellId));
		}

		FDatVector CurrentCenterIn(uint32_t CellId, size_t Index = 0) const
		{
			return PoseCenterIn(Current, CellId, Index);
		}

		FDatSphere LocalSphere(const TransitionGeometry::FCellTransform& Transform, uint32_t CellId, size_t Index) const
		{
			return {Transform.ToLocalPoint(CheckCenterIn(CellId, Index)), SphereAt(Index).Radius};
		}

		std::optional<FDatPlane> TerrainPlane(uint32_t CellId, FDatVector Point) const
		{
			const auto Block = World.LandBlocks.find(CellId >> 16);
			return Block == World.LandBlocks.end() ? std::nullopt :
				TransitionGeometry::OutdoorTerrainPlane(Block->second, World.HeightTable, CellId, Point);
		}

		void AddCandidate(std::vector<uint32_t>& OutCells, uint32_t Id) const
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

		void AddOutdoorCandidates(std::vector<uint32_t>& OutCells) const
		{
			for (size_t Index = 0; Index < SphereCount(); ++Index)
			{
				if (!AddOutdoorSphereCells(OutCells, CheckCenters[Index], SphereAt(Index).Radius))
				{
					break;
				}
			}
		}

		bool AddOutdoorSphereCells(std::vector<uint32_t>& OutCells, FDatVector Center, float Radius) const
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

		bool AddInteriorCandidate(std::vector<uint32_t>& OutCells, uint32_t Id) const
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

		std::vector<uint32_t> FindCandidates()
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

		uint32_t SelectCell(const std::vector<uint32_t>& Candidates) const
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

		FDatVector AdjustOffset(FDatVector Step)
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

		ETransitionState CollideTerrain(uint32_t Id, ECollisionPass Pass, bool bWasInContact)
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

		ETransitionState CollideBuilding(const FDatEnvCell& Cell, ECollisionPass Pass, bool bWasInContact)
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

		ETransitionState CollidePart(const FTransitionCollisionPart& Part, ECollisionPass Pass,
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

		ETransitionState CollideBsp(const TransitionGeometry::FPhysicsBsp& Shape, const FDatFrame& Frame,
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

		ETransitionState TryStepUp(FDatVector Normal)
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

		ETransitionState Slide(FDatVector Normal, size_t SphereIndex = 0)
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

		bool StepDown(float Height, float Slope, bool bStepUp, bool bWasInContact = true)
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

		bool CheckWalkableFace()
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

		ETransitionState SlideFromWalkableFace()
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

		ETransitionState SlideAtEdge(const FTransitionPosition& Saved, float Height, float Slope)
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

		ETransitionState FindLowerSupport()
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

		ETransitionState AlignPrimitiveSupport(const TransitionGeometry::FPrimitiveObstacle& Obstacle, FDatVector Relative,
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

		ETransitionState CollidePrimitive(const TransitionGeometry::FPrimitiveObstacle& Obstacle, ECollisionPass Pass,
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

		ETransitionState CollideObject(const FTransitionCollisionObject& Object, ECollisionPass Pass,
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

		ETransitionState Collide(uint32_t Id, ECollisionPass Pass, bool bWasInContact)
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
						if (Object.bMissile || (!Object.bStatic && (Input.bEtherealMissile || (Input.bMissile && Object.bEthereal))) ||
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

		void ClearSlidContact(ETransitionState State)
		{
			if (State == ETransitionState::Slid)
			{
				Contact.reset();
			}
		}

		ETransitionState Insert(ECollisionPass Pass, unsigned Limit, bool bWasInContact)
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

		struct FDeferredOverlap
		{
			FDatVector Normal{};
			bool bStepUp = false;
		};

		struct FWalkableFace
		{
			TransitionGeometry::FPolygon Polygon;
			FDatSphere Sphere{};
			FDatFrame Frame{};
			uint32_t CellId = 0;
			float Scale = 1;
		};

		const FSphereTransitionWorld& World;
		const FSphereTransitionInput& Input;
		FTransitionPosition Current{};
		FTransitionPosition Check{};
		std::array<FDatVector, 2> CheckCenters{};
		std::optional<FTransitionContact> Contact;
		std::optional<FTransitionContact> LastContact;
		std::optional<FDatVector> CollisionNormal;
		std::optional<FDatVector> SlidingNormal;
		bool bHitHouseBarrier = false; // Recheck access on the next sweep, even if the player holds the same direction.
		std::optional<FTransitionPosition> AirborneBackup;
		std::optional<FDeferredOverlap> DeferredOverlap;
		std::optional<FWalkableFace> WalkableFace;
		FDatVector AirborneNormal{};
		float ProbeDistance = 0;
		float ProbeSlope = 0;
		float ProbeFraction = 0;
		uint8_t StationaryFallFrames = 0;
		bool bWalkable = false;
		bool bViewer = false;
		bool bHitsInterior = false;
		bool bClearedVelocity = false;
		bool bMissileImpact = false;
		bool bPlacing = false;
		bool bCheckCellResolved = true;
		bool bCurrentCellResolved = true;
	};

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
