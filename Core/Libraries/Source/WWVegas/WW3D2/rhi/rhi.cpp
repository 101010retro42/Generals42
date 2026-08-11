/*
**  RHI device factory / dispatch — creates the Vulkan device.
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

#include "rhi.h"
#include "rhi_internal.h"

namespace Rhi {

IDevice* CreateDevice(Backend /*backend*/)
{
	// Vulkan-only: the D3D8/DXVK reference and GLES3 backends were retired at feature
	// parity. Vulkan is the sole implementation.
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
