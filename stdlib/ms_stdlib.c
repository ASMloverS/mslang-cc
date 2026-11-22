#include "stdlib/ms_stdlib.h"

#include "stdlib/fmt/ms_mod_fmt.h"

MsResult msStdlibRegisterAll(MsState* L) {
  return msFmtRegister(L);
}
