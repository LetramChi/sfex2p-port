/* Identity of the port's savestates and replays. psxrecomp computes it from the
 * content of its sources, so it changed on removing one even if the game ran
 * the same. Here the one the saved files already have is fixed: change it (the 64
 * digits and PSX_EXECUTION_COOKIE = the first 8) ONLY if an old state really
 * stops working. */
#pragma once
#define PSX_EXECUTION_ENHANCED 1
#define PSX_EXECUTION_NAME "ENHANCED"
#define PSX_EXECUTION_ID "7aa7305a4ea2fb398c58d16892b677f575378a8c780bac3e018586274eddb795"
#define PSX_EXECUTION_COOKIE 0x7aa7305au
