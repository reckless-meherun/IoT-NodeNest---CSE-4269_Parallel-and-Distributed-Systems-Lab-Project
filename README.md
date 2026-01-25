# IoT NodeNest (PDS Project)

## Build (C++)
```bash
cmake -S . -B build
cmake --build build -j

# on 4 terminals 
Commands to run 4 nodes
./build/dht_node --id 10 --port 50051 --m 8 --config nodes.txt
./build/dht_node --id 30 --port 50052 --m 8 --config nodes.txt
./build/dht_node --id 90 --port 50053 --m 8 --config nodes.txt
./build/dht_node --id 150 --port 50054 --m 8 --config nodes.txt

Or 
python3 scripts/node_supervisor.py --watch --config nodes.txt --m 8 --replicas 3 --bin ./build/dht_node --gateway http://127.0.0.1:8000

# on another terminal
Client:
./build/dht_client --target localhost:50051 stats

Finger table:
./build/dht_client --target localhost:50051 finger

Put:
./build/dht_client --target localhost:50051 put thermo-7 '{"room":"Lab-2","temp":27.1}'

Get: (Try from a different node)
./build/dht_client --target localhost:50054 get thermo-7

LookUp:
./build/dht_client --target localhost:50051 lookup thermo-7

# another terminal
source gateway/.venv/bin/activate
python -m gateway.server.app

# another terminal
npm run dev