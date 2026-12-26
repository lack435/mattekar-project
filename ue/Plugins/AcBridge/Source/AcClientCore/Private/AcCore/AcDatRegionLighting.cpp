#include "AcCore/AcDatRegionLighting.h"

#include "AcCore/AcEnvironmentOverride.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcSkyKeyframeInterval.h"
#include "AcDatReader.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace AcCore
{
	bool FDatRegionLighting::Load(const FDatContainer& Portal)
	{
		constexpr uint32_t RegionId = 0x13000000u;
		std::vector<uint8_t> Bytes;
		if (!Portal.ReadBytes(RegionId, Bytes))
		{
			*this = {};
			return false;
		}
		return Decode(Bytes.data(), Bytes.size());
	}

	bool FDatRegionLighting::Decode(const uint8_t* Bytes, size_t Size)
	{
		*this = {};
		FDatReader Reader(Bytes, Size);
		FDatRegionLighting Result;
		std::array<float, 256> Heights{};
		if (!ReadDatRegionHeights(Reader, Heights) || !Reader.GetByteReader().ReadF64(Result.ZeroTime))
		{
			return false;
		}
		Result.ZeroYear = Reader.U32();
		Result.DayLength = Reader.Float();
		Result.DaysPerYear = Reader.U32();
		if (!std::isfinite(Result.ZeroTime) || !std::isfinite(Result.DayLength) ||
			Result.DayLength <= 0.0f || !Result.DaysPerYear)
		{
			return false;
		}
		Reader.SkipPackedString(); // Year specifier.
		for (size_t Count = Reader.Count(10); Count; --Count)
		{
			Reader.Skip(8); // Time-of-day fractions and night flags.
			Reader.SkipPackedString();
		}
		for (size_t Count = Reader.Count(2); Count; --Count)
		{
			Reader.SkipPackedString(); // Weekdays.
		}
		for (size_t Count = Reader.Count(6); Count; --Count)
		{
			Reader.Skip(4); // Season start day.
			Reader.SkipPackedString();
		}
		if (!(Reader.U32() & 0x10u)) // Sky part.
		{
			return false;
		}
		if (!Reader.GetByteReader().ReadF64(Result.SkyPeriodSeconds) ||
			!Reader.GetByteReader().ReadF64(Result.LightPeriodSeconds) ||
			!std::isfinite(Result.SkyPeriodSeconds) || !std::isfinite(Result.LightPeriodSeconds) ||
			Result.SkyPeriodSeconds < 0.0 || Result.LightPeriodSeconds < 0.0)
		{
			return false;
		}
		Result.DayGroups.resize(Reader.Count(14));
		for (FDayGroup& Group : Result.DayGroups)
		{
			Reader.Skip(4); // Authored chance; day selection uses the group count.
			Reader.SkipPackedString();
			// The moving cloud layer: the first slot with properties 0x2 in the low three bits,
			// a scrolling texture and a GfxObj.
			std::optional<uint32_t> CloudSlot;
			Group.SkySlots.resize(Reader.Count(36));
			for (uint32_t Slot = 0; Slot < Group.SkySlots.size(); ++Slot)
			{
				FSkySlot& Object = Group.SkySlots[Slot];
				Object.Begin = Reader.Float();
				Object.End = Reader.Float();
				Object.BeginAngle = Reader.Float();
				Object.EndAngle = Reader.Float();
				Object.VelocityX = Reader.Float();
				Object.VelocityY = Reader.Float();
				Object.DefaultGfxId = Reader.U32();
				Object.PesId = Reader.U32();
				Object.Properties = Reader.U32();
				if (!CloudSlot && (Object.Properties & 7u) == 2u && (Object.VelocityX != 0.0f || Object.VelocityY != 0.0f) &&
					(Object.DefaultGfxId >> 24) == 1u)
				{
					CloudSlot = Slot;
					Group.CloudGfxId = Object.DefaultGfxId;
				}
			}
			bool bCloudValid = CloudSlot.has_value();
			bool bFogValid = true;
			Group.Keys.resize(Reader.Count(48));
			float Previous = 0.0f;
			for (FKeyframe& Key : Group.Keys)
			{
				Key.Phase = Reader.Float();
				Key.SunIntensity = Reader.Float();
				Key.Heading = Reader.Float();
				Key.Pitch = Reader.Float();
				Key.SunColor = Reader.U32();
				Key.AmbientIntensity = Reader.Float();
				Key.AmbientColor = Reader.U32();
				if (!(Key.Phase >= Previous && Key.Phase < 1.0f) || !std::isfinite(Key.SunIntensity) ||
					!std::isfinite(Key.Heading) || !std::isfinite(Key.Pitch) || !std::isfinite(Key.AmbientIntensity))
				{
					return false;
				}
				Previous = Key.Phase;
				Key.FogNear = Reader.Float();
				Key.FogFar = Reader.Float();
				Key.FogColor = Reader.U32();
				Key.bFogEnabled = Reader.U32() != 0;
				bFogValid = bFogValid && std::isfinite(Key.FogNear) && std::isfinite(Key.FogFar);

				// Only keyframes that replace sky objects carry the cloud schedule, and each must
				// relight the cloud slot.
				const size_t ReplacementCount = Reader.Count(24);
				std::optional<FCloudKeyframe> Cloud;
				for (size_t Replacement = 0; Replacement < ReplacementCount; ++Replacement)
				{
					const uint32_t Slot = Reader.U32();
					const uint32_t GfxId = Reader.U32();
					const float Rotation = Reader.Float();
					const float Transparency = Reader.Float();
					const float Luminosity = Reader.Float();
					const float MaxBright = Reader.Float();
					if (Slot < Group.SkySlots.size())
					{
						Key.Replacements.push_back({Slot, GfxId, Rotation, Transparency, Luminosity, MaxBright});
					}
					if (!Cloud && CloudSlot && Slot == *CloudSlot)
					{
						Cloud = FCloudKeyframe{Key.Phase, Luminosity, MaxBright};
						bCloudValid = bCloudValid && (GfxId == 0 || GfxId == Group.CloudGfxId) &&
							std::isfinite(Luminosity) && Luminosity > 0.0f && std::isfinite(MaxBright) && MaxBright > 0.0f;
					}
				}
				if (ReplacementCount && bCloudValid)
				{
					bCloudValid = Cloud.has_value();
					if (Cloud)
					{
						Group.Cloud.push_back(*Cloud);
					}
				}
			}
			if (!bFogValid)
			{
				for (FKeyframe& Key : Group.Keys)
				{
					Key.bFogEnabled = false;
				}
			}
			if (!bCloudValid)
			{
				Group.Cloud.clear();
				Group.CloudGfxId = 0;
			}
		}
		if (!Reader.IsValid() || Result.DayGroups.empty())
		{
			return false;
		}
		*this = std::move(Result);
		return true;
	}

	static uint32_t InterpolateSkyColor(uint32_t From, uint32_t To, float Fraction)
	{
		uint32_t Result = 0xFF000000u;
		for (uint32_t Shift : {0u, 8u, 16u})
		{
			const double First = (From >> Shift) & 0xffu;
			const double Second = (To >> Shift) & 0xffu;
			const int Channel = static_cast<int>(std::fmod(std::trunc(First + (Second - First) * Fraction), 256.0));
			Result |= static_cast<uint32_t>(static_cast<uint8_t>(Channel)) << Shift;
		}
		return Result;
	}

	// Fog channels interpolate in float before truncation, unlike the lighting colors above.
	static uint32_t InterpolateFogColor(uint32_t From, uint32_t To, float Fraction)
	{
		uint32_t Result = 0xFF000000u;
		for (uint32_t Shift : {0u, 8u, 16u})
		{
			const float First = static_cast<float>((From >> Shift) & 0xffu);
			const float Second = static_cast<float>((To >> Shift) & 0xffu);
			Result |= static_cast<uint32_t>(static_cast<uint8_t>(static_cast<int>(First + Fraction * (Second - First)))) << Shift;
		}
		return Result;
	}

	uint32_t ScaleAmbient(uint32_t Color, float Level)
	{
		uint32_t Result = 0xFF000000u;
		for (uint32_t Shift : {0u, 8u, 16u})
		{
			const float Channel = static_cast<float>((Color >> Shift) & 0xffu);
			const float Scaled = std::clamp(Channel / 255.0f * Level, 0.0f, 1.0f);
			Result |= static_cast<uint32_t>(Scaled * 255.0f + 0.5f) << Shift;
		}
		return Result;
	}

	std::optional<FRegionDayPhase> FDatRegionLighting::FindDayPhase(double GameTime) const
	{
		const double CalendarTime = GameTime + ZeroTime;
		if (DayGroups.empty() || !(GameTime >= 0.0) || !std::isfinite(CalendarTime) || CalendarTime < 0.0)
		{
			return std::nullopt;
		}
		const double Day = std::floor(CalendarTime / DayLength);
		const uint32_t CalendarDay = static_cast<uint32_t>(std::fmod(Day, 4294967296.0)) + ZeroYear * DaysPerYear;
		const uint32_t Hash = CalendarDay * 0x6A42FDB2u - 0x7541E9AEu;
		const uint32_t DayGroup = static_cast<uint32_t>((uint64_t{Hash} * DayGroups.size()) >> 32);
		const float Phase = static_cast<float>(std::fmod(CalendarTime, double{DayLength}) / DayLength);
		return FRegionDayPhase{DayGroup, Phase};
	}

	std::optional<FRegionFogSample> FDatRegionLighting::SampleFog(const FRegionDayPhase& DayPhase) const
	{
		if (DayPhase.DayGroup >= DayGroups.size())
		{
			return std::nullopt;
		}
		const std::vector<FKeyframe>& Keys = DayGroups[DayPhase.DayGroup].Keys;
		const std::optional<FSkyKeyframeInterval> Interval = FindSkyKeyframeInterval(Keys.size(), DayPhase.Phase,
			[&Keys](size_t Index) { return Keys[Index].Phase; });
		if (!Interval)
		{
			return std::nullopt;
		}
		const FKeyframe& From = Keys[Interval->From];
		const FKeyframe& To = Keys[Interval->To];
		if (!(From.bFogEnabled && To.bFogEnabled))
		{
			return std::nullopt;
		}
		const float Fraction = Interval->Fraction;
		return FRegionFogSample{
			From.FogNear + (To.FogNear - From.FogNear) * Fraction,
			From.FogFar + (To.FogFar - From.FogFar) * Fraction,
			InterpolateFogColor(From.FogColor, To.FogColor, Fraction),
		};
	}

	FRegionFogSample FDatRegionLighting::SampleDeviceFog(const FRegionDayPhase& DayPhase, bool bEnclosed,
		const FEnvironmentOverride* Environment)
	{
		if (!bEnclosed)
		{
			if (const std::optional<FRegionFogSample> Sample = SampleFog(DayPhase))
			{
				RetainedDeviceFog = *Sample;
				if (Environment)
				{
					Environment->ApplyFog(RetainedDeviceFog);
				}
			}
		}
		return RetainedDeviceFog;
	}

	std::optional<FRegionCloudSample> FDatRegionLighting::SampleCloud(const FRegionDayPhase& DayPhase) const
	{
		if (DayPhase.DayGroup >= DayGroups.size())
		{
			return std::nullopt;
		}
		const FDayGroup& Group = DayGroups[DayPhase.DayGroup];
		const std::vector<FCloudKeyframe>& Keys = Group.Cloud;
		const std::optional<FSkyKeyframeInterval> Interval = FindSkyKeyframeInterval(Keys.size(), DayPhase.Phase,
			[&Keys](size_t Index) { return Keys[Index].Phase; });
		if (!Interval)
		{
			return std::nullopt;
		}
		const FCloudKeyframe& From = Keys[Interval->From];
		const FCloudKeyframe& To = Keys[Interval->To];
		const float Fraction = Interval->Fraction;
		constexpr float PercentToScalar = 0.01f;
		return FRegionCloudSample{
			Group.CloudGfxId,
			(From.Luminosity + (To.Luminosity - From.Luminosity) * Fraction) * PercentToScalar,
			(From.MaxBright + (To.MaxBright - From.MaxBright) * Fraction) * PercentToScalar,
		};
	}

	bool FDatRegionLighting::SampleSkyRows(const FRegionDayPhase& DayPhase, std::vector<FRegionSkyRow>& OutRows) const
	{
		OutRows.clear();
		if (DayPhase.DayGroup >= DayGroups.size())
		{
			return false;
		}
		const FDayGroup& Group = DayGroups[DayPhase.DayGroup];
		const std::vector<FKeyframe>& Keys = Group.Keys;
		const std::optional<FSkyKeyframeInterval> Interval = FindSkyKeyframeInterval(Keys.size(), DayPhase.Phase,
			[&Keys](size_t Index) { return Keys[Index].Phase; });
		if (!Interval)
		{
			return false;
		}
		const auto FindReplacement = [](const FKeyframe& Key, uint32_t Slot) -> const FSkyReplacement*
		{
			const auto It = std::find_if(Key.Replacements.begin(), Key.Replacements.end(),
				[Slot](const FSkyReplacement& Replacement) { return Replacement.Slot == Slot; });
			return It == Key.Replacements.end() ? nullptr : &*It;
		};
		const float Phase = DayPhase.Phase;
		const double Fraction = Interval->Fraction;
		const auto Interpolate = [Fraction](float First, float Second)
		{
			return static_cast<float>(static_cast<double>(First) + (static_cast<double>(Second) - First) * Fraction);
		};
		OutRows.resize(Group.SkySlots.size());
		for (uint32_t Slot = 0; Slot < Group.SkySlots.size(); ++Slot)
		{
			const FSkySlot& Object = Group.SkySlots[Slot];
			FRegionSkyRow& Row = OutRows[Slot];
			const bool bInside = Object.Begin == Object.End || (Phase > Object.Begin && Phase < Object.End);
			Row.GfxId = bInside ? Object.DefaultGfxId : 0;
			Row.PesId = Object.PesId;
			Row.Properties = Object.Properties;
			Row.VelocityX = Object.VelocityX;
			Row.VelocityY = Object.VelocityY;
			Row.Arc = Object.Begin == Object.End ? Object.BeginAngle : static_cast<float>(
				static_cast<double>(Object.BeginAngle) + (static_cast<double>(Object.EndAngle) - Object.BeginAngle) *
				((static_cast<double>(Phase) - Object.Begin) / (static_cast<double>(Object.End) - Object.Begin)));
			const FSkyReplacement* From = FindReplacement(Keys[Interval->From], Slot);
			if (!From)
			{
				continue;
			}
			if (From->GfxId != 0)
			{
				Row.GfxId = From->GfxId;
			}
			if (From->Rotation != 0.0f)
			{
				Row.Heading = From->Rotation;
			}
			const FSkyReplacement* To = FindReplacement(Keys[Interval->To], Slot);
			if (!To)
			{
				continue;
			}
			if (From->Transparency >= 0.0f && To->Transparency >= 0.0f)
			{
				Row.Transparency = Interpolate(From->Transparency, To->Transparency);
			}
			if (From->Luminosity > 0.0f && To->Luminosity > 0.0f)
			{
				Row.Luminosity = Interpolate(From->Luminosity, To->Luminosity);
			}
			if (From->MaxBright > 0.0f && To->MaxBright > 0.0f)
			{
				Row.MaxBright = Interpolate(From->MaxBright, To->MaxBright);
			}
		}
		return true;
	}

	bool FDatRegionLighting::HasVisibleWeatherSource(const FRegionDayPhase& DayPhase,
		bool (&IsVisible)(uint32_t GfxId, float Transparency)) const
	{
		std::vector<FRegionSkyRow> Rows;
		if (!SampleSkyRows(DayPhase, Rows))
		{
			return false;
		}
		const std::vector<FSkySlot>& Slots = DayGroups[DayPhase.DayGroup].SkySlots;
		for (size_t Slot = 0; Slot < Rows.size(); ++Slot)
		{
			const FSkySlot& Object = Slots[Slot];
			if ((Object.Properties & 0x4u) != 0 && Object.Begin >= 0.0f && Object.Begin <= 1.0f &&
				Object.End >= 0.0f && Object.End <= 1.0f && IsVisible(Rows[Slot].GfxId, Rows[Slot].Transparency))
			{
				return true;
			}
		}
		return false;
	}

	size_t SelectCelestialBodies(const std::vector<FRegionSkyRow>& Rows, FCelestialBody* OutBodies, size_t Capacity)
	{
		size_t Count = 0;
		for (const FRegionSkyRow& Row : Rows)
		{
			if (Count == Capacity)
			{
				break;
			}
			if (Row.GfxId == 0 || Row.PesId != 0 || (Row.Properties & 0x4u) != 0 ||
				!std::isfinite(Row.Heading) || !std::isfinite(Row.Arc) || !std::isfinite(Row.Transparency))
			{
				continue;
			}
			OutBodies[Count++] = {Row.GfxId, Row.Heading, Row.Arc, Row.Transparency};
		}
		return Count;
	}

	FSkyBackdropRows SelectSkyBackdrop(const std::vector<FRegionSkyRow>& Rows)
	{
		FSkyBackdropRows Result;
		if (Rows.empty() || (Rows[0].GfxId >> 24) != 1u || (Rows[0].Properties & 5u) != 0)
		{
			return Result;
		}
		Result.DomeGfxId = Rows[0].GfxId;
		for (size_t Index = 0; Index < Rows.size(); ++Index)
		{
			const FRegionSkyRow& Row = Rows[Index];
			if ((Row.Properties & 7u) == 2u && (Row.GfxId >> 24) == 1u && Row.Transparency < 100.0f &&
				(Row.VelocityX != 0.0f || Row.VelocityY != 0.0f))
			{
				Result.CloudRow = Index;
				break;
			}
		}
		return Result;
	}

	void FSkyTextureScroll::Advance(uint32_t InGfxId, float VelocityX, float VelocityY, double Seconds)
	{
		if (InGfxId != GfxId)
		{
			// A new sky object starts its scroll at the texture origin.
			*this = {};
			GfxId = InGfxId;
		}
		if (!(Seconds > 0.0) || !std::isfinite(Seconds))
		{
			return;
		}
		if (U >= 1.0f)
		{
			U -= 1.0f;
		}
		if (V >= 1.0f)
		{
			V -= 1.0f;
		}
		U = static_cast<float>(U + VelocityX * Seconds);
		V = static_cast<float>(V + VelocityY * Seconds);
	}

	uint32_t CelestialVisibleSignature(const FCelestialBody* Bodies, size_t Count)
	{
		uint32_t Signature = 0;
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const float Transparency = Bodies[Index].Transparency;
			if (Transparency == -1.0f || (Transparency >= 0.0f && Transparency < 99.0f))
			{
				Signature += Bodies[Index].GfxId * 2654435761u;
			}
		}
		return Signature;
	}

	std::optional<FRegionLightingSample> FDatRegionLighting::Sample(double GameTime, bool bEnclosed)
	{
		const std::optional<FRegionDayPhase> DayPhase = FindDayPhase(GameTime);
		return DayPhase ? Sample(*DayPhase, bEnclosed) : std::nullopt;
	}

	std::optional<FRegionLightingSample> FDatRegionLighting::Sample(const FRegionDayPhase& DayPhase, bool bEnclosed)
	{
		const uint32_t DayGroup = DayPhase.DayGroup;
		if (DayGroup >= DayGroups.size())
		{
			return std::nullopt;
		}
		const float Phase = DayPhase.Phase;
		const std::vector<FKeyframe>& Keys = DayGroups[DayGroup].Keys;
		const std::optional<FSkyKeyframeInterval> Interval = FindSkyKeyframeInterval(Keys.size(), Phase,
			[&Keys](size_t Index) { return Keys[Index].Phase; });
		if (!Interval)
		{
			return std::nullopt;
		}
		FRegionLightingSample Result;
		Result.Phase = Phase;
		Result.DayGroup = DayGroup;
		constexpr float MinimumAmbient = 0.2f;
		Result.AmbientLevel = MinimumAmbient;
		Result.AmbientSourceColor = 0xFFFFFFFFu;
		if (!bEnclosed)
		{
			const FKeyframe& From = Keys[Interval->From];
			const FKeyframe& To = Keys[Interval->To];
			const auto Interpolate = [Fraction = Interval->Fraction](float First, float Second)
			{
				return static_cast<double>(First) + (static_cast<double>(Second) - First) * Fraction;
			};
			constexpr double RadiansPerDegree = 0.017453292519943295;
			const double Intensity = Interpolate(From.SunIntensity, To.SunIntensity);
			const double Heading = Interpolate(From.Heading, To.Heading) * RadiansPerDegree;
			const float Pitch = static_cast<float>(Interpolate(From.Pitch, To.Pitch) * RadiansPerDegree);
			const double Horizontal = Intensity * std::cos(Pitch);
			RetainedSunDirection = {
				static_cast<float>(Horizontal * std::sin(Heading)),
				static_cast<float>(Horizontal * std::cos(Heading)),
				static_cast<float>(Intensity * std::sin(Pitch)),
			};
			RetainedSunColor = InterpolateSkyColor(From.SunColor, To.SunColor, Interval->Fraction);
			Result.AmbientLevel = static_cast<float>(
				std::max(double{MinimumAmbient}, Interpolate(From.AmbientIntensity, To.AmbientIntensity)) +
				0.2f * std::abs(Intensity));
			Result.AmbientSourceColor = InterpolateSkyColor(From.AmbientColor, To.AmbientColor, Interval->Fraction);
		}
		Result.SunDirection = RetainedSunDirection;
		Result.SunColor = RetainedSunColor;
		Result.AmbientColor = ScaleAmbient(Result.AmbientSourceColor, Result.AmbientLevel);
		return Result;
	}
}
