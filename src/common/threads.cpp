// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "threads.hpp"

#include <system_error>

#ifndef _WIN32
#include <csignal>
#include <pthread.h>
#endif

#include "showmsg.hpp"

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
