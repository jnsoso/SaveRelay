"""Draws the "Report a problem" QR code the Wii U app shows, as a C header.

Scanning it with a phone opens SaveRelay's bug report form on GitHub with the device
already filled in. Needs the `qrcode` package (pip install qrcode). Run by the Icons
workflow; to run it yourself: python3 tools/make_qr.py
"""
import os
import qrcode

REPO = "jnsoso/SaveRelay"   # forks: change this (same as UPDATE_REPO in the hub)
URL = f"https://github.com/{REPO}/issues/new?template=bug_report.yml&device=Wii%20U"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

qr = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, border=0)
qr.add_data(URL)
qr.make(fit=True)
m = qr.get_matrix()
n = len(m)
rows = ",\n".join('    "' + "".join("#" if c else "." for c in row) + '"' for row in m)
out = f"""// Made by tools/make_qr.py - do not edit. The QR code for "Report a problem".
#pragma once
#define REPORT_URL_SHORT "github.com/{REPO}/issues"
#define REPORT_QR_SIZE {n}
static const char *const report_qr[REPORT_QR_SIZE] = {{
{rows}
}};
"""
open(os.path.join(ROOT, "wiiu", "source", "report_qr.h"), "w").write(out)
print(f"report_qr.h written ({n}x{n})")
