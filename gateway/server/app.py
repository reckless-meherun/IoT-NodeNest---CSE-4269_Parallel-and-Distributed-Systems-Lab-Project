from flask import Flask, request, jsonify
from flask_cors import CORS
import grpc
import time

from pathlib import Path
import os
import tempfile

from gateway.generated import dht_pb2, dht_pb2_grpc
from concurrent.futures import ThreadPoolExecutor, as_completed

app = Flask(__name__)
CORS(app)

# Make this consistent with nodes.txt style.
DEFAULT_TARGET = "127.0.0.1:50051"

# nodes.txt lives at repo root: <repo>/nodes.txt
REPO_ROOT = Path(__file__).resolve().parents[2]
NODES_TXT = REPO_ROOT / "nodes.txt"


def _parse_nodes_txt(text: str):
    nodes = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) < 3:
            continue
        node_id, host, port = parts[0], parts[1], parts[2]
        try:
            nid = int(node_id)
            p = int(port)
        except ValueError:
            continue
        nodes.append({
            "node_id": nid,
            "host": host,
            "port": p,
            "target": f"{host}:{p}",
        })
    nodes.sort(key=lambda x: x["node_id"])
    return nodes


def read_nodes():
    if not NODES_TXT.exists():
        return []
    return _parse_nodes_txt(NODES_TXT.read_text(encoding="utf-8", errors="ignore"))


def write_nodes(nodes):
    # Atomic write: temp file then replace.
    header = "# m=8, id host port\n"
    body_lines = [
        f"{n['node_id']}  {n['host']} {n['port']}"
        for n in sorted(nodes, key=lambda x: x["node_id"])
    ]
    data = header + "\n".join(body_lines) + "\n"

    NODES_TXT.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile("w", delete=False, dir=str(NODES_TXT.parent), encoding="utf-8") as tf:
        tf.write(data)
        tmp_path = tf.name
    os.replace(tmp_path, NODES_TXT)


def get_target() -> str:
    return request.args.get("target", DEFAULT_TARGET)


def get_stub(target: str):
    # Create a channel per request (fine for demo).
    # IMPORTANT: include scheme-less host:port only.
    channel = grpc.insecure_channel(target)
    return dht_pb2_grpc.DHTStub(channel)


def grpc_error(e: grpc.RpcError):
    return jsonify({
        "ok": False,
        "error": {
            "code": e.code().name if hasattr(e, "code") else "UNKNOWN",
            "details": e.details() if hasattr(e, "details") else str(e),
        }
    }), 500


@app.get("/health")
def health():
    return jsonify({"ok": True, "port": 8000})


@app.get("/api/nodes")
def api_nodes_list():
    return jsonify({
        "ok": True,
        "nodes": read_nodes(),
        "nodes_txt": str(NODES_TXT),
    })


@app.post("/api/nodes")
def api_nodes_add():
    body = request.get_json(silent=True) or {}
    node_id = body.get("node_id")
    host = (body.get("host") or "").strip()
    port = body.get("port")

    try:
        node_id = int(node_id)
        port = int(port)
    except (TypeError, ValueError):
        return jsonify({"ok": False, "error": "node_id and port must be integers"}), 400

    if not host:
        return jsonify({"ok": False, "error": "host is required"}), 400
    if node_id < 0:
        return jsonify({"ok": False, "error": "node_id must be >= 0"}), 400
    if port <= 0 or port > 65535:
        return jsonify({"ok": False, "error": "port must be between 1 and 65535"}), 400

    nodes = read_nodes()
    if any(n["node_id"] == node_id for n in nodes):
        return jsonify({"ok": False, "error": f"node_id {node_id} already exists"}), 409
    if any(n["port"] == port and n["host"] == host for n in nodes):
        return jsonify({"ok": False, "error": f"{host}:{port} already exists"}), 409

    nodes.append({
        "node_id": node_id,
        "host": host,
        "port": port,
        "target": f"{host}:{port}",
    })

    write_nodes(nodes)
    return jsonify({"ok": True, "nodes": read_nodes()})


@app.delete("/api/nodes/<int:node_id>")
def api_nodes_delete(node_id: int):
    nodes = read_nodes()
    before = len(nodes)
    nodes = [n for n in nodes if n["node_id"] != node_id]
    if len(nodes) == before:
        return jsonify({"ok": False, "error": f"node_id {node_id} not found"}), 404

    write_nodes(nodes)
    return jsonify({"ok": True, "nodes": read_nodes()})


@app.get("/api/stats")
def api_stats():
    target = get_target()
    stub = get_stub(target)
    try:
        t0 = time.time()
        rep = stub.Stats(dht_pb2.StatsRequest(), timeout=2.0)
        dt_ms = (time.time() - t0) * 1000

        nodes = []
        for n in rep.nodes:
            nodes.append({
                "node_id": n.node_id,
                "active": n.active,
                "successor": n.successor,
                "predecessor": n.predecessor,
            })

        return jsonify({
            "ok": True,
            "target": target,
            "latency_ms": round(dt_ms, 2),
            "nodes": nodes,
            "avg_hops": rep.avg_hops,
            "avg_latency_ms": rep.avg_latency_ms,
        })
    except grpc.RpcError as e:
        return grpc_error(e)


@app.post("/api/put")
def api_put():
    target = get_target()
    body = request.get_json(silent=True) or {}
    key = body.get("key")
    value = body.get("value")

    if not key or value is None:
        return jsonify({"ok": False, "error": "JSON body must contain: key, value"}), 400

    stub = get_stub(target)
    try:
        rep = stub.Put(dht_pb2.PutRequest(
            key=key, value=str(value)), timeout=2.0)
        return jsonify({
            "ok": True,
            "target": target,
            "put_ok": bool(rep.ok),
            "responsible_node": rep.responsible_node,
            "message": rep.message,
            "hop_path": list(rep.hop_path),
        })
    except grpc.RpcError as e:
        return grpc_error(e)


@app.get("/api/get")
def api_get():
    target = get_target()
    key = request.args.get("key", "")

    if not key:
        return jsonify({"ok": False, "error": "Missing query param: key"}), 400

    stub = get_stub(target)
    try:
        rep = stub.Get(dht_pb2.GetRequest(key=key), timeout=2.0)
        return jsonify({
            "ok": True,
            "target": target,
            "found": bool(rep.found),
            "responsible_node": rep.responsible_node,
            "message": rep.message,
            "value": rep.value if rep.found else None,
            "hop_path": list(rep.hop_path),
        })
    except grpc.RpcError as e:
        return grpc_error(e)


@app.get("/api/lookup")
def api_lookup():
    target = get_target()
    key = request.args.get("key", "")

    if not key:
        return jsonify({"ok": False, "error": "Missing query param: key"}), 400

    stub = get_stub(target)
    try:
        rep = stub.Lookup(dht_pb2.LookupRequest(key=key), timeout=2.0)
        return jsonify({
            "ok": True,
            "target": target,
            "key": key,
            "key_id": rep.key_id,
            "responsible_node": rep.responsible_node,
            "message": rep.message,
            "hop_path": list(rep.hop_path),
        })
    except grpc.RpcError as e:
        return grpc_error(e)


@app.get("/api/finger")
def api_finger():
    target = get_target()
    stub = get_stub(target)
    try:
        rep = stub.FingerTable(dht_pb2.FingerTableRequest(), timeout=2.0)
        fingers = [{"index": f.index, "start": f.start,
                    "node_id": f.node_id} for f in rep.fingers]
        return jsonify({
            "ok": True,
            "target": target,
            "self_id": rep.self_id,
            "pred": rep.predecessor,
            "succ": rep.successor,
            "m": rep.m,
            "fingers": fingers,
        })
    except grpc.RpcError as e:
        return grpc_error(e)


@app.post("/api/reload_all")
def api_reload_all():
    nodes = read_nodes()
    results = []

    def one(n):
        target = n["target"]
        stub = get_stub(target)
        try:
            rep = stub.ReloadConfig(
                dht_pb2.ReloadConfigRequest(config_path=str(NODES_TXT)),
                timeout=2.0
            )
            return {"target": target, "ok": rep.ok, "message": rep.message}
        except grpc.RpcError as e:
            return {"target": target, "ok": False, "message": f"{e.code().name}: {e.details()}"}

    with ThreadPoolExecutor(max_workers=8) as ex:
        futs = [ex.submit(one, n) for n in nodes]
        for f in as_completed(futs):
            results.append(f.result())

    results.sort(key=lambda x: x["target"])
    return jsonify({"ok": True, "results": results})


@app.get("/api/fingers_all")
def api_fingers_all():
    nodes = read_nodes()
    out = []

    def one(n):
        target = n["target"]
        stub = get_stub(target)
        try:
            rep = stub.FingerTable(dht_pb2.FingerTableRequest(), timeout=2.0)
            return {
                "target": target,
                "ok": True,
                "self_id": rep.self_id,
                "pred": rep.predecessor,
                "succ": rep.successor,
                "m": rep.m,
                "fingers": [{"index": f.index, "start": f.start, "node_id": f.node_id} for f in rep.fingers],
            }
        except grpc.RpcError as e:
            return {"target": target, "ok": False, "error": f"{e.code().name}: {e.details()}"}

    with ThreadPoolExecutor(max_workers=8) as ex:
        futs = [ex.submit(one, n) for n in nodes]
        for f in as_completed(futs):
            out.append(f.result())

    def sort_key(x):
        try:
            return int(x.get("self_id", "999999"))
        except Exception:
            return 999999

    out.sort(key=sort_key)
    return jsonify({"ok": True, "tables": out})


if __name__ == "__main__":
    # IMPORTANT: your server runs on 8000
    app.run(host="0.0.0.0", port=8000, debug=True)
