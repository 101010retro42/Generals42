/*
**	Command & Conquer Generals Zero Hour(tm) — native Linux/Android port
**	RHI internal: per-backend device factories.
**
**	This program is free software: you can redistribute it and/or modify it under the
**	terms of the GNU General Public License as published by the Free Software Foundation,
**	either version 3 of the License, or (at your option) any later version.
*/

// Internal header: the Vulkan backend translation unit provides its factory; the public
// Rhi::CreateDevice() (rhi.cpp) dispatches to it. Not part of the public RHI. Vulkan-only since
// the D3D8/DXVK and GLES backends were retired (docs/vulkan-only-migration.md).

#pragma once

#include "rhi.h"

namespace Rhi {

#ifdef SAGE_HAS_VULKAN
IDevice* CreateVulkanDevice();    // rhi/vulkan/rhi_vulkan.cpp — the sole native backend
#endif

} // namespace Rhi
