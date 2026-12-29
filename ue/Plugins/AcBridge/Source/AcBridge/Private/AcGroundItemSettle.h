#pragma once

#include "Containers/ArrayView.h"
#include "Math/Box.h"
#include "Math/Sphere.h"
#include "Math/Transform.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

class AActor;
class UAcBridgeSubsystem;
class UWorld;

/**
 * #10202: an item lying loose in the world is held up by a small collision ball, not by its model, so many float: a pile
 * of coins hangs 10 cm over the grass. Retail draws them so too, but without a shadow it did not show. Outside Classic
 * and the Original View the item is drawn on the surface under it instead. Only the drawing goes down: the client's
 * position, its use and its collision stay.
 */
namespace AcGroundItemSettle
{
	/** Marks the actor of a loose item, so that a pile on one spot never settles onto itself. */
	extern const FName LooseItemTag;
	/** Marks it while it is drawn lower. A placed prop's own table settling (UAcAuthoredPropComponent::SettleOnTable) then
	 *  leaves it alone, and it is not lowered while that settling holds it: together they moved it back and forth. */
	extern const FName LoweredItemTag;

	bool IsEnabled(const UWorld& World);

	/** The collision balls a Setup moves on, in its own frame (cm, unscaled); empty for one with none of its own. Read once
	 *  per Setup from the player's game data. The view lasts until the next call. */
	TConstArrayView<FSphere> FindBalls(const UAcBridgeSubsystem* Subsystem, uint32 SetupId);

	/** How far (cm) under its origin these balls reach where Native turns and scales it: that is how high it lies over the
	 *  ground. Unset with no ball. */
	TOptional<double> MeasureBallReach(TConstArrayView<FSphere> Balls, const FTransform& Native);

	/** What Item draws, in its own frame. Its first mesh answers while nothing is drawn yet (its Remastered mesh loads). */
	FBox FindDrawnBox(const AActor& Item);

	/**
	 * How far (cm, never negative) to draw Item under where the client has it. DrawnBox is in the item's frame, Native
	 * where the client has it. It stops at the first contact, and goes no further than its ball holds it up
	 * (BallReach): what lies higher was put there. bFalling: it has not landed, so it goes down by all of that and does
	 * not jump when it lands.
	 */
	double MeasureDrop(const AActor& Item, const FBox& DrawnBox, const FTransform& Native, TOptional<double> BallReach,
		bool bFalling);
}
