#include "Source/Adapter/Adapter.hpp"

// Fixture adapter for stage A. It declares only what the bootstrap needs; game libraries,
// hooks and patches are added here in later stages without touching the Framework.
void TXMS::Adapter::Declare(Declaration &declaration)
{
    declaration.adapterName = "FixtureGame";

#if TXMS_DEBUG_BUILD
    TXMS::Debug::Write("adapter declared name=%s", declaration.adapterName);
#endif
}
