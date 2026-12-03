"""lp3-nx: turn the file log of the SD's lp3.toml on or off (a quoted value does not survive PowerShell's arguments).

    python -I tools/lp3_toml_log.py info|off
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script folder out
import lp3_switch

level = sys.argv[1]
assert level in ('info', 'off', 'debug', 'warn')
sys.argv = [sys.argv[0]]
lp3_switch.toml(['log_level="%s"' % level])
