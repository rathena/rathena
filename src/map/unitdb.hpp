// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef UNITDB_HPP
#define UNITDB_HPP

#include <array>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include <common/cbasetypes.hpp>
#include <common/cores.hpp>

/**
 * Finds units by their id. All cores can search, add and remove units at the same time.
 */
template <typename T> class UnitDB{
public:
	T* find( int32 id ){
		Part& part = this->part( id );
		std::lock_guard<CoreLock> lock( part.lock );
		auto it = part.units.find( id );

		return it != part.units.end() ? it->second : nullptr;
	}

	void insert( int32 id, T* unit ){
		Part& part = this->part( id );
		std::lock_guard<CoreLock> lock( part.lock );

		part.units[id] = unit;
	}

	void erase( int32 id ){
		Part& part = this->part( id );
		std::lock_guard<CoreLock> lock( part.lock );

		if( part.units.erase( id ) > 0 ){
			this->erased.fetch_add( 1, std::memory_order_relaxed );
		}
	}

	void clear(){
		for( Part& part : this->parts ){
			part.units.clear();
		}
	}

	/// Has to be called by the main thread or by a core that is alone.
	size_t size() const{
		size_t count = 0;

		for( const Part& part : this->parts ){
			count += part.units.size();
		}

		return count;
	}

	/// Returns all units. Has to be called by the main thread or by a core that is alone.
	std::vector<std::pair<int32, T*>> all(){
		std::vector<std::pair<int32, T*>> units;

		units.reserve( this->size() );

		for( const Part& part : this->parts ){
			units.insert( units.end(), part.units.begin(), part.units.end() );
		}

		return units;
	}

	/// Calls the function for each unit. Units that were removed by an earlier call are skipped.
	/// @param func: Returns false to stop
	template <typename F> void for_each( F func ){
		cores_alone();

		uint32 erased_before = this->erased;

		for( const std::pair<int32, T*>& unit : this->all() ){
			if( this->erased != erased_before && this->find( unit.first ) != unit.second ){
				continue;
			}

			if( !func( unit.second ) ){
				break;
			}
		}
	}

	/// Like for_each, but each core calls the function for the units of its own groups, at the same time as the other cores.
	/// Has to be called by the main thread.
	/// @param group_of: Returns the group (see cores.hpp) of a unit
	template <typename G, typename F> void for_each_core( G group_of, F func ){
		if( cores_count() <= 1 ){
			this->for_each( func );
			return;
		}

		CoreWork<std::pair<int32, T*>> work;
		uint32 erased_before = this->erased;

		for( const Part& part : this->parts ){
			for( const auto& unit : part.units ){
				work.add( group_of( unit.second ), { unit.first, unit.second } );
			}
		}

		work.run( [this, &func, erased_before]( const std::pair<int32, T*>& unit ){
			if( this->erased.load( std::memory_order_relaxed ) == erased_before || this->find( unit.first ) == unit.second ){
				func( unit.second );
			}
		} );
	}

private:
	// Ids are given one after the other, so they spread well
	static const size_t PARTS = 64;

	struct alignas( 64 ) Part{
		CoreLock lock;
		std::unordered_map<int32, T*> units;
	};

	Part& part( int32 id ){
		return this->parts[static_cast<uint32>( id ) % PARTS];
	}

	std::array<Part, PARTS> parts;
	std::atomic<uint32> erased{ 0 };
};

#endif /* UNITDB_HPP */
