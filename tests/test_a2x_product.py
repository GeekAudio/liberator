"""IODeviceTree:/product carries the identity macOS 27 is given. apsd aborts on every start with "object cannot be nil
(key: ProductType)" when the node has no "sub-product-type", and About This Mac reads "Unknown" without "product-name".
The property builder (stock27/hook/a2x_product.h, pure C) is compiled and run on the host; the kext's use of it is checked
in the source. Each arm has a control that must fail the check it guards."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
HOOK = ROOT / "stock27/hook"
HARNESS = r'''
#include <stdio.h>
#include "a2x_product.h"
static void show(const char *tag, const char *model, const char *board, const char *soc, const char *ov) {
    struct a2x_product_kv kv[A2X_PRODUCT_MAX];
    int n = a2x_product_props(model, board, soc, ov, kv, A2X_PRODUCT_MAX);
    printf("%s n=%d\n", tag, n);
    for (int i = 0; i < n; i++) printf("%s %s=%s\n", tag, kv[i].key, kv[i].val);
}
int main(void) {
    struct a2x_product_kv small[2];
    show("studio", "Mac15,14", "J575dAP", "Apple M2 Ultra", 0);
    show("noboard", "Mac15,14", "", "Apple M2 Ultra", 0);
    show("nomodel", "", "J575dAP", "Apple M2 Ultra", 0);
    show("badmodel", "Mac15\n14", "J575dAP", "Apple M2 Ultra", 0);
    show("unknown", "Mac99,1", "", "", 0);
    show("m5ultra", "Mac17,15", "J775dAP", "Apple M5 Ultra", 0);
    show("override", "Mac15,14", "J575dAP", "Apple M2 Ultra", "Mac Studio (2025)");
    show("hostile", "Mac15,14", "J575dAP", "Apple M2 Ultra", "bad\tname");
    printf("small n=%d\n", a2x_product_props("Mac15,14", "J575dAP", "Apple M2 Ultra", 0, small, 2));
    return 0;
}
'''


def build_and_run(header_dir):
    cc = shutil.which("cc") or shutil.which("clang")
    if not cc:
        raise unittest.SkipTest("no C compiler")
    d = pathlib.Path(tempfile.mkdtemp())
    (d / "t.c").write_text(HARNESS)
    r = subprocess.run([cc, "-Wall", "-Werror", "-I", str(header_dir), "-o", str(d / "t"), str(d / "t.c")],
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    out = subprocess.run([str(d / "t")], capture_output=True, text=True, check=True).stdout
    res = {}
    for line in out.splitlines():
        tag, rest = line.split(" ", 1)
        if rest.startswith("n="):
            res.setdefault(tag, {})["n"] = int(rest[2:])
        else:
            k, v = rest.split("=", 1)
            res.setdefault(tag, {})[k] = v
    return res


class ProductNode(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.r = build_and_run(HOOK)

    def test_sub_product_type_is_the_model_so_apsd_has_a_ProductType(self):
        p = self.r["studio"]
        self.assertEqual(p["sub-product-type"], "Mac15,14")
        self.assertEqual(p["fdr-product-type"], "Mac15,14")

    def test_about_this_mac_gets_a_marketing_name_not_Unknown(self):
        p = self.r["studio"]
        self.assertEqual(p["product-name"], "Mac Studio (2023)")
        self.assertEqual(p["product-description"], p["product-name"])
        self.assertNotIn("nknown", p["product-name"])

    def test_the_chip_board_and_idiom_follow_the_identity(self):
        p = self.r["studio"]
        self.assertEqual((p["product-soc-name"], p["unique-model"], p["artwork-device-idiom"], p["name"]),
                         ("Apple M2 Ultra", "J575dAP", "mac", "product"))

    def test_NEGATIVE_no_model_publishes_nothing(self):
        self.assertEqual(self.r["nomodel"]["n"], 0)
        self.assertEqual(self.r["badmodel"]["n"], 0)
        self.assertEqual(self.r["small"]["n"], 0)   # a table too small is refused, not truncated

    def test_a_missing_board_leaves_unique_model_out_and_never_empty(self):
        p = self.r["noboard"]
        self.assertNotIn("unique-model", p)
        self.assertEqual(p["sub-product-type"], "Mac15,14")

    def test_the_m5_ultra_studio_is_named_a_mac_studio(self):
        p = self.r["m5ultra"]
        self.assertEqual(p["product-name"], "Mac Studio")
        self.assertEqual(p["sub-product-type"], "Mac17,15")
        self.assertEqual(p["product-soc-name"], "Apple M5 Ultra")

    def test_an_unknown_model_keeps_a_name_never_an_empty_one(self):
        p = self.r["unknown"]
        self.assertEqual((p["product-name"], p["sub-product-type"]), ("Mac", "Mac99,1"))
        self.assertNotIn("product-soc-name", p)

    def test_the_name_override_is_taken_when_plain_and_refused_when_not(self):
        self.assertEqual(self.r["override"]["product-name"], "Mac Studio (2025)")
        self.assertEqual(self.r["hostile"]["product-name"], "Mac Studio (2023)")   # a tab is not plain text

    def test_the_kext_publishes_it_from_the_identity_write(self):
        src = (HOOK / "a2x_ident.cpp").read_text()
        self.assertIn('#include "a2x_product.h"', src)
        i = src.index("a2x_identity(__unused struct sysctl_oid")
        body = src[i:src.index("\n}\n", i)]
        self.assertIn("a2x_publish_product(f[0], f[4]);", body)
        self.assertIn('IORegistryEntry::fromPath("/product", gIODTPlane)', src)

    def test_NEGATIVE_the_check_fires_on_a_source_without_the_call(self):
        src = (HOOK / "a2x_ident.cpp").read_text().replace("a2x_publish_product(f[0], f[4]);", "")
        i = src.index("a2x_identity(__unused struct sysctl_oid")
        self.assertNotIn("a2x_publish_product(f[0], f[4]);", src[i:src.index("\n}\n", i)])

    def test_NEGATIVE_the_header_without_the_sub_product_type_would_fail_the_first_arm(self):
        d = pathlib.Path(tempfile.mkdtemp())
        h = (HOOK / "a2x_product.h").read_text().replace('KV("sub-product-type", model);', "")
        (d / "a2x_product.h").write_text(h)
        r = build_and_run(d)
        self.assertNotIn("sub-product-type", r["studio"])


if __name__ == "__main__":
    unittest.main()
