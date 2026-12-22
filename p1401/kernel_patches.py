"""Do not produce an EFI when a selected kernel patch set is unavailable, and fetch the AMD patch list only from the
pinned commit, checked against its SHA-256.

The engine fetched AMD_Vanilla's patches.plist from the head of master, so a build could change under the same 1401
version. The pin is laobamac/AMD_Vanilla commit a174cca8 (2026-03-30): it carries the macOS 26 fixes of AMD-OSX/AMD_Vanilla
PR 212 (merged 2025-06-27) and PR 215 (the Darwin 25.4 TSC panic, still open upstream; this commit has it). Its patch
list has no entry for Darwin 27 (every kernel entry has MaxKernel 25.99.99); AMD on macOS 27 stays untested."""
import hashlib
import plistlib

from .downloads import DownloadError

AMD_MASTER_URL = "https://raw.githubusercontent.com/laobamac/AMD_Vanilla/refs/heads/master/patches.plist"
AMD_PINNED_URL = ("https://raw.githubusercontent.com/laobamac/AMD_Vanilla/"
                  "a174cca80efe2377fde3b902666c70863ea66454/patches.plist")
AMD_PINNED_SHA256 = "dc147342ba068f8221783b43ca5d233587167e4907ae523d83146e5451bf3298"
HT_MASTER_URL = "https://github.com/b00t0x/CpuTopologyRebuild/raw/refs/heads/master/patches_ht.plist"
HT_PINNED_URL = ("https://raw.githubusercontent.com/b00t0x/CpuTopologyRebuild/"
                 "36f47a34d99876adf5e6e49be8db3bf5b1c188fb/patches_ht.plist")
HT_PINNED_SHA256 = "cd8e41626327447f029eba4e8a6c817387f77d1fc8351ec93936a606b62d28b0"


def pinned_for(url):
    """(pinned url, sha256) for a patch list the engine names by a branch head, or None. Read at call time so a test
    can set the recorded hash."""
    return {AMD_MASTER_URL: (AMD_PINNED_URL, AMD_PINNED_SHA256),
            HT_MASTER_URL: (HT_PINNED_URL, HT_PINNED_SHA256)}.get(url)


def fetch_pinned(fetcher, url, sha256, name):
    """The plist at a pinned URL, only when its bytes have the recorded SHA-256."""
    response = fetcher._make_request(url, timeout=30)
    if not response or response.getcode() != 200:
        raise DownloadError(f'{name} could not be downloaded from its pinned version. '
                            'Rebuild after the dependency is available; the EFI was not completed.')
    data = response.read()
    if hashlib.sha256(data).hexdigest() != sha256:
        raise DownloadError(f'{name} does not match the checked version 1401 pins (SHA-256 differs); it was not used. '
                            'Rebuild on another network.')
    return plistlib.loads(data)


def harden(gathering_class):
    if getattr(gathering_class, '_1401_required_patches', False):
        return

    def get_kernel_patches(self, patches_name, patches_url):
        try:
            pin = pinned_for(patches_url)
            if pin:
                response = fetch_pinned(self.fetcher, pin[0], pin[1], patches_name)
            else:
                response = self.fetcher.fetch_and_parse_content(patches_url, 'plist')
            patches = response['Kernel']['Patch']
        except DownloadError:
            raise
        except (TypeError, KeyError, ValueError, plistlib.InvalidFileException) as error:
            raise DownloadError(f'{patches_name} did not contain a valid kernel patch list. '
                                'Rebuild after the dependency is available; the EFI was not completed.') from error
        if not isinstance(patches, list) or not patches or not all(isinstance(p, dict) for p in patches):
            raise DownloadError(f'{patches_name} returned an empty or invalid kernel patch list. '
                                'Rebuild after the dependency is available; the EFI was not completed.')
        return patches

    gathering_class.get_kernel_patches = get_kernel_patches
    gathering_class._1401_required_patches = True
