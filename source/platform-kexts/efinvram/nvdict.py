import os, shutil, sys
p = sys.argv[1]
bak = p + ".bak-pre-nvdict"
if not os.path.exists(bak):
    shutil.copy2(p, bak)
s = open(bak).read()
def rep(a, b):
    global s
    assert s.count(a) == 1, a[:70]
    s = s.replace(a, b)
# declaration: add the private full-enumeration helper next to the override
rep("	OSDictionary *dictionaryWithProperties(void) const override;\n",
    "	OSDictionary *dictionaryWithProperties(void) const override;\n	OSDictionary *fullVarDict(void) const;\n")
# the old body becomes fullVarDict; dictionaryWithProperties returns the registry table only
rep("OSDictionary *\nA2XNVRAM::dictionaryWithProperties(void) const\n{\n	/* collect keys under the lock",
    """/*
 * IOService::_copyPropertiesForMatching calls dictionaryWithProperties for every service a match pass visits, with
 * the registry's matching lock held. Enumerating and reading every firmware variable there (each a firmware call)
 * made each broad user-space lookup cost the whole variable store, and the lookups at startup queued behind each
 * other (77 s of lock hold in one boot; gethostuuid callers waited up to 9.5 s each). Matching only needs the
 * registry's own table. Readers of the variables come through serializeProperties, copyProperty and getVarDict,
 * which use fullVarDict.
 */
OSDictionary *
A2XNVRAM::dictionaryWithProperties(void) const
{
	return IORegistryEntry::dictionaryWithProperties();
}

OSDictionary *
A2XNVRAM::fullVarDict(void) const
{
	/* collect keys under the lock""")
rep("	OSDictionary *d = dictionaryWithProperties();\n	out.reset(d, OSNoRetain);",
    "	OSDictionary *d = fullVarDict();\n	out.reset(d, OSNoRetain);")
rep("	OSDictionary *d = dictionaryWithProperties();\n	bool ok = d ? d->serialize(s) : false;",
    "	OSDictionary *d = fullVarDict();\n	bool ok = d ? d->serialize(s) : false;")
open(p + ".n", "w").write(s)
os.replace(p + ".n", p)
print("patched")
