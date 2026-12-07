#include "AcCore/AcDatAnimation.h"

#include "AcCore/AcByteReader.h"
#include "AcDatScaleScript.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace AcCore
{
	static constexpr size_t AnimationTransformSize = 28;

	static FDatFrame ReadAnimationTransform(FByteReader& Reader)
	{
		FDatFrame Transform{};
		Reader.ReadF32(Transform.Origin.X);
		Reader.ReadF32(Transform.Origin.Y);
		Reader.ReadF32(Transform.Origin.Z);
		Reader.ReadF32(Transform.W);
		Reader.ReadF32(Transform.X);
		Reader.ReadF32(Transform.Y);
		Reader.ReadF32(Transform.Z);
		return Transform;
	}

	static bool ReadAnimationHookPayload(FByteReader& Reader, size_t Size, FDatAnimationHook& OutHook)
	{
		const uint8_t* Payload = nullptr;
		if (Size && !Reader.ReadBytes(Size, Payload))
		{
			return false;
		}
		if (Size)
		{
			std::memcpy(OutHook.Payload.data() + OutHook.PayloadSize, Payload, Size);
		}
		OutHook.PayloadSize += static_cast<uint8_t>(Size);
		return Reader.AlignToFour();
	}

	static bool ReadAnimationHook(FByteReader& Reader, FDatAnimationHook& OutHook)
	{
		uint32_t Type = 0;
		Reader.ReadU32(Type);
		Reader.ReadI32(OutHook.Direction);
		OutHook.Type = static_cast<EAnimationHookType>(Type);
		switch (OutHook.Type)
		{
		case EAnimationHookType::Noop:
		case EAnimationHookType::AnimDone:
		case EAnimationHookType::DefaultScript:
			return ReadAnimationHookPayload(Reader, 0, OutHook);
		case EAnimationHookType::Sound:
		case EAnimationHookType::SoundTable:
		case EAnimationHookType::Ethereal:
		case EAnimationHookType::DestroyParticle:
		case EAnimationHookType::StopParticle:
		case EAnimationHookType::NoDraw:
		case EAnimationHookType::DefaultScriptPart:
		case EAnimationHookType::SetLight:
			return ReadAnimationHookPayload(Reader, 4, OutHook);
		case EAnimationHookType::ReplaceObject:
		{
			const uint8_t* Prefix = nullptr;
			if (!Reader.ReadBytes(3, Prefix))
			{
				return false;
			}
			std::memcpy(OutHook.Payload.data(), Prefix, 3);
			OutHook.PayloadSize = 3;
			return ReadAnimationHookPayload(Reader, (Prefix[2] & 0x80) ? 2 : 0, OutHook);
		}
		case EAnimationHookType::Scale:
		case EAnimationHookType::CallPES:
		case EAnimationHookType::TextureVelocity:
			return ReadAnimationHookPayload(Reader, 8, OutHook);
		case EAnimationHookType::Luminous:
		case EAnimationHookType::Diffuse:
		case EAnimationHookType::Transparent:
		case EAnimationHookType::SetOmega:
		case EAnimationHookType::TextureVelocityPart:
			return ReadAnimationHookPayload(Reader, 12, OutHook);
		case EAnimationHookType::TransparentPart:
		case EAnimationHookType::LuminousPart:
		case EAnimationHookType::DiffusePart:
		case EAnimationHookType::SoundTweaked: // wave, probability, priority, volume (#5848)
			return ReadAnimationHookPayload(Reader, 16, OutHook);
		case EAnimationHookType::Attack:
			return ReadAnimationHookPayload(Reader, 28, OutHook);
		case EAnimationHookType::CreateParticle:
		case EAnimationHookType::CreateBlockingParticle:
			return ReadAnimationHookPayload(Reader, 40, OutHook);
		}
		return false;
	}

	bool DecodeDatPhysicsStateScript(const uint8_t* Bytes, size_t Size, FDatPhysicsStateScript& OutScript)
	{
		OutScript = {};
		FByteReader Reader(Bytes, Size);
		uint32_t Id = 0;
		uint32_t Count = 0;
		Reader.ReadU32(Id);
		Reader.ReadU32(Count);
		if ((Id >> 24) != 0x33 || Count > Reader.GetRemaining() / 16)
		{
			return false;
		}
		FDatPhysicsStateScript Script{};
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			double Time = 0.0;
			FDatAnimationHook Hook{};
			if (!Reader.ReadF64(Time) || !std::isfinite(Time) || !ReadAnimationHook(Reader, Hook))
			{
				return false;
			}
			Script.Length = std::max(Script.Length, Time);
			if (Hook.Type == EAnimationHookType::Scale)
			{
				FByteReader Payload(Hook.Payload.data(), Hook.PayloadSize);
				float Scale = 0.0f;
				float Duration = 0.0f;
				Payload.ReadF32(Scale);
				Payload.ReadF32(Duration);
				if (Scale > 0.0f && std::isfinite(Scale) && Duration < 0.0002f)
				{
					Script.ScaleHooks.push_back({Time, Scale});
				}
			}
			else if (Hook.Type == EAnimationHookType::SetLight)
			{
				FByteReader Payload(Hook.Payload.data(), Hook.PayloadSize);
				uint32_t Enabled = 0;
				Payload.ReadU32(Enabled);
				Script.LightHooks.push_back({Time, Enabled != 0});
			}
			else if (FHookSound Sound; ReadHookSound(Hook, Sound))
			{
				Script.SoundHooks.push_back({Time, Sound});
			}
			else if (Hook.Type == EAnimationHookType::CallPES)
			{
				FDatSoundScriptCall Call;
				FByteReader Payload(Hook.Payload.data(), Hook.PayloadSize);
				if (Payload.ReadU32(Call.ScriptId) && (Call.ScriptId >> 24) == 0x33 &&
					Payload.ReadF32(Call.Pause) && std::isfinite(Call.Pause) && Call.Pause >= 0.0f)
				{
					Script.SoundHooks.push_back({Time, Call});
				}
			}
		}
		std::stable_sort(Script.ScaleHooks.begin(), Script.ScaleHooks.end(),
			[](const FDatScaleHook& Left, const FDatScaleHook& Right) { return Left.Time < Right.Time; });
		std::stable_sort(Script.LightHooks.begin(), Script.LightHooks.end(),
			[](const FDatLightHook& Left, const FDatLightHook& Right) { return Left.Time < Right.Time; });
		std::stable_sort(Script.SoundHooks.begin(), Script.SoundHooks.end(),
			[](const FDatTimedSound& Left, const FDatTimedSound& Right) { return Left.Time < Right.Time; });
		OutScript = std::move(Script);
		return true;
	}

	uint32_t SelectDatPhysicsScript(const uint8_t* Bytes, size_t Size, uint32_t ScriptType, float Intensity)
	{
		FByteReader Reader(Bytes, Size);
		uint32_t Id = 0;
		uint32_t Count = 0;
		Reader.ReadU32(Id);
		Reader.ReadU32(Count);
		if ((Id >> 24) != 0x34 || Count > Reader.GetRemaining() / 8)
		{
			return 0;
		}
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			uint32_t Type = 0;
			uint32_t Entries = 0;
			if (!Reader.ReadU32(Type) || !Reader.ReadU32(Entries) || Entries > Reader.GetRemaining() / 8)
			{
				return 0;
			}
			for (uint32_t Entry = 0; Entry < Entries; ++Entry)
			{
				float MaximumIntensity = 0.0f;
				uint32_t Script = 0;
				Reader.ReadF32(MaximumIntensity);
				Reader.ReadU32(Script);
				if (Type == ScriptType && Intensity <= MaximumIntensity)
				{
					return Script;
				}
			}
			if (Type == ScriptType)
			{
				return 0;
			}
		}
		return 0;
	}

	bool DecodeDatAnimation(const uint8_t* Bytes, size_t Size, FDatAnimation& OutAnimation)
	{
		OutAnimation = {};
		FByteReader Reader(Bytes, Size);
		FDatAnimation Animation{};
		uint32_t FrameCount = 0;
		Reader.ReadU32(Animation.Id);
		Reader.ReadU32(Animation.Flags);
		Reader.ReadU32(Animation.PartCount);
		Reader.ReadU32(FrameCount);
		if (Reader.HasFailed() || (Animation.Id >> 24) != 3 ||
			Animation.PartCount > 0x7FFFFFFFu || FrameCount > 0x7FFFFFFFu)
		{
			return false;
		}
		if (FrameCount != 0)
		{
			const bool bHasRoot = (Animation.Flags & 1) != 0;
			const size_t BytesPerFrameAvailable = Reader.GetRemaining() / FrameCount;
			const size_t FixedFrameBytes = sizeof(uint32_t) + (bHasRoot ? AnimationTransformSize : 0);
			if (BytesPerFrameAvailable < FixedFrameBytes ||
				Animation.PartCount > (BytesPerFrameAvailable - FixedFrameBytes) / AnimationTransformSize)
			{
				return false;
			}
			if (bHasRoot)
			{
				Animation.RootFrames.resize(FrameCount);
				for (FDatFrame& Transform : Animation.RootFrames)
				{
					Transform = ReadAnimationTransform(Reader);
				}
			}
		}
		for (uint32_t Index = 0; Index < FrameCount; ++Index)
		{
			if (Animation.PartCount > Reader.GetRemaining() / AnimationTransformSize)
			{
				return false;
			}
			FDatAnimationFrame& Frame = Animation.Frames.emplace_back();
			Frame.Parts.resize(Animation.PartCount);
			for (FDatFrame& Transform : Frame.Parts)
			{
				Transform = ReadAnimationTransform(Reader);
			}
			uint32_t HookCount = 0;
			if (!Reader.ReadU32(HookCount) || HookCount > Reader.GetRemaining() / 8)
			{
				return false;
			}
			for (uint32_t HookIndex = 0; HookIndex < HookCount; ++HookIndex)
			{
				if (!ReadAnimationHook(Reader, Frame.Hooks.emplace_back()))
				{
					return false;
				}
			}
		}
		if (Reader.HasFailed() || Reader.GetRemaining())
		{
			return false;
		}
		OutAnimation = std::move(Animation);
		return true;
	}
}
