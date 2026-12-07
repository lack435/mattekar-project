#include "AcRemoteMovementScene.h"

#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"
#include "AcObjectFrame.h"

#include <cmath>
#include <functional>

namespace AcCore
{
	static FDatFrame AttachmentFrame(const FObjectPosition& Position)
	{
		return {{Position.Origin.X, Position.Origin.Y, Position.Origin.Z},
			Position.Rotation.W, Position.Rotation.X, Position.Rotation.Y, Position.Rotation.Z};
	}

	static FObjectPosition AttachmentPosition(uint32_t Cell, const FDatFrame& Frame)
	{
		return {Cell, {Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z}, {Frame.W, Frame.X, Frame.Y, Frame.Z}};
	}

	void FRemoteMovementScene::CollectAttachments(const FShadowState& World, std::vector<FRemoteObjectAttachment>& Out)
	{
		struct FResolved
		{
			FObjectPosition Position{};
			std::optional<FMotionCursor> Cursor;
			bool bVisiting = false;
			bool bReady = false;
		};
		Out.clear();
		const auto& Objects = World.GetObjects();
		const FPlayerMovementSnapshot Local = Player.GetSnapshot();
		std::vector<FRemoteMovementSnapshot> Remote;
		CollectSnapshots(Remote);
		std::map<uint32_t, FResolved> Resolved;
		std::map<uint32_t, FRemoteMovementSnapshot> Predictions;
		for (const FRemoteMovementSnapshot& Snapshot : Remote)
		{
			Predictions.emplace(Snapshot.ObjectId, Snapshot);
		}
		std::function<bool(uint32_t, size_t)> Resolve;
		Resolve = [&](uint32_t Id, size_t Depth)
		{
			const auto Object = Objects.find(Id);
			if (Object == Objects.end() || Depth >= 256)
			{
				return false;
			}
			FResolved& Node = Resolved[Id];
			if (Node.bReady || Node.bVisiting)
			{
				return Node.bReady;
			}
			Node.bVisiting = true;
			const FPhysicsDesc& Physics = Object->second.Description.Physics;
			Node.Position = Physics.Position;
			if (Id == Local.ObjectId)
			{
				Node.Position = Local.Position;
				Node.Cursor = Local.Cursor;
			}
			else if (const auto Found = Predictions.find(Id); Found != Predictions.end() && Found->second.Instance == Physics.Timestamps[8])
			{
				if (Found->second.bPlacementParked)
				{
					return false;
				}
				Node.Position = Found->second.Position;
				Node.Cursor = Found->second.Cursor;
			}
			if (!Physics.Parent.ObjectId)
			{
				Node.bReady = (Physics.Flags & PhysicsDescFlags::HasPosition) && Node.Position.CellId != 0;
				Node.bVisiting = false;
				return Node.bReady;
			}
			const uint32_t ParentId = Physics.Parent.ObjectId;
			if (!Resolve(ParentId, Depth + 1))
			{
				return false;
			}
			const FResolved& Parent = Resolved.at(ParentId);
			const FPhysicsDesc& ParentPhysics = Objects.at(ParentId).Description.Physics;
			const FDatSetup* Setup = Dat.FindSetup(ParentPhysics.SetupId);
			if (!Setup || !std::isfinite(ParentPhysics.Scale) || ParentPhysics.Scale <= 0)
			{
				return false;
			}
			const auto Holding = Setup->HoldingLocations.find(Physics.Parent.LocationId);
			if (Holding == Setup->HoldingLocations.end())
			{
				return false;
			}
			FDatFrame Part = ObjectFrame::Identity;
			if (Holding->second.PartId < Setup->Parts.size())
			{
				const std::vector<FDatFrame>* Parts = nullptr;
				if (Parent.Cursor && Parent.Cursor->Frame >= 0)
				{
					const FDatAnimation* Animation = Dat.FindAnimation(Parent.Cursor->Clip.AnimationId);
					if (Animation && Parent.Cursor->Frame < static_cast<double>(Animation->Frames.size()))
					{
						Parts = &Animation->Frames[static_cast<size_t>(Parent.Cursor->Frame)].Parts;
					}
				}
				if (!Parts)
				{
					auto Placement = Setup->Placements.find(ParentPhysics.AnimationFrameId);
					if (Placement == Setup->Placements.end())
					{
						Placement = Setup->Placements.find(0);
					}
					if (Placement != Setup->Placements.end())
					{
						Parts = &Placement->second;
					}
				}
				if (!Parts || Holding->second.PartId >= Parts->size())
				{
					return false;
				}
				Part = (*Parts)[Holding->second.PartId];
				Part.Origin = ObjectFrame::ScaleVector(Part.Origin, ParentPhysics.Scale);
			}
			const FDatFrame ParentPart = ObjectFrame::Combine(AttachmentFrame(Parent.Position), Part);
			const FDatFrame Pose = ObjectFrame::Combine(ParentPart, Holding->second.Frame);
			Node.Position = AttachmentPosition(Parent.Position.CellId, Pose);
			Node.bReady = true;
			Node.bVisiting = false;
			const FDatSetup* ChildSetup = Dat.FindSetup(Physics.SetupId);
			const uint32_t PlacementId = ChildSetup && ChildSetup->Placements.find(Physics.AnimationFrameId) == ChildSetup->Placements.end()
				? 0 : Physics.AnimationFrameId;
			Out.push_back({Id, Physics.Timestamps[8], ParentId, Holding->second.PartId,
				Physics.Parent.LocationId, Holding->second.Frame, Node.Position, ParentPhysics.Timestamps[8], PlacementId,
				Physics.Timestamps[0]});
			if (ChildSetup && ChildSetup->DefaultScriptId)
			{
				const auto Placement = ChildSetup->Placements.find(PlacementId);
				const std::vector<FDatFrame>* Frames = Placement != ChildSetup->Placements.end() ? &Placement->second : nullptr;
				if (!Frames && ChildSetup->DefaultAnimationId)
				{
					const FDatAnimation* Animation = Dat.FindAnimation(ChildSetup->DefaultAnimationId);
					if (Animation && !Animation->Frames.empty())
					{
						Frames = &Animation->Frames.front().Parts;
					}
				}
				FPartPoses Parts;
				Parts.Reset(Frames ? *Frames : std::vector<FDatFrame>{}, static_cast<uint32_t>(ChildSetup->Parts.size()));
				Out.back().ParticleMountParts = Parts.SampleRetained({}, nullptr, Node.Position.CellId, Pose, Physics.Scale);
			}
			return true;
		};
		for (const auto& [Id, Object] : Objects)
		{
			if (Id && Object.Description.Physics.Parent.ObjectId)
			{
				Resolve(Id, 0);
			}
		}
	}
}
