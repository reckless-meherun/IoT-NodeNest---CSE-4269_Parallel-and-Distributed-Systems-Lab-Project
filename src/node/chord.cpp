#include "chord.hpp"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <stdexcept>

// ---------- Config ----------
std::vector<NodeEndpoint> LoadConfig(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot open config file: " + path);

    std::vector<NodeEndpoint> nodes;
    std::string line;
    while (std::getline(in, line)) {
        // Trim simple comments/blank
        if (line.empty()) continue;
        if (line[0] == '#') continue;

        std::istringstream iss(line);
        NodeEndpoint n;
        if (!(iss >> n.id >> n.host >> n.port)) continue;
        nodes.push_back(n);
    }
    if (nodes.empty()) throw std::runtime_error("Config has no nodes: " + path);

    // sort + unique by id
    std::sort(nodes.begin(), nodes.end(), [](const NodeEndpoint& a, const NodeEndpoint& b){
        return a.id < b.id;
    });
    for (size_t i = 1; i < nodes.size(); i++) {
        if (nodes[i].id == nodes[i-1].id) {
            throw std::runtime_error("Duplicate node id in config: " + std::to_string(nodes[i].id));
        }
    }
    return nodes;
}

// ---------- Ring interval helpers ----------
static inline uint32_t Mod(uint32_t x, uint32_t ring_size) {
    return (ring_size == 0) ? x : (x % ring_size);
}

bool InOpenClosed(uint32_t x, uint32_t a, uint32_t b, uint32_t ring_size) {
    x = Mod(x, ring_size); a = Mod(a, ring_size); b = Mod(b, ring_size);
    if (a < b) return (a < x && x <= b);
    if (a > b) return (x > a || x <= b); // wrap
    // a == b : (a,b] is whole ring except a? In Chord, treat as true for responsibility edge cases.
    return x != a;
}

bool InOpenOpen(uint32_t x, uint32_t a, uint32_t b, uint32_t ring_size) {
    x = Mod(x, ring_size); a = Mod(a, ring_size); b = Mod(b, ring_size);
    if (a < b) return (a < x && x < b);
    if (a > b) return (x > a || x < b); // wrap
    // a == b : (a,b) is whole ring except a
    return x != a;
}

// ---------- Chord lookups ----------
int SuccessorOf(uint32_t key_id, const std::vector<NodeEndpoint>& sorted, uint32_t ring_size) {
    (void)ring_size;
    // first node with id >= key_id else wrap to first
    for (const auto& n : sorted) {
        if ((uint32_t)n.id >= key_id) return n.id;
    }
    return sorted.front().id;
}

int PredecessorOf(int node_id, const std::vector<NodeEndpoint>& sorted) {
    // predecessor in sorted ring
    int idx = -1;
    for (int i = 0; i < (int)sorted.size(); i++) {
        if (sorted[i].id == node_id) { idx = i; break; }
    }
    if (idx == -1) throw std::runtime_error("Self id not found in config: " + std::to_string(node_id));
    int pred = (idx == 0) ? sorted.back().id : sorted[idx-1].id;
    return pred;
}

std::vector<int> BuildFingerTable(int self_id, int m, const std::vector<NodeEndpoint>& sorted, uint32_t ring_size) {
    std::vector<int> finger;
    finger.reserve(m);
    uint32_t self = (uint32_t)self_id;

    for (int i = 0; i < m; i++) {
        uint32_t start = (self + (1u << i)) % ring_size; // n + 2^i
        int succ = SuccessorOf(start, sorted, ring_size);
        finger.push_back(succ);
    }
    return finger;
}

int ClosestPrecedingFinger(int self_id, uint32_t key_id, const std::vector<int>& finger, uint32_t ring_size) {
    uint32_t self = (uint32_t)self_id;
    for (int i = (int)finger.size() - 1; i >= 0; i--) {
        uint32_t f = (uint32_t)finger[i];
        if ((int)f == self_id) continue;
        if (InOpenOpen(f, self, key_id, ring_size)) return (int)f;
    }
    return self_id; // means: none better
}
