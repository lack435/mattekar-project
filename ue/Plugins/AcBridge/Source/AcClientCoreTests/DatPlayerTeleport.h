#pragma once

#include "DatTestFile.h"

#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cstdio>

namespace AcCoreTest
{
	inline void CheckPlayerTeleportWithMissingLandblock(const std::filesystem::path& Folder, const AcCore::FShadowState& World)
	{
		using namespace AcCore;
		const std::filesystem::path Overlay = Folder / "teleport-overlay";
		assert(ActivateDatOverlay(Overlay, "teleport_fixture", Folder));
		EnableWorldDatRequests(true);
		FPlayerMovement Movement(true);
		assert(Movement.Open(Folder));
		Movement.Advance(World, 1.0);
		const uint32_t PlayerId = World.GetPlayerId();
		constexpr uint32_t DestinationCell = 0x12350001u;
		constexpr uint32_t Landblock = 0x1235FFFFu;
		assert(Movement.GetSnapshot().ObjectId == PlayerId);
		Movement.Observe(World, {{PlayerTeleportMessageType, 0}, 0, nullptr, FPlayerTeleport{1}}, 1.1);
		FPositionPack Destination;
		Destination.CellId = DestinationCell;
		Destination.Origin = {10.0f, 10.0f, 0.25f};
		Destination.Rotation.W = 1.0f;
		Destination.InstanceTimestamp = 1;
		Destination.PositionTimestamp = 1;
		Destination.TeleportTimestamp = 1;
		// The arrival's raw bytes read the destination ahead of Observe, but only the player's own current ones (#9462).
		const auto Prepare = [&](uint32_t ObjectId, uint32_t Instance)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, {UpdatePositionMessageType, ObjectId, 0, DestinationCell, 0x41200000u, 0x41200000u,
				0x3E800000u, 0x3F800000u, 0, 0, 0, (1u << 16) | Instance, 1});
			Movement.PrepareArrival(Bytes.data(), Bytes.size());
		};
		Prepare(PlayerId + 1, 1);
		Prepare(PlayerId, 2);
		assert(TakeWorldDatRequests().empty());
		Prepare(PlayerId, 1);
		const std::vector<FDddWorldRequest> Requests = TakeWorldDatRequests();
		assert(Requests.size() == 1 && Requests[0].Id == Landblock);
		assert(Movement.GetSnapshot().ObjectId == PlayerId && Movement.GetSnapshot().Position.CellId != DestinationCell);
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 1.2);
		assert(TakeWorldDatRequests().empty());
		assert(!Movement.GetSnapshot().ObjectId && !Movement.CompleteTeleport(1, 1.2));
		std::vector<uint8_t> Heights;
		AppendWords(Heights, {Landblock, 0});
		Heights.resize(252);
		assert(StoreDatOverlayRecord(EDatOverlayFile::Cell, Landblock, 1, false, Heights.data(), Heights.size()));
		Movement.Advance(World, 1.3);
		assert(Movement.GetSnapshot().Position.CellId == DestinationCell && Movement.GetPendingTeleport());
		assert(Movement.CompleteTeleport(1, 1.4) && !Movement.GetPendingTeleport());
		Movement.Reset();
		DeactivateDatOverlay();
		assert(std::filesystem::remove_all(Overlay) > 0);
	}

	inline void CheckPlayerHouseEntry(const std::filesystem::path& Folder, uint32_t SetupId,
		uint32_t ApproachCell, uint32_t RestrictedCell, uint32_t HouseMarker)
	{
		using namespace AcCore;
		constexpr uint32_t PlayerId = 0x50000001u;
		constexpr uint32_t OwnerId = PlayerId + 1;
		constexpr uint32_t BarrierScript = 0x98u;
		FShadowState World;
		const auto Consume = [&](const std::vector<uint8_t>& Bytes)
		{
			FInboundMessage Message{};
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, {CreatePlayerMessageType, PlayerId});
		Consume(Bytes);
		Bytes.clear();
		AppendWords(Bytes, {CreateObjectMessageType, PlayerId, 0x11,
			PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup,
			0x400, ApproachCell, 0x41200000u, 0x423C0000u, 0x3E800000u, 0x3F800000u, 0, 0, 0,
			SetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Consume(Bytes);
		FPlayerMovement Movement;
		assert(Movement.Open(Folder));
		Movement.Advance(World, 1.0);
		assert(Movement.GetSnapshot().bGrounded);
		Movement.ApplyInput({1, 0, 0, false, false, true, {}}, 1.1);
		std::vector<FPlayScriptType> Effects;
		const auto Advance = [&](int First, int Last)
		{
			for (int Step = First; Step <= Last; ++Step)
			{
				Movement.Advance(World, Step * 0.1, false,
					[&Effects](const FPlayScriptType& Effect) { Effects.push_back(Effect); });
			}
		};
		Advance(12, 20);
		assert(Movement.GetSnapshot().Position.CellId == ApproachCell && Effects.empty());

		Bytes.clear();
		constexpr uint32_t HouseFields = (1u << 25) | (1u << 26) | (1u << 27);
		AppendWords(Bytes, {CreateObjectMessageType, HouseMarker, 0x11, 0, 0, 0, 0, 0, 0, 1,
			HouseFields, 0, 1, 0x10, 0});
		Bytes.push_back(BarrierScript);
		Bytes.push_back(0);
		AppendWords(Bytes, {OwnerId, 0, 0}); // Closed, with a present but empty guest list.
		Bytes.resize(Bytes.size() + 2);
		Consume(Bytes);
		Advance(21, 25);
		assert(Movement.GetSnapshot().Position.CellId == ApproachCell && !Effects.empty());
		Effects.clear();
		Advance(26, 30);
		assert(Movement.GetSnapshot().Position.CellId == ApproachCell && !Effects.empty());
	// Held input still attempts each sweep, while the preceding blocked sweep has zero realized speed.
		for (const FPlayScriptType& Effect : Effects)
		{
			assert(Effect.ObjectId == PlayerId && Effect.ScriptType == BarrierScript);
		assert(Effect.Intensity == 0.0f);
		}

		Bytes.clear();
		AppendWords(Bytes, {0xF7B0, PlayerId, 1, 0x0248});
		Bytes.push_back(1);
		AppendWords(Bytes, {HouseMarker, 0x10000001u, 0, 0, 0x01000001u, PlayerId, 0});
		Consume(Bytes);
		const std::optional<FRestrictionDatabase>& Restrictions = World.GetObjects().at(HouseMarker).Description.Weenie.Restrictions;
		assert(Restrictions && Restrictions->Entries.at(0).ObjectId == PlayerId);
		Effects.clear();
		Advance(31, 40);
	const FObjectPosition Result = Movement.GetSnapshot().Position;
	if (Result.CellId != RestrictedCell || !Effects.empty())
	{
		std::fprintf(stderr, "House guest ended at %08X Y=%f with %zu effects\n", Result.CellId, Result.Origin.Y, Effects.size());
	}
	assert(Result.CellId == RestrictedCell && Effects.empty());
	}

	inline void CheckPlayerTeleportAndObstacleMovement(const std::filesystem::path& Folder,
		AcCore::FShadowState& World, uint32_t EndCell, uint32_t PropSetupId)
	{
		using namespace AcCore;
		const uint32_t PlayerId = World.GetPlayerId();
		constexpr uint32_t ObstacleId = 0x50000002u;
		constexpr uint32_t Ten = 0x41200000u;
		constexpr uint32_t One = 0x3F800000u;
		const auto Consume = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			FInboundMessage Message;
			assert(World.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			return Message;
		};
		FPlayerMovement Movement;
		assert(Movement.Open(Folder));
		Movement.Advance(World, 1.0);
		assert(Movement.GetSnapshot().bGrounded);
		assert(!Movement.TakeAction(1).empty()); // Initial grounded position report.
		Movement.ApplyInput({1, 0, 0, false, false, true, {}}, 1.1);
		assert(Movement.GetSnapshot().Movement.Forward.Command == MotionCommand::WalkForward);
		assert(!Movement.TakeAction(2).empty());

		Movement.Observe(World, {{PlayerTeleportMessageType, 0}, 0, nullptr, FPlayerTeleport{1}}, 1.2);
		Movement.ApplyInput({}, 1.3);
		assert(Movement.TakeAction(3).empty()); // No report during portal space.
		FPositionPack Destination;
		Destination.CellId = 0x12350001u;
		Destination.Origin = {10.0f, 30.0f, 0.25f};
		Destination.Rotation.W = 1.0f;
		Destination.InstanceTimestamp = 1;
		Destination.PositionTimestamp = 1;
		Destination.TeleportTimestamp = 1;
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 1.35);
		assert(Movement.TakeAction(3).empty()); // The destination is not resident.
		Destination.CellId = EndCell;
		++Destination.PositionTimestamp;
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 1.4);
		FLoginComplete Complete;
		const std::vector<uint8_t> CompletionBytes = Movement.TakeAction(3);
		assert(DecodeLoginComplete(CompletionBytes.data(), CompletionBytes.size(), Complete) && Complete.Sequence == 3);
		FMoveToState Resumed;
		const std::vector<uint8_t> Bytes = Movement.TakeAction(4);
		assert(DecodeMoveToState(Bytes.data(), Bytes.size(), Resumed));
		assert(Resumed.State.ForwardCommand == MotionCommand::Ready && Resumed.bHasContact);
		Movement.Observe(World, {{PlayerTeleportMessageType, 0}, 0, nullptr, FPlayerTeleport{1}}, 1.45);
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 1.45);
		assert(Movement.TakeAction(5).empty()); // Repeated notices and positions do not acknowledge twice.
		Movement.Advance(World, 1.5);
		const FPlayerMovementSnapshot Snapshot = Movement.GetSnapshot();
		assert(Snapshot.Position.CellId == EndCell && Snapshot.TeleportStamp == 1 && Snapshot.bGrounded);
		assert(Snapshot.Movement.Forward.Command == MotionCommand::Ready && Snapshot.Position.Origin.Y == 30.0f);
		assert(Snapshot.ViewerResetSequence == 1 && Snapshot.ViewerResetPosition.CellId == EndCell &&
			Snapshot.ViewerResetPosition.Origin.Y == 30.0f);

		// A server update can temporarily suspend the object clock during a portal.
		Movement.Observe(World, Consume({SetStateMessageType, PlayerId, 0x01000400u, 0x00010001u}), 1.6);
		Movement.Advance(World, 1.6);
		assert(Movement.GetSnapshot().Position.Origin.Y == 30.0f);
		Movement.Observe(World, Consume({SetStateMessageType, PlayerId, 0x400, 0x00020001u}), 1.7);
		Movement.Observe(World, Consume({CreateObjectMessageType, ObstacleId, 0x11,
			PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup, 0, EndCell, Ten, 0x41F80000u,
			0, One, 0, 0, 0, PropSetupId, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}), 1.7);
		Movement.ApplyInput({1, 0, 0, false, false, true, {}}, 1.7);
		for (int Step = 18; Step <= 27; ++Step)
		{
			Movement.Advance(World, Step * 0.1);
		}
		const float BlockedY = Movement.GetSnapshot().Position.Origin.Y;
		assert(BlockedY < 31.0f); // The live object blocks this lane.
		Movement.Observe(World, Consume({SetStateMessageType, ObstacleId, 4, 0x00010001u}), 2.8);
		assert(World.GetObjects().at(ObstacleId).Description.Physics.State == 4);
		for (int Step = 28; Step <= 44; ++Step)
		{
			Movement.Advance(World, Step * 0.1);
		}
		const float Y = Movement.GetSnapshot().Position.Origin.Y;
		if (!(Y > 31.0f && Y < 32.0f))
		{
			std::fprintf(stderr, "Expected clear then blocked, Y from %f to %f\n", BlockedY, Y);
		}
		assert(Y > 31.0f && Y < 32.0f); // The now-ethereal object clears the way to the DAT prop.

		// A same-cell teleport places the player clear of the prop that just stopped them.
		// The first walk in the same direction must use contact from the new position.
		Movement.ApplyInput({}, 4.5);
		Movement.Observe(World, {{PlayerTeleportMessageType, 0}, 0, nullptr, FPlayerTeleport{2}}, 4.6);
		Destination.Origin.Y = 27.0f;
		++Destination.PositionTimestamp;
		++Destination.TeleportTimestamp;
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 4.7);
		const FPlayerMovementSnapshot Landing = Movement.GetSnapshot();
		assert(Landing.Position.CellId == EndCell && Landing.TeleportStamp == 2 && Landing.bGrounded);
		assert(Landing.Position.Origin.Y == 27.0f);
		assert(Landing.ViewerResetSequence == 2 && Landing.ViewerResetPosition.Origin.Y == 27.0f);
		Movement.ApplyInput({1, 0, 0, false, false, true, {}}, 4.8);
		Movement.Advance(World, 4.9);
		assert(Movement.GetSnapshot().Position.Origin.Y > Landing.Position.Origin.Y);

		Destination.Origin = Movement.GetSnapshot().Position.Origin;
		Destination.Origin.X += 100.0f;
		++Destination.PositionTimestamp;
		++Destination.ForcePositionTimestamp;
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 5.0);
		const FPlayerMovementSnapshot AtThreshold = Movement.GetSnapshot();
		assert(AtThreshold.ForceCorrections == 1 && AtThreshold.ViewerResetSequence == 2);

		Destination.Origin = AtThreshold.Position.Origin;
		Destination.Origin.X -= 101.0f;
		++Destination.PositionTimestamp;
		++Destination.ForcePositionTimestamp;
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 5.1);
		const FPlayerMovementSnapshot Blip = Movement.GetSnapshot();
		assert(Blip.ForceCorrections == 2 && Blip.ViewerResetSequence == 3 && Blip.TeleportStamp == 2);
		assert(Blip.ViewerResetPosition.CellId == Blip.Position.CellId &&
			Blip.ViewerResetPosition.Origin.X == Blip.Position.Origin.X);

		// A recall's motion leaves the server in control when the teleport lands. The arrival still reports the
		// motion state, as stock does, and the server echoes it back as the player's Ready motion (#7276).
		Movement.ApplyInput({}, 5.15);
		while (!Movement.TakeAction(6).empty())
		{
		}
		const uint32_t RecallStamp = World.GetObjects().at(PlayerId).Description.Physics.Timestamps[1] + 1u;
		Movement.Observe(World, Consume({UpdateMotionMessageType, PlayerId, (RecallStamp << 16) | 1u, 0, 0x003D0000u,
			1, 0x003D}), 5.2);
		assert(Movement.GetSnapshot().bServerControlled);
		Movement.Observe(World, {{PlayerTeleportMessageType, 0}, 0, nullptr, FPlayerTeleport{3}}, 5.3);
		Destination.Origin = {10.0f, 30.0f, 0.25f};
		++Destination.PositionTimestamp;
		++Destination.TeleportTimestamp;
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 5.4);
		const std::vector<uint8_t> RecallCompletion = Movement.TakeAction(7);
		assert(DecodeLoginComplete(RecallCompletion.data(), RecallCompletion.size(), Complete));
		FMoveToState Arrived;
		const std::vector<uint8_t> ArrivalBytes = Movement.TakeAction(8);
		assert(DecodeMoveToState(ArrivalBytes.data(), ArrivalBytes.size(), Arrived));
		assert(Arrived.State.ForwardCommand == MotionCommand::Ready && Arrived.State.Style == 0x8000003Du);
		assert(Movement.GetSnapshot().bServerControlled && Movement.TakeAction(9).empty());

		// GDLE announces a portal with the stamp the player still has (#9637). The player waits, but the place they
		// stand in is not the destination: only the position with a newer stamp is the arrival.
		Movement.Observe(World, {{PlayerTeleportMessageType, 0}, 0, nullptr, FPlayerTeleport{3}}, 5.5);
		const std::optional<FPlayerTeleportState> Announced = Movement.GetPendingTeleport();
		assert(Announced && !Announced->DestinationCell);
		Movement.Advance(World, 5.6);
		assert(!Movement.CompleteTeleport(3, 5.6) && Movement.GetPendingTeleport() && Movement.TakeAction(9).empty());
		++Destination.PositionTimestamp;
		Destination.TeleportTimestamp += 2;
		Movement.Observe(World, {{UpdatePositionMessageType, 0}, PlayerId, nullptr,
			FUpdatePosition{PlayerId, Destination}}, 5.7);
		const std::vector<uint8_t> PortalCompletion = Movement.TakeAction(9);
		assert(DecodeLoginComplete(PortalCompletion.data(), PortalCompletion.size(), Complete));
		assert(!Movement.GetPendingTeleport() && Movement.GetSnapshot().TeleportStamp == 5);
		// An older stamp than the player's is still ignored.
		Movement.Observe(World, {{PlayerTeleportMessageType, 0}, 0, nullptr, FPlayerTeleport{4}}, 5.8);
		assert(!Movement.GetPendingTeleport());
		// A server that shows the player again without moving them ends the wait.
		constexpr uint32_t HiddenState = 0x4400u;
		Movement.Observe(World, {{PlayerTeleportMessageType, 0}, 0, nullptr, FPlayerTeleport{5}}, 5.9);
		Movement.Observe(World, Consume({SetStateMessageType, PlayerId, HiddenState, 0x00030001u}), 5.95);
		// A state older than that one changes nothing.
		Movement.Observe(World, Consume({SetStateMessageType, PlayerId, 0x400u, 0x00020001u}), 5.97);
		assert(Movement.GetPendingTeleport());
		Movement.Observe(World, Consume({SetStateMessageType, PlayerId, 0x400u, 0x00040001u}), 6.0);
		assert(!Movement.GetPendingTeleport());
	}
}
