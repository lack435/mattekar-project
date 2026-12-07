#pragma once

#include "HAL/Platform.h"

class ASkeletalMeshActor;
class UAcRuntimeContentCacheDomain;
struct FAcRuntimeSkeletalCompose;

// Camera collision for an animated fixture (#2807): a door, gate or other object the mirror draws with a
// runtime skeletal rig, which carries no query body of its own. Each rig part gets a hidden camera proxy
// (AcUtil::CameraProxyTag) built from the part's GfxObj mesh and riding its Part%02d bone, so the body
// follows the pose. Stateless: the proxies live on the actor; the mirror owns when they block.
namespace AcAnimatedFixtureCamera
{
	// Turn the actor's proxies on or off. Turning them on builds them first, from Compose's part
	// GfxObjs; null Compose, or a part mesh still loading, returns false so the caller retries next
	// frame. A part that cannot be built leaves the door with no proxies (logged) and returns true, so
	// nothing retries until the door next closes. Turning them on also rebinds each proxy to its bone, so a rig mesh swap since the last
	// time cannot leave one frozen at an old pose.
	bool SetBlocking(ASkeletalMeshActor& Actor, bool bBlocks, const FAcRuntimeSkeletalCompose* Compose,
		UAcRuntimeContentCacheDomain& Content);
}
