#include "stdlib/ms_stdlib.h"

#include "stdlib/fmt/ms_mod_fmt.h"
#include "stdlib/strings/ms_mod_strings.h"

MsResult msStdlibRegisterAll(MsState* L) {
  MsResult result = msFmtRegister(L);
  if (result != MS_OK) {
    return result;
  }
  return msStringsRegister(L);
}
