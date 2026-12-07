#pragma once

#include "Containers/UnrealString.h"

/**
 * The Item Studio tab: browse the registered Remastered items in the item studio (AcItemStudio) during PIE,
 * orbiting with the mouse, switching lighting, view and side, and saving a shot. Opened from Tools >
 * AcBridge > Item Studio or the console command ac.ItemStudioPanel.
 */
namespace AcItemStudioPanel
{
	void Register();
	void Unregister();
	void Open();
}
