#include "AcResidentObjectCollision.h"
#include "AcCore/AcObjectUpdate.h"

#include "AcCore/AcDatContainer.h"
#include "AcObjectFrame.h"
#include "AcTransitionGeometry.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t Static = 0x1;
	using ObjectPhysics::Ethereal;
	using ObjectPhysics::HasPhysicsBsp;
	static constexpr uint32_t IgnoreCollisions = 0x10;
	static constexpr uint32_t ReportAsEnvironment = 0x200000;
	static constexpr uint32_t Placed = 0x65;
	static constexpr uint32_t CreatureItemType = 0x10;
	bool IsSolidResidentObject(uint32_t State)
	{
		return (State & Ethereal) == 0 || (State & (Static | IgnoreCollisions)) == Static;
	}

	void RemoveResidentShadow(std::vector<uint64_t>& Shadows, uint64_t Id)
	{
		const auto Found = std::find(Shadows.begin(), Shadows.end(), Id);
		if (Found != Shadows.end())
		{
			*Found = Shadows.back();
			Shadows.pop_back();
		}
	}

	std::vector<FDatSphere> BuildPrimitiveShadowSpheres(const FDatSetup& Setup, const FDatFrame& Frame,
		bool bScenery, bool bUseSortingSphere)
	{
		using TransitionGeometry::Add;
		std::vector<FDatSphere> Spheres;
		// The primitive shadow query uses the original DAT radii and cylinder low points.
		if (!Setup.Cylinders.empty())
		{
			const size_t Count = bScenery ? Setup.Cylinders.size() : std::min<size_t>(10, Setup.Cylinders.size());
			for (size_t Index = 0; Index < Count; ++Index)
			{
				const FDatCylinder& Shape = Setup.Cylinders[Index];
				Spheres.push_back({Add(Frame.Origin, ObjectFrame::Rotate(Frame, Shape.LowPoint)), Shape.Radius});
			}
		}
		else if (bUseSortingSphere)
		{
			const FDatSphere& Sphere = Setup.SortingSphere;
			Spheres.push_back({Add(Frame.Origin, ObjectFrame::Rotate(Frame, Sphere.Center)), Sphere.Radius});
		}
		return Spheres;
	}

	const std::vector<FDatFrame>* FResidentObjectCollision::FSource::FindPlacement(const FDatSetup& Setup) const
	{
		auto Found = Setup.Placements.find(Placement);
		if (Found == Setup.Placements.end())
		{
			Found = Setup.Placements.find(0);
		}
		return Found != Setup.Placements.end() ? &Found->second : nullptr;
	}

	FDatFrame FResidentObjectCollision::FSource::MakePartFrame(size_t Index,
		const std::vector<FDatFrame>* PlacementFrames) const
	{
		const std::vector<FDatFrame>* Frames = AnimationParts && Index < AnimationParts->size()
			? AnimationParts : PlacementFrames;
		FDatFrame Local = Frames && Index < Frames->size() ? (*Frames)[Index] : ObjectFrame::Identity;
		Local.Origin = TransitionGeometry::Scale(Local.Origin, Scale);
		return ObjectFrame::Combine(Position, Local);
	}

	bool FResidentObjectCollision::FSource::IsSamePlacement(const FSource& Other) const
	{
		const auto Pose = [](const FDatFrame& Frame)
		{
			return std::tie(Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z, Frame.W, Frame.X, Frame.Y, Frame.Z);
		};
		return ModelId == Other.ModelId && CellId == Other.CellId && Placement == Other.Placement &&
			Scale == Other.Scale && Instance == Other.Instance && PartChanges == Other.PartChanges &&
			((State ^ Other.State) & HasPhysicsBsp) == 0 && Pose(Position) == Pose(Other.Position);
	}

	void FResidentObjectCollision::ChangeWorld(FSphereTransitionWorld& InWorld)
	{
		World = &InWorld;
		bPopulated = false;
		Models.clear();
		Stabs.clear();
		Shadows.clear();
		PreviousShadows.clear();
		PreviousShadows.swap(CellShadows);
		DirtyCells.clear();
		AnimatedCells.clear();
	}

	void FResidentObjectCollision::AddStatic(uint32_t CellId, uint32_t RecordId, uint32_t Index,
		const FDatStaticObject& Object)
	{
		AddStaticSource(RecordId, Index, {Object.Id, CellId, Object.Position, Placed, 1, 0, 0, 0, {}});
	}

	void FResidentObjectCollision::AddScenery(uint32_t CellId, uint32_t RecordId, uint32_t Index,
		const FDatStaticObject& Object, float Scale)
	{
		AddStaticSource(RecordId, Index, {Object.Id, CellId, Object.Position, Placed, Scale, 0, 0, 0, {}, true});
	}

	void FResidentObjectCollision::AddStaticSource(uint32_t RecordId, uint32_t Index, FSource Source)
	{
		if (Source.ModelId >> 24 == 1 || Source.ModelId >> 24 == 2)
		{
			// Reserve the lower 32 bits for server object ids.
			const uint64_t Key = (static_cast<uint64_t>(RecordId) << 32) | Index;
			Stabs.emplace_back(Key, std::move(Source));
		}
	}

	void FResidentObjectCollision::UpdateLive(uint32_t Id, const FCreateObject* Object,
		const FObjectPosition* Position, const std::vector<FDatFrame>* AnimationParts)
	{
		constexpr uint32_t WorldPlacementFlags = PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasParent;
		if (!Position && Object)
		{
			Position = &Object->Physics.Position;
		}
		if (!Object || !Position->CellId ||
			(Object->Physics.Flags & WorldPlacementFlags) != PhysicsDescFlags::HasPosition)
		{
			if (Live.erase(Id))
			{
				Remove(Id);
			}
			EtherealChecks.erase(Id);
			return;
		}
		const FPhysicsDesc& Physics = Object->Physics;
		const FObjectPosition& Pose = *Position;
		FSource Source{Physics.SetupId, Pose.CellId,
			{{Pose.Origin.X, Pose.Origin.Y, Pose.Origin.Z}, Pose.Rotation.W, Pose.Rotation.X,
				Pose.Rotation.Y, Pose.Rotation.Z},
			(Physics.Flags & PhysicsDescFlags::HasMovement) && !Physics.AnimationFrameId ? Placed : Physics.AnimationFrameId,
			Physics.Scale, Physics.State, Physics.Timestamps[8], Object->Weenie.DescriptionFlags, {}};
		Source.bIsCreature = (Object->Weenie.ItemType & CreatureItemType) != 0;
		Source.AnimationParts = AnimationParts;
		for (const FAnimationPartChange& Change : Object->Appearance.AnimationPartChanges)
		{
			Source.PartChanges.emplace_back(Change.PartIndex, Change.PartId);
		}
		const auto [Entry, bNew] = Live.try_emplace(Id);
		const bool bMoved = bNew || !Source.IsSamePlacement(Entry->second.Source);
		const bool bFrameChanged = Source.AnimationParts != Entry->second.Source.AnimationParts;
		const bool bSolidChanged = bNew ||
			IsSolidResidentObject(Source.State) != IsSolidResidentObject(Entry->second.Source.State) ||
			Source.DescriptionFlags != Entry->second.Source.DescriptionFlags ||
			Source.bIsCreature != Entry->second.Source.bIsCreature ||
			((Source.State ^ Entry->second.Source.State) &
				(Static | Ethereal | IgnoreCollisions | ObjectPhysics::Missile | ReportAsEnvironment)) != 0;
		if (bMoved)
		{
			Entry->second.Order = NextOrder++;
		}
		// #9103: retail's set_ethereal(0) leaves an object ethereal while anything stands in it, and its next
		// updates try again. Both ways a door closes reach here: the close animation's Ethereal hook (GDLE) and
		// the server's SetState (ACE). Retail checks only the first; checking both keeps an ACE door that turns
		// solid before its hook from trapping whoever stands in it.
		if (!IsSolidResidentObject(Source.State))
		{
			EtherealChecks.erase(Id);
		}
		else if (!bNew && !IsSolidResidentObject(Entry->second.Source.State))
		{
			EtherealChecks.insert(Id);
		}
		Entry->second.Source = std::move(Source);
		if (bPopulated && (bMoved || bSolidChanged))
		{
			Install(Id, Entry->second.Source, false, bMoved);
		}
		if (bPopulated && !bMoved && bFrameChanged)
		{
			RefreshPartFrames(Id, Entry->second.Source);
		}
	}

	void FResidentObjectCollision::PrepareLive(const FCreateObject& Object)
	{
		const FDatSetup* const Setup = FindSetup(Object.Physics.SetupId);
		if (!World || !bPopulated || !Setup || !(Object.Physics.State & HasPhysicsBsp))
		{
			return;
		}
		std::vector<uint32_t> Parts = Setup->Parts;
		for (const FAnimationPartChange& Change : Object.Appearance.AnimationPartChanges)
		{
			if (Change.PartIndex < Parts.size())
			{
				Parts[Change.PartIndex] = Change.PartId;
			}
		}
		for (const uint32_t Part : Parts)
		{
			LoadModel(Part);
		}
	}

	std::optional<FTransitionPosition> FResidentObjectCollision::FindLivePosition(uint32_t Id) const
	{
		const auto Found = Live.find(Id);
		if (Found == Live.end())
		{
			return std::nullopt;
		}
		const FSource& Source = Found->second.Source;
		return FTransitionPosition{Source.CellId, Source.Position.Origin};
	}

	FObjectShadowCells FResidentObjectCollision::FindLiveShadowCells(uint32_t Id) const
	{
		const auto Shadow = Shadows.find(Id);
		const auto Source = Live.find(Id);
		if (Shadow == Shadows.end() || Source == Live.end())
		{
			return {};
		}
		return {Source->second.Source.CellId, Source->second.Source.Instance, &Shadow->second.Cells};
	}

	const FDatSetup* FResidentObjectCollision::FindSetup(uint32_t Id)
	{
		const auto [Entry, bNew] = Setups.try_emplace(Id);
		if (bNew)
		{
			FDatSetup& Setup = Entry->second;
			if (Id >> 24 == 1)
			{
				Setup.Id = Id;
				Setup.Parts.push_back(Id);
				Setup.Placements.emplace(0, std::vector<FDatFrame>{ObjectFrame::Identity});
			}
			else if (Id >> 24 == 2)
			{
				std::vector<uint8_t> Bytes;
				if (Portal.ReadBytes(Id, Bytes))
				{
					DecodeDatSetup(Bytes.data(), Bytes.size(), Setup);
				}
			}
		}
		return Entry->second.Id ? &Entry->second : nullptr;
	}

	bool FResidentObjectCollision::LoadModel(uint32_t Id)
	{
		const auto [Entry, bNew] = Models.try_emplace(Id);
		if (bNew && Id >> 24 == 1)
		{
			std::vector<uint8_t> Bytes;
			FDatGfxObj Model;
			if (Portal.ReadBytes(Id, Bytes) && DecodeDatGfxObj(Bytes.data(), Bytes.size(), Model))
			{
				if (Model.PhysicsBsp)
				{
					Entry->second = {true, Model.PhysicsBsp->Sphere.value_or(FDatSphere{})};
				}
				World->AddGfxObj(std::move(Model));
			}
		}
		return Entry->second.bHasBsp;
	}

	static bool FitsSceneryBlock(const FDatFrame& Frame, const FDatSetup& Setup, bool bUseBsp,
		const FDatSphere& SortingSphere)
	{
		const auto Fits = [&Frame](FDatVector Local, float Radius)
		{
			const FDatVector Center = TransitionGeometry::Add(Frame.Origin, ObjectFrame::Rotate(Frame, Local));
			return Center.X >= Radius && Center.Y >= Radius &&
				Center.X < 192.0 - Radius && Center.Y < 192.0 - Radius;
		};
		if (!bUseBsp && !Setup.Cylinders.empty())
		{
			return std::all_of(Setup.Cylinders.begin(), Setup.Cylinders.end(),
				[&Fits](const FDatCylinder& Shape) { return Fits(Shape.LowPoint, Shape.Radius); });
		}
		return Fits(SortingSphere.Center, SortingSphere.Radius);
	}

	void FResidentObjectCollision::Install(uint64_t Key, const FSource& Source, bool bStatic, bool bMoved)
	{
		using namespace TransitionGeometry;
		const bool bSolid = IsSolidResidentObject(Source.State) &&
			(bStatic || !EtherealChecks.count(static_cast<uint32_t>(Key)));
		if (!bMoved)
		{
			const auto Found = Shadows.find(Key);
			if (Found != Shadows.end())
			{
				Found->second.bSolid = bSolid;
				Found->second.Collision.bEthereal = (Source.State & Ethereal) != 0;
				Found->second.Collision.bStatic = (Source.State & Static) != 0;
				Found->second.Collision.bMissile = (Source.State & ObjectPhysics::Missile) != 0;
				Found->second.Collision.DescriptionFlags = Source.DescriptionFlags;
				Found->second.Collision.bIsCreature = Source.bIsCreature;
				Found->second.Collision.bIgnoresCollisionReports =
					(Source.State & (IgnoreCollisions | ReportAsEnvironment)) == IgnoreCollisions;
				DirtyCells.insert(Found->second.Cells.begin(), Found->second.Cells.end());
			}
			return;
		}
		Remove(Key);
		const FDatVector Origin = Source.Position.Origin;
		if (!(Source.Scale > 0) || !std::isfinite(Source.Scale) || !std::isfinite(Origin.X) ||
			!std::isfinite(Origin.Y) || !std::isfinite(Origin.Z) || !std::isfinite(Source.Position.W) ||
			!std::isfinite(Source.Position.X) || !std::isfinite(Source.Position.Y) || !std::isfinite(Source.Position.Z))
		{
			return;
		}
		const FDatSetup* Setup = FindSetup(Source.ModelId);
		if (!Setup)
		{
			return;
		}

		FShadow Shadow;
		Shadow.bSolid = bSolid;
		FTransitionCollisionObject& Collision = Shadow.Collision;
		Collision.CellId = Source.CellId;
		Collision.DescriptionFlags = Source.DescriptionFlags;
		Collision.bIsCreature = Source.bIsCreature;
		Collision.ObjectId = bStatic ? 0 : static_cast<uint32_t>(Key);
		Collision.Position = Source.Position;
		Collision.Scale = Source.Scale;
		Collision.bEthereal = (Source.State & Ethereal) != 0;
		Collision.bStatic = bStatic || (Source.State & Static) != 0;
		Collision.bMissile = (Source.State & ObjectPhysics::Missile) != 0;
		Collision.bIgnoresCollisionReports =
			(Source.State & (IgnoreCollisions | ReportAsEnvironment)) == IgnoreCollisions;
		bool bUseBsp = (Source.State & HasPhysicsBsp) != 0;
		std::vector<FTransitionCollisionPart> Parts;
		const std::vector<FDatFrame>* Placement = Source.FindPlacement(*Setup);
		for (size_t Index = 0; (bStatic || bUseBsp) && Index < Setup->Parts.size(); ++Index)
		{
			uint32_t Model = Setup->Parts[Index];
			const auto Change = std::find_if(Source.PartChanges.begin(), Source.PartChanges.end(),
				[Index](const auto& Part) { return Part.first == Index; });
			if (Change != Source.PartChanges.end())
			{
				Model = Change->second;
			}
			const bool bHasBsp = LoadModel(Model);
			bUseBsp |= bStatic && bHasBsp;
			const float PartScale = Index < Setup->PartScales.size() ? Setup->PartScales[Index].Z : 1.0f;
			if (Source.bScenery)
			{
				const FDatFrame Local = Placement && Index < Placement->size() ?
					(*Placement)[Index] : ObjectFrame::Identity;
				Parts.push_back({Model, Source.CellId, ObjectFrame::Combine(Source.Position, Local), PartScale});
			}
			const FTransitionCollisionPart Part{Model, Source.CellId,
				Source.MakePartFrame(Index, Placement), Source.Scale * PartScale};
			if (!Source.bScenery)
			{
				Parts.push_back(Part);
			}
			if (bHasBsp)
			{
				Collision.Parts.push_back(Part);
				Shadow.PartSlots.push_back(Index);
			}
		}

		if (Source.bScenery)
		{
			if (!bUseBsp && Setup->Cylinders.empty() && Setup->Spheres.empty())
			{
				return;
			}
			const FDatSphere& SortingSphere = Source.ModelId >> 24 == 1 ?
				Models.at(Source.ModelId).PhysicsBounds : Setup->SortingSphere;
			if (!FitsSceneryBlock(Source.Position, *Setup, bUseBsp, SortingSphere))
			{
				return;
			}
		}

		std::vector<FDatSphere> BroadSpheres;
		if (!bUseBsp)
		{
			Collision.Parts.clear();
			Collision.Cylinders = Setup->Cylinders;
			Collision.Spheres = Setup->Spheres;
			BroadSpheres = BuildPrimitiveShadowSpheres(*Setup, Source.Position, Source.bScenery, !bStatic);
		}

		if (!BroadSpheres.empty())
		{
			Parts.clear();
		}
		Shadow.Cells = World->FindObjectCells(Source.CellId, BroadSpheres, Parts);
		if (Shadow.Cells.empty())
		{
			return;
		}
		for (uint32_t Cell : Shadow.Cells)
		{
			CellShadows[Cell].push_back(Key);
			DirtyCells.insert(Cell);
		}
		Shadows.emplace(Key, std::move(Shadow));
	}

	void FResidentObjectCollision::RefreshPartFrames(uint64_t Key, const FSource& Source)
	{
		const auto Found = Shadows.find(Key);
		if (Found == Shadows.end() || Found->second.Collision.Parts.empty())
		{
			return;
		}
		FShadow& Shadow = Found->second;
		const FDatSetup& Setup = Setups.at(Source.ModelId);
		const std::vector<FDatFrame>* Placement = Source.FindPlacement(Setup);
		for (size_t Index = 0; Index < Shadow.PartSlots.size(); ++Index)
		{
			const size_t Slot = Shadow.PartSlots[Index];
			if (!Source.AnimationParts || Slot < Source.AnimationParts->size())
			{
				Shadow.Collision.Parts[Index].Position = Source.MakePartFrame(Slot, Placement);
			}
		}
		if (Shadow.bSolid)
		{
			AnimatedCells.insert(Shadow.Cells.begin(), Shadow.Cells.end());
		}
	}

	void FResidentObjectCollision::Remove(uint64_t Key)
	{
		const auto Found = Shadows.find(Key);
		if (Found != Shadows.end())
		{
			for (uint32_t Cell : Found->second.Cells)
			{
				RemoveResidentShadow(CellShadows.at(Cell), Key);
				DirtyCells.insert(Cell);
			}
			Shadows.erase(Found);
		}
	}

	void FResidentObjectCollision::Populate()
	{
		for (const auto& Stab : Stabs)
		{
			Install(Stab.first, Stab.second, true, true);
		}
		Stabs.clear();
		std::vector<std::pair<uint64_t, uint32_t>> Order;
		for (const auto& Entry : Live)
		{
			Order.emplace_back(Entry.second.Order, Entry.first);
		}
		std::sort(Order.begin(), Order.end());
		for (const auto& Entry : Order)
		{
			Install(Entry.second, Live.at(Entry.second).Source, false, true);
		}
		for (auto& Cell : CellShadows)
		{
			const auto Previous = PreviousShadows.find(Cell.first);
			if (Previous == PreviousShadows.end())
			{
				continue;
			}
			std::vector<uint64_t>& Entries = Cell.second;
			std::vector<uint64_t> Reordered;
			Reordered.reserve(Entries.size());
			for (uint64_t Key : Previous->second)
			{
				if (std::find(Entries.begin(), Entries.end(), Key) != Entries.end())
				{
					Reordered.push_back(Key);
				}
			}
			for (uint64_t Key : Entries)
			{
				if (std::find(Reordered.begin(), Reordered.end(), Key) == Reordered.end())
				{
					Reordered.push_back(Key);
				}
			}
			Entries = std::move(Reordered);
		}
		PreviousShadows.clear();
		bPopulated = true;
		Flush();
	}

	bool FResidentObjectCollision::IsOccupied(uint64_t Key, const std::optional<FResidentOccupant>& Occupant)
	{
		// Retail ethereal_check_for_collisions: walk the object's shadow cells and ask each other object there, not
		// static and not parented (a parented object has no live entry), whether its own spheres where it stands
		// overlap this one as solid (CObjCell::check_collisions, CPhysicsObj::check_collision).
		const auto Shadow = Shadows.find(Key);
		if (Shadow == Shadows.end())
		{
			return false;
		}
		const FTransitionCollisionObject& Target = Shadow->second.Collision;
		if (Occupant && Occupant->ObjectId && Occupant->ObjectId != Key &&!Live.count(Occupant->ObjectId) &&
			World->OverlapsObject(Target, Occupant->Position, Occupant->Sphere, Occupant->SecondarySphere))
		{
			return true;
		}
		std::set<uint32_t> Asked;
		for (const uint32_t Cell : Shadow->second.Cells)
		{
			const auto Entries = CellShadows.find(Cell);
			if (Entries == CellShadows.end())
			{
				continue;
			}
			for (const uint64_t Other : Entries->second)
			{
				if (Other == Key || (Other >> 32) != 0 || !Asked.insert(static_cast<uint32_t>(Other)).second)
				{
					continue;
				}
				const auto Body = Live.find(static_cast<uint32_t>(Other));
				if (Body == Live.end() || (Body->second.Source.State & Static))
				{
					continue;
				}
				const FSource& Mover = Body->second.Source;
				const FDatSetup* Setup = FindSetup(Mover.ModelId);
				if (!Setup || Setup->Spheres.empty())
				{
					continue;
				}
				const auto Oriented = [&Mover](const FDatSphere& Sphere)
				{
					return FDatSphere{ObjectFrame::Rotate(Mover.Position, ObjectFrame::ScaleVector(Sphere.Center, Mover.Scale)),
						Sphere.Radius * Mover.Scale};
				};
				const std::optional<FDatSphere> Secondary = Setup->Spheres.size() > 1
					? std::optional<FDatSphere>(Oriented(Setup->Spheres[1])) : std::nullopt;
				if (World->OverlapsObject(Target, {Mover.CellId, Mover.Position.Origin}, Oriented(Setup->Spheres[0]),
					Secondary))
				{
					return true;
				}
			}
		}
		return false;
	}

	void FResidentObjectCollision::SettleEtherealChecks()
	{
		if (EtherealChecks.empty())
		{
			return;
		}
		std::optional<FResidentOccupant> Occupant;
		if (FindOccupant)
		{
			Occupant = FindOccupant();
			if (!Occupant)
			{
				// The occupant's body is not known yet (before the local player's first placement): it may stand in
				// any of these, so none turns solid until it is.
				return;
			}
		}
		for (auto Check = EtherealChecks.begin(); Check != EtherealChecks.end();)
		{
			const auto Shadow = Shadows.find(*Check);
			if (Shadow == Shadows.end() || IsOccupied(*Check, Occupant))
			{
				++Check;
				continue;
			}
			Shadow->second.bSolid = true;
			DirtyCells.insert(Shadow->second.Cells.begin(), Shadow->second.Cells.end());
			Check = EtherealChecks.erase(Check);
		}
	}

	bool FResidentObjectCollision::Flush(uint32_t WatchCell)
	{
		SettleEtherealChecks();
		const bool bWatchCellChanged = DirtyCells.count(WatchCell) != 0;
		// Part animation updates the current shapes without changing shadow order or invalidating saved slides.
		DirtyCells.merge(AnimatedCells);
		AnimatedCells.clear();
		for (uint32_t Cell : DirtyCells)
		{
			std::vector<FTransitionCollisionObject> Rows;
			const auto Entries = CellShadows.find(Cell);
			for (uint64_t Key : Entries->second)
			{
				const FShadow& Shadow = Shadows.at(Key);
				const FTransitionCollisionObject& Shape = Shadow.Collision;
				if (Shadow.bSolid && (!Shape.Parts.empty() || !Shape.Cylinders.empty() || !Shape.Spheres.empty()))
				{
					Rows.push_back(Shape);
				}
			}
			World->SetCollisionObjects(Cell, std::move(Rows));
			if (Entries->second.empty())
			{
				CellShadows.erase(Entries);
			}
		}
		DirtyCells.clear();
		return bWatchCellChanged;
	}
}
