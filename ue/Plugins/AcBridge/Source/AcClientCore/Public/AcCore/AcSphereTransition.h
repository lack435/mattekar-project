#pragma once

#include "AcCore/AcPhysicsDat.h"
#include <functional>

namespace AcCore
{
	struct FObjectShadowCells
	{
		uint32_t PoseCell = 0;
		uint16_t Instance = 0;
		// Borrowed until the next update to the collision registry.
		const std::vector<uint32_t>* Cells = nullptr;
	};

	struct FTransitionPosition
	{
		uint32_t CellId = 0;
		// Metres from the origin of CellId's landblock, for both outdoor and interior cells.
		FDatVector Origin{};
	};

	struct FTransitionContact
	{
		uint32_t CellId = 0;
		FDatPlane Plane{}; // In the contact cell's landblock.
		bool bIsWater = false; // Retail also sets this for primitive support to suppress the pre-step lift.
	};

	struct FTransitionCollisionPart
	{
		uint32_t GfxObjId = 0;
		// The resolved part pose is expressed in this landblock.
		uint32_t CellId = 0;
		FDatFrame Position{};
		float Scale = 1;
	};

	struct FTransitionCollisionObject
	{
		// Primitive Setup shapes use this object pose and landblock.
		uint32_t CellId = 0;
		FDatFrame Position{};
		float Scale = 1;
		std::vector<FTransitionCollisionPart> Parts; // Supply resolved parts for BSP collision.
		std::vector<FDatCylinder> Cylinders;
		std::vector<FDatSphere> Spheres;
		bool bEthereal = false; // Static ethereal blockers use only the clearance query.
		uint32_t ObjectId = 0; // Zero for DAT scenery and other anonymous geometry.
		bool bStatic = false;
		bool bMissile = false;
		bool bIgnoresCollisionReports = false;
		uint32_t DescriptionFlags = 0;
		bool bIsCreature = false;
	};

	/** A creature that is not a player (description flag 0x8). */
	inline bool IsNonPlayerCreature(const FTransitionCollisionObject& Object)
	{
		return Object.bIsCreature && !(Object.DescriptionFlags & 0x8u);
	}

	struct FPhysicsSegment
	{
		FTransitionPosition Start{};
		FDatVector EndInStartingBlock{};
		double FirstFraction = 0;
		double LastFraction = 1;
	};

	enum class EPhysicsSegmentState : uint8_t { Unavailable, Clear, Hit };
	enum class EPhysicsHitSource : uint8_t { Terrain, Room, Building, StaticPlacement, DynamicObject };

	struct FPhysicsSegmentResult
	{
		EPhysicsSegmentState State = EPhysicsSegmentState::Unavailable;
		double Fraction = 1;
		FDatVector Normal{};
		uint32_t CellId = 0;
		EPhysicsHitSource Source = EPhysicsHitSource::Terrain;
		uint32_t ObjectId = 0;
		uint32_t ModelId = 0;
		size_t PlacementIndex = 0;
	};

	enum class EHouseEntryResult : uint8_t { Allowed, Denied, MarkerUnavailable };
	using FHouseEntryCheck = std::function<EHouseEntryResult(uint32_t, FDatVector)>;

	struct FSphereTransitionInput
	{
		FTransitionPosition Start{};
		FTransitionPosition Target{};
		// Object-relative, already oriented in the fixed upright frame of this transition.
		FDatSphere Sphere{};
		std::optional<FTransitionContact> Contact;
		float StepUpHeight = 0;
		float StepDownHeight = 0;
		bool bAllowStepDown = true;
		// The second Setup sphere, in the same frame as Sphere. Retail caps the moving body at two.
		std::optional<FDatSphere> SecondarySphere;
		bool bAllowEntireWater = false;
		bool bAvoidCliffs = false;
		std::optional<FDatVector> SlidingNormal;
		uint8_t StationaryFallFrames = 0;
		bool bGravity = false;
		// A previously committed plane that can be recovered on rollback.
		std::optional<FTransitionContact> LastContact;
		uint32_t MovingObjectId = 0;
		bool bMissile = false;
		// Retail CPhysicsObj::FindObjCollisions: an ethereal mover passes non-Static objects while Static objects stay solid.
		bool bMovingEthereal = false;
		uint32_t MovingDescriptionFlags = 0;
		// #7283 Modern creature separation: pass through creatures that are not players.
		bool bIgnoreNonPlayerCreatures = false;
		const FHouseEntryCheck* CheckHouseEntry = nullptr;
		FDatVector PreviousVelocity{};
	};

	struct FSphereTransitionResult
	{
		FTransitionPosition Position{};
		std::optional<FTransitionContact> Contact;
		bool bWalkable = false;
		bool bSucceeded = false;
		std::optional<FDatVector> CollisionNormal;
		// A valid slide can have a zero horizontal normal.
		std::optional<FDatVector> SlidingNormal;
		uint8_t StationaryFallFrames = 0;
		// Restoring a blocked step with previous contact requests a zero velocity.
		bool bClearedVelocity = false;
		// Placement only. A valid, normalized destination whose collision data is unavailable.
		std::optional<FTransitionPosition> MissingDestination{};
		bool bMissileImpact = false;
	};

	struct FSpherePlacementInput
	{
		FTransitionPosition Destination{};
		// Scaled, oriented relative to the destination origin.
		FDatSphere Sphere{{0, 0, 0.1f}, 0.1f};
		std::optional<FDatSphere> SecondarySphere;
		float StepDownHeight = 0;
		bool bAllowStepDown = true;
		uint32_t MovingObjectId = 0;
		bool bMovingEthereal = false;
		uint32_t MovingDescriptionFlags = 0;
	};

	// Resident collision data for landblocks and connected EnvCells.
	class FSphereTransitionWorld final
	{
	public:
		explicit FSphereTransitionWorld(const std::array<float, 256>& Heights) : HeightTable(Heights) {}
		void AddLandBlock(FDatLandBlock Block);
		const FDatLandBlock* FindLandBlock(uint32_t LandBlockId) const;
		/** The height of the land under an outdoor position; empty indoors and where the land is not resident. */
		std::optional<float> FindTerrainHeight(const FTransitionPosition& Position) const;
		void AddEnvironment(FDatEnvironment Environment);
		void AddInteriorCell(FDatEnvCell Cell);
		void AddOutdoorRestriction(uint32_t CellId, uint32_t MarkerId);
		bool IsEnclosedCell(uint32_t CellId) const;
		// The cells a resident enclosed cell sees (its stab list), or null for any other cell.
		const std::vector<uint16_t>* FindEnclosedVisibleCells(uint32_t CellId) const;
		bool IsInteriorCellVisibleFrom(uint32_t ViewerCellId, uint32_t SourceCellId) const;
		// Register resolved entrances in the order of the building's portal slots.
		void AddBuildingEntrance(uint32_t OutdoorCellId, uint32_t InteriorCellId);
		void AddGfxObj(FDatGfxObj Object);
		void SetBuildingCollision(uint32_t OutdoorCellId, FTransitionCollisionPart Part);
		std::vector<uint32_t> FindObjectCells(uint32_t HomeCell,
			const std::vector<FDatSphere>& BlockSpheres, const std::vector<FTransitionCollisionPart>& Parts) const;
		// Objects already eligible to collide, in the cell's shadow-list order.
		void SetCollisionObjects(uint32_t CellId, std::vector<FTransitionCollisionObject> Objects);
		const std::vector<FTransitionCollisionObject>* FindCollisionObjects(uint32_t CellId) const
		{
			const auto Found = CollisionObjects.find(CellId);
			return Found == CollisionObjects.end() ? nullptr : &Found->second;
		}
		// Query one resident cell over the original segment's interval. The caller owns portal
		// traversal, object admission, and the policy for unavailable geometry.
		AC_CORE_API FPhysicsSegmentResult TracePhysicsCell(uint32_t CellId, const FPhysicsSegment& Segment,
			const std::function<bool(const FTransitionCollisionObject&)>& IncludeObject) const;
		FSphereTransitionResult Sweep(const FSphereTransitionInput& Input) const;
		FSphereTransitionResult SweepViewer(FTransitionPosition Pivot, const FTransitionPosition& Sought,
			uint32_t PlayerId, uint32_t DescriptionFlags) const;
		FSphereTransitionResult Place(const FSpherePlacementInput& Input) const;
		// Whether a body whose spheres (oriented, relative to Position) stand at Position overlaps Object taken as
		// solid: retail CPhysicsObj::check_collision, a placement test of the body against that one object.
		bool OverlapsObject(const FTransitionCollisionObject& Object, const FTransitionPosition& Position,
			const FDatSphere& Sphere, const std::optional<FDatSphere>& SecondarySphere) const;
		// Whether a body standing at Position overlaps any non-Static solid collision object in the cells its
		// spheres touch: retail CPhysicsObj::ethereal_check_for_collisions when an ethereal mover turns solid.
		bool OverlapsNonStaticObject(const FTransitionPosition& Position, const FDatSphere& Sphere,
			const std::optional<FDatSphere>& SecondarySphere, uint32_t MovingObjectId,
			uint32_t MovingDescriptionFlags) const;
		// Resolve membership and rebase the origin without testing placement clearance.
		FTransitionPosition ResolvePlacementDestination(FTransitionPosition Position, FDatVector SphereCenter,
			std::optional<FTransitionPosition>* OutMissingDestination = nullptr) const;

	private:
		friend class FSphereTransition;

		bool HasCell(uint32_t Id) const;
		bool IsHouseEntryBlocked(uint32_t CellId, const FTransitionPosition& Current,
			const FSphereTransitionInput& Input, std::optional<FDatVector>& OutNormal) const;
		FTransitionPosition ResolveOutdoorDestination(FTransitionPosition Position,
			std::optional<FTransitionPosition>* OutMissingDestination) const;
		const FDatCellStruct* FindShape(const FDatEnvCell& Cell) const;
		std::vector<uint32_t> FindSphereCells(uint32_t HomeCell, const FDatSphere& Sphere) const;

		std::array<float, 256> HeightTable{};
		std::map<uint32_t, FDatLandBlock> LandBlocks;
		std::map<uint32_t, FDatEnvironment> Environments;
		std::map<uint32_t, FDatEnvCell> InteriorCells;
		std::map<uint32_t, uint32_t> OutdoorRestrictions;
		std::multimap<uint32_t, uint32_t> BuildingEntrances;
		std::map<uint32_t, FDatGfxObj> GfxObjects;
		std::map<uint32_t, FTransitionCollisionPart> BuildingCollision;
		std::map<uint32_t, std::vector<FTransitionCollisionObject>> CollisionObjects;
	};
}
