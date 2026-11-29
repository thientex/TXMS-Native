#pragma once

#include "../Platform/DebugLog.hpp"

// Contract between the Framework and the game adapter in Main.cpp. Swapping Main.cpp swaps
// the game; nothing under Source/ changes. Later stages extend the declaration with
// libraries, hooks and patches (Part 12).
//
// Debug API for adapters: TXMS::Debug::Write exists only when TXMS_DEBUG_BUILD is 1, so an
// unguarded call fails the Production build instead of shipping (Part 18).
namespace TXMS::Adapter
{
struct Declaration
{
    const char *adapterName = nullptr;
};

void Declare(Declaration &declaration);
} // namespace TXMS::Adapter
