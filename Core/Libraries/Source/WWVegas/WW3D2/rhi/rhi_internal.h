/*
**  RHI internal header: per-backend device factories.
**  Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
**  Copyright 2026 Retro42
**
**  This program is free software: you can redistribute it and/or modify
**  it under the terms of the GNU General Public License as published by
**  the Free Software Foundation, either version 3 of the License, or
**  (at your option) any later version.
**
**  This program is distributed in the hope that it will be useful,
**  but WITHOUT ANY WARRANTY; without even the implied warranty of
**  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**  GNU General Public License for more details.
**
**  You should have received a copy of the GNU General Public License
**  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// Internal header: the Vulkan backend translation unit provides its factory; the public
// Rhi::CreateDevice() (rhi.cpp) dispatches to it. Not part of the public RHI. Vulkan-only since
// the D3D8/DXVK and GLES backends were retired at feature parity.

#pragma once

#include "rhi.h"

namespace Rhi {

#ifdef SAGE_HAS_VULKAN
IDevice* CreateVulkanDevice();    // rhi/vulkan/rhi_vulkan.cpp — the sole native backend
#endif

} // namespace Rhi
