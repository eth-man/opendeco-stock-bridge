#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the genericized client reporter without touching a real interface."""

import json
import os
from pathlib import Path
import subprocess
import tempfile


SOURCE = Path(__file__).resolve().parents[1] / "tools/client-inventory.sh"


def run_case(*, observation=True, authorized=True, fdb=True, header=99,
             seen=90, observed_ifindex=9, station_age=29, extra_observation="",
             id_text="a" * 40 + "\n", state_mode=0o700, neighbor=False):
    with tempfile.TemporaryDirectory(prefix="opendeco-client-fixture-") as name:
        root = Path(name)
        (root / "sys/class/net/testbr/brif/testap5").mkdir(parents=True)
        (root / "sys/class/net/testap5").mkdir(parents=True)
        (root / "sys/class/net/testap5/ifindex").write_text("9\n")
        (root / "proc").mkdir()
        (root / "proc/uptime").write_text("100.0 100.0\n")
        (root / "tmp/opendeco-ap-ingress").mkdir(parents=True)
        (root / "tmp/opendeco-ap-ingress").chmod(state_mode)
        if observation:
            observed = root / "tmp/opendeco-ap-ingress/observed"
            observed.write_text(
                f"H {header} 1\nO {seen} 02-00-00-00-00-03 192.0.2.3 testap5 {observed_ifindex}\n"
                + extra_observation
            )
            observed.chmod(0o600)
        (root / "id").write_text(id_text)
        bin_dir = root / "bin"
        bin_dir.mkdir()
        commands = {
            "iw": """#!/bin/sh
case "$*" in
  'dev testap5 info') printf 'type AP\\nchannel 40 (5200 MHz)\\n';;
  'dev testap5 station dump') printf 'Station 02:00:00:00:00:03 (on testap5)\\nauthorized: %s\\nconnected time: %s seconds\\n' "$TEST_AUTH" "$TEST_AGE";;
  *) exit 1;;
esac
""",
            "bridge": """#!/bin/sh
if [ "$TEST_FDB" = yes ]; then
  printf '02:00:00:00:00:03 dev testap5 master testbr dynamic\\n'
fi
""",
            "ip": """#!/bin/sh
if [ "$TEST_NEIGHBOR" = yes ]; then
  printf '192.0.2.3 lladdr 02:00:00:00:00:03 STALE\\n'
fi
""",
            "date": "#!/bin/sh\nprintf '1000\\n'\n",
        }
        for command, body in commands.items():
            path = bin_dir / command
            path.write_text(body)
            path.chmod(0o700)
        script = SOURCE.read_text()
        script = script.replace("/sys/class/net", str(root / "sys/class/net"))
        script = script.replace("/proc/uptime", str(root / "proc/uptime"))
        script = script.replace("/tmp/opendeco-ap-ingress", str(root / "tmp/opendeco-ap-ingress"))
        script = script.replace("/tmp/dhcp.leases", str(root / "tmp/dhcp.leases"))
        script = script.replace('$(ip -4 neigh', f'$("{bin_dir / "ip"}" -4 neigh')
        script_file = root / "reporter.sh"
        script_file.write_text(script)
        env = dict(os.environ, PATH=f"{bin_dir}:{os.environ['PATH']}",
                   TEST_AUTH="yes" if authorized else "no", TEST_FDB="yes" if fdb else "no",
                   TEST_AGE=str(station_age), TEST_NEIGHBOR="yes" if neighbor else "no")
        output = subprocess.check_output(
            ["busybox", "ash", str(script_file), "testbr", "testap2", "testap5", "testwired", str(root / "id")],
            text=True, env=env,
        )
        return json.loads(output)


def main():
    subprocess.run(["busybox", "ash", "-n", str(SOURCE)], check=True)
    rows = run_case()
    assert len(rows) == 1 and rows[0]["mac"] == "02-00-00-00-00-03", rows
    assert rows[0]["ip"] == "192.0.2.3" and rows[0]["connection_type"] == "band5", rows
    assert rows[0]["device_id"] == "a" * 40
    assert run_case(neighbor=True) == rows
    assert run_case(observation=False) == []
    assert run_case(authorized=False) == []
    assert run_case(fdb=False) == []
    assert run_case(header=96) == []
    assert run_case(seen=71) == []
    assert run_case(seen=101) == []
    assert run_case(observed_ifindex=10) == []
    assert run_case(station_age=5) == []
    assert run_case(extra_observation="H 99 1\n") == []
    assert run_case(state_mode=0o777) == []
    assert run_case(neighbor=True, observation=False) == []
    assert run_case(neighbor=True, fdb=False) == []
    assert run_case(neighbor=True, header=96) == []
    assert run_case(neighbor=True, observed_ifindex=10) == []
    try:
        run_case(id_text="a" * 39 + "g\n")
    except subprocess.CalledProcessError:
        pass
    else:
        raise AssertionError("malformed device ID accepted")
    try:
        run_case(id_text="a" * 40 + "\x00")
    except subprocess.CalledProcessError:
        pass
    else:
        raise AssertionError("NUL-extended device ID accepted")
    print("PASS AP ingress and 16 authorization, freshness, FDB, ifindex and identity negatives")


if __name__ == "__main__":
    main()
