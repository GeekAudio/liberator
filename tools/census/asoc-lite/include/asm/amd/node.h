/* ASoC-lite overlay: Linux 7.x arch/x86/include/asm/amd/node.h, the AMD System Management Network (SMN) accessors the SOF AMD ACP code uses
 * to talk to the host bridge. Only DECLARED, never stubbed: on the real machine this is an index/data pair in PCI config space of the root
 * complex, so the link census must keep reporting amd_smn_read / amd_smn_write as missing until a runtime implements them (see
 * docs/asoc-lite-runtime-todo.md). Signatures as in 7.3. */
#ifndef NMX_ASM_AMD_NODE_H
#define NMX_ASM_AMD_NODE_H
#include <linux/types.h>
int amd_smn_read(u16 node, u32 address, u32 *value);
int amd_smn_write(u16 node, u32 address, u32 value);

/* helper for use with read_poll_timeout (in 7.3's node.h itself): the register value, or a negative errno */
static inline int smn_read_register(u32 reg)
{
	u32 data;
	int rc = amd_smn_read(0, reg, &data);

	if (rc)
		return rc;
	return (int)data;
}
#endif
