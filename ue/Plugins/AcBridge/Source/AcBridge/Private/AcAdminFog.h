#pragma once

#include "Math/Color.h"

/**
 * #9654: the server's fog mode (AdminEnvirons) in the Remastered look. Eases the server's colour into the weather's
 * own fog and sky light; at no strength the caller leaves every value as it was.
 */
class FAcAdminFog final
{
public:
	/** Fog is the server's fog colour (ARGB), or 0 for none. Nothing shows the world (a login, a portal): bWorldHidden,
	 *  and a change is whole at once. */
	void Advance(uint32 Fog, bool bWorldHidden, float DeltaSeconds);
	void Reset() { *this = {}; }

	/** 0 with no fog mode, 1 with it fully in. */
	float GetStrength() const;
	/** The fog's light: the server's colour with a little grey, so shapes stay readable in it, a black one too. */
	FLinearColor GetFogColor() const;
	/** What the sky light is multiplied by: the fog's hue at about the same brightness, white without a fog mode. */
	FLinearColor GetLightTint() const;

private:
	FLinearColor Color{FLinearColor::Black};
	float Blend = 0.0f;
};
