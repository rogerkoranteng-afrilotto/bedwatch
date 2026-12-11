#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <ha/ham.h>
int main(int c, char**v){
  const char* n = c>1? v[1] : "bw-eye1-hb";
  printf("uid=%d gid=%d\n", getuid(), getgid());
  if (ham_connect(0) == -1) printf("ham_connect: %s\n", strerror(errno)); else printf("ham_connect: ok\n");
  errno=0; int r = ham_detach_name(0, n, 0); printf("ham_detach_name(%s) = %d %s\n", n, r, r? strerror(errno):"");
  ham_entity_t* e = ham_entity_handle(0, (char*)n, 0);
  printf("ham_entity_handle(%s): %s\n", n, e? "ok": strerror(errno));
  if (e) { errno=0; r = ham_detach_self(e, 0); printf("ham_detach_self(handle) = %d %s\n", r, r? strerror(errno):""); }
  return 0; }
