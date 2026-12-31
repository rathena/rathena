// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef SQLTHREADS_HPP
#define SQLTHREADS_HPP

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "cbasetypes.hpp"
#include "sql.hpp"
#include "threads.hpp"

/// Everything that is needed to connect to a database
struct s_sql_login{
	std::string host;
	uint16 port;
	std::string user;
	std::string password;
	std::string database;
	std::string codepage;
};

/**
 * Runs database queries in own threads, so the main thread does not have to wait for the database.
 *
 * Each thread has its own connection. Jobs with the same key always run in the same thread and in the order they were added,
 * so a job sees everything that earlier jobs with its key have written.
 *
 * All functions are only called by the main thread.
 */
class SqlThreads{
public:
	/// Runs in a thread. It only uses the connection that it gets and data that was copied into the job.
	using job_func = std::function<void( Sql* handle )>;
	/// Runs in the main thread after the job.
	using done_func = std::function<void()>;
	/// Like job_func, but returns whether everything was successful
	using save_func = std::function<bool( Sql* handle )>;
	/// Runs in the main thread after the job. Without success nothing of the job was changed, if transactions are used.
	using saved_func = std::function<void( bool success )>;

	/// @param name_: Name of the threads, up to 15 characters. Has to be a string literal.
	explicit SqlThreads( const char* name_ );
	/// Finishes all jobs
	~SqlThreads();
	SqlThreads( const SqlThreads& ) = delete;
	SqlThreads& operator=( const SqlThreads& ) = delete;

	/// Has to be called before the start. Jobs that were added with save are combined to transactions, because the database has to
	/// wait for the disk only once for each of them. This only works if all tables that the jobs use support transactions.
	/// @param max_jobs: Maximum number of jobs in a transaction, 0 = no transactions
	void set_transactions( size_t max_jobs ){ this->transaction_jobs = max_jobs; }
	/// Returns whether jobs that were added with save run in transactions
	bool transactions() const{ return this->transaction_jobs > 0; }
	/// Connects to the database and starts the threads.
	/// @return false if a connection failed, then no thread is running
	bool start( size_t count, const s_sql_login& login );
	/// Finishes all jobs, calls their done functions and stops the threads
	void stop();
	bool running() const{ return !this->workers.empty(); }
	/// Returns whether there are jobs that are not finished yet
	bool busy();

	/// Adds a job
	void run( uint32 key, job_func job, done_func done = nullptr );
	/// Adds a query without a result. Errors are shown in the console.
	void query( uint32 key, std::string query );
	/// Adds a job that can share a transaction with other jobs. If one of them fails, all of them are rolled back and each runs again
	/// alone, so a job has to be able to run twice. It can not start or end a transaction.
	void save( uint32 key, save_func job, saved_func done );
	/// Like save, but the job starts after everything that was added before to any of the threads is finished, and everything that is
	/// added later starts after this job.
	/// It is needed for data that belongs to several keys.
	void save_after_all( uint32 key, save_func job, saved_func done );
	/// Waits until all jobs that were added so far are finished. Their done functions are not called by this.
	void wait();
	/// Waits until all jobs with this key that were added so far are finished.
	void wait( uint32 key );

	/// Calls the done functions of finished jobs of all SqlThreads
	/// @return true if there was at least one
	static bool call_done();
	/// Number of done functions that are still expected
	static size_t done_expected();

private:
	struct Job{
		job_func job;
		done_func done;
		// Only for jobs that were added with save
		save_func save;
		saved_func saved;
		// Number of jobs that have to be finished in each of the threads before, only used by save_after_all
		std::vector<uint64> after;
		ThreadMetric::clock::time_point added;
	};
	struct Worker{
		std::mutex mutex;
		std::condition_variable work;
		std::condition_variable finished;
		std::deque<Job> jobs;
		uint64 jobs_added = 0;
		uint64 jobs_finished = 0;
		bool stopping = false;
		Sql* handle = nullptr;
		std::thread thread;
	};

	void work( Worker& worker );
	void add( uint32 key, Job job );
	void run_job( Worker& worker, Job& job );
	void wait_for_others( const Worker& worker, const std::vector<uint64>& after );
	void run_saves( Worker& worker, std::vector<Job>& jobs );
	bool run_transaction( Sql* handle, std::vector<Job>& jobs, size_t first, size_t count );
	void wait_worker( Worker& worker );

	const char* const name;
	ThreadMetric metric;
	size_t transaction_jobs = 0;
	std::vector<std::unique_ptr<Worker>> workers;
};

#endif /* SQLTHREADS_HPP */
