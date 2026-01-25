#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <mutex>
#include <vector>
#include <chrono>

#include <algorithm>
#ifdef _OPENMP
#include <omp.h>
#endif

#include <grpcpp/grpcpp.h>
#include "dht.grpc.pb.h"

#include "chord.hpp"

static uint32_t HashKey(const std::string &key, uint32_t ring_size)
{
    // ring_size is 2^m; using modulo is fine
    size_t h = std::hash<std::string>{}(key);
    return (uint32_t)(h % ring_size);
}

static void PrependHop(const std::string &me,
                       google::protobuf::RepeatedPtrField<std::string> *hops)
{
    std::vector<std::string> old;
    old.reserve(hops->size());
    for (const auto &s : *hops)
        old.push_back(s);

    hops->Clear();

    // Add first hop
    hops->Add()->assign(me);

    // Re-add the old hops
    for (const auto &s : old)
    {
        hops->Add()->assign(s);
    }
}

static std::vector<int> GetNextSuccessors(
    int self_id,
    int how_many,
    const std::vector<NodeEndpoint> &nodes_sorted)
{
    std::vector<int> out;
    if (nodes_sorted.empty() || how_many <= 0)
        return out;

    int n = (int)nodes_sorted.size();
    how_many = std::min(how_many, n - 1); // can't replicate to self

    int self_idx = -1;
    for (int i = 0; i < n; i++)
    {
        if (nodes_sorted[i].id == self_id)
        {
            self_idx = i;
            break;
        }
    }
    if (self_idx < 0)
        return out;

    out.reserve(how_many);
    for (int step = 1; step <= how_many; step++)
    {
        out.push_back(nodes_sorted[(self_idx + step) % n].id);
    }
    return out;
}

class DhtServiceImpl final : public dht::DHT::Service
{
public:
    explicit DhtServiceImpl(ChordState st, int replicas, std::string config_path)
        : state_(std::move(st)),
          replicas_(replicas),
          config_path_(std::move(config_path)) {}

    grpc::Status Put(grpc::ServerContext *,
                     const dht::PutRequest *req,
                     dht::PutReply *rep) override
    {

        ChordState st = SnapshotState();
        uint32_t key_id = HashKey(req->key(), st.ring_size);

        int responsible = SuccessorOf(key_id, st.nodes_sorted, st.ring_size);

        // Responsible if this node is the successor of key_id
        if (responsible == st.self_id)
        {
            // Store locally
            {
                std::lock_guard<std::mutex> lock(mu_);
                kv_[req->key()] = req->value();
            }

            // If this PUT is already a replica write, stop here (no re-replication)
            if (req->is_replica())
            {
                rep->set_ok(true);
                rep->set_responsible_node(std::to_string(st.self_id));
                rep->clear_hop_path();
                rep->add_hop_path(std::to_string(st.self_id));
                rep->set_message("Stored REPLICA key=" + req->key() +
                                 " (key_id=" + std::to_string(key_id) + ")");
                std::cout << "[REPLICA] stored key=" << req->key()
                          << " at node " << st.self_id << std::endl;

                return grpc::Status::OK;
            }

            // Replicate to next successors (replicas_ includes the primary copy)
            int fanout = std::max(0, replicas_ - 1);
            auto succ_ids = GetNextSuccessors(st.self_id, fanout, st.nodes_sorted);

            int replicated_ok = 0;

// Parallel fan-out replication using OpenMP (falls back to serial if OpenMP disabled)
#pragma omp parallel for reduction(+ : replicated_ok)
            for (int i = 0; i < (int)succ_ids.size(); i++)
            {
                int sid = succ_ids[i];
                auto it2 = st.by_id.find(sid);
                if (it2 == st.by_id.end())
                    continue;

                dht::PutRequest rreq;
                rreq.set_key(req->key());
                rreq.set_value(req->value());
                rreq.set_is_replica(true);

                dht::PutReply rrep;
                grpc::ClientContext rctx;
                rctx.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(2));

                auto channel = grpc::CreateChannel(it2->second.addr(), grpc::InsecureChannelCredentials());
                auto stub = dht::DHT::NewStub(channel);

                auto st = stub->Put(&rctx, rreq, &rrep);
                if (st.ok() && rrep.ok())
                {
                    replicated_ok += 1;
                }
            }

            rep->set_ok(true);
            rep->set_responsible_node(std::to_string(st.self_id));
            rep->clear_hop_path();
            rep->add_hop_path(std::to_string(st.self_id));

            rep->set_message(
                "Stored key=" + req->key() +
                " (key_id=" + std::to_string(key_id) + "), replicated to " +
                std::to_string(replicated_ok) + "/" + std::to_string((int)succ_ids.size()) +
                " successors");

            return grpc::Status::OK;
        }

        // Route to next hop using finger table
        int next = ClosestPrecedingFinger(st.self_id, key_id, st.finger, st.ring_size);
        if (next == st.self_id)
            next = st.successor_id; // fallback

        auto it = st.by_id.find(next);
        if (it == st.by_id.end())
        {
            rep->set_ok(false);
            rep->set_message("Routing error: next hop not found");
            return grpc::Status(grpc::StatusCode::INTERNAL, "next hop not found");
        }

        dht::PutReply downstream;
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(2));

        auto channel = grpc::CreateChannel(it->second.addr(), grpc::InsecureChannelCredentials());
        auto stub = dht::DHT::NewStub(channel);

        auto status = stub->Put(&ctx, *req, &downstream);
        if (!status.ok())
        {
            rep->set_ok(false);
            rep->set_message("Forward PUT failed: " + status.error_message());
            return status;
        }

        rep->CopyFrom(downstream);
        PrependHop(std::to_string(st.self_id), rep->mutable_hop_path());
        return grpc::Status::OK;
    }

    grpc::Status Lookup(grpc::ServerContext *,
                        const dht::LookupRequest *req,
                        dht::LookupReply *rep) override
    {
        ChordState st = SnapshotState();
        uint32_t key_id = HashKey(req->key(), st.ring_size);

        int responsible = SuccessorOf(key_id, st.nodes_sorted, st.ring_size);

        // if responsible is self, finish
        if (responsible == st.self_id)
        {
            rep->set_key_id(key_id);
            rep->set_responsible_node(std::to_string(st.self_id));
            rep->clear_hop_path();
            rep->add_hop_path(std::to_string(st.self_id));
            rep->set_message("Lookup done at responsible node");
            return grpc::Status::OK;
        }

        // forward using Chord routing
        int next = ClosestPrecedingFinger(st.self_id, key_id, st.finger, st.ring_size);
        if (next == st.self_id)
            next = st.successor_id;

        auto it = st.by_id.find(next);
        if (it == st.by_id.end())
        {
            rep->set_message("Routing error: next hop not found");
            return grpc::Status(grpc::StatusCode::INTERNAL, "next hop not found");
        }

        dht::LookupReply downstream;
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(2));

        auto channel = grpc::CreateChannel(it->second.addr(), grpc::InsecureChannelCredentials());
        auto stub = dht::DHT::NewStub(channel);

        auto status = stub->Lookup(&ctx, *req, &downstream);
        if (!status.ok())
        {
            rep->set_message("Forward LOOKUP failed: " + status.error_message());
            return status;
        }

        rep->CopyFrom(downstream);
        PrependHop(std::to_string(st.self_id), rep->mutable_hop_path());
        return grpc::Status::OK;
    }

    grpc::Status Get(grpc::ServerContext *,
                     const dht::GetRequest *req,
                     dht::GetReply *rep) override
    {
        ChordState st = SnapshotState();
        uint32_t key_id = HashKey(req->key(), st.ring_size);

        int responsible = SuccessorOf(key_id, st.nodes_sorted, st.ring_size);

        if (responsible == st.self_id)
        {
            bool found = false;
            std::string val;
            {
                std::lock_guard<std::mutex> lock(mu_);
                auto it = kv_.find(req->key());
                if (it != kv_.end())
                {
                    found = true;
                    val = it->second;
                }
            }
            rep->set_found(found);
            rep->set_responsible_node(std::to_string(st.self_id));
            rep->clear_hop_path();
            rep->add_hop_path(std::to_string(st.self_id));
            rep->set_message(found
                                 ? ("Found key=" + req->key() + " (key_id=" + std::to_string(key_id) + ")")
                                 : ("Key not found: " + req->key() + " (key_id=" + std::to_string(key_id) + ")"));
            if (found)
                rep->set_value(val);
            return grpc::Status::OK;
        }

        int next = ClosestPrecedingFinger(st.self_id, key_id, st.finger, st.ring_size);
        if (next == st.self_id)
            next = st.successor_id;

        auto it = st.by_id.find(next);
        if (it == st.by_id.end())
        {
            rep->set_found(false);
            rep->set_message("Routing error: next hop not found");
            return grpc::Status(grpc::StatusCode::INTERNAL, "next hop not found");
        }

        dht::GetReply downstream;
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(2));

        auto channel = grpc::CreateChannel(it->second.addr(), grpc::InsecureChannelCredentials());
        auto stub = dht::DHT::NewStub(channel);

        auto status = stub->Get(&ctx, *req, &downstream);
        if (!status.ok())
        {
            rep->set_found(false);
            rep->set_message("Forward GET failed: " + status.error_message());
            return status;
        }

        rep->CopyFrom(downstream);
        PrependHop(std::to_string(st.self_id), rep->mutable_hop_path());
        return grpc::Status::OK;
    }

    grpc::Status Stats(grpc::ServerContext *,
                       const dht::StatsRequest *,
                       dht::StatsReply *rep) override
    {
        ChordState st = SnapshotState();
        // Static membership stats
        rep->clear_nodes();
        for (size_t i = 0; i < st.nodes_sorted.size(); i++)
        {
            const auto &cur = st.nodes_sorted[i];
            const auto &succ = st.nodes_sorted[(i + 1) % st.nodes_sorted.size()];
            const auto &pred = st.nodes_sorted[(i + st.nodes_sorted.size() - 1) % st.nodes_sorted.size()];

            auto *n = rep->add_nodes();
            n->set_node_id(std::to_string(cur.id));
            n->set_active(true);
            n->set_successor(std::to_string(succ.id));
            n->set_predecessor(std::to_string(pred.id));
        }
        rep->set_avg_hops(0.0);
        rep->set_avg_latency_ms(0.0);
        return grpc::Status::OK;
    }

    grpc::Status FingerTable(grpc::ServerContext *,
                             const dht::FingerTableRequest *,
                             dht::FingerTableReply *rep) override
    {
        ChordState st = SnapshotState();
        rep->set_self_id(std::to_string(st.self_id));
        rep->set_predecessor(std::to_string(st.predecessor_id));
        rep->set_successor(std::to_string(st.successor_id));
        rep->set_m(st.m);

        rep->clear_fingers();
        for (uint32_t i = 0; i < (uint32_t)st.finger.size(); i++)
        {
            uint32_t start = (st.self_id + (1u << i)) % st.ring_size;

            auto *e = rep->add_fingers();
            e->set_index(i);
            e->set_start(start);
            e->set_node_id(std::to_string(st.finger[i]));
        }
        return grpc::Status::OK;
    }

    grpc::Status ReloadConfig(grpc::ServerContext *,
                              const dht::ReloadConfigRequest *req,
                              dht::ReloadConfigReply *rep) override
    {
        std::string path = req->config_path().empty() ? config_path_ : req->config_path();

        std::string err;
        bool ok = ReloadFromConfig(path, err);

        rep->set_ok(ok);
        rep->set_message(ok ? "reloaded config" : ("reload failed: " + err));

        // return updated state
        ChordState st = SnapshotState();
        rep->set_self_id(std::to_string(st.self_id));
        rep->set_predecessor(std::to_string(st.predecessor_id));
        rep->set_successor(std::to_string(st.successor_id));
        rep->set_node_count((uint32_t)st.nodes_sorted.size());

        return grpc::Status::OK;
    }
    

private:
    ChordState state_;
    int replicas_ = 1; // 1 means no replication; 3 means store on self + 2 successors
    std::mutex mu_;
    std::unordered_map<std::string, std::string> kv_;
    std::mutex state_mu_;
    std::string config_path_;

    ChordState SnapshotState()
    {
        std::lock_guard<std::mutex> lk(state_mu_);
        return state_;
    }
    bool ReloadFromConfig(const std::string &path, std::string &err)
    {
        std::vector<NodeEndpoint> nodes;
        try
        {
            nodes = LoadConfig(path); // <-- IMPORTANT: reuse your existing loader
        }
        catch (const std::exception &e)
        {
            err = e.what();
            return false;
        }

        // validate self is present
        bool found_self = false;
        for (auto &n : nodes)
            if (n.id == state_.self_id)
                found_self = true;
        if (!found_self)
        {
            err = "self id not present in " + path;
            return false;
        }

        // rebuild a fresh state
        ChordState newst;
        newst.self_id = state_.self_id;
        newst.m = state_.m;
        newst.ring_size = state_.ring_size;
        newst.nodes_sorted = nodes;

        newst.by_id.clear();
        for (auto &n : nodes)
            newst.by_id[n.id] = n;

        newst.predecessor_id = PredecessorOf(newst.self_id, newst.nodes_sorted);
        newst.successor_id = SuccessorOf(((uint32_t)newst.self_id + 1u) % newst.ring_size,
                                         newst.nodes_sorted, newst.ring_size);
        newst.finger = BuildFingerTable(newst.self_id, newst.m, newst.nodes_sorted, newst.ring_size);

        // swap in atomically (with your mutex)
        {
            std::lock_guard<std::mutex> lk(mu_);
            state_ = std::move(newst);
            config_path_ = path;
        }
        return true;
    }
};

int main(int argc, char **argv)
{
    int id = -1;
    int port = 50051;
    int m = 8;
    int replicas = 1;

    std::string config = "nodes.txt";

    for (int i = 1; i < argc; i++)
    {
        std::string arg = argv[i];
        if (arg == "--id" && i + 1 < argc)
            id = std::stoi(argv[++i]);
        else if (arg == "--port" && i + 1 < argc)
            port = std::stoi(argv[++i]);
        else if (arg == "--m" && i + 1 < argc)
            m = std::stoi(argv[++i]);
        else if (arg == "--config" && i + 1 < argc)
            config = argv[++i];
        else if (arg == "--replicas" && i + 1 < argc)
            replicas = std::stoi(argv[++i]);
    }

    if (id < 0)
    {
        std::cerr << "Usage: dht_node --id <int> --port <int> [--m <bits>] [--config <path>] [--replicas <int>]\n";
        return 1;
    }
    if (m < 2 || m > 20)
    {
        std::cerr << "Pick m in [2..20] for demo sanity.\n";
        return 1;
    }

    uint32_t ring_size = 1u << m;

    std::vector<NodeEndpoint> nodes;
    try
    {
        nodes = LoadConfig(config);
    }
    catch (const std::exception &e)
    {
        std::cerr << "Config error: " << e.what() << "\n";
        return 1;
    }

    // Ensure self exists in config
    bool found_self = false;
    for (auto &n : nodes)
        if (n.id == id)
            found_self = true;
    if (!found_self)
    {
        std::cerr << "Self id " << id << " not present in " << config << "\n";
        return 1;
    }

    // Build state
    ChordState st;
    st.self_id = id;
    st.m = m;
    st.ring_size = ring_size;
    st.nodes_sorted = nodes;
    for (auto &n : nodes)
        st.by_id[n.id] = n;

    st.predecessor_id = PredecessorOf(id, st.nodes_sorted);
    // successor is successor of (id+1) effectively; easiest:
    st.successor_id = SuccessorOf(((uint32_t)id + 1u) % ring_size, st.nodes_sorted, ring_size);
    st.finger = BuildFingerTable(id, m, st.nodes_sorted, ring_size);

    std::cout << "node up | id=" << id << " | grpc=0.0.0.0:" << port << " | m=" << m << "\n";
    std::cout << "pred=" << st.predecessor_id << " succ=" << st.successor_id << "\n";
    std::cout << "finger: ";
    for (int i = 0; i < (int)st.finger.size(); i++)
    {
        std::cout << "[" << i << "]=" << st.finger[i] << " ";
    }
    std::cout << "\n";

    std::string address = "0.0.0.0:" + std::to_string(port);
    DhtServiceImpl service(st, replicas, config);
    grpc::ServerBuilder builder;
    builder.AddListeningPort(address, grpc::InsecureServerCredentials());
    builder.RegisterService(&service);

    std::unique_ptr<grpc::Server> server(builder.BuildAndStart());

    server->Wait();
    return 0;
}
