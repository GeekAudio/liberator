/* Parses an Annex B H.265 stream with video/nmx_hevc.h and prints, per NAL unit, the syntax elements it read (name = value), and after each
   picture its order count and reference picture set. Used by tools/test_hevc.py. Not shipped. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nmx_hevc.h"

static void tr(void *ctx, const char *name, int64_t v) { printf("%s = %lld\n", name, (long long)v); }

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    static struct nmx_hevc_vps vps[NMX_HEVC_MAX_VPS];
    static struct nmx_hevc_sps sps[NMX_HEVC_MAX_SPS];
    static struct nmx_hevc_pps pps[NMX_HEVC_MAX_PPS];
    struct nmx_hevc_state st;
    int trace = argc > 2, picno = 0, skipping = 0, pool = 0;
    long len, i; uint8_t *buf, *rb;

    fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
    buf = malloc(len + 4); rb = malloc(len + 4);
    if (fread(buf, 1, len, f) != (size_t)len) return 2;
    nmx_hevc_state_reset(&st);
    for (i = 0; i + 3 < len;) {
        long s, e;
        if (!(buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1)) { i++; continue; }
        s = i + 3; e = s;
        while (e + 2 < len && !(buf[e] == 0 && buf[e + 1] == 0 && (buf[e + 2] == 1 || buf[e + 2] == 0))) e++;
        if (e + 2 >= len) e = len;
        {
            uint8_t type = (buf[s] >> 1) & 63, layer = (uint8_t)(((buf[s] & 1) << 5) | (buf[s + 1] >> 3)), tid = (uint8_t)((buf[s + 1] & 7) - 1);
            uint32_t n = nmx_nal_unescape(buf + s + 2, (uint32_t)(e - s - 2), rb);
            int rc = 0;
            if (layer) { i = e; continue; }
            if (type == NMX_HEVC_VPS) {
                struct nmx_hevc_vps t; printf("NAL vps\n");
                rc = nmx_hevc_parse_vps(rb, n, &t, trace ? tr : 0, 0);
                if (!rc && t.id < NMX_HEVC_MAX_VPS) vps[t.id] = t;
            } else if (type == NMX_HEVC_SPS) {
                static struct nmx_hevc_sps t; printf("NAL sps\n");
                rc = nmx_hevc_parse_sps(rb, n, &t, trace ? tr : 0, 0);
                if (!rc) sps[t.id] = t;
            } else if (type == NMX_HEVC_PPS) {
                struct nmx_hevc_pps t; printf("NAL pps\n");
                rc = nmx_hevc_parse_pps(rb, n, sps, &t, trace ? tr : 0, 0);
                if (!rc) pps[t.id] = t;
            } else if (type == NMX_HEVC_EOS || type == NMX_HEVC_EOB) {
                st.first_picture = 1;
            } else if (type <= 9 || (type >= 16 && type <= 21)) {
                struct nmx_hevc_slice h;
                if (trace) printf("NAL slice\n");
                rc = nmx_hevc_parse_slice(rb, n, type, tid, sps, pps, &h, trace ? tr : 0, 0);
                if (!rc && h.first_slice_segment_in_pic) {
                    const struct nmx_hevc_sps *sp = &sps[pps[h.pps_id].sps_id];
                    int no_rasl = 0;
                    skipping = 0;
                    if (h.irap) { no_rasl = h.idr || (type >= 16 && type <= 18) || st.first_picture; st.no_rasl_output = no_rasl; }
                    if ((type == NMX_HEVC_RASL_N || type == NMX_HEVC_RASL_R) && st.no_rasl_output) {
                        skipping = 1;
                        printf("PIC %d type=%u skipped (RASL after a random access point)\n", picno++, type);
                    } else {
                        struct nmx_hevc_rpsout ro; int32_t poc; int slot, used = 0, j;
                        poc = nmx_hevc_poc(&st, sp, &h, h.irap && st.no_rasl_output);
                        nmx_hevc_rps_apply(&st, sp, &h, poc, h.irap && st.no_rasl_output, &ro);
                        for (j = 0; j < NMX_HEVC_MAX_DPB; j++) used += st.dpb[j].used;
                        slot = nmx_hevc_add(&st, pool++, poc);
                        printf("PIC %d type=%u idr=%d poc=%d before=%d after=%d lt=%d dpb=%d/%d missing=%d slot=%d\n", picno++, type, h.idr, poc, ro.n_before, ro.n_after, ro.n_lt,
                               used, sp->max_dec_pic_buffering_minus1[sp->max_sub_layers_minus1] + 1, ro.missing, slot);
                        st.first_picture = 0;
                    }
                }
            }
            if (rc) printf("ERR %d type %d\n", rc, type);
        }
        i = e;
    }
    return 0;
}
