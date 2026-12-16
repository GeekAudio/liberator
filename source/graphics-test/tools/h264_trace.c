/* Parses an Annex B H.264 stream with video/nmx_h264.h and prints, per NAL unit, the syntax elements it read (name = value), plus the picture
   order counts and reference frames after each picture. Used by tools/test_h264.py. Not shipped. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nmx_h264.h"

static void tr(void *ctx, const char *name, int64_t v) { printf("%s = %lld\n", name, (long long)v); }

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    static struct nmx_h264_sps sps[NMX_H264_MAX_SPS];
    static struct nmx_h264_pps pps[NMX_H264_MAX_PPS];
    struct nmx_h264_state st;
    struct nmx_h264_slice h, last;
    int have_last = 0, pool = 0, picno = 0, trace = argc > 2;
    long len; uint8_t *buf, *rb;
    long i;

    fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
    buf = malloc(len + 4); rb = malloc(len + 4);
    if (fread(buf, 1, len, f) != (size_t)len) return 2;
    nmx_h264_state_reset(&st);
    memset(sps, 0, sizeof sps); memset(pps, 0, sizeof pps);
    for (i = 0; i + 3 < len;) {
        long s, e;
        if (!(buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1)) { i++; continue; }
        s = i + 3;
        e = s;
        while (e + 2 < len && !(buf[e] == 0 && buf[e + 1] == 0 && (buf[e + 2] == 1 || buf[e + 2] == 0))) e++;
        if (e + 2 >= len) e = len;
        {
            uint8_t type = buf[s] & 31, ref_idc = (buf[s] >> 5) & 3;
            uint32_t n = nmx_nal_unescape(buf + s + 1, (uint32_t)(e - s - 1), rb);
            int rc = 0;
            if (type == 7) {
                struct nmx_h264_sps t;
                printf("NAL sps\n");
                rc = nmx_h264_parse_sps(rb, n, &t, trace ? tr : 0, 0);
                if (!rc) sps[t.id] = t;
            } else if (type == 8) {
                struct nmx_h264_pps t;
                printf("NAL pps\n");
                rc = nmx_h264_parse_pps(rb, n, sps, &t, trace ? tr : 0, 0);
                if (!rc) pps[t.id] = t;
            } else if (type == 1 || type == 5) {
                if (trace) printf("NAL slice\n");
                rc = nmx_h264_parse_slice(rb, n, ref_idc, type, sps, pps, &h, trace ? tr : 0, 0);
                if (!rc && h.redundant_pic_cnt == 0) {
                    const struct nmx_h264_sps *sp = &sps[pps[h.pps_id].sps_id];
                    if (!have_last || nmx_h264_new_picture(&last, &h, sp)) {
                        struct nmx_h264_ref cur;
                        int32_t poc[2];
                        int shorts, longs;
                        memset(&cur, 0, sizeof cur);
                        nmx_h264_poc(&st, sp, &h, poc);
                        cur.frame_num = h.frame_num; cur.poc[0] = poc[0]; cur.poc[1] = poc[1]; cur.pool = pool++;
                        rc = nmx_h264_mark(&st, sp, &h, &cur);
                        nmx_h264_count_refs(&st, &shorts, &longs);
                        printf("PIC %d idr=%d ref=%d frame_num=%u poc=%d,%d refs=%d/%d long=%d rc=%d\n", picno++, h.idr, h.nal_ref_idc != 0, h.frame_num, poc[0], poc[1], shorts + longs, sp->max_num_ref_frames, longs, rc);
                    }
                    last = h; have_last = 1;
                }
            }
            if (rc && (type == 7 || type == 8 || type == 1 || type == 5)) printf("ERR %d type %d\n", rc, type);
        }
        i = e;
    }
    return 0;
}
