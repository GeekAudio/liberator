"""Build an offline copy of the 26B123 Beta 11 NVMTL bundle with faster AIR lookups."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile

ORIGINAL = "87a4741e23a0fda3ad531a57650e5b5e3c15f1d733af24bce40a0ebed03f5381"
ASSEMBLED = "8e16a12499f2b738900c3be209a91edbc0289e30c2c40335a97280c12ac46cb8"
SIGNED = "87026ded28029c3c762111b9d66831f06fd71da6c4be435f1cec3de7378a191b"
PROGRAM = Path("Contents/MacOS/NVMTLDriver")
SEAL = Path("Contents/_CodeSignature/CodeResources")
RANGES = ((0x20875, 0x20964), (0xCBB12, 0xCBB90))
CODESIGN = "/usr/bin/codesign"


def require_hash(data, expected):
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"unexpected NVMTL image, expected SHA-256 {expected}")


def assemble(work):
    obj, raw = work / "air.o", work / "text.bin"
    subprocess.run(["clang", "-target", "x86_64-apple-macos15", "-c",
                    Path(__file__).with_suffix(".s"), "-o", obj], check=True)
    subprocess.run(["llvm-objcopy", "--dump-section", f"__TEXT,__text={raw}",
                    obj, work / "copy.o"], check=True)
    text = raw.read_bytes()
    start = 0
    blocks = []
    for lo, hi in RANGES:
        if len(text) < hi or any(text[start:lo]):
            raise ValueError("unexpected AIR lookup layout")
        blocks.append(text[lo:hi])
        start = hi
    if any(text[start:]):
        raise ValueError("unexpected code after the AIR lookups")
    return blocks


def stage(source, output):
    source = source.resolve(strict=True)
    output = output.parent.resolve(strict=True) / output.name
    if output.exists() or output.is_symlink() or source in output.parents:
        raise ValueError("use a new output directory outside the input bundle")
    require_hash((source / PROGRAM).read_bytes(), ORIGINAL)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        work = Path(tmp)
        bundle = work / "NVMTLDriver.bundle"
        # Do not propagate the live volume's restricted directory flags.
        subprocess.run(["/bin/cp", "-R", source, bundle], check=True)
        # Never sign through a link back into the original bundle.
        if any(path.is_symlink() for path in bundle.rglob("*")):
            raise ValueError("unexpected link in the Beta 11 bundle")
        binary = bundle / PROGRAM
        image = binary.read_bytes()
        require_hash(image, ORIGINAL)
        subprocess.run([CODESIGN, "--verify", "--strict", bundle], check=True)
        seal = (bundle / SEAL).read_bytes()
        updated = bytearray(image)
        for (lo, hi), code in zip(RANGES, assemble(work), strict=True):
            updated[lo:hi] = code
        require_hash(updated, ASSEMBLED)
        binary.write_bytes(updated)
        subprocess.run([CODESIGN, "--force", "--sign", "-", bundle], check=True)
        subprocess.run([CODESIGN, "--verify", "--strict", bundle], check=True)
        require_hash(binary.read_bytes(), SIGNED)
        if (bundle / SEAL).read_bytes() != seal:
            raise ValueError("resource seal changed")
        bundle.rename(output)
    return output / PROGRAM


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="original NVMTLDriver.bundle")
    parser.add_argument("output", type=Path, help="new offline NVMTLDriver.bundle")
    args = parser.parse_args()
    print(stage(args.source, args.output))
