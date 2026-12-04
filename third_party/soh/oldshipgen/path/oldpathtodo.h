// Copyright (c) 2026 OpenShores

#ifndef OLDPATH_TODO_H
#define OLDPATH_TODO_H

#include <cstdint>
#include <map>
#include <utility>

namespace OldPath
{

typedef std::multimap<uint32_t, std::pair<uint32_t, uint32_t> > CellToDoMap;

inline void AddCell(CellToDoMap& todo, uint32_t cost, uint32_t key, uint32_t connect)
{
	for(CellToDoMap::iterator it = todo.begin(); it != todo.end(); ++it)
		if(it->second.second == key)
		{
			if(it->first <= cost)
				return;
			todo.erase(it);
			break;
		}
	todo.insert(todo.lower_bound(cost), std::make_pair(cost, std::make_pair(connect, key)));
}

}

#endif
