#pragma once

// FSphereTransition: one sphere sweep through the transition world. Shared by AcSphereTransition.cpp
// (running, placement, candidate cells) and AcSphereTransitionCollision.cpp (collision, stepping, sliding).

#include "AcCore/AcSphereTransition.h"

#include "AcTransitionGeometry.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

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

	inline bool IsOutdoor(uint32_t Id)
	{
		return (Id & 0xFFFF) < 0x100;
	}

	inline FDatVector BlockOffset(uint32_t From, uint32_t To)
	{
		const int FromX = static_cast<int>(From >> 24);
		const int ToX = static_cast<int>(To >> 24);
		const int FromY = static_cast<int>((From >> 16) & 0xFF);
		const int ToY = static_cast<int>((To >> 16) & 0xFF);
		return {static_cast<float>(ToX - FromX) * BlockWidth, static_cast<float>(ToY - FromY) * BlockWidth, 0};
	}

	inline bool IsFinite(FDatVector Point)
	{
		return std::isfinite(Point.X) && std::isfinite(Point.Y) && std::isfinite(Point.Z);
	}

	inline bool IsValidSphere(const FDatSphere& Sphere)
	{
		return IsFinite(Sphere.Center) && std::isfinite(Sphere.Radius) && Sphere.Radius > 0;
	}

	inline FDatVector MakeSlidingNormal(FDatVector Normal)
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

		FSphereTransitionResult Run();

		FSphereTransitionResult RunPlacement();

	private:
		void ValidateStep(ETransitionState State, bool bWasInContact);

		bool TryPlacementAt(const FTransitionPosition& Base, FDatVector Offset);

		bool SearchPlacement(const FTransitionPosition& Base);

		void ProbePlacementSupport();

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

		void AddCandidate(std::vector<uint32_t>& OutCells, uint32_t Id) const;

		void AddOutdoorCandidates(std::vector<uint32_t>& OutCells) const;

		bool AddOutdoorSphereCells(std::vector<uint32_t>& OutCells, FDatVector Center, float Radius) const;

		bool AddInteriorCandidate(std::vector<uint32_t>& OutCells, uint32_t Id) const;

		std::vector<uint32_t> FindCandidates();

		uint32_t SelectCell(const std::vector<uint32_t>& Candidates) const;

		FDatVector AdjustOffset(FDatVector Step);

		ETransitionState CollideTerrain(uint32_t Id, ECollisionPass Pass, bool bWasInContact);

		ETransitionState CollideBuilding(const FDatEnvCell& Cell, ECollisionPass Pass, bool bWasInContact);

		ETransitionState CollidePart(const FTransitionCollisionPart& Part, ECollisionPass Pass,
			bool bWasInContact, EBspCollisionSource Source);

		ETransitionState CollideBsp(const TransitionGeometry::FPhysicsBsp& Shape, const FDatFrame& Frame,
			uint32_t CellId, float PartScale, ECollisionPass Pass, bool bWasInContact,
			EBspCollisionSource Source);

		ETransitionState TryStepUp(FDatVector Normal);

		ETransitionState Slide(FDatVector Normal, size_t SphereIndex = 0);

		bool StepDown(float Height, float Slope, bool bStepUp, bool bWasInContact = true);

		bool CheckWalkableFace();

		ETransitionState SlideFromWalkableFace();

		ETransitionState SlideAtEdge(const FTransitionPosition& Saved, float Height, float Slope);

		ETransitionState FindLowerSupport();

		ETransitionState AlignPrimitiveSupport(const TransitionGeometry::FPrimitiveObstacle& Obstacle, FDatVector Relative,
			float Reach, bool bStepDown);

		ETransitionState CollidePrimitive(const TransitionGeometry::FPrimitiveObstacle& Obstacle, ECollisionPass Pass,
			bool bWasInContact);

		ETransitionState CollideObject(const FTransitionCollisionObject& Object, ECollisionPass Pass,
			bool bWasInContact);

		ETransitionState Collide(uint32_t Id, ECollisionPass Pass, bool bWasInContact);

		void ClearSlidContact(ETransitionState State)
		{
			if (State == ETransitionState::Slid)
			{
				Contact.reset();
			}
		}

		ETransitionState Insert(ECollisionPass Pass, unsigned Limit, bool bWasInContact);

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
}
