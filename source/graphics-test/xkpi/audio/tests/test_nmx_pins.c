/*
 * test_nmx_pins: the per-board pin table and the resource lookup hdaa calls (nmx_pins.c).
 * cc -O1 -Wall -I.. test_nmx_pins.c ../nmx_pins.c -o t && ./t
 * -DNMX_PINS_OLD answers every lookup with "no such key", as the compat layer did before the table, and must FAIL the
 * arms that expect a board's pins: that is the negative control.
 */
#include <stdio.h>
#include <string.h>
#include "nmx_pins.h"

#ifdef NMX_PINS_OLD
#define nmx_pins_resource(k, r) (((void)(k), (void)(r), 2))
#endif

static int fails;
static void arm(const char *name, int ok, const char *detail)
{
    printf("%s  %s%s%s\n", ok ? "ok  " : "FAIL", name, detail ? " - " : "", detail ? detail : "");
    fails += !ok;
}

int main(void)
{
    const char *r = "";
    char d[96];
    int rc;

    nmx_pins_set_layout(88);
    rc = nmx_pins_resource("cad283906408.nid18.config", &r);
    snprintf(d, sizeof d, "rc %d, %s", rc, rc ? "-" : r);
    arm("a board's pin is answered for its codec, layout and node (MSI Z390 Carbon, layout 88, nid 18)",
        rc == 0 && !strcmp(r, "0x4007c500"), d);
    rc = nmx_pins_resource("cad283906408.nid18.config", &r);
    arm("asking again gives the same answer", rc == 0 && !strcmp(r, "0x4007c500"), 0);

    nmx_pins_set_layout(0);
    rc = nmx_pins_resource("cad283906408.nid18.config", &r);
    arm("with no layout-id hdaa keeps its generic behaviour", rc != 0, 0);
    nmx_pins_set_layout(89);
    rc = nmx_pins_resource("cad283906408.nid18.config", &r);
    arm("a layout the table lacks for that codec is not answered", rc != 0, 0);
    nmx_pins_set_layout(88);
    rc = nmx_pins_resource("cad283906408.nid99.config", &r);
    arm("a node the board does not list is not answered", rc != 0, 0);
    rc = nmx_pins_resource("cad4276869206.nid18.config", &r);
    arm("another codec (an NVIDIA HDMI codec) is not answered", rc != 0, 0);
    rc = nmx_pins_resource("gpio_config", &r);
    arm("other resource keys are not answered", rc != 0, 0);
    rc = nmx_pins_resource("cad283906408.nid18.configx", &r);
    arm("a key with trailing text is not answered", rc != 0, 0);
    uint32_t c = 0;
    arm("the lookup finds the first row of the sorted table", nmx_pins_lookup(0x10134206u, 32, 16, &c) == 1 && c == 0x004be060u, 0);

    printf("%d failed\n", fails);
    return fails != 0;
}
