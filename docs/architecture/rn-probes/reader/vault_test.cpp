#include "vault.h"
#include <cassert>
int main() {
  using vault::session;
  const char *pass = "SAMPLECODE23";
  assert(session("save", pass, "fixture grant", "host") == "ok");
  assert(session("load", pass, "", "host") == "fixture grant");
  assert(session("load", "WRONGCODE234", "", "host").empty());
  assert(session("load", pass, "", "other").empty());
  FILE *f = fopen(vault::path, "r+b");
  assert(f);
  int c = fgetc(f);
  rewind(f);
  fputc(c ^ 1, f);
  fclose(f);
  assert(session("load", pass, "", "host").empty());
  assert(session("forget", "", "", "") == "ok");
  assert(session("exists", "", "", "").empty());
}
