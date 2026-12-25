#pragma once

// Lets an empty member take no space. MSVC accepts the standard spelling but ignores it, to keep its ABI stable, and
// honors only its own.
#if defined(_MSC_VER)
#define SLOTMAP_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#define SLOTMAP_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif
