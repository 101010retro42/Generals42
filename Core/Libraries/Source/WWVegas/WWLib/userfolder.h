/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 Generals42 contributors
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

#include <filesystem>
#include <system_error>

// Retro42: the name of the folder that holds the player's settings, saves and replays, inside <parent>.
// The game was called GeneralsX before; a player who has only that folder keeps it.
inline const char *UserFolderName(const std::filesystem::path &parent)
{
	std::error_code ignored;
	if (!std::filesystem::exists(parent / "Generals42", ignored) && std::filesystem::is_directory(parent / "GeneralsX", ignored))
		return "GeneralsX";
	return "Generals42";
}
