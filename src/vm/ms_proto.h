#ifndef MSLANG_SRC_VM_MS_PROTO_H_
#define MSLANG_SRC_VM_MS_PROTO_H_

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include <mslang/error.h>

#include "object/ms_object.h"
#include "vm/ms_opcode.h"
#include "vm/ms_upvalue.h"

// The name and source file fields are pointers only.
struct MsString;

struct MsTryBlock {
  uint32_t pcStart;        // protected range [pcStart, pcEnd)
  uint32_t pcEnd;
  uint32_t handlerPc;      // catch entry; MS_PROTO_PC_NONE if absent
  uint32_t finallyPc;      // finally entry; MS_PROTO_PC_NONE if absent
  uint16_t excSlot;        // active exception local; MS_NO_SLOT outside handlers
  uint16_t pendingSlot;    // exception awaiting propagation after finally
};

#define MS_PROTO_PC_NONE UINT32_MAX
#define MS_NO_SLOT 0xFFFFu

struct MsLineEntry {       // pc -> line map, sorted by pc, run-encoded
  uint32_t pc;             // first pc of this run
  uint32_t line;           // 1-based source line
};

struct MsProto {
  struct MsObjectHeader header; // internal MS_TYPE_PROTO; not linked into MsHeap
  int refcount;                 // parent constant pools, functions, and active evaluations
  uint64_t markGeneration;      // last GC generation that traversed this graph node
  uint32_t* code;           // instruction stream, msAlloc'd, codeLen entries
  struct MsObject** consts; // constant pool: numbers, strings, child protos
  int codeLen;
  int constsLen;
  int paramCount;           // parameter count
  int localCount;           // register window size (first paramCount slots hold args)
  int stackSize;            // max eval stack depth (computed at compile time)
  struct MsTryBlock* tryBlocks;  // exception table; NULL/0 until exceptions land (v0.2)
  int tryBlocksLen;
  struct MsLineEntry* lines;     // pc -> line map
  int linesLen;
  struct MsString* name;         // function name; "<main>" for module top level
  struct MsString* sourceFile;
  bool isAsync;
  bool hasVarArgs;
  bool hasKwArgs;
  struct MsString** paramNames;
  int defaultCount;
  struct MsUpvalueDesc* upvalueDescs;
  int upvalueCount;
};

struct MsProtoBuilder {
  struct MsProto proto;    // arrays grow to capacity; shrunk and detached by msProtoBuild
  int codeCap;
  int constsCap;
  int tryCap;
  int linesCap;
  uint32_t pendingLine;    // line registered for the next emit
  bool hasPendingLine;
  MsResult error;          // sticky first failure (MS_OK while healthy)
};

void msProtoBuilderInit(struct MsProtoBuilder* b);

// Frees builder-owned arrays and nested protos, then reinitializes the
// builder. Safe after a failed or successful build.
void msProtoBuilderDestroy(struct MsProtoBuilder* b);

// Emits one instruction with the pending line; returns its pc, or -1 (sticky
// MS_ERROR_OOM, or MS_ERROR_SYNTAX when sax is out of 24-bit range).
// MS_ASSERTs that op's declared format matches the emit variant used.
int msProtoEmitABC(struct MsProtoBuilder* b, MsOpCode op, uint8_t a, uint16_t bx);
int msProtoEmitSAx(struct MsProtoBuilder* b, MsOpCode op, int32_t sax);

// Registers the source line for subsequently emitted instructions.
void msProtoSetLine(struct MsProtoBuilder* b, uint32_t line);

// Rewrites the sAx operand of a previously emitted jump (back-patching).
// pc must address an MS_OPFMT_SAX instruction.
MsResult msProtoPatchSAx(struct MsProtoBuilder* b, int pc, int32_t sax);

// Adds a constant with state-free dedup: scalars and strings compare by value,
// dicts by identity, and lists recursively with those same rules. The type tag
// gate keeps int 1 and float 1.0 separate; signed zeroes keep their signs.
// Returns the pool index, or -1 (sticky MS_ERROR_OOM, or MS_ERROR_SYNTAX for a
// proto value or when the pool exceeds 65536 entries).
// value must be non-NULL; child protos must use msProtoAddProto.
int msProtoAddConst(struct MsProtoBuilder* b, struct MsObject* value);

// Adds a child proto without dedup. Success transfers ownership to b; on
// failure the caller still owns proto and must free it.
int msProtoAddProto(struct MsProtoBuilder* b, struct MsProto* proto);

// Returns the child proto at index, or NULL for a bad index/non-proto entry.
const struct MsProto* msProtoConstProto(const struct MsProto* proto, int index);

// Appends a complete exception table entry by value.
MsResult msProtoAddTryBlockEntry(struct MsProtoBuilder* b, const struct MsTryBlock* entry);

// Shrinks all arrays to exact length and hands the proto to *out (caller owns,
// frees with msProtoFree). Fails with the sticky error if any call failed, or
// with MS_ERROR_SYNTAX if codeLen == 0. On success the builder is left empty;
// on failure the caller still owns the builder and must destroy it.
MsResult msProtoBuild(struct MsProtoBuilder* b, struct MsProto** out);

// Retains a heap Proto shared by function objects and parent constant pools.
struct MsProto* msProtoRef(struct MsProto* proto);

// Releases one Proto reference. The last reference frees its arrays and the
// struct, releasing child Proto references but not GC-managed constants.
void msProtoFree(struct MsProto* proto);

// Binary-searches the line table; returns 0 when the table is empty.
uint32_t msProtoLineAt(const struct MsProto* proto, int pc);

// Disassembles the instruction stream and tables for debugging and tests.
// Constants print as "#k<index>" placeholders (no value rendering yet).
void msProtoDump(const struct MsProto* proto, FILE* out);

#endif  // MSLANG_SRC_VM_MS_PROTO_H_
