// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef RANDOM_HPP
#define RANDOM_HPP

#include <algorithm>
#include <random>
#include <type_traits>
#include <vector>

#include "cbasetypes.hpp"

inline std::random_device device;

/*
 * xoshiro256** 1.0 by David Blackman and Sebastiano Vigna (public domain), https://prng.di.unimi.it
 * Faster than std::mt19937, has a state of 32 bytes instead of several KB and is seeded completely from the operating system.
 * Not for secrets, see rnd_secure_value.
 */
class Xoshiro256{
private:
	uint64 state[4];

	static uint64 rotl( uint64 x, int32 k ){
		return ( x << k ) | ( x >> ( 64 - k ) );
	}

public:
	using result_type = uint64;

	explicit Xoshiro256( std::random_device& source ){
		do{
			for( uint64& word : this->state ){
				word = static_cast<uint64>( source() ) << 32;
				word |= source();
			}
		}while( ( this->state[0] | this->state[1] | this->state[2] | this->state[3] ) == 0 ); // the only state that does not work
	}

	static constexpr result_type (min)(){
		return 0;
	}

	static constexpr result_type (max)(){
		return UINT64_MAX;
	}

	result_type operator()(){
		const uint64 result = rotl( this->state[1] * 5, 7 ) * 9;
		const uint64 t = this->state[1] << 17;

		this->state[2] ^= this->state[0];
		this->state[3] ^= this->state[1];
		this->state[1] ^= this->state[2];
		this->state[0] ^= this->state[3];
		this->state[2] ^= t;
		this->state[3] = rotl( this->state[3], 45 );

		return result;
	}
};

inline Xoshiro256 generator( device );

int32 rnd(void);// [0, SINT32_MAX]

/*
 * Generates a random number in the interval [min, max]
 * @return random number
 */
template <typename T>
typename std::enable_if<std::is_integral<T>::value, T>::type rnd_value(T min, T max) {
	if (min > max) {
		std::swap(min, max);
	}
	std::uniform_int_distribution<T> dist(min, max);
	return dist(generator);
}

/*
 * Generates a random number in the interval [min, max] with the generator of the operating system
 * It is slower than rnd_value, but nobody can calculate it from other numbers. Use it for keys and session ids.
 * @return random number
 */
template <typename T>
typename std::enable_if<std::is_integral<T>::value, T>::type rnd_secure_value(T min, T max) {
	std::uniform_int_distribution<T> dist(min, max);
	return dist(device);
}

/*
 * Simulates a chance based on a given probability
 * @return true if succeeded / false if it didn't
 */
template <typename T>
typename std::enable_if<std::is_integral<T>::value, bool>::type rnd_chance(T chance, T base) {
	return rnd_value<T>(1, base) <= chance;
}

/*
 * Simulates a chance based on a given probability
 * This considers the official inaccuracy where a random value between 0 and 20000 is generated first
 * and the taken modulo to the base. That means there's always an increased chance that the result is 0.
 * For example if base is 10000, there is a 3/20001 chance that the value is 0 (0, 10000 and 20000).
 * @return true if succeeded / false if it didn't
 */
template <typename T>
typename std::enable_if<std::is_integral<T>::value, bool>::type rnd_chance_official(T chance, T base) {
	return rnd_value<T>(0, 20000)%base < chance;
}

template <typename T>
void rnd_vector_order( std::vector<T>& vec ){
	std::shuffle( std::begin( vec ), std::end( vec ), generator );
}

#endif /* RANDOM_HPP */
