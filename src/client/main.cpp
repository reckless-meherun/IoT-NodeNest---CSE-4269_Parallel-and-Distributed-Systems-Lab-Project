#include <iostream>
#include <memory>
#include <string>

#include <grpcpp/grpcpp.h>
#include "dht.grpc.pb.h"

static void PrintHopPath(const google::protobuf::RepeatedPtrField<std::string> &hops)
{
    std::cout << "hop_path: ";
    for (int i = 0; i < hops.size(); i++)
    {
        std::cout << hops.Get(i);
        if (i + 1 < hops.size())
            std::cout << " -> ";
    }
    std::cout << "\n";
}

int main(int argc, char **argv)
{
    std::string target = "localhost:50051";
    std::string cmd = "stats";
    std::string key, value;

    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        if (a == "--target" && i + 1 < argc)
            target = argv[++i];
        else if (a == "put" && i + 2 < argc)
        {
            cmd = "put";
            key = argv[++i];
            value = argv[++i];
        }
        else if (a == "get" && i + 1 < argc)
        {
            cmd = "get";
            key = argv[++i];
        }
        else if (a == "lookup" && i + 1 < argc)
        {
            cmd = "lookup";
            key = argv[++i];
        }
        else if (a == "stats")
        {
            cmd = "stats";
        }
        else if (a == "finger")
        {
            cmd = "finger";
        }
    }

    auto channel = grpc::CreateChannel(target, grpc::InsecureChannelCredentials());
    auto stub = dht::DHT::NewStub(channel);

    if (cmd == "put")
    {
        dht::PutRequest req;
        dht::PutReply rep;
        req.set_key(key);
        req.set_value(value);

        grpc::ClientContext ctx;
        auto status = stub->Put(&ctx, req, &rep);

        std::cout << "PUT status: " << (status.ok() ? "OK" : status.error_message()) << "\n";
        std::cout << "ok=" << rep.ok() << " responsible_node=" << rep.responsible_node() << "\n";
        std::cout << rep.message() << "\n";
        PrintHopPath(rep.hop_path());
        return 0;
    }

    if (cmd == "get")
    {
        dht::GetRequest req;
        dht::GetReply rep;
        req.set_key(key);

        grpc::ClientContext ctx;
        auto status = stub->Get(&ctx, req, &rep);

        std::cout << "GET status: " << (status.ok() ? "OK" : status.error_message()) << "\n";
        std::cout << "found=" << rep.found() << " responsible_node=" << rep.responsible_node() << "\n";
        std::cout << rep.message() << "\n";
        if (rep.found())
            std::cout << "value=" << rep.value() << "\n";
        PrintHopPath(rep.hop_path());
        return 0;
    }

    if (cmd == "lookup")
    {
        dht::LookupRequest req;
        dht::LookupReply rep;
        req.set_key(key);

        grpc::ClientContext ctx;
        auto status = stub->Lookup(&ctx, req, &rep);

        std::cout << "LOOKUP status: " << (status.ok() ? "OK" : status.error_message()) << "\n";
        std::cout << "key_id=" << rep.key_id()
                  << " responsible_node=" << rep.responsible_node() << "\n";
        std::cout << rep.message() << "\n";
        PrintHopPath(rep.hop_path());
        return 0;
    }
    if (cmd == "finger")
    {
        dht::FingerTableRequest req;
        dht::FingerTableReply rep;

        grpc::ClientContext ctx;
        auto status = stub->FingerTable(&ctx, req, &rep);

        std::cout << "FINGER status: " << (status.ok() ? "OK" : status.error_message()) << "\n";
        std::cout << "self=" << rep.self_id()
                  << " pred=" << rep.predecessor()
                  << " succ=" << rep.successor()
                  << " m=" << rep.m() << "\n";

        for (const auto &f : rep.fingers())
        {
            std::cout << "[" << f.index() << "] start=" << f.start()
                      << " node=" << f.node_id() << "\n";
        }
        return 0;
    }

    // stats
    dht::StatsRequest req;
    dht::StatsReply rep;
    grpc::ClientContext ctx;
    auto status = stub->Stats(&ctx, req, &rep);

    std::cout << "STATS status: " << (status.ok() ? "OK" : status.error_message()) << "\n";
    std::cout << "nodes=" << rep.nodes_size()
              << " avg_hops=" << rep.avg_hops()
              << " avg_latency_ms=" << rep.avg_latency_ms() << "\n";
    for (const auto &n : rep.nodes())
    {
        std::cout << "- node_id=" << n.node_id()
                  << " active=" << n.active()
                  << " succ=" << n.successor()
                  << " pred=" << n.predecessor()
                  << "\n";
    }
    return 0;
}