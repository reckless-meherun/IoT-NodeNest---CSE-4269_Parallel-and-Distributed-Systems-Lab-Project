#include <mpi.h>

#include <iostream>
#include <unordered_map>
#include <vector>
#include <string>
#include <sstream>
#include <cstring>
#include <algorithm>
#include <fstream>

#include "../node/chord.hpp"   // NodeEndpoint, ChordState, SuccessorOf, PredecessorOf, BuildFingerTable, ClosestPrecedingFinger

static uint32_t HashKey(const std::string &key, uint32_t ring_size) {
    size_t h = std::hash<std::string>{}(key);
    return (uint32_t)(h % ring_size);
}

enum Op : int {
    OP_PUT = 1,
    OP_GET = 2,
    OP_LOOKUP = 3,
    OP_REPLY = 4,
    OP_SHUTDOWN = 9
};

// POD-only (so we can MPI_Send raw bytes)
struct Msg {
    int op = 0;
    int req_id = 0;
    int origin_rank = 0;
    int hop_count = 0;
    int path[64];

    uint32_t key_id = 0;
    int found = 0;

    char key[64];
    char value[256];
};

static void AppendHop(Msg &m, int node_id) {
    if (m.hop_count < 64) m.path[m.hop_count++] = node_id;
}

static int RankOfId(int node_id, const std::unordered_map<int,int> &id_to_rank) {
    auto it = id_to_rank.find(node_id);
    if (it == id_to_rank.end()) return -1;
    return it->second;
}

static void SendMsg(int dest_rank, const Msg &m) {
    MPI_Send((void*)&m, (int)sizeof(Msg), MPI_BYTE, dest_rank, 0, MPI_COMM_WORLD);
}

static void RecvMsgBlocking(Msg &out) {
    MPI_Status st;
    MPI_Recv((void*)&out, (int)sizeof(Msg), MPI_BYTE, MPI_ANY_SOURCE, 0, MPI_COMM_WORLD, &st);
}

static void HandleRequest(
    const Msg &in,
    const ChordState &state,
    std::unordered_map<std::string,std::string> &kv,
    const std::unordered_map<int,int> &id_to_rank)
{
    Msg m = in;
    AppendHop(m, state.self_id);

    int responsible = SuccessorOf(m.key_id, state.nodes_sorted, state.ring_size);

    if (responsible == state.self_id) {
        Msg rep{};
        rep.op = OP_REPLY;
        rep.req_id = m.req_id;
        rep.origin_rank = m.origin_rank;
        rep.key_id = m.key_id;
        rep.found = 0;

        std::memset(rep.key, 0, sizeof(rep.key));
        std::memset(rep.value, 0, sizeof(rep.value));
        std::strncpy(rep.key, m.key, sizeof(rep.key)-1);

        rep.hop_count = m.hop_count;
        for (int i = 0; i < m.hop_count; i++) rep.path[i] = m.path[i];

        if (m.op == OP_PUT) {
            kv[std::string(m.key)] = std::string(m.value);
            rep.found = 1;
            std::snprintf(rep.value, sizeof(rep.value), "OK (stored at node %d)", state.self_id);
        } else if (m.op == OP_GET) {
            auto it = kv.find(std::string(m.key));
            if (it != kv.end()) {
                rep.found = 1;
                std::strncpy(rep.value, it->second.c_str(), sizeof(rep.value)-1);
            } else {
                rep.found = 0;
                std::snprintf(rep.value, sizeof(rep.value), "NOT_FOUND at node %d", state.self_id);
            }
        } else if (m.op == OP_LOOKUP) {
            rep.found = 1;
            std::snprintf(rep.value, sizeof(rep.value), "RESPONSIBLE=%d", state.self_id);
        }

        SendMsg(rep.origin_rank, rep);
        return;
    }

    int next = ClosestPrecedingFinger(state.self_id, m.key_id, state.finger, state.ring_size);
    if (next == state.self_id) next = state.successor_id;

    int next_rank = RankOfId(next, id_to_rank);
    if (next_rank < 0) {
        Msg rep{};
        rep.op = OP_REPLY;
        rep.req_id = m.req_id;
        rep.origin_rank = m.origin_rank;
        rep.key_id = m.key_id;
        rep.found = 0;

        std::memset(rep.key, 0, sizeof(rep.key));
        std::memset(rep.value, 0, sizeof(rep.value));
        std::strncpy(rep.key, m.key, sizeof(rep.key)-1);

        rep.hop_count = m.hop_count;
        for (int i = 0; i < m.hop_count; i++) rep.path[i] = m.path[i];
        std::snprintf(rep.value, sizeof(rep.value), "ROUTING_ERROR (next hop missing)");

        SendMsg(rep.origin_rank, rep);
        return;
    }

    SendMsg(next_rank, m);
}

static std::string HopPathToString(const Msg &m) {
    std::ostringstream oss;
    for (int i = 0; i < m.hop_count; i++) {
        if (i) oss << " -> ";
        oss << m.path[i];
    }
    return oss.str();
}

static std::string Trim(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && std::isspace((unsigned char)s[a])) a++;
    size_t b = s.size();
    while (b > a && std::isspace((unsigned char)s[b-1])) b--;
    return s.substr(a, b-a);
}

static bool ParseWorkloadLine(
    const std::string &line_in,
    const ChordState &st,
    int req_id,
    Msg &out_req,
    std::string &err)
{
    std::string line = Trim(line_in);
    if (line.empty()) return false;
    if (!line.empty() && line[0] == '#') return false;

    std::istringstream iss(line);
    std::string cmd;
    iss >> cmd;
    if (cmd.empty()) return false;

    Msg req{};
    req.origin_rank = 0;
    req.req_id = req_id;
    req.hop_count = 0;
    std::memset(req.key, 0, sizeof(req.key));
    std::memset(req.value, 0, sizeof(req.value));

    if (cmd == "put") {
        std::string key;
        iss >> key;
        std::string value;
        std::getline(iss, value);
        if (!value.empty() && value[0] == ' ') value.erase(0, 1);

        if (key.empty() || value.empty()) {
            err = "Usage: put <key> <value>";
            return false;
        }

        req.op = OP_PUT;
        req.key_id = HashKey(key, st.ring_size);
        std::strncpy(req.key, key.c_str(), sizeof(req.key)-1);
        std::strncpy(req.value, value.c_str(), sizeof(req.value)-1);

        out_req = req;
        return true;
    }

    if (cmd == "get" || cmd == "lookup") {
        std::string key;
        iss >> key;
        if (key.empty()) {
            err = std::string("Usage: ") + cmd + " <key>";
            return false;
        }

        req.op = (cmd == "get") ? OP_GET : OP_LOOKUP;
        req.key_id = HashKey(key, st.ring_size);
        std::strncpy(req.key, key.c_str(), sizeof(req.key)-1);

        out_req = req;
        return true;
    }

    err = "Unknown command: " + cmd;
    return false;
}

// Rank0 injects request into its node, then waits for the matching reply,
// while still behaving like a node and handling forwarded requests.
static Msg ExecuteOneOnRank0(
    const Msg &req,
    const ChordState &st,
    std::unordered_map<std::string,std::string> &kv,
    const std::unordered_map<int,int> &id_to_rank,
    bool print_reply)
{
    HandleRequest(req, st, kv, id_to_rank);

    while (true) {
        Msg incoming{};
        RecvMsgBlocking(incoming);

        if (incoming.op == OP_SHUTDOWN) {
            // In practice rank0 shouldn't receive this, but handle gracefully.
            Msg rep{};
            rep.op = OP_REPLY;
            rep.req_id = req.req_id;
            rep.origin_rank = 0;
            rep.found = 0;
            std::snprintf(rep.value, sizeof(rep.value), "SHUTDOWN");
            return rep;
        }

        if (incoming.op == OP_REPLY && incoming.req_id == req.req_id) {
            if (print_reply) {
                std::cout << "[REPLY] key=" << incoming.key
                          << " | found=" << incoming.found
                          << " | value=" << incoming.value
                          << " | hops=" << incoming.hop_count
                          << " | path=" << HopPathToString(incoming)
                          << "\n";
            }
            return incoming;
        }

        // Otherwise: rank0 is also a node; process forwarded requests
        if (incoming.op == OP_PUT || incoming.op == OP_GET || incoming.op == OP_LOOKUP) {
            HandleRequest(incoming, st, kv, id_to_rank);
        }
    }
}

int main(int argc, char **argv) {
    MPI_Init(&argc, &argv);

    int rank = 0, size = 0;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    std::string config = "nodes.txt";
    int m_bits = 8;

    std::string workload_path;
    bool summary = false;

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--config" && i + 1 < argc) config = argv[++i];
        else if (a == "--m" && i + 1 < argc) m_bits = std::stoi(argv[++i]);
        else if (a == "--workload" && i + 1 < argc) workload_path = argv[++i];
        else if (a == "--summary") summary = true;
    }

    std::vector<NodeEndpoint> all = LoadConfig(config);

    if (size > (int)all.size()) {
        if (rank == 0) {
            std::cerr << "[MPI] ERROR: mpirun -np " << size
                      << " but config only has " << all.size() << " nodes.\n";
        }
        MPI_Finalize();
        return 1;
    }

    std::vector<NodeEndpoint> nodes(all.begin(), all.begin() + size);

    std::unordered_map<int,int> id_to_rank;
    for (int r = 0; r < size; r++) id_to_rank[nodes[r].id] = r;

    ChordState st;
    st.self_id = nodes[rank].id;
    st.m = m_bits;
    st.ring_size = (uint32_t)(1u << m_bits);
    st.nodes_sorted = nodes;
    for (auto &n : nodes) st.by_id[n.id] = n;

    st.successor_id = SuccessorOf((uint32_t)st.self_id + 1, st.nodes_sorted, st.ring_size);
    st.predecessor_id = PredecessorOf(st.self_id, st.nodes_sorted);
    st.finger = BuildFingerTable(st.self_id, st.m, st.nodes_sorted, st.ring_size);

    std::unordered_map<std::string,std::string> kv;

    if (rank == 0) {
        std::cout << "[MPI] dht_mpi up | ranks=" << size << " | m=" << m_bits
                  << " | entry_node_id=" << st.self_id << "\n";
    }

    // --------------------
    // HEADLESS WORKLOAD MODE
    // --------------------
    if (!workload_path.empty()) {
        if (rank == 0) {
            std::ifstream fin(workload_path);
            if (!fin) {
                std::cerr << "[MPI] ERROR: cannot open workload file: " << workload_path << "\n";
                // shutdown others and exit
                Msg s{}; s.op = OP_SHUTDOWN;
                for (int r = 1; r < size; r++) SendMsg(r, s);
                MPI_Finalize();
                return 1;
            }

            long long ops = 0;
            long long ok = 0;
            long long sum_hops = 0;
            double sum_lat_ms = 0.0;

            int req_id = 1;
            std::string line;

            while (std::getline(fin, line)) {
                Msg req{};
                std::string err;
                bool parsed = ParseWorkloadLine(line, st, req_id, req, err);
                if (!parsed) {
                    if (!err.empty()) {
                        std::cerr << "[WORKLOAD] skip line (bad): " << err << " | line: " << line << "\n";
                    }
                    continue;
                }

                ops++;
                double t0 = MPI_Wtime();
                Msg rep = ExecuteOneOnRank0(req, st, kv, id_to_rank, /*print_reply=*/false);
                double t1 = MPI_Wtime();

                double lat_ms = (t1 - t0) * 1000.0;
                sum_lat_ms += lat_ms;
                sum_hops += rep.hop_count;
                if (rep.found) ok++;

                req_id++;
            }

            if (summary) {
                std::cout << "\n[MPI] Workload summary\n";
                std::cout << "  ops        : " << ops << "\n";
                std::cout << "  success    : " << ok << "\n";
                std::cout << "  avg_hops   : " << (ops ? (double)sum_hops / (double)ops : 0.0) << "\n";
                std::cout << "  avg_lat_ms : " << (ops ? (double)sum_lat_ms / (double)ops : 0.0) << "\n";
            } else {
                std::cout << "[MPI] workload done (use --summary to print stats)\n";
            }

            // shutdown others
            Msg s{}; s.op = OP_SHUTDOWN;
            for (int r = 1; r < size; r++) SendMsg(r, s);

            std::cout << "[MPI] shutdown.\n";
            MPI_Finalize();
            return 0;
        } else {
            // Other ranks: process messages until shutdown
            while (true) {
                Msg incoming{};
                RecvMsgBlocking(incoming);

                if (incoming.op == OP_SHUTDOWN) break;

                if (incoming.op == OP_PUT || incoming.op == OP_GET || incoming.op == OP_LOOKUP) {
                    HandleRequest(incoming, st, kv, id_to_rank);
                }
            }

            MPI_Finalize();
            return 0;
        }
    }

    // --------------------
    // INTERACTIVE MODE (default)
    // --------------------
    if (rank == 0) {
        std::cout << "[MPI] Demo commands on rank0:\n"
                  << "  put <key> <value>\n"
                  << "  get <key>\n"
                  << "  lookup <key>\n"
                  << "  quit\n\n";
    }

    int next_req_id = 1;
    bool quitting = false;

    while (!quitting) {
        if (rank == 0) {
            std::string line;
            std::cout << "> " << std::flush;
            if (!std::getline(std::cin, line)) line = "quit";

            std::string trimmed = Trim(line);
            if (trimmed == "quit") {
                Msg s{}; s.op = OP_SHUTDOWN;
                for (int r = 1; r < size; r++) SendMsg(r, s);
                quitting = true;
                continue;
            }

            Msg req{};
            std::string err;
            bool parsed = ParseWorkloadLine(trimmed, st, next_req_id, req, err);
            if (!parsed) {
                if (!err.empty()) std::cout << err << "\n";
                continue;
            }

            ExecuteOneOnRank0(req, st, kv, id_to_rank, /*print_reply=*/true);
            next_req_id++;

        } else {
            Msg incoming{};
            RecvMsgBlocking(incoming);

            if (incoming.op == OP_SHUTDOWN) {
                quitting = true;
                continue;
            }

            if (incoming.op == OP_PUT || incoming.op == OP_GET || incoming.op == OP_LOOKUP) {
                HandleRequest(incoming, st, kv, id_to_rank);
            }
        }
    }

    if (rank == 0) std::cout << "[MPI] shutdown.\n";
    MPI_Finalize();
    return 0;
}
