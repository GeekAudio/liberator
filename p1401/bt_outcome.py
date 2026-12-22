"""One outcome per Bluetooth USB id that the field reports as having no driver.

Every id here has exactly one outcome: a loader kext 1401 adds, a kext the Liberator kit carries for macOS 27, or "dongle"
(a USB Bluetooth adapter with a chip macOS drives). Chips are named only where Linux's btusb driver table or the loader's
own Info.plist names them: a wrong id would load firmware onto a different chip. An id that neither names is "unknown chip"
and gets the dongle outcome, never a guess.

Sources read as reference tables (no code copied): Linux drivers/bluetooth/btusb.c (v6.12) for the chip family,
SimpleMtkBtFw 1.0.0 Info.plist for the MediaTek ids its loader matches, WTLWireless 0.15.5 README for the MT7925 ids.
"""
MEDIATEK = "mediatek"        # SimpleMtkBtFw loader (netsupport.MEDIATEK_BT_IDS), experimental opt-in
MT7925 = "mt7925"            # WTLWireless's Bluetooth plug-in, installed with the MT7925 Wi-Fi driver
REALTEK = "realtek"          # Realtek chip (btusb: vendor 0BDA interface e0/01/01); loader is in the macOS 27 kit only
DONGLE = "dongle"

# census id -> (kind, chip as named by the table that confirms it, or why it is unknown)
OUTCOMES = {
    "04CA-3804": (MEDIATEK, "MediaTek MT7922 (btusb, SimpleMtkBtFw Info.plist)"),
    "0489-E0D8": (MEDIATEK, "MediaTek MT7922 / RZ616 (btusb, SimpleMtkBtFw Info.plist)"),
    "0489-E111": (MT7925, "MediaTek MT7925 (WTLWireless README)"),
    "0489-E139": (MT7925, "MediaTek MT7925 (WTLWireless README)"),
    "13D3-3602": (MT7925, "MediaTek MT7925 (btusb, WTLWireless README)"),
    "13D3-3596": (DONGLE, "MediaTek-branded, chip family not confirmed in btusb v6.12 or any loader's id list"),
    "13D3-3558": (DONGLE, "sold as Realtek; not in btusb v6.12, so the chip is not confirmed"),
    "10D7-B012": (DONGLE, "Actions Semiconductor chip (btusb); no macOS loader exists"),
    "A69C-8D81": (DONGLE, "unknown chip (no table lists it)"),
    "368B-8D81": (DONGLE, "unknown chip (no table lists it)"),
    "33FA-0001": (DONGLE, "unknown chip (no table lists it)"),
    "33FA-0010": (DONGLE, "unknown chip (no table lists it)"),
    "33FA-0012": (DONGLE, "unknown chip (no table lists it)"),
    "0CF3-E300": (DONGLE, "Qualcomm Atheros QCA ROME (btusb); no macOS loader in 1401"),
    "0CF3-E007": (DONGLE, "Qualcomm Atheros QCA ROME (btusb); no macOS loader in 1401"),
    "0CF3-E009": (DONGLE, "Qualcomm Atheros QCA ROME (btusb); no macOS loader in 1401"),
}
for _i in ("0BDA-5852", "0BDA-C821", "0BDA-0852", "0BDA-D922", "0BDA-B728", "0BDA-C820", "0BDA-B023", "0BDA-C761"):
    OUTCOMES[_i] = (REALTEK, "Realtek (btusb: every 0BDA Bluetooth-class device)")

_SENTENCE = {
    MEDIATEK: "its MediaTek chip has a community loader that 1401 adds with \"Include experimental drivers\"",
    MT7925: "it is the Bluetooth half of a MediaTek MT7925 card; the WTLWireless driver loads it together with the Wi-Fi "
            "(Tahoe, experimental)",
    REALTEK: "it is a Realtek chip: the macOS 27 kit carries its firmware loader; on macOS 15 and 26 use a USB Bluetooth "
             "dongle with a Broadcom or Realtek RTL8761B chip",
    DONGLE: "use a USB Bluetooth dongle with a Broadcom BCM20702 or Realtek RTL8761B chip; those work",
}


def outcome(device_id):
    """(kind, chip note) for a census Bluetooth id, or None when this table has no row for it."""
    return OUTCOMES.get(str(device_id or "").upper())


def sentence(device_id):
    """A plain sentence for the build notice, or '' for an id this table does not know."""
    o = outcome(device_id)
    return _SENTENCE[o[0]] if o else ""
