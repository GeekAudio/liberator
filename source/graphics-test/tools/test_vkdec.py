#!/usr/bin/env python3
"""Vulkan video decode below the GPU (video/nmx_vkmap.h): the parsed AV1 and VP9 headers become Vulkan's standard
structures field by field, and the reference bookkeeping picks the right pictures. Needs the Vulkan headers:
VK_INCLUDE=<dir holding vulkan/vulkan.h and vk_video/> (the build host has Mesa's include directory); skipped without.
  usage: test_vkdec.py [--old]     (--old: checks the revision before video/nmx_vkmap.h existed, which fails)
"""
import os, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "5f4db5d"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


C = r'''
#include <stdio.h>
#include <string.h>
#include "nmx_vkmap.h"
#include "nmx_vkctx.h"
static int fails;
#define ARM(name, cond) do { int ok_ = !!(cond); printf("%s %s\n", ok_ ? "ok  " : "FAIL", name); fails += !ok_; } while (0)
int main(void) {
    /* ---- AV1 sequence ---- */
    Av1Seq s; memset(&s, 0, sizeof s);
    s.profile = 0; s.bit_depth = 10; s.subsampling_x = s.subsampling_y = 1; s.color_range = 1; s.color_description_present = 1;
    s.color_primaries = 9; s.transfer_characteristics = 16; s.matrix_coefficients = 9; s.enable_order_hint = 1; s.order_hint_bits = 7;
    s.use_128x128_superblock = 0; s.enable_cdef = 1; s.enable_restoration = 1; s.film_grain_params_present = 1;
    s.max_frame_width_minus_1 = 3839; s.max_frame_height_minus_1 = 2159; s.frame_width_bits_minus_1 = 11; s.frame_height_bits_minus_1 = 11;
    struct nmx_vk_av1_seq vs; nmx_vk_av1_sequence(&s, &vs);
    ARM("av1 sequence: bit depth, subsampling, range and the BT.2020 PQ description reach the colour config",
        vs.color.BitDepth == 10 && vs.color.subsampling_x == 1 && vs.color.flags.color_range == 1 && vs.color.color_primaries == 9
        && vs.color.transfer_characteristics == 16 && vs.color.matrix_coefficients == 9 && vs.hdr.pColorConfig == &vs.color);
    ARM("av1 sequence: size limits, order hint bits minus one and the tool flags",
        vs.hdr.max_frame_width_minus_1 == 3839 && vs.hdr.max_frame_height_minus_1 == 2159 && vs.hdr.order_hint_bits_minus_1 == 6
        && vs.hdr.flags.enable_order_hint && vs.hdr.flags.enable_cdef && vs.hdr.flags.enable_restoration && vs.hdr.flags.film_grain_params_present
        && !vs.hdr.flags.use_128x128_superblock);
    ARM("av1 sequence: no timing info when the stream has none", vs.hdr.pTimingInfo == 0);

    /* ---- AV1 inter frame ---- */
    Av1Frame f; memset(&f, 0, sizeof f);
    f.frame_type = AV1_INTER_FRAME; f.show_frame = 1; f.order_hint = 41; f.primary_ref_frame = 2; f.refresh_frame_flags = 0x24;
    f.current_frame_id = 77; f.upscaled_width = 1920; f.frame_width = 1920; f.frame_height = 1080; f.render_width = 1920; f.render_height = 1080;
    f.interpolation_filter = AV1_SWITCHABLE; f.tx_mode = AV1_TX_MODE_SELECT; f.reference_select = 1; f.skip_mode_present = 1; f.skip_mode_frame[0] = 1; f.skip_mode_frame[1] = 5;
    f.use_superres = 1; f.superres_denom = 12; f.delta_q_present = 1; f.delta_q_res = 2; f.delta_lf_present = 1; f.delta_lf_res = 1; f.delta_lf_multi = 1;
    for (int i = 0; i < 7; i++) f.ref_frame_idx[i] = 7 - i;
    for (int i = 0; i < 8; i++) { f.order_hints[i] = 30 + i; f.ref_frame_sign_bias[i] = (i == 5 || i == 7); }
    f.tile_cols = 2; f.tile_rows = 1; f.uniform_tile_spacing = 1; f.context_update_tile_id = 1; f.tile_size_bytes = 4;
    f.mi_col_starts[0] = 0; f.mi_col_starts[1] = 256; f.mi_col_starts[2] = 480; f.mi_row_starts[0] = 0; f.mi_row_starts[1] = 270;
    f.base_q_idx = 120; f.delta_q_y_dc = -3; f.delta_q_u_dc = 2; f.using_qmatrix = 1; f.qm_y = 5; f.qm_u = 6; f.qm_v = 7;
    f.seg_enabled = 1; f.seg_update_map = 1; f.seg_feature_enabled[3][0] = 1; f.seg_feature_enabled[3][5] = 1; f.seg_feature_data[3][5] = -12;
    f.lf_level[0] = 10; f.lf_level[1] = 11; f.lf_level[2] = 12; f.lf_level[3] = 13; f.lf_sharpness = 3; f.lf_delta_enabled = 1; f.lf_delta_update = 1;
    f.lf_ref_deltas[0] = 1; f.lf_ref_deltas[4] = -1; f.lf_mode_deltas[1] = 2;
    f.cdef_damping = 5; f.cdef_bits = 2; f.cdef_y_pri[1] = 7; f.cdef_y_sec[1] = 4; f.cdef_uv_pri[2] = 9; f.cdef_uv_sec[3] = 2;
    f.lr_type[0] = AV1_RESTORE_SWITCHABLE; f.lr_type[1] = AV1_RESTORE_NONE; f.lr_type[2] = AV1_RESTORE_WIENER; f.uses_lr = 1; f.lr_size[0] = 256; f.lr_size[2] = 64;
    f.gm_type[2] = AV1_ROTZOOM; f.gm_params[2][0] = 100; f.gm_params[2][5] = -9;
    f.fg.apply_grain = 1; f.fg.grain_seed = 1234; f.fg.num_y_points = 3; f.fg.point_y_value[2] = 200; f.fg.ar_coeff_lag = 2; f.fg.ar_coeffs_y_plus_128[23] = 130;
    f.fg.cb_offset = 300; f.fg.overlap_flag = 1; f.interpolation_filter = AV1_SWITCHABLE;
    int ids[8] = { 10, 11, 12, 13, 14, 15, 16, 17 };
    static struct nmx_vk_av1_pic p; nmx_vk_av1_picture(&s, &f, ids, &p);
    ARM("av1 picture: frame type, order hint, primary ref, refresh flags and frame id",
        p.std.frame_type == STD_VIDEO_AV1_FRAME_TYPE_INTER && p.std.OrderHint == 41 && p.std.primary_ref_frame == 2 && p.std.refresh_frame_flags == 0x24 && p.std.current_frame_id == 77);
    ARM("av1 picture: a switchable interpolation filter sets is_filter_switchable and keeps the code",
        p.std.flags.is_filter_switchable == 1 && p.std.interpolation_filter == STD_VIDEO_AV1_INTERPOLATION_FILTER_SWITCHABLE);
    ARM("av1 picture: superres 12 is coded_denom 3 (denominator minus 9)", p.std.flags.use_superres && p.std.coded_denom == 3);
    ARM("av1 picture: render size equal to the frame size is not flagged different", p.std.flags.render_and_frame_size_different == 0);
    ARM("av1 picture: tx mode, reference select, skip mode and its frames, delta q and lf resolutions",
        p.std.TxMode == STD_VIDEO_AV1_TX_MODE_SELECT && p.std.flags.reference_select && p.std.flags.skip_mode_present && p.std.SkipModeFrame[0] == 1
        && p.std.SkipModeFrame[1] == 5 && p.std.delta_q_res == 2 && p.std.delta_lf_res == 1 && p.std.flags.delta_lf_multi);
    ARM("av1 picture: order hints are indexed by reference name", p.std.OrderHints[1] == 31 && p.std.OrderHints[7] == 37);
    ARM("av1 picture: the expected frame id of reference name i+1 is that of reference slot ref_frame_idx[i]",
        p.std.expectedFrameId[0] == 17 && p.std.expectedFrameId[6] == 11);
    ARM("av1 picture: tile counts, context update tile and size of the tile size field minus one",
        p.tile.TileCols == 2 && p.tile.TileRows == 1 && p.tile.context_update_tile_id == 1 && p.tile.tile_size_bytes_minus_1 == 3 && p.tile.flags.uniform_tile_spacing_flag);
    ARM("av1 picture: tile starts and the superblock counts of 16-unit superblocks (256 units = 16 sbs, 224 units = 14 sbs, 270 rows = 17 sbs)",
        p.mi_col_starts[1] == 256 && p.mi_col_starts[2] == 480 && p.width_in_sbs_m1[0] == 15 && p.width_in_sbs_m1[1] == 13 && p.height_in_sbs_m1[0] == 16
        && p.tile.pMiColStarts == p.mi_col_starts && p.tile.pWidthInSbsMinus1 == p.width_in_sbs_m1);
    ARM("av1 picture: quantisation indices, deltas and matrix levels",
        p.quant.base_q_idx == 120 && p.quant.DeltaQYDc == -3 && p.quant.DeltaQUDc == 2 && p.quant.flags.using_qmatrix && p.quant.qm_y == 5 && p.quant.qm_u == 6 && p.quant.qm_v == 7);
    ARM("av1 picture: segmentation features become a bit mask per segment with their data",
        p.seg.FeatureEnabled[3] == 0x21 && p.seg.FeatureData[3][5] == -12 && p.seg.FeatureEnabled[0] == 0 && p.std.flags.segmentation_enabled && p.std.flags.segmentation_update_map);
    ARM("av1 picture: loop filter levels, sharpness and deltas; a delta update marks every delta updated",
        p.lf.loop_filter_level[3] == 13 && p.lf.loop_filter_sharpness == 3 && p.lf.loop_filter_ref_deltas[4] == -1 && p.lf.loop_filter_mode_deltas[1] == 2
        && p.lf.flags.loop_filter_delta_enabled && p.lf.update_ref_delta == 0xff && p.lf.update_mode_delta == 3);
    ARM("av1 picture: cdef damping minus 3, bits and the strengths (a secondary strength of 4 stays 4)",
        p.cdef.cdef_damping_minus_3 == 2 && p.cdef.cdef_bits == 2 && p.cdef.cdef_y_pri_strength[1] == 7 && p.cdef.cdef_y_sec_strength[1] == 4 && p.cdef.cdef_uv_pri_strength[2] == 9);
    ARM("av1 picture: restoration types, UsesLr, chroma restoration, and sizes as log2 minus 5 (256 -> 3, 64 -> 1, none -> 0)",
        p.lr.FrameRestorationType[0] == STD_VIDEO_AV1_FRAME_RESTORATION_TYPE_SWITCHABLE && p.lr.FrameRestorationType[2] == STD_VIDEO_AV1_FRAME_RESTORATION_TYPE_WIENER
        && p.std.flags.UsesLr && p.std.flags.usesChromaLr && p.lr.LoopRestorationSize[0] == 3 && p.lr.LoopRestorationSize[2] == 1 && p.lr.LoopRestorationSize[1] == 0);
    ARM("av1 picture: global motion type and parameters per reference name", p.gm.GmType[2] == AV1_ROTZOOM && p.gm.gm_params[2][0] == 100 && p.gm.gm_params[2][5] == -9);
    ARM("av1 picture: film grain is passed when applied, with seed, points, coefficients and offsets",
        p.std.pFilmGrain == &p.fg && p.fg.grain_seed == 1234 && p.fg.num_y_points == 3 && p.fg.point_y_value[2] == 200 && p.fg.ar_coeff_lag == 2
        && p.fg.ar_coeffs_y_plus_128[23] == (int8_t)130 && p.fg.cb_offset == 300 && p.fg.flags.overlap_flag && p.std.flags.apply_grain);
    f.fg.apply_grain = 0; nmx_vk_av1_picture(&s, &f, ids, &p);
    ARM("av1 picture: no film grain structure when the frame does not apply grain", p.std.pFilmGrain == 0 && !p.std.flags.apply_grain);
    Av1Frame g = f; g.render_width = 1280; nmx_vk_av1_picture(&s, &g, 0, &p);
    ARM("av1 picture: a render size that differs from the frame size is flagged; without frame ids the expected ids are 0",
        p.std.flags.render_and_frame_size_different == 1 && p.std.expectedFrameId[0] == 0);
    Av1Seq s128 = s; s128.use_128x128_superblock = 1; nmx_vk_av1_picture(&s128, &f, ids, &p);
    ARM("av1 picture: with 128x128 superblocks (32 units) the same tiles are fewer superblocks (256 -> 8, 224 -> 7)", p.width_in_sbs_m1[0] == 7 && p.width_in_sbs_m1[1] == 6);

    StdVideoDecodeAV1ReferenceInfo r; nmx_vk_av1_reference(&f, &r);
    ARM("av1 reference: frame type, order hint, saved order hints, sign bias mask (names 5 and 7 -> 0xa0) and flags",
        r.frame_type == 1 && r.OrderHint == 41 && r.SavedOrderHints[7] == 37 && r.RefFrameSignBias == 0xa0 && r.flags.segmentation_enabled);
    { Av1Tile t[2] = { { 10, 100, 0, 0 }, { 110, 50, 0, 1 } }; uint32_t o[2], z[2]; nmx_vk_av1_tiles(t, 2, 64, o, z);
      ARM("av1 tiles: offsets are the tile group's position in the buffer plus the tile's, sizes as parsed", o[0] == 74 && o[1] == 174 && z[0] == 100 && z[1] == 50); }

    /* ---- VP9 ---- */
    struct nmx_vp9_hdr h; memset(&h, 0, sizeof h);
    h.profile = 2; h.frame_type = 1; h.show_frame = 1; h.refresh_frame_flags = 0x81; h.sign_bias[1] = 1; h.sign_bias[2] = 1; h.interp_filter = 4; h.base_q_idx = 90;
    h.delta_q_y_dc = -2; h.tile_cols_log2 = 2; h.tile_rows_log2 = 1; h.bit_depth = 10; h.color_space = 2; h.color_range = 1; h.subsampling_x = h.subsampling_y = 1;
    h.loop_filter_level = 17; h.loop_filter_sharpness = 2; h.segmentation_enabled = 1; h.frame_context_idx = 3; h.error_resilient = 1; h.ref_frame_idx[0] = 6; h.ref_frame_idx[1] = 0; h.ref_frame_idx[2] = 3;
    static struct nmx_vk_vp9_pic v; nmx_vk_vp9_picture(&h, 0, 0, 0, &v);
    ARM("vp9 picture: profile, frame type (non-key), refresh flags, context index and the flags",
        v.std.profile == STD_VIDEO_VP9_PROFILE_2 && v.std.frame_type == STD_VIDEO_VP9_FRAME_TYPE_NON_KEY && v.std.refresh_frame_flags == 0x81 && v.std.frame_context_idx == 3
        && v.std.flags.error_resilient_mode && v.std.flags.show_frame && v.std.flags.segmentation_enabled);
    ARM("vp9 picture: sign bias of golden and altref (reference names 2 and 3) is the mask 0xc; the interpolation filter and quantiser reach it",
        v.std.ref_frame_sign_bias_mask == 0xc && v.std.interpolation_filter == STD_VIDEO_VP9_INTERPOLATION_FILTER_SWITCHABLE && v.std.base_q_idx == 90 && v.std.delta_q_y_dc == -2
        && v.std.tile_cols_log2 == 2 && v.std.tile_rows_log2 == 1);
    ARM("vp9 picture: colour config 10 bit, 4:2:0, BT.709, full range; loop filter level and sharpness; default deltas 1, 0, -1, -1",
        v.color.BitDepth == 10 && v.color.color_space == STD_VIDEO_VP9_COLOR_SPACE_BT_709 && v.color.flags.color_range && v.lf.loop_filter_level == 17 && v.lf.loop_filter_sharpness == 2
        && v.lf.loop_filter_ref_deltas[0] == 1 && v.lf.loop_filter_ref_deltas[2] == -1 && v.lf.loop_filter_ref_deltas[3] == -1 && v.std.pSegmentation == &v.seg);
    { int8_t rd[4] = { 5, 6, 7, 8 }, md[2] = { 3, 4 }; nmx_vk_vp9_picture(&h, rd, md, 0, &v);
      ARM("vp9 picture: deltas read from the stream replace the defaults", v.lf.loop_filter_ref_deltas[3] == 8 && v.lf.loop_filter_mode_deltas[1] == 4); }
    h.frame_type = 0; h.segmentation_enabled = 0; nmx_vk_vp9_picture(&h, 0, 0, 0, &v);
    ARM("vp9 picture: a key frame, and no segmentation structure when segmentation is off", v.std.frame_type == STD_VIDEO_VP9_FRAME_TYPE_KEY && v.std.pSegmentation == 0);

    /* ---- reference bookkeeping ---- */
    struct nmx_dpb d; int dist[NMX_DPB_POOL]; int32_t names[7]; nmx_dpb_reset(&d);
    int c0 = nmx_dpb_begin(&d);
    ARM("dpb: the first picture goes to pool image 0", c0 == 0);
    nmx_dpb_finish(&d, 0xff);
    ARM("dpb: a key frame refreshing all eight slots points them all at image 0", d.ref[0] == 0 && d.ref[7] == 0);
    int c1 = nmx_dpb_begin(&d);
    ARM("dpb: the next picture does not overwrite a referenced image", c1 == 1);
    Av1Frame inter; memset(&inter, 0, sizeof inter); for (int i = 0; i < 7; i++) inter.ref_frame_idx[i] = i;
    ARM("dpb: an inter frame referencing slots that all hold image 0 reads one distinct picture, in every name",
        nmx_dpb_av1_names(&d, &inter, names, dist) == 1 && names[0] == 0 && names[6] == 0);
    nmx_dpb_finish(&d, 0x04);
    ARM("dpb: refreshing slot 2 alone moves only that slot to the new image", d.ref[2] == 1 && d.ref[1] == 0 && d.ref[3] == 0);
    int c2 = nmx_dpb_begin(&d); nmx_dpb_finish(&d, 0xfb);
    ARM("dpb: refreshing slots 0,1,3..7 leaves slot 2 on image 1 and the rest on image 2", c2 == 2 && d.ref[2] == 1 && d.ref[0] == 2 && d.ref[7] == 2);
    ARM("dpb: image 0 is no longer referenced by any slot and is the next free image", nmx_dpb_begin(&d) == 0);
    nmx_dpb_abort(&d);
    ARM("dpb: an aborted decode changes nothing", d.ref[2] == 1 && d.ref[0] == 2 && d.cur == -1);
    ARM("dpb: an inter frame's names point at the pictures its slots hold",
        (inter.ref_frame_idx[0] = 2, nmx_dpb_av1_names(&d, &inter, names, dist) == 2 && names[0] == 1 && names[1] == 2));
    struct nmx_dpb e; nmx_dpb_reset(&e);
    ARM("dpb: an inter frame that names an empty slot is refused (-1)", nmx_dpb_av1_names(&e, &inter, names, dist) == -1);
    inter.frame_is_intra = 1;
    ARM("dpb: an intra frame references nothing", nmx_dpb_av1_names(&e, &inter, names, dist) == 0 && names[0] == -1);
    { struct nmx_vp9_hdr k; memset(&k, 0, sizeof k); k.frame_type = 1; k.ref_frame_idx[0] = 2; k.ref_frame_idx[1] = 0; k.ref_frame_idx[2] = 2; int32_t vn[3];
      ARM("dpb: vp9 names LAST, GOLDEN, ALTREF come from ref_frame_idx[0..2]; two names on one slot are one distinct picture",
          nmx_dpb_av1_names(&d, &inter, names, dist) >= 0 && nmx_dpb_vp9_names(&d, &k, vn, dist) == 2 && vn[0] == 1 && vn[1] == 2 && vn[2] == 1);
      k.frame_type = 0; ARM("dpb: a vp9 key frame references nothing", nmx_dpb_vp9_names(&d, &k, vn, dist) == 0); }
    {   /* queue families */
        VkQueueFamilyProperties q[4]; uint32_t dec = 99, cp = 99; memset(q, 0, sizeof q);
        q[0].queueFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT; q[0].queueCount = 1;
        q[1].queueFlags = VK_QUEUE_VIDEO_DECODE_BIT_KHR; q[1].queueCount = 2;
        q[2].queueFlags = VK_QUEUE_TRANSFER_BIT; q[2].queueCount = 1;
        ARM("queues: a decode-only family decodes, and the first family that can copy copies",
            nmx_vk_pick_queues(q, 3, &dec, &cp) == 0 && dec == 1 && cp == 0);
        q[1].queueFlags |= VK_QUEUE_TRANSFER_BIT;
        ARM("queues: a decode family that can also copy does both (no hand-over between families)", nmx_vk_pick_queues(q, 3, &dec, &cp) == 0 && dec == 1 && cp == 1);
        ARM("queues: no decode family is refused", nmx_vk_pick_queues(q, 1, &dec, &cp) == -1);
        q[1].queueFlags = VK_QUEUE_VIDEO_DECODE_BIT_KHR; q[0].queueCount = 0; q[2].queueCount = 0;
        ARM("queues: a decode family with nothing that can copy is refused", nmx_vk_pick_queues(q, 3, &dec, &cp) == -1);
        q[1].queueCount = 0; q[0].queueCount = 1;
        ARM("queues: a decode family with no queues does not count", nmx_vk_pick_queues(q, 2, &dec, &cp) == -1);
    }
    printf(fails ? "FAILED %d\n" : "PASS all arms\n", fails);
    return fails != 0;
}
'''


def main():
    old = "--old" in sys.argv
    if old:
        r = subprocess.run(["git", "-C", str(ROOT), "cat-file", "-e", f"{BEFORE}:video/nmx_vkmap.h"], capture_output=True)
        check("the Vulkan mapping and reference bookkeeping exist (video/nmx_vkmap.h)", r.returncode == 0)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    vk = os.environ.get("VK_INCLUDE", "")
    if not vk or not (pathlib.Path(vk) / "vulkan/vulkan.h").exists():
        print("SKIP: set VK_INCLUDE to a directory with vulkan/vulkan.h and vk_video/ (the build host has Mesa's)")
        sys.exit(0)
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        (d / "t.c").write_text(C)
        r = subprocess.run(["cc", "-O1", "-Wall", "-Wno-unused-value", f"-I{ROOT / 'video'}", f"-I{vk}", str(d / "t.c"), "-o", str(d / "t")],
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-1500:]); sys.exit(1)
        o = subprocess.run([str(d / "t")], capture_output=True, text=True)
        print(o.stdout, end="")
        sys.exit(o.returncode)


main()
