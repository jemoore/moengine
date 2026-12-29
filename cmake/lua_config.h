// Included before each file of Lua. By default, Lua takes these numbers from
// the clock and from memory addresses, but games have to do the same in each
// run. CMake cannot define macros with parameters on the command line.

#ifndef MOENGINE_CMAKE_LUA_CONFIG_H_
#define MOENGINE_CMAKE_LUA_CONFIG_H_

// Decides the order in which `pairs` visits names.
#define luai_makeseed(L) 0x6d6f656eu
// Decides the order of equal elements after sorting long lists.
#define l_randomizePivot() (~0u)

#endif  // MOENGINE_CMAKE_LUA_CONFIG_H_
