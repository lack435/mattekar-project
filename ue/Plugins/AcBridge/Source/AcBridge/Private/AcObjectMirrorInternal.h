// Shared private scaffolding for the UAcObjectMirror translation units (AcObjectMirror.cpp,
// AcObjectMirrorObjectTick.cpp, AcObjectMirrorFixtures.cpp): the per-tick object-pass record
// TickDomain builds and its per-object phases read, and the authored-fixture admission policy
// shared by the fixture reconcile and its automation test. Split out of AcObjectMirror.cpp so
// those phases can live in their own TUs (#4019). Behavior is unchanged.
#pragma once

#include "AcAuthoredPropPolicy.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "Containers/Set.h"
#include "ac_bridge_protocol.h"

class UAcWorldStreamer;
struct FAcNativeOriginalViewFrame;

/** Reconcile the root of a mirrored static after mesh resolution and object flag changes. */
void ReconcileMirroredPropChannels(UStaticMeshComponent& Component, const AcObject& Object,
	bool bHeld, FAcActorMirrorState& State);

// A part-swapped item's ObjDesc look this frame (#8396): its SurfaceTexture changes and the composed palette its
// shifts agree on (empty when it has none or its parts disagree). Palette views the frame's palette channel.
struct FAcSwappedItemLook
{
	TMap<uint32, uint32> TextureRemap;
	TConstArrayView<uint32> Palette;
};

// The looks of the items PartSwaps names, from the frame's override and palette channels. A truncated channel
// contributes nothing and reports itself incomplete, so the item keeps the look it already has.
void AcCollectSwappedItemLooks(const AcBridgeFrame& Frame, const TMap<uint32, TArray<uint32>>& PartSwaps,
	TMap<uint32, FAcSwappedItemLook>& OutLooks, bool& bOutTextureRemapsComplete, bool& bOutPalettesComplete);

// TickDomain's per-tick object-pass inputs and accumulators, built right before the object loop and
// handed to TickMirroredObject and its phases. Every reference aliases a TickDomain local, which
// keeps owning (and, after the loop, publishing) the accumulated state.
struct UAcObjectMirror::FObjectTickPass
{
	const FAcFrameContextV2& Ctx;
	const FAcCoherentPresentationFrameV1& Presentation;
	UAcWorldStreamer* WeatherStreamer = nullptr;
	float Dt = 0.0f;
	bool bDomainProfile = false;
	float MirrorLocInterpSpeed = 0.0f;
	float MirrorRotInterpSpeed = 0.0f;
	float MirrorSnapStepSq = 0.0f;
	bool bModernRemoteSmoothing = false;
	bool bModernServerPath = false;
	FAcServerPathTuning ServerPathTuning;
	double ServerPathNowSeconds = 0.0;
	const FAcNativeOriginalViewFrame* LandingInputs = nullptr;
	bool bModernLandingEase = false;
	bool bModernStickyEase = false;
	double MirrorBudgetSec = 0.0;
	double MirrorBudgetStart = 0.0;
	/** Tick 0 of a covering teleport hold: defer new destination actor spawns until cover is up (#9947). */
	bool bDeferNewSpawns = false;
	TSet<uint32>& Seen;
	TSet<uint32>& GiveTargets;
	TSet<uint32>& LooseObjects;
	TSet<uint32>& PendingLandblocks;
	const TSet<uint32>& RecoloredObjects;
	const TMap<uint32, TArray<uint32>>& PartSwaps;
	bool bPartSwapsComplete = true;
	const TMap<uint32, FAcSwappedItemLook>& SwappedLooks;
	bool bTextureRemapsComplete = true;
	bool bPalettesComplete = true;
	uint64 PortalDatGeneration = 0;
	int32& MirrorSpawns;
	double& MsTouch;
	double& MsMesh;
	double& MsMove;
	double& MsCollision;
};

// An authored prop dresses the canonical mesh, so it presents only while the object shows that mesh:
// not while its mesh is still loading, and not in a wield/held pose. An unheld Default (0) object -- a
// stationary estate sign the server never placed -- has no variant and is admitted, as is a hooked one (#3969).
// A recoloured object (a palette or texture change: potions, gromnie eyes, rings) is not admitted either: the
// prop draws one fixed set of colours, so the object stays with its item replacement or retail, which both
// show the recolour (#4292). Cell statics carry no recolour and keep their prop.
inline bool CanPresentAuthoredFixture(const AcObject& Object, bool bHeld, bool bMeshPending, bool bRecolored)
{
	return !bMeshPending && (!bRecolored || AcAuthoredProp::AdmitsRecolored(Object.setup_id)) &&
		(UAcObjectMirror::IsHookPlacement(Object.placement_id) ||
		!UAcObjectMirror::WieldPlacementVariant(Object.placement_id, bHeld).IsSet());
}

// The objects this frame recolours: any with a texture change or a palette shift.
inline void CollectRecoloredObjects(const AcBridgeFrame& Frame, TSet<uint32>& Out)
{
	Out.Reset();
	const uint32 Overrides = FMath::Min<uint32>(Frame.header.override_count, AC_BRIDGE_MAX_OVERRIDES);
	for (uint32 Index = 0; Index < Overrides; ++Index)
	{
		Out.Add(Frame.overrides[Index].object_id);
	}
	const uint32 Shifts = FMath::Min<uint32>(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS);
	for (uint32 Index = 0; Index < Shifts; ++Index)
	{
		Out.Add(Frame.pal_shifts[Index].object_id);
	}
}

// Whether the object is recoloured, latched per Setup in RecoloredSetupId: a crowded frame overflows the
// customization channels and drops entries, which does not undo the recolour, so an object once seen
// recoloured stays so until it changes Setup.
inline bool LatchRecolor(uint32& RecoloredSetupId, const AcObject& Object, bool bRecoloredThisFrame)
{
	if (bRecoloredThisFrame)
	{
		RecoloredSetupId = Object.setup_id;
	}
	return RecoloredSetupId != 0 && RecoloredSetupId == Object.setup_id;
}

// Compute linear-RGB Rodrigues hue-rotation coefficients (CustomPrimitiveData 19 = cos*sat - 1, 20 = sin*sat)
// from ObjectId's live AC palette shift in Frame (sampling the 256-entry ramp at RampStart).
inline bool ResolvePaletteHueShift(const AcBridgeFrame& Frame, uint32 ObjectId, float BaseHueDeg, float BaseSat,
	uint32 RampStart, float& OutCosDelta, float& OutSinFactor)
{
	const uint32 ShiftCount = FMath::Min<uint32>(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS);
	const uint32 PaletteCount = FMath::Min<uint32>(Frame.header.palette_count, AC_BRIDGE_MAX_PALETTES);
	for (uint32 Index = 0; Index < ShiftCount; ++Index)
	{
		const AcPalShift& Shift = Frame.pal_shifts[Index];
		if (Shift.object_id != ObjectId || Shift.palette_index >= PaletteCount)
		{
			continue;
		}
		const AcPalette& Palette = Frame.palettes[Shift.palette_index];
		const uint32 NumColors = FMath::Min<uint32>(Palette.num_colors, AC_PALETTE_MAX_COLORS);
		const uint32 Start = RampStart < NumColors ? RampStart : 0u;
		const uint32 End = FMath::Min<uint32>(Start + 256u, NumColors);
		double SumR = 0.0;
		double SumG = 0.0;
		double SumB = 0.0;
		int32 Count = 0;
		for (uint32 ColorIndex = Start; ColorIndex < End; ++ColorIndex)
		{
			const uint32 Argb = Palette.colors[ColorIndex];
			const uint32 Red = (Argb >> 16) & 0xFFu;
			const uint32 Green = (Argb >> 8) & 0xFFu;
			const uint32 Blue = Argb & 0xFFu;
			if (Red + Green + Blue > 20u)
			{
				SumR += static_cast<double>(Red);
				SumG += static_cast<double>(Green);
				SumB += static_cast<double>(Blue);
				++Count;
			}
		}
		if (Count == 0)
		{
			return false;
		}
		const float MeanR = static_cast<float>(SumR / (Count * 255.0));
		const float MeanG = static_cast<float>(SumG / (Count * 255.0));
		const float MeanB = static_cast<float>(SumB / (Count * 255.0));
		const FLinearColor Hsv = FLinearColor(MeanR, MeanG, MeanB, 1.0f).LinearRGBToHSV();
		const float AngleRad = FMath::DegreesToRadians(Hsv.R - BaseHueDeg);
		const float SatScale = FMath::Clamp(Hsv.G / FMath::Max(BaseSat, 0.05f), 0.75f, 1.5f);
		OutCosDelta = FMath::Cos(AngleRad) * SatScale - 1.0f;
		OutSinFactor = FMath::Sin(AngleRad) * SatScale;
		return true;
	}
	return false;
}

// The authored shell of an animated (skeletal) fixture: a roleless Setup with kit parts (a server chest) draws
// them on its bones (UAcAuthoredCompositeComponent, #4475), a skeletal-source role draws its kit. It presents
// once the rig has loaded. A surveyed strongbox remap selects its authored finish. For other recolors the rig
// composes the retail appearance. Animated fixtures pose by animation, so the wield-placement discriminator does not apply.
void AttachAnimatedFixture(AActor& Actor, const AcObject& Object, bool bMeshPending, bool bRecolored, FName Finish = NAME_None);
