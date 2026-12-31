// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "sqlthreads.hpp"

#include <utility>

#include "showmsg.hpp"

// Time without a job after which the connection is checked, has to be shorter than the wait_timeout of the database
static constexpr std::chrono::minutes SQL_PING_INTERVAL( 5 );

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

bool SqlThreads::start( size_t count, const s_sql_login& login ){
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

void SqlThreads::run( uint32 key, job_func job, done_func done ){
	Worker& worker = *this->workers[key % this->workers.size()];

	if( done != nullptr ){
		done_count++;
	}

	{
		std::lock_guard<std::mutex> lock( worker.mutex );

		worker.jobs.push_back( { std::move( job ), std::move( done ), ThreadMetric::clock::now() } );
		worker.jobs_added++;
	}
	worker.work.notify_one();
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

void SqlThreads::call_done(){
	if( done_count == 0 ){
		return;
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
}

size_t SqlThreads::done_expected(){
	return done_count;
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

		Job job = std::move( worker.jobs.front() );

		worker.jobs.pop_front();
		lock.unlock();

		ThreadMetric::clock::time_point started = ThreadMetric::clock::now();

		job.job( worker.handle );
		this->metric.add( job.added, started );
		// Everything that belongs to the job is released before it counts as finished
		job.job = nullptr;

		if( job.done != nullptr ){
			std::lock_guard<std::mutex> done_lock( done_mutex );

			done_list.push_back( std::move( job.done ) );
		}

		lock.lock();
		worker.jobs_finished++;
		worker.finished.notify_all();
	}

	lock.unlock();
	Sql_ThreadEnd();
}
