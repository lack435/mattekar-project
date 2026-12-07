#include "AcTownBanners.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamer.h"
#include "Components/MeshComponent.h"
#include "Engine/World.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Parse.h"
#include "AcTownBannerFrameLoadComponent.h"

// Each town banner's own art surface; the painting is T_<surface>. Holtburg (0x020006EF) is not here.
static const uint32 BannerSurfaces[] = {
	// Sho: Baishi, Hebian-to, Lin, Mayoi, Nanto, Sawato, Shoushi, Tou-Tou, Yanshi.
	0x08000D3F, 0x08000D12, 0x08000D5F, 0x08000D14, 0x08000D60, 0x08000D40, 0x08000CFB, 0x08000D61, 0x08000D15,
	// Gharu'ndim: Al-Arqas, Al-Jalima, Khayyaban, Qalaba'r, Samsur, Tufa, Uziz, Yaraq, Zaikhal.
	0x08000D62, 0x08000D64, 0x08000D66, 0x08000D24, 0x08000D20, 0x08000D30, 0x08000D2E, 0x08000D22, 0x08000D1E,
	// Aluvian: Arwic, Cragstone, Dryreach, Eastham, Glenden Wood, Lytelthorpe, Rithwic.
	0x08000CF6, 0x08000CF7, 0x08000D6E, 0x08000CF8, 0x08000D11, 0x08000D5B, 0x08000CF9,
};

static const FName BoundTag(TEXT("TownBannerBound"));
static constexpr float WeatherWaitSeconds = 5.0f;

bool AcTownBanners::IsBannerSetup(uint32 SetupId)
{
	return SetupId >= FirstSetupId && SetupId <= LastSetupId && SetupId != HoltburgSetupId;
}

FSoftObjectPath AcTownBanners::PaintingPath(uint32 Surface)
{
	for (const uint32 Banner : BannerSurfaces)
	{
		if (Banner == Surface)
		{
			return AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sT_%08X"), AssetRoot, Surface));
		}
	}
	return FSoftObjectPath();
}

TArray<FSoftObjectPath> AcTownBanners::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const uint32 Surface : BannerSurfaces)
	{
		Result.Add(PaintingPath(Surface));
	}
	return Result;
}

// The slot that carries a town banner's own art, and its painting.
static int32 FindBannerSlot(const UMeshComponent& Source, FSoftObjectPath& OutPainting)
{
	const TArray<FName> Names = Source.GetMaterialSlotNames();
	for (int32 Slot = 0; Slot < Names.Num(); ++Slot)
	{
		const FString Name = Names[Slot].ToString();
		if (Name.StartsWith(TEXT("surface_0x")))
		{
			OutPainting = AcTownBanners::PaintingPath(FParse::HexNumber(Name.RightChop(10)));
			if (OutPainting.IsValid()) { return Slot; }
		}
	}
	return INDEX_NONE;
}

UMaterialInstanceDynamic* AcTownBanners::MakeMaterial(UMaterialInterface& Original, UTexture& Painting, UObject& Outer)
{
	// A slot usually wears a runtime MID or its weather wrapper; UE builds a MID only on an asset.
	UMaterialInterface* Parent = &Original;
	while (const UMaterialInstanceDynamic* Dynamic = Cast<UMaterialInstanceDynamic>(Parent))
	{
		Parent = Dynamic->Parent;
	}
	if (!Parent) { return nullptr; }
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Parent, &Outer);
	if (!Material) { return nullptr; }
	Material->CopyMaterialUniformParameters(&Original);
	Material->SetTextureParameterValue(TEXT("BaseColor"), &Painting);
	// The retail texture is sampled at (u, 1 - v); the painting is an upright image.
	Material->SetScalarParameterValue(TEXT("VFlip"), 0.0f);
	return Material;
}

// The mirror wraps a banner's slots in their weather (#2770) a few frames after it spawns. A painting
// copied from the wrapper keeps the slot's weather and surface tier; one copied before it is dry.
static bool AwaitsWeather(const UMeshComponent& Source, const UMaterialInterface* Current)
{
	const UWorld* World = Source.GetWorld();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Weather = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	return Weather && !Weather->GetSurfaceWeatherSource(Current);
}

static void Bind(UMeshComponent& Source, uint32 SetupId, bool bWaitForWeather)
{
	AActor* Actor = Source.GetOwner();
	if (!Actor || !AcTownBanners::IsBannerSetup(SetupId) || Source.ComponentHasTag(BoundTag)) { return; }
	FSoftObjectPath Path;
	const int32 Slot = FindBannerSlot(Source, Path);
	if (Slot == INDEX_NONE) { return; }
	UTexture* Painting = Cast<UTexture>(Path.ResolveObject());
	// A slot under a fade the effects domain no longer knows has no stable material yet.
	UMaterialInterface* Original = UAcEffectsDomain::ResolveStableMaterial(&Source, Source.GetMaterial(Slot));
	const bool bReady = Painting && Original && !(bWaitForWeather && AwaitsWeather(Source, Original));
	// Not a component's MID: a later re-wrap by the mirror wraps it as the banner's own surface.
	UMaterialInstanceDynamic* Material = bReady ? AcTownBanners::MakeMaterial(*Original, *Painting, *Actor) : nullptr;
	if (!Material)
	{
		// Finish once the painting is resident and the slot is stable (and wrapped).
		UAcTownBannerLoadComponent::Start(Source, SetupId, Path);
		return;
	}
	UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Material);
	Source.ComponentTags.Add(BoundTag);
}

void AcTownBanners::Attach(UMeshComponent& Source, uint32 SetupId)
{
	UAcTownBannerFrameLoadComponent::Attach(Source, SetupId);
	Bind(Source, SetupId, true);
}

UAcTownBannerLoadComponent::UAcTownBannerLoadComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.25f;
}

void UAcTownBannerLoadComponent::Start(UMeshComponent& Source, uint32 SetupId, const FSoftObjectPath& Painting)
{
	AActor* Actor = Source.GetOwner();
	if (!Actor || Actor->FindComponentByClass<UAcTownBannerLoadComponent>()) { return; }
	UAcTownBannerLoadComponent* Component = NewObject<UAcTownBannerLoadComponent>(Actor);
	Component->Source = &Source;
	Component->SetupId = SetupId;
	Component->Load.Request({Painting});
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

void UAcTownBannerLoadComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Load.IsComplete()) { return; }
	if (!IsValid(Source))
	{
		DestroyComponent();
		return;
	}
	FSoftObjectPath Path;
	if (FindBannerSlot(*Source, Path) == INDEX_NONE || !Path.ResolveObject())
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("Town banner 0x%08X on %s: painting %s did not load; keeping the retail banner"),
			SetupId, *GetNameSafe(GetOwner()), *Path.ToString());
		DestroyComponent();
		return;
	}
	// Attach while the request still holds the painting; the banner's material holds it after. A slot
	// still under a fade keeps this owner until the fade lets go; one the mirror has not wrapped by
	// WeatherWaitSeconds binds dry rather than stay retail.
	WaitedSeconds += DeltaTime;
	Bind(*Source, SetupId, WaitedSeconds < WeatherWaitSeconds);
	if (Source->ComponentHasTag(BoundTag)) { DestroyComponent(); }
}

void UAcTownBannerLoadComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Load.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
