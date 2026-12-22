"""ForbiddenItlwm 0.7.0-beta.1 (AirDrop over Intel Wi-Fi): the pins and the build gate.

An opt-in alternative to AirportItlwm, from its author's own release (GPL-2.0, fetched on the user's Mac, never mirrored).
Its author lists the macOS versions whose Wi-Fi stack was checked; on any other build the driver keeps AirDrop off and the
Bluetooth helper (BTLEAdvFixup) may not match, so it is offered only on a listed build. The check reads the Mac's own
product version and build, so it belongs where the Mac is: the setup script calls the same table."""
RELEASE = "https://github.com/retropineaple/ForbiddenItlwm/releases/download/v0.7.0-beta.1/"
# macOS family -> (Wi-Fi driver zip, size, sha256, BTLEAdvFixup zip, size, sha256), each re-hashed from the real download
PINS = {
    26: ("ForbiddenItlwm-0.7.0-beta.1-Tahoe.zip", 15310367, "5e70597b3656c8abb84991058fb28266a7cb6ebe3c224b551103d1f472d34c65",
         "BTLEAdvFixup-0.9.9-Tahoe.zip", 21700, "d2fcfc8e201d64ec148035d07ea577f36d6265714026ff757f74e9f800c9ae62"),
    15: ("ForbiddenItlwm-0.7.0-beta.1-Sequoia.zip", 15309659, "5a60af6695d5686f8b09ec8ab577669e6a8e965cd712d295a807fa61cb0d8190",
         "BTLEAdvFixup-0.9.9-Sequoia.zip", 21703, "73c914cdfe294c0939467a017a028659452e866226ff150d1cead5531449bcbe"),
}
# The author's README "Supported macOS" table (read 12-02): versions, plus the one build-specific entry.
LISTED_VERSIONS = {
    26: {"26.7", "26.7.1", "26.7.2", "26.7.3"},
    15: {"15.8", "15.8.1", "15.8.2", "15.8.3", "15.7.3", "15.7.4", "15.7.8", "15.7.9"},
}
LISTED_BUILDS = {"26.7.4": {"25G422"}}      # a beta: the final release may be another build, so only this build id passes
CONFLICTS = ("AirportItlwm", "itlwm")       # the engine's Intel Wi-Fi kexts: never both
NEEDS = ("BTLEAdvFixup",)                   # its Bluetooth helper; boot-arg -btleadv


def offer(product_version, build):
    """The pin row for this Mac, or None when its macOS is not one the author lists (then the option is not shown)."""
    try:
        major = int(str(product_version).split(".")[0])
    except ValueError:
        return None
    if major not in PINS:
        return None
    v = str(product_version)
    if v in LISTED_BUILDS:
        return PINS[major] if str(build) in LISTED_BUILDS[v] else None
    return PINS[major] if v in LISTED_VERSIONS[major] else None


def url(zip_name):
    return RELEASE + zip_name
