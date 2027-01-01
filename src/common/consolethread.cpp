// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "consolethread.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "cbasetypes.hpp"
#include "showmsg.hpp"
#include "threads.hpp"

bool console_thread_enabled = true;

// If more messages wait, the console is stopped or much too slow. New messages are lost then.
static constexpr size_t CONSOLE_MAX_WAITING = 20000;
static constexpr std::chrono::seconds CONSOLE_FLUSH_TIMEOUT( 5 );

namespace{
	struct Message{
		showmsg_target target;
		std::string text;
	};

	struct Console{
		// Timed, because the server can crash while the lock is held
		std::timed_mutex mutex;
		std::condition_variable_any added;
		std::condition_variable_any written;
		std::deque<Message> messages;
		bool writing = false;
		size_t lost = 0;
	};
}

// It is never deleted, so messages can be written until the process ends
static Console* console = nullptr;

static bool console_thread_write( showmsg_target target, const std::string& text ){
	std::unique_lock<std::timed_mutex> lock( console->mutex, std::chrono::seconds( 1 ) );

	if( !lock.owns_lock() ){
		return false;
	}

	if( console->messages.size() >= CONSOLE_MAX_WAITING ){
		console->lost++;
		return true;
	}

	console->messages.push_back( { target, text } );
	console->added.notify_one();

	return true;
}

static void console_thread_run(){
	std::unique_lock<std::timed_mutex> lock( console->mutex );

	while( true ){
		console->added.wait( lock, [](){ return !console->messages.empty(); } );

		std::deque<Message> messages;
		size_t lost = console->lost;

		messages.swap( console->messages );
		console->lost = 0;
		console->writing = true;
		lock.unlock();

		for( const Message& message : messages ){
			showmsg_write( message.target, message.text );
		}

		if( lost > 0 ){
			showmsg_write( SHOWMSG_STDERR, "[Warning]: The console was too slow, " + std::to_string( lost ) + " messages were not shown.\n" );
		}

		lock.lock();
		console->writing = false;
		console->written.notify_all();
	}
}

/// @return false if there are still messages that are not written
static bool console_thread_wait(){
	std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now() + CONSOLE_FLUSH_TIMEOUT;
	std::unique_lock<std::timed_mutex> lock( console->mutex, end );

	return lock.owns_lock() && console->written.wait_until( lock, end, [](){ return console->messages.empty() && !console->writing; } );
}

static void console_thread_flush(){
	console_thread_wait();
}

/// Is called when the process ends
static void console_thread_exit(){
	if( !console_thread_wait() ){
		// The console is stopped. The normal way would wait for it forever.
		std::_Exit( EXIT_SUCCESS );
	}
}

void console_thread_start(){
	if( !console_thread_enabled || console != nullptr ){
		return;
	}

	console = new Console();

	std::thread thread = thread_start( "console", console_thread_run );

	if( !thread.joinable() ){
		return;
	}

	// It can not be stopped while it waits for the console
	thread.detach();
	showmsg_set_writer( console_thread_write, console_thread_flush );
	std::atexit( console_thread_exit );
}
