# ARBS-H R1a (0.1.x) build environment: same shell-only settings as b1_env.sh, only the version differs.
# R1a-fix1 (2026-11-23): 0.1.1 (credentials ACL repair + TLS load error logging).
# R1b (2026-11-23): 0.1.2 (startup error handling + first-screen name); stage list goes to evidence/R1b.
# 0.1.3 (2026-11-24): uninstall/post-install/lock handling, names of its own; stage list goes to $ARBS_EVIDENCE_DIR.
# Sourced inside the MSYS2 UCRT64 login shell. System PATH, user environment and registry are untouched.
# 0.2.0 (2026-11-25): ARBS WebUI at /arbs/ (new default web screen).
# 0.2.1 (2026-11-26): ARBS WebUI polish (menu headings, gamepad list, default apps, statistics).
# 0.2.2 (2026-11-26): ARBS WebUI menu titles in orange, session history kept 30 days by default.
# 0.3.0 (2026-11-26): "Remote access" page, network diagnostics API, ARBS-H port 45989 for new installs.
# 0.3.1 (2026-11-27): remote access wizard fixes (hold-to-show, outside step, finish), ARBS icon.
# 0.3.2 (2026-11-30): ARBS WebUI layout consistency, show/hide toggle, remote access notice, update check switch.
# 0.3.3 (2026-12-01): no ViGEm notice for usbip_ds5, ARBS WebUI entry points, new-device permissions, per-card save, settings backup, last connection attempt / audio port warning.
# 0.3.4 (2026-12-02): virtual display kept per device (SudoVDA watchdog ping restarted after every driver reopen, identity without the mode condition, mode check after the display settings), settings backup apply stops when the app list cannot be read again.
# 0.3.5 (2026-12-02): gamepad arbs_auto (APEX / PlayStation pads = DualSense, other pads = Xbox), bundled signed ViGEmBus 1.22.0 installer.
# CI1 (2026-11-24): ARBS_ROOT / ARBS_ISCC / ARBS_EVIDENCE_DIR may be set by the caller (CI); unset = original build PC.
source "${ARBS_ROOT:-/d/AI/ARBS-APEX}/host/scripts/b1_env.sh"
export ARBS_BUILD_VERSION=0.3.5
# Inno Setup 6 compiler (already present on this PC; only ISCC.exe is run, nothing is installed).
export ARBS_ISCC="${ARBS_ISCC:-/c/Program Files (x86)/Inno Setup 6/ISCC.exe}"
export ARBS_R1A_STAGE="$ARBS_BUILD/r1a-stage"
export ARBS_EVIDENCE_DIR="${ARBS_EVIDENCE_DIR:-$ARBS_ROOT/evidence/PAD1/c01}"
