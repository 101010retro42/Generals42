/*
**  Keeping two vehicles from occupying the same ground.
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

// Retro42 group movement, layer 0: no two ground bodies occupy the same ground.
// Called once per logic frame, after every module has moved its object and before the partition
// is rebuilt. See BodySeparation.cpp for why this is a position correction and not a force.

#pragma once

/// Move overlapping ground bodies apart. Off with GENERALS42_NOSEPARATE=1.
void separateGroundBodies();
