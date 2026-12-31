// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "core.hpp"

#include <cstdlib>
#include <csignal>

#include <config/core.hpp>

#ifndef MINICORE
#include "database.hpp"
#include "ers.hpp"
#include "socket.hpp"
#include "consolethread.hpp"
#include "sqlthreads.hpp"
#include "threads.hpp"
#include "timer.hpp"
#include "sql.hpp"
#endif

#ifndef _WIN32
#include <unistd.h>
#else
#include "winapi.hpp" // Console close event handling
#include <direct.h> // _chdir
#endif

#include "cbasetypes.hpp"
#include "malloc.hpp"
#include "mmo.hpp"
#include "showmsg.hpp"
#include "strlib.hpp"

#ifndef DEPRECATED_COMPILER_SUPPORT
	#if defined( _MSC_VER ) && _MSC_VER < 1914
		#error "Visual Studio versions older than Visual Studio 2017 are not officially supported anymore"
	#elif defined( __clang__ ) && __clang_major__ < 13
		#error "clang versions older than clang 13.0 are not officially supported anymore"
	#elif !defined( __clang__ ) && defined( __GNUC__ ) && __GNUC__ < 6
		#error "GCC versions older than GCC 6 are not officially supported anymore"
	#endif
#endif

using namespace rathena::server_core;

Core* global_core = nullptr;

#if defined(BUILDBOT)
	int32 buildbotflag = 0;
#endif

char db_path[12] = "db"; /// relative path for db from server
char conf_path[12] = "conf"; /// relative path for conf from server

char *SERVER_NAME = nullptr;

#ifndef MINICORE	// minimalist Core
// Added by Gabuzomeu
//
// This is an implementation of signal() using sigaction() for portability.
// (sigaction() is POSIX; signal() is not.)  Taken from Stevens' _Advanced
// Programming in the UNIX Environment_.
//
#ifdef WIN32	// windows don't have SIGPIPE
#define SIGPIPE SIGINT
#endif

#ifndef POSIX
#define compat_signal(signo, func) signal(signo, func)
#else
sigfunc *compat_signal(int32 signo, sigfunc *func) {
	struct sigaction sact, oact;

	sact.sa_handler = func;
	sigemptyset(&sact.sa_mask);
	sact.sa_flags = 0;
#ifdef SA_INTERRUPT
	sact.sa_flags |= SA_INTERRUPT;	/* SunOS */
#endif

	if (sigaction(signo, &sact, &oact) < 0)
		return (SIG_ERR);

	return (oact.sa_handler);
}
#endif

/*======================================
 *	CORE : Console events for Windows
 *--------------------------------------*/
#ifdef _WIN32
static BOOL WINAPI console_handler(DWORD c_event) {
    switch(c_event) {
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
		if( global_core != nullptr ){
			global_core->signal_shutdown();
		}
        break;
	default:
		return FALSE;
    }
    return TRUE;
}

static void cevents_init() {
	if (SetConsoleCtrlHandler(console_handler,TRUE)==FALSE)
		ShowWarning ("Unable to install the console handler!\n");
}
#endif

/*======================================
 *	CORE : Signal Sub Function
 *--------------------------------------*/
static void sig_proc(int32 sn) {
	static int32 is_called = 0;

	switch (sn) {
	case SIGINT:
	case SIGTERM:
		if (++is_called > 3)
			exit(EXIT_SUCCESS);
		if( global_core != nullptr ){
			// The signal can interrupt the main thread at any point, for example inside of the memory manager
			global_core->request_shutdown();
		}
		break;
	case SIGSEGV:
	case SIGFPE:
		if( global_core != nullptr ){
			global_core->signal_crash();
		}
		// Pass the signal to the system's default handler
		compat_signal(sn, SIG_DFL);
		raise(sn);
		break;
#ifndef _WIN32
	case SIGXFSZ:
		// ignore and allow it to set errno to EFBIG
		ShowWarning ("Max file size reached!\n");
		//run_flag = 0;	// should we quit?
		break;
	case SIGPIPE:
		//ShowInfo ("Broken pipe found... closing socket\n");	// set to eof in socket.cpp
		break;	// does nothing here
#endif
	}
}

void signals_init (void) {
	compat_signal(SIGTERM, sig_proc);
	compat_signal(SIGINT, sig_proc);
#ifndef _DEBUG // need unhandled exceptions to debug on Windows
	compat_signal(SIGSEGV, sig_proc);
	compat_signal(SIGFPE, sig_proc);
#endif
#ifndef _WIN32
	compat_signal(SIGILL, SIG_DFL);
	compat_signal(SIGXFSZ, sig_proc);
	compat_signal(SIGPIPE, sig_proc);
	compat_signal(SIGBUS, SIG_DFL);
	compat_signal(SIGTRAP, SIG_DFL);
#endif
}
#endif

const char* get_svn_revision(void) {
#ifdef SVNVERSION
	return EXPAND_AND_QUOTE(SVNVERSION);
#else// not SVNVERSION
	static char svn_version_buffer[16] = "";
	FILE *fp;

	if( svn_version_buffer[0] != '\0' )
		return svn_version_buffer;

	// subversion 1.7 uses a sqlite3 database
	// FIXME this is hackish at best...
	// - ignores database file structure
	// - assumes the data in NODES.dav_cache column ends with "!svn/ver/<revision>/<path>)"
	// - since it's a cache column, the data might not even exist
	if( (fp = fopen(".svn" PATHSEP_STR "wc.db", "rb")) != nullptr || (fp = fopen(".." PATHSEP_STR ".svn" PATHSEP_STR "wc.db", "rb")) != nullptr )
	{
	#ifndef SVNNODEPATH
		//not sure how to handle branches, so i'll leave this overridable define until a better solution comes up
		#define SVNNODEPATH trunk
	#endif
		const char* prefix = "!svn/ver/";
		const char* postfix = "/" EXPAND_AND_QUOTE(SVNNODEPATH) ")"; // there should exist only 1 entry like this
		size_t prefix_len = strlen(prefix);
		size_t postfix_len = strlen(postfix);
		size_t i,j,len;
		char* buffer;

		// read file to buffer
		fseek(fp, 0, SEEK_END);
		len = ftell(fp);
		buffer = (char*)aMalloc(len + 1);
		fseek(fp, 0, SEEK_SET);
		len = fread(buffer, 1, len, fp);
		buffer[len] = '\0';
		fclose(fp);

		// parse buffer
		for( i = prefix_len + 1; i + postfix_len <= len; ++i ) {
			if( buffer[i] != postfix[0] || memcmp(buffer + i, postfix, postfix_len) != 0 )
				continue; // postfix missmatch
			for( j = i; j > 0; --j ) {// skip digits
				if( !ISDIGIT(buffer[j - 1]) )
					break;
			}
			if( memcmp(buffer + j - prefix_len, prefix, prefix_len) != 0 )
				continue; // prefix missmatch
			// done
			snprintf(svn_version_buffer, sizeof(svn_version_buffer), "%d", atoi(buffer + j));
			break;
		}
		aFree(buffer);

		if( svn_version_buffer[0] != '\0' )
			return svn_version_buffer;
	}

	// subversion 1.6 and older?
	if ((fp = fopen(".svn/entries", "r")) != nullptr)
	{
		char line[1024];
		int32 rev;
		// Check the version
		if (fgets(line, sizeof(line), fp))
		{
			if(!ISDIGIT(line[0]))
			{
				// XML File format
				while (fgets(line,sizeof(line),fp))
					if (strstr(line,"revision=")) break;
				if (sscanf(line," %*[^\"]\"%11d%*[^\n]", &rev) == 1) {
					snprintf(svn_version_buffer, sizeof(svn_version_buffer), "%d", rev);
				}
			}
			else
			{
				// Bin File format
				if ( fgets(line, sizeof(line), fp) == nullptr ) { printf("Can't get bin name\n"); } // Get the name
				if ( fgets(line, sizeof(line), fp) == nullptr ) { printf("Can't get entries kind\n"); } // Get the entries kind
				if(fgets(line, sizeof(line), fp)) // Get the rev numver
				{
					snprintf(svn_version_buffer, sizeof(svn_version_buffer), "%d", atoi(line));
				}
			}
		}
		fclose(fp);

		if( svn_version_buffer[0] != '\0' )
			return svn_version_buffer;
	}

	// fallback
	svn_version_buffer[0] = UNKNOWN_VERSION;
	return svn_version_buffer;
#endif
}

// Grabs the hash from the last time the user updated their working copy (last pull)
const char *get_git_hash (void) {
	static char GitHash[41] = ""; //Sha(40) + 1
	FILE *fp;

	if( GitHash[0] != '\0' )
		return GitHash;

	if( (fp = fopen(".git/refs/remotes/origin/master", "r")) != nullptr || // Already pulled once
		(fp = fopen(".git/refs/heads/master", "r")) != nullptr ) { // Cloned only
		char line[64];
		char *rev = (char*)malloc(sizeof(char) * 50);

		if (fgets(line, sizeof(line), fp) != nullptr && sscanf(line, "%40s", rev) == 1)
			snprintf(GitHash, sizeof(GitHash), "%s", rev);

		free(rev);
		fclose(fp);
	} else {
		GitHash[0] = UNKNOWN_VERSION;
	}

	if ( !(*GitHash) ) {
		GitHash[0] = UNKNOWN_VERSION;
	}

	return GitHash;
}

/*======================================
 *	CORE : Display title
 *  ASCII By CalciumKid 1/12/2011
 *--------------------------------------*/
static void display_title(void) {
	const char* svn = get_svn_revision();
	const char* git = get_git_hash();

	ShowMessage("\n");
	ShowMessage("" CL_PASS "     " CL_BOLD "                                                                 " CL_PASS"" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "       " CL_BT_WHITE "            rAthena Development Team presents                  " CL_PASS "" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "     " CL_BOLD "                 ___   __  __                                    " CL_PASS "" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "     " CL_BOLD "           _____/   | / /_/ /_  ___  ____  ____ _                " CL_PASS "" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "     " CL_BOLD "          / ___/ /| |/ __/ __ \\/ _ \\/ __ \\/ __ `/                " CL_PASS "" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "     " CL_BOLD "         / /  / ___ / /_/ / / /  __/ / / / /_/ /                 " CL_PASS "" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "     " CL_BOLD "        /_/  /_/  |_\\__/_/ /_/\\___/_/ /_/\\__,_/                  " CL_PASS "" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "     " CL_BOLD "                                                                 " CL_PASS "" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "       " CL_GREEN "              http://rathena.org/board/                        " CL_PASS "" CL_CLL "" CL_NORMAL "\n");
	ShowMessage("" CL_PASS "     " CL_BOLD "                                                                 " CL_PASS "" CL_CLL "" CL_NORMAL "\n");

	if( svn[0] != UNKNOWN_VERSION )
		ShowInfo("SVN Revision: '" CL_WHITE "%s" CL_RESET "'\n", svn);
	else if( git[0] != UNKNOWN_VERSION )
		ShowInfo("Git Hash: '" CL_WHITE "%s" CL_RESET "'\n", git);
}

// Warning if executed as superuser (root)
void usercheck(void)
{
#if !defined(BUILDBOT)
#ifdef _WIN32
	if (IsCurrentUserLocalAdministrator()) {
		ShowWarning("You are running rAthena with admin privileges, it is not necessary.\n");
	}
#else
	if (geteuid() == 0) {
		ShowWarning ("You are running rAthena with root privileges, it is not necessary.\n");
	}
#endif
#endif
}

#ifndef MINICORE
/**
 * Writes how busy the main loop is to the console: a summary every loop_metric_interval seconds and a warning for every
 * round that took loop_metric_slow milliseconds or more. The time that the server waits for data is not counted.
 * @param start: When the round started
 * @param timers_done: When the timers of this round were done
 */
static void loop_metric( t_tick start, t_tick timers_done ){
	static t_tick since = 0, max_time = 0;
	static uint32 rounds = 0, timers_run = 0;
	static bool max_in_timers = false;

	t_tick end = gettick_nocache();
	t_tick timers = timers_done - start;
	t_tick network = i64max( end - timers_done - socket_wait_time, 0 );
	t_tick total = timers + network;

	if( since == 0 ){
		since = start;
	}

	rounds++;
	if( total > max_time ){
		max_time = total;
		max_in_timers = timers >= network;
	}

	if( loop_metric_slow > 0 && total >= loop_metric_slow ){
		ShowWarning( "[LOOPMETRIC] slow round: %" PRtf " ms, timers %" PRtf " ms (longest: %s, %" PRtf " ms), network %" PRtf " ms\n",
			total, timers, timer_metric.slowest != nullptr ? search_timer_func_list( timer_metric.slowest ) : "none", timer_metric.slowest_time, network );
	}

	if( end - since < (t_tick)loop_metric_interval * 1000 ){
		return;
	}

	struct s_socket_metric sockets = socket_metric();
	unsigned long uptime = get_uptime();

	ShowInfo( "[LOOPMETRIC] %s uptime=%lud%02luh rounds=%u longest_ms=%" PRtf " (%s) timers_run=%u timers=%" PRIuPTR " sessions=%d unsent_kb=%" PRIuPTR " unsent_max_kb=%" PRIuPTR " memory_mb=%" PRIuPTR "\n",
		SERVER_NAME, uptime / 86400, uptime % 86400 / 3600, rounds, max_time, max_in_timers ? "timers" : "network",
		timer_metric.run - timers_run, timer_count(), sockets.sessions, sockets.queued / 1024, sockets.queued_max / 1024, malloc_usage() / 1024 );
	ThreadMetric::show_all( end - since );

	since = end;
	max_time = 0;
	rounds = 0;
	timers_run = timer_metric.run;
}
#endif

int32 Core::start( int32 argc, char **argv ){
	if( this->get_status() != e_core_status::NOT_STARTED) {
		ShowFatalError( "Core was already started and cannot be started again!\n" );
		return EXIT_FAILURE;
	}

	this->set_status( e_core_status::CORE_INITIALIZING );

	{// initialize program arguments
		char *p1;
		if((p1 = strrchr(argv[0], '/')) != nullptr ||  (p1 = strrchr(argv[0], '\\')) != nullptr ){
			char *pwd = nullptr; //path working directory
			SERVER_NAME = ++p1;
			size_t n = p1-argv[0]; //calc dir name len
			pwd = safestrncpy((char*)malloc(n + 1), argv[0], n);
			if(chdir(pwd) != 0)
				ShowError("Couldn't change working directory to %s for %s, runtime will probably fail",pwd,SERVER_NAME);
			free(pwd);
		}else{
			// On Windows the .bat files have the executable names as parameters without any path separator [Lemongrass]
			SERVER_NAME = argv[0];
		}
	}

	malloc_init();// needed for Show* in display_title() [FlavioJS]
	display_title();
	usercheck();

#ifndef MINICORE
	Sql_Init();
	db_init();
	signals_init();
	do_init_database();
#ifdef _WIN32
	cevents_init();
#endif
	timer_init();
	socket_init();
#endif

	this->set_status( e_core_status::CORE_INITIALIZED );

	this->set_status( e_core_status::SERVER_INITIALIZING );
	if( !this->initialize( argc, argv ) ){
		return EXIT_FAILURE;
	}

	// If initialization did not trigger shutdown
	if( this->m_status != e_core_status::STOPPING ){
		this->set_status( e_core_status::SERVER_INITIALIZED );

		this->set_status( e_core_status::RUNNING );
#ifndef MINICORE
		if( !this->m_run_once ){
			console_thread_start();

			// Main runtime cycle
			while( this->get_status() == e_core_status::RUNNING ){
				t_tick start = gettick_nocache();
				t_tick next = do_timer( start );

				if( SqlThreads::call_done() ){
					// There can be packets that were waiting for it
					next = 0;
				}else if( SqlThreads::done_expected() > 0 && next > 1 ){
					// Do not sleep while the main thread waits for the result of a database thread
					next = 1;
				}

				// The web-server waits for data in threads of its own
				if( loop_metric_interval > 0 && this->m_type != e_core_type::WEB ){
					t_tick timers_done = gettick_nocache();

					timer_metric.enabled = true;
					this->handle_main( next );
					loop_metric( start, timers_done );
				}else{
					this->handle_main( next );
				}
			}
		}
#endif
		this->set_status( e_core_status::STOPPING );
	}

	if( this->m_shutdown_requested ){
		this->handle_shutdown();
	}

	this->set_status( e_core_status::SERVER_FINALIZING );
	this->finalize();
	this->set_status( e_core_status::SERVER_FINALIZED );

	this->set_status( e_core_status::CORE_FINALIZING );
#ifndef MINICORE
	timer_final();
	socket_final();
	db_final();
	ers_final();
#endif

	malloc_final();
	this->set_status( e_core_status::CORE_FINALIZED );

#if defined(BUILDBOT)
	if( buildbotflag ){
		exit(EXIT_FAILURE);
	}
#endif

	this->set_status( e_core_status::STOPPED );

	return EXIT_SUCCESS;
}

bool Core::initialize( int32 argc, char* argv[] ){
	// Do nothing
	return true;
}

void Core::handle_main( t_tick next ){
#ifndef MINICORE
	// By default we handle all socket packets
	do_sockets( next );
#endif
}

void Core::handle_crash(){
	// Do nothing
}

void Core::handle_shutdown(){
	// Do nothing
}

void Core::finalize(){
	// Do nothing
}

void Core::set_status( e_core_status status ){
	this->m_status = status;
}

e_core_status Core::get_status(){
	return this->m_status;
}

e_core_type Core::get_type(){
	return this->m_type;
}

bool Core::is_running(){
	return this->get_status() == e_core_status::RUNNING;
}

void Core::set_run_once( bool run_once ){
	this->m_run_once = run_once;
}

void Core::signal_crash(){
	this->set_status( e_core_status::STOPPING );

	if( this->m_crashed ){
		ShowFatalError( "Received another crash signal, while trying to handle the last crash!\n" );
	}else{
		ShowFatalError( "Received a crash signal, trying to handle it as good as possible!\n" );
		this->m_crashed = true;
		this->handle_crash();
	}

}

void Core::request_shutdown(){
	this->m_shutdown_requested = true;
	this->set_status( e_core_status::STOPPING );
}

void Core::signal_shutdown(){
	this->set_status( e_core_status::STOPPING );
	this->handle_shutdown();
}
