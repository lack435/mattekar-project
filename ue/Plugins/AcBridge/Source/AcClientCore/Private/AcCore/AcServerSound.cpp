#include "AcCore/AcServerSound.h"

#include "AcCore/AcByteReader.h"
#include "AcDatScaleScript.h"

#include <cmath>

// Retail's SoundManager (re/wire/physics-messages.md "SoundEvent"): GetSound rolls a sound table's set,
// PlayProbability gates it, and the positional wrapper turns the player's distance and heading into GetAttenuation's
// level and a pan.
namespace AcCore
{
	static constexpr uint32_t SoundTableType = 0x20;
	// The hook sounds a caller may leave untaken between its takes (a replay never takes them).
	static constexpr size_t MaximumPendingHookSounds = 256;
	static constexpr size_t SoundEntrySize = 16;
	static constexpr int MaximumSoundSetDepth = 16;
	static constexpr float LandblockMeters = 192.0f;
	// The attenuation's near radius, and its inverse-square scale (the radius squared).
	static constexpr float NearMeters = 5.0f;
	static constexpr double InverseSquareScale = 25.0;
	static constexpr int32_t DecibelFloor = -50;
	static constexpr double DecibelsPerDoubling = 6.0206;
	static constexpr double DegreesPerRadian = 57.29577951308232;
	static constexpr float RadiansPerDegree = 0.0174532924f;
	static constexpr double SmallLengthSquared = 0.0002 * 0.0002;
	// PlayProbability's scale for a rand() draw: 2^-15 * (1 + 2^-15), so the largest draw stays under 1.
	static constexpr float DrawScale = 3.0518509e-05f;

	static bool SkipSoundSet(FByteReader& Reader, int Depth)
	{
		uint32_t Key = 0;
		uint32_t Count = 0;
		const uint8_t* Entries = nullptr;
		uint32_t Children = 0;
		if (Depth > MaximumSoundSetDepth || !Reader.ReadU32(Key) || !Reader.ReadU32(Count) ||
			Count > Reader.GetRemaining() / SoundEntrySize || !Reader.ReadBytes(Count * SoundEntrySize, Entries) ||
			!Reader.ReadU32(Children))
		{
			return false;
		}
		for (uint32_t Child = 0; Child < Children; ++Child)
		{
			if (!SkipSoundSet(Reader, Depth + 1))
			{
				return false;
			}
		}
		return true;
	}

	bool SelectDatSound(const uint8_t* Bytes, size_t Size, uint32_t SoundType, float Roll, FDatSound& OutSound)
	{
		OutSound = {};
		FByteReader Reader(Bytes, Size);
		uint32_t Id = 0;
		uint32_t Key = 0;
		uint32_t Count = 0;
		const uint8_t* Entries = nullptr;
		uint32_t Children = 0;
		if (!Reader.ReadU32(Id) || (Id >> 24) != SoundTableType || !Reader.ReadU32(Key) || !Reader.ReadU32(Count) ||
			Count > Reader.GetRemaining() / SoundEntrySize || !Reader.ReadBytes(Count * SoundEntrySize, Entries) ||
			!Reader.ReadU32(Children))
		{
			return false;
		}
		// The root's children are the sets by sound type (retail SoundTableData::Lookup).
		for (uint32_t Child = 0; Child < Children; ++Child)
		{
			FByteReader Set = Reader;
			uint32_t Type = 0;
			uint32_t Sounds = 0;
			if (!Set.ReadU32(Type) || !Set.ReadU32(Sounds) || Sounds > Set.GetRemaining() / SoundEntrySize)
			{
				return false;
			}
			if (Type == SoundType)
			{
				if (Sounds == 0)
				{
					return false;
				}
				const double Scaled = static_cast<double>(Sounds - 1) * static_cast<double>(Roll);
				const uint32_t Index = static_cast<uint32_t>(Scaled > 0.0 ? Scaled : 0.0);
				if (Index >= Sounds)
				{
					return false;
				}
				for (uint32_t Entry = 0; Entry <= Index; ++Entry)
				{
					Set.ReadU32(OutSound.WaveId);
					Set.ReadF32(OutSound.Priority);
					Set.ReadF32(OutSound.Probability);
					Set.ReadF32(OutSound.Volume);
				}
				return OutSound.WaveId != 0;
			}
			if (!SkipSoundSet(Reader, 1))
			{
				return false;
			}
		}
		return false;
	}

	bool PassesSoundProbability(float Probability, uint16_t Draw)
	{
		return static_cast<double>(Draw & 0x7FFFu) * static_cast<double>(DrawScale) < static_cast<double>(Probability);
	}

	// Retail's Position::get_offset: Target less Origin, across landblocks.
	static void Offset(const FObjectPosition& Origin, const FObjectPosition& Target, double& OutX, double& OutY,
		double& OutZ)
	{
		const int32_t BlocksEast = static_cast<int32_t>(Target.CellId >> 24) - static_cast<int32_t>(Origin.CellId >> 24);
		const int32_t BlocksNorth = static_cast<int32_t>((Target.CellId >> 16) & 0xFFu) -
			static_cast<int32_t>((Origin.CellId >> 16) & 0xFFu);
		OutX = static_cast<double>(Target.Origin.X - Origin.Origin.X + BlocksEast * LandblockMeters);
		OutY = static_cast<double>(Target.Origin.Y - Origin.Origin.Y + BlocksNorth * LandblockMeters);
		OutZ = static_cast<double>(Target.Origin.Z - Origin.Origin.Z);
	}

	// Compass degrees (0 north, clockwise) of a direction in the ground plane; 0 for one too short to have a direction.
	static double CompassHeading(double X, double Y)
	{
		if (X * X + Y * Y < SmallLengthSquared)
		{
			return 0.0;
		}
		return std::fmod(450.0 - std::atan2(Y, X) * DegreesPerRadian, 360.0);
	}

	// Retail's Frame::get_heading: the compass heading of the frame's forward (local +Y) axis.
	static double FrameHeading(const FQuaternion& Rotation)
	{
		const double W = Rotation.W;
		const double X = Rotation.X;
		const double Y = Rotation.Y;
		const double Z = Rotation.Z;
		const double ForwardX = 2.0 * (X * Y - W * Z);
		const double ForwardY = 1.0 - 2.0 * (X * X + Z * Z);
		return CompassHeading(ForwardX, ForwardY);
	}

	// Retail's GetAttenuation for an outdoor (non-ambient) sound at the default volume preference.
	static FSoundPlacement Attenuate(float Distance, float Volume)
	{
		FSoundPlacement Placement;
		double Level = !(Distance < NearMeters)
			? InverseSquareScale * Volume / (static_cast<double>(Distance) * Distance) : static_cast<double>(Volume);
		if (Level > 1.0)
		{
			Level = 1.0;
		}
		if (!(Level > 0.0))
		{
			return Placement;
		}
		const double Decibels = std::ceil(std::log2(Level) * DecibelsPerDoubling);
		if (Decibels < DecibelFloor)
		{
			return Placement;
		}
		Placement.Decibels = static_cast<int32_t>(Decibels);
		Placement.bAudible = true;
		return Placement;
	}

	float PositionDistance(const FObjectPosition& From, const FObjectPosition& To)
	{
		double X = 0.0;
		double Y = 0.0;
		double Z = 0.0;
		Offset(From, To, X, Y, Z);
		return static_cast<float>(std::sqrt(X * X + Y * Y + Z * Z));
	}

	FSoundPlacement PlaceSound(const FObjectPosition& Listener, const FObjectPosition& Source, float Volume)
	{
		double X = 0.0;
		double Y = 0.0;
		double Z = 0.0;
		Offset(Listener, Source, X, Y, Z);
		const float Distance = static_cast<float>(std::sqrt(X * X + Y * Y + Z * Z));
		FSoundPlacement Placement = Attenuate(Distance, Volume);
		// Retail takes the bearing from the sound to the player (Position::heading of the sound) against the
		// player's heading; sin of that, times -15, pans toward the sound.
		if (Placement.bAudible && !(std::fabs(std::trunc(static_cast<double>(Distance))) < NearMeters))
		{
			double Delta = std::fmod(CompassHeading(-X, -Y) - FrameHeading(Listener.Rotation), 360.0);
			if (Delta > 180.0)
			{
				Delta -= 360.0;
			}
			Placement.Pan = static_cast<int32_t>(std::sin(Delta * RadiansPerDegree) * -15.0);
		}
		return Placement;
	}

	bool ReadHookSound(const FDatAnimationHook& Hook, FHookSound& OutSound)
	{
		OutSound = {};
		FByteReader Payload(Hook.Payload.data(), Hook.PayloadSize);
		switch (Hook.Type)
		{
		case EAnimationHookType::Sound:
			// SoundManager::PlaySound(DID, object): no probability, at the volume preference's full level.
			Payload.ReadU32(OutSound.WaveId);
			break;
		case EAnimationHookType::SoundTable:
			// PlaySound(SoundType, object): the object's table picks it, at the entry's probability and volume.
			Payload.ReadU32(OutSound.SoundType);
			break;
		case EAnimationHookType::SoundTweaked:
			// PlaySound(DID, object, priority, probability, volume); the hook packs probability before priority.
			Payload.ReadU32(OutSound.WaveId);
			Payload.ReadF32(OutSound.Probability);
			Payload.ReadF32(OutSound.Priority);
			Payload.ReadF32(OutSound.Volume);
			OutSound.bRollsProbability = true;
			break;
		default:
			return false;
		}
		return !Payload.HasFailed() && (OutSound.WaveId || OutSound.SoundType);
	}

	void CollectHookSounds(uint32_t ObjectId, const std::vector<FMotionAdvanceEvent>& Events,
		std::vector<FHookSound>& Out)
	{
		for (const FMotionAdvanceEvent& Event : Events)
		{
			const FAnimationHookEvent* HookEvent = std::get_if<FAnimationHookEvent>(&Event);
			if (!HookEvent || Out.size() >= MaximumPendingHookSounds)
			{
				continue;
			}
			FHookSound Sound;
			if (ReadHookSound(HookEvent->Hook, Sound))
			{
				Sound.ObjectId = ObjectId;
				Out.push_back(Sound);
			}
		}
	}
}
