/* Stand-ins for the dispnv04 sources the port leaves out (dfp.c, tvnv04.c, tvnv17.c, tvmodesnv17.c): pre-NV50 TV-out and
 * external TMDS encoders that need drm_i2c_encoder with sil164 / ch7006. Kepler, Maxwell and Pascal display through dispnv50, so
 * the kept nv04 display code (disp.c, crtc.c, dac.c) and nouveau_bios.c can call these and get "no such encoder".
 * Prototypes are dispnv04/disp.h's. The link census lists any other symbol the excluded files used to supply. */
#include <linux/errno.h>
/* nvkm/core/option.h (upstream, reached through disp.h) narrows a size_t to int in a static inline */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wshorten-64-to-32"
#include "dispnv04/disp.h"
#pragma clang diagnostic pop

int nv04_dfp_create(struct drm_connector *connector, struct dcb_output *entry) { return -ENODEV; }
int nv04_dfp_get_bound_head(struct drm_device *dev, struct dcb_output *dcbent) { return -1; }
void nv04_dfp_bind_head(struct drm_device *dev, struct dcb_output *dcbent, int head, bool dl) { }
void nv04_dfp_disable(struct drm_device *dev, int head) { }
void nv04_dfp_update_fp_control(struct drm_encoder *encoder, int mode) { }
int nv04_tv_identify(struct drm_device *dev, int i2c_index) { return -ENODEV; }
int nv04_tv_create(struct drm_connector *connector, struct dcb_output *entry) { return -ENODEV; }
int nv17_tv_create(struct drm_connector *connector, struct dcb_output *entry) { return -ENODEV; }
