/*
**  Minimal fork-join worker pool for data-parallel loops (JobSystemClass::Parallel_For).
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

#pragma once

#include <functional>

// Minimal fork-join worker pool. Built for the parallel animation pre-pass in W3DScene.cpp
// (Update_Animation across all visible animated objects each frame — its only current caller),
// but generic: any data-parallel loop with the constraints below can use it.
// One global pool, lazily created on first use and joined at process
// exit. Fork-join only: Parallel_For blocks the calling thread (which also participates in the work)
// until every index has been processed. Not re-entrant — calling Parallel_For from inside a job runs
// the nested loop serially on that worker instead.
//
// Worker count = min(hardware_concurrency - 1, 15), overridable with GENERALS42_JOBTHREADS
// (0 = no workers; every Parallel_For runs serially on the caller).
class JobSystemClass
{
public:
	static JobSystemClass & Instance();

	// Run fn(i) for every i in [0, count), split across the pool + the calling thread in blocks of
	// chunk indices. Blocks until all indices are done. fn must be safe to run concurrently for
	// distinct i.
	void Parallel_For(int count, int chunk, const std::function<void(int)> & fn);

	int Worker_Count() const { return WorkerCount; }

	// True on a pool worker thread (inside a job). Lets callers assert code is NOT running on a worker.
	static bool Is_Worker_Thread();

private:
	JobSystemClass();
	~JobSystemClass();
	JobSystemClass(const JobSystemClass &) = delete;
	JobSystemClass & operator=(const JobSystemClass &) = delete;

	void Worker_Main();
	void Work_On_Job(int count, int chunk, const std::function<void(int)> * fn);

	struct Impl;
	Impl *	P;
	int		WorkerCount;
};
