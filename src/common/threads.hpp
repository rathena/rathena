// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef THREADS_HPP
#define THREADS_HPP

#include <functional>
#include <thread>

/**
 * Starts a helper thread.
 *
 * Rules for the code that runs in a helper thread:
 * - It only uses data that was handed over to it. It never touches sessions, characters, monsters or other game data.
 * - It does not use aMalloc, aFree, StringBuf or timers, they belong to the main thread.
 * - It can use the Show* functions with messages of less than 2048 characters.
 *
 * Signals are always handled by the main thread.
 * @param name: Name that is shown by the tools of the system, up to 15 characters
 * @param func: Function to run
 * @return The thread, not joinable if it could not be started
 */
std::thread thread_start( const char* name, std::function<void()> func );

#endif /* THREADS_HPP */
