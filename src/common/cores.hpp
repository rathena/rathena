// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef CORES_HPP
#define CORES_HPP

#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <utility>
#include <vector>

#include "cbasetypes.hpp"

/**
 * Lets several threads ("cores") run game logic at the same time.
 *
 * The main loop still does one thing after the other, but for some of them it calls cores_run: then every core works on its own
 * share (the map-server gives each map to one core) and the main loop goes on when all of them are finished.
 *
 * Rules for the code that runs in cores_run:
 * - It can change everything that belongs to its own core, without any lock.
 * - Before it touches anything else it calls cores_alone. This waits until all other cores stand still between two callbacks.
 *   From then on the core is alone until its own callback is over, so the rest of the callback works as if there was only one
 *   thread. Functions that are shared by everything (databases, queries, connections between the servers) do this themselves.
 * - Data that is only changed by a core that is alone can be read at any time.
 * - Small things that are shared and change all the time are protected by a CoreLock instead. cores_alone must not be called
 *   while a CoreLock is held.
 *
 * The work is divided into groups (the maps). A group always belongs to one core, cores_balance gives it to another one.
 *
 * With a single core cores_run just calls the function and everything else does nothing.
 */

/// Maximum number of cores
const int32 MAX_CORES = 16;

/// Data that exists once for each core, like the buffers that a function keeps for its next call
#define CORE_LOCAL thread_local

/// Other cores could be running at this moment. Only changed while all of them stand still.
extern bool cores_on;
/// cores_run is active, so pointers to objects that are deleted now could still be used by another core.
extern bool cores_active;
/// Number of the core, 0 = main thread, -1 = helper thread
extern thread_local int32 core_id;

/// Starts the cores. Has to be called by the main thread.
/// @param count: Number of cores, including the main thread
/// @return Number of cores that are running
int32 cores_init( int32 count );
/// Stops the cores
void cores_final();
/// Returns the number of cores, including the main thread
int32 cores_count();

/// Runs the function once on each core and waits until all of them are finished.
/// @param work: Gets the number of the core
void cores_run( const std::function<void( int32 core )>& work );
/// Called by the main thread at the end of cores_run, when all cores are finished
extern void (*cores_done_func)();

/// Sets the number of groups and gives them to the cores in turn. Has to be called by the main thread.
void cores_set_groups( int32 count );
extern std::vector<uint8> cores_of_groups;
/// Returns the core of a group
inline int32 cores_of_group( int32 group ){
	return static_cast<size_t>( group ) < cores_of_groups.size() ? cores_of_groups[group] : 0;
}

/// Time in nanoseconds that each group needed on each core, only written by this core
extern std::array<std::vector<uint64>, MAX_CORES> cores_load;
/// Measures the load since the last call and divides the groups again, if one core has much more to do than the others.
/// Has to be called by the main thread.
/// @param elapsed_ms: Time since the last call
/// @param move: false = only measure
/// @return Share of the time that each core was busy, in percent
std::vector<int32> cores_balance( int64 elapsed_ms, bool move );

/// Waits until all other cores stand still
void cores_wait_alone();

/// Has to be called before the code of a core touches something that could be used by another core.
/// The core is alone until its current callback is over.
inline void cores_alone(){
	if( core_id >= 0 && cores_active && cores_on ){
		cores_wait_alone();
	}
}

/// Has to be called by the cores between two callbacks. Lets the other cores continue or stands still for one of them.
void cores_point();

/// How often a core had to be alone and how long it waited for it
struct s_cores_metric{
	uint32 times;
	uint32 wait_us;
};

/// Returns the metric and starts from zero again
struct s_cores_metric cores_metric();

/**
 * Lock for a few instructions. It costs only a comparison as long as no other core is running.
 */
class CoreLock{
public:
	CoreLock() = default;
	CoreLock( const CoreLock& ) = delete;
	CoreLock& operator=( const CoreLock& ) = delete;

	void lock(){
		if( cores_on ){
			this->acquire();
		}
	}

	void unlock(){
		if( cores_on ){
			this->locked.store( false, std::memory_order_release );
		}
	}

private:
	void acquire();

	std::atomic<bool> locked{ false };
};

/**
 * Collects work for the cores and runs it.
 */
template <typename T> class CoreWork{
public:
	/// Adds work. Has to be called by the main thread.
	void add( int32 group, T work ){
		this->shares[cores_of_group( group )].emplace_back( group, work );
		this->count++;
	}

	size_t size() const{
		return this->count;
	}

	void clear(){
		for( auto& share : this->shares ){
			share.clear();
		}
		this->count = 0;
	}

	/// Each core calls the function for its share. The work of each group is done in the order it was added.
	template <typename F> void run( F func ){
		if( this->count == 0 ){
			return;
		}

		cores_run( [this, &func]( int32 core ){
			std::vector<uint64>& load = cores_load[core];
			auto before = std::chrono::steady_clock::now();

			for( const std::pair<int32, T>& work : this->shares[core] ){
				func( work.second );
				cores_point();

				auto after = std::chrono::steady_clock::now();

				if( static_cast<size_t>( work.first ) < load.size() ){
					load[work.first] += std::chrono::duration_cast<std::chrono::nanoseconds>( after - before ).count();
				}
				before = after;
			}
		} );
	}

private:
	std::array<std::vector<std::pair<int32, T>>, MAX_CORES> shares;
	size_t count = 0;
};

#endif /* CORES_HPP */
