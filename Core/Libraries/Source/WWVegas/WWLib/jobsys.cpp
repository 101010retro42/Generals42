/*
**  Fork-join worker pool implementation (see jobsys.h for the contract).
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

#include "jobsys.h"

#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

namespace {
	thread_local bool t_isWorker = false;
}

struct JobSystemClass::Impl
{
	std::mutex						Mutex;
	std::condition_variable			WorkCV;		// workers wait here for a new job (or shutdown)
	std::condition_variable			DoneCV;		// Parallel_For waits here for the job to finish
	std::vector<std::thread>		Workers;

	// Current job. All non-atomic fields are read/written ONLY under Mutex; workers snapshot them at
	// wake-up and then pull chunks off the atomics lock-free. Fn is nulled when the job's Parallel_For
	// returns, so a worker that wakes late (e.g. spuriously, job already gone) snapshots null and goes
	// back to sleep — it can never dereference a caller's dead std::function.
	unsigned int					Generation = 0;
	int								Count = 0;
	int								Chunk = 1;
	const std::function<void(int)> *	Fn = nullptr;
	std::atomic<int>				NextIndex { 0 };
	std::atomic<int>				DoneCount { 0 };
	int								ActiveWorkers = 0;	// workers currently inside Work_On_Job (under Mutex)
	bool							Shutdown = false;
};

JobSystemClass & JobSystemClass::Instance()
{
	static JobSystemClass instance;
	return instance;
}

bool JobSystemClass::Is_Worker_Thread()
{
	return t_isWorker;
}

JobSystemClass::JobSystemClass()
	: P(new Impl)
{
	unsigned int hw = std::thread::hardware_concurrency();
	int workers = (hw > 1) ? (int)hw - 1 : 0;
	if (workers > 15) workers = 15;
	if (const char * env = getenv("GENERALS42_JOBTHREADS")) {
		workers = atoi(env);
		if (workers < 0) workers = 0;
		if (workers > 64) workers = 64;
	}
	WorkerCount = workers;
	P->Workers.reserve(workers);
	for (int i = 0; i < workers; i++) {
		P->Workers.emplace_back([this]() { Worker_Main(); });
	}
}

JobSystemClass::~JobSystemClass()
{
	{
		std::lock_guard<std::mutex> lock(P->Mutex);
		P->Shutdown = true;
	}
	P->WorkCV.notify_all();
	for (std::thread & t : P->Workers) {
		t.join();
	}
	delete P;
}

// Pull chunks off the current job until it is fully claimed. Runs on workers and on the Parallel_For
// caller alike; the job parameters are the caller's snapshot, so a stale invocation with fn == null
// returns immediately. The thread that completes the LAST index signals DoneCV.
void JobSystemClass::Work_On_Job(int count, int chunk, const std::function<void(int)> * fn)
{
	if (fn == nullptr) {
		return;
	}
	for (;;) {
		int begin = P->NextIndex.fetch_add(chunk);
		if (begin >= count) {
			return;
		}
		int end = begin + chunk;
		if (end > count) end = count;
		for (int i = begin; i < end; i++) {
			(*fn)(i);
		}
		if (P->DoneCount.fetch_add(end - begin) + (end - begin) == count) {
			// All indices done. Take the mutex so the notify can't slip between the caller's
			// predicate check and its wait.
			std::lock_guard<std::mutex> lock(P->Mutex);
			P->DoneCV.notify_all();
		}
	}
}

void JobSystemClass::Worker_Main()
{
	t_isWorker = true;
	unsigned int lastGeneration = 0;
	for (;;) {
		int count, chunk;
		const std::function<void(int)> * fn;
		{
			std::unique_lock<std::mutex> lock(P->Mutex);
			P->WorkCV.wait(lock, [&]() { return P->Shutdown || P->Generation != lastGeneration; });
			if (P->Shutdown) {
				return;
			}
			lastGeneration = P->Generation;
			count = P->Count;
			chunk = P->Chunk;
			fn = P->Fn;
			P->ActiveWorkers++;
		}
		Work_On_Job(count, chunk, fn);
		{
			std::lock_guard<std::mutex> lock(P->Mutex);
			P->ActiveWorkers--;
		}
		P->DoneCV.notify_all();
	}
}

void JobSystemClass::Parallel_For(int count, int chunk, const std::function<void(int)> & fn)
{
	if (count <= 0) {
		return;
	}
	if (chunk < 1) chunk = 1;

	// No workers, or called from inside a job: run serially right here.
	if (WorkerCount == 0 || t_isWorker) {
		for (int i = 0; i < count; i++) {
			fn(i);
		}
		return;
	}

	{
		std::lock_guard<std::mutex> lock(P->Mutex);
		P->Count = count;
		P->Chunk = chunk;
		P->Fn = &fn;
		P->NextIndex.store(0);
		P->DoneCount.store(0);
		P->Generation++;
	}
	P->WorkCV.notify_all();

	Work_On_Job(count, chunk, &fn);

	// Wait until every index is processed AND no worker is still inside the job — a straggler between
	// its last chunk and its ActiveWorkers-- must not overlap the next Parallel_For's state reset.
	{
		std::unique_lock<std::mutex> lock(P->Mutex);
		P->DoneCV.wait(lock, [&]() { return P->DoneCount.load() == count && P->ActiveWorkers == 0; });
		P->Fn = nullptr;
	}
}
