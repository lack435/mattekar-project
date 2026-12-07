#pragma once

#include "AcItemStudio.h"
#include "AcWeaponElement.h"
#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "RHIShaderPlatform.h"
#include "Templates/Function.h"

class AStaticMeshActor;
class UMaterialInstanceDynamic;
class UNiagaraComponent;
class UWorld;

/**
 * An element effect in the item studio (AcItemStudio::FOptions::Element; issue #3277): the game's system on the
 * game's blade solve (AcWeaponElementPlacement), attached to a studio mesh and simulated in fixed steps, so a still
 * or a motion frame shows what the game draws on that element's weapon.
 */
struct FAcStudioElement
{
	UNiagaraComponent* Component = nullptr;
	/** The element's overlay on the studio mesh; null for an element without one. */
	UMaterialInstanceDynamic* Overlay = nullptr;
	float BladeLengthCm = 0.0f;
	float Roundness = 0.0f;
	float Strength = 1.0f;
	/** The blade's hooks for the overlay (AcWeaponElement::GetOverlayHooks). */
	TArray<FVector4f> OverlayHooks;
	/** The blade's profile for the overlay (AcWeaponElement::GetOverlayProfile). */
	TArray<FVector4f> OverlayProfile;
};

/** The game's element for a studio one (FOptions::Element); None for none or one the registry does not have. */
EAcWeaponElement AcStudioWeaponElement(const FString& Element);

/**
 * Where Element's effect sits on the item, in its own frame (the Setup frame, centimetres), solved as the game solves
 * it: the element's hooks from the item's Setup or from the alias registered to its payload that carries the element
 * (the Flaming, Frost, ... variant), the blade from its Classic mesh (the payload's when Classic is not mounted).
 * OutStrength and OutTint are the strength and colour the game gives that Setup (FAcWeaponElementClaim). With no Setup
 * carrying the element, the effect spans the whole weapon beyond the hand at full strength in the system's own colour
 * and OutNote says so. False with OutError when
 * there is nothing to solve on.
 */
bool AcSolveStudioBlade(UWorld& World, uint32 SetupId, const FString& PayloadDirectory, const FString& Element,
	AcWeaponElement::FBlade& OutBlade, float& OutStrength, FLinearColor& OutTint, FString& OutNote, FString& OutError);

/**
 * Attach Element's effect, placed on Blade, to Actor (a studio mesh) fully faded in at Strength (User.Strength) in Tint
 * (User.Tint), and its overlay to the mesh, with every material it draws ready. Seen only by scene captures. False with OutError (the system
 * did not load or is still compiling, a material did not compile).
 */
bool AcAttachStudioElement(AStaticMeshActor& Actor, const FString& Element, const AcWeaponElement::FBlade& Blade,
	float Strength, const FLinearColor& Tint, EShaderPlatform ShaderPlatform, FAcStudioElement& OutElement,
	FString& OutError);

/** Point each overlay at where its effect now is: its blade frame is in world space, so after the item moves. */
void AcFollowStudioElements(TConstArrayView<FAcStudioElement> Elements);

/**
 * Simulate every effect about Seconds further, in the studio's fixed steps (the nearest whole number of them). Place
 * runs before each step with the seconds since this call began, to move the items for it; each overlay follows its
 * effect afterwards. Returns the seconds simulated, so a caller stepping toward a series of times carries the
 * remainder rather than drifting from them.
 */
double AcAdvanceStudioElements(TConstArrayView<FAcStudioElement> Elements, double Seconds,
	TFunctionRef<void(double)> Place);
