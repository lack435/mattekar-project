#pragma once

#include "AcAuthoredPropPolicy.h"
#include "AcFireProfiles.h"
#include "AcFixtureLight.h"
#include "Math/Color.h"
#include "Math/Vector.h"

/**
 * The light looks of fixtures whose fire the kit draws (docs/fire.md): what UAcSetupLightService writes over a
 * setup's own light while its fire burns. The flames themselves are AcFireProfiles.h's.
 */
namespace AcFire
{
	/**
	 * The remastered light for a setup whose fire the kit draws, or null: what
	 * UAcSetupLightService writes over the setup's own light while the fire burns. Its room
	 * tuning reaches interior placements only (AcFixtureLight).
	 */
	// The standing candle's dungeon light: reach (m), falloff exponent and intensity over the policy's.
	inline constexpr float CandleRoomRangeM = 6.f;
	inline constexpr float CandleRoomFalloff = 1.6f;
	inline constexpr float CandleRoomIntensity = 3.f;
	// The orange cup sconce's dungeon light, the same way.
	inline constexpr float SconceRoomRangeM = 7.f;
	inline constexpr float SconceRoomFalloff = 1.6f;
	inline constexpr float SconceRoomIntensity = 4.f;

	inline const AcFixtureLight::FProfile* FindLightLook(uint32 SetupId)
	{
		// Reviewed 2026-10-26: the concept's deep orange made the room hard to read; this amber keeps the firelight and
		// the surfaces legible. In a room, falloff 1.6 pools the light around the fire instead of washing the room evenly.
		static const AcFixtureLight::FProfile Brazier{FLinearColor(1.f, .45f, .18f), {}, 30.f, {11.f, 1.6f, 1.5f}};
		// Magical (green, blue, purple) stone braziers keep their colour. Indoors, separate pools
		// leave the Sanctuary stone and central drop readable instead of washing the whole room in it.
		static const AcFixtureLight::FProfile MagicalBrazier{{}, {}, 30.f, {6.f, 2.2f, .7f}};
		// The standing candle (UAcStandingCandleComponent), lit or with its lit twin's light (#3727): retail's
		// candle light barely reached past the stand, so a dungeon's candle pools its light round it.
		// Building rooms (Holtburg's) were already lit to taste and keep the policy.
		static const AcFixtureLight::FProfile Candle{{}, {}, 0.f,
			{CandleRoomRangeM, CandleRoomFalloff, CandleRoomIntensity, /*bDungeonOnly*/ true}};
		// The orange cup sconces (UAcCupSconceComponent, #3727) while the kit's fire burns in the bowl:
		// a fire bowl pools more light round a dungeon wall than a candle.
		static const AcFixtureLight::FProfile Sconce{{}, CupSconceLightCm, CupSconceLightSourceCm,
			{SconceRoomRangeM, SconceRoomFalloff, SconceRoomIntensity, /*bDungeonOnly*/ true}};
		// The magic sconces (#3855) keep their own light, brighter, their colour flooding the room; it
		// only burns in their flame, as the orange ones' does.
		static const AcFixtureLight::FProfile MagicSconce{{}, CupSconceLightCm, CupSconceLightSourceCm, {}};
		// The festival light (#4586): among its four candles, as broad as their spread, pooled and brighter for four flames.
		static const AcFixtureLight::FProfile CandleTree{{}, FVector(-3., -4., 230.), 35.f, {CandleRoomRangeM, CandleRoomFalloff, 4.f}};
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::CandleTree) { return &CandleTree; }
		// The gilded wall sconce (#4586), lit as a torch (AcTorchLight::IsMagicTorch) with retail's reach and falloff:
		// high in its flame and clear of the bowl, where retail's rim-height light cut off the floor; a flame-sized source.
		static const AcFixtureLight::FProfile GildedSconce{{}, FVector(12., 0., 42.), 6.f, {}};
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::BlueWallTorch) { return &GildedSconce; }
		// The coal pedestal (#4561) while its fire burns: the coal braziers' amber, not retail's yellow, over the bowl.
		static const AcFixtureLight::FProfile CoalPedestal{Brazier.Colour, FVector(0, 0, 45), 30.f, {8.f, 1.6f, 1.5f}};
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::CoalPedestal) { return &CoalPedestal; }
		// The square coal pit (#4687) keeps its own reach, but its light stands 3 cm over the origin, under the coal bed inside
		// the solid bowl, whose walls cut it off from the room: while the fire burns it lights from over the bowl in the coal
		// braziers' amber, as the pedestal's (the same bowl, the same frame), not retail's pale yellow (reviewed live).
		static const AcFixtureLight::FProfile SquareCoalPit{Brazier.Colour, FVector(0, 0, 45), 30.f, {}};
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::SquareCoalPit) { return &SquareCoalPit; }
		// The lever candle (#4586) lights as its dungeon's wall torch (0x0200026D): the torch treatment, reach and about
		// its brightness, from just over its wick, not 2 m off as retail's stood (reviewed live beside a 0x003B torch).
		static const AcFixtureLight::FProfile BracketCandle{{}, FVector(0, -26.5, 65), 4.f, {9.f, 0.f, 1.5f, true}};
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::BracketCandle) { return &BracketCandle; }
		// The oil lamp while its wick burns: candlelight from the flame at its spout, soft and pooled, not retail's flat white.
		static const AcFixtureLight::FProfile OilLamp{FLinearColor(1.f, .55f, .24f), FVector(.8, -33.5, 32), 8.f, {5.f, 1.6f, 1.f}};
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::OilLamp) { return &OilLamp; }
		// Every stone brazier variant (#4029): amber, or its own magical colour.
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::StoneBrazier)
		{
			return AcAuthoredProp::IsMagicalStoneBrazier(SetupId) ? &MagicalBrazier : &Brazier;
		}
		// The fort brazier under any of its setups (the same model placed under several).
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::FortBrazier) { return &Brazier; }
		// The hanging coal brazier (#3668): retail's dim orange glow left dungeon halls dark. The fort brazier's amber
		// among its fires (its 1.37x twin's emitter scaled with it), a little stronger: it hangs high and lights a hall.
		static const AcFixtureLight::FRoomTuning CoalBrazierRoom{11.f, 1.6f, 2.f};
		static const AcFixtureLight::FProfile CoalBrazierLight{Brazier.Colour, CoalBrazierLightCm, 30.f, CoalBrazierRoom};
		static const AcFixtureLight::FProfile TallBrazierLight{Brazier.Colour, CoalBrazierLightCm * 1.37, 30.f, CoalBrazierRoom};
		// This three-bowl ceiling fixture reaches 35 m at dungeon scale (14 x 2.5).
		static const AcFixtureLight::FProfile ThreeBowlCeilingLight{Brazier.Colour, CoalBrazierLightCm * 1.37, 30.f,
			{14.f, 1.6f, 2.f, false, 14.f / 11.f}};
		if (SetupId == 0x02000356) { return &ThreeBowlCeilingLight; }
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::CoalBrazier) { return &CoalBrazierLight; }
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::TallBrazier) { return &TallBrazierLight; }
		switch (SetupId)
		{
		case 0x02000624: return &Brazier;
		case 0x02001777: case 0x020001F6: case 0x020001F7: case 0x020001F8: case 0x0200031C: return &Sconce;
		case 0x020005C0: case 0x020005C1: case 0x020005C2: case 0x020005C3: case 0x02001A7D: return &MagicSconce;
		// The lit tall stands (0x020005D8, 0x020016B3) are the candle indoors; outdoors, as the street lamp,
		// no room or dungeon tuning reaches them (AcFixtureLight::Resolve).
		case 0x020005D9: case 0x0200190D: case 0x02001AAF: case 0x02001AAE: case 0x020005D8: case 0x020016B3: case 0x02001951:
			return &Candle;
		default: return nullptr;
		}
	}
}
