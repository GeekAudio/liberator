#include <stdio.h>
#include "rtww_kept_key.h"
static int bad = 0;
static void arm(const char *name, int ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", name); if (!ok) bad++; }
int main(void) {
	struct rtww_kept_key k; const uint8_t home[] = "home", cafe[] = "cafe", home2[] = "homE";
	rtww_kept_key_fresh(&k, 0);
	arm("nothing kept: no key for any network", !rtww_kept_key_for(&k, home, 4, 64));
	rtww_kept_key_fresh(&k, 32);
	arm("a fresh key goes to the first network joined", rtww_kept_key_for(&k, home, 4, 64) && k.bound);
	arm("the same network gets it again (a reconnect)", rtww_kept_key_for(&k, home, 4, 64));
	arm("another network never gets it", !rtww_kept_key_for(&k, cafe, 4, 64));
	arm("a name that differs in one letter never gets it", !rtww_kept_key_for(&k, home2, 4, 64));
	arm("a longer name with the same start never gets it", !rtww_kept_key_for(&k, (const uint8_t *)"home-guest", 10, 64));
	arm("after another network asked, the first still gets it", rtww_kept_key_for(&k, home, 4, 64));
	rtww_kept_key_fresh(&k, 32);
	arm("a join with an empty name gets no key and does not take the key's name", !rtww_kept_key_for(&k, home, 0, 64) && !k.bound);
	arm("a name longer than 32 gets no key", !rtww_kept_key_for(&k, home, 33, 64) && !k.bound);
	rtww_kept_key_fresh(&k, 65);
	arm("a kept length over the limit is no key", !rtww_kept_key_for(&k, home, 4, 64));
	rtww_kept_key_fresh(&k, 32); rtww_kept_key_for(&k, home, 4, 64); rtww_kept_key_fresh(&k, 0);
	arm("forgotten (power off): the old network gets nothing either", !rtww_kept_key_for(&k, home, 4, 64));
	printf("%d failed\n", bad); return bad != 0;
}
