"""Build description of the OMKit loader on top of stock E144 1.2 (platform om5m1, firmware 1.2: fw1200)."""
import json
from pathlib import Path

SITE = 0x601AFCB2                 # FastEndCb (cf 20 f8 fe fc, single 16B icache line)
TRAMP, BODY = 0x606205C0, 0x60620610   # Sec 2 loaded FF tail (read/execute only)
DONE = 0x615E9F00                 # Sec 8 loaded FF tail (outside DbgSup, writable)
BUF, ENTRY = 0xA3670000, 0x63670010    # Resource Record 0 free gap (0xa36638ce..0xa3791000)
STACK_LEN = 0x800

SYMBOLS = {
    "omk_done": DONE, "omk_sections": 0xA2693FA0,
    "f_keyup": 0x60130882, "f_acre": 0x60051D5C, "f_sleep": 0x60051A2B, "f_ext": 0x6003167E,
    "f_fopen": 0x606AB541, "f_fread": 0x606AB6D0, "f_fclose": 0x606AB54A,
    "OMK_MAGIC": 0x434B4D4F, "OMK_ABI": 1, "OMK_MAX": 0x100000, "OMK_BUF": BUF, "OMK_ENTRY": ENTRY,
    "OMK_STACK_LEN": STACK_LEN, "OMK_PRIO": 66, "OMK_TRIES": 10, "OMK_DELAY": 1000,
    "OMK_SEC_TRIES": 300, "OMK_SEC_DELAY": 100,
}


def gen(site: int = SITE, name: str = "omkit_stub") -> dict:
    return {
        "model": "E144", "name": name,
        "comment": "OMKit loader v2 for stock OM-5 Mk1 (E144) firmware 1.2 (OLY_E_144_1200_0000_0000.BIN). Verified in om-emu; flash at your own risk.",
        "symbols": {k: hex(v) for k, v in SYMBOLS.items()},
        "blobs": [{"name": "omk_hook", "at": hex(BODY), "asm": "stub.s"},
                  {"name": "omk_data", "at": hex(DONE), "bytes": "00000000"}],
        "hooks": [{"name": "omk_site", "site": hex(site), "tramp": hex(TRAMP), "body": "omk_hook", "frame": 16}],
    }


def main() -> int:
    out = Path(__file__).with_name("spec.json")
    out.write_text(json.dumps(gen(), ensure_ascii=False, indent=1) + "\n", encoding="utf-8", newline="\n")
    print(out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
