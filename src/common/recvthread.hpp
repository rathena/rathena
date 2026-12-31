// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef RECVTHREAD_HPP
#define RECVTHREAD_HPP

#ifdef SOCKET_EPOLL

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "cbasetypes.hpp"
#include "threads.hpp"

/**
 * Receives the data of connections in an own thread, so the main thread only copies it.
 *
 * Each connection has a buffer. When it is full, the thread stops reading from the connection until the main thread took data.
 *
 * All public functions are only called by the main thread.
 */
class RecvThread{
public:
	/// @param max_waiting_: Maximum number of bytes that wait for the main thread per connection
	RecvThread( size_t max_connections, size_t max_waiting_ );
	~RecvThread();
	RecvThread( const RecvThread& ) = delete;
	RecvThread& operator=( const RecvThread& ) = delete;

	bool start();
	void stop();

	/// Becomes readable when there is something to take
	int32 wake_fd() const{ return this->wake; }

	/// The thread reads from the connection from now on
	bool add( int32 fd );
	/// Has to be called before a socket is closed. The thread does not use it afterwards.
	void remove( int32 fd );

	/// Connections with new data or that were closed by the other side
	std::vector<int32> ready();
	/// Copies data to the buffer
	/// @param closed: Is set if the connection was closed by the other side and all of its data was taken
	/// @return number of copied bytes
	size_t take( int32 fd, uint8* buffer, size_t size, bool& closed );
	/// Lists the connection again for the next round
	void retry( int32 fd );

private:
	struct Connection{
		std::mutex mutex;
		std::vector<uint8> data;
		bool active = false;
		bool paused = false;	// the buffer is full
		bool closed = false;	// by the other side
		bool listed = false;	// is in the list of ready connections
	};

	void run();
	void receive( int32 fd, std::vector<uint8>& buffer );
	void report( int32 fd );
	void control( int32 operation, int32 fd, uint32 events );

	const size_t max_waiting;
	std::unique_ptr<Connection[]> connections;
	std::thread thread;
	ThreadMetric metric{ "receive" };
	std::atomic<bool> stopping{ false };
	int32 epoll = -1;
	int32 wake = -1;		// wakes the main thread
	int32 stop_event = -1;	// wakes the thread

	std::mutex mutex;	// protects ready_list
	std::vector<int32> ready_list;
};

#endif /* SOCKET_EPOLL */

#endif /* RECVTHREAD_HPP */
