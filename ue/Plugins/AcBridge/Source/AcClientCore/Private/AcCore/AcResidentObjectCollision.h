#pragma once

#include "AcCore/AcCreateObject.h"
#include "AcCore/AcSphereTransition.h"

#include <functional>
#include <set>
#include <utility>

namespace AcCore
{
	class FDatContainer;

	// Eligibility for an ordinary, solid local mover.
	bool IsSolidResidentObject(uint32_t State);

	/** A mover the table does not hold as a live object (the local player, in its own table), with its spheres
	 *  oriented and scaled relative to Position. ObjectId 0: placed, with no body. */
	struct FResidentOccupant
	{
		uint32_t ObjectId = 0;
		FTransitionPosition Position{};
		FDatSphere Sphere{};
		std::optional<FDatSphere> SecondarySphere;
	};

	void RemoveResidentShadow(std::vector<uint64_t>& Shadows, uint64_t Id);
	std::vector<FDatSphere> BuildPrimitiveShadowSpheres(const FDatSetup& Setup, const FDatFrame& Frame,
		bool bScenery, bool bUseSortingSphere);

	class FResidentObjectCollision final
	{
	public:
		explicit FResidentObjectCollision(const FDatContainer& InPortal) : Portal(InPortal) {}

		void ChangeWorld(FSphereTransitionWorld& World);
		void AddStatic(uint32_t CellId, uint32_t RecordId, uint32_t Index, const FDatStaticObject& Object);
		void AddScenery(uint32_t CellId, uint32_t RecordId, uint32_t Index, const FDatStaticObject& Object,
			float Scale);
		void UpdateLive(uint32_t Id, const FCreateObject* Object, const FObjectPosition* Position = nullptr,
			const std::vector<FDatFrame>* AnimationParts = nullptr);
		/** Read the models UpdateLive would for this object. */
		void PrepareLive(const FCreateObject& Object);
		std::optional<FTransitionPosition> FindLivePosition(uint32_t Id) const;
		FObjectShadowCells FindLiveShadowCells(uint32_t Id) const;
		/** #9103: the live objects held passable until whatever stands in them is clear, in id order. */
		void CopyHeldEthereal(std::vector<uint32_t>& Out) const { Out.assign(EtherealChecks.begin(), EtherealChecks.end()); }
		const FDatSetup* FindSetup(uint32_t Id);
		void Populate();
		/** #9103: a mover that also keeps a closing object passable while it stands in it, asked for each time a
		 *  closing object is checked. While it answers nothing (its body is not known yet) closing objects stay
		 *  passable. */
		void SetOccupant(std::function<std::optional<FResidentOccupant>()> InFindOccupant)
		{
			FindOccupant = std::move(InFindOccupant);
		}
		bool Flush(uint32_t WatchCell = 0);
		bool LoadModel(uint32_t Id);

	private:
		struct FSource
		{
			uint32_t ModelId = 0;
			uint32_t CellId = 0;
			FDatFrame Position{};
			uint32_t Placement = 0;
			float Scale = 1;
			uint32_t State = 0;
			uint16_t Instance = 0;
			uint32_t DescriptionFlags = 0;
			std::vector<std::pair<uint8_t, uint32_t>> PartChanges;
			bool bScenery = false;
			bool bIsCreature = false;
			// Immutable parts owned by the movement DAT cache.
			const std::vector<FDatFrame>* AnimationParts = nullptr;

			const std::vector<FDatFrame>* FindPlacement(const FDatSetup& Setup) const;
			FDatFrame MakePartFrame(size_t Index, const std::vector<FDatFrame>* Placement) const;
			bool IsSamePlacement(const FSource& Other) const;
		};

		struct FLive
		{
			FSource Source;
			uint64_t Order = 0;
		};

		struct FShadow
		{
			FTransitionCollisionObject Collision;
			std::vector<uint32_t> Cells;
			std::vector<size_t> PartSlots;
			bool bSolid = false;
		};

		struct FModel
		{
			bool bHasBsp = false;
			FDatSphere PhysicsBounds{};
		};

		void AddStaticSource(uint32_t RecordId, uint32_t Index, FSource Source);
		void Install(uint64_t Key, const FSource& Source, bool bStatic, bool bMoved);
		void RefreshPartFrames(uint64_t Key, const FSource& Source);
		void Remove(uint64_t Key);
		bool IsOccupied(uint64_t Key, const std::optional<FResidentOccupant>& Occupant);
		void SettleEtherealChecks();

		const FDatContainer& Portal;
		FSphereTransitionWorld* World = nullptr;
		std::map<uint32_t, FDatSetup> Setups;
		std::map<uint32_t, FModel> Models;
		std::map<uint32_t, FLive> Live;
		std::vector<std::pair<uint64_t, FSource>> Stabs;
		std::map<uint64_t, FShadow> Shadows;
		std::map<uint32_t, std::vector<uint64_t>> CellShadows;
		std::map<uint32_t, std::vector<uint64_t>> PreviousShadows;
		std::set<uint32_t> DirtyCells;
		std::set<uint32_t> AnimatedCells;
		// #9103: live objects that turned solid while something stood in them. Retail keeps such an object ethereal
		// (its CHECK_ETHEREAL transient state) and tries again each update until the way is clear.
		std::set<uint32_t> EtherealChecks;
		std::function<std::optional<FResidentOccupant>()> FindOccupant;
		uint64_t NextOrder = 0;
		bool bPopulated = false;
	};
}
