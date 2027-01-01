// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef TIMER_HPP
#define TIMER_HPP

#include <ctime>

#include "cbasetypes.hpp"

typedef int64 t_tick;
#define PRtf PRId64

static inline t_tick tick_diff( t_tick a, t_tick b ){
	return a - b;
}

// Convenience for now
#define DIFF_TICK(a,b) tick_diff(a,b)

const t_tick INFINITE_TICK = -1;

#define INVALID_TIMER -1
#define CLIF_WALK_TIMER -2

// timer flags
enum {
	TIMER_ONCE_AUTODEL = 0x01,
	TIMER_INTERVAL = 0x02,
	TIMER_REMOVE_HEAP = 0x10,
};

#define TIMER_FUNC(x) int32 x ( int32 tid, t_tick tick, int32 id, intptr_t data )

// Struct declaration
typedef TIMER_FUNC((*TimerFunc));

struct TimerData {
	t_tick tick;
	TimerFunc func;
	uint32 type;
	int32 interval;

	// general-purpose storage
	int32 id;
	intptr_t data;
};

// Function prototype declaration

t_tick gettick(void);
t_tick gettick_nocache(void);

int32 add_timer(t_tick tick, TimerFunc func, int32 id, intptr_t data);
int32 add_timer_interval(t_tick tick, TimerFunc func, int32 id, intptr_t data, int32 interval);
const struct TimerData* get_timer(int32 tid);
int32 delete_timer(int32 tid, TimerFunc func);

t_tick addtick_timer(int32 tid, t_tick tick);
t_tick settick_timer(int32 tid, t_tick tick);

int32 add_timer_func_list(TimerFunc func, const char* name);
const char* search_timer_func_list(TimerFunc func);

/// Sets the name of a timer function whose id is a unit. If the server uses several cores, these timers run on the core of the
/// unit, at the same time as those of the other cores. All other timers run alone in the main thread.
void add_timer_unit_func( TimerFunc func, const char* name );
/// Returns the group (see cores.hpp) of a unit or -1, set by the map-server
extern int32 (*timer_group_func)( int32 id );

unsigned long get_uptime(void);

//transform a timestamp to string
const char* timestamp2string(char* str, size_t size, time_t timestamp, const char* format);
void split_time(int32 time, int32* year, int32* month, int32* day, int32* hour, int32* minute, int32* second);
double solve_time(char* modif_p);

t_tick do_timer(t_tick tick);

// What the timers did, for the loop metric (see core.cpp). Only counted while enabled is set.
struct s_timer_metric{
	bool enabled;
	uint32 run; ///< Timers executed since the start
	t_tick slowest_time; ///< Longest timer of the current do_timer call in ms
	TimerFunc slowest; ///< Function of this timer
};
extern struct s_timer_metric timer_metric;
size_t timer_count( void );

void timer_init(void);
void timer_final(void);

#endif /* TIMER_HPP */
