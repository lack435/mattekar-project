#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"

class AActor;
class UNiagaraComponent;

/**
 * Where on a body a spell aura may take hold of it (#4742 S5; docs/spell-effects.md "Auras"): a few of the body's own
 * joints, spread from its feet to its head, given to the aura's system each frame so what it strings to the body (a
 * strand of light) is rooted on the body as it moves, not beside a guess at it.
 */
namespace AcSpellAuraAnchors
{
	/** How many a system is given at most (User.Anchor0 .. User.Anchor7). */
	inline constexpr int32 MaxCount = 8;

	/** The bones of Actor's skeleton to anchor at, spread evenly by height as it stands now; none when it has no
	 *  skeleton (a static body: the system then makes do without). */
	TArray<int32, TInlineAllocator<MaxCount>> ChooseBones(const AActor& Actor);

	/** Where Bones are now, in Aura's own space, as User.Anchor<N> and User.AnchorCount. */
	void Drive(UNiagaraComponent& Aura, const AActor& Actor, TConstArrayView<int32> Bones);
}
