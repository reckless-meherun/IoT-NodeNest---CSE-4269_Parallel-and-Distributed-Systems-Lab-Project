#!/usr/bin/env python3
import argparse
import os
import signal
import subprocess
import sys
import time
from pathlib import Path
from typing import Dict, List, Tuple
import urllib.request


def parse_nodes_txt(path: Path) -> List[Tuple[int, str, int]]:
    """
    nodes.txt format:
      # comment
      <id> <host> <port>
    """
    if not path.exists():
        return []
    out = []
    for raw in path.read_text(encoding="utf-8", errors="ignore").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) < 3:
            continue
        try:
            nid = int(parts[0])
            host = parts[1]
            port = int(parts[2])
        except ValueError:
            continue
        out.append((nid, host, port))
    out.sort(key=lambda x: x[0])
    return out


def pid_alive(pid: int) -> bool:
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        # If we can't signal it, assume it's alive.
        return True


def http_post(url: str, timeout: float = 2.0) -> str:
    req = urllib.request.Request(url, method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read().decode("utf-8", errors="ignore")


def load_running(piddir: Path) -> Dict[int, int]:
    """
    Returns {node_id: pid} from pidfiles that still exist + alive.
    """
    running = {}
    if not piddir.exists():
        return running
    for pf in piddir.glob("node_*.pid"):
        try:
            nid = int(pf.stem.split("_", 1)[1])
            pid = int(pf.read_text().strip())
        except Exception:
            continue
        if pid_alive(pid):
            running[nid] = pid
        else:
            try:
                pf.unlink()
            except Exception:
                pass
    return running


def write_pid(piddir: Path, node_id: int, pid: int) -> None:
    piddir.mkdir(parents=True, exist_ok=True)
    (piddir / f"node_{node_id}.pid").write_text(str(pid), encoding="utf-8")


def remove_pid(piddir: Path, node_id: int) -> None:
    pf = piddir / f"node_{node_id}.pid"
    if pf.exists():
        try:
            pf.unlink()
        except Exception:
            pass


def start_node(bin_path: Path, node_id: int, port: int, m: int, config: Path, replicas: int, logdir: Path) -> int:
    logdir.mkdir(parents=True, exist_ok=True)
    logfile = logdir / f"node_{node_id}.log"
    out = open(logfile, "ab", buffering=0)

    cmd = [
        str(bin_path),
        "--id", str(node_id),
        "--port", str(port),
        "--m", str(m),
        "--config", str(config),
        "--replicas", str(replicas),
    ]

    # Detach into its own session so it doesn't die with the terminal.
    p = subprocess.Popen(
        cmd,
        stdout=out,
        stderr=out,
        cwd=str(config.parent),
        start_new_session=True,
    )
    return p.pid


def stop_pid(pid: int, gentle_seconds: float = 1.5) -> None:
    try:
        os.kill(pid, signal.SIGTERM)
    except Exception:
        return

    t0 = time.time()
    while time.time() - t0 < gentle_seconds:
        if not pid_alive(pid):
            return
        time.sleep(0.05)

    # Force kill if still alive
    try:
        os.kill(pid, signal.SIGKILL)
    except Exception:
        pass


def reconcile(nodes_txt: Path, bin_path: Path, m: int, replicas: int, piddir: Path, logdir: Path,
              gateway_reload_url: str | None) -> bool:
    """
    Starts/stops processes so they match nodes.txt.
    Returns True if anything changed.
    """
    desired = parse_nodes_txt(nodes_txt)
    desired_ids = {nid for (nid, _, _) in desired}
    desired_ports = {nid: port for (nid, _, port) in desired}

    running = load_running(piddir)
    running_ids = set(running.keys())

    to_start = sorted(desired_ids - running_ids)
    to_stop = sorted(running_ids - desired_ids)

    changed = False

    # Stop removed nodes
    for nid in to_stop:
        pid = running[nid]
        print(f"[supervisor] stopping node {nid} (pid {pid})")
        stop_pid(pid)
        remove_pid(piddir, nid)
        changed = True

    # Start new nodes
    for nid in to_start:
        port = desired_ports[nid]
        print(f"[supervisor] starting node {nid} on port {port}")
        pid = start_node(bin_path, nid, port, m, nodes_txt, replicas, logdir)
        write_pid(piddir, nid, pid)
        changed = True

    # If membership changed, trigger reload_all (finger tables update) without restarting everyone
    if changed and gateway_reload_url:
        try:
            print(f"[supervisor] calling reload: {gateway_reload_url}")
            _ = http_post(gateway_reload_url, timeout=2.5)
        except Exception as e:
            print(f"[supervisor] reload_all failed: {e}")

    return changed


def stop_all(piddir: Path) -> None:
    running = load_running(piddir)
    for nid, pid in sorted(running.items()):
        print(f"[supervisor] stopping node {nid} (pid {pid})")
        stop_pid(pid)
        remove_pid(piddir, nid)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="nodes.txt", help="path to nodes.txt")
    ap.add_argument("--bin", default="./build/dht_node", help="path to dht_node binary")
    ap.add_argument("--m", type=int, default=8)
    ap.add_argument("--replicas", type=int, default=3)
    ap.add_argument("--watch", action="store_true", help="keep watching nodes.txt and auto start/stop")
    ap.add_argument("--interval", type=float, default=0.5, help="watch polling interval seconds")
    ap.add_argument("--stop-all", action="store_true", help="stop all nodes managed by this supervisor")
    ap.add_argument("--piddir", default=".pids", help="where to store pid files")
    ap.add_argument("--logdir", default="logs", help="where to store node logs")
    ap.add_argument("--gateway", default="http://127.0.0.1:5000", help="gateway base URL")
    ap.add_argument("--no-reload", action="store_true", help="do not call /api/reload_all when membership changes")

    args = ap.parse_args()

    nodes_txt = Path(args.config).resolve()
    bin_path = Path(args.bin).resolve()
    piddir = Path(args.piddir).resolve()
    logdir = Path(args.logdir).resolve()

    if args.stop_all:
        stop_all(piddir)
        return 0

    if not bin_path.exists():
        print(f"[supervisor] ERROR: binary not found: {bin_path}")
        return 2

    reload_url = None if args.no_reload else (args.gateway.rstrip("/") + "/api/reload_all")

    # First reconcile once
    reconcile(nodes_txt, bin_path, args.m, args.replicas, piddir, logdir, reload_url)

    if not args.watch:
        return 0

    print(f"[supervisor] watching {nodes_txt} ... (interval {args.interval}s)")
    last_mtime = nodes_txt.stat().st_mtime if nodes_txt.exists() else 0.0

    while True:
        try:
            time.sleep(args.interval)
            mtime = nodes_txt.stat().st_mtime if nodes_txt.exists() else 0.0
            if mtime != last_mtime:
                last_mtime = mtime
                reconcile(nodes_txt, bin_path, args.m, args.replicas, piddir, logdir, reload_url)
        except KeyboardInterrupt:
            print("\n[supervisor] Ctrl+C received. (nodes keep running in background)")
            print("[supervisor] Use --stop-all if you want to shut them down.")
            break

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
