// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef CONSOLETHREAD_HPP
#define CONSOLETHREAD_HPP

/// If the messages are written to the console by an own thread
extern bool console_thread_enabled;

/// Starts the thread. All messages of Show* are written by it from now on.
/// They are finished before the process ends, but it only waits a few seconds for them. The console could be stopped.
void console_thread_start();

#endif /* CONSOLETHREAD_HPP */
