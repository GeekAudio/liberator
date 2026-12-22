# ASoC-lite runtime TODO: declared on purpose, not stubbed

The syntax census lets a few calls compile as no-op inline functions (runtime PM, debugfs). The calls below are different: they reach hardware or
firmware properties, so the overlay only DECLARES them. The link census keeps reporting them as missing until a runtime provides them.

| symbol | Linux 7.3 | what it must do on the port | used by |
|---|---|---|---|
| amd_smn_read(u16 node, u32 address, u32 *value) | arch/x86/include/asm/amd/node.h | read a register of the AMD System Management Network through the host bridge of the node (PCI config index/data pair on the root complex, serialised); returns 0 or -errno | sound/soc/sof/amd/acp.c (smn_read_register polling the mailbox), acp7x.c |
| amd_smn_write(u16 node, u32 address, u32 value) | same | the same path, write | sound/soc/sof/amd/acp.c (MP0_C2PMSG_114/73 mailbox registers) |
| acpi_dev_get_property(adev, name, type, &obj) | include/linux/acpi.h | read a named _DSD device property from the ACPI node (here "acp-sof-signed-firmware-image", "acp-sof-post_fw_run_delay") and return its acpi_object | sound/soc/sof/amd/acp.c:1124, acp7x.c:164,168 |

Declared in: tools/census/asoc-lite/include/asm/amd/node.h and nmx_asoc_post.h (item 12). `pm_request_resume` is a no-op stub like the other
runtime-PM calls: with no runtime PM in the census there is nothing to resume.

## Declared only: what the ASoC core files call (tools/census/asoc-lite/include/nmx_kapi.h)

These have the Linux 7.3 signature and no body, so the link census lists each as missing. Which of them a Mac port needs at all is a decision per
group, not an assumption:
- devicetree (of_property_*, of_parse_phandle*, of_get_property, of_node_put, of_graph_get_port_parent, of_count_phandle_with_args): on a Mac
  with ACPI/PCI audio only the paths soc-core takes when a device node exists matter; a runtime can answer "no node" for all of them.
- clock and regulator (devm_clk_get, clk_*, devm_regulator_get, regulator_*), pinctrl (devm_pinctrl_get, pinctrl_*): same, "not present" answers.
- device links (device_link_add/del), device_add_groups, dev_get_regmap.
- iov_iter (iov_iter_kvec, import_ubuf, copy_to_iter, copy_from_iter): the read()/write() path of PCM and compress; needs a real copy loop.
- alloc_pages_exact, free_pages_exact, remap_vmalloc_range: DMA buffer allocation and mmap of it.
- async_schedule_domain, async_synchronize_full_domain: soc-core's delayed card instantiation.
- Census-only inline stand-ins, NOT behaviour: imajor/iminor/stream_open (VFS), request_module (always -ENOENT), atomic_inc_unless_negative (macro, not atomic as written),
  DEFINE_SHOW_ATTRIBUTE (names only), isalnum.
