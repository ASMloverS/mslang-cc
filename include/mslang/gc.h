#ifndef MSLANG_INCLUDE_MSLANG_GC_H_
#define MSLANG_INCLUDE_MSLANG_GC_H_

#include <mslang/state.h>

// Pushes obj onto the explicit root stack so it survives allocation-triggered collections. NULL is a valid placeholder.
// Any local object needed between allocating API calls must be rooted; arguments are rooted only for their call.
MS_API void msRootPush(MsState* L, MsObject* obj);

// Pops the most recently pushed root. Calls must pair with msRootPush in strict LIFO order.
MS_API void msRootPop(MsState* L);

// Disables threshold-triggered collection for one nesting level. Explicit collection remains available.
MS_API void msGCDisable(MsState* L);

// Re-enables one nesting level and collects on the outermost enable when the threshold has been reached.
MS_API void msGCEnable(MsState* L);

// Runs a full collection even while automatic collection is disabled. Only rooted and internally reachable objects
// survive; returned objects remain owned by L and must be rooted before further allocation.
MS_API void msGCCollect(MsState* L);

#endif  // MSLANG_INCLUDE_MSLANG_GC_H_
