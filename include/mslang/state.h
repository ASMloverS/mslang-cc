#ifndef MSLANG_INCLUDE_MSLANG_STATE_H_
#define MSLANG_INCLUDE_MSLANG_STATE_H_

#include <stdint.h>

#include <mslang/version.h>

typedef struct MsState MsState;
typedef struct MsObject MsObject;

// Result codes are stable within v0.1; new codes must be appended.
typedef enum {
  MS_OK = 0,
  MS_ERROR_RUNTIME,
  MS_ERROR_SYNTAX,
  MS_ERROR_OOM
} MsResult;

// Input-only runtime configuration. Non-positive thresholds select the internal default.
typedef struct {
  int64_t gcThresholdBytes;
} MsConfig;

// Creates a runtime state with default configuration. Returns NULL on allocation failure.
MS_API MsState* msNewState(void);

// Creates a runtime state using config when non-NULL. Non-positive fields select their defaults.
MS_API MsState* msNewStateWithConfig(const MsConfig* config);

// Releases L and all objects it owns. L may be NULL.
MS_API void msCloseState(MsState* L);

// Compiles and runs a NUL-terminated source string as chunk "<string>". Returns the first execution error.
MS_API MsResult msEvalString(MsState* L, const char* source);

// Reads, compiles, and runs path. File I/O and execution failures return MS_ERROR_RUNTIME with details in L.
MS_API MsResult msEvalFile(MsState* L, const char* path);

// Compiles and runs a NUL-terminated source string using chunkName in diagnostics. Both strings must be non-NULL.
MS_API MsResult msEvalStringAs(MsState* L, const char* source, const char* chunkName);

// Returns the named global, or nil when absent. Root the result before any subsequent allocation.
MS_API MsObject* msGetGlobal(MsState* L, const char* name);

// Creates or replaces a global. Arguments must be non-NULL; allocation failures are reported through L.
MS_API void msSetGlobal(MsState* L, const char* name, MsObject* value);

#endif  // MSLANG_INCLUDE_MSLANG_STATE_H_
