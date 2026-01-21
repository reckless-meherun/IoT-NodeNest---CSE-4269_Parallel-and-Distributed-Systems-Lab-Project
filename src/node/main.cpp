#include <iostream>
#include <memory>
#include <string>

#include <grpcpp/grpcpp.h>
#include "dht.grpc.pb.h"

class DhtServiceImpl final : public dht::DHT::Service {
public:
    grpc::Status Put(grpc::ServerContext*,
                     const dht::PutRequest* req,
                     dht::PutReply* rep) override {
        rep->set_ok(true);
        rep->set_responsible_node("stub");
        rep->add_hop_path("stub");
        rep->set_message("PUT received: key=" + req->key());
        return grpc::Status::OK;
    }

    grpc::Status Get(grpc::ServerContext*,
                     const dht::GetRequest* req,
                     dht::GetReply* rep) override {
        rep->set_found(false);
        rep->set_responsible_node("stub");
        rep->add_hop_path("stub");
        rep->set_message("GET received: key=" + req->key());
        return grpc::Status::OK;
    }

    grpc::Status Stats(grpc::ServerContext*,
                       const dht::StatsRequest*,
                       dht::StatsReply* rep) override {
        auto* n = rep->add_nodes();
        n->set_node_id("stub");
        n->set_active(true);
        n->set_successor("stub");
        n->set_predecessor("stub");
        rep->set_avg_hops(0.0);
        rep->set_avg_latency_ms(0.0);
        return grpc::Status::OK;
    }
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
