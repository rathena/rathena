// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "sqlthreads.hpp"

#include <utility>

#include "showmsg.hpp"

// Time without a job after which the connection is checked, has to be shorter than the wait_timeout of the database
static constexpr std::chrono::minutes SQL_PING_INTERVAL( 5 );
// How often a job is repeated if the connection is lost again and again
static constexpr int32 SQL_CONNECTION_ATTEMPTS = 10;

// Finished jobs whose done function has to be called by the main thread
static std::mutex done_mutex;
static std::vector<SqlThreads::done_func> done_list;
// Only used by the main thread
static size_t done_count = 0;

SqlThreads::SqlThreads( const char* name_ ) : name( name_ ), metric( name_ ){
}

SqlThreads::~SqlThreads(){
	this->stop();
}

/// Called by the main loop.
static t_tick sqlthreads_results( t_tick next ){
	if( SqlThreads::call_done() ){
		// There can be packets that were waiting for it
		return 0;
	}

	if( SqlThreads::done_expected() > 0 && next > 1 ){
		// Do not sleep while the main thread waits for the result of a database thread
		return 1;
	}

	return next;
}

bool SqlThreads::start( size_t count, const s_sql_login& login ){
	thread_results_func = sqlthreads_results;

	for( size_t i = 0; i < count; i++ ){
		std::unique_ptr<Worker> worker = std::make_unique<Worker>();

		worker->handle = Sql_Malloc();

		if( SQL_ERROR == Sql_Connect( worker->handle, login.user.c_str(), login.password.c_str(), login.host.c_str(), login.port, login.database.c_str(), false ) ){
			ShowError( "SqlThreads: '%s' could not connect to the database.\n", this->name );
			Sql_Free( worker->handle );
			this->stop();
			return false;
		}

		if( !login.codepage.empty() && SQL_ERROR == Sql_SetEncoding( worker->handle, login.codepage.c_str() ) ){
			Sql_ShowDebug( worker->handle );
		}

		worker->thread = thread_start( this->name, [this, w = worker.get()](){ this->work( *w ); } );

		if( !worker->thread.joinable() ){
			Sql_Free( worker->handle );
			this->stop();
			return false;
		}

		this->workers.push_back( std::move( worker ) );
	}

	this->metric.set_threads( this->workers.size() );

	return true;
}

void SqlThreads::stop(){
	for( std::unique_ptr<Worker>& worker : this->workers ){
		{
			std::lock_guard<std::mutex> lock( worker->mutex );

			worker->stopping = true;
		}
		worker->work.notify_one();
	}

	for( std::unique_ptr<Worker>& worker : this->workers ){
		worker->thread.join();
		Sql_Free( worker->handle );
	}

	bool stopped = !this->workers.empty();

	this->workers.clear();
	this->metric.set_threads( 0 );

	if( stopped ){
		SqlThreads::call_done();
	}
}

void SqlThreads::add( uint32 key, Job job ){
	Worker& worker = *this->workers[key % this->workers.size()];

	if( job.done != nullptr || job.saved != nullptr ){
		done_count++;
	}

	job.added = ThreadMetric::clock::now();

	{
		std::lock_guard<std::mutex> lock( worker.mutex );

		worker.jobs.push_back( std::move( job ) );
		worker.jobs_added++;
	}
	worker.work.notify_one();
}

void SqlThreads::run( uint32 key, job_func job, done_func done ){
	Job entry = {};

	entry.job = std::move( job );
	entry.done = std::move( done );
	this->add( key, std::move( entry ) );
}

void SqlThreads::save( uint32 key, save_func job, saved_func done ){
	Job entry = {};

	entry.save = std::move( job );
	entry.saved = std::move( done );
	this->add( key, std::move( entry ) );
}

void SqlThreads::save_after_all( uint32 key, save_func job, saved_func done ){
	Job entry = {};

	entry.save = std::move( job );
	entry.saved = std::move( done );

	for( std::unique_ptr<Worker>& worker : this->workers ){
		std::lock_guard<std::mutex> lock( worker->mutex );

		entry.after.push_back( worker->jobs_added );
	}

	this->add( key, std::move( entry ) );

	// The other threads wait for the job before they continue
	size_t target = key % this->workers.size();

	for( size_t i = 0; i < this->workers.size(); i++ ){
		if( i != target ){
			Job barrier = {};

			barrier.after.resize( this->workers.size(), 0 );
			barrier.after[target] = this->workers[target]->jobs_added;
			this->add( static_cast<uint32>( i ), std::move( barrier ) );
		}
	}
}

void SqlThreads::query( uint32 key, std::string query ){
	this->run( key, [query = std::move( query )]( Sql* handle ){
		if( SQL_ERROR == Sql_QueryStr( handle, query.c_str() ) ){
			Sql_ShowDebug( handle );
		}

		Sql_FreeResult( handle );
	} );
}

bool SqlThreads::busy(){
	for( std::unique_ptr<Worker>& worker : this->workers ){
		std::lock_guard<std::mutex> lock( worker->mutex );

		if( worker->jobs_finished < worker->jobs_added ){
			return true;
		}
	}

	return false;
}

void SqlThreads::wait_worker( Worker& worker ){
	std::unique_lock<std::mutex> lock( worker.mutex );
	uint64 target = worker.jobs_added;

	worker.finished.wait( lock, [&worker, target](){ return worker.jobs_finished >= target; } );
}

void SqlThreads::wait(){
	for( std::unique_ptr<Worker>& worker : this->workers ){
		this->wait_worker( *worker );
	}
}

void SqlThreads::wait( uint32 key ){
	if( !this->workers.empty() ){
		this->wait_worker( *this->workers[key % this->workers.size()] );
	}
}

bool SqlThreads::call_done(){
	if( done_count == 0 ){
		return false;
	}

	std::vector<done_func> list;

	{
		std::lock_guard<std::mutex> lock( done_mutex );

		list.swap( done_list );
	}

	for( done_func& done : list ){
		done_count--;
		done();
	}

	return !list.empty();
}

size_t SqlThreads::done_expected(){
	return done_count;
}

void SqlThreads::run_job( Worker& worker, Job& job ){
	// It was only there to wait for another thread
	if( job.job == nullptr ){
		return;
	}

	ThreadMetric::clock::time_point started = ThreadMetric::clock::now();

	job.job( worker.handle );
	this->metric.add( job.added, started );
	// Everything that belongs to the job is released before it counts as finished
	job.job = nullptr;

	if( job.done != nullptr ){
		std::lock_guard<std::mutex> done_lock( done_mutex );

		done_list.push_back( std::move( job.done ) );
	}
}

/// Waits until the other threads have finished their jobs. Two threads can not wait for each other, because each only waits for
/// jobs that were added earlier.
void SqlThreads::wait_for_others( const Worker& worker, const std::vector<uint64>& after ){
	for( size_t i = 0; i < after.size(); i++ ){
		Worker& other = *this->workers[i];

		if( &other == &worker ){
			continue;
		}

		std::unique_lock<std::mutex> lock( other.mutex );

		other.finished.wait( lock, [&other, target = after[i]](){ return other.jobs_finished >= target; } );
	}
}

/// Runs some of the jobs in one transaction
/// @return false if a job failed, then nothing was changed
bool SqlThreads::run_transaction( Sql* handle, std::vector<Job>& jobs, size_t first, size_t count ){
	uint64 connection = Sql_ConnectionId( handle );

	// Without the locks for gaps of the default level the threads do not get in the way of each other
	if( SQL_ERROR == Sql_QueryStr( handle, "SET TRANSACTION ISOLATION LEVEL READ COMMITTED" ) || SQL_ERROR == Sql_QueryStr( handle, "START TRANSACTION" ) ){
		Sql_ShowDebug( handle );
		return false;
	}

	for( size_t i = first; i < first + count; i++ ){
		if( !jobs[i].save( handle ) ){
			Sql_QueryStr( handle, "ROLLBACK" );
			return false;
		}
	}

	if( SQL_ERROR == Sql_QueryStr( handle, "COMMIT" ) ){
		Sql_ShowDebug( handle );
		return false;
	}

	// The connection was lost and opened again, so the first part of the transaction is lost
	return Sql_ConnectionId( handle ) == connection;
}

void SqlThreads::run_saves( Worker& worker, std::vector<Job>& jobs ){
	ThreadMetric::clock::time_point started = ThreadMetric::clock::now();
	std::vector<bool> success( jobs.size(), false );

	if( this->transaction_jobs == 0 ){
		for( size_t i = 0; i < jobs.size(); i++ ){
			success[i] = jobs[i].save( worker.handle );
		}
	}else if( this->run_transaction( worker.handle, jobs, 0, jobs.size() ) ){
		success.assign( jobs.size(), true );
	}else{
		// One job must not prevent the others from being saved. This also repeats a job that was in conflict with another thread.
		for( size_t i = 0; i < jobs.size(); i++ ){
			for( int32 attempt = 0; attempt < SQL_CONNECTION_ATTEMPTS; attempt++ ){
				uint64 connection = Sql_ConnectionId( worker.handle );

				success[i] = this->run_transaction( worker.handle, jobs, i, 1 );

				if( success[i] ){
					break;
				}

				// Opens the connection again if it was lost
				Sql_Ping( worker.handle );

				if( Sql_ConnectionId( worker.handle ) == connection ){
					// The job itself failed
					break;
				}
			}
		}
	}

	for( Job& job : jobs ){
		this->metric.add( job.added, started );
		// Everything that belongs to the job is released before it counts as finished
		job.save = nullptr;
		// The time of the database is only counted once
		started = ThreadMetric::clock::now();
	}

	std::lock_guard<std::mutex> done_lock( done_mutex );

	for( size_t i = 0; i < jobs.size(); i++ ){
		if( jobs[i].saved != nullptr ){
			done_list.push_back( [saved = std::move( jobs[i].saved ), result = static_cast<bool>( success[i] )](){
				saved( result );
			} );
		}
	}
}

void SqlThreads::work( Worker& worker ){
	std::unique_lock<std::mutex> lock( worker.mutex );

	while( true ){
		if( worker.jobs.empty() ){
			if( worker.stopping ){
				break;
			}

			if( !worker.work.wait_for( lock, SQL_PING_INTERVAL, [&worker](){ return worker.stopping || !worker.jobs.empty(); } ) ){
				lock.unlock();
				Sql_Ping( worker.handle );
				lock.lock();
			}

			continue;
		}

		std::vector<Job> jobs;

		// Only jobs that are already waiting are combined, so no job waits for later ones
		do{
			jobs.push_back( std::move( worker.jobs.front() ) );
			worker.jobs.pop_front();
		}while( jobs.back().save != nullptr && jobs.size() < this->transaction_jobs && !worker.jobs.empty() && worker.jobs.front().save != nullptr && worker.jobs.front().after.empty() );

		lock.unlock();

		// Outside of a transaction, the others could need a row that it has locked
		this->wait_for_others( worker, jobs.front().after );

		if( jobs.front().save != nullptr ){
			this->run_saves( worker, jobs );
		}else{
			this->run_job( worker, jobs.front() );
		}

		lock.lock();
		worker.jobs_finished += jobs.size();
		worker.finished.notify_all();
	}

	lock.unlock();
	Sql_ThreadEnd();
}
