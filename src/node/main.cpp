#include <iostream>
#include <memory>
#include <string>

#include <grpcpp/grpcpp.h>
#include "dht.grpc.pb.h"

#include <unordered_map>
#include <mutex>

class DhtServiceImpl final : public dht::DHT::Service {
public:
    grpc::Status Put(grpc::ServerContext*,
                     const dht::PutRequest* req,
                     dht::PutReply* rep) override {
        {
            std::lock_guard<std::mutex> lock(mu_);
            kv_[req->key()] = req->value();
        }
        rep->set_ok(true);
        rep->set_responsible_node("node-1");
        rep->clear_hop_path();
        rep->add_hop_path("node-1");
        rep->set_message("Stored key=" + req->key());
        return grpc::Status::OK;
    }

    grpc::Status Get(grpc::ServerContext*,
                     const dht::GetRequest* req,
                     dht::GetReply* rep) override {
        std::string val;
        bool found = false;
        {
            std::lock_guard<std::mutex> lock(mu_);
            auto it = kv_.find(req->key());
            if (it != kv_.end()) {
                found = true;
                val = it->second;
            }
        }

        rep->set_found(found);
        rep->set_responsible_node("node-1");
        rep->clear_hop_path();
        rep->add_hop_path("node-1");
        rep->set_message(found ? "Found key=" + req->key() : "Key not found: " + req->key());
        if (found) rep->set_value(val);

        return grpc::Status::OK;
    }

    grpc::Status Stats(grpc::ServerContext*,
                       const dht::StatsRequest*,
                       dht::StatsReply* rep) override {
        auto* n = rep->add_nodes();
        n->set_node_id("node-1");
        n->set_active(true);
        n->set_successor("node-1");
        n->set_predecessor("node-1");
        rep->set_avg_hops(1.0);
        rep->set_avg_latency_ms(0.0);
        return grpc::Status::OK;
    }

private:
    std::mutex mu_;
    std::unordered_map<std::string, std::string> kv_;
};

int main(int argc, char** argv) {
    int id = -1;
    int port = 50051;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--id" && i + 1 < argc) id = std::stoi(argv[++i]);
        else if (arg == "--port" && i + 1 < argc) port = std::stoi(argv[++i]);
    }

    std::string address = "0.0.0.0:" + std::to_string(port);

    DhtServiceImpl service;
    grpc::ServerBuilder builder;
    builder.AddListeningPort(address, grpc::InsecureServerCredentials());
    builder.RegisterService(&service);

    std::unique_ptr<grpc::Server> server(builder.BuildAndStart());
    std::cout << "node up | id=" << id << " | grpc=" << address << std::endl;

    server->Wait();
    return 0;
}
