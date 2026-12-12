#include "AcParticleGlowCard.h"

#include "AcReviewHotkey.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "ac_bridge_protocol.h"

// A/B review of retail glow cards (development builds only). Pause flips it (PollHotkey).
#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarGlowCards(
	TEXT("ac.GlowCards"), 0,
	TEXT("Retail glow cards (still camera-facing light sprites, standing alone or a fixture's halo) under ")
	TEXT("Restored and Remastered Effects: 0 hides them (default), 1 shows them, to see where one stood and ")
	TEXT("whether it needs a Remastered light. Classic always shows them."));

static void AcToggleGlowCards()
{
	const int32 Shown = CVarGlowCards.GetValueOnGameThread() != 0 ? 0 : 1;
	CVarGlowCards->Set(Shown, ECVF_SetByConsole);
	UE_LOG(LogConsoleResponse, Display, TEXT("ac.GlowCards = %d (%s)"), Shown, Shown ? TEXT("retail glow cards shown") : TEXT("hidden"));
}

static FAutoConsoleCommand GAcToggleGlowCards(TEXT("ac.GlowCards.Toggle"),
	TEXT("Flip ac.GlowCards: show or hide retail glow cards under Restored and Remastered."),
	FConsoleCommandDelegate::CreateStatic(&AcToggleGlowCards));
#endif

static bool DrawsOnlyGlow(const FAcParticleProgramLibrary& Programs, uint32 Script,
	TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf, TSet<uint32>& Visited, bool& bOutGlow)
{
	if (Visited.Contains(Script)) { return true; }
	Visited.Add(Script);
	const FAcParticleScript* Found = Programs.Scripts.Find(Script);
	if (!Found) { return true; }
	for (const FAcParticleOperation& Operation : Found->Operations)
	{
		if (Operation.Kind == EAcParticleOperation::Create || Operation.Kind == EAcParticleOperation::CreateBlocking)
		{
			const FAcEmitterSpec* Spec = Programs.EmitterInfos.Find(Operation.EmitterInfo);
			if (!Spec || !AcGlowCard::IsGlowEmitter(*Spec, FacingOf(Spec->GfxId))) { return false; }
			bOutGlow = true;
		}
		else if (Operation.Kind == EAcParticleOperation::CallPES &&
			!DrawsOnlyGlow(Programs, Operation.ScriptId, FacingOf, Visited, bOutGlow))
		{
			return false;
		}
	}
	return true;
}

bool AcGlowCard::DrawsOnlyGlow(const FAcParticleProgramLibrary& Programs, uint32 Script,
	TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf)
{
	TSet<uint32> Visited;
	bool bGlow = false;
	return ::DrawsOnlyGlow(Programs, Script, FacingOf, Visited, bGlow) && bGlow;
}

static const FAcParticleOperation* FindGlow(const FAcParticleProgramLibrary& Programs, uint32 Script,
	TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf, TSet<uint32>& Visited)
{
	if (Visited.Contains(Script)) { return nullptr; }
	Visited.Add(Script);
	const FAcParticleScript* Found = Programs.Scripts.Find(Script);
	if (!Found) { return nullptr; }
	for (const FAcParticleOperation& Operation : Found->Operations)
	{
		if (Operation.Kind == EAcParticleOperation::Create || Operation.Kind == EAcParticleOperation::CreateBlocking)
		{
			const FAcEmitterSpec* Spec = Programs.EmitterInfos.Find(Operation.EmitterInfo);
			if (Spec && AcGlowCard::IsGlowEmitter(*Spec, FacingOf(Spec->GfxId))) { return &Operation; }
		}
		else if (Operation.Kind == EAcParticleOperation::CallPES)
		{
			if (const FAcParticleOperation* Glow = FindGlow(Programs, Operation.ScriptId, FacingOf, Visited)) { return Glow; }
		}
	}
	return nullptr;
}

const FAcParticleOperation* AcGlowCard::FindGlow(const FAcParticleProgramLibrary& Programs, uint32 Script,
	TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf)
{
	TSet<uint32> Visited;
	return ::FindGlow(Programs, Script, FacingOf, Visited);
}

bool AcGlowCard::AreShown(uint8 EffectsRendition)
{
#if !UE_BUILD_SHIPPING
	return EffectsRendition == 0 || CVarGlowCards.GetValueOnGameThread() != 0;
#else
	return EffectsRendition == 0;
#endif
}

bool AcGlowCard::MeasureTint(TArrayView<const FColor> Texels, FLinearColor& OutTint)
{
	if (Texels.IsEmpty())
	{
		return false;
	}
	double Red = 0., Green = 0., Blue = 0.;
	for (const FColor& Texel : Texels)
	{
		const double Weight = FMath::Max3(Texel.R, Texel.G, Texel.B) * static_cast<double>(Texel.A);
		Red += Texel.R * Weight;
		Green += Texel.G * Weight;
		Blue += Texel.B * Weight;
	}
	const double Brightest = FMath::Max3(Red, Green, Blue);
	OutTint = Brightest > 0.
		? FLinearColor(static_cast<float>(Red / Brightest), static_cast<float>(Green / Brightest), static_cast<float>(Blue / Brightest))
		: FLinearColor::Black;
	return true;
}

bool AcGlowCard::IsServerFixtureGlow(uint32 ObjectFlags, const FAcEmitterSpec& Spec, EAcParticleFacingMode Facing)
{
	return (ObjectFlags & AC_OBJ_STATIC_PLACEMENT) && !(ObjectFlags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) &&
		IsGlowEmitter(Spec, Facing);
}

void AcGlowCard::PollHotkey(UWorld* World)
{
#if !UE_BUILD_SHIPPING
	if (AcReviewHotkey::WasPressed(World, EKeys::Pause)) { AcToggleGlowCards(); }
#endif
}
