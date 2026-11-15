#!/usr/bin/env python3
"""Deploy posisi_fs.py ke VM Freestyle (ubuntu-sm) lewat API Freestyle —
dijalankan dari runner GitHub Actions (egress independen dari VM utama).
Urutan deploy meniru persis deploy_and_start teruji di posisi_fs_pull.py:
tulis file / bunuh pola bracket sendirian / start setsid / verifikasi.
API key dibaca dari env FREESTYLE_API_KEY (GitHub Secret, tak pernah dicetak).
"""
import base64
import hashlib
import json
import os
import sys
import time
import urllib.request

API = "https://api.freestyle.sh/v5"
VM = os.environ.get("FS_VM_ID", "vm-b09f3d3b8ad3490fb44d92b9a5252caf")
KEY = os.environ["FREESTYLE_API_KEY"]
SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "posisi_fs.py")


def call(method, path, body=None, timeout=180):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(API + path, data=data, method=method)
    req.add_header("Authorization", f"Bearer {KEY}")
    if data:
        req.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, json.loads(r.read().decode() or "{}")
    except urllib.error.HTTPError as e:
        return e.code, {}
    except Exception as e:  # noqa: BLE001
        return None, {"err": repr(e)}


def ex(cmd, timeout=180):
    s, r = call("POST", f"/vms/{VM}/exec-await", {"command": cmd}, timeout=timeout)
    out = (r.get("stdout") or "") if isinstance(r, dict) else ""
    err = (r.get("stderr") or "") if isinstance(r, dict) else ""
    print(f"  ex[{s}]: {out.strip()[-300:]}", flush=True)
    if err.strip():
        print(f"  stderr: {err.strip()[-200:]}", flush=True)
    return s, out


def main():
    raw = open(SRC, "rb").read()
    print("local md5:", hashlib.md5(raw).hexdigest(), "bytes:", len(raw), flush=True)
    s, vm = call("GET", f"/vms/{VM}", timeout=60)
    print("vm get:", s, (vm.get("state") if isinstance(vm, dict) else vm), flush=True)
    if s != 200:
        return 1
    if vm.get("state") != "running":
        call("POST", f"/vms/{VM}/start", timeout=120)
        time.sleep(20)
    b64 = base64.b64encode(raw).decode()
    ex(f"mkdir -p ~/posisi-freestyle && echo {b64} | base64 -d > ~/posisi-freestyle/posisi_fs.py",
       timeout=240)
    ex("pkill -f 'posisi_fs[.]py'; true", timeout=120)
    time.sleep(1)
    ex("cd ~/posisi-freestyle && (setsid nohup python3 posisi_fs.py >> posisi_fs.log 2>&1 &) ; true",
       timeout=120)
    time.sleep(2)
    s, out = ex("pgrep -f 'posisi_fs[.]py' >/dev/null && echo DEPLOYED_RUNNING || echo DEPLOY_FAILED",
                timeout=120)
    if "DEPLOYED_RUNNING" not in out:
        print("DEPLOY GAGAL", flush=True)
        return 1
    # beri waktu siklus inti + pasar pertama, lalu verifikasi file pasar
    ex("md5sum ~/posisi-freestyle/posisi_fs.py; sleep 150; ls -la ~/posisi-freestyle/; "
       "tail -6 ~/posisi-freestyle/posisi_fs.log", timeout=300)
    s, out = ex("cat ~/posisi-freestyle/market_fs.json 2>/dev/null | head -c 400; echo; "
                "cat ~/posisi-freestyle/posisi_fs.json 2>/dev/null | head -c 200", timeout=120)
    print("SELESAI", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
