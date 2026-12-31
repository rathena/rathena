// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "recvthread.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>

int32 packet_flood_limit = 200;

bool recv_filter_count( RecvFilterState& state, uint16 cmd, std::string& reason ){
	if( packet_flood_limit <= 0 ){
		return true;
	}

	std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();

	if( now - state.second >= std::chrono::seconds( 1 ) ){
		state.second = now;
		state.packets = 0;
		state.packets_by_id.clear();
	}

	state.packets++;
	state.packets_by_id[cmd]++;

	if( state.packets <= static_cast<uint32>( packet_flood_limit ) ){
		return true;
	}

	std::vector<std::pair<uint32, uint16>> most;

	for( const auto& entry : state.packets_by_id ){
		most.push_back( { entry.second, entry.first } );
	}

	std::sort( most.rbegin(), most.rend() );
	reason = "more than " + std::to_string( packet_flood_limit ) + " packets in a second";

	for( size_t i = 0; i < most.size() && i < 5; i++ ){
		char text[32];

		snprintf( text, sizeof( text ), "%s0x%04x x%u", i == 0 ? " (" : ", ", most[i].second, most[i].first );
		reason += text;
	}

	reason += ")";

	return false;
}

#ifdef SOCKET_EPOLL

#include <cerrno>
#include <cstring>

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

// Maximum number of connections that are handled per round
static constexpr int32 RECV_EVENTS = 256;

RecvThread::RecvThread( size_t max_connections, size_t max_waiting_ ) :
	max_waiting( max_waiting_ ), connections( new Connection[max_connections] ){
}

RecvThread::~RecvThread(){
	this->stop();
}

bool RecvThread::start(){
	this->epoll = epoll_create1( EPOLL_CLOEXEC );
	this->wake = eventfd( 0, EFD_NONBLOCK | EFD_CLOEXEC );
	this->stop_event = eventfd( 0, EFD_NONBLOCK | EFD_CLOEXEC );

	if( this->epoll >= 0 && this->wake >= 0 && this->stop_event >= 0 ){
		this->control( EPOLL_CTL_ADD, this->stop_event, EPOLLIN );
		this->stopping = false;
		this->thread = thread_start( "receive", [this](){ this->run(); } );
	}

	if( !this->thread.joinable() ){
		this->stop();
		return false;
	}

	this->metric.set_threads( 1 );

	return true;
}

void RecvThread::stop(){
	if( this->thread.joinable() ){
		this->stopping = true;
		eventfd_write( this->stop_event, 1 );
		this->thread.join();
	}

	for( int32* fd : { &this->epoll, &this->wake, &this->stop_event } ){
		if( *fd >= 0 ){
			close( *fd );
			*fd = -1;
		}
	}
}

void RecvThread::control( int32 operation, int32 fd, uint32 events ){
	struct epoll_event event = {};

	event.events = events;
	event.data.fd = fd;
	epoll_ctl( this->epoll, operation, fd, &event );
}

bool RecvThread::add( int32 fd ){
	Connection& connection = this->connections[fd];
	std::lock_guard<std::mutex> lock( connection.mutex );
	struct epoll_event event = {};

	event.events = EPOLLIN;
	event.data.fd = fd;

	if( epoll_ctl( this->epoll, EPOLL_CTL_ADD, fd, &event ) != 0 ){
		return false;
	}

	connection.active = true;

	return true;
}

void RecvThread::remove( int32 fd ){
	Connection& connection = this->connections[fd];
	// The thread holds this lock while it uses the socket
	std::lock_guard<std::mutex> lock( connection.mutex );

	if( !connection.active ){
		return;
	}

	this->control( EPOLL_CTL_DEL, fd, 0 );
	connection.active = false;
	connection.paused = false;
	connection.closed = false;
	// The number can still be in the ready list. If a new connection uses it, take just finds no data.
	connection.data = {};
	connection.packets.clear();
	connection.incomplete = {};
	connection.filter_state = {};
	connection.reason.clear();
}

std::vector<int32> RecvThread::ready(){
	std::vector<int32> list;
	eventfd_t value;

	eventfd_read( this->wake, &value );

	{
		std::lock_guard<std::mutex> lock( this->mutex );

		list.swap( this->ready_list );
	}

	// For all of them, even if the connection was removed. Otherwise a new connection with the same number would never be listed.
	for( int32 fd : list ){
		Connection& connection = this->connections[fd];
		std::lock_guard<std::mutex> lock( connection.mutex );

		connection.listed = false;
	}

	return list;
}

void RecvThread::report( int32 fd ){
	bool first;

	{
		std::lock_guard<std::mutex> lock( this->mutex );

		first = this->ready_list.empty();
		this->ready_list.push_back( fd );
	}

	if( first ){
		eventfd_write( this->wake, 1 );
	}
}

size_t RecvThread::take( int32 fd, uint8* buffer, size_t size, bool& closed, std::string& reason ){
	Connection& connection = this->connections[fd];
	std::lock_guard<std::mutex> lock( connection.mutex );

	closed = false;

	if( !connection.active ){
		return 0;
	}

	size_t len = 0;

	if( this->filter == nullptr ){
		len = std::min( size, connection.data.size() );
	}else{
		// Only complete packets
		while( !connection.packets.empty() && len + connection.packets.front() <= size ){
			len += connection.packets.front();
			connection.packets.pop_front();
		}
	}

	if( len > 0 ){
		memcpy( buffer, connection.data.data(), len );
		connection.data.erase( connection.data.begin(), connection.data.begin() + len );
	}

	if( connection.paused && connection.data.size() < this->max_waiting ){
		connection.paused = false;

		if( !connection.closed ){
			this->control( EPOLL_CTL_ADD, fd, EPOLLIN );
		}
	}

	if( !connection.data.empty() ){
		// The rest is taken in the next round
		if( !connection.listed ){
			connection.listed = true;
			this->report( fd );
		}
	}else{
		closed = connection.closed;
		reason = connection.reason;
	}

	return len;
}

void RecvThread::retry( int32 fd ){
	Connection& connection = this->connections[fd];
	std::lock_guard<std::mutex> lock( connection.mutex );

	if( connection.active && !connection.listed ){
		connection.listed = true;
		this->report( fd );
	}
}

/// Moves the packets that passed the filter to the data for the main thread
/// @return false if the connection has to be closed
bool RecvThread::check( Connection& connection ){
	size_t offset = 0;
	bool open = true;

	while( open && connection.incomplete.size() - offset >= 2 ){
		const uint8* data = connection.incomplete.data() + offset;
		size_t length = 0;
		e_recv_action action = this->filter( data, connection.incomplete.size() - offset, connection.filter_state, length, connection.reason );

		if( action == RECV_WAIT ){
			break;
		}

		if( action == RECV_CLOSE ){
			open = false;
			break;
		}

		if( action == RECV_PASS ){
			connection.data.insert( connection.data.end(), data, data + length );
			connection.packets.push_back( length );
		}

		offset += length;
	}

	connection.incomplete.erase( connection.incomplete.begin(), connection.incomplete.begin() + offset );

	return open;
}

void RecvThread::receive( int32 fd, std::vector<uint8>& buffer ){
	Connection& connection = this->connections[fd];
	std::lock_guard<std::mutex> lock( connection.mutex );

	// It was removed after epoll_wait returned
	if( !connection.active || connection.paused || connection.closed ){
		return;
	}

	ssize_t len = recv( fd, buffer.data(), std::min( buffer.size(), this->max_waiting - std::min( this->max_waiting - 1, connection.data.size() ) ), MSG_DONTWAIT );

	if( len < 0 && ( errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ) ){
		return;
	}

	size_t waiting = connection.data.size();

	if( len <= 0 ){
		connection.closed = true;
	}else if( this->filter == nullptr ){
		connection.data.insert( connection.data.end(), buffer.begin(), buffer.begin() + len );
	}else{
		connection.incomplete.insert( connection.incomplete.end(), buffer.begin(), buffer.begin() + len );
		connection.closed = !this->check( connection );
	}

	if( connection.closed ){
		// Without this epoll_wait would report it again and again
		this->control( EPOLL_CTL_DEL, fd, 0 );
	}else if( connection.data.size() >= this->max_waiting ){
		connection.paused = true;
		// A closed connection would be reported again and again, even without any event
		this->control( EPOLL_CTL_DEL, fd, 0 );
	}else if( connection.data.size() == waiting ){
		// There is nothing for the main thread yet
		return;
	}

	if( !connection.listed ){
		connection.listed = true;
		this->report( fd );
	}
}

void RecvThread::run(){
	std::vector<struct epoll_event> events( RECV_EVENTS );
	std::vector<uint8> buffer( this->max_waiting );

	while( !this->stopping ){
		int32 count = epoll_wait( this->epoll, events.data(), RECV_EVENTS, -1 );
		ThreadMetric::clock::time_point started = ThreadMetric::clock::now();

		for( int32 i = 0; i < count; i++ ){
			if( events[i].data.fd != this->stop_event ){
				this->receive( events[i].data.fd, buffer );
			}
		}

		if( count > 0 ){
			this->metric.add( started, started );
		}
	}
}

#endif /* SOCKET_EPOLL */
