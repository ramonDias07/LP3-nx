"""lp3-nx: set or remove netplay_api_address in the SD's lp3.toml (a quoted value does not survive PowerShell's arguments).

    python -I tools/lp3_toml_netplay.py <your-server-ip>:36000/|off
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # -I leaves the script folder out
import lp3_switch

addr = sys.argv[1]
sys.argv = [sys.argv[0]]
lp3_switch.toml(['netplay_api_address=' if addr == 'off' else 'netplay_api_address="%s"' % addr])
