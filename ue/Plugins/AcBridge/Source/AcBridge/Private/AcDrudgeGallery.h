#pragma once

#include "Containers/Array.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

struct FAcEnvCell;
struct FAcEnvCellPatch;
class UStaticMeshComponent;

namespace AcDrudgeGallery
{
uint32 HalfArchSlots(const FAcEnvCell& Cell);
FVector2D HalfArchOrigin(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch, double PanelWidth);
bool IsStyled(const FAcEnvCell& Cell);
/** The diagonal arch's upper paving is clipped to its trapezoidal footprint by the hall floor fitter. */
bool IsDiagonalDeck(const FAcEnvCell& Cell);
bool IsDiagonalMouth(const FAcEnvCell& Cell);
const FAcEnvCell* TallArchDeck(const FAcEnvCell& Mouth, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool IsDiagonalWall(const FAcEnvCell& Cell, int32 Slot);
/** A six-metre storey of one to three whole ten-metre landing walls and nothing else drawn (or the gallery's door wall):
 *  between a lower and an upper hall storey it takes the gallery's band. */
bool IsMiddleWall(const FAcEnvCell& Cell);
void AppendAssets(TArray<FSoftObjectPath>& Paths);
void Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
