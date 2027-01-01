// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "cores.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "showmsg.hpp"
#include "threads.hpp"

bool cores_on = false;
bool cores_active = false;
thread_local int32 core_id = -1;
void (*cores_done_func)() = nullptr;
std::vector<uint8> cores_of_groups;
std::array<std::vector<uint64>, MAX_CORES> cores_load;

static std::mutex mutex; // protects everything below
static std::condition_variable work_added;
static std::condition_variable core_stopped;
static std::condition_variable cores_continue;

static std::vector<std::thread> threads;
static int32 core_num = 1;
static const std::function<void( int32 )>* current_work = nullptr;
static uint32 current_round = 0;
static bool stopping = false;

/// Cores that finished their share or stand still
static int32 stopped = 0;
/// Cores that stand still, because another one has to be alone
static int32 waiting = 0;
/// Core that is alone or waits for it, -1 = none
static int32 alone = -1;
/// How often a core was alone
static uint32 alone_count = 0;
/// A core has to be alone. Checked without the lock after every callback.
static std::atomic<bool> alone_wanted{ false };
static struct s_cores_metric metric = {};

/// Stands still until no other core has to be alone.
static void stand_still( std::unique_lock<std::mutex>& lock ){
	while( alone >= 0 ){
		uint32 count = alone_count;

		stopped++;
		waiting++;
		core_stopped.notify_all();
		cores_continue.wait( lock, [count](){ return count != alone_count; } );
	}
}

void cores_wait_alone(){
	auto start = std::chrono::steady_clock::now();
	std::unique_lock<std::mutex> lock( mutex );

	stand_still( lock );

	alone = core_id;
	alone_wanted.store( true, std::memory_order_relaxed );
	core_stopped.wait( lock, [](){ return stopped == core_num - 1; } );
	cores_on = false;

	metric.times++;
	metric.wait_us += static_cast<uint32>( std::chrono::duration_cast<std::chrono::microseconds>( std::chrono::steady_clock::now() - start ).count() );
}

void cores_point(){
	if( !cores_active || core_num <= 1 ){
		return;
	}

	if( !cores_on ){
		// This core was alone
		std::lock_guard<std::mutex> lock( mutex );

		cores_on = true;
		alone = -1;
		// The waiting cores count as running from now on, not only when they wake up
		stopped -= waiting;
		waiting = 0;
		alone_count++;
		alone_wanted.store( false, std::memory_order_relaxed );
		cores_continue.notify_all();
	}else if( alone_wanted.load( std::memory_order_relaxed ) ){
		std::unique_lock<std::mutex> lock( mutex );

		stand_still( lock );
	}
}

/// Does the share of this core
static void core_work( const std::function<void( int32 )>& work ){
	work( core_id );
	cores_point();

	std::lock_guard<std::mutex> lock( mutex );

	stopped++;
	core_stopped.notify_all();
}

static void core_thread( int32 core ){
	uint32 last_round = 0;

	core_id = core;

	std::unique_lock<std::mutex> lock( mutex );

	while( true ){
		work_added.wait( lock, [last_round](){ return stopping || current_round != last_round; } );

		if( stopping ){
			return;
		}

		last_round = current_round;

		const std::function<void( int32 )>& work = *current_work;

		lock.unlock();
		core_work( work );
		lock.lock();
	}
}

int32 cores_init( int32 count ){
	core_id = 0;
	stopping = false;
	current_round = 0;

	for( core_num = 1; core_num < count && core_num < MAX_CORES; core_num++ ){
		int32 core = core_num;
		std::thread thread = thread_start( ( "core " + std::to_string( core ) ).c_str(), [core](){ core_thread( core ); } );

		if( !thread.joinable() ){
			ShowError( "cores_init: Failed to start core %d of %d, the server continues with %d.\n", core_num + 1, count, core_num );
			break;
		}

		threads.push_back( std::move( thread ) );
	}

	return core_num;
}

void cores_final(){
	{
		std::lock_guard<std::mutex> lock( mutex );

		stopping = true;
		work_added.notify_all();
	}

	for( std::thread& thread : threads ){
		thread.join();
	}

	threads.clear();
	core_num = 1;
}

int32 cores_count(){
	return core_num;
}

void cores_run( const std::function<void( int32 core )>& work ){
	if( core_num <= 1 ){
		work( 0 );
		return;
	}

	{
		std::lock_guard<std::mutex> lock( mutex );

		current_work = &work;
		stopped = 0;
		cores_on = cores_active = true;
		current_round++;
		work_added.notify_all();
	}

	core_work( work );

	{
		std::unique_lock<std::mutex> lock( mutex );

		core_stopped.wait( lock, [](){ return stopped == core_num; } );
		cores_on = cores_active = false;
	}

	if( cores_done_func != nullptr ){
		cores_done_func();
	}
}

void cores_set_groups( int32 count ){
	cores_of_groups.resize( count );
	for( int32 i = 0; i < count; i++ ){
		cores_of_groups[i] = static_cast<uint8>( i % core_num );
	}

	for( std::vector<uint64>& load : cores_load ){
		load.assign( count, 0 );
	}
}

std::vector<int32> cores_balance( int64 elapsed_ms, bool move ){
	// The load of the cores has to differ by this share of the time (in percent) before something is changed
	const uint64 MIN_DIFFERENCE = 5;
	std::vector<uint64> busy( core_num );
	std::vector<std::pair<uint64, int32>> groups;

	for( size_t group = 0; group < cores_of_groups.size(); group++ ){
		uint64 load = 0;

		for( std::vector<uint64>& core_load : cores_load ){
			load += core_load[group];
			core_load[group] = 0;
		}

		busy[cores_of_groups[group]] += load;
		if( load > 0 ){
			groups.emplace_back( load, static_cast<int32>( group ) );
		}
	}

	std::vector<int32> result;
	uint64 percent = std::max<int64>( elapsed_ms, 1 ) * 10000;

	for( uint64 ns : busy ){
		result.push_back( static_cast<int32>( ns / percent ) );
	}

	auto limits = std::minmax_element( busy.begin(), busy.end() );

	if( !move || *limits.second - *limits.first < MIN_DIFFERENCE * percent ){
		return result;
	}

	// The biggest groups first, each to the core that has the least to do so far
	std::sort( groups.begin(), groups.end(), []( const std::pair<uint64, int32>& a, const std::pair<uint64, int32>& b ){
		return a.first != b.first ? a.first > b.first : a.second < b.second;
	} );

	std::vector<uint64> planned( core_num );
	std::vector<uint8> plan = cores_of_groups;

	for( const std::pair<uint64, int32>& group : groups ){
		// If several cores have the same load, the group stays where it is
		size_t best = cores_of_groups[group.second];

		for( size_t core = 0; core < planned.size(); core++ ){
			if( planned[core] < planned[best] ){
				best = core;
			}
		}

		planned[best] += group.first;
		plan[group.second] = static_cast<uint8>( best );
	}

	// A single big map can not be divided
	if( *std::max_element( planned.begin(), planned.end() ) + MIN_DIFFERENCE * percent / 2 < *limits.second ){
		cores_of_groups = plan;
	}

	return result;
}

struct s_cores_metric cores_metric(){
	std::lock_guard<std::mutex> lock( mutex );
	struct s_cores_metric result = metric;

	metric = {};

	return result;
}

void CoreLock::acquire(){
	for( uint32 tries = 0; this->locked.exchange( true, std::memory_order_acquire ); ){
		while( this->locked.load( std::memory_order_relaxed ) ){
			// The other core holds it only for a moment, unless the system has taken the processor away from it
			if( ++tries > 1000 ){
				std::this_thread::yield();
			}
		}
	}
}
