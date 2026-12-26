#include "AcCore/AcDatRegionLighting.h"

#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <utility>

template <typename ValueType>
static void Append(std::vector<uint8_t>& Bytes, const ValueType& Value)
{
	const auto* Begin = reinterpret_cast<const uint8_t*>(&Value);
	Bytes.insert(Bytes.end(), Begin, Begin + sizeof(ValueType));
}

struct FFogKey
{
	float Near = 0.0f;
	float Far = 0.0f;
	uint32_t Color = 0;
	bool bEnabled = false;
};

struct FReplacement
{
	uint32_t Slot = 0;
	uint32_t GfxId = 0;
	float Luminosity = 0.0f;
	float MaxBright = 0.0f;
	float Transparency = 0.0f;
	float Rotation = 0.0f;
};

static void AppendKey(std::vector<uint8_t>& Bytes, float Phase, float SunIntensity, float Heading, float Pitch,
	uint32_t SunColor, float AmbientIntensity, uint32_t AmbientColor, const FFogKey& Fog = {},
	const std::vector<FReplacement>& Replacements = {})
{
	Append(Bytes, Phase);
	Append(Bytes, SunIntensity);
	Append(Bytes, Heading);
	Append(Bytes, Pitch);
	Append(Bytes, SunColor);
	Append(Bytes, AmbientIntensity);
	Append(Bytes, AmbientColor);
	Append(Bytes, Fog.Near);
	Append(Bytes, Fog.Far);
	Append(Bytes, Fog.Color);
	Append(Bytes, Fog.bEnabled ? 1u : 0u);
	Append(Bytes, static_cast<uint32_t>(Replacements.size()));
	for (const FReplacement& Replacement : Replacements)
	{
		Append(Bytes, Replacement.Slot);
		Append(Bytes, Replacement.GfxId);
		Append(Bytes, Replacement.Rotation);
		Append(Bytes, Replacement.Transparency);
		Append(Bytes, Replacement.Luminosity);
		Append(Bytes, Replacement.MaxBright);
	}
}

static void AppendSkyObject(std::vector<uint8_t>& Bytes, float VelocityX, float VelocityY, uint32_t GfxId,
	uint32_t Properties, float Begin = 0.0f, float End = 0.0f, float BeginAngle = 0.0f, float EndAngle = 0.0f,
	uint32_t PesId = 0)
{
	Append(Bytes, Begin);
	Append(Bytes, End);
	Append(Bytes, BeginAngle);
	Append(Bytes, EndAngle);
	Append(Bytes, VelocityX);
	Append(Bytes, VelocityY);
	Append(Bytes, GfxId);
	Append(Bytes, PesId);
	Append(Bytes, Properties);
}

// The region prefix through the sky's day-group count.
static std::vector<uint8_t> MakeRegionPrefix(uint32_t DayGroupCount)
{
	std::vector<uint8_t> Bytes;
	Append(Bytes, 0x13000000u);
	Append(Bytes, 0u);
	Append(Bytes, 3u);
	Bytes.insert(Bytes.end(), 4 + 32 + 256 * 4, 0); // Empty name, legacy land defs, heights.
	Append(Bytes, 2.0); // Calendar starts two seconds ahead of the clock.
	Append(Bytes, 1u); // Zero year.
	Append(Bytes, 8.0f); // Seconds per day.
	Append(Bytes, 3u); // Days per year.
	Bytes.insert(Bytes.end(), 16, 0); // Empty year string, times, weekdays and seasons.
	Append(Bytes, 0x10u); // Sky descriptor.
	Bytes.insert(Bytes.end(), 16, 0); // Sky and light update periods.
	Append(Bytes, DayGroupCount);
	return Bytes;
}

static std::vector<uint8_t> MakeRegion()
{
	std::vector<uint8_t> Bytes = MakeRegionPrefix(2);
	Bytes.insert(Bytes.end(), 12, 0); // Chance, empty name, zero sky objects.
	Append(Bytes, 2u);
	AppendKey(Bytes, 0.0f, 0.25f, 90.0f, 0.0f, 0xff204080u, 0.10f, 0xff4060a0u);
	AppendKey(Bytes, 0.5f, 0.75f, 90.0f, 90.0f, 0xffe08081u, 0.35f, 0xff8080e0u);
	Bytes.insert(Bytes.end(), 12, 0);
	Append(Bytes, 1u);
	AppendKey(Bytes, 0.0f, 0.5f, 0.0f, 0.0f, 0xffffffffu, 0.40f, 0xffffffffu);
	return Bytes;
}

static bool Near(float Value, float Expected)
{
	return std::abs(Value - Expected) < 0.00001f;
}

// Fog and moving-cloud schedule (re/wire/native-region-lighting.md).
static void TestSkySchedule()
{
	constexpr uint32_t CloudGfx = 0x010015B6u;
	std::vector<uint8_t> Bytes = MakeRegionPrefix(2);

	// Group 0: a dome, then the scrolling cloud layer in slot 1.
	Bytes.insert(Bytes.end(), 8, 0); // Chance, empty name.
	Append(Bytes, 2u);
	AppendSkyObject(Bytes, 0.0f, 0.0f, 0x010015EEu, 0u);
	AppendSkyObject(Bytes, 0.02f, -1.7f, CloudGfx, 0x2u);
	Append(Bytes, 3u);
	AppendKey(Bytes, 0.0f, 0.0f, 0.0f, 0.0f, 0u, 0.2f, 0u, {10.0f, 100.0f, 0xff102030u, true},
		{{1u, 0u, 20.0f, 40.0f}});
	AppendKey(Bytes, 0.5f, 0.0f, 0.0f, 0.0f, 0u, 0.2f, 0u, {30.0f, 300.0f, 0xff305070u, true},
		{{0u, 0x010015EEu, 5.0f, 5.0f}, {1u, CloudGfx, 60.0f, 80.0f}});
	AppendKey(Bytes, 0.75f, 0.0f, 0.0f, 0.0f, 0u, 0.2f, 0u, {50.0f, 500.0f, 0xff000000u, false});

	// Group 1: a keyframe replaces objects but not the cloud slot, so the group has no cloud
	// schedule. Its fog color interpolates in float before truncation.
	Bytes.insert(Bytes.end(), 8, 0);
	Append(Bytes, 1u);
	AppendSkyObject(Bytes, 0.1f, 0.0f, CloudGfx, 0x2u);
	Append(Bytes, 2u);
	AppendKey(Bytes, 0.0f, 0.0f, 0.0f, 0.0f, 0u, 0.2f, 0u, {40.0f, 400.0f, 0xff000000u, true},
		{{5u, 0u, 20.0f, 40.0f}});
	AppendKey(Bytes, 0.75f, 0.0f, 0.0f, 0.0f, 0u, 0.2f, 0u, {40.0f, 400.0f, 0xff060606u, true});

	AcCore::FDatRegionLighting Region;
	assert(Region.Decode(Bytes.data(), Bytes.size()));

	// The calendar puts game time 8 at a quarter of day group 0, as Sample does.
	const auto DayPhase = Region.FindDayPhase(8.0);
	const auto Lighting = Region.Sample(8.0, false);
	assert(DayPhase && Lighting && DayPhase->DayGroup == Lighting->DayGroup && DayPhase->Phase == Lighting->Phase);
	assert(DayPhase->DayGroup == 0 && DayPhase->Phase == 0.25f);
	const auto Held = Region.Sample(AcCore::FRegionDayPhase{1u, 0.625f}, true);
	assert(Held && Held->DayGroup == 1 && Held->Phase == 0.625f && Held->AmbientColor == 0xff333333u);
	assert(!Region.Sample(AcCore::FRegionDayPhase{2u, 0.625f}, true));

	// Day: halfway between the first two keys.
	const auto DayFog = Region.SampleFog(*DayPhase);
	assert(DayFog && Near(DayFog->NearMeters, 20.0f) && Near(DayFog->FarMeters, 200.0f));
	assert(DayFog->Color == 0xff203850u);
	const AcCore::FRegionFogSample FreshFog = Region.SampleDeviceFog(*DayPhase, true);
	assert(FreshFog.NearMeters == 0.0f && FreshFog.FarMeters == 1000.0f && FreshFog.Color == 0xffffffffu);
	const AcCore::FRegionFogSample OutsideFog = Region.SampleDeviceFog(*DayPhase, false);
	assert(OutsideFog.NearMeters == 20.0f && OutsideFog.FarMeters == 200.0f && OutsideFog.Color == 0xff203850u);
	const auto DayCloud = Region.SampleCloud(*DayPhase);
	assert(DayCloud && DayCloud->GfxId == CloudGfx);
	assert(Near(DayCloud->Emissive, 0.4f) && Near(DayCloud->Diffuse, 0.6f));

	// Dusk: the fog interval ends on a disabled key, so there is no sample. The cloud schedule
	// has only the keys that replace objects, so it wraps from 0.5 to 0.
	const AcCore::FRegionDayPhase Dusk{0, 0.6f};
	assert(!Region.SampleFog(Dusk));
	assert(Region.SampleDeviceFog(Dusk, false).Color == OutsideFog.Color);
	const auto DuskCloud = Region.SampleCloud(Dusk);
	assert(DuskCloud && Near(DuskCloud->Emissive, 0.52f) && Near(DuskCloud->Diffuse, 0.72f));

	// Night: the last fog key is disabled through the wrap.
	const AcCore::FRegionDayPhase Night{0, 0.875f};
	assert(!Region.SampleFog(Night));
	const auto NightCloud = Region.SampleCloud(Night);
	assert(NightCloud && Near(NightCloud->Emissive, 0.3f) && Near(NightCloud->Diffuse, 0.5f));

	const AcCore::FRegionDayPhase Other{1, 0.9f};
	const auto OtherFog = Region.SampleFog(Other);
	assert(OtherFog && OtherFog->NearMeters == 40.0f && OtherFog->Color == 0xff020202u);
	const AcCore::FRegionFogSample EnclosedFog = Region.SampleDeviceFog(Other, true);
	assert(EnclosedFog.NearMeters == OutsideFog.NearMeters && EnclosedFog.FarMeters == OutsideFog.FarMeters &&
		EnclosedFog.Color == OutsideFog.Color);
	assert(Region.SampleDeviceFog(Other, false).Color == OtherFog->Color);
	assert(!Region.SampleCloud(Other));
	// 0 to 6 at a float fraction of 0.8333333 is 5 in float and 4 in double.
	const auto FloatFog = Region.SampleFog({1, 0.625f});
	assert(FloatFog && FloatFog->Color == 0xff050505u);
	assert(!Region.SampleFog({2, 0.5f}) && !Region.SampleCloud({2, 0.5f}));
}

static constexpr uint32_t RainGfx = 0x01004c42u;

static bool IsVisibleTestRain(uint32_t GfxId, float Transparency)
{
	return GfxId == RainGfx && (Transparency == -1.0f || (Transparency >= 0.0f && Transparency < 99.0f));
}

static void TestWeatherSchedule()
{
	std::vector<uint8_t> Bytes = MakeRegionPrefix(2);
	const auto AppendWeatherKey = [&Bytes](float Phase, const std::vector<FReplacement>& Replacements)
	{
		AppendKey(Bytes, Phase, 0.0f, 0.0f, 0.0f, 0u, 0.2f, 0u, {}, Replacements);
	};

	// A default rain slot has open boundaries. A non-weather slot cannot count as rain.
	Bytes.insert(Bytes.end(), 8, 0);
	Append(Bytes, 2u);
	AppendSkyObject(Bytes, 0.0f, 0.0f, RainGfx, 0x4u, 0.25f, 0.75f);
	AppendSkyObject(Bytes, 0.0f, 0.0f, RainGfx, 0u);
	Append(Bytes, 2u);
	AppendWeatherKey(0.0f, {});
	AppendWeatherKey(0.875f, {{0u, RainGfx, 0.0f, 0.0f, 100.0f}});

	// The from key can set a new GfxObj outside its default window. Transparency is
	// interpolated across the matching slots, including across midnight.
	Bytes.insert(Bytes.end(), 8, 0);
	Append(Bytes, 1u);
	AppendSkyObject(Bytes, 0.0f, 0.0f, 0u, 0x4u, 0.20f, 0.30f);
	Append(Bytes, 4u);
	AppendWeatherKey(0.0f, {{0u, RainGfx, 0.0f, 0.0f, 100.0f}});
	AppendWeatherKey(0.25f, {{0u, 0u, 0.0f, 0.0f, 100.0f}});
	AppendWeatherKey(0.50f, {{0u, RainGfx, 0.0f, 0.0f, 100.0f}});
	AppendWeatherKey(0.75f, {{0u, RainGfx, 0.0f, 0.0f, 98.0f}});

	AcCore::FDatRegionLighting Region;
	assert(Region.Decode(Bytes.data(), Bytes.size()));
	const auto IsRaining = [&Region](uint32_t Group, float Phase)
	{
		return Region.HasVisibleWeatherSource({Group, Phase}, IsVisibleTestRain);
	};
	assert(!IsRaining(0, 0.25f) && IsRaining(0, 0.50f) && !IsRaining(0, 0.75f));
	assert(IsRaining(0, 0.875f)); // No matching to key leaves the opaque sentinel.
	assert(!IsRaining(1, 0.125f) && !IsRaining(1, 0.375f));
	assert(!IsRaining(1, 0.625f) && IsRaining(1, 0.6875f));
	assert(IsRaining(1, 0.75f) && !IsRaining(1, 0.875f));
	assert(!IsRaining(2, 0.50f));
}

// Realized sky rows and the celestial cast (re/wire/native-region-sky.md).
static void TestSkyRows()
{
	constexpr uint32_t Dome = 0x010015EEu;
	constexpr uint32_t Sun = 0x01001348u;
	constexpr uint32_t Moon = 0x01001F67u;
	constexpr uint32_t OtherMoon = 0x01001F6Au;
	std::vector<uint8_t> Bytes = MakeRegionPrefix(1);
	Bytes.insert(Bytes.end(), 8, 0);
	Append(Bytes, 5u);
	AppendSkyObject(Bytes, 0.0f, 0.0f, Dome, 0u); // Always in its window.
	AppendSkyObject(Bytes, 0.0f, 0.0f, Sun, 0u, 0.25f, 0.75f, -20.0f, 200.0f);
	AppendSkyObject(Bytes, 0.0f, 0.0f, RainGfx, 0x4u); // Weather: never in the cast.
	AppendSkyObject(Bytes, 0.0f, 0.0f, 0x02000714u, 0u, 0.0f, 0.0f, 0.0f, 0.0f, 0x330007DBu); // Scripted.
	AppendSkyObject(Bytes, 0.0f, 0.0f, Moon, 0u, 0.8f, 0.95f, 0.0f, 100.0f);
	Append(Bytes, 2u);
	AppendKey(Bytes, 0.0f, 0.0f, 0.0f, 0.0f, 0u, 0.2f, 0u, {},
		{{1u, 0u, 10.0f, 20.0f, 50.0f}, {4u, OtherMoon, 0.0f, 0.0f, -1.0f, 30.0f}});
	AppendKey(Bytes, 0.5f, 0.0f, 0.0f, 0.0f, 0u, 0.2f, 0u, {}, {{1u, 0u, 30.0f, 0.0f, 0.0f}});

	AcCore::FDatRegionLighting Region;
	assert(Region.Decode(Bytes.data(), Bytes.size()));
	std::vector<AcCore::FRegionSkyRow> Rows;
	assert(Region.SampleSkyRows({0, 0.375f}, Rows) && Rows.size() == 5);

	// The dome has no replacement: default heading and the -1 sentinels.
	assert(Rows[0].GfxId == Dome && Rows[0].Arc == 0.0f && Rows[0].Heading == 0.0f);
	assert(Rows[0].Transparency == -1.0f && Rows[0].Luminosity == -1.0f && Rows[0].MaxBright == -1.0f);
	// The sun is a quarter of the way through its window. Transparency and luminosity interpolate
	// across the interval (fraction 0.75); maximum brightness needs both ends above 0.
	assert(Rows[1].GfxId == Sun && Near(Rows[1].Arc, 35.0f));
	assert(Near(Rows[1].Transparency, 12.5f) && Near(Rows[1].Luminosity, 25.0f) && Rows[1].MaxBright == -1.0f);
	assert(Rows[2].GfxId == RainGfx && (Rows[2].Properties & 0x4u) != 0);
	assert(Rows[3].PesId == 0x330007DBu);
	// Outside its window the moon keeps its extrapolated arc, and the current key's replacement
	// still substitutes its GfxObj and rotation. The next key has no match, so transparency stays -1.
	assert(Rows[4].GfxId == OtherMoon && Rows[4].Heading == 30.0f && Rows[4].Transparency == -1.0f);
	assert(std::abs(Rows[4].Arc - (-283.3333f)) < 0.001f);

	// The window is open: at its begin time the sun is not drawn.
	assert(Region.SampleSkyRows({0, 0.25f}, Rows) && Rows[1].GfxId == 0);

	assert(Region.SampleSkyRows({0, 0.375f}, Rows));
	std::array<AcCore::FCelestialBody, 8> Bodies{};
	assert(AcCore::SelectCelestialBodies(Rows, Bodies.data(), Bodies.size()) == 3);
	assert(Bodies[0].GfxId == Dome && Bodies[1].GfxId == Sun && Bodies[2].GfxId == OtherMoon);
	assert(Near(Bodies[1].Arc, 35.0f) && Bodies[2].Heading == 30.0f);
	assert(AcCore::SelectCelestialBodies(Rows, Bodies.data(), 2) == 2);

	// The signature counts visible bodies only and ignores order.
	const uint32_t Visible = AcCore::CelestialVisibleSignature(Bodies.data(), 3);
	std::swap(Bodies[0], Bodies[2]);
	assert(AcCore::CelestialVisibleSignature(Bodies.data(), 3) == Visible);
	Bodies[1].Transparency = 100.0f;
	assert(AcCore::CelestialVisibleSignature(Bodies.data(), 3) != Visible);
	assert(AcCore::CelestialVisibleSignature(Bodies.data(), 3) ==
		AcCore::CelestialVisibleSignature(&Bodies[0], 1) + AcCore::CelestialVisibleSignature(&Bodies[2], 1));

	assert(!Region.SampleSkyRows({1, 0.5f}, Rows) && Rows.empty());
}

// Original View's backdrop rows and the retail texture scroll.
static void TestSkyBackdrop()
{
	std::vector<AcCore::FRegionSkyRow> Rows(4);
	Rows[0].GfxId = 0x010015EEu;
	Rows[1].GfxId = 0x01004C35u; // A hidden cloud is skipped.
	Rows[1].Properties = 0x2u;
	Rows[1].VelocityX = 0.02f;
	Rows[1].Transparency = 100.0f;
	Rows[2].GfxId = 0x01004C36u;
	Rows[2].Properties = 0x2u;
	Rows[2].VelocityY = -1.7f;
	Rows[3] = Rows[2];
	Rows[3].GfxId = 0x01004C37u;
	const AcCore::FSkyBackdropRows Backdrop = AcCore::SelectSkyBackdrop(Rows);
	assert(Backdrop.DomeGfxId == 0x010015EEu && Backdrop.CloudRow == 2u);

	Rows[0].Properties = 0x4u; // A weather row 0 is no dome.
	assert(!AcCore::SelectSkyBackdrop(Rows).DomeGfxId && !AcCore::SelectSkyBackdrop(Rows).CloudRow);
	Rows[0].Properties = 0u;
	Rows[0].GfxId = 0;
	assert(!AcCore::SelectSkyBackdrop(Rows).DomeGfxId);
	assert(!AcCore::SelectSkyBackdrop({}).CloudRow);

	AcCore::FSkyTextureScroll Scroll;
	Scroll.Advance(0x01004C36u, 0.5f, -1.0f, 1.5);
	assert(Scroll.GetU() == 0.75f && Scroll.GetV() == -1.5f);
	// An offset at or above one loses one before the step; negative offsets keep accumulating.
	Scroll.Advance(0x01004C36u, 0.5f, -1.0f, 1.0);
	assert(Scroll.GetU() == 1.25f && Scroll.GetV() == -2.5f);
	Scroll.Advance(0x01004C36u, 0.5f, -1.0f, 0.5);
	assert(Scroll.GetU() == 0.5f && Scroll.GetV() == -3.0f);
	Scroll.Advance(0x01004C36u, 0.5f, -1.0f, -2.0); // No step backwards.
	assert(Scroll.GetU() == 0.5f);
	Scroll.Advance(0x01004C37u, 0.5f, -1.0f, 0.0); // A new cloud starts at the origin.
	assert(Scroll.GetU() == 0.0f && Scroll.GetV() == 0.0f);
}

// The refresh periods are the prefix's last two doubles before the day-group count. Zero decodes (every
// other fixture here); a negative one does not.
static void TestRefreshPeriods()
{
	AcCore::FDatRegionLighting Lighting;
	const size_t PrefixSize = MakeRegionPrefix(0).size();
	for (const size_t FromEnd : {size_t{20}, size_t{12}})
	{
		std::vector<uint8_t> Negative = MakeRegion();
		const double Period = -1.0;
		std::memcpy(Negative.data() + PrefixSize - FromEnd, &Period, sizeof(Period));
		assert(!Lighting.Decode(Negative.data(), Negative.size()));
	}
}

int main()
{
	std::vector<uint8_t> Bytes = MakeRegion();
	AcCore::FDatRegionLighting Lighting;
	assert(!Lighting.Sample(6.0, false));
	assert(Lighting.Decode(Bytes.data(), Bytes.size()));

	const auto FirstInterior = Lighting.Sample(10.0, true);
	assert(FirstInterior && FirstInterior->DayGroup == 0 && FirstInterior->Phase == 0.5f);
	const std::array<float, 3> DefaultSun{0.0f, 0.0f, -1.0f};
	assert(FirstInterior->SunDirection == DefaultSun && FirstInterior->SunColor == 0xffffffffu);
	assert(FirstInterior->AmbientSourceColor == 0xffffffffu && FirstInterior->AmbientLevel == 0.2f);
	assert(FirstInterior->AmbientColor == 0xff333333u);

	// Expected values use retail's scaled direction, encoded RGB interpolation,
	// ambient floor and byte packing, applied to the synthetic schedule above.
	const auto Night = Lighting.Sample(6.0, false);
	assert(Night && Night->DayGroup == 0 && Night->Phase == 0.0f);
	assert(std::abs(Night->SunDirection[0] - 0.25f) < 0.00001f);
	assert(Night->SunColor == 0xff204080u && Night->AmbientSourceColor == 0xff4060a0u);
	assert(Night->AmbientLevel == 0.25f && Night->AmbientColor == 0xff101828u);

	const auto Day = Lighting.Sample(10.0, false);
	assert(Day && Day->DayGroup == 0 && Day->Phase == 0.5f);
	assert(std::abs(Day->SunDirection[2] - 0.75f) < 0.00001f);
	assert(Day->SunColor == 0xffe08081u && Day->AmbientColor == 0xff404070u);

	// At the float32 phase immediately before the key, retail's 53-bit x87
	// interpolation still truncates the blue channel to 128.
	const double BeforeDayTime = 6.0 + double{std::nextafter(0.5f, 0.0f)} * 8.0;
	const auto BeforeDay = Lighting.Sample(BeforeDayTime, false);
	assert(BeforeDay && (BeforeDay->SunColor & 0xffu) == 128u);

	const auto Dusk = Lighting.Sample(12.0, false);
	assert(Dusk && Dusk->DayGroup == 0 && Dusk->Phase == 0.75f);
	assert(std::abs(Dusk->SunDirection[0] - 0.353553f) < 0.00001f);
	assert(std::abs(Dusk->SunDirection[2] - 0.353553f) < 0.00001f);
	assert(Dusk->SunColor == 0xff806080u && Dusk->AmbientSourceColor == 0xff6070c0u);
	assert(std::abs(Dusk->AmbientLevel - 0.325f) < 0.00001f && Dusk->AmbientColor == 0xff1f243eu);

	// Enclosure keeps the last outdoor direction and color across a day-group change.
	const auto Interior = Lighting.Sample(14.0, true);
	assert(Interior && Interior->DayGroup == 1 && Interior->Phase == 0.0f);
	assert(Interior && Interior->SunDirection == Dusk->SunDirection && Interior->SunColor == Dusk->SunColor);
	assert(Interior->AmbientSourceColor == 0xffffffffu && Interior->AmbientLevel == 0.2f);
	assert(Interior->AmbientColor == 0xff333333u);

	const auto NextDay = Lighting.Sample(14.0, false);
	assert(NextDay && NextDay->DayGroup == 1 && NextDay->Phase == 0.0f);
	assert(NextDay->SunDirection[1] == 0.5f && NextDay->AmbientColor == 0xff808080u);
	assert(Lighting.Decode(Bytes.data(), Bytes.size()));
	const auto NewWorldInterior = Lighting.Sample(14.0, true);
	assert(NewWorldInterior && NewWorldInterior->SunDirection == DefaultSun &&
		NewWorldInterior->SunColor == 0xffffffffu);

	Bytes.pop_back();
	assert(!Lighting.Decode(Bytes.data(), Bytes.size()));
	assert(!Lighting.Sample(12.0, false));

	TestRefreshPeriods();
	TestSkySchedule();
	TestWeatherSchedule();
	TestSkyRows();
	TestSkyBackdrop();
}
