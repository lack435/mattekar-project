#pragma once

#include "Containers/ArrayView.h"
#include "Math/Box.h"
#include "Math/Vector.h"

struct FAcEnvCell;

/** A dungeon cell's whole analytic shell as scalar measurements, which a fitted kit matches instead
 *  of the cell's shape id (#3398). tools/world_art/envcell_profile.py prints them for installed cells. */
namespace AcEnvCellProfile
{
/** The planar faces one finish wears on one plane: inward unit normal, plane distance and summed area (AC metres). */
struct FFace
{
	uint32 Finish = 0;
	FVector Normal = FVector::ZeroVector;
	double Distance = 0;
	double Area = 0;
};

/** Whether every planar face of Cell is one of Faces by actual finish and plane, each face's area is
 *  all there, the shell fills Bounds (the shell's own frame, y negated, metres) and its openings are
 *  exactly Openings (AC metres). A cell with no faces or no openings never matches. */
bool Matches(const FAcEnvCell& Cell, TConstArrayView<FFace> Faces, const FBox& Bounds, TConstArrayView<FBox> Openings);
}
