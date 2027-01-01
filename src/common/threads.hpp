// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef THREADS_HPP
#define THREADS_HPP

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

#include "cbasetypes.hpp"
#include "timer.hpp" // t_tick

/**
 * Starts a helper thread.
 *
 * Rules for the code that runs in a helper thread:
 * - It only uses data that was handed over to it. It never touches sessions, characters, monsters or other game data.
 * - It does not use timers, DBMap or ERS, they belong to the main thread.
 * - It can use aMalloc, aFree, StringBuf and the Show* functions.
 *
 * Signals are always handled by the main thread.
 * @param name: Name that is shown by the tools of the system, up to 15 characters
 * @param func: Function to run
 * @return The thread, not joinable if it could not be started
 */
std::thread thread_start( const char* name, std::function<void()> func );

/// Called by the main loop in every cycle to handle the results of helper threads, nullptr if there are none.
/// The parameter is the time in milliseconds until the next timer, the return value is the time that the main loop can sleep.
extern t_tick (*thread_results_func)( t_tick next );

/**
 * Counts the work of a group of threads, one line per group is shown together with the loop metric.
 */
class ThreadMetric{
public:
	using clock = std::chrono::steady_clock;

	explicit ThreadMetric( const char* name_ );
	~ThreadMetric();
	ThreadMetric( const ThreadMetric& ) = delete;
	ThreadMetric& operator=( const ThreadMetric& ) = delete;

	/// Has to be called after each job
	/// @param queued: Time when the job was handed over by the main thread
	/// @param started: Time when the thread started to work on it
	void add( clock::time_point queued, clock::time_point started );
	void set_threads( size_t count ){ this->threads = count; }

	/// Shows the metrics of all groups and starts from zero again
	/// @param elapsed: Milliseconds since the last call
	static void show_all( t_tick elapsed );

private:
	const char* const name;
	std::atomic<size_t> threads{ 0 };
	std::atomic<uint64> jobs{ 0 };
	std::atomic<uint64> busy_us{ 0 };
	std::atomic<uint64> longest_wait_us{ 0 };
	std::atomic<uint64> longest_job_us{ 0 };
};

#endif /* THREADS_HPP */
