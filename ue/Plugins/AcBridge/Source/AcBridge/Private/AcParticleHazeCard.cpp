#include "AcParticleHazeCard.h"

#include "AcReviewHotkey.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

// The haze's look: how bright it glows (in exposure-independent units: 1 is a full-white add at the
// adapted exposure, through the middle of one lens), how fast its wisps drift and how flat each lens
// is (height over width): a layer's flat, a column's nearly round. A column, fewer lenses in a
// narrower space and mostly in dimmer tints, glows this many times a layer's. Tuned live in the
// olthoi tunnels, 8C04, and the well room of 0125.
static constexpr float HazeStrength = .024f;
static constexpr float ColumnStrengthShare = 5.f;
// A bank's pale mist, untinted, filling a crypt round one spot (tuned live in 01E9's crypt).
static constexpr float BankStrengthShare = 1.5f;
// A whirl's churning cloud, wider and fuller than a bank's, per unit of its sprite's measured
// brightness (WhirlBrightness; tuned live on the grey cloud of 0x00F1's rooms, #5039).
static constexpr float WhirlStrengthShare = 2.f;
// Over a sunlit scene an additive haze must glow this many times as strongly to read as it does in a
// dark room (tuned on the Holtburg standing stones, A9B3).
static constexpr float OutdoorStrengthShare = 8.f;
static constexpr float HazeDrift = 1.2f;
static constexpr float LayerFlatness = .35f;
static constexpr float ColumnFlatness = .8f;
static constexpr float BankFlatness = .55f;
static constexpr float WhirlFlatness = .6f;

static TAutoConsoleVariable<float> CVarHazeGlow(TEXT("ac.HazeCards.Glow"), 1.f,
	TEXT("Multiplier on how brightly Remastered haze cards glow (M_AcRemasteredHaze)."));
static TAutoConsoleVariable<float> CVarHazeDrift(TEXT("ac.HazeCards.Drift"), 1.f,
	TEXT("Multiplier on how fast Remastered haze cards' wisps drift."));
static TAutoConsoleVariable<float> CVarHazeFlatness(TEXT("ac.HazeCards.Flatness"), 1.f,
	TEXT("Multiplier on how tall Remastered haze cards' lenses are for their width."));

// Each haze quad's colour: its texture's mean, weighted by brightness and alpha, scaled so the
// brightest variants reach full value (measured from the DAT textures), so a dimmer texture keeps
// a dimmer haze. The near-black variant (0x01003DF5, a clip-mapped darkness) has none: it keeps
// retail's quads, as does any quad not measured.
static bool HazeTint(uint32 GfxId, FLinearColor& OutTint)
{
	switch (GfxId)
	{
	case 0x0100192D: OutTint = FLinearColor(1.f, .10f, .10f); return true;  // red
	case 0x0100192F: OutTint = FLinearColor(1.f, .53f, .10f); return true;  // orange
	case 0x0100192E: OutTint = FLinearColor(1.f, .10f, .75f); return true;  // magenta (the olthoi tunnels')
	case 0x01001931: OutTint = FLinearColor(.29f, .42f, .63f); return true; // blue
	case 0x01001930: OutTint = FLinearColor(.29f, .63f, .37f); return true; // green
	// A haze column's sprites, the same textures again on the glow cards' meshes, and a yellow.
	case 0x0100174E: OutTint = FLinearColor(1.f, .10f, .10f); return true;  // red
	case 0x0100192B: OutTint = FLinearColor(1.f, .53f, .10f); return true;  // orange
	case 0x0100192C: OutTint = FLinearColor(1.f, .10f, .75f); return true;  // magenta
	case 0x01001749: OutTint = FLinearColor(.29f, .42f, .63f); return true; // blue
	case 0x01001748: OutTint = FLinearColor(.29f, .63f, .37f); return true; // green
	case 0x010016FD: OutTint = FLinearColor(.74f, .64f, .37f); return true; // yellow
	// A haze bank's sprite: a neutral grey well past the brightest variant (2.6x), so a full white
	// here; its kind's strength sets how bright. Torch sparks draw it too, but are no haze.
	case 0x01000FC3: OutTint = FLinearColor(1.f, 1.f, 1.f); return true;   // pale crypt mist
	// A haze whirl's sprites (#5039), each well past the brightest variant (1.9-3.8x), so at full
	// value; the grey is an alpha-blended smoke, the rest additive. Elsewhere they draw smoke, sparks
	// and glows that are no haze, which keep retail's look.
	case 0x01000FBF: OutTint = FLinearColor(1.f, 1.f, 1.f); return true;   // grey cloud (0x0200147E)
	case 0x01002166: OutTint = FLinearColor(1.f, .20f, .80f); return true;  // magenta cloud (0x02000D81)
	case 0x0100162B: OutTint = FLinearColor(.09f, 1.f, .44f); return true;  // green cloud (0x02000D7E)
	case 0x01000FF4: OutTint = FLinearColor(1.f, .49f, .20f); return true;  // orange cloud (0x02000D7F)
	case 0x010010A3: OutTint = FLinearColor(.09f, .58f, 1.f); return true;  // blue cloud (0x020009DD)
	default: return false;
	}
}

const FAcHazeLook* AcHazeCard::FindDungeonLook(uint32 SetupId, uint32 CellId)
{
	// Tuned live against Original View, two places or more for most (#8609): glow, height, size, tint, few
	// lenses, lies flat high. A whirl's glow includes its sprites' WhirlBrightness.
	static const TMap<uint32, FAcHazeLook> Looks = {
		// Layers: red, magenta, orange.
		{0x02000696, {3.8f, 1.8f, 1.6f, FLinearColor(1.f, .10f, .10f), true, true}},
		{0x02000695, {3.8f, 1.8f, 1.6f, FLinearColor(1.f, .10f, .75f), true, true}},
		{0x02000694, {3.2f, 1.8f, 1.6f, FLinearColor(1.f, .30f, .03f), true, true}},
		// Columns: blue, green, yellow, red, magenta, orange.
		{0x0200067B, {3.5f, 1.2f, 1.35f, FLinearColor(.14f, .29f, .70f)}},
		{0x0200067C, {3.5f, 1.2f, 1.35f, FLinearColor(.14f, .66f, .22f)}},
		{0x0200067D, {3.5f, 1.2f, 1.35f, FLinearColor(.76f, .56f, .20f)}},
		{0x0200067E, {3.5f, 1.2f, 1.35f, FLinearColor(1.f, .04f, .04f)}},
		{0x02000690, {3.5f, 1.2f, 1.35f, FLinearColor(1.f, .04f, .70f)}},
		{0x02000691, {3.5f, 1.2f, 1.35f, FLinearColor(1.f, .30f, .03f)}},
		// Banks, by how many sprites retail keeps in the air: about 8, 20 and 40.
		{0x020003FF, {2.4f, 1.25f, 1.2f, FLinearColor::White, true}},
		{0x02000401, {4.4f, 1.5f, 1.4f, FLinearColor::White, true}},
		{0x02000402, {6.f, 1.5f, 1.4f, FLinearColor::White, true}},
		// Whirls: green, orange (its first sprites are a grey smoke, which would tint it grey), white,
		// magenta, blue.
		{0x02000D7E, {9.2f, 1.f, 1.f, FLinearColor(.02f, 1.f, .28f)}},
		{0x02000D7F, {4.4f, 1.f, 1.f, FLinearColor(1.f, .20f, .03f)}},
		{0x02000D80, {4.2f, 1.1f, 1.1f, FLinearColor::White}},
		{0x02000D81, {6.3f, 1.f, 1.f, FLinearColor(1.f, .05f, .70f)}},
		{0x020009DD, {7.2f, 1.f, 1.f, FLinearColor(.03f, .42f, 1.f)}},
	};
	return (CellId & 0xFFFF) >= 0x100 ? Looks.Find(SetupId) : nullptr;
}

// A/B review of retail haze cards under Remastered (development builds only). Shift+F1 flips it.
#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarHazeCards(
	TEXT("ac.HazeCards"), 0,
	TEXT("Retail haze cards (layers and columns of growing, fading sprites) under Remastered Effects: 0 draws ")
	TEXT("lasting haze in their place (default), 1 retail's sprites. Classic and Restored always draw retail's."));

static void AcToggleHazeCards()
{
	const int32 Shown = CVarHazeCards.GetValueOnGameThread() != 0 ? 0 : 1;
	CVarHazeCards->Set(Shown, ECVF_SetByConsole);
	UE_LOG(LogConsoleResponse, Display, TEXT("ac.HazeCards = %d (%s)"), Shown,
		Shown ? TEXT("retail haze cards shown") : TEXT("soft haze"));
}

static FAutoConsoleCommand GAcToggleHazeCards(TEXT("ac.HazeCards.Toggle"),
	TEXT("Flip ac.HazeCards: retail haze cards or their soft haze under Remastered."),
	FConsoleCommandDelegate::CreateStatic(&AcToggleHazeCards));
#endif

static const FAcParticleOperation* FindHaze(const FAcParticleProgramLibrary& Programs, uint32 Script,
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
			if (Spec && AcHazeCard::IsHazeEmitter(*Spec, FacingOf(Spec->GfxId))) { return &Operation; }
		}
		else if (Operation.Kind == EAcParticleOperation::CallPES)
		{
			if (const FAcParticleOperation* Haze = FindHaze(Programs, Operation.ScriptId, FacingOf, Visited)) { return Haze; }
		}
	}
	return nullptr;
}

const FAcParticleOperation* AcHazeCard::FindHaze(const FAcParticleProgramLibrary& Programs, uint32 Script,
	TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf)
{
	TSet<uint32> Visited;
	return ::FindHaze(Programs, Script, FacingOf, Visited);
}

float AcHazeCard::WhirlRadiusMetres(const FAcEmitterSpec& Spec)
{
	return static_cast<float>(FMath::Max(FMath::Abs(Spec.C.X), FMath::Abs(Spec.C.Y))) *
		FMath::Max(FMath::Abs(Spec.MinC), FMath::Abs(Spec.MaxC));
}

static void FindWidestWhirl(const FAcParticleProgramLibrary& Programs, uint32 Script,
	TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf, TSet<uint32>& Visited, const FAcEmitterSpec*& InOutWidest)
{
	if (Visited.Contains(Script)) { return; }
	Visited.Add(Script);
	const FAcParticleScript* Found = Programs.Scripts.Find(Script);
	if (!Found) { return; }
	for (const FAcParticleOperation& Operation : Found->Operations)
	{
		if (Operation.Kind == EAcParticleOperation::Create || Operation.Kind == EAcParticleOperation::CreateBlocking)
		{
			const FAcEmitterSpec* Spec = Programs.EmitterInfos.Find(Operation.EmitterInfo);
			if (Spec && AcHazeCard::HazeKind(*Spec, FacingOf(Spec->GfxId)) == EAcHazeKind::Whirl &&
				(!InOutWidest || AcHazeCard::WhirlRadiusMetres(*Spec) > AcHazeCard::WhirlRadiusMetres(*InOutWidest)))
			{
				InOutWidest = Spec;
			}
		}
		else if (Operation.Kind == EAcParticleOperation::CallPES)
		{
			FindWidestWhirl(Programs, Operation.ScriptId, FacingOf, Visited, InOutWidest);
		}
	}
}

const FAcEmitterSpec* AcHazeCard::FindWidestWhirl(const FAcParticleProgramLibrary& Programs, uint32 Script,
	TFunctionRef<EAcParticleFacingMode(uint32 GfxId)> FacingOf)
{
	TSet<uint32> Visited;
	const FAcEmitterSpec* Widest = nullptr;
	::FindWidestWhirl(Programs, Script, FacingOf, Visited, Widest);
	return Widest;
}

bool AcHazeCard::AreShown(uint8 EffectsRendition)
{
#if !UE_BUILD_SHIPPING
	return EffectsRendition != 2 || CVarHazeCards.GetValueOnGameThread() != 0;
#else
	return EffectsRendition != 2;
#endif
}

float AcHazeCard::WhirlBrightness(uint32 GfxId)
{
	// Each texture's brightness-and-alpha-weighted mean over the brightest variant's (measured as the
	// tints were).
	switch (GfxId)
	{
	case 0x01000FBF: return 1.88f;  // grey
	case 0x01002166: return 2.61f;  // magenta
	case 0x0100162B: return 3.83f;  // green
	case 0x01000FF4: return 2.61f;  // orange
	case 0x010010A3: return 2.98f;  // blue
	case 0x01000FC3: return 2.61f;  // white (a bank's glow keeps its own strength)
	default: return 1.f;
	}
}

bool AcHazeCard::HasStandIn(uint32 GfxId)
{
	FLinearColor Tint{FLinearColor::White};
	return HazeTint(GfxId, Tint);
}

UMaterialInstanceDynamic* AcHazeCard::CreateStandInMaterial(UObject& Outer, uint32 GfxId)
{
	FLinearColor Tint{FLinearColor::White};
	if (!HazeTint(GfxId, Tint)) { return nullptr; }
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/Effects/Haze/M_AcRemasteredHaze.M_AcRemasteredHaze"));
	UMaterialInstanceDynamic* Material = Base ? UMaterialInstanceDynamic::Create(Base, &Outer) : nullptr;
	if (!Material) { return nullptr; }
	Material->SetVectorParameterValue(TEXT("HazeTint"), Tint);
	TuneStandInMaterial(*Material, EAcHazeKind::Layer, /*bOutdoor*/ false);
	return Material;
}

float AcHazeCard::TuneStandInMaterial(UMaterialInstanceDynamic& Material, EAcHazeKind Kind, bool bOutdoor,
	float Brightness, float HeightScale, float DriftScale)
{
	const float KindShare = Kind == EAcHazeKind::Column ? ColumnStrengthShare :
		(Kind == EAcHazeKind::Bank ? BankStrengthShare : (Kind == EAcHazeKind::Whirl ? WhirlStrengthShare : 1.f));
	const float Share = KindShare * (bOutdoor ? OutdoorStrengthShare : 1.f) * FMath::Max(0.f, Brightness);
	Material.SetScalarParameterValue(TEXT("HazeStrength"), HazeStrength * Share * FMath::Max(0.f, CVarHazeGlow.GetValueOnGameThread()));
	Material.SetScalarParameterValue(TEXT("HazeDrift"), HazeDrift * DriftScale * FMath::Max(0.f, CVarHazeDrift.GetValueOnGameThread()));
	const float BaseFlatness = Kind == EAcHazeKind::Column ? ColumnFlatness :
		(Kind == EAcHazeKind::Bank ? BankFlatness : (Kind == EAcHazeKind::Whirl ? WhirlFlatness : LayerFlatness));
	const float Flatness = FMath::Clamp(BaseFlatness * HeightScale * CVarHazeFlatness.GetValueOnGameThread(), .05f, 2.f);
	Material.SetScalarParameterValue(TEXT("HazeFlatness"), Flatness);
	return Flatness;
}

void AcHazeCard::PollHotkey(UWorld* World)
{
#if !UE_BUILD_SHIPPING
	if (AcReviewHotkey::WasPressed(World, EKeys::F1, /*bShifted*/ true)) { AcToggleHazeCards(); }
#endif
}
