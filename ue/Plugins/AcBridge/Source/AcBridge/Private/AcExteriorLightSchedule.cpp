#include "AcExteriorLightSchedule.h"

#include "AcAuthoredPropPolicy.h"
#include "AcGroundWindow.h"
#include "AcLightingController.h"
#include "Components/LightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarExteriorLightsByNight(TEXT("ac.ExteriorLightsByNight"), -1,
	TEXT("Exterior flame-coloured fixture lights go dark by day and light at dusk (#3010).\n")
	TEXT("1 = on, 0 = retail (lit around the clock), -1 (default) = on unless Effects is Classic or a character\n")
	TEXT("scene is drawn."));
// Night blend units (0 day, 1 authored night). Each lamp draws its own point in this window
// from its world position, so a street lights lamp by lamp as the sun goes down. Chosen by eye
// at Holtburg: the stagger starts at sunset and every lamp is lit (~0.29) before the scene reads
// dark; the first window (0.2-0.45) left late lamps unlit well after dark.
static TAutoConsoleVariable<float> CVarExteriorLightsDuskStart(TEXT("ac.ExteriorLightsDuskStart"), 0.05f,
	TEXT("Night blend at which the first exterior lamps start to light (0 day, 1 night)."));
static TAutoConsoleVariable<float> CVarExteriorLightsDuskEnd(TEXT("ac.ExteriorLightsDuskEnd"), 0.25f,
	TEXT("Night blend at which the last exterior lamps start to light (0 day, 1 night)."));
// Night blend over which one lamp fades from dark to lit.
static constexpr float AcExteriorLightFade = 0.04f;

bool AcExteriorLightSchedule::Follows(bool bOutdoor, const FLinearColor& Color, uint32 SetupId)
{
	// A building's own rooms are EnvCells. A landblock static standing inside one is placed as
	// interior (landblock_object_cells.bin, #3080), so an outdoor placement is outside every
	// building. The general store's cellar-tagged lamps are outdoor lamps too: the tag only
	// softens their shadows.
	// The Sanctuary guardian beacons and the stone braziers (shrine and portal fires, often beside
	// magical braziers that never follow) are open fires rather than street lamps (#4044). Preserve
	// their retail daylight fire and its native setup light; no second light owner or forced
	// activation is needed.
	const bool bOpenFire = SetupId == 0x0200039C ||
		AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::StoneBrazier;
	return bOutdoor && !bOpenFire && Color.R > Color.G && Color.G > Color.B;
}

bool AcExteriorLightSchedule::OwnsScheduledLight(const AActor& Owner)
{
	TInlineComponentArray<ULightComponent*> Lights(&Owner);
	for (const ULightComponent* Light : Lights)
	{
		if (Light->ComponentHasTag(LightTag)) { return true; }
	}
	return false;
}

bool AcExteriorLightSchedule::IsEnabled(uint8 EffectsRendition)
{
	const int32 Mode = CVarExteriorLightsByNight.GetValueOnGameThread();
	// A character scene (#9476) stands at one hour before dusk, chosen for its light on the figure: its lamps are
	// part of the picture, so they burn whatever that hour is (#9551).
	return Mode < 0 ? EffectsRendition >= 1 && !AcGroundWindow::IsScene() : Mode > 0;
}

float AcExteriorLightSchedule::DuskFraction(const FVector& AbsoluteLocation)
{
	// Whole metres, so a lamp that streams out and back keeps its moment.
	uint32 Hash = HashCombine(HashCombine(
		GetTypeHash(FMath::RoundToInt32(AbsoluteLocation.X / 100.0)),
		GetTypeHash(FMath::RoundToInt32(AbsoluteLocation.Y / 100.0))),
		GetTypeHash(FMath::RoundToInt32(AbsoluteLocation.Z / 100.0)));
	// Murmur3 finalizer: neighbouring metres land far apart in the window.
	Hash ^= Hash >> 16;
	Hash *= 0x85EBCA6Bu;
	Hash ^= Hash >> 13;
	Hash *= 0xC2B2AE35u;
	Hash ^= Hash >> 16;
	return static_cast<float>(Hash & 0xFFFFu) / 65535.0f;
}

float AcExteriorLightSchedule::DuskFraction(const AActor& Owner)
{
	FVector Location = Owner.GetActorLocation();
	if (const UWorld* World = Owner.GetWorld())
	{
		Location += FVector(World->OriginLocation);
	}
	return DuskFraction(Location);
}

float AcExteriorLightSchedule::LitFraction(float NightBlend, float LampDuskFraction, float DuskStart, float DuskEnd)
{
	const float Threshold = FMath::Lerp(DuskStart, DuskEnd, FMath::Clamp(LampDuskFraction, 0.0f, 1.0f));
	return FMath::Clamp((NightBlend - Threshold) / AcExteriorLightFade, 0.0f, 1.0f);
}

float AcExteriorLightSchedule::CurrentLitFraction(float LampDuskFraction, uint8 EffectsRendition)
{
	if (!IsEnabled(EffectsRendition)) { return 1.0f; }
	return LitFraction(UAcLightingController::GetNightBlend(), LampDuskFraction,
		CVarExteriorLightsDuskStart.GetValueOnGameThread(), CVarExteriorLightsDuskEnd.GetValueOnGameThread());
}
