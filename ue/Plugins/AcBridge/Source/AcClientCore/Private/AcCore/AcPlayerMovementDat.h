#pragma once

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcObjectUpdate.h"
#include "AcCore/AcServerSound.h"
#include "AcDatScenery.h"
#include "AcDatScaleScript.h"
#include "AcResidentObjectCollision.h"
#include "AcTerrainAmbience.h"

#include <set>

namespace AcCore
{
	class FPlayerMovementDat final
	{
	public:
		bool Open(const std::filesystem::path& Directory);
		bool LoadBody(const FPhysicsDesc& Physics, FObjectUpdateBody& OutBody,
			float& OutHeight, FDatMotionTable& OutTable) const;
		bool LoadObjectBody(const FPhysicsDesc& Physics, FObjectUpdateBody& OutBody,
			float& OutHeight, FDatMotionTable& OutTable, uint32_t* OutDefaultAnimationId = nullptr,
			uint32_t* OutPartCount = nullptr, bool* bOutHasLights = nullptr) const;
		const FDatAnimation* FindAnimation(uint32_t Id);
		bool LoadPhysicsStateScript(uint32_t ScriptId, FDatPhysicsStateScript& OutScript) const;
		uint32_t ResolveScript(uint32_t TableId, uint32_t ScriptType, float Intensity) const;
		bool SelectSound(uint32_t TableId, uint32_t SoundType, float Roll, FDatSound& OutSound) const;
		bool CopyResidentSoundPlacements(uint32_t CellId, std::vector<FDatPlacedSound>& Out) const;
		std::vector<FTerrainAmbientPlay> TickTerrainAmbience(const FObjectPosition& Listener,
			double Now, const std::function<float()>& Draw);
		bool PrepareCell(uint32_t CellId);
		bool HasResidentCell(uint32_t CellId) const;
		void ObserveObject(uint32_t Id, const FCreateObject* Object, const FObjectPosition* Position = nullptr,
			const FMotionCursor* Cursor = nullptr);
		std::optional<FTransitionPosition> FindObjectPosition(uint32_t Id) const
		{
			return CollisionObjects.FindLivePosition(Id);
		}
		const FDatSetup* FindSetup(uint32_t Id) { return CollisionObjects.FindSetup(Id); }
		bool FlushCollisionRows(uint32_t CellId) { return CollisionObjects.Flush(CellId); }
		FObjectShadowCells FindObjectShadowCells(uint32_t Id) const { return CollisionObjects.FindLiveShadowCells(Id); }
		const FSphereTransitionWorld& GetWorld() const { return *World; }
		const FSphereTransitionWorld* GetResidentWorld() const { return World ? &*World : nullptr; }
		const FQualityTables& GetQualities() const { return Qualities; }
		bool HasManeuverTable(uint32_t Id) const
		{
			return (Id >> 24) == 0x30 && Portal.FindEntry(Id);
		}

	private:
		bool RefreshCellRecords(uint32_t Block);
		bool ReadCellRecord(uint32_t Id, std::vector<uint8_t>& OutBytes) const;
		void RequestMissingCell(uint32_t Id) const;
		void AddBlock(uint32_t Block);
		void AddBlockCells(uint32_t Block);
		void AddCell(uint32_t Id);
		void AddStaticPlacement(uint32_t CellId, uint32_t RecordId, uint32_t Index, const FDatStaticObject& Object);
		void AddBuilding(uint32_t CellId, const FDatStaticObject& Building, const std::vector<uint16_t>& Entrances);
		void AddScenery(const FDatLandBlock& Land, const std::array<bool, 64>& BuildingCells);
		const FDatSceneryScene& FindSceneryScene(uint32_t Id);

		FDatContainer Portal;
		std::map<uint32_t, FDatAnimation> Animations;
		FResidentObjectCollision CollisionObjects{Portal};
		FDatContainer Cells;
		uint64_t CellOverlayGeneration = 0;
		std::set<uint32_t> UpdatedCellRecords;
		std::array<float, 256> Heights{};
		FDatSceneryLookup SceneryLookup;
		FTerrainAmbience TerrainAmbience;
		std::map<uint32_t, FDatSceneryScene> SceneryScenes;
		FQualityTables Qualities;
		std::optional<FSphereTransitionWorld> World;
		std::optional<uint32_t> CenterBlock;
		std::vector<uint32_t> CellIds;
		std::set<uint32_t> ResidentBlocks;
		std::set<uint32_t> ResidentCells;
		std::set<uint32_t> MissingBlockInfo;
		std::map<uint32_t, std::vector<uint16_t>> CellDependencies;
		std::vector<FDatPlacedSound> ResidentSoundPlacements;
		std::set<uint32_t> Environments;
	};
}
