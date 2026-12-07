#include "AcTownNetworkScrolls.h"
#include "AcBridgeLog.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownBanners.h"
#include "AcTownDecorationAssets.h"
#include "Components/LightComponent.h"
#include "Components/MeshComponent.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Containers/ArrayView.h"
#include "Misc/Parse.h"

// Each town-name scroll's name panel surface (tools/signs/catalog.py TOWN_NETWORK_SCROLLS); the painting
// is T_<surface>.
static const uint32 ScrollSurfaces[] = {
	0x080015AE, 0x080015AF, 0x080015B0, 0x080015B1, 0x080015B2, 0x080015B3, 0x080015B4, 0x080015B5,
	0x080015B6, 0x080015B7, 0x080015B8, 0x080015B9, 0x080015BA, 0x080015BB, 0x080015BC, 0x080015BD,
	0x080015BE, 0x080015BF, 0x080015C0, 0x080015C1, 0x080015C2, 0x080015C3, 0x080015C4, 0x080015C5,
	0x080015C6, 0x080015C7, 0x080015C8, 0x080015C9, 0x080015CA, 0x080015CB, 0x080015CC, 0x080015CD,
	0x080015CE, 0x080015CF, 0x080015D0, 0x080015D1, 0x080015D2, 0x080015D3, 0x080015D4, 0x080015D5,
	0x080015D6, 0x080015D7, 0x08001622, 0x08001623, 0x08001624, 0x08001625, 0x08001626, 0x08001627,
	0x08001628, 0x08001629, 0x0800162A, 0x0800162B, 0x0800162D,
};

// Each creature and landmark sign's picture surface (TOWN_NETWORK_PORTRAITS): a single-sided canvas in a
// carved frame, so it has no back to keep plain. Its painting is T_<surface>, stored the way the retail
// texture is (a quarter-turn round on the sixteen landscape frames). Isparian (0x08001608) keeps its retail
// picture: the adventurers' helmets are iconic and the remaster could not keep them.
static const uint32 PortraitSurfaces[] = {
	0x080015E4, 0x080015E5, 0x080015E6, 0x080015E7, 0x080015E8, 0x080015E9, 0x080015EA, 0x080015EB,
	0x080015EC, 0x080015ED, 0x080015EE, 0x080015EF, 0x080015F0, 0x080015F1, 0x080015F2, 0x080015F3,
	0x080015F4, 0x080015F5, 0x080015F6, 0x080015F7, 0x080015F8, 0x080015F9, 0x080015FA, 0x080015FB,
	0x080015FC, 0x080015FD, 0x080015FE, 0x080015FF, 0x08001600, 0x08001601, 0x08001602, 0x08001603,
	0x08001604, 0x08001605, 0x08001606, 0x08001607, 0x08001609, 0x0800160A, 0x0800160B,
	0x0800160C, 0x0800160D, 0x0800160E, 0x0800160F, 0x08001610, 0x08001611, 0x08001612, 0x08001613,
	0x08001614, 0x08001615, 0x08001616, 0x08001617, 0x08001618, 0x08001619, 0x0800161A, 0x0800161B,
	0x0800161C, 0x0800161D, 0x0800161E, 0x0800161F, 0x0800162C, 0x0800162E,
};

static const FName ScrollBoundTag(TEXT("TownNetworkScrollBound"));
// A sign's marker hangs about 1 m from the sign's origin; the next light along a corridor is metres off.
static constexpr double LampReachCm = 150.0;

static TAutoConsoleVariable<float> CVarLampScale(TEXT("ac.TownNetworkScrollLampScale"), .1f,
	TEXT("Intensity of the retail light marker that hangs in front of each Town Network sign. Retail's\n")
	TEXT("clamped lighting kept a sign readable under it; ours blows its parchment out. 1 = native."));

// Every resident Town Network sign, for LampScale.
static TArray<TWeakObjectPtr<const UMeshComponent>> ResidentSigns;

static FSoftObjectPath MasterPath()
{
	return AcTownDecorationAssets::ObjectPath(FString(AcTownNetworkScrolls::AssetRoot) + TEXT("M_Scroll"));
}

bool AcTownNetworkScrolls::IsSignSetup(uint32 SetupId)
{
	return SetupId >= FirstSetupId && SetupId <= LastSetupId;
}

static bool Contains(TConstArrayView<uint32> Surfaces, uint32 Surface)
{
	return Surfaces.Contains(Surface);
}

bool AcTownNetworkScrolls::IsPortrait(uint32 Surface)
{
	return Contains(PortraitSurfaces, Surface);
}

FSoftObjectPath AcTownNetworkScrolls::PaintingPath(uint32 Surface)
{
	if (!Contains(ScrollSurfaces, Surface) && !IsPortrait(Surface)) { return FSoftObjectPath(); }
	return AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sT_%08X"), AssetRoot, Surface));
}

// The slot that carries a sign's name or picture, its surface and its painting.
static int32 FindPanelSlot(const UMeshComponent& Source, uint32& OutSurface, FSoftObjectPath& OutPainting)
{
	const TArray<FName> Names = Source.GetMaterialSlotNames();
	for (int32 Slot = 0; Slot < Names.Num(); ++Slot)
	{
		const FString Name = Names[Slot].ToString();
		if (Name.StartsWith(TEXT("surface_0x")))
		{
			OutSurface = FParse::HexNumber(Name.RightChop(10));
			OutPainting = AcTownNetworkScrolls::PaintingPath(OutSurface);
			if (OutPainting.IsValid()) { return Slot; }
		}
	}
	return INDEX_NONE;
}

static void Bind(UMeshComponent& Source)
{
	AActor* Actor = Source.GetOwner();
	if (!Actor || Source.ComponentHasTag(ScrollBoundTag)) { return; }
	uint32 Surface = 0;
	FSoftObjectPath Path;
	const int32 Slot = FindPanelSlot(Source, Surface, Path);
	if (Slot == INDEX_NONE) { return; }
	UTexture* Painting = Cast<UTexture>(Path.ResolveObject());
	UMaterialInterface* Master = Cast<UMaterialInterface>(MasterPath().ResolveObject());
	if (!Painting || !Master)
	{
		UAcTownNetworkScrollLoadComponent::Start(Source, Path);
		return;
	}
	// Outered to the actor, not a component, so the mirror's weather pass wraps it like any authored part.
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Master, Actor);
	if (!Material) { return; }
	Material->SetTextureParameterValue(TEXT("Painting"), Painting);
	// A portrait's canvas is single-sided: whichever side the master reads, it shows the painting.
	if (AcTownNetworkScrolls::IsPortrait(Surface)) { Material->SetTextureParameterValue(TEXT("BackPainting"), Painting); }
	UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Material);
	Source.ComponentTags.Add(ScrollBoundTag);
}

void AcTownNetworkScrolls::Attach(UMeshComponent& Source, uint32 SetupId)
{
	if (!IsSignSetup(SetupId)) { return; }
	ResidentSigns.AddUnique(&Source);
	Bind(Source);
}

float AcTownNetworkScrolls::ConfiguredLampScale()
{
	return FMath::Clamp(CVarLampScale.GetValueOnGameThread(), 0.f, 1.f);
}

float AcTownNetworkScrolls::LampScale(const ULightComponent& Light)
{
	const FVector At = Light.GetComponentLocation();
	for (int32 Index = ResidentSigns.Num() - 1; Index >= 0; --Index)
	{
		const UMeshComponent* Sign = ResidentSigns[Index].Get();
		if (!Sign)
		{
			ResidentSigns.RemoveAtSwap(Index);
			continue;
		}
		if (Sign->GetWorld() == Light.GetWorld() &&
			FVector::DistSquared(Sign->GetComponentLocation(), At) < LampReachCm * LampReachCm)
		{
			return ConfiguredLampScale();
		}
	}
	return 1.f;
}

void AcTownSigns::Attach(UMeshComponent& Source, uint32 SetupId)
{
	AcTownBanners::Attach(Source, SetupId);
	AcTownNetworkScrolls::Attach(Source, SetupId);
}

UAcTownNetworkScrollLoadComponent::UAcTownNetworkScrollLoadComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.25f;
}

void UAcTownNetworkScrollLoadComponent::Start(UMeshComponent& Source, const FSoftObjectPath& Painting)
{
	AActor* Actor = Source.GetOwner();
	if (!Actor || Actor->FindComponentByClass<UAcTownNetworkScrollLoadComponent>()) { return; }
	UAcTownNetworkScrollLoadComponent* Component = NewObject<UAcTownNetworkScrollLoadComponent>(Actor);
	Component->Source = &Source;
	Component->Load.Request({Painting, MasterPath()});
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

void UAcTownNetworkScrollLoadComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Load.IsComplete()) { return; }
	if (IsValid(Source)) { Bind(*Source); }
	if (IsValid(Source) && !Source->ComponentHasTag(ScrollBoundTag))
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("Town Network scroll on %s: painting did not load; keeping the retail scroll"),
			*GetNameSafe(GetOwner()));
	}
	DestroyComponent();
}

void UAcTownNetworkScrollLoadComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Load.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
