// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "sendthreads.hpp"

#include "threads.hpp"

// Time until a connection that could not take more data is tried again
static constexpr std::chrono::milliseconds SEND_RETRY( 5 );
// Buffers that grew above this size are released after they were sent
static constexpr size_t SEND_KEEP_BUFFER = 64 * 1024;

SendThreads::SendThreads( send_func func_, size_t max_connections, size_t max_waiting_ ) :
	func( func_ ), max_waiting( max_waiting_ ), connections( new Connection[max_connections] ){
}

SendThreads::~SendThreads(){
	this->stop();
}

size_t SendThreads::start( size_t count ){
	this->stopping = false;

	while( this->threads.size() < count ){
		std::thread thread = thread_start( "send", [this](){ this->run(); } );

		if( !thread.joinable() ){
			break;
		}

		this->threads.push_back( std::move( thread ) );
	}

	this->metric.set_threads( this->threads.size() );

	return this->threads.size();
}

void SendThreads::stop(){
	{
		std::lock_guard<std::mutex> lock( this->mutex );

		this->stopping = true;
	}
	this->work.notify_all();

	for( std::thread& thread : this->threads ){
		thread.join();
	}

	this->threads.clear();
	this->ready.clear();
	this->later.clear();
}

void SendThreads::queue( int32 fd ){
	bool wake;

	{
		std::lock_guard<std::mutex> lock( this->mutex );

		this->ready.emplace_back( clock::now(), fd );
		wake = this->sleeping > 0;
	}

	if( wake ){
		this->work.notify_one();
	}
}

void SendThreads::retry( int32 fd ){
	std::lock_guard<std::mutex> lock( this->mutex );

	this->later.emplace_back( clock::now() + SEND_RETRY, fd );
}

bool SendThreads::send( int32 fd, const uint8* data, size_t len ){
	Connection& connection = this->connections[fd];

	{
		std::lock_guard<std::mutex> lock( connection.mutex );

		if( connection.broken || connection.data.size() + len > this->max_waiting ){
			return false;
		}

		connection.data.insert( connection.data.end(), data, data + len );

		if( connection.queued ){
			// The thread that is responsible for the connection will send it
			return true;
		}

		connection.queued = true;
	}

	this->queue( fd );

	return true;
}

size_t SendThreads::waiting( int32 fd ){
	Connection& connection = this->connections[fd];
	std::lock_guard<std::mutex> lock( connection.mutex );

	return connection.data.size();
}

void SendThreads::close( int32 fd ){
	Connection& connection = this->connections[fd];
	std::unique_lock<std::mutex> lock( connection.mutex );

	// From now on the thread does not continue with this connection
	bool send_rest = !connection.broken;

	connection.broken = true;
	connection.idle.wait( lock, [&connection](){ return !connection.busy; } );

	if( send_rest ){
		bool broken = false;

		if( this->send_current( fd, connection, broken ) && !broken ){
			connection.current.swap( connection.data );
			this->send_current( fd, connection, broken );
		}
	}

	// The number can be used by a new connection. It can still be in one of the queues, process ignores it if there is nothing to do.
	connection.data = {};
	connection.current = {};
	connection.offset = 0;
	connection.queued = false;
	connection.broken = false;
}

bool SendThreads::send_current( int32 fd, Connection& connection, bool& broken ){
	while( connection.offset < connection.current.size() ){
		int32 sent = this->func( fd, connection.current.data() + connection.offset, connection.current.size() - connection.offset );

		if( sent < 0 ){
			broken = true;
			break;
		}

		if( sent == 0 ){
			return false;
		}

		connection.offset += sent;
	}

	connection.current.clear();
	connection.offset = 0;

	if( connection.current.capacity() > SEND_KEEP_BUFFER ){
		connection.current = {};
	}

	return true;
}

void SendThreads::process( int32 fd ){
	Connection& connection = this->connections[fd];
	std::unique_lock<std::mutex> lock( connection.mutex );

	if( connection.busy || !connection.queued ){
		// The entry of a connection that was closed in the meantime
		return;
	}

	connection.busy = true;

	bool blocked = false;

	while( !connection.broken && !blocked && ( !connection.current.empty() || !connection.data.empty() ) ){
		if( connection.current.empty() ){
			connection.current.swap( connection.data );
		}

		bool broken = false;

		// Only this thread uses current while the connection is busy
		lock.unlock();
		blocked = !this->send_current( fd, connection, broken );
		lock.lock();

		if( broken ){
			connection.broken = true;
			connection.data.clear();
		}
	}

	connection.busy = false;

	// Stays in a queue as long as there is something to send
	connection.queued = blocked && !connection.broken;

	bool again = connection.queued;

	// While the lock is held, close can not finish and release the connection
	connection.idle.notify_all();
	lock.unlock();

	if( again ){
		this->retry( fd );
	}
}

void SendThreads::run(){
	std::unique_lock<std::mutex> lock( this->mutex );

	while( !this->stopping ){
		std::pair<clock::time_point, int32> next;

		if( !this->later.empty() && this->later.front().first <= clock::now() ){
			next = this->later.front();
			this->later.pop_front();
		}else if( !this->ready.empty() ){
			next = this->ready.front();
			this->ready.pop_front();
		}else{
			this->sleeping++;

			if( this->later.empty() ){
				this->work.wait( lock );
			}else{
				this->work.wait_until( lock, this->later.front().first );
			}

			this->sleeping--;
			continue;
		}

		// There is more work than this thread can do at once
		bool wake = this->sleeping > 0 && !this->ready.empty();

		lock.unlock();

		if( wake ){
			this->work.notify_one();
		}

		clock::time_point started = clock::now();

		this->process( next.second );
		this->metric.add( next.first, started );
		lock.lock();
	}
}
