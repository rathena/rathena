// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "threads.hpp"

#include <algorithm>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <pthread.h>
#endif

#include "showmsg.hpp"

t_tick (*thread_results_func)( t_tick next ) = nullptr;

std::thread thread_start( const char* name, std::function<void()> func ){
	std::thread thread;

#ifndef _WIN32
	// A new thread inherits the blocked signals. Crash signals are never blocked, they belong to the thread that caused them.
	sigset_t blocked, previous;

	sigfillset( &blocked );
	sigdelset( &blocked, SIGSEGV );
	sigdelset( &blocked, SIGBUS );
	sigdelset( &blocked, SIGFPE );
	sigdelset( &blocked, SIGILL );
	sigdelset( &blocked, SIGABRT );
	sigdelset( &blocked, SIGTRAP );
	pthread_sigmask( SIG_SETMASK, &blocked, &previous );
#endif

	try{
		thread = std::thread( std::move( func ) );
	}catch( const std::system_error& error ){
		ShowError( "Failed to start the thread '%s': %s\n", name, error.what() );
	}

#ifndef _WIN32
	pthread_sigmask( SIG_SETMASK, &previous, nullptr );
#endif

#ifdef __linux__
	if( thread.joinable() ){
		pthread_setname_np( thread.native_handle(), name );
	}
#endif

	return thread;
}

// Only used by the main thread
static std::vector<ThreadMetric*> thread_metrics;

ThreadMetric::ThreadMetric( const char* name_ ) : name( name_ ){
	thread_metrics.push_back( this );
}

ThreadMetric::~ThreadMetric(){
	thread_metrics.erase( std::remove( thread_metrics.begin(), thread_metrics.end(), this ), thread_metrics.end() );
}

static void metric_max( std::atomic<uint64>& value, uint64 candidate ){
	uint64 current = value.load( std::memory_order_relaxed );

	while( candidate > current && !value.compare_exchange_weak( current, candidate, std::memory_order_relaxed ) );
}

void ThreadMetric::add( clock::time_point queued, clock::time_point started ){
	uint64 wait = std::chrono::duration_cast<std::chrono::microseconds>( started - queued ).count();
	uint64 busy = std::chrono::duration_cast<std::chrono::microseconds>( clock::now() - started ).count();

	this->jobs.fetch_add( 1, std::memory_order_relaxed );
	this->busy_us.fetch_add( busy, std::memory_order_relaxed );
	metric_max( this->longest_wait_us, wait );
	metric_max( this->longest_job_us, busy );
}

void ThreadMetric::show_all( t_tick elapsed ){
	for( ThreadMetric* metric : thread_metrics ){
		size_t threads = metric->threads;
		uint64 jobs = metric->jobs.exchange( 0 );
		uint64 busy = metric->busy_us.exchange( 0 );
		uint64 wait = metric->longest_wait_us.exchange( 0 );
		uint64 job = metric->longest_job_us.exchange( 0 );

		if( threads == 0 || elapsed <= 0 ){
			continue;
		}

		// 100 % = all threads of the group worked all the time
		ShowInfo( "[THREADMETRIC] %s: threads=%" PRIuPTR " busy=%.1f%% jobs=%" PRIu64 " longest_job_ms=%.1f longest_wait_ms=%.1f\n",
			metric->name, threads, busy / 10. / elapsed / threads, jobs, job / 1000., wait / 1000. );
	}
}
