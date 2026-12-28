#include "AcCharacterSceneVeil.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"

static TAutoConsoleVariable<float> CVarVeil(TEXT("ac.CharacterScene.Veil"), -1.0f,
	TEXT("Holds the dark that hides a character scene's place while it is built (#9476): 1 all of it, 0 none. -1 is off."));

/** Built by ue/Tools/character_scene_veil_material.py. */
static const TCHAR* const VeilMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/CharacterScreens/M_CharacterSceneVeil.M_CharacterSceneVeil");
static const TCHAR* const CardMeshPath = TEXT("/Engine/BasicShapes/Plane");
static const FName VeilAmount(TEXT("Veil"));
static const FName VeilFeet(TEXT("Feet"));

/** GetPlaceShare's. */
static float PlaceShare = 1.0f;

/** Close before the lens, wider than any view. */
static constexpr double CardDistance = 40.0;
static constexpr double CardScale = 4.0;
/** Over the place's smoke, snow and glass. */
static constexpr int32 CardSortPriority = UAcCharacterSceneVeil::FigureSortPriority - 1;

void UAcCharacterSceneVeil::Update(ACameraActor& Camera, const FVector& Feet, float Amount)
{
	if (!IsValid(Card))
	{
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, VeilMaterialPath);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, CardMeshPath);
		if (!Base || !Mesh)
		{
			return;
		}
		Card = NewObject<UStaticMeshComponent>(&Camera);
		Material = UMaterialInstanceDynamic::Create(Base, Card);
		Card->SetStaticMesh(Mesh);
		Card->SetMaterial(0, Material);
		Card->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Card->SetCastShadow(false);
		Card->bAffectDistanceFieldLighting = false;
		Card->bAffectDynamicIndirectLighting = false;
		Card->bVisibleInRayTracing = false;
		Card->SetTranslucentSortPriority(CardSortPriority);
		Card->SetupAttachment(Camera.GetCameraComponent());
		// The plane's normal is up: turned to the lens.
		Card->SetRelativeTransform(FTransform(FRotator(90.0, 0.0, 0.0), FVector(CardDistance, 0.0, 0.0), FVector(CardScale)));
		Card->RegisterComponent();
		QuietFrames = 0;
	}
	if (!IsDrawable())
	{
		QuietFrames = Card->CheckPSOPrecachingAndBoostPriority() ? 0 : QuietFrames + 1;
	}
	const float Held = CVarVeil.GetValueOnGameThread();
	Amount = Held >= 0.0f ? FMath::Min(Held, 1.0f) : Amount;
	PlaceShare = 1.0f - Amount;
	Card->SetVisibility(Amount > 0.0f);
	Material->SetScalarParameterValue(VeilAmount, Amount);
	// From the lens, so that no origin is too far off for a shader's numbers.
	const FVector FromLens = Feet - Camera.GetActorLocation();
	Material->SetVectorParameterValue(VeilFeet, FLinearColor(FromLens));
}

bool UAcCharacterSceneVeil::IsVisible() const
{
	return IsValid(Card) && Card->IsVisible();
}

void UAcCharacterSceneVeil::Clear()
{
	PlaceShare = 1.0f;
}

float UAcCharacterSceneVeil::GetPlaceShare()
{
	return PlaceShare;
}
