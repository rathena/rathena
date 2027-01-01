// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef SENDTHREADS_HPP
#define SENDTHREADS_HPP

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "cbasetypes.hpp"
#include "threads.hpp"

/**
 * Sends the data of the connections in own threads, the main thread only hands over a copy.
 *
 * A connection is only sent by one thread at a time, so its data always keeps the order.
 * The functions are only called by the main thread.
 */
class SendThreads{
public:
	/// Sends data without waiting.
	/// @return Number of sent bytes, 0 if the connection can not take more data now or -1 if it is broken
	using send_func = int32 (*)( int32 fd, const uint8* data, size_t len );

	SendThreads( send_func func_, size_t max_connections, size_t max_waiting_ );
	~SendThreads();

	/// Starts the threads.
	/// @return Number of threads that are running
	size_t start( size_t count );
	/// Stops the threads. All connections have to be closed before.
	void stop();
	bool running() const{ return !this->threads.empty(); }

	/// Hands over data.
	/// @return false if the connection is broken or if more than max_waiting bytes would wait for it
	bool send( int32 fd, const uint8* data, size_t len );
	/// Number of bytes that wait for a connection
	size_t waiting( int32 fd );
	/// Has to be called before a socket is closed. Waits until no thread uses it anymore and tries to send the rest once.
	void close( int32 fd );

private:
	struct Connection{
		std::mutex mutex;
		std::condition_variable idle;
		std::vector<uint8> data;	// waits to be sent
		std::vector<uint8> current;	// is sent by a thread at the moment
		size_t offset = 0;			// sent bytes of current
		bool queued = false;		// is in one of the queues or used by a thread
		bool busy = false;			// is used by a thread
		bool broken = false;		// can not be used anymore until it is closed
	};
	using clock = ThreadMetric::clock;

	void run();
	void queue( int32 fd );
	void retry( int32 fd );
	void process( int32 fd );
	/// @return false if there is data left that could not be sent
	bool send_current( int32 fd, Connection& connection, bool& broken );

	const send_func func;
	const size_t max_waiting;
	std::unique_ptr<Connection[]> connections;
	std::vector<std::thread> threads;
	ThreadMetric metric{ "send" };

	std::mutex mutex;	// protects everything below
	std::condition_variable work;
	std::deque<std::pair<clock::time_point, int32>> ready;	// connections with new data and the time they were added
	std::deque<std::pair<clock::time_point, int32>> later;	// connections that could not take more data, the oldest first
	size_t sleeping = 0;
	bool stopping = false;
};

#endif /* SENDTHREADS_HPP */
