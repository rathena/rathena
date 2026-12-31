// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "random.hpp"

/// Generates a random number in the interval [0, SINT32_MAX]
int32 rnd( void ){
	// The upper 31 of 64 random bits, all values are equally likely
	return static_cast<int32>( generator() >> 33 );
}
