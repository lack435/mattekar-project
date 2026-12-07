#pragma once

#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "PhysicsEngine/BoxElem.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class AActor;
class UMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FAcEnvCell;

/** The reinforced stone-and-timber room and its passage (the Drudge Hideout's first slice, #4173):
 *  saved fitted linings chosen by a cell's whole shell and actual finishes, never its shape id.
 *  The room stands in the world with one to four doorways. Its lower room is assembled per side,
 *  each side with a doorway or without; its roof and doorway mouths are the same cells everywhere.
 *  The fitted lower room and mouths need the complete room. The same oculus roof also fits the
 *  alternate chamber that pairs it with a different wall and floor palette. */
namespace AcDrudgeCitadel
{
inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/");
/** The timber door frame setup that stands in these rooms, and in many rooms of other styles. */
inline constexpr uint32 DoorFrameSetup = 0x020001E7;
inline constexpr uint32 CeilingBeamModel = 0x010009C8;
/** Only placed on the visible mouth lining when the outer portal also meets a fitted hall. */
inline const FName HallMouthTag(TEXT("MattekarOculusHallMouth"));

/** Whether the kit knows this cell's shell and finishes. A roof or doorway mouth also needs its
 *  room, which Attach checks: this alone says the kit's assets are wanted. */
bool IsStyled(const FAcEnvCell& Cell);
/** When Cell is the lower room of a reinforced (oculus) room the kit lines, under its roof, the piece's name: its
 *  doorway layout, room_shell_ and the sides with a doorway (room_shell_wen). Else none. */
FName LinedRoomShell(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** The cells (by index) a lined lower room opens onto that are parts of the same room: its roof and doorway mouths. */
TArray<uint16> LinedRoomParts(const FAcEnvCell& Room, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** A doorway of a lined lower room: the side it opens on and the cells through it. */
struct FRoomDoorway
{
	/** The side, a unit axis in the room's frame (AC). */
	FVector Outward = FVector::ZeroVector;
	/** How far out of the room's origin, along Outward, the doorway meets the outside (metres). */
	double Face = 0.0;
	/** The doorway mouth and the cell beyond it, by index. */
	uint16 Mouth = 0;
	uint16 Outside = 0;
};
/** The doorways of a lined lower room (LinedRoomShell), each with the cell it opens onto; none for any other cell. */
TArray<FRoomDoorway> LinedRoomDoorways(const FAcEnvCell& Room, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** When Cell is the long arm of an L-passage the kit lines, the index of its short arm (the elbow's other
 *  cell, in the same frame); else none. */
TOptional<uint16> CornerPassageBranch(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** Retail's bare white floor marker (0x020001CA: a light with nothing drawn, 1.3 m of reach, 0.7 m up) in the long arm of an
 *  L-passage the kit lines. Its hard white disc is retired under Remastered art, and the passage's own torch lights it. */
inline constexpr uint32 CornerMarkerSetup = 0x020001CA;
bool IsRetiredCornerMarker(const FAcEnvCell& Cell, uint32 ModelId, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** The owner of the sconce on the inner return of a pair of opposing elbows. */
bool UsesInnerCornerTorch(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
TArray<FSoftObjectPath> AssetPaths();
/** Lines a styled cell's shell with its saved pieces; false leaves the shell native (an unknown
 *  shell, part of a room the kit cannot line whole, or a kit that is not wholly loaded).
 *  FindCell returns another cell of the same landblock by index. */
bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** The door frame standing in a cell the kit lines takes the kit's frame; any other stays native. */
bool AttachDoorFrame(UMeshComponent& Frame, uint32 SetupId, const FAcEnvCell& Host,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
/** A visible piece of the kit's lining on Shell (a cell's shell actor), or null: the kit does not line the cell, or
 *  World Art is Classic. */
const UStaticMeshComponent* FindLining(const AActor& Shell);
/** The stone that closes a passage opening of the kit (#4678, #4729): the straight donor wall a T or four-way cuts away
 *  for a side mouth. Its open face is 3.33 m wide at -Y of its frame, looking toward +Y. Null until the kit's set is
 *  loaded. */
UStaticMesh* SecretDoorFacing();
/** Dress the structural pier at the centre of a reinforced cross hall. */
void AttachPier(UMeshComponent& Prop, uint32 Model, const FAcEnvCell& Cell);
/** Cover a placed ceiling beam only where its cell successfully fitted a roof over it. */
void CoverCeilingBeam(UMeshComponent& Beam, const UMeshComponent& Shell);
/** The straight ramp trim's camera core, in the trim's space: one slab under its stepped board
 *  ceiling, so the camera does not pop at every course (#4401). */
FKBoxElem RampCeilingCameraCore(const UStaticMesh& Trim);
}
