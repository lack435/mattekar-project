#pragma once

#include "ac_bridge_protocol.h"
#include "ac_physics_shadow_ring.h"
#include "AcCore/AcPhysicsShadow.h"
#include "AcCore/AcSmartBoxFrame.h"

#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace AcPhysicsShadowSamples
{
	struct FTiming
	{
		AcPhysicsShadowTimingStamp Stamp{};
		uint32_t ObjectId = 0;
		double PreviousUpdateTime = 0.0;
		bool bStaticAnimation = false;
		bool bEnteredWorld = false;
		std::optional<AcCore::FMotionCursor> Cursor;
	};

	class FInboundDispatch final
	{
	public:
		using FObserver = std::function<void(double, const uint8_t*, size_t)>;

		explicit FInboundDispatch(FObserver InObserve) : Observe(std::move(InObserve)) {}

		void BeforeTiming(uint8_t Direction, double Time, const FTiming& Timing)
		{
			if (Timing.bEnteredWorld || PhysicsTime != Time)
			{
				FinishPhysics();
			}
			if (Direction == AC_PHYSICS_SHADOW_WORLD_TICK_RECORD)
			{
				PhysicsTime = Time;
			}
		}

		void Push(uint16_t Queue, double Time, const uint8_t* Data, size_t Size)
		{
			// Queue 10 is the SmartBox FIFO. Dispatch for this clock follows physics.
			if (AcCore::ShouldDispatchAfterPhysics(Queue, PhysicsTime == Time))
			{
				std::vector<uint8_t>& Bytes = Pending.emplace_back(Size);
				if (Size)
				{
					memcpy(Bytes.data(), Data, Size);
				}
			}
			else
			{
				Observe(Time, Data, Size);
			}
		}

		void FinishPhysics()
		{
			for (const std::vector<uint8_t>& Bytes : Pending)
			{
				Observe(*PhysicsTime, Bytes.data(), Bytes.size());
			}
			Reset();
		}

		void Reset()
		{
			Pending.clear();
			PhysicsTime.reset();
		}

	private:
		FObserver Observe;
		std::vector<std::vector<uint8_t>> Pending;
		std::optional<double> PhysicsTime;
	};

	inline bool ReadPlaybackCursor(uint32_t Id, int32_t Low, int32_t High, float Rate, double Frame,
		uint32_t Flags, std::optional<AcCore::FMotionCursor>& OutCursor)
	{
		OutCursor.reset();
		if ((Flags & ~(AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC)) ||
			((Flags & AC_PLAYBACK_CYCLIC) && !(Flags & AC_PLAYBACK_VALID)))
		{
			return false;
		}
		if (Flags & AC_PLAYBACK_VALID)
		{
			if ((Id >> 24) != 3 || Low < 0 || High < Low || !std::isfinite(Rate) ||
				!std::isfinite(Frame) || Frame < Low || Frame >= High + 1.0)
			{
				return false;
			}
			OutCursor = AcCore::FMotionCursor{{Id, Low, High, Rate}, Frame, (Flags & AC_PLAYBACK_CYCLIC) != 0};
		}
		return true;
	}

	inline bool ReadTiming(uint8_t Direction, double Time, const uint8_t* Data, size_t Size,
		uint64_t& LastTick, FTiming& OutTiming)
	{
		if (!std::isfinite(Time) || Size < sizeof(OutTiming.Stamp))
		{
			return false;
		}
		memcpy(&OutTiming.Stamp, Data, sizeof(OutTiming.Stamp));
		const uint64_t Tick = OutTiming.Stamp.world_tick;
		if (Direction == AC_PHYSICS_SHADOW_WORLD_TICK_RECORD)
		{
			if (Size != sizeof(OutTiming.Stamp) || !Tick || (LastTick && Tick != LastTick + 1))
			{
				return false;
			}
			LastTick = Tick;
			return true;
		}
		if (LastTick && Tick != LastTick)
		{
			return false;
		}
		if (Direction == AC_PHYSICS_SHADOW_OBJECT_TICK_RECORD && Size == sizeof(AcPhysicsShadowObjectTick))
		{
			AcPhysicsShadowObjectTick Record{};
			memcpy(&Record, Data, sizeof(Record));
			OutTiming.ObjectId = Record.object_id;
			OutTiming.PreviousUpdateTime = Record.previous_update_time;
			OutTiming.bStaticAnimation = (Record.flags & AC_PHYSICS_SHADOW_TICK_STATIC) != 0;
			return LastTick && Record.object_id && std::isfinite(Record.previous_update_time) &&
				!(Record.flags & ~AC_PHYSICS_SHADOW_TICK_STATIC);
		}
		if (Direction == AC_PHYSICS_SHADOW_ACTIVATION_RECORD && Size == sizeof(AcPhysicsShadowActivation))
		{
			AcPhysicsShadowActivation Record{};
			memcpy(&Record, Data, sizeof(Record));
			OutTiming.ObjectId = Record.object_id;
			OutTiming.PreviousUpdateTime = Record.update_time;
			OutTiming.bEnteredWorld = (Record.activation_flags & AC_PHYSICS_SHADOW_ENTERED_WORLD) != 0;
			return Record.object_id && std::isfinite(Record.update_time) &&
				!(Record.activation_flags & ~AC_PHYSICS_SHADOW_ENTERED_WORLD) && !Record.reserved &&
				ReadPlaybackCursor(Record.playback_animation_id, Record.playback_low_frame, Record.playback_high_frame,
					Record.playback_framerate, Record.playback_frame, Record.playback_flags, OutTiming.Cursor);
		}
		return false;
	}

	inline void ApplyTiming(AcCore::FPhysicsShadow& Predictor, uint8_t Direction, double Time, const FTiming& Timing)
	{
		switch (Direction)
		{
		case AC_PHYSICS_SHADOW_WORLD_TICK_RECORD:
			Predictor.BeginRecordedTick(Time);
			break;
		case AC_PHYSICS_SHADOW_OBJECT_TICK_RECORD:
			Predictor.AdvanceRecordedObject(Timing.ObjectId, Time, Timing.PreviousUpdateTime, Timing.bStaticAnimation);
			break;
		case AC_PHYSICS_SHADOW_ACTIVATION_RECORD:
			Predictor.ObserveActivation(Timing.ObjectId, Timing.PreviousUpdateTime, Timing.Cursor);
			break;
		}
	}

	enum class EObjectClass : uint8_t
	{
		Player,
		Npc,
		Creature,
		Missile,
		Static,
		Count,
	};

	inline EObjectClass Classify(const AcPhysicsShadowObject& Row, uint32_t PlayerId)
	{
		constexpr uint32_t PlayerDescription = 0x8;
		constexpr uint32_t AttackableDescription = 0x10;
		if (Row.object_id == PlayerId || (Row.description_flags & PlayerDescription))
		{
			return EObjectClass::Player;
		}
		if (Row.object_flags & AC_OBJ_IS_MISSILE)
		{
			return EObjectClass::Missile;
		}
		if (Row.object_flags & AC_OBJ_IS_CREATURE)
		{
			return (Row.description_flags & AttackableDescription) ? EObjectClass::Creature : EObjectClass::Npc;
		}
		return EObjectClass::Static;
	}

	inline bool ShouldCompare(const AcPhysicsShadowObject& Row, const AcPhysicsShadowObject& Player)
	{
		if (!Row.cell_id || !(Row.state_flags & AC_PHYSICS_SHADOW_RESOLVED_CELL) ||
			(Row.state_flags & AC_PHYSICS_SHADOW_PARENTED))
		{
			return false;
		}
		if (Row.object_id == Player.object_id)
		{
			return true;
		}
		const int32_t BlockX = static_cast<int32_t>(Row.cell_id >> 24) - static_cast<int32_t>(Player.cell_id >> 24);
		const int32_t BlockY = static_cast<int32_t>((Row.cell_id >> 16) & 0xFFu) -
			static_cast<int32_t>((Player.cell_id >> 16) & 0xFFu);
		const double X = Row.x - static_cast<double>(Player.x) + BlockX * 192.0;
		const double Y = Row.y - static_cast<double>(Player.y) + BlockY * 192.0;
		const double Z = Row.z - static_cast<double>(Player.z);
		return X * X + Y * Y + Z * Z <= 96.0 * 96.0;
	}

	inline AcCore::FPhysicsShadowPose ToPose(const AcPhysicsShadowObject& Row)
	{
		AcCore::FPhysicsShadowPose Pose{};
		Pose.CellId = Row.cell_id;
		Pose.Origin = {Row.x, Row.y, Row.z};
		Pose.bWalkable = (Row.state_flags & AC_PHYSICS_SHADOW_WALKABLE) != 0;
		if (Row.state_flags & AC_PHYSICS_SHADOW_CONTACT)
		{
			Pose.ContactCellId = Row.contact_cell_id;
			Pose.Contact = AcCore::FDatPlane{{Row.contact_x, Row.contact_y, Row.contact_z}, Row.contact_distance};
			Pose.bWaterContact = (Row.state_flags & AC_PHYSICS_SHADOW_WATER_CONTACT) != 0;
		}
		Pose.MotionState = Row.motion_state;
		Pose.AuxiliaryMotion = Row.motion_auxiliary;
		if (Row.playback_flags & AC_PLAYBACK_VALID)
		{
			Pose.AnimationId = Row.playback_animation_id;
			Pose.AnimationFrame = Row.playback_frame;
			Pose.bCyclic = (Row.playback_flags & AC_PLAYBACK_CYCLIC) != 0;
		}
		return Pose;
	}

	inline bool ApplyStartup(AcCore::FPhysicsShadow& Predictor, const AcPhysicsShadowStartupObject& Record)
	{
		std::optional<AcCore::FMotionCursor> Cursor;
		const AcPhysicsShadowObject& Object = Record.object;
		if (!Object.object_id || Record.reserved || !std::isfinite(Record.update_time) ||
			!ReadPlaybackCursor(Object.playback_animation_id, Record.playback_low_frame, Record.playback_high_frame,
				Record.playback_framerate, Object.playback_frame, Object.playback_flags, Cursor))
		{
			return false;
		}
		std::optional<AcCore::FPhysicsShadowPose> Pose;
		if (Cursor && Object.cell_id &&
			(Object.state_flags & AC_PHYSICS_SHADOW_RESOLVED_CELL) && !(Object.state_flags & AC_PHYSICS_SHADOW_PARENTED) &&
			std::isfinite(Object.x) && std::isfinite(Object.y) && std::isfinite(Object.z))
		{
			Pose = ToPose(Object);
			if (Pose->Contact && (!std::isfinite(Object.contact_x) || !std::isfinite(Object.contact_y) ||
				!std::isfinite(Object.contact_z) || !std::isfinite(Object.contact_distance)))
			{
				if (!Cursor->bCyclic)
				{
					return false;
				}
				Pose.reset();
			}
		}
		Predictor.SeedStartupAnimation(Object.object_id, Record.update_time, Cursor,
			Object.motion_state, Object.motion_auxiliary, Pose);
		return true;
	}

	inline bool ApplyStartup(AcCore::FPhysicsShadow& Predictor, const AcPhysicsShadowStartupObjectV4& Record)
	{
		const bool bHasClock = (Record.target_clock_flags & AC_PHYSICS_SHADOW_TARGET_CLOCK_PRESENT) != 0;
		if (Record.reserved || (Record.target_clock_flags & ~AC_PHYSICS_SHADOW_TARGET_CLOCK_PRESENT) ||
			!std::isfinite(Record.target_last_check_time) || (!bHasClock && Record.target_last_check_time != 0.0) ||
			!ApplyStartup(Predictor, Record.v3))
		{
			return false;
		}
		if (bHasClock)
		{
			Predictor.SeedTargetNotificationClock(Record.v3.object.object_id, Record.target_last_check_time);
		}
		return true;
	}
}
