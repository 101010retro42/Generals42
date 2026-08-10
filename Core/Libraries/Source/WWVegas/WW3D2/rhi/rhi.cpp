/*
**	Command & Conquer Generals Zero Hour(tm) — native Linux/Android port
**	RHI device factory / dispatch.
**
**	This program is free software: you can redistribute it and/or modify it under the
**	terms of the GNU General Public License as published by the Free Software Foundation,
**	either version 3 of the License, or (at your option) any later version.
*/

#include "rhi.h"
#include "rhi_internal.h"

namespace Rhi {

IDevice* CreateDevice(Backend /*backend*/)
{
	// Vulkan-only: the D3D8/DXVK reference and GLES3 backends were retired (see
	// docs/vulkan-only-migration.md). Vulkan is the sole implementation.
#ifdef SAGE_HAS_VULKAN
	return CreateVulkanDevice();
#else
	return nullptr;                                      // built without SAGE_USE_VULKAN
#endif
}

void DestroyDevice(IDevice* device)
{
	delete device;
}

} // namespace Rhi
