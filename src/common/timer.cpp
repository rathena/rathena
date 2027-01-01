// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "timer.hpp"

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <unordered_set>
#include <utility>
#include <vector>

#include "cbasetypes.hpp"
#include "cores.hpp"
#include "db.hpp"
#include "malloc.hpp"
#include "nullpo.hpp"
#include "showmsg.hpp"
#include "utils.hpp"
#ifdef WIN32
#include "winapi.hpp" // GetTickCount()
#endif

// If the server can't handle processing thousands of monsters
// or many connected clients, please increase TIMER_MIN_INTERVAL.
// The official interval of 20ms is however strongly recommended,
// as it is needed for perfect server-client syncing.
const t_tick TIMER_MIN_INTERVAL = 20;
const t_tick TIMER_MAX_INTERVAL = 1000;

// timers, in blocks that are never moved, so a core can use a timer while another one adds more of them
static const int32 TIMER_BLOCK_SIZE = 1024;
static const int32 TIMER_BLOCK_MAX = 65536;
static struct{
	std::array<struct TimerData*, TIMER_BLOCK_MAX> blocks;

	struct TimerData& operator[]( int32 tid ){
		return this->blocks[tid / TIMER_BLOCK_SIZE][tid % TIMER_BLOCK_SIZE];
	}
} timer_data = {};
static int32 timer_data_max = 0;
static std::atomic<int32> timer_data_num{ 0 };

// Protects the list of free timers and the heap while several cores are running
static CoreLock timer_lock;

// free timers (array)
static int32* free_timer_list = nullptr;
static int32 free_timer_list_max = 0;
static int32 free_timer_list_pos = 0;


/// Comparator for the timer heap. (minimum tick at top)
/// Returns negative if tid1's tick is smaller, positive if tid2's tick is smaller, 0 if equal.
///
/// @param tid1 First timer
/// @param tid2 Second timer
/// @return negative if tid1 is top, positive if tid2 is top, 0 if equal
#define DIFFTICK_MINTOPCMP(tid1,tid2) DIFF_TICK(timer_data[tid1].tick,timer_data[tid2].tick)

// timer heap (binary heap of tid's)
static BHEAP_VAR(int32, timer_heap);


// server startup time
time_t start_time;


/*----------------------------
 * 	Timer debugging
 *----------------------------*/
struct timer_func_list {
	struct timer_func_list* next;
	TimerFunc func;
	char* name;
} *tfl_root = nullptr;

int32 (*timer_group_func)( int32 id ) = nullptr;
static std::unordered_set<TimerFunc> timer_unit_funcs;

void add_timer_unit_func( TimerFunc func, const char* name ){
	add_timer_func_list( func, name );
	timer_unit_funcs.insert( func );
}

/// Sets the name of a timer function.
int32 add_timer_func_list(TimerFunc func, const char* name)
{
	struct timer_func_list* tfl;

	if (name) {
		for( tfl=tfl_root; tfl != nullptr; tfl=tfl->next )
		{// check suspicious cases
			if( func == tfl->func )
				ShowWarning("add_timer_func_list: duplicating function %p(%s) as %s.\n",tfl->func,tfl->name,name);
			else if( strcmp(name,tfl->name) == 0 )
				ShowWarning("add_timer_func_list: function %p has the same name as %p(%s)\n",func,tfl->func,tfl->name);
		}
		CREATE(tfl,struct timer_func_list,1);
		tfl->next = tfl_root;
		tfl->func = func;
		tfl->name = aStrdup(name);
		tfl_root = tfl;
	}
	return 0;
}

/// Returns the name of the timer function.
const char* search_timer_func_list(TimerFunc func)
{
	struct timer_func_list* tfl;

	for( tfl=tfl_root; tfl != nullptr; tfl=tfl->next )
		if (func == tfl->func)
			return tfl->name;

	return "unknown timer function";
}

/*----------------------------
 * 	Get tick time
 *----------------------------*/

#if defined(ENABLE_RDTSC)
#include <chrono>
#include <thread>

static t_tick rdtsc_begintick = 0, rdtsc_clock = 0;

#ifdef DEPRECATED_COMPILER_SUPPORT
static __inline uint64 __rdtsc(){
	register union{
		uint64	qw;
		uint32 	dw[2];
	} t;

	asm volatile("rdtsc":"=a"(t.dw[0]), "=d"(t.dw[1]) );

	return t.qw;
}
#elif defined(WIN32)
	#include <intrin.h>
#else
	#include <x86intrin.h>
#endif

static void rdtsc_calibrate(){
	ShowStatus("Calibrating Timer Source, please wait... ");

	t_tick total = 0, delay = 1000;
	size_t calibrating_rounds = 5;

	for(size_t i = 0; i < calibrating_rounds; i++){
		t_tick t1 = __rdtsc();
		std::this_thread::sleep_for(std::chrono::milliseconds(delay));
		t_tick t2 = __rdtsc();
		total += (t2 - t1) / delay;
	}

	rdtsc_clock = total / calibrating_rounds;

	rdtsc_begintick = __rdtsc();

	ShowMessage(" done. (Frequency: %u Mhz)\n", (uint32)(rdtsc_clock/1000) );
}

#endif

/// platform-abstracted tick retrieval
static t_tick tick(void)
{
#if defined(ENABLE_RDTSC)
	// RDTSC: Returns the number of CPU cycles since reset. Unreliable if the CPU frequency is variable.
	return static_cast<t_tick>( ( __rdtsc() - rdtsc_begintick ) / rdtsc_clock );
#elif defined(WIN32)
#ifdef DEPRECATED_WINDOWS_SUPPORT
	return GetTickCount();
#else
	return GetTickCount64();
#endif
#elif defined(HAVE_MONOTONIC_CLOCK)
	struct timespec tval;
	clock_gettime(CLOCK_MONOTONIC, &tval);
	return tval.tv_sec * 1000 + tval.tv_nsec / 1000000;
#else
	struct timeval tval;
	gettimeofday(&tval, nullptr);
	return tval.tv_sec * 1000 + tval.tv_usec / 1000;
#endif
}

//////////////////////////////////////////////////////////////////////////
#if defined(TICK_CACHE) && TICK_CACHE > 1
//////////////////////////////////////////////////////////////////////////
// tick is cached for TICK_CACHE calls
static CORE_LOCAL t_tick gettick_cache;
static CORE_LOCAL int32 gettick_count = 1;

t_tick gettick_nocache(void)
{
	gettick_count = TICK_CACHE;
	gettick_cache = tick();
	return gettick_cache;
}

t_tick gettick(void)
{
	return ( --gettick_count == 0 ) ? gettick_nocache() : gettick_cache;
}
//////////////////////////////
#else
//////////////////////////////
// tick doesn't get cached
t_tick gettick_nocache(void)
{
	return tick();
}

t_tick gettick(void)
{
	return tick();
}
//////////////////////////////////////////////////////////////////////////
#endif
//////////////////////////////////////////////////////////////////////////

/*======================================
 * 	CORE : Timer Heap
 *--------------------------------------*/

/// Adds a timer to the timer_heap
static void push_timer_heap(int32 tid)
{
	BHEAP_ENSURE(timer_heap, 1, 256);
	BHEAP_PUSH(timer_heap, tid, DIFFTICK_MINTOPCMP);
}

/*==========================
 * 	Timer Management
 *--------------------------*/

/// Returns a free timer id.
static int32 acquire_timer(void)
{
	int32 tid;

	// select a free timer
	if (free_timer_list_pos) {
		do {
			tid = free_timer_list[--free_timer_list_pos];
		} while(tid >= timer_data_num && free_timer_list_pos > 0);
	} else
		tid = timer_data_num;

	// check available space
	if( tid >= timer_data_num )
		for (tid = timer_data_num; tid < timer_data_max && timer_data[tid].type; tid++);
	if (tid >= timer_data_num && tid >= timer_data_max)
	{// expand timer array
		size_t block = timer_data_max / TIMER_BLOCK_SIZE;

		if( block >= timer_data.blocks.size() ){
			ShowFatalError( "acquire_timer: Too many timers (%d)\n", timer_data_max );
			exit( EXIT_FAILURE );
		}

		CREATE( timer_data.blocks[block], struct TimerData, TIMER_BLOCK_SIZE );
		timer_data_max += TIMER_BLOCK_SIZE;
	}

	if( tid >= timer_data_num )
		timer_data_num = tid + 1;

	return tid;
}

/// Starts a new timer that is deleted once it expires (single-use).
/// Returns the timer's id.
int32 add_timer(t_tick tick, TimerFunc func, int32 id, intptr_t data)
{
	int32 tid;

	timer_lock.lock();
	tid = acquire_timer();
	timer_data[tid].tick     = tick;
	timer_data[tid].func     = func;
	timer_data[tid].id       = id;
	timer_data[tid].data     = data;
	timer_data[tid].type     = TIMER_ONCE_AUTODEL;
	timer_data[tid].interval = 1000;
	push_timer_heap(tid);
	timer_lock.unlock();

	return tid;
}

/// Starts a new timer that automatically restarts itself (infinite loop until manually removed).
/// Returns the timer's id, or INVALID_TIMER if it fails.
int32 add_timer_interval(t_tick tick, TimerFunc func, int32 id, intptr_t data, int32 interval)
{
	int32 tid;

	if( interval < 1 )
	{
		ShowError("add_timer_interval: invalid interval (tick=%" PRtf " %p[%s] id=%d data=%" PRIdPTR " diff_tick=%d)\n", tick, func, search_timer_func_list(func), id, data, DIFF_TICK(tick, gettick()));
		return INVALID_TIMER;
	}

	timer_lock.lock();
	tid = acquire_timer();
	timer_data[tid].tick     = tick;
	timer_data[tid].func     = func;
	timer_data[tid].id       = id;
	timer_data[tid].data     = data;
	timer_data[tid].type     = TIMER_INTERVAL;
	timer_data[tid].interval = interval;
	push_timer_heap(tid);
	timer_lock.unlock();

	return tid;
}

/// Retrieves internal timer data
const struct TimerData* get_timer(int32 tid)
{
	return ( tid >= 0 && tid < timer_data_num ) ? &timer_data[tid] : nullptr;
}

/// Marks a timer specified by 'id' for immediate deletion once it expires.
/// Param 'func' is used for debug/verification purposes.
/// Returns 0 on success, < 0 on failure.
int32 delete_timer(int32 tid, TimerFunc func)
{
	if( tid < 0 || tid >= timer_data_num )
	{
		ShowError("delete_timer error : no such timer %d (%p(%s))\n", tid, func, search_timer_func_list(func));
		return -1;
	}
	if( timer_data[tid].func != func )
	{
		ShowError("delete_timer error : function mismatch %p(%s) != %p(%s)\n", timer_data[tid].func, search_timer_func_list(timer_data[tid].func), func, search_timer_func_list(func));
		return -2;
	}

	timer_data[tid].func = nullptr;
	timer_data[tid].type = TIMER_ONCE_AUTODEL;

	return 0;
}

/// Adjusts a timer's expiration time.
/// Returns the new tick value, or -1 if it fails.
t_tick addtick_timer(int32 tid, t_tick tick)
{
	return settick_timer(tid, timer_data[tid].tick+tick);
}

/// Modifies a timer's expiration time (an alternative to deleting a timer and starting a new one).
/// Returns the new tick value, or -1 if it fails.
t_tick settick_timer(int32 tid, t_tick tick)
{
	size_t i;

	if( tick == -1 )
		tick = 0;// add 1ms to avoid the error value -1

	if( timer_data[tid].type & TIMER_REMOVE_HEAP ){
		// It has expired already, but it is still waiting for its turn or it is running. Just start it again.
		timer_data[tid].type &= ~TIMER_REMOVE_HEAP;
		timer_data[tid].tick = tick;
		timer_lock.lock();
		push_timer_heap( tid );
		timer_lock.unlock();
		return tick;
	}

	timer_lock.lock();

	// search timer position
	ARR_FIND(0, BHEAP_LENGTH(timer_heap), i, BHEAP_DATA(timer_heap)[i] == tid);
	if( i == BHEAP_LENGTH(timer_heap) )
	{
		timer_lock.unlock();
		ShowError("settick_timer: no such timer %d (%p(%s))\n", tid, timer_data[tid].func, search_timer_func_list(timer_data[tid].func));
		return -1;
	}

	if( timer_data[tid].tick == tick ){
		timer_lock.unlock();
		return tick;// nothing to do, already in propper position
	}

	// pop and push adjusted timer
	BHEAP_POPINDEX(timer_heap, i, DIFFTICK_MINTOPCMP);
	timer_data[tid].tick = tick;
	BHEAP_PUSH(timer_heap, tid, DIFFTICK_MINTOPCMP);
	timer_lock.unlock();
	return tick;
}

struct s_timer_metric timer_metric = {};

/// Returns the number of active timers.
size_t timer_count( void ){
	return BHEAP_LENGTH( timer_heap );
}

/// Executes an expired timer that was removed from the heap.
/// @param metric: Gets the statistics
static void run_timer( int32 tid, t_tick tick, struct s_timer_metric& metric ){
	if( timer_data[tid].func )
	{
		TimerFunc func = timer_data[tid].func;
		t_tick start = metric.enabled ? gettick_nocache() : 0;

		if( DIFF_TICK( timer_data[tid].tick, tick ) < -1000 )
			// timer was delayed for more than 1 second, use current tick instead
			timer_data[tid].func(tid, tick, timer_data[tid].id, timer_data[tid].data);
		else
			timer_data[tid].func(tid, timer_data[tid].tick, timer_data[tid].id, timer_data[tid].data);

		if( metric.enabled ){
			t_tick duration = gettick_nocache() - start;

			metric.run++;
			if( duration > metric.slowest_time ){
				metric.slowest_time = duration;
				metric.slowest = func;
			}
		}
	}

	// in the case the function didn't change anything...
	if( timer_data[tid].type & TIMER_REMOVE_HEAP )
	{
		timer_data[tid].type &= ~TIMER_REMOVE_HEAP;

		timer_lock.lock();

		switch( timer_data[tid].type )
		{
		default:
		case TIMER_ONCE_AUTODEL:
			timer_data[tid].type = 0;
			if (free_timer_list_pos >= free_timer_list_max) {
				free_timer_list_max += 256;
				RECREATE(free_timer_list,int32,free_timer_list_max);
				memset(free_timer_list + (free_timer_list_max - 256), 0, 256 * sizeof(int32));
			}
			free_timer_list[free_timer_list_pos++] = tid;
		break;
		case TIMER_INTERVAL:
			if( DIFF_TICK(timer_data[tid].tick, tick) < -1000 )
				timer_data[tid].tick = tick + timer_data[tid].interval;
			else
				timer_data[tid].tick += timer_data[tid].interval;
			push_timer_heap(tid);
		break;
		}

		timer_lock.unlock();
	}
}

/// Executes the timers that have expired so far. Those of units run on the core of the unit, all others afterwards on the main
/// thread. The timers of each core are executed in the same order as with a single core.
static void run_timers_cores( t_tick tick ){
	// Less work than this is done faster without waking up the other cores
	const size_t MIN_UNIT_TIMERS = 16;
	static std::vector<int32> expired, server_timers;
	static CoreWork<int32> unit_timers;
	static std::array<struct s_timer_metric, MAX_CORES> metrics;

	expired.clear();
	server_timers.clear();
	unit_timers.clear();

	while( BHEAP_LENGTH( timer_heap ) ){
		int32 tid = BHEAP_PEEK( timer_heap );

		if( DIFF_TICK( timer_data[tid].tick, tick ) > 0 ){
			break;
		}

		BHEAP_POP( timer_heap, DIFFTICK_MINTOPCMP );
		timer_data[tid].type |= TIMER_REMOVE_HEAP;
		expired.push_back( tid );

		int32 group = timer_unit_funcs.find( timer_data[tid].func ) != timer_unit_funcs.end() ? timer_group_func( timer_data[tid].id ) : -1;

		if( group >= 0 ){
			unit_timers.add( group, tid );
		}else{
			server_timers.push_back( tid );
		}
	}

	if( unit_timers.size() < MIN_UNIT_TIMERS ){
		unit_timers.clear();
		server_timers.swap( expired );
	}else{
		for( struct s_timer_metric& metric : metrics ){
			metric = {};
			metric.enabled = timer_metric.enabled;
		}

		unit_timers.run( [tick]( int32 tid ){
			// Another timer could have restarted it
			if( timer_data[tid].type & TIMER_REMOVE_HEAP ){
				run_timer( tid, tick, metrics[core_id] );
			}
		} );

		for( const struct s_timer_metric& metric : metrics ){
			timer_metric.run += metric.run;
			if( metric.slowest_time > timer_metric.slowest_time ){
				timer_metric.slowest_time = metric.slowest_time;
				timer_metric.slowest = metric.slowest;
			}
		}
	}

	for( int32 tid : server_timers ){
		if( timer_data[tid].type & TIMER_REMOVE_HEAP ){
			run_timer( tid, tick, timer_metric );
		}
	}
}

/// Executes all expired timers.
/// Returns the value of the smallest non-expired timer (or 1 second if there aren't any).
t_tick do_timer(t_tick tick)
{
	t_tick diff = TIMER_MAX_INTERVAL; // return value

	timer_metric.slowest_time = 0;
	timer_metric.slowest = nullptr;

	// process all timers one by one
	while( BHEAP_LENGTH(timer_heap) )
	{
		int32 tid = BHEAP_PEEK(timer_heap);// top element in heap (smallest tick)

		diff = DIFF_TICK(timer_data[tid].tick, tick);
		if( diff > 0 )
			break; // no more expired timers to process

		if( timer_group_func != nullptr && cores_count() > 1 ){
			run_timers_cores( tick );
			continue;
		}

		// remove timer
		BHEAP_POP(timer_heap, DIFFTICK_MINTOPCMP);
		timer_data[tid].type |= TIMER_REMOVE_HEAP;

		run_timer( tid, tick, timer_metric );
	}

	return cap_value(diff, TIMER_MIN_INTERVAL, TIMER_MAX_INTERVAL);
}

unsigned long get_uptime(void)
{
	return (unsigned long)difftime(time(nullptr), start_time);
}

/**
 * Converting a timestamp is a srintf according to format
 * safefr then strftime as it ensure \0 at end of string
 * @param str, pointer to the destination string
 * @param size, max length of the string
 * @param timestamp, see unix epoch
 * @param format, format to convert timestamp on, see strftime format
 * @return the string of timestamp
 */
const char* timestamp2string(char* str, size_t size, time_t timestamp, const char* format){
	size_t len = strftime(str, size, format, localtime(&timestamp));
	memset(str + len, '\0', size - len);
	return str;
}

/*
 * Split given timein into year, month, day, hour, minute, second
 */
void split_time(int32 timein, int32* year, int32* month, int32* day, int32* hour, int32* minute, int32 *second) {
	const int32 factor_min = 60;
	const int32 factor_hour = factor_min*60;
	const int32 factor_day = factor_hour*24;
	const int32 factor_month = 2629743; // Approx  (30.44 days) 
	const int32 factor_year = 31556926; // Approx (365.24 days)

	*year = timein/factor_year;
	timein -= *year*factor_year;
	*month = timein/factor_month;
	timein -= *month*factor_month;
	*day = timein/factor_day;
	timein -= *day*factor_day;
	*hour = timein/factor_hour;
	timein -= *hour*factor_hour;
	*minute = timein/factor_min;
	timein -= *minute*factor_min;
	*second = timein;

	*year = max(0,*year);
	*month = max(0,*month);
	*day = max(0,*day);
	*hour = max(0,*hour);
	*minute = max(0,*minute);
	*second = max(0,*second);
}

/*
 * Create a "timestamp" with the given argument
 */
double solve_time(char* modif_p) {
	double totaltime = 0;
	struct tm then_tm;
	time_t now = time(nullptr);
	time_t then = now;
	then_tm = *localtime(&then);
	
	nullpo_retr(0,modif_p);

	while (modif_p[0] != '\0') {
		int32 value = atoi(modif_p);
		if (value == 0)
			modif_p++;
		else {
			if (modif_p[0] == '-' || modif_p[0] == '+')
				modif_p++;
			while (modif_p[0] >= '0' && modif_p[0] <= '9')
				modif_p++;
			if (modif_p[0] == 's') {
				then_tm.tm_sec += value;
				modif_p++;
			} else if (modif_p[0] == 'n') {
				then_tm.tm_min += value;
				modif_p++;
			} else if (modif_p[0] == 'm' && modif_p[1] == 'n') {
				then_tm.tm_min += value;
				modif_p = modif_p + 2;
			} else if (modif_p[0] == 'h') {
				then_tm.tm_hour += value;
				modif_p++;
			} else if (modif_p[0] == 'd' || modif_p[0] == 'j') {
				then_tm.tm_mday += value;
				modif_p++;
			} else if (modif_p[0] == 'm') {
				then_tm.tm_mon += value;
				modif_p++;
			} else if (modif_p[0] == 'y' || modif_p[0] == 'a') {
				then_tm.tm_year += value;
				modif_p++;
			} else if (modif_p[0] != '\0') {
				modif_p++;
			}
		}
	}
	then = mktime(&then_tm);
	totaltime = difftime(then,now);

	return totaltime;
}

void timer_init(void)
{
#if defined(ENABLE_RDTSC)
	rdtsc_calibrate();
#endif

	time(&start_time);
}

void timer_final(void)
{
	struct timer_func_list *tfl;
	struct timer_func_list *next;

	for( tfl=tfl_root; tfl != nullptr; tfl = next ) {
		next = tfl->next;	// copy next pointer
		aFree(tfl->name);	// free structures
		aFree(tfl);
	}

	timer_unit_funcs.clear();

	for( struct TimerData*& block : timer_data.blocks ){
		if( block != nullptr ){
			aFree( block );
			block = nullptr;
		}
	}
	timer_data_max = 0;
	timer_data_num = 0;
	BHEAP_CLEAR(timer_heap);
	if (free_timer_list) aFree(free_timer_list);
}
