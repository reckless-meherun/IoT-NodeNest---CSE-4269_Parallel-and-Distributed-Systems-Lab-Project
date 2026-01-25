#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdint>

struct NodeEndpoint {
    int id = -1;
    std::string host;
    int port = -1;

    std::string addr() const { return host + ":" + std::to_string(port); }
};

struct ChordState {
    int self_id = -1;
    int m = 8;                 // ID bits
    uint32_t ring_size = 256;  // 2^m
    std::vector<NodeEndpoint> nodes_sorted;            // sorted by id
    std::unordered_map<int, NodeEndpoint> by_id;       // id -> endpoint

    int successor_id = -1;
    int predecessor_id = -1;
    std::vector<int> finger;   // finger[i] = node id
};

// Config
std::vector<NodeEndpoint> LoadConfig(const std::string& path);

// Ring interval helpers (Chord-style)
bool InOpenClosed(uint32_t x, uint32_t a, uint32_t b, uint32_t ring_size); // (a, b]
bool InOpenOpen(uint32_t x, uint32_t a, uint32_t b, uint32_t ring_size);   // (a, b)

// Chord lookups
int SuccessorOf(uint32_t key_id, const std::vector<NodeEndpoint>& sorted, uint32_t ring_size);
int PredecessorOf(int node_id, const std::vector<NodeEndpoint>& sorted);

// Finger table + routing
std::vector<int> BuildFingerTable(int self_id, int m, const std::vector<NodeEndpoint>& sorted, uint32_t ring_size);
int ClosestPrecedingFinger(int self_id, uint32_t key_id, const std::vector<int>& finger, uint32_t ring_size);
