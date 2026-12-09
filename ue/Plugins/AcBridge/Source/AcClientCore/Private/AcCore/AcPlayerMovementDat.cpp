#include "AcPlayerMovementDat.h"

#include "AcCore/AcDatOverlay.h"
#include "AcDatReader.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t RegionId = 0x13000000;
	static constexpr uint32_t BlockInfoSuffix = 0xFFFE;
	static constexpr uint32_t HeightsSuffix = 0xFFFF;

	bool FPlayerMovementDat::Open(const std::filesystem::path& Directory)
	{
		CellOverlayGeneration = GetDatOverlayGeneration(EDatOverlayFile::Cell);
		UpdatedCellRecords.clear();
		std::vector<uint8_t> Bytes;
		if (!Portal.Open(Directory / "client_portal.dat") || !Cells.Open(Directory / "client_cell_1.dat") ||
			!Portal.ReadBytes(RegionId, Bytes))
		{
			return false;
		}
		FDatReader Region(Bytes.data(), Bytes.size());
		if (!ReadDatRegionHeights(Region, Heights) || !LoadQualityTables(Portal, Qualities))
		{
			return false;
		}
		std::vector<FDatAmbientProfile> AmbientProfiles;
		ReadDatSceneryLookup(Region, SceneryLookup, AmbientProfiles);
		TerrainAmbience.Load(std::move(AmbientProfiles));
		SceneryScenes.clear();
		CellIds = Cells.GetIds();
		return true;
	}

	bool FPlayerMovementDat::LoadBody(const FPhysicsDesc& Physics, FObjectUpdateBody& OutBody,
		float& OutHeight, FDatMotionTable& OutTable) const
	{
		return LoadObjectBody(Physics, OutBody, OutHeight, OutTable) && OutBody.Sphere && OutTable.Id;
	}

	bool FPlayerMovementDat::LoadObjectBody(const FPhysicsDesc& Physics, FObjectUpdateBody& OutBody,
		float& OutHeight, FDatMotionTable& OutTable, uint32_t* OutDefaultAnimationId, uint32_t* OutPartCount,
		bool* bOutHasLights) const
	{
		std::vector<uint8_t> Bytes;
		if (!std::isfinite(Physics.Scale) || Physics.Scale <= 0.0f ||
			!Physics.SetupId || !Portal.ReadBytes(Physics.SetupId, Bytes))
		{
			return false;
		}
		FDatSetup Setup{};
		if ((Physics.SetupId >> 24) != 1 && !DecodeDatSetup(Bytes.data(), Bytes.size(), Setup))
		{
			return false;
		}
		const uint32_t MotionTable = Physics.MotionTableId ? Physics.MotionTableId : Setup.DefaultMotionTableId;
		OutTable = {};
		if (MotionTable && Portal.ReadBytes(MotionTable, Bytes))
		{
			DecodeDatMotionTable(Bytes.data(), Bytes.size(), OutTable);
		}
		OutBody.Sphere = !Setup.Spheres.empty() && Setup.Spheres[0].Radius > 0.0f
			? std::optional<FDatSphere>{Setup.Spheres[0]} : std::nullopt;
		OutBody.SecondarySphere = Setup.Spheres.size() > 1 ? std::optional<FDatSphere>{Setup.Spheres[1]} : std::nullopt;
		OutBody.Scale = Physics.Scale;
		OutBody.Radius = Setup.Radius;
		OutBody.StepUpHeight = Setup.StepUpHeight;
		OutBody.StepDownHeight = Setup.StepDownHeight;
		OutBody.Friction = Physics.Friction;
		OutHeight = Setup.Height;
		if (OutDefaultAnimationId)
		{
			*OutDefaultAnimationId = Setup.DefaultAnimationId;
		}
		if (OutPartCount)
		{
			// A GfxObj stands alone as one part.
			*OutPartCount = (Physics.SetupId >> 24) == 1 ? 1u : static_cast<uint32_t>(Setup.Parts.size());
		}
		if (bOutHasLights)
		{
			*bOutHasLights = Setup.LightCount != 0;
		}
		return true;
	}

	const FDatAnimation* FPlayerMovementDat::FindAnimation(uint32_t Id)
	{
		const auto [Entry, bNew] = Animations.try_emplace(Id);
		if (bNew)
		{
			std::vector<uint8_t> Bytes;
			if (Portal.ReadBytes(Id, Bytes))
			{
				DecodeDatAnimation(Bytes.data(), Bytes.size(), Entry->second);
			}
		}
		return Entry->second.Id ? &Entry->second : nullptr;
	}

	void FPlayerMovementDat::ObserveObject(uint32_t Id, const FCreateObject* Object,
		const FObjectPosition* Position, const FMotionCursor* Cursor)
	{
		const std::vector<FDatFrame>* AnimationParts = nullptr;
		if (Object && (Object->Physics.State & ObjectPhysics::HasPhysicsBsp) && Cursor && Cursor->Frame >= 0)
		{
			const FDatAnimation* Animation = FindAnimation(Cursor->Clip.AnimationId);
			if (Animation && Cursor->Frame < static_cast<double>(Animation->Frames.size()))
			{
				AnimationParts = &Animation->Frames[static_cast<size_t>(Cursor->Frame)].Parts;
			}
		}
		CollisionObjects.UpdateLive(Id, Object, Position, AnimationParts);
	}

	bool FPlayerMovementDat::LoadPhysicsStateScript(uint32_t ScriptId, FDatPhysicsStateScript& OutScript) const
	{
		std::vector<uint8_t> Bytes;
		return ScriptId && Portal.ReadBytes(ScriptId, Bytes) &&
			DecodeDatPhysicsStateScript(Bytes.data(), Bytes.size(), OutScript);
	}

	uint32_t FPlayerMovementDat::ResolveScript(uint32_t TableId, uint32_t ScriptType, float Intensity) const
	{
		std::vector<uint8_t> Bytes;
		return TableId && Portal.ReadBytes(TableId, Bytes)
			? SelectDatPhysicsScript(Bytes.data(), Bytes.size(), ScriptType, Intensity) : 0;
	}

	bool FPlayerMovementDat::SelectSound(uint32_t TableId, uint32_t SoundType, float Roll, FDatSound& OutSound) const
	{
		std::vector<uint8_t> Bytes;
		return TableId && Portal.ReadBytes(TableId, Bytes) &&
			SelectDatSound(Bytes.data(), Bytes.size(), SoundType, Roll, OutSound);
	}

	bool FPlayerMovementDat::CopyResidentSoundPlacements(uint32_t CellId, std::vector<FDatPlacedSound>& Out) const
	{
		if (CenterBlock != (CellId & 0xFFFF0000u) || !HasResidentCell(CellId))
		{
			return false;
		}
		// Outdoors, only a room seen from outside (a building's) is heard: the fixtures of a dungeon beneath the
		// landscape play nothing to a player on the surface (#7253).
		const bool bListenerOutdoors = (CellId & 0xFFFFu) < 0x0100u;
		Out.clear();
		for (const FDatPlacedSound& Placement : ResidentSoundPlacements)
		{
			const uint32_t SourceCellId = Placement.Position.CellId;
			const bool bSourceOutdoors = (SourceCellId & 0xFFFFu) < 0x0100u;
			if (bSourceOutdoors || (bListenerOutdoors ? !World->IsEnclosedCell(SourceCellId)
				: World->IsInteriorCellVisibleFrom(CellId, SourceCellId)))
			{
				Out.push_back(Placement);
			}
		}
		return true;
	}

	std::vector<FTerrainAmbientPlay> FPlayerMovementDat::TickTerrainAmbience(const FObjectPosition& Listener,
		double Now, const std::function<float()>& Draw)
	{
		return World && HasResidentCell(Listener.CellId)
			? TerrainAmbience.Tick(SceneryLookup, *World, Heights, Portal, Listener, Now, Draw)
			: std::vector<FTerrainAmbientPlay>{};
	}

	bool FPlayerMovementDat::PrepareCell(uint32_t CellId)
	{
		const uint32_t Block = CellId & 0xFFFF0000u;
		const bool bRecordsChanged = RefreshCellRecords(Block);
		if (Block != CenterBlock || bRecordsChanged)
		{
			CenterBlock = Block;
			World.emplace(Heights);
			CollisionObjects.ChangeWorld(*World);
			ResidentBlocks.clear();
			ResidentCells.clear();
			MissingBlockInfo.clear();
			CellDependencies.clear();
			ResidentSoundPlacements.clear();
			Environments.clear();
			const int32_t CenterX = static_cast<int32_t>(Block >> 24);
			const int32_t CenterY = static_cast<int32_t>((Block >> 16) & 0xFF);
			for (int32_t X = std::max(0, CenterX - 1); X <= std::min(254, CenterX + 1); ++X)
			{
				for (int32_t Y = std::max(0, CenterY - 1); Y <= std::min(254, CenterY + 1); ++Y)
				{
					AddBlock((static_cast<uint32_t>(X) << 24) | (static_cast<uint32_t>(Y) << 16));
				}
			}
			CollisionObjects.Populate();
		}
		const uint32_t Number = CellId & 0xFFFFu;
		if (Number > 0 && Number <= 64 && !ResidentBlocks.count(Block))
		{
			RequestMissingCell(Block | HeightsSuffix);
		}
		if (MissingBlockInfo.count(Block))
		{
			const EWorldDatRequest Info = RequestWorldDatRecord(Block | BlockInfoSuffix);
			if (Number <= 64 && Info != EWorldDatRequest::Unavailable)
			{
				return false;
			}
		}
		if (Number >= 0x100u && Number < BlockInfoSuffix && !ResidentCells.count(CellId))
		{
			RequestMissingCell(CellId);
		}
		if (const auto Dependencies = CellDependencies.find(CellId); Dependencies != CellDependencies.end())
		{
			for (uint16_t Destination : Dependencies->second)
			{
				if (Destination >= 0x100u && Destination < BlockInfoSuffix && !ResidentCells.count(Block | Destination))
				{
					RequestMissingCell(Block | Destination);
				}
			}
		}
		return HasResidentCell(CellId);
	}

	bool FPlayerMovementDat::RefreshCellRecords(uint32_t Block)
	{
		if (GetDatOverlayGeneration(EDatOverlayFile::Cell) == CellOverlayGeneration)
		{
			return false;
		}
		const FDatOverlayChanges Changes = CollectDatOverlayChanges(EDatOverlayFile::Cell, CellOverlayGeneration);
		CellOverlayGeneration = Changes.Generation;
		bool bResidentChanged = false;
		for (const uint32_t Id : Changes.Ids)
		{
			UpdatedCellRecords.insert(Id);
			const int32_t DeltaX = static_cast<int32_t>(Id >> 24) - static_cast<int32_t>(Block >> 24);
			const int32_t DeltaY = static_cast<int32_t>((Id >> 16) & 0xFF) - static_cast<int32_t>((Block >> 16) & 0xFF);
			bResidentChanged |= std::abs(DeltaX) <= 1 && std::abs(DeltaY) <= 1;
		}
		return bResidentChanged;
	}

	bool FPlayerMovementDat::ReadCellRecord(uint32_t Id, std::vector<uint8_t>& OutBytes) const
	{
		return UpdatedCellRecords.count(Id)
			? ReadWorldDatOverlayRecord(Id, OutBytes) == EDatOverlayRecord::Available
			: Cells.ReadBytes(Id, OutBytes);
	}

	void FPlayerMovementDat::RequestMissingCell(uint32_t Id) const
	{
		if (UpdatedCellRecords.count(Id) || !Cells.FindEntry(Id))
		{
			RequestWorldDatRecord(Id);
		}
	}

	bool FPlayerMovementDat::HasResidentCell(uint32_t CellId) const
	{
		const uint32_t Block = CellId & 0xFFFF0000u;
		const uint32_t Number = CellId & 0xFFFFu;
		return (Number > 0 && Number <= 64 && ResidentBlocks.count(Block)) || ResidentCells.count(CellId);
	}

	void FPlayerMovementDat::AddCell(uint32_t Id)
	{
		std::vector<uint8_t> Bytes;
		FDatEnvCell Cell;
		if (!ReadCellRecord(Id, Bytes) || !DecodeDatEnvCell(Bytes.data(), Bytes.size(), Cell) || Cell.Id != Id)
		{
			return;
		}
		if (Environments.count(Cell.EnvironmentId) == 0)
		{
			FDatEnvironment Environment;
			if (!Portal.ReadBytes(Cell.EnvironmentId, Bytes) ||
				!DecodeDatEnvironment(Bytes.data(), Bytes.size(), Environment))
			{
				return;
			}
			Environments.insert(Cell.EnvironmentId);
			World->AddEnvironment(std::move(Environment));
		}
		ResidentCells.insert(Id);
		std::vector<uint16_t>& Dependencies = CellDependencies[Id];
		Dependencies = Cell.VisibleCells;
		for (const FDatCellPortal& Opening : Cell.Portals)
		{
			if ((Opening.Flags & 4u) == 0)
			{
				Dependencies.push_back(Opening.OtherCellId);
			}
		}
		for (size_t Index = 0; Index < Cell.StaticObjects.size(); ++Index)
		{
			AddStaticPlacement(Id, Id, static_cast<uint32_t>(Index), Cell.StaticObjects[Index]);
		}
		World->AddInteriorCell(std::move(Cell));
	}

	void FPlayerMovementDat::AddStaticPlacement(uint32_t CellId, uint32_t RecordId, uint32_t Index, const FDatStaticObject& Object)
	{
		CollisionObjects.AddStatic(CellId, RecordId, Index, Object);
		if (Object.Id >> 24 != 2)
		{
			return;
		}
		const FDatSetup* Setup = CollisionObjects.FindSetup(Object.Id);
		const FDatFrame& Frame = Object.Position;
		if (Setup && Setup->DefaultScriptId && std::isfinite(Frame.Origin.X) &&
			std::isfinite(Frame.Origin.Y) && std::isfinite(Frame.Origin.Z))
		{
			ResidentSoundPlacements.push_back({(static_cast<uint64_t>(RecordId) << 32) | Index,
				Setup->DefaultScriptId, Setup->DefaultSoundTableId,
				{CellId, {Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z}}});
		}
	}

	void FPlayerMovementDat::AddBuilding(uint32_t CellId, const FDatStaticObject& Building,
		const std::vector<uint16_t>& Entrances)
	{
		std::vector<uint16_t>& Dependencies = CellDependencies[CellId];
		Dependencies.insert(Dependencies.end(), Entrances.begin(), Entrances.end());
		for (uint16_t Destination : Entrances)
		{
			const uint32_t InteriorId = (CellId & 0xFFFF0000u) | Destination;
			if (ResidentCells.count(InteriorId))
			{
				World->AddBuildingEntrance(CellId, InteriorId);
			}
		}

		uint32_t Model = Building.Id;
		std::vector<uint8_t> Bytes;
		if (Model >> 24 == 2)
		{
			FDatSetup Setup;
			if (!Portal.ReadBytes(Model, Bytes) || !DecodeDatSetup(Bytes.data(), Bytes.size(), Setup) ||
				Setup.Parts.size() != 1)
			{
				return;
			}
			Model = Setup.Parts.front();
		}
		if (CollisionObjects.LoadModel(Model))
		{
			World->SetBuildingCollision(CellId, {Model, CellId, Building.Position, 1.0f});
		}
	}

	void FPlayerMovementDat::AddBlockCells(uint32_t Block)
	{
		for (auto Cell = std::lower_bound(CellIds.begin(), CellIds.end(), Block | 0x100u);
			Cell != CellIds.end() && *Cell < (Block | BlockInfoSuffix); ++Cell)
		{
			AddCell(*Cell);
		}
		for (auto Cell = UpdatedCellRecords.lower_bound(Block | 0x100u);
			Cell != UpdatedCellRecords.end() && *Cell < (Block | BlockInfoSuffix); ++Cell)
		{
			if (!Cells.FindEntry(*Cell))
			{
				AddCell(*Cell);
			}
		}
	}

	void FPlayerMovementDat::AddBlock(uint32_t Block)
	{
		std::vector<uint8_t> Bytes;
		FDatLandBlock Land;
		const bool bHasLand = ReadCellRecord(Block | HeightsSuffix, Bytes) &&
			DecodeDatLandBlock(Bytes.data(), Bytes.size(), Land) && Land.Id == (Block | HeightsSuffix);
		if (bHasLand)
		{
			ResidentBlocks.insert(Block);
			World->AddLandBlock(Land);
		}
		std::array<bool, 64> BuildingCells{};
		if (!ReadCellRecord(Block | BlockInfoSuffix, Bytes))
		{
			AddBlockCells(Block);
			if (bHasLand)
			{
				if (Land.bHasObjects && (UpdatedCellRecords.count(Block | BlockInfoSuffix) || !Cells.FindEntry(Block | BlockInfoSuffix)))
				{
					MissingBlockInfo.insert(Block);
				}
				AddScenery(Land, BuildingCells);
			}
			return;
		}
		FDatReader Reader(Bytes.data(), Bytes.size());
		Reader.Skip(8); // Record id and EnvCell count.
		const size_t StabCount = Reader.Count(32);
		for (size_t Index = 0; Index < StabCount; ++Index)
		{
			const FDatStaticObject Object{Reader.U32(), Reader.Frame()};
			const FDatVector Origin = Object.Position.Origin;
			if (bHasLand && Origin.X >= 0.0f && Origin.X < 192.0f && Origin.Y >= 0.0f && Origin.Y < 192.0f)
			{
				const uint32_t X = static_cast<uint32_t>(Origin.X / 24.0f);
				const uint32_t Y = static_cast<uint32_t>(Origin.Y / 24.0f);
				AddStaticPlacement(Block | (1u + 8u * X + Y), Block | BlockInfoSuffix,
					static_cast<uint32_t>(Index), Object);
			}
		}
		AddBlockCells(Block);
		const uint32_t BuildingFlags = Reader.U32();
		const size_t BuildingCount = Reader.Count(BuildingFlags & 0xFFFF, 40);
		for (size_t Index = 0; Index < BuildingCount && Reader.IsValid(); ++Index)
		{
			const FDatStaticObject Building{Reader.U32(), Reader.Frame()};
			Reader.Skip(4); // Leaf count.
			const size_t PortalCount = Reader.Count(8);
			std::vector<uint16_t> Entrances;
			for (size_t PortalIndex = 0; PortalIndex < PortalCount && Reader.IsValid(); ++PortalIndex)
			{
				Reader.Skip(2); // Flags.
				const uint16_t Destination = Reader.U16();
				const int16_t OppositeIndex = Reader.I16();
				Reader.Skip(Reader.Count(Reader.U16(), 2) * 2);
				Reader.Align();
				if (OppositeIndex >= 0)
				{
					Entrances.push_back(Destination);
				}
			}
			const FDatVector Origin = Building.Position.Origin;
			if (Reader.IsValid() && Origin.X >= 0.0f && Origin.X < 192.0f && Origin.Y >= 0.0f && Origin.Y < 192.0f)
			{
				const uint32_t X = static_cast<uint32_t>(Origin.X / 24.0);
				const uint32_t Y = static_cast<uint32_t>(Origin.Y / 24.0);
				const uint32_t CellIndex = 8u * X + Y;
				BuildingCells[CellIndex] = true;
				AddBuilding(Block | (1u + CellIndex), Building, Entrances);
			}
		}
		if (bHasLand && (BuildingFlags & 0x10000u) && Reader.IsValid())
		{
			const size_t RestrictionCount = Reader.Count(Reader.U32() & 0xFFFFu, 8);
			for (size_t Index = 0; Index < RestrictionCount; ++Index)
			{
				const uint32_t CellId = Reader.U32();
				const uint32_t MarkerId = Reader.U32();
				if ((CellId & 0xffff0000u) == Block)
				{
					World->AddOutdoorRestriction(CellId, MarkerId);
				}
			}
		}
		if (bHasLand)
		{
			AddScenery(Land, BuildingCells);
		}
	}

	const FDatSceneryScene& FPlayerMovementDat::FindSceneryScene(uint32_t Id)
	{
		const auto [Entry, bNew] = SceneryScenes.try_emplace(Id);
		if (bNew)
		{
			std::vector<uint8_t> Bytes;
			if (Portal.ReadBytes(Id, Bytes))
			{
				DecodeDatSceneryScene(Bytes.data(), Bytes.size(), Entry->second);
			}
		}
		return Entry->second;
	}

	void FPlayerMovementDat::AddScenery(const FDatLandBlock& Land, const std::array<bool, 64>& BuildingCells)
	{
		if (SceneryLookup.ScenesByType.empty())
		{
			return;
		}
		const std::vector<FDatSceneryPlacement> Placements = GenerateDatScenery(Land, Heights, BuildingCells,
			SceneryLookup, [this](uint32_t Id) -> const FDatSceneryScene& { return FindSceneryScene(Id); });
		for (size_t Index = 0; Index < Placements.size(); ++Index)
		{
			const FDatSceneryPlacement& Placement = Placements[Index];
			CollisionObjects.AddScenery(Placement.CellId, Land.Id, static_cast<uint32_t>(Index),
				Placement.Object, Placement.Scale);
		}
	}
}
