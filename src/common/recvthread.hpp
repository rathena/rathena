// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef RECVTHREAD_HPP
#define RECVTHREAD_HPP

#include <chrono>
#include <string>
#include <unordered_map>

#include "cbasetypes.hpp"

/// Size of the receive buffer of a client, a longer packet can not be handled
#define RECV_MAX_PACKET (2*1024)

/// What the filter has to remember about a connection
struct RecvFilterState{
	bool logged_in = false;
	uint32 key = 0;	// for the next packet ID, if packets are obfuscated

	// Packets since the start of the current second
	std::chrono::steady_clock::time_point second;
	uint32 packets = 0;
	std::unordered_map<uint16, uint32> packets_by_id;
};

enum e_recv_action : uint8{
	RECV_WAIT = 0,	// The packet is not complete yet
	RECV_PASS,		// The main thread gets the packet
	RECV_DROP,		// The packet is thrown away
	RECV_CLOSE		// The connection is closed
};

/// Maximum number of packets per second that a client can send, 0 = no limit
extern int32 packet_flood_limit;

/// Counts a packet of the client
/// @param reason: Receives the most frequent packets if there were too many
/// @return false if the client sent too many packets
bool recv_filter_count( RecvFilterState& state, uint16 cmd, std::string& reason );

/// Checks the first packet of the data. It is called by the receive thread, so it can only use its arguments and data that never changes.
/// @param length: Receives the length of the packet for RECV_PASS and RECV_DROP
/// @param reason: Receives the reason for RECV_CLOSE
using recv_filter_func = e_recv_action (*)( const uint8* data, size_t size, RecvFilterState& state, size_t& length, std::string& reason );

#ifdef SOCKET_EPOLL

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "threads.hpp"

/**
 * Receives the data of connections in an own thread, so the main thread only copies it.
 *
 * With a filter the main thread only gets complete packets that passed it.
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
	/// Has to be set before the first connection is added
	void set_filter( recv_filter_func filter_ ){ this->filter = filter_; }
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
	/// @param closed: Is set if the connection was closed and all of its data was taken
	/// @param reason: Receives the reason if the filter closed it
	/// @return number of copied bytes
	size_t take( int32 fd, uint8* buffer, size_t size, bool& closed, std::string& reason );
	/// Lists the connection again for the next round
	void retry( int32 fd );

private:
	struct Connection{
		std::mutex mutex;
		std::vector<uint8> data;		// waits for the main thread
		std::deque<size_t> packets;		// lengths of the packets in it, only with a filter
		std::vector<uint8> incomplete;	// was not checked by the filter yet
		RecvFilterState filter_state;
		std::string reason;				// why the filter closed the connection
		bool active = false;
		bool paused = false;	// the buffer is full
		bool closed = false;	// by the other side or by the filter
		bool listed = false;	// is in the list of ready connections
	};

	void run();
	void receive( int32 fd, std::vector<uint8>& buffer );
	bool check( Connection& connection );
	void report( int32 fd );
	void control( int32 operation, int32 fd, uint32 events );

	const size_t max_waiting;
	recv_filter_func filter = nullptr;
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
