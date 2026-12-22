#!/usr/bin/env python3
"""test_fork_nmx_kext.py: fork_nmx_kext_nvidia.py on the real glue text (a copy of xnu/nmx_kext.cpp given as $NMX_KEXT_CPP, else a minimal
file holding the same anchors), then the generated nmx_nvidia_supported_id() compiled on the host and driven across every range edge:
each documented range accepts its first and last id and refuses the id on either side; Fermi, Turing and the gaps between families refuse."""
import os, pathlib, re, subprocess, sys, tempfile
here = pathlib.Path(__file__).parent
MIN = '''#define AMD_VENDOR 0x1002
#define INTEL_VENDOR 0x8086

static bool opted_in(IOPCIDevice *pci, uint16_t vendor)
{
    if (PE_parse_boot_argn(vendor == AMD_VENDOR ? "nmxamd" : "nmxintel", &v, sizeof(v)) && v != 0) return true;
}
static int nmx_opt_level(uint16_t vendor)
{
    if (PE_parse_boot_argn(vendor == AMD_VENDOR ? "nmxamd" : "nmxintel", &v, sizeof(v)) && v > 0) return v;
}
IOService *NMXGPU::probe(IOService *provider, SInt32 *score)
{
    if (vendor != AMD_VENDOR && vendor != INTEL_VENDOR)
        return nullptr;
}
'''
d = pathlib.Path(tempfile.mkdtemp(prefix='forknmx.'))
src = os.environ.get('NMX_KEXT_CPP')
(d / 'in.cpp').write_text(open(src).read() if src else MIN)
r = subprocess.run([sys.executable, str(here / 'fork_nmx_kext_nvidia.py'), str(d / 'in.cpp'), str(d / 'out.cpp')], capture_output=True, text=True)
assert r.returncode == 0, r.stdout + r.stderr
out = (d / 'out.cpp').read_text()
m = re.search(r'static bool nmx_nvidia_supported_id\(uint16_t id\)\n\{.*?\n\}\n', out, re.S)
assert m, 'generated function not found'
(d / 't.c').write_text('#include <stdint.h>\n#include <stdio.h>\n#include <stdbool.h>\n' + m.group(0) + '''
int main(void){
  static const unsigned yes[][2] = {{0x0fc0,0x0fff},{0x1000,0x103f},{0x1180,0x11ff},{0x1280,0x12bf},{0x1340,0x13bf},{0x13c0,0x1431},
                                    {0x17c0,0x17fd},{0x1b00,0x1be1},{0x1c00,0x1cfb},{0x1d01,0x1d56},
                                    {0x1d81,0x1d81},{0x1d83,0x1d84},{0x1db0,0x1db8},{0x1dba,0x1dba},{0x1dbd,0x1dbe},{0x1dc1,0x1dc1},
                                    {0x1df0,0x1df0},{0x1df2,0x1df2},{0x1df4,0x1df6}};
  static const unsigned no[] = {0x0fbf,0x1040,0x117f,0x1200,0x12c0,0x133f,0x1432,0x17bf,0x17fe,0x1af0,0x1be2,0x1bff,0x1cfc,0x1d00,0x1d57,
                                0x1e00,0x1e04,0x2204,0x06c0,0x0dc4,0x10c3,0x1c82+0x100,0x1b00-1,
                                0x1d80,0x1d85,0x1daf,0x1db9,0x1dbb,0x1dbc,0x1dbf,0x1dc0,0x1dc2,0x1def,0x1df1,0x1df3,0x1df7,0x1dff};
  int bad=0; for(unsigned i=0;i<sizeof yes/sizeof *yes;i++){ if(!nmx_nvidia_supported_id(yes[i][0])||!nmx_nvidia_supported_id(yes[i][1])){printf("edge refused %04x/%04x\\n",yes[i][0],yes[i][1]);bad++;} }
  for(unsigned i=0;i<sizeof no/sizeof *no;i++) if(nmx_nvidia_supported_id(no[i])){printf("accepted %04x\\n",no[i]);bad++;}
  return bad; }
''')
c = subprocess.run(['clang', '-o', str(d / 't'), str(d / 't.c')], capture_output=True, text=True)
assert c.returncode == 0, c.stderr
t = subprocess.run([str(d / 't')], capture_output=True, text=True)
assert t.returncode == 0, t.stdout
print('PASS: all 19 ranges (Kepler to Volta) accept both edges; the ids just outside each range, Fermi, the gaps and Turing and newer are refused')
assert 'vendor == NVIDIA_VENDOR && !nmx_nvidia_supported_id' in out and out.count('nmx_vendor_arg(vendor)') == 2
print('PASS: probe() gates NVIDIA on the id ranges and both boot-argument lookups use the vendor helper')
