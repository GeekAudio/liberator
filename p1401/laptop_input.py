"""Corrections to the upstream builder's laptop touchpad and backlight choices.

Upstream (pinned, never edited) has three gaps that these wrappers close after its own selection runs:

- It tests `if idx:` for a touchpad's position in its table, so the entry at position 0 (the Alps 044E1207 family) is
  treated as "not in the table" and never gets AlpsHID. Position 0 is a valid index.
- The GPIO device (SSDT-GPI0, which switches the GPIO controller on for the I2C stack) is only chosen for an Intel CPU.
  An AMD laptop with an I2C touchpad gets it too when its DSDT declares a GPI0/GPIO device. If the DSDT is not loaded
  yet the patch is still chosen: upstream's enable_gpio_device returns nothing when the device is absent.
- Backlight and ambient light patches (PNLF, ALS) look only at the LAST graphics device in the report, so a hybrid
  laptop that lists its integrated GPU first lost them. Any integrated GPU now selects them.
"""

ALPS_KEXT = "AlpsHID"
UPSTREAM = {}    # the unwrapped upstream selectors, kept so a test can show what upstream alone does


def _input_devices(hardware_report):
    return (hardware_report.get("Input") or {}).items()


def apply_alps_index_zero(km, hardware_report, macos_version, pci_data, kext_data):
    """Selects AlpsHID for an I2C input device whose id is the first entry of the upstream input table."""
    picked = False
    if not pci_data.InputIDs:
        return picked
    for _, props in _input_devices(hardware_report):
        if not isinstance(props, dict) or "I2C" not in props.get("Device Type", "None"):
            continue
        if props.get("Device") != pci_data.InputIDs[0]:
            continue
        idx = kext_data.kext_index_by_name.get(ALPS_KEXT)
        if idx is not None and km.check_kext(idx, macos_version):
            picked = True
    return picked


def _has_i2c_input(hardware_report):
    return any(isinstance(p, dict) and "I2C" in p.get("Device Type", "None") for _, p in _input_devices(hardware_report))


def gpio_device_present(acpi_guru):
    """True / False when the loaded DSDT does / does not declare GPI0 or GPIO; None when no DSDT is loaded to ask."""
    dsdt = getattr(acpi_guru, "dsdt", None)
    if not dsdt:
        return None
    try:
        paths = acpi_guru.acpi.get_device_paths("GPI0", dsdt)
        if not (paths and paths[0] and paths[0][0]):
            paths = acpi_guru.acpi.get_device_paths("GPIO", dsdt)
        return bool(paths and paths[0] and paths[0][0])
    except Exception:  # noqa: BLE001 - an unreadable table means "cannot tell", handled by the caller
        return None


def apply_acpi_fixups(acpi_guru, hardware_report):
    """Run after upstream's select_acpi_patches. Returns the names of the patches it switched on."""
    on = []

    def check(name):
        idx = acpi_guru.get_patch_index(name)
        if idx is not None and not acpi_guru.patches[idx].checked:
            acpi_guru.patches[idx].checked = True
            on.append(name)

    mb = hardware_report.get("Motherboard") or {}
    gpus = (hardware_report.get("GPU") or {}).values()
    if "Laptop" in (mb.get("Platform") or "") and "SURFACE" not in (mb.get("Name") or ""):
        if any(isinstance(g, dict) and "Integrated GPU" in (g.get("Device Type") or "") for g in gpus):
            check("ALS")
            check("PNLF")
        if "AMD" in ((hardware_report.get("CPU") or {}).get("Manufacturer") or "") and _has_i2c_input(hardware_report):
            if gpio_device_present(acpi_guru) is not False:
                check("GPI0")
    return on


def install():
    """Wraps the upstream selectors once. Needs the engine loaded (engine._load_engine puts Scripts on sys.path)."""
    from Scripts import acpi_guru, kext_maestro  # noqa: PLC0415 - upstream modules
    from Scripts.datasets import kext_data, pci_data  # noqa: PLC0415
    km_cls, ac_cls = kext_maestro.KextMaestro, acpi_guru.ACPIGuru
    if getattr(km_cls, "_1401_laptop_input", False):
        return
    select_kexts, select_acpi = km_cls.select_required_kexts, ac_cls.select_acpi_patches

    def select_required_kexts(self, hardware_report, macos_version, needs_oclp, acpi_patches):
        out = select_kexts(self, hardware_report, macos_version, needs_oclp, acpi_patches)
        apply_alps_index_zero(self, hardware_report, macos_version, pci_data, kext_data)
        return out

    def select_acpi_patches(self, hardware_report, disabled_devices):
        out = select_acpi(self, hardware_report, disabled_devices)
        apply_acpi_fixups(self, hardware_report)
        return out

    km_cls.select_required_kexts, ac_cls.select_acpi_patches = select_required_kexts, select_acpi_patches
    UPSTREAM.update(select_required_kexts=select_kexts, select_acpi_patches=select_acpi)
    km_cls._1401_laptop_input = True
